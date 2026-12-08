# vibeos-devd: the local development daemon. D-Bus activated, no systemd unit: it is there when a tool calls and gone
# a few minutes after.
gnome = import('gnome')

prefix = get_option('prefix')
datadir = prefix / get_option('datadir')

devd_resources = gnome.compile_resources('devd-resources', 'dbus/devd.gresource.xml', source_dir: 'dbus')

devd_core = static_library('devd-core',
  'src/devd-paths.c', 'src/devd-db.c', 'src/devd-project.c', 'src/devd-jobs.c', 'src/devd-dbus.c', 'src/devd-sandbox.c',
  'src/devd-caps.c',
  c_args: ['-DTEMPLATES_DIR="@0@"'.format(datadir / 'vibeos-sdk' / 'templates'),
           '-DSANDBOX_PROGRAM="@0@"'.format(prefix / get_option('bindir') / 'vibeos-sandbox')],
  dependencies: [glib, gio, gio_unix, sqlite, manifest_dep])

# the resource is linked into the program itself: out of a static library its start-up code would be left out
devd_exe = executable('vibeos-devd', 'src/devd-main.c', devd_resources,
  link_with: devd_core, include_directories: include_directories('src'),
  dependencies: [glib, gio, gio_unix, sqlite, manifest_dep], install: true, install_dir: get_option('libexecdir'))

# (in libexec: nobody runs it by hand, the session bus starts it)
configure_file(input: 'data/vibeos.Devd.service.in', output: 'vibeos.Devd.service',
               configuration: {'libexecdir': prefix / get_option('libexecdir')},
               install_dir: datadir / 'dbus-1/services')
install_data('dbus/vibeos.Devd1.xml', install_dir: datadir / 'dbus-1/interfaces')

# the daemon and the command line together, on a private session bus. VIBEOS_SANDBOX in the environment names the
# vibeos-sandbox to test with (debian/rules: the top-level project's build); without one that can run here, and without
# the user's systemd, the jobs run with the sandbox and the resource caps off and their own tests are skipped
dbus_run_session = find_program('dbus-run-session', required: false)
python = find_program('python3', required: false)
if dbus_run_session.found() and python.found()
  test('devd', dbus_run_session,
       args: ['--', python, files('tests/test-devd.py'), devd_exe, sdk_exe, meson.project_source_root() / 'vibeos-sdk' / 'templates'],
       timeout: 600, is_parallel: false)
endif
