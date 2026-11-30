project('vibeos-dictate', 'c', version: '1.0', meson_version: '>= 1.0',
        default_options: ['warning_level=2', 'c_std=gnu11', 'buildtype=release'])
add_project_arguments('-Wno-unused-parameter', '-Wno-missing-field-initializers', language: 'c')

gnome = import('gnome')
i18n = import('i18n')
bindir = get_option('prefix') / get_option('bindir')
datadir = get_option('prefix') / get_option('datadir')
# the recognisers (Moonshine, Vosk) are not built here: vibeos-dictate loads their libraries at run time
# (src/dictate-recogniser.h), from this directory first
library_dir = get_option('prefix') / 'lib' / 'vibeos-dictate'

resources = gnome.compile_resources('dictate-resources', 'src/dictate.gresource.xml', source_dir: ['src', 'data'])
# the casing of what was heard: shared by the app and its test
text = static_library('text', 'src/dictate-text.c', dependencies: dependency('glib-2.0'))

cc = meson.get_compiler('c')
# A language's model downloaded (dictate-download.c): libsoup for the files, libarchive for Vosk's zips.
#
# src/ is the speech code Vibe (apps/vibe) and Navi build in too, from here: the engine and its recognisers, the models
# and their downloads with the language list, the environment's notices, the casing, and where a voice is
# (dictate-voice-find.c). Dictate never takes turns, so it is built with dictate-vad-none.c (no voice activity
# detector, no ONNX Runtime); the others with dictate-vad.c.
download_deps = [dependency('glib-2.0'), dependency('gio-2.0'), dependency('libsoup-3.0'), dependency('libarchive')]
download_sources = ['src/dictate-download.c', 'src/dictate-download-dialog.c', 'src/dictate-voice-find.c',
                    'src/dictate-models.c', 'src/dictate-pk.c', 'src/dictate-package.c']

executable('vibeos-dictate', 'src/dictate-main.c', 'src/dictate-window.c', 'src/dictate-mic.c',
           'src/dictate-engine.c', 'src/dictate-moonshine.c', 'src/dictate-vosk.c', 'src/dictate-vad-none.c',
           'src/dictate-gst.c', 'src/dictate-env.c', download_sources, resources,
           link_with: text, install: true,
           c_args: ['-DGETTEXT_PACKAGE="vibeos-dictate"',
                    '-DLOCALEDIR="@0@"'.format(get_option('prefix') / get_option('localedir')),
                    '-DLIBRARY_DIR="@0@"'.format(library_dir), '-DBINDIR="@0@"'.format(bindir)],
           dependencies: [dependency('gtk4', version: '>= 4.14'), dependency('vibeos-1'), dependency('spongy-gtk-1'),
                          dependency('gstreamer-1.0'), dependency('gstreamer-app-1.0'), dependency('json-glib-1.0'),
                          dependency('libpulse-mainloop-glib'), cc.find_library('m'), cc.find_library('dl')]
                          + download_deps)

configure_file(input: 'data/vibeos.Dictate.service.in', output: 'vibeos.Dictate.service',
               configuration: configuration_data({'bindir': bindir}), install_dir: datadir / 'dbus-1/services')
i18n.merge_file(input: 'data/vibeos.Dictate.desktop.in', output: 'vibeos.Dictate.desktop', type: 'desktop',
                po_dir: 'po', install: true, install_dir: datadir / 'applications')
install_data('data/vibeos.Dictate.svg', install_dir: datadir / 'icons/hicolor/scalable/apps')
# the language, and Vibe's settings beside it (Vibe installs the same file: either app has it, and the packages put it
# in vibeos-speech-common)
install_data('data/vibeos.Dictate.gschema.xml', install_dir: datadir / 'glib-2.0/schemas')
gnome.post_install(glib_compile_schemas: true, gtk_update_icon_cache: true, update_desktop_database: true)

test('text', executable('test-text', 'tests/test-text.c', include_directories: 'src', link_with: text,
                        dependencies: dependency('glib-2.0')))
# what a download unpacks and removes (archives made by the test, nothing fetched), and the table of packs
test('download', executable('test-download', 'tests/test-download.c', 'src/dictate-download.c',
                            include_directories: 'src', c_args: '-DGETTEXT_PACKAGE="vibeos-dictate"',
                            dependencies: download_deps))

# a language's packs fetched for real, as the app fetches them (not run by meson test: it needs the network)
executable('download-try', 'tests/download-try.c', 'src/dictate-download.c', 'src/dictate-models.c',
           'src/dictate-pk.c', 'src/dictate-package.c',
           include_directories: 'src', c_args: '-DGETTEXT_PACKAGE="vibeos-dictate"', dependencies: download_deps)

# the translations, and their checks
subdir('po')
