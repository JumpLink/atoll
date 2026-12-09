# A coding agent for vibeos-devd: how devd installs it, signs it in and starts it on a project, as data (the keys are
# in vibeos-devd's devd-profiles.h, and in docs/developer/agents.md). Never a key: the agent keeps its own sign-in, in
# its own home (~/ here), ~/.local/share/vibeos/agents/<id>, which is devd's. The agent never runs outside the
# developer sandbox, not even to install it or sign in.
[Profile]
Name=GLM (OpenCode)
Agent=OpenCode
Provider=Z.ai
Model=zai-coding-plan/glm-5.4
Disclosure=OpenCode sends what you ask, and the files of the project it works on, to Z.ai, under your own GLM Coding Plan. Z.ai's terms and privacy policy apply.
Install=Installs OpenCode with its own installer (opencode.ai/v2/install), in a folder of its own. Nothing else of yours is touched.
SignIn=Signs in to Z.ai: paste the API key of your GLM Coding Plan (z.ai) into Vibe.
InstallWhat=OpenCode, an open-source coding agent, set up for Z.ai
InstallFrom=OpenCode's own installer, opencode.ai/v2/install
Installer=/bin/bash;-c;set -o pipefail\; curl -fsSL https://opencode.ai/v2/install | bash;
Program=~/.opencode/bin/opencode
ProgramDirs=~/.opencode/bin;
# "opencode auth login zai-coding-plan": the provider's API key, typed in; the key is kept in ~/.local/share/opencode/auth.json
SignInArguments=auth;login;zai-coding-plan;
SignedIn=~/.local/share/opencode/auth.json;
# an API key, pasted in
SignInDomains=z.ai;
SignInCode=true
# run: one prompt, permissions granted (no one is there to ask), standalone: never the shared background server.
# The MCP server, this session's, comes in the environment.
Arguments=run;--standalone;--auto;--model;{model};{prompt};
ContinueArguments=run;--standalone;--auto;--continue;--model;{model};{prompt};
Environment=OPENCODE_CONFIG_CONTENT={"mcp":{"vibeos":{"type":"local","command":["{mcp-server}"]}}};
