#!/bin/bash
# Prints the ADB serial (<tailscale-ip>:9876) of the K706, resolved at runtime from the
# Tailscale peer named "K706". Override with K706_ADB=<serial>. No IP address is stored in git.
if [ -n "${K706_ADB:-}" ]; then echo "$K706_ADB"; exit 0; fi
ip=$(tailscale status --json 2>/dev/null | python3 -c '
import sys, json
try:
    d = json.load(sys.stdin)
except Exception:
    sys.exit(1)
for p in (d.get("Peer") or {}).values():
    if (p.get("HostName") or "").lower() == "k706":
        for i in p.get("TailscaleIPs") or []:
            if ":" not in i:
                print(i); sys.exit(0)
sys.exit(1)
') || exit 1
[ -n "$ip" ] || exit 1
echo "$ip:9876"
