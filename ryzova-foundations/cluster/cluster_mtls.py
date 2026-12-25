# SPDX-License-Identifier: GPL-3.0-only
"""
cluster_mtls.py — Option B (/cluster/) transport-bound mTLS control plane.

Closes the critical trust-boundary gap documented in
docs/PHASE8-2-UNIFIED-RESOURCES.md lines 63-74:
  - Peer identity is derived directly from the verified TLS session's
    DER peer certificate SHA-256 (never from a self-reported JSON string).
  - Enforces mutual TLS (CERT_REQUIRED on both server and client).
  - Supports bounded leases, generation counters, immediate lease revocation,
    failure quarantine, pure-task dispatch (sha256, byte_count), and automatic
    local fallback when remote nodes are revoked or unreachable.
"""

from __future__ import annotations

import hashlib
import json
import socket
import ssl
import threading
import time
from dataclasses import dataclass, field
from typing import Callable, Dict, Optional, Set, Tuple

MAX_FRAME_BYTES = 65536
ALLOWED_PURE_OPS = frozenset({"sha256", "byte_count"})


def cert_der_sha256(der_bytes: bytes) -> str:
    return hashlib.sha256(der_bytes).hexdigest()


def run_pure_op(op: str, payload: bytes) -> Dict[str, object]:
    if op == "sha256":
        return {"op": op, "sha256": hashlib.sha256(payload).hexdigest()}
    if op == "byte_count":
        return {"op": op, "bytes": len(payload)}
    raise ValueError(f"unsupported pure op: {op}")


def _recv_exact(conn: socket.socket, n: int) -> bytes:
    chunks = []
    remaining = n
    while remaining > 0:
        data = conn.recv(remaining)
        if not data:
            raise ConnectionError("unexpected EOF")
        chunks.append(data)
        remaining -= len(data)
    return b"".join(chunks)


def send_frame(conn: socket.socket, obj: Dict[str, object]) -> None:
    raw = json.dumps(obj, separators=(",", ":")).encode("utf-8")
    if len(raw) > MAX_FRAME_BYTES:
        raise ValueError("frame exceeds MAX_FRAME_BYTES")
    conn.sendall(len(raw).to_bytes(4, "big") + raw)


def recv_frame(conn: socket.socket) -> Dict[str, object]:
    length = int.from_bytes(_recv_exact(conn, 4), "big")
    if length <= 0 or length > MAX_FRAME_BYTES:
        raise ValueError(f"invalid frame length: {length}")
    return json.loads(_recv_exact(conn, length).decode("utf-8"))


@dataclass
class NodeLease:
    node_id: str
    cert_sha256: str
    generation: int
    expires_at: float
    revoked: bool = False
    failures: int = 0
    quarantined_until: float = 0.0
    allowed_ops: Set[str] = field(default_factory=lambda: set(ALLOWED_PURE_OPS))


class ClusterCoordinator:
    """Thread-safe lease & revocation authority bound to verified TLS peer certs."""

    def __init__(self, failure_threshold: int = 2, quarantine_s: float = 30.0) -> None:
        self._lock = threading.Lock()
        self._leases: Dict[str, NodeLease] = {}
        self._revoked_certs: Set[str] = set()
        self._failure_threshold = failure_threshold
        self._quarantine_s = quarantine_s

    def issue_lease(self, node_id: str, cert_sha256: str, ttl_s: float = 60.0) -> NodeLease:
        with self._lock:
            if cert_sha256 in self._revoked_certs:
                raise PermissionError("certificate is revoked")
            prev = self._leases.get(cert_sha256)
            gen = (prev.generation + 1) if prev else 1
            lease = NodeLease(
                node_id=node_id,
                cert_sha256=cert_sha256,
                generation=gen,
                expires_at=time.monotonic() + ttl_s,
            )
            self._leases[cert_sha256] = lease
            return lease

    def revoke_cert(self, cert_sha256: str) -> None:
        with self._lock:
            self._revoked_certs.add(cert_sha256)
            lease = self._leases.get(cert_sha256)
            if lease:
                lease.revoked = True

    def authorize_peer(self, cert_sha256: str, generation: int, op: str) -> Tuple[bool, str]:
        now = time.monotonic()
        with self._lock:
            if cert_sha256 in self._revoked_certs:
                return False, "cert-revoked"
            lease = self._leases.get(cert_sha256)
            if lease is None:
                return False, "unknown-peer"
            if lease.revoked:
                return False, "lease-revoked"
            if lease.generation != generation:
                return False, "stale-generation"
            if now >= lease.expires_at:
                return False, "lease-expired"
            if now < lease.quarantined_until:
                return False, "node-quarantined"
            if op not in ALLOWED_PURE_OPS or op not in lease.allowed_ops:
                return False, "op-not-allowed"
            return True, "ok"

    def record_failure(self, cert_sha256: str) -> None:
        with self._lock:
            lease = self._leases.get(cert_sha256)
            if not lease:
                return
            lease.failures += 1
            if lease.failures >= self._failure_threshold:
                lease.quarantined_until = time.monotonic() + self._quarantine_s


