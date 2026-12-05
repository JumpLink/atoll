# vibeos-sounds (debian/: vibeos-sounds): LineageOS's ringtones, notification sounds and alarm sounds, as files, in
# $datadir/sounds/vibeos/{ringtones,notifications,alarms}, with their names (index), and its lock screen's two sounds
# in $datadir/sounds/vibeos/ui (the shell's extension/locksound.js). README says where they come from;
# tools/lineage-sounds.py takes them and writes the index and SHA256SUMS. lib/vibeos-sounds.c, which the apps build
# in, lists them and resolves a sound setting to a file.
sounds_dir = get_option('datadir') / 'sounds' / 'vibeos'
foreach kind : ['ringtones', 'notifications', 'alarms', 'ui']
  install_subdir(kind, install_dir: sounds_dir)
endforeach
install_data('index', install_dir: sounds_dir)

# the files, the index and SHA256SUMS agree, and every file is the Ogg Vorbis file its name says
python3 = find_program('python3', required: false)
if python3.found()
  test('sounds-index', python3, args: ['-I', files('tools/lineage-sounds.py'), 'check', meson.current_source_dir()])
endif

# lib/vibeos-sounds.c on made-up data dirs (the lists, the names, the defaults, every fallback), and on these files
sounds_test = executable('test-vibeos-sounds', 'tests/test-vibeos-sounds.c', 'lib/vibeos-sounds.c',
  include_directories: include_directories('lib'), dependencies: dependency('gio-2.0'))
test('sounds-lib', sounds_test)
test('sounds-lib-real', sounds_test, args: ['--real', meson.current_source_dir()])
