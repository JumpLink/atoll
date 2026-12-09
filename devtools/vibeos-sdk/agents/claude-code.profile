# A coding agent for vibeos-devd's sessions: what devd needs to start it on a project, as data (the keys are in
# vibeos-devd's devd-profiles.h, and in docs/developer/agents.md). Never a key: the agent keeps its own sign-in.
[Profile]
Name=Claude Code
Agent=Claude Code
Provider=Anthropic
Disclosure=Claude Code sends what you ask, and the files of the project it works on, to Anthropic, under your own Claude account or Anthropic API key. Anthropic's terms and privacy policy apply.
Install=Install it with Anthropic's installer, in a terminal: curl -fsSL https://claude.ai/install.sh | bash (it goes to ~/.local/bin/claude). Or with npm: npm install -g @anthropic-ai/claude-code
SignIn=Run claude in a terminal once and sign in with your Claude account, or run claude auth login. The sign-in stays in ~/.claude, which only Claude Code's sessions can use.
Program=claude
Places=~/.local/bin/claude;/usr/local/bin/claude;/usr/bin/claude;
ProgramDirs=~/.local/share/claude;
# print mode: the prompt, the MCP server for this session only (none of the user's own), file edits accepted and the
# vibeos tools allowed without asking (no one is there to ask). --mcp-config and --allowedTools take several values,
# so the prompt comes before them.
Arguments=-p;{prompt};--mcp-config;{"mcpServers":{"vibeos":{"type":"stdio","command":"{mcp-server}"}}};--strict-mcp-config;--permission-mode;acceptEdits;--allowedTools;mcp__vibeos__*;
ContinueArguments=-c;-p;{prompt};--mcp-config;{"mcpServers":{"vibeos":{"type":"stdio","command":"{mcp-server}"}}};--strict-mcp-config;--permission-mode;acceptEdits;--allowedTools;mcp__vibeos__*;
ConfigDirs=~/.claude;
# its program is read-only in a session; and nothing it does not need leaves the phone
Environment=DISABLE_AUTOUPDATER=1;CLAUDE_CODE_DISABLE_NONESSENTIAL_TRAFFIC=1;
