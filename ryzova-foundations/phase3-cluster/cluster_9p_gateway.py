# SPDX-License-Identifier: GPL-3.0-only
"""
cluster_9p_gateway.py — Phase 3 Option B /cluster/ mTLS 1.3 + per-user 9P ACL gateway.

Extends Phase 0-2 foundations with:
  - TLS 1.3-only mutual authentication (CERT_REQUIRED both sides).
  - Transport-bound principal identity mapped from verified DER cert SHA-256.
  - Logical /cluster/ namespace router (nodes, storage, compute, jobs).
  - Per-user ACLs + strict path-traversal containment.
  - Atomic key rotation (old cert immediately rejected, generation bumped).
  - Read-only 9P op allowlist (Tread, Tstat, Tcompute) + per-session replay protection.
"""

from __future__ import annotations

import hashlib
import json
import posixpath
import socket
import ssl
import threading
import time
from dataclasses import dataclass, field
from typing import Dict, List, Optional, Set, Tuple

MAX_FRAME_BYTES = 65536
ALLOWED_OPS = frozenset({"Tstat", "Tread", "Tcompute"})
ALLOWED_PURE_JOBS = frozenset({"sha256", "byte_count"})


def cert_der_sha256(der: bytes) -> str:
    return hashlib.sha256(der).hexdigest()


def normalize_cluster_path(raw: str) -> Optional[str]:
    if not raw or "\x00" in raw or "\\" in raw:
        return None
    if ".." in raw.split("/"):
        return None
    norm = posixpath.normpath(raw)
    if not norm.startswith("/cluster/"):
        return None
    return norm


def _recv_exact(conn: socket.socket, n: int) -> bytes:
    out = bytearray()
    while len(out) < n:
        chunk = conn.recv(n - len(out))
        if not chunk:
            raise ConnectionError("EOF")
        out.extend(chunk)
    return bytes(out)


def send_frame(conn: socket.socket, obj: Dict[str, object]) -> None:
    raw = json.dumps(obj, separators=(",", ":")).encode("utf-8")
    if len(raw) > MAX_FRAME_BYTES:
        raise ValueError("frame too large")
    conn.sendall(len(raw).to_bytes(4, "big") + raw)


def recv_frame(conn: socket.socket) -> Dict[str, object]:
    n = int.from_bytes(_recv_exact(conn, 4), "big")
    if n <= 0 or n > MAX_FRAME_BYTES:
        raise ValueError("invalid frame length")
    return json.loads(_recv_exact(conn, n).decode("utf-8"))


@dataclass
class PrincipalPolicy:
    principal: str
    active_cert_sha256: str
    generation: int
    read_prefixes: Tuple[str, ...]
    allow_compute: bool = True
    revoked_certs: Set[str] = field(default_factory=set)
    expires_at: float = field(default_factory=lambda: time.monotonic() + 300.0)


