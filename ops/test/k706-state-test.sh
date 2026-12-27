#!/bin/bash
# v2.11: ops/k706-state.sh gegen ein Testdoppel (fake adb + lokaler HTTP-Server mit Schluesselpruefung im Header).
# Prueft: /state mit Header-Schluessel, falscher Schluessel -> Fehler, Schluessel nie in Ausgabe/URL, Forward 18706.
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
W=$(mktemp -d); trap 'kill $SRV 2>/dev/null || true; rm -rf "$W"' EXIT
key=$(head -c 16 /dev/urandom | od -An -tx1 | tr -dc '0-9a-f')
mkdir -p "$W/bin"
cat > "$W/bin/adb" <<EOT
#!/bin/bash
echo "\$*" >> "$W/adb.calls"
case "\$*" in
  *"shell cat /data/user_de/0/local.k706.guard/files/fahrdaten.key"*) printf '%s\r\n' "\$(cat "$W/devkey")";;
  *forward*) ;;
  connect*) echo connected;;
esac
EOT
chmod +x "$W/bin/adb"
printf '%s' "$key" > "$W/devkey"
port=$(python3 -I -c 'import socket;s=socket.socket();s.bind(("127.0.0.1",0));print(s.getsockname()[1])')
cat > "$W/srv.py" <<'EOT'
import http.server, sys
key, port, log = sys.argv[1], int(sys.argv[2]), sys.argv[3]
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        open(log, "a").write(self.path + "\n")
        if self.path.split("?")[0] != "/state": self.send_response(404); self.end_headers(); return
        if self.headers.get("X-K706-Key") != key: self.send_response(401); self.end_headers(); return
        b = b'{"version":"2.11.0","can":{"live":true}}'
        self.send_response(200); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)
    def log_message(self, *a): pass
http.server.HTTPServer(("127.0.0.1", port), H).serve_forever()
EOT
python3 -I "$W/srv.py" "$key" "$port" "$W/paths" & SRV=$!
for _ in $(seq 50); do (exec 3<>/dev/tcp/127.0.0.1/"$port") 2>/dev/null && break; sleep 0.1; done
fail=0
out=$(PATH="$W/bin:$PATH" K706_ADB=geraet:9876 K706_STATE_PORT=$port bash "$here/k706-state.sh" 2>&1) || { echo "  FAIL /state: $out"; fail=1; }
printf '%s' "$out" | grep -q '"version":"2.11.0"' && echo "  ok   /state mit Header-Schluessel" || { echo "  FAIL /state Inhalt"; fail=1; }
grep -q "forward tcp:$port tcp:8706" "$W/adb.calls" && echo "  ok   adb forward tcp:<port> tcp:8706" || { echo "  FAIL forward"; fail=1; }
printf 'ffffffffffffffffffffffffffffffff' > "$W/devkey"
if PATH="$W/bin:$PATH" K706_ADB=geraet:9876 K706_STATE_PORT=$port bash "$here/k706-state.sh" >/dev/null 2>&1; then echo "  FAIL falscher Schluessel akzeptiert"; fail=1; else echo "  ok   falscher Schluessel -> Fehler"; fi
if grep -q "$key" "$W/paths" || printf '%s' "$out" | grep -q "$key"; then echo "  FAIL Schluessel in URL/Ausgabe"; fail=1; else echo "  ok   Schluessel weder in URL noch Ausgabe"; fi
[ $fail -eq 0 ] && echo "k706-state-test OK" || { echo "k706-state-test FEHLER"; exit 1; }
