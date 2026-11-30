# Dictate's translations: po/LANG.po for each language in LINGUAS, brought up to date with the sources by
#   tools/i18n/update-po.py apps/dictate
# (meson's vibeos-dictate-update-po would guess changed strings from the old ones.) The test checks them. Vibe has a
# domain of its own (apps/vibe/po), with the strings of the speech code it builds in from here as well.
i18n.gettext('vibeos-dictate', preset: 'glib', args: ['--add-location=file'])
test('po', find_program('python3'), args: ['-I', meson.project_source_root() / '../../tools/i18n/check-po.py',
                                           meson.project_source_root()],
     timeout: 300)  # it takes minutes in an emulated (qemu) arm64 build
