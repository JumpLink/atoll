# A coding agent for vibeos-devd's sessions: what devd needs to start it on a project, as data (the keys are in
# vibeos-devd's devd-profiles.h, and in docs/developer/agents.md). Never a key: the agent keeps its own sign-in.
[Profile]
Name=Codex
Agent=Codex
Provider=OpenAI
Disclosure=Codex sends what you ask, and the files of the project it works on, to OpenAI, under your own ChatGPT account or OpenAI API key. OpenAI's terms and privacy policy apply.
Install=Install it with OpenAI's installer, in a terminal: curl -fsSL https://chatgpt.com/codex/install.sh | sh. Or with npm: npm install -g @openai/codex
SignIn=Run codex login in a terminal and sign in with your ChatGPT account or an OpenAI API key, keeping the sign-in in a file: codex login -c 'cli_auth_credentials_store="file"'. A session reads it from ~/.codex, which only Codex's sessions can use, and cannot reach the keyring.
Program=codex
Places=~/.local/bin/codex;/usr/local/bin/codex;/usr/bin/codex;
# exec: one prompt, no questions. The session's sandbox is the boundary, so Codex's own (bubblewrap again, inside
# it) is off; the MCP server is this session's, required to start; the sign-in is read from ~/.codex.
Arguments=exec;--skip-git-repo-check;--sandbox;danger-full-access;-c;approval_policy="never";-c;cli_auth_credentials_store="file";-c;mcp_servers.vibeos.command="{mcp-server}";-c;mcp_servers.vibeos.required=true;{prompt};
ContinueArguments=exec;--skip-git-repo-check;--sandbox;danger-full-access;-c;approval_policy="never";-c;cli_auth_credentials_store="file";-c;mcp_servers.vibeos.command="{mcp-server}";-c;mcp_servers.vibeos.required=true;resume;--last;{prompt};
ConfigDirs=~/.codex;
