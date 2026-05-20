project(
  'wayland-power-manager',
  'c',
  version: '0.1.0',
  default_options: ['warning_level=2', 'c_std=c11']
)

i18n = import('i18n')

gtk_dep = dependency('gtk+-3.0', version: '>=3.24')
gio_dep = dependency('gio-2.0')

subdir('data')
subdir('po')
subdir('src')
subdir('tests')
