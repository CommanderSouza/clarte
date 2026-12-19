project('clarte', 'c', 'cpp',
  version : '0.1.1',
  license: 'GPL-3.0-or-later',
  meson_version: '>=1.3',
  default_options: ['cpp_std=c++23', 'warning_level=2', 'buildtype=release'],
)

add_project_arguments('-Wno-missing-field-initializers', language: 'cpp')

toolkit = subproject('luciole')
asset_install_dir = get_option('datadir') / 'clarte' / 'assets'
subdir('assets/fonts')

app_id = 'local.clarte.Calculator'
conf = configuration_data()
conf.set_quoted('CLARTE_VERSION', meson.project_version())
conf.set_quoted('CLARTE_APP_ID', app_id)
conf.set_quoted('CLARTE_INSTALL_ASSETS_DIR', get_option('prefix') / asset_install_dir)
configure_file(output: 'clarte_config.h', configuration: conf)

qalculate = dependency('libqalculate', version: '>=5.5')
engine_lib = static_library('clarte-engine', 'src/engine.cpp', dependencies: qalculate)
engine_dep = declare_dependency(link_with: engine_lib, include_directories: include_directories('src'),
  dependencies: qalculate)

executable('clarte',
  ['src/main.cpp', 'src/window.cpp', 'src/keypads.cpp', 'src/history.cpp', 'src/settings.cpp', 'src/clipboard.cpp'],
  dependencies: [
    toolkit.get_variable('clarte_ui_dep'), engine_dep,
    dependency('gio-2.0'), dependency('sqlite3'), dependency('nlohmann_json'),
  ],
  install: true,
)

# Tests run with a private home inside the build directory, so they never read or
# change the real history, settings or libqalculate files.
test_home = meson.current_build_dir() / 'test-home'
test_env = environment({
  'HOME': test_home,
  'XDG_CONFIG_HOME': test_home / 'config',
  'XDG_DATA_HOME': test_home / 'data',
  'XDG_STATE_HOME': test_home / 'state',
  'XDG_CACHE_HOME': test_home / 'cache',
})
test('calculator expressions', executable('engine-test', 'tests/engine.cpp', dependencies: engine_dep),
  env: test_env)
test('settings round-trip', executable('settings-test', 'tests/settings.cpp', 'src/settings.cpp',
  include_directories: include_directories('src'),
  dependencies: [dependency('glib-2.0'), dependency('nlohmann_json')]), env: test_env)
test('history', executable('history-test', 'tests/history.cpp', 'src/history.cpp',
  include_directories: include_directories('src'),
  dependencies: [dependency('glib-2.0'), dependency('sqlite3')]), env: test_env)
test('editing helpers', executable('editing-test', 'tests/editing.cpp',
  include_directories: include_directories('src')), env: test_env)

install_data('assets/' + app_id + '.desktop', install_dir: get_option('datadir') / 'applications')
install_data('assets/' + app_id + '.svg', install_dir: get_option('datadir') / 'icons/hicolor/scalable/apps')
install_data('LICENSE', 'LICENSE.clipboard', toolkit.get_variable('luciole_license'),
  rename: ['LICENSE', 'LICENSE.clipboard', 'LICENSE.luciole'],
  install_dir: get_option('datadir') / 'licenses/clarte',
)
