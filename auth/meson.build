executable('vibeos-auth', 'vibeos-auth.c', dependencies: cc.find_library('pam'), install: true,
           install_dir: get_option('libexecdir'))

# The screen lock's Swipe as root keeps it, the group vibeos-swipe (vibeos-set-screen-lock.c): the helper Settings runs
# through pkexec to change it, its polkit action and rule (no prompt for the active local session only), the rule that
# asks nothing to install or uninstall with Swipe (data/45-vibeos-swipe.rules), and the one-time migration of a Swipe
# that was the user's own setting (vibeos-swipe-migrate, from vibeos-daemons' postinst)
set_screen_lock = executable('vibeos-set-screen-lock', 'vibeos-set-screen-lock.c', dependencies: cc.find_library('pam'),
                             install: true, install_dir: get_option('libexecdir'))
policy = configuration_data()
policy.set('libexecdir', get_option('prefix') / get_option('libexecdir'))
configure_file(input: 'data/org.vibeos.set-screen-lock.policy.in', output: 'org.vibeos.set-screen-lock.policy',
               configuration: policy, install_dir: get_option('datadir') / 'polkit-1' / 'actions')
install_data('data/45-vibeos-swipe.rules', 'data/50-vibeos-set-screen-lock.rules',
             install_dir: get_option('datadir') / 'polkit-1' / 'rules.d')
install_data('vibeos-swipe-migrate', install_dir: get_option('libexecdir'), install_mode: 'rwxr-xr-x')

# the two rules as polkitd runs them, against stand-ins of its subjects, and every org.vibeos.* policy in the tree
# against the Swipe rule (tests/swipe-rules.js); node (the build has it for TypeScript) or gjs
js = find_program('node', 'nodejs', 'gjs', required: false)
if js.found()
  test('swipe-rules', js, args: [files('tests/swipe-rules.js'), meson.current_source_dir() / 'data',
                                 meson.project_source_root()])
endif
# the helper and the migration for real, in a user and mount namespace with an /etc of the test's own (skipped where
# unshare cannot make one)
test('set-screen-lock', find_program('sh'),
     args: [files('tests/set-screen-lock.sh'), set_screen_lock, files('vibeos-swipe-migrate')], timeout: 120)