class ClusterMtlsServer:
    """Loopback/multi-node pure-compute mTLS server deriving identity from TLS socket."""

    def __init__(self, coordinator: ClusterCoordinator, ssl_ctx: ssl.SSLContext, host: str = "127.0.0.1", port: int = 0) -> None:
        self.coordinator = coordinator
        self.ssl_ctx = ssl_ctx
        self._sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self._sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self._sock.bind((host, port))
        self._sock.listen(16)
        self._sock.settimeout(0.25)
        self.address = self._sock.getsockname()
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._serve, daemon=True)

    def start(self) -> None:
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        self._thread.join(timeout=2.0)
        self._sock.close()

    def _serve(self) -> None:
        while not self._stop.is_set():
            try:
                raw_conn, _ = self._sock.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            threading.Thread(target=self._handle_conn, args=(raw_conn,), daemon=True).start()

    def _handle_conn(self, raw_conn: socket.socket) -> None:
        try:
            raw_conn.settimeout(5.0)
            with self.ssl_ctx.wrap_socket(raw_conn, server_side=True) as tls:
                peer_der = tls.getpeercert(binary_form=True)
                if not peer_der:
                    send_frame(tls, {"ok": False, "error": "missing-peer-cert"})
                    return
                peer_fp = cert_der_sha256(peer_der)
                req = recv_frame(tls)
                op = str(req.get("op", ""))
                gen = int(req.get("generation", -1))
                payload = str(req.get("payload", "")).encode("utf-8")

                # Ignore any self-asserted cert/node fields in req; trust peer_fp only.
                allowed, reason = self.coordinator.authorize_peer(peer_fp, gen, op)
                if not allowed:
                    send_frame(tls, {"ok": False, "error": reason, "verified_peer": peer_fp[:12]})
                    return

                result = run_pure_op(op, payload)
                send_frame(tls, {
                    "ok": True,
                    "tls_version": tls.version(),
                    "verified_peer": peer_fp[:12],
                    "result": result,
                })
        except (ssl.SSLError, OSError, ValueError, KeyError):
            try:
                raw_conn.close()
            except OSError:
                pass


def dispatch_with_local_fallback(
    server_addr: Tuple[str, int],
    client_ssl_ctx: ssl.SSLContext,
    generation: int,
    op: str,
    payload: bytes,
    local_runner: Callable[[str, bytes], Dict[str, object]] = run_pure_op,
) -> Dict[str, object]:
    """Execute pure op remotely over verified mTLS; fall back locally on refusal/failure."""
    try:
        with socket.create_connection(server_addr, timeout=3.0) as sock:
            with client_ssl_ctx.wrap_socket(sock, server_hostname="ryzova-cluster") as tls:
                send_frame(tls, {
                    "op": op,
                    "generation": generation,
                    "payload": payload.decode("utf-8"),
                })
                resp = recv_frame(tls)
                if resp.get("ok"):
                    return {"executor": "remote-mtls", "tls_version": resp.get("tls_version"), "result": resp["result"]}
                return {
                    "executor": "local-fallback",
                    "fallback_reason": resp.get("error"),
                    "result": local_runner(op, payload),
                }
    except (ssl.SSLError, OSError, ValueError) as exc:
        return {
            "executor": "local-fallback",
            "fallback_reason": type(exc).__name__,
            "result": local_runner(op, payload),
        }
