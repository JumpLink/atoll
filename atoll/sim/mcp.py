"""atoll-sim's MCP server (stdio, JSON-RPC 2.0 one message per line): the simulator's commands as tools, for an agent
that tests Atoll's session on its own. Every tool runs the atoll-sim script (argv[1]); a screenshot comes back as an
image, the rest as text. Python's standard library only.

The simulator is a container of its own with a shell of its own: nothing here reaches a phone or the host's session.
"""
import base64
import json
import os
import subprocess
import sys

SIM = sys.argv[1]
PROTOCOL = "2025-06-18"

NUM = {"type": "number"}
STR = {"type": "string"}


def tool(name, description, props=None, required=None):
    return {
        "name": name,
        "description": description,
        "inputSchema": {"type": "object", "properties": props or {}, "required": required or []},
    }


TOOLS = [
    tool("start", "Start the simulator: GNOME Shell Mobile in Atoll's mode (shell@atoll, VibeOS's modules from the "
         "tree), a 360x780 phone screen by default. Waits until the shell is up. image 'fedora' (native, fast) or "
         "'debian' (arm64 under qemu-user, the phone's own packages, slow). window: show it on the desktop too.",
         {"image": {"type": "string", "enum": ["fedora", "debian"]}, "window": {"type": "boolean"},
          "locked": {"type": "boolean"}, "monitor": {"type": "string", "description": "WxH, logical pixels"},
          "lang": STR}),
    tool("stop", "Stop the simulator."),
    tool("state", "The shell's state as JSON: session mode, lock, overview, size class, monitor, enabled extensions, "
         "shell@atoll's state and the open windows (title, app, frame, focus)."),
    tool("screenshot", "A screenshot of the whole screen (PNG). Coordinates of the other tools are the screenshot's "
         "pixels divided by the monitor's scale (1 by default)."),
    tool("tap", "One finger taps at x, y.", {"x": NUM, "y": NUM}, ["x", "y"]),
    tool("long_press", "One finger holds at x, y for ms (800).", {"x": NUM, "y": NUM, "ms": NUM}, ["x", "y"]),
    tool("swipe", "One finger from x0, y0 to x1, y1 over ms (300). Up from the bottom edge (y0 = height - 2) shows "
         "the overview.", {"x0": NUM, "y0": NUM, "x1": NUM, "y1": NUM, "ms": NUM}, ["x0", "y0", "x1", "y1"]),
    tool("click", "The pointer clicks at x, y (button 1 by default).", {"x": NUM, "y": NUM, "button": NUM},
         ["x", "y"]),
    tool("scroll", "The pointer scrolls by dx, dy (pixels) at x, y.", {"x": NUM, "y": NUM, "dx": NUM, "dy": NUM},
         ["x", "y", "dx", "dy"]),
    tool("type", "Types text on a keyboard into the focused window (\\n is Return).", {"text": STR}, ["text"]),
    tool("key", "Presses a key or combination, like Return, Escape, BackSpace, ctrl+l, super.", {"combo": STR},
         ["combo"]),
    tool("launch", "Starts an app by desktop ID (org.gnome.Calculator) or name and waits for its first window; the "
         "overview is closed afterwards, as after a tap on the app's icon.", {"app": STR}, ["app"]),
    tool("find", "The shell's own visible elements (app icons, labels, buttons) whose text holds the given text, with "
         "their boxes and the box a tap takes. The apps' widgets are not the shell's: use a screenshot for them.",
         {"text": STR}, ["text"]),
    tool("unlock", "Unlocks the screen."),
    tool("lock", "Locks the screen."),
    tool("eval", "Runs JavaScript inside GNOME Shell (Main, global, Clutter, Gio, GLib, Meta, Shell, St, sleep, until; "
         "await works) and returns its value as JSON. An expression, or a body with return.", {"code": STR}, ["code"]),
    tool("logs", "The shell's log, its last lines (50).", {"lines": NUM}),
]


