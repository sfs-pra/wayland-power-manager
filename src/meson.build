locale_dir = join_paths(get_option('prefix'), 'share', 'locale')
gettext_cargs = [
  '-DGETTEXT_PACKAGE="@0@"'.format(meson.project_name()),
  '-DLOCALEDIR="@0@"'.format(locale_dir)
]

executable(
  'wayland-power-manager',
  ['main.c'],
  c_args: gettext_cargs,
  dependencies: [gtk_dep, gio_dep],
  install: true
)

executable(
  'wayland-powerd',
  ['wayland-powerd.c'],
  c_args: gettext_cargs,
  dependencies: [gio_dep],
  install: true
)
