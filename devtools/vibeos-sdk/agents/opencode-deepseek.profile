# A coding agent for vibeos-devd's sessions: what devd needs to start it on a project, as data (the keys are in
# vibeos-devd's devd-profiles.h, and in docs/developer/agents.md). Never a key: the agent keeps its own sign-in.
[Profile]
Name=DeepSeek (OpenCode)
Agent=OpenCode
Provider=DeepSeek
Model=deepseek/deepseek-v4-pro
Disclosure=OpenCode sends what you ask, and the files of the project it works on, to DeepSeek, under your own DeepSeek API key. DeepSeek's terms and privacy policy apply.
Install=Install OpenCode in a terminal: curl -fsSL https://opencode.ai/v2/install | bash. Or with npm: npm install -g @opencode/cli
SignIn=Run opencode auth login deepseek in a terminal and give it your DeepSeek API key (platform.deepseek.com). OpenCode keeps it in ~/.local/share/opencode, which only OpenCode's sessions can use.
Program=opencode
Places=~/.opencode/bin/opencode;~/.local/bin/opencode;/usr/local/bin/opencode;/usr/bin/opencode;
ProgramDirs=~/.opencode;
# run: one prompt, permissions granted (no one is there to ask), standalone: never the shared background server,
# which would run outside the sandbox. The MCP server, this session's, comes in the environment.
Arguments=run;--standalone;--auto;--model;{model};{prompt};
ContinueArguments=run;--standalone;--auto;--continue;--model;{model};{prompt};
# its configuration, its data (the sign-in) and its cache; not ~/.local/state/opencode, where a shared server says
# where it is
ConfigDirs=~/.config/opencode;~/.local/share/opencode;~/.cache/opencode;
Environment=OPENCODE_CONFIG_CONTENT={"mcp":{"vibeos":{"type":"local","command":["{mcp-server}"]}}};
