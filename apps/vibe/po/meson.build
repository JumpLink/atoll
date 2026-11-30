# Vibe's translations: po/LANG.po for each language in LINGUAS, brought up to date with the sources by
#   tools/i18n/update-po.py apps/vibe
# They hold the strings of Dictate's speech code that Vibe builds in (po/POTFILES.in's ../dictate/src files) too.
# Vibe's spoken lines are read from the same catalogues by dictate-l10n.c, by their msgid (and context, or plural
# pair) in the language Vibe speaks. (meson's vibeos-vibe-update-po would guess changed strings from the old ones.)
# The test checks them.
# dictate_l10n_n: a plural pair looked up in the language Vibe speaks (dictate-l10n.h)
i18n.gettext('vibeos-vibe', preset: 'glib', args: ['--add-location=file', '--keyword=dictate_l10n_n:2,3',
                                                    '--flag=dictate_l10n_n:2:pass-c-format'])
test('po', find_program('python3'), args: ['-I', meson.project_source_root() / '../../tools/i18n/check-po.py',
                                           meson.project_source_root()],
     timeout: 300)  # it takes minutes in an emulated (qemu) arm64 build
