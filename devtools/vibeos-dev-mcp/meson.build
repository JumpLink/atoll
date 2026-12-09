# vibeos-dev-mcp: the coding agents' MCP server, over stdio. An agent's client starts it; it calls vibeos-devd, which
# does the work (docs/developer/agents.md).
mcp_exe = executable('vibeos-dev-mcp', 'src/mcp-main.c', 'src/mcp-tools.c',
  c_args: ['-DVERSION="@0@"'.format(meson.project_version())],
  dependencies: [glib, gio, json_glib, manifest_dep], install: true, install_dir: get_option('libexecdir'))

# the server against vibeos-devd on a private session bus, as an agent's client talks to it; the fake App Installer
# stands in for the real one, so no install is ever asked for
if dbus_run_session.found() and python.found()
  test('mcp', dbus_run_session,
       args: ['--', python, files('tests/test-mcp.py'), mcp_exe, devd_exe, fake_installer_exe,
              meson.project_source_root() / 'vibeos-sdk' / 'templates',
              meson.project_source_root() / '..' / 'docs' / 'developer'],
       timeout: 900, is_parallel: false)
endif
