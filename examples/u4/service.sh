#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# POSIX reference workload. Requires python3 and curl.
set -eu
work=$(mktemp -d)
pid=
cleanup() {
    if [ -n "$pid" ]; then kill "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true; fi
    rm -rf "$work"
}
trap cleanup EXIT
export RYZ_U4_MESSAGE="Ryzova service"
python3 - "$work" <<'PY' &
import os
import sys
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path

class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.end_headers()
        self.wfile.write(os.environ["RYZ_U4_MESSAGE"].encode() + b"\n")

with HTTPServer(("127.0.0.1", 0), Handler) as server:
    port = Path(sys.argv[1]) / "port"
    tmp = port.with_suffix(".tmp")
    tmp.write_text(str(server.server_port))
    tmp.replace(port)
    server.serve_forever()
PY
pid=$!
tries=0
while [ ! -s "$work/port" ]; do
    kill -0 "$pid"
    tries=$((tries + 1))
    [ "$tries" -lt 100 ]
    sleep 0.05
done
curl -fsS --max-time 5 "http://127.0.0.1:$(cat "$work/port")/" > "$work/response"
printf '%s\n' "$RYZ_U4_MESSAGE" | cmp - "$work/response"
kill -TERM "$pid"
status=0
wait "$pid" || status=$?
pid=
[ "$status" -gt 128 ]
echo "U4 service reference passed"