class Cluster9PGateway:
    """Thread-safe mTLS 1.3 gateway implementing /cluster/ ACLs & key rotation."""

    def __init__(self, ssl_ctx: ssl.SSLContext, vfs_files: Dict[str, bytes], host: str = "127.0.0.1", port: int = 0) -> None:
        self.ssl_ctx = ssl_ctx
        self.vfs_files = dict(vfs_files)
        self._lock = threading.Lock()
        self._principals: Dict[str, PrincipalPolicy] = {}
        self._cert_to_principal: Dict[str, str] = {}
        self._jobs: Dict[str, Dict[str, object]] = {}

        self._sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self._sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self._sock.bind((host, port))
        self._sock.listen(16)
        self._sock.settimeout(0.25)
        self.address = self._sock.getsockname()
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._serve, daemon=True)

    def register_principal(self, principal: str, cert_sha256: str, read_prefixes: Tuple[str, ...], ttl_s: float = 120.0) -> int:
        with self._lock:
            pol = PrincipalPolicy(
                principal=principal,
                active_cert_sha256=cert_sha256,
                generation=1,
                read_prefixes=read_prefixes,
                expires_at=time.monotonic() + ttl_s,
            )
            self._principals[principal] = pol
            self._cert_to_principal[cert_sha256] = principal
            return pol.generation

    def rotate_key(self, principal: str, new_cert_sha256: str, ttl_s: float = 120.0) -> int:
        """Atomically retire the old cert fingerprint and bind a new one."""
        with self._lock:
            pol = self._principals[principal]
            old_fp = pol.active_cert_sha256
            pol.revoked_certs.add(old_fp)
            self._cert_to_principal.pop(old_fp, None)
            pol.active_cert_sha256 = new_cert_sha256
            pol.generation += 1
            pol.expires_at = time.monotonic() + ttl_s
            self._cert_to_principal[new_cert_sha256] = principal
            return pol.generation

    def revoke_principal(self, principal: str) -> None:
        with self._lock:
            pol = self._principals.get(principal)
            if not pol:
                return
            pol.revoked_certs.add(pol.active_cert_sha256)
            self._cert_to_principal.pop(pol.active_cert_sha256, None)
            pol.active_cert_sha256 = ""
            pol.generation += 1

    def start(self) -> None:
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        self._thread.join(timeout=2.0)
        self._sock.close()

    def _serve(self) -> None:
        while not self._stop.is_set():
            try:
                raw, _ = self._sock.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            threading.Thread(target=self._handle_conn, args=(raw,), daemon=True).start()

    def _authorize(self, cert_fp: str) -> Tuple[Optional[PrincipalPolicy], str]:
        with self._lock:
            pname = self._cert_to_principal.get(cert_fp)
            if not pname:
                return None, "cert-revoked-or-unknown"
            pol = self._principals[pname]
            if cert_fp in pol.revoked_certs or pol.active_cert_sha256 != cert_fp:
                return None, "cert-rotated-out"
            if time.monotonic() >= pol.expires_at:
                return None, "lease-expired"
            return pol, "ok"

    def _can_read(self, pol: PrincipalPolicy, path: str) -> bool:
        return any(path.startswith(pfx) for pfx in pol.read_prefixes)

    def _handle_conn(self, raw: socket.socket) -> None:
        seen_tags: Set[int] = set()
        try:
            raw.settimeout(5.0)
            with self.ssl_ctx.wrap_socket(raw, server_side=True) as tls:
                peer_der = tls.getpeercert(binary_form=True)
                if not peer_der:
                    return
                cert_fp = cert_der_sha256(peer_der)
                tls_ver = tls.version()

                while True:
                    try:
                        req = recv_frame(tls)
                    except (ConnectionError, OSError):
                        break

                    tag = req.get("tag")
                    if not isinstance(tag, int) or tag <= 0:
                        send_frame(tls, {"ok": False, "type": "Rerror", "error": "invalid-tag"})
                        continue
                    if tag in seen_tags:
                        send_frame(tls, {"ok": False, "type": "Rerror", "tag": tag, "error": "duplicate-tag"})
                        continue
                    seen_tags.add(tag)

                    pol, auth_err = self._authorize(cert_fp)
                    if not pol:
                        send_frame(tls, {"ok": False, "type": "Rerror", "tag": tag, "error": auth_err})
                        break

                    op = str(req.get("op", ""))
                    if op not in ALLOWED_OPS:
                        send_frame(tls, {"ok": False, "type": "Rerror", "tag": tag, "error": f"op-denied:{op}"})
                        continue

                    if op in ("Tstat", "Tread"):
                        norm = normalize_cluster_path(str(req.get("path", "")))
                        if not norm:
                            send_frame(tls, {"ok": False, "type": "Rerror", "tag": tag, "error": "invalid-path"})
                            continue
                        if not self._can_read(pol, norm):
                            send_frame(tls, {"ok": False, "type": "Rerror", "tag": tag, "error": "acl-denied"})
                            continue
                        data = self.vfs_files.get(norm)
                        if data is None:
                            send_frame(tls, {"ok": False, "type": "Rerror", "tag": tag, "error": "not-found"})
                            continue
                        if op == "Tstat":
                            send_frame(tls, {
                                "ok": True,
                                "type": "Rstat",
                                "tag": tag,
                                "principal": pol.principal,
                                "tls_version": tls_ver,
                                "path": norm,
                                "size": len(data),
                                "sha256": hashlib.sha256(data).hexdigest(),
                            })
                        else:
                            send_frame(tls, {
                                "ok": True,
                                "type": "Rread",
                                "tag": tag,
                                "principal": pol.principal,
                                "tls_version": tls_ver,
                                "path": norm,
                                "data": data.decode("utf-8"),
                                "sha256": hashlib.sha256(data).hexdigest(),
                            })
                    elif op == "Tcompute":
                        if not pol.allow_compute:
                            send_frame(tls, {"ok": False, "type": "Rerror", "tag": tag, "error": "compute-denied"})
                            continue
                        job = str(req.get("job", ""))
                        if job not in ALLOWED_PURE_JOBS:
                            send_frame(tls, {"ok": False, "type": "Rerror", "tag": tag, "error": "job-not-allowed"})
                            continue
                        payload = str(req.get("payload", "")).encode("utf-8")
                        if job == "sha256":
                            result: Dict[str, object] = {"sha256": hashlib.sha256(payload).hexdigest()}
                        else:
                            result = {"bytes": len(payload)}
                        job_id = f"/cluster/jobs/{pol.principal}-{pol.generation}-{tag}"
                        receipt = {
                            "job_id": job_id,
                            "principal": pol.principal,
                            "generation": pol.generation,
                            "job": job,
                            "result": result,
                        }
                        with self._lock:
                            self._jobs[job_id] = receipt
                        send_frame(tls, {
                            "ok": True,
                            "type": "Rcompute",
                            "tag": tag,
                            "tls_version": tls_ver,
                            "receipt": receipt,
                        })
        except (ssl.SSLError, OSError, ValueError):
            try:
                raw.close()
            except OSError:
                pass
