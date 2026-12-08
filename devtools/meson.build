# VibeOS developer tools: the manifest library, vibeos-devd (the local development daemon) and vibe-sdk with its
# templates. One meson project, like each app; debian/rules builds it with the others (docs/developer/architecture.md).
project('vibeos-devtools', 'c', version: '0.1.0', meson_version: '>= 1.0',
        default_options: ['warning_level=2', 'c_std=gnu11', 'buildtype=release'])
add_project_arguments('-Wno-unused-parameter', '-Wno-missing-field-initializers', language: 'c')

glib = dependency('glib-2.0', version: '>= 2.76')
gio = dependency('gio-2.0', version: '>= 2.76')
gio_unix = dependency('gio-unix-2.0', version: '>= 2.76')
sqlite = dependency('sqlite3')
yaml = dependency('yaml-0.1')

subdir('manifest')
subdir('vibeos-sdk')
subdir('vibeos-devd')    # its test runs the command line
