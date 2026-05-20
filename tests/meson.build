python3 = find_program('python3')

test(
  'i18n-ru-complete',
  python3,
  args: [files('check_ru_po.py'), meson.project_source_root()],
)

test(
  'diagnostics-debug-gating',
  python3,
  args: [files('check_debug_diagnostics.py'), meson.project_source_root()],
)
