project('@APP_ID@', 'c', version: '0.1.0', meson_version: '>= 1.0',
        default_options: ['warning_level=2', 'c_std=gnu11', 'buildtype=release'])
add_project_arguments('-DAPP_ID="@APP_ID@"', '-Wno-unused-parameter', language: 'c')

datadir = get_option('prefix') / get_option('datadir')

subdir('src')

install_data('data/@APP_ID@.desktop', install_dir: datadir / 'applications')
install_data('data/@APP_ID@.metainfo.xml', install_dir: datadir / 'metainfo')
install_data('data/@APP_ID@.svg', install_dir: datadir / 'icons/hicolor/scalable/apps')