def run(*args, timeout=600):
    p = subprocess.run([SIM, *map(str, args)], capture_output=True, text=True, timeout=timeout)
    out = (p.stdout + p.stderr).strip()
    if p.returncode:
        raise RuntimeError(out or f"atoll-sim {args[0]}: exit {p.returncode}")
    return out


def text(s):
    return [{"type": "text", "text": s or "ok"}]


def num(a, k, default=None):
    v = a.get(k, default)
    if v is None:
        raise ValueError(f"{k} is missing")
    return repr(float(v)) if not float(v).is_integer() else str(int(v))


def call(name, a):
    if name == "start":
        args = ["start", "--image", a.get("image", "fedora")]
        if a.get("window"):
            args.append("--window")
        if a.get("locked"):
            args.append("--locked")
        if a.get("monitor"):
            args += ["--monitor", a["monitor"]]
        if a.get("lang"):
            args += ["--lang", a["lang"]]
        return text(run(*args))
    if name == "screenshot":
        path = run("shot")
        with open(path, "rb") as f:
            data = base64.b64encode(f.read()).decode()
        os.unlink(path)
        return [{"type": "image", "data": data, "mimeType": "image/png"}]
    if name in ("tap", "click"):
        extra = [num(a, "button", 1)] if name == "click" else []
        return text(run(name, num(a, "x"), num(a, "y"), *extra))
    if name == "long_press":
        return text(run("longpress", num(a, "x"), num(a, "y"), num(a, "ms", 800)))
    if name == "swipe":
        return text(run("swipe", num(a, "x0"), num(a, "y0"), num(a, "x1"), num(a, "y1"), num(a, "ms", 300)))
    if name == "scroll":
        return text(run("scroll", num(a, "x"), num(a, "y"), num(a, "dx"), num(a, "dy")))
    if name == "type":
        return text(run("type", a["text"]))
    if name == "key":
        return text(run("key", a["combo"]))
    if name in ("launch", "find", "eval"):
        return text(run(name, a[{"launch": "app", "find": "text", "eval": "code"}[name]]))
    if name == "logs":
        return text(run("logs", num(a, "lines", 50)))
    if name in ("stop", "state", "unlock", "lock"):
        return text(run(name))
    raise ValueError(f"no tool {name}")


def reply(id_, result=None, error=None):
    msg = {"jsonrpc": "2.0", "id": id_}
    if error:
        msg["error"] = error
    else:
        msg["result"] = result
    sys.stdout.write(json.dumps(msg) + "\n")
    sys.stdout.flush()


def handle(msg):
    method, id_ = msg.get("method"), msg.get("id")
    if id_ is None:
        return
    if method == "initialize":
        reply(id_, {"protocolVersion": msg.get("params", {}).get("protocolVersion", PROTOCOL),
                    "capabilities": {"tools": {}},
                    "serverInfo": {"name": "atoll-sim", "version": "0.1.0"},
                    "instructions": "Atoll's phone session in a container, driven by touch, keys and screenshots. "
                                    "start first; take a screenshot to see where to tap."})
    elif method == "ping":
        reply(id_, {})
    elif method == "tools/list":
        reply(id_, {"tools": TOOLS})
    elif method == "tools/call":
        p = msg.get("params", {})
        try:
            reply(id_, {"content": call(p.get("name"), p.get("arguments") or {})})
        except (RuntimeError, ValueError, KeyError, OSError, subprocess.TimeoutExpired) as e:
            reply(id_, {"content": text(f"{type(e).__name__}: {e}"), "isError": True})
    else:
        reply(id_, error={"code": -32601, "message": f"no method {method}"})


def main():
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        try:
            msg = json.loads(line)
        except json.JSONDecodeError as e:
            reply(None, error={"code": -32700, "message": str(e)})
            continue
        handle(msg)


if __name__ == "__main__":
    main()
