# Try it: make an app with Vibe and a coding agent

This is how to make a small app on the phone (S10e, S20 or POCO) by asking Vibe, with Claude Code or Codex doing
the coding. You need the phone on the internet, the developer packages installed (`vibeos-devd`, `vibeos-sdk`,
`vibeos-sandbox`), and a Claude account or a ChatGPT account that can use Claude Code or Codex.

The coding agent only ever runs inside the developer sandbox: to install it, to sign in, and to work. It has its own
folder, `~/.local/share/vibeos/agents/<agent>/`, which is the only home it ever sees, and the project it works on.
It never sees the rest of your files. **Do not install `claude` or `codex` yourself in Terminal**: Vibe would not use
that copy, and an agent run in Terminal can read everything you can.

## 1. Turn on Vibe Dev mode

Vibe → Settings → Development → **Vibe Dev mode**. Read what it says and turn it on. Until it is on, no agent is
installed, signed in or started.

Everything below that says "tell Vibe" can be typed instead, in the **Type to Vibe** field at the bottom of Vibe's
screen. Vibe then writes its answers instead of speaking them.

## 2. Install the agent

Tell Vibe: *"install Claude Code"* (or *"install Codex"*). Vibe shows a card; tap it. devd runs the vendor's own
installer in the sandbox:

- Claude Code: `curl -fsSL https://claude.ai/install.sh | bash`. Anthropic's installer checks the SHA-256 of the
  program it downloads.
- Codex: `curl -fsSL https://chatgpt.com/codex/install.sh | sh`. OpenAI's installer checks the SHA-256 of what it
  downloads.

It takes a minute or two. Asking again later updates the agent; the agents don't update themselves.

## 3. Sign in, once

Tell Vibe: *"sign in to Claude Code"* (or Codex). The card shows a link. Tap it, and the browser opens the sign-in
page.

- **Codex:** sign in with your ChatGPT account. The page comes back to Codex by itself (on `localhost:1455`).
- **Claude Code:** sign in with your Claude account. If the page shows a code instead of coming back by itself, copy
  the code and give it to Vibe. Vibe types it into the sign-in.

The sign-in is kept in the agent's own folder (`.claude/.credentials.json` or `.codex/auth.json` in it), and only
that agent's sessions can read it.

## 4. Ask for an app

Tell Vibe: *"make me a notes app with Claude Code"* (or *"… with Codex"*). The card shows the agent, the company your
words and the project's files go to, and your task word for word. Tap **Ask**. The agent then works by itself, for an
hour at most.

## 5. The cards, and where things end up

Vibe proposes each step as a card. Nothing happens until you tap it.

| Card | Button | What it does |
|---|---|---|
| New app | Create | makes the project |
| (the agent) | Ask | the agent writes and changes the code |
| Build | Build | compiles it, in the sandbox, offline |
| Run | Run | starts it with only the permissions it declares |
| Make package | Make package | makes the `.deb` |
| Install | Install | hands the package to App Installer |

- The project is in `~/.local/share/vibeos/projects/<app id>/`.
- The package is in `~/.local/state/vibeos/devd/packages/<app id>/`.

## 6. Install the app

Tap **Install** on the last card. App Installer shows the app once more and asks for your password. Then the app is
in the app grid like any other app.

## 7. Stop everything

- Turn **Vibe Dev mode** off. That stops every agent at once, an install or a sign-in too, and nothing new starts
  until you turn it back on. (Vibe has no "stop" of its own for an agent yet; `StopSession`, below, stops one.)
- Your projects, packages and installed apps stay. So do the agents and their sign-ins, each in its own folder.
- To remove an agent and its sign-in, delete its folder, `~/.local/share/vibeos/agents/<agent>/`.

## Without Vibe: Terminal

`vibe-sdk` works on projects from Terminal. Its builds and runs go through devd and its sandbox, as Vibe's do:

```
vibe-sdk init com.example.notes       # a new project, in ~/.local/share/vibeos/projects/com.example.notes
vibe-sdk check com.example.notes
vibe-sdk build com.example.notes
vibe-sdk run com.example.notes
vibe-sdk package com.example.notes
vibe-sdk install com.example.notes    # App Installer asks for your password
vibe-sdk log --follow JOB             # a job's output (a build's, or an agent session's)
```

The agent itself is never run from Terminal. If Vibe doesn't have the install and sign-in cards yet, ask devd
directly. Everything below still runs in the sandbox, with Vibe Dev mode on:

```
# install (prints the session number, N)
busctl --user call vibeos.Devd /vibeos/Devd vibeos.Devd1.Sessions InstallAgent 'sa{sv}' claude-code 0
vibe-sdk log --follow N

# the agent at work on a project
busctl --user call vibeos.Devd /vibeos/Devd vibeos.Devd1.Sessions StartSession 'sssa{sv}' \
  com.example.notes claude-code 'Make this a notes app: a list of notes, add and delete.' 0
vibe-sdk log --follow N
busctl --user call vibeos.Devd /vibeos/Devd vibeos.Devd1.Sessions StopSession u N
```

A sign-in belongs to the program that started it: only that program sees its link and can type into it, and devd
stops it as soon as that program goes away (and after 10 minutes in any case). So `busctl` can't do it, as it ends
right after its call. This holds it while you sign in (it needs `python3-gi`), prints the link to open, and sends in
whatever you type, such as a code the page shows you, with Enter:

```
python3 -c '
import sys, select
from gi.repository import Gio, GLib
bus = Gio.bus_get_sync(Gio.BusType.SESSION)
def call(method, sig, *args):
    return bus.call_sync("vibeos.Devd", "/vibeos/Devd", "vibeos.Devd1.Sessions", method,
                         GLib.Variant("(" + sig + ")", args), None, 0, 30000, None).unpack()
session = call("SignIn", "sa{sv}", sys.argv[1], {})[0]
shown = set()
while True:
    info = call("GetSession", "u", session)[0]
    for item in info["links"] + [info["code"]] * bool(info["code"]):
        if item not in shown:
            shown.add(item)
            print("Open:" if item.startswith("https://") else "Enter this code on the page:", item)
    if info["state"] != "running":
        print(info["state"], info["message"])
        break
    if select.select([sys.stdin], [], [], 1)[0]:
        line = sys.stdin.readline()
        if line:
            call("SendInput", "us", session, line)
' claude-code
```

Use `codex` in place of `claude-code` for Codex.

## What has been tested, and what hasn't

- **Tested** on x86, with stand-ins for the agent, its installer and its sign-in (devd's test suite):
  - the install, the sign-in and a session, each in the sandbox;
  - that the installer can't write outside the agent's folder;
  - that the agent can't change its own program while it works;
  - the sign-in link, the code typed in, and the page coming back to localhost.
- **Tested on x86 with the real agents, without signing in:**
  - both vendors' installers, run by devd in the sandbox, installed Claude Code 2.1.340 and Codex 0.174.0 into their
    own folders;
  - both start there with their program read-only;
  - `claude auth login` and `codex login` show their sign-in link, which devd picks up for Vibe.
- **Not tested on a phone yet.** In particular:
  - Vibe's install and sign-in cards: the Vibe side is being built against the D-Bus calls above;
  - a real sign-in to Claude Code or Codex, which needs your account;
  - a real agent building an app.
- Claude Code's `claude auth login` is documented to read a pasted code from its input. That a code typed through
  devd's terminal reaches it is untested.
- The OpenCode agents (DeepSeek, GLM) are set up the same way, with their API key pasted at sign-in. They are
  untested.
