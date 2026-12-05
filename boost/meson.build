executable('input-boost', 'input-boost.c', install: true, install_dir: get_option('sbindir'))
# its functions against a fake sysfs in a temporary directory: no device, no root
test('input-boost', executable('input-boost-test', 'tests/input-boost-test.c'))
