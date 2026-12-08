# vibeos-sandbox: the sandbox the apps installed from Software run in (bubblewrap, xdg-dbus-proxy and the portals'
# permission store), the user units that keep them there, and WirePlumber's part (the microphone and the cameras).
gio = dependency('gio-2.0')
gio_unix = dependency('gio-unix-2.0')
sqlite = dependency('sqlite3')
udev = dependency('libudev')

sandbox_core = static_library('vibeos-sandbox-core',
  'src/vs-perms.c', 'src/vs-bwrap.c', 'src/vs-exec.c', 'src/vs-registry.c', 'src/vs-run.c', 'src/vs-input.c',
  'src/vs-dev.c',
  dependencies: [gio, gio_unix, sqlite, udev])

sandbox_exe = executable('vibeos-sandbox', 'src/vs-main.c', link_with: sandbox_core,
                         dependencies: [gio, gio_unix, udev], install: true)
sandbox_path = get_option('prefix') / get_option('bindir') / 'vibeos-sandbox'

user_units = get_option('prefix') / 'lib' / 'systemd' / 'user'
configure_file(input: 'data/vibeos-sandbox-sync.service.in', output: 'vibeos-sandbox-sync.service',
               configuration: {'path': sandbox_path}, install_dir: user_units)
configure_file(input: 'data/vibeos-sandbox-follow.service.in', output: 'vibeos-sandbox-follow.service',
               configuration: {'path': sandbox_path}, install_dir: user_units)
install_data('data/vibeos-sandbox-sync.path', install_dir: user_units)

wp_dir = get_option('prefix') / get_option('datadir') / 'wireplumber'
install_data('data/sandbox-access.lua', install_dir: wp_dir / 'scripts' / 'vibeos')
install_data('data/60-vibeos-sandbox.conf', install_dir: wp_dir / 'wireplumber.conf.d')
install_data('data/60-vibeos-sandbox-pulse.conf', rename: '60-vibeos-sandbox.conf',
             install_dir: get_option('prefix') / get_option('datadir') / 'pipewire' / 'pipewire-pulse.conf.d')

test('sandbox', executable('test-sandbox', 'tests/test-sandbox.c', link_with: sandbox_core,
                           include_directories: include_directories('src'),
                           dependencies: [gio, gio_unix, sqlite, udev]),
     env: {'G_DEBUG': 'fatal-criticals'})
# the developer's sandbox (vibeos-sandbox dev) with the real bubblewrap: what a build can see, change and reach; skipped
# (77) where bubblewrap cannot make user namespaces
test('sandbox-dev', find_program('tests/verify-dev.sh'), args: [sandbox_exe], timeout: 120)
# a game in the sandbox, with virtual game controllers and keyboards (uinput): only with VIBEOS_TEST_VIRTUAL_INPUT=1,
# bubblewrap, udev and /dev/uinput (UINPUT_AS="sudo -n" for that), and skipped otherwise
test('sandbox-controllers', find_program('tests/verify-controllers.sh'),
     args: [sandbox_exe, executable('controller-probe', 'tests/controller-probe.c'),
            executable('uinput-device', 'tests/uinput-device.c')],
     is_parallel: false, timeout: 180)
lua = find_program('lua5.4', required: false)
if lua.found()
  test('sandbox-wireplumber', lua, args: [files('tests/test-wp-access.lua'), files('data/sandbox-access.lua')])
endif
