# vibe-sdk, the developer's command line, and the project templates it (through vibeos-devd) makes projects from.
datadir = get_option('prefix') / get_option('datadir')

sdk_exe = executable('vibe-sdk', 'cli/vibe-sdk.c', dependencies: [glib, gio, manifest_dep], install: true)

install_subdir('templates', install_dir: datadir / 'vibeos-sdk')
