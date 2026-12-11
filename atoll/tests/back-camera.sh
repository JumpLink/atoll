#!/bin/sh
# back-camera.sh: atoll-session's WirePlumber rule keeps the OnePlus 6T's second back camera (IMX376) out of PipeWire,
# so camera apps list one back camera, and leaves every other camera alone. The node properties below are the 6T's
# three cameras as WirePlumber's libcamera monitor hands them to its rules (name-node.lua has run), measured with
# pw-dump on 2026-12-11. The rules are read with PipeWire's own SPA-JSON parser (spa-json-dump, pipewire-bin) and
# matched as WirePlumber matches them: every property of one "matches" object equal, a "~" value a regex.
#
# back-camera.sh [CONF]   CONF: the rule file (atoll/session/61-atoll-one-back-camera.conf)
set -eu

here=$(cd "$(dirname "$0")" && pwd)
conf=${1:-$here/../session/61-atoll-one-back-camera.conf}

echo "one back camera (WirePlumber rule)"
spa-json-dump "$conf" | python3 -I -c '
import json, re, sys

rules = json.load(sys.stdin)["monitor.libcamera.rules"]

def matches(m, props):
    for k, v in m.items():
        p = props.get(k)
        if p is None:
            return False
        if isinstance(v, str) and v.startswith("~"):
            if not re.fullmatch(v[1:], str(p)):
                return False
        elif str(v).lower() != str(p).lower():
            return False
    return True

def apply(props):
    props = dict(props)
    for r in rules:
        if any(matches(m, props) for m in r["matches"]):
            props.update(r["actions"].get("update-props", {}))
    return props

def node(path, location, nick):
    return {"api.libcamera.location": location, "api.libcamera.path": path, "node.nick": nick,
            "device.api": "libcamera", "media.class": "Video/Source"}

cci = "/base/soc@0/cci@ac4a000"
cases = [
    ("the IMX519 (main back camera)", node(cci + "/i2c-bus@0/camera@1a", "back", "imx519"), False),
    ("the IMX376 (second back camera)", node(cci + "/i2c-bus@1/camera@10", "back", "imx376"), True),
    ("the IMX371 (front camera)", node(cci + "/i2c-bus@0/camera@10", "front", "imx371"), False),
    ("an IMX376 at another path (another phone)", node("/base/soc@0/cci@ac50000/i2c-bus@0/camera@10", "back", "imx376"), False),
]
fails = 0
for name, props, want in cases:
    got = str(apply(props).get("node.disabled", False)).lower() == "true"
    if got == want:
        print("  ok: %s is %s" % (name, "hidden" if want else "kept"))
    else:
        print("  FAIL: %s is %s" % (name, "hidden" if got else "kept"))
        fails += 1
print("all ok" if fails == 0 else "%d FAILED" % fails)
sys.exit(1 if fails else 0)
'
