#include <gtk/gtk.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <libintl.h>
#include <locale.h>

#include <errno.h>
#include <math.h>

#define _(String) gettext (String)

#ifndef GETTEXT_PACKAGE
#define GETTEXT_PACKAGE "wayland-power-manager"
#endif

#ifndef LOCALEDIR
#define LOCALEDIR "/usr/share/locale"
#endif

typedef struct {
  GtkWidget *window;
  GtkWidget *lock_cmd_entry;
  GtkWidget *low_cmd_entry;
  GtkWidget *critical_cmd_entry;
  GtkWidget *profile_combo;
  GtkWidget *power_source_label;

  GtkWidget *ac_idle_spin;
  GtkWidget *ac_action_combo;
  GtkWidget *bat_idle_spin;
  GtkWidget *bat_action_combo;

  GtkWidget *system_sleep_action_combo;
  GtkWidget *system_sleep_action_combo_ac;
  GtkWidget *system_inactive_scale;
  GtkWidget *system_inactive_scale_ac;
  GtkWidget *system_lock_on_sleep_check;
  GtkWidget *system_low_level_spin;
  GtkWidget *system_low_action_combo;
  GtkWidget *system_critical_level_spin;
  GtkWidget *system_critical_action_combo;

  GtkWidget *lid_action_combo;
  GtkWidget *lid_action_combo_ac;
  GtkWidget *power_key_action_combo;
  GtkWidget *suspend_key_action_combo;

  GtkWidget *status_label;
  GtkWidget *logind_pending_label;
  GtkWidget *apply_button;
  GtkWidget *hibernate_unavailable_label;
  GtkWidget *hibernate_unavailable_row_label;

  GtkWidget *system_inactive_hint_label;
  GtkWidget *system_inactive_hint_label_ac;
  GtkWidget *screen_timeout_scale_bat;
  GtkWidget *screen_timeout_hint_bat;
  GtkWidget *screen_dim_percent_scale_bat;
  GtkWidget *screen_dim_percent_hint_bat;
  GtkWidget *screen_dim_timeout_scale_bat;
  GtkWidget *screen_dim_timeout_hint_bat;
  GtkWidget *screen_settings_switch_bat;
  GtkWidget *screen_timeout_scale_ac;
  GtkWidget *screen_timeout_hint_ac;
  GtkWidget *screen_dim_percent_scale_ac;
  GtkWidget *screen_dim_percent_hint_ac;
  GtkWidget *screen_dim_timeout_scale_ac;
  GtkWidget *screen_dim_timeout_hint_ac;
  GtkWidget *screen_settings_switch_ac;

  GtkWidget *system_mode_tabs;
  GtkWidget *screen_mode_tabs;
  gint default_mode_page;

  GtkListStore *devices_store;
  GtkWidget *devices_tree;
  GtkWidget *device_value_name;
  GtkWidget *device_value_type;
  GtkWidget *device_value_power;
  GtkWidget *device_value_model;
  GtkWidget *device_value_technology;
  GtkWidget *device_value_level;
  GtkWidget *device_value_full_design;
  GtkWidget *device_value_full;
  GtkWidget *device_value_rate;
  GtkWidget *device_value_voltage;
  GtkWidget *device_value_serial;

  GtkWidget *diag_status_swayidle;
  GtkWidget *diag_status_powerd;
  GtkWidget *diag_open_settings_btn;
  GtkWidget *diag_open_swayidle_btn;
  GtkWidget *diag_open_runtime_btn;
  GtkWidget *diag_path_settings;
  GtkWidget *diag_path_swayidle;
  GtkWidget *diag_path_runtime;
  GtkWidget *diag_errors_view;

  GList *alert_widgets;
  GList *lid_widgets;

  gchar *last_op_title;
  gchar *last_op_body;

  gboolean can_hibernate;
  gboolean hibernate_check_known;
  gboolean can_hybrid_sleep;
  gboolean hybrid_sleep_check_known;
  gboolean debug_mode;
  gboolean status_toggle_runtime;
} AppWidgets;

static gboolean thresholds_are_valid (AppWidgets *w);
static void update_threshold_validation_ui (AppWidgets *w);
static void diagnostics_refresh (AppWidgets *w);
static void set_status (AppWidgets *w, const gchar *message);

static void
set_diagnostics_open_path (GtkWidget *button,
                           const gchar *path)
{
  if (button == NULL)
    return;

  g_object_set_data_full (G_OBJECT (button), "diag-open-path", g_strdup (path), g_free);
  gtk_widget_set_tooltip_text (button, path);
}

static void
diagnostics_open_path_clicked (GtkButton *button,
                               gpointer user_data)
{
  AppWidgets *w = user_data;
  const gchar *path = g_object_get_data (G_OBJECT (button), "diag-open-path");

  if (path == NULL || *path == '\0') {
    set_status (w, _("Path is not available yet."));
    return;
  }

  if (!g_file_test (path, G_FILE_TEST_EXISTS)) {
    g_autofree gchar *msg = g_strdup_printf (_("File not found: %s"), path);
    set_status (w, msg);
    return;
  }

  g_autoptr(GFile) file = g_file_new_for_path (path);
  g_autofree gchar *uri = g_file_get_uri (file);
  g_autoptr(GError) error = NULL;

  if (!g_app_info_launch_default_for_uri (uri, NULL, &error)) {
    set_status (w, error != NULL ? error->message : _("Failed to open file."));
    return;
  }

  set_status (w, _("File opened in default editor."));
}

static void
extract_debug_flag (gint *argc,
                    gchar ***argv,
                    gboolean *debug_mode)
{
  gint write_i = 1;

  *debug_mode = FALSE;
  for (gint read_i = 1; read_i < *argc; read_i++) {
    if (g_strcmp0 ((*argv)[read_i], "-d") == 0 ||
        g_strcmp0 ((*argv)[read_i], "--debug") == 0) {
      *debug_mode = TRUE;
      continue;
    }

    (*argv)[write_i++] = (*argv)[read_i];
  }

  *argc = write_i;
  (*argv)[write_i] = NULL;
}

static gchar *
get_app_config_path (void)
{
  return g_build_filename (g_get_user_config_dir (), "wayland-power-manager", "settings.ini", NULL);
}

static gchar *
get_swayidle_config_path (void)
{
  return g_build_filename (g_get_user_config_dir (), "swayidle", "config", NULL);
}

static gchar *
get_logind_dropin_path (void)
{
  return g_build_filename (g_get_user_config_dir (),
                           "wayland-power-manager",
                           "logind",
                           "50-wayland-power-manager.conf",
                           NULL);
}

static gchar *
get_runtime_state_path (void)
{
  return g_build_filename (g_get_user_config_dir (), "wayland-power-manager", "runtime-state.ini", NULL);
}

static gchar *
build_runtime_status_message (void)
{
  g_autoptr(GKeyFile) key = g_key_file_new ();
  g_autofree gchar *path = get_runtime_state_path ();

  if (!g_key_file_load_from_file (key, path, G_KEY_FILE_NONE, NULL)) {
    return g_strdup (_("Runtime: no data (check wayland-powerd.service)"));
  }

  g_autofree gchar *runtime_profile = g_key_file_get_string (key, "runtime", "active_profile", NULL);
  g_autofree gchar *configured_profile = g_key_file_get_string (key, "runtime", "configured_profile", NULL);
  g_autofree gchar *source = g_key_file_get_string (key, "runtime", "source", NULL);
  g_autofree gchar *updated = g_key_file_get_string (key, "runtime", "updated_local", NULL);
  gboolean alerts_enabled = TRUE;

  if (g_key_file_has_key (key, "runtime", "battery_alerts_enabled", NULL))
    alerts_enabled = g_key_file_get_boolean (key, "runtime", "battery_alerts_enabled", NULL);

  if (runtime_profile == NULL)
    runtime_profile = g_strdup ("unknown");
  if (configured_profile == NULL)
    configured_profile = g_strdup ("auto");
  if (source == NULL)
    source = g_strdup ("n/a");
  if (updated == NULL)
    updated = g_strdup ("-");

  const gchar *runtime_short = g_strcmp0 (runtime_profile, "battery") == 0 ? "Battery" :
                               (g_strcmp0 (runtime_profile, "ac") == 0 ? "AC" : runtime_profile);
  g_autofree gchar *time_short = g_strdup (updated);

  if (time_short != NULL && strlen (time_short) >= 5)
    time_short[5] = '\0';

  return g_strdup_printf (
    _("Runtime: %s %s. %s(%s). Alerts: %s"),
    source,
    time_short != NULL ? time_short : "--:--",
    runtime_short,
    configured_profile,
    alerts_enabled ? "wayland-powerd" : "batticonplus");
}

static void
set_status (AppWidgets *w,
            const gchar *message)
{
  if (message == NULL || *message == '\0') {
    gtk_widget_hide (w->status_label);
    gtk_label_set_text (GTK_LABEL (w->status_label), "");
    return;
  }

  gtk_label_set_text (GTK_LABEL (w->status_label), message);
  gtk_widget_show (w->status_label);
}

static void
set_last_operation_log (AppWidgets *w,
                        const gchar *title,
                        const gchar *body)
{
  g_free (w->last_op_title);
  g_free (w->last_op_body);
  w->last_op_title = g_strdup (title != NULL ? title : "Operation");
  w->last_op_body = g_strdup (body != NULL ? body : "No data");
}

static gboolean
logind_can_method (const gchar *method_name,
                   gboolean *available,
                   GError **error)
{
  g_autoptr(GDBusConnection) conn = NULL;
  g_autoptr(GVariant) reply = NULL;
  const gchar *result = NULL;

  conn = g_bus_get_sync (G_BUS_TYPE_SYSTEM, NULL, error);
  if (conn == NULL)
    return FALSE;

  reply = g_dbus_connection_call_sync (conn,
                                       "org.freedesktop.login1",
                                       "/org/freedesktop/login1",
                                       "org.freedesktop.login1.Manager",
                                       method_name,
                                       NULL,
                                       G_VARIANT_TYPE ("(s)"),
                                       G_DBUS_CALL_FLAGS_NONE,
                                       -1,
                                       NULL,
                                       error);
  if (reply == NULL)
    return FALSE;

  g_variant_get (reply, "(&s)", &result);
  *available = (g_strcmp0 (result, "yes") == 0 || g_strcmp0 (result, "challenge") == 0);
  return TRUE;
}

static void
detect_power_capabilities (AppWidgets *w)
{
  gboolean can_hibernate = TRUE;
  gboolean can_hybrid_sleep = TRUE;
  g_autoptr(GError) error = NULL;

  w->can_hibernate = TRUE;
  w->hibernate_check_known = FALSE;
  w->can_hybrid_sleep = TRUE;
  w->hybrid_sleep_check_known = FALSE;

  if (logind_can_method ("CanHibernate", &can_hibernate, &error)) {
    w->can_hibernate = can_hibernate;
    w->hibernate_check_known = TRUE;
  } else if (error != NULL) {
    g_autofree gchar *msg = g_strdup_printf ("Hibernate capability check unavailable: %s", error->message);
    set_last_operation_log (w, "Power capability check", msg);
    g_clear_error (&error);
  }

  if (logind_can_method ("CanHybridSleep", &can_hybrid_sleep, &error)) {
    w->can_hybrid_sleep = can_hybrid_sleep;
    w->hybrid_sleep_check_known = TRUE;
  } else if (error != NULL) {
    g_autofree gchar *msg = g_strdup_printf ("Hybrid sleep capability check unavailable: %s", error->message);
    set_last_operation_log (w, "Power capability check", msg);
  }
}

static gboolean
save_settings_from_ui (AppWidgets *w,
                       GError **error);

static gboolean
generate_logind_dropin_from_ui (AppWidgets *w,
                                GError **error);

static gboolean
run_logind_apply (AppWidgets *w,
                  gboolean reboot_now);

static void
refresh_power_source (AppWidgets *w,
                      gboolean update_profile);

static void
detect_power_capabilities (AppWidgets *w);

static const gchar *
get_combo_id_or_fallback (GtkComboBox *combo,
                          const gchar *fallback);

static void
update_slider_hints (AppWidgets *w);

static void
update_screen_tab_sensitivity (AppWidgets *w);

static gint
get_system_inactive_timeout (AppWidgets *w)
{
  gint mins = (gint) gtk_range_get_value (GTK_RANGE (w->system_inactive_scale));
  if (mins <= 0)
    return 0;

  return mins * 60;
}

static const gchar *
get_system_sleep_action (AppWidgets *w)
{
  return get_combo_id_or_fallback (GTK_COMBO_BOX (w->system_sleep_action_combo), "suspend");
}

static gboolean
write_text_file (const gchar *path,
                 const gchar *contents,
                 GError **error)
{
  g_autofree gchar *dir = g_path_get_dirname (path);

  if (g_mkdir_with_parents (dir, 0700) != 0) {
    g_set_error (error,
                 G_FILE_ERROR,
                 g_file_error_from_errno (errno),
                 "Failed to create directory: %s",
                 dir);
    return FALSE;
  }

  return g_file_set_contents (path, contents, -1, error);
}

static gchar *
read_sysfs_trimmed (const gchar *path)
{
  g_autofree gchar *contents = NULL;

  if (!g_file_get_contents (path, &contents, NULL, NULL))
    return NULL;

  g_strstrip (contents);
  return g_steal_pointer (&contents);
}

static gchar *
read_power_supply_attr (const gchar *dev,
                        const gchar *attr)
{
  g_autofree gchar *path = g_build_filename ("/sys/class/power_supply", dev, attr, NULL);
  return read_sysfs_trimmed (path);
}

static void
set_value_or_dash (GtkWidget *label,
                   const gchar *text)
{
  gtk_label_set_text (GTK_LABEL (label), (text != NULL && *text != '\0') ? text : "-" );
}

static gchar *
format_uwh_to_wh (const gchar *micro_value)
{
  if (micro_value == NULL)
    return NULL;

  gchar *end = NULL;
  gint64 raw = g_ascii_strtoll (micro_value, &end, 10);
  if (end == micro_value)
    return NULL;

  return g_strdup_printf ("%.1f Wh", raw / 1000000.0);
}

static gchar *
format_uw_to_w (const gchar *micro_value)
{
  if (micro_value == NULL)
    return NULL;

  gchar *end = NULL;
  gint64 raw = g_ascii_strtoll (micro_value, &end, 10);
  if (end == micro_value)
    return NULL;

  return g_strdup_printf ("%.1f W", raw / 1000000.0);
}

static gchar *
format_uv_to_v (const gchar *micro_value)
{
  if (micro_value == NULL)
    return NULL;

  gchar *end = NULL;
  gint64 raw = g_ascii_strtoll (micro_value, &end, 10);
  if (end == micro_value)
    return NULL;

  return g_strdup_printf ("%.1f V", raw / 1000000.0);
}

static void
update_device_details (AppWidgets *w,
                       const gchar *dev)
{
  g_autofree gchar *type = read_power_supply_attr (dev, "type");
  g_autofree gchar *status = read_power_supply_attr (dev, "status");
  g_autofree gchar *manufacturer = read_power_supply_attr (dev, "manufacturer");
  g_autofree gchar *model = read_power_supply_attr (dev, "model_name");
  g_autofree gchar *technology = read_power_supply_attr (dev, "technology");
  g_autofree gchar *capacity = read_power_supply_attr (dev, "capacity");
  g_autofree gchar *energy_full_design = read_power_supply_attr (dev, "energy_full_design");
  g_autofree gchar *energy_full = read_power_supply_attr (dev, "energy_full");
  g_autofree gchar *power_now = read_power_supply_attr (dev, "power_now");
  g_autofree gchar *voltage_now = read_power_supply_attr (dev, "voltage_now");
  g_autofree gchar *serial = read_power_supply_attr (dev, "serial_number");
  g_autofree gchar *online = read_power_supply_attr (dev, "online");

  g_autofree gchar *display_name = NULL;
  g_autofree gchar *display_type = NULL;
  g_autofree gchar *display_power = NULL;
  g_autofree gchar *display_model = NULL;
  g_autofree gchar *display_level = NULL;
  g_autofree gchar *display_full_design = format_uwh_to_wh (energy_full_design);
  g_autofree gchar *display_full = format_uwh_to_wh (energy_full);
  g_autofree gchar *display_rate = format_uw_to_w (power_now);
  g_autofree gchar *display_voltage = format_uv_to_v (voltage_now);

  display_name = g_strdup_printf ("power_supply_%s", dev);
  display_type = g_strdup (g_strcmp0 (type, "Battery") == 0 ? "Battery" : (type != NULL ? type : "-"));

  if (online != NULL)
    display_power = g_strdup (g_strcmp0 (online, "1") == 0 ? "Yes" : "No");
  else if (g_strcmp0 (status, "Charging") == 0 || g_strcmp0 (status, "Full") == 0)
    display_power = g_strdup ("Yes");
  else if (g_strcmp0 (status, "Discharging") == 0)
    display_power = g_strdup ("No");

  if (manufacturer != NULL && model != NULL)
    display_model = g_strdup_printf ("%s %s", manufacturer, model);
  else if (model != NULL)
    display_model = g_strdup (model);
  else if (manufacturer != NULL)
    display_model = g_strdup (manufacturer);

  if (capacity != NULL)
    display_level = g_strdup_printf ("%s%%", capacity);

  set_value_or_dash (w->device_value_name, display_name);
  set_value_or_dash (w->device_value_type, display_type);
  set_value_or_dash (w->device_value_power, display_power);
  set_value_or_dash (w->device_value_model, display_model);
  set_value_or_dash (w->device_value_technology, technology);
  set_value_or_dash (w->device_value_level, display_level);
  set_value_or_dash (w->device_value_full_design, display_full_design);
  set_value_or_dash (w->device_value_full, display_full);
  set_value_or_dash (w->device_value_rate, display_rate);
  set_value_or_dash (w->device_value_voltage, display_voltage);
  set_value_or_dash (w->device_value_serial, serial);
}

static void
devices_selection_changed (GtkTreeSelection *selection,
                           gpointer user_data)
{
  AppWidgets *w = user_data;
  GtkTreeIter iter;
  GtkTreeModel *model = NULL;

  if (!gtk_tree_selection_get_selected (selection, &model, &iter))
    return;

  g_autofree gchar *dev = NULL;
  gtk_tree_model_get (model, &iter, 1, &dev, -1);
  if (dev != NULL)
    update_device_details (w, dev);
}

static void
reload_devices (AppWidgets *w)
{
  g_autoptr(GDir) dir = g_dir_open ("/sys/class/power_supply", 0, NULL);
  const gchar *entry = NULL;
  gboolean first = TRUE;

  gtk_list_store_clear (w->devices_store);
  if (dir == NULL)
    return;

  while ((entry = g_dir_read_name (dir)) != NULL) {
    g_autofree gchar *type = read_power_supply_attr (entry, "type");
    g_autofree gchar *status = read_power_supply_attr (entry, "status");
    g_autofree gchar *model = read_power_supply_attr (entry, "model_name");
    g_autofree gchar *online = read_power_supply_attr (entry, "online");
    g_autofree gchar *title = NULL;
    g_autofree gchar *subtitle = NULL;
    g_autofree gchar *markup = NULL;
    GtkTreeIter iter;

    if (model != NULL && *model != '\0')
      title = g_strdup (model);
    else
      title = g_strdup (entry);

    if (status != NULL)
      subtitle = g_strdup (status);
    else if (online != NULL)
      subtitle = g_strdup (g_strcmp0 (online, "1") == 0 ? "Connected to AC" : "Disconnected from AC");
    else if (type != NULL)
      subtitle = g_strdup (type);
    else
      subtitle = g_strdup ("Device");

    markup = g_strdup_printf ("<b>%s</b>\n%s", title, subtitle);

    gtk_list_store_append (w->devices_store, &iter);
    gtk_list_store_set (w->devices_store, &iter,
                        0, markup,
                        1, entry,
                        -1);

    if (first) {
      GtkTreePath *path = gtk_tree_model_get_path (GTK_TREE_MODEL (w->devices_store), &iter);
      gtk_tree_view_set_cursor (GTK_TREE_VIEW (w->devices_tree), path, NULL, FALSE);
      gtk_tree_path_free (path);
      update_device_details (w, entry);
      first = FALSE;
    }
  }
}

static void
devices_refresh_clicked (GtkButton *button,
                         gpointer user_data)
{
  (void) button;
  AppWidgets *w = user_data;

  reload_devices (w);
  set_status (w, "Devices refreshed.");
  set_last_operation_log (w,
                          "Devices refresh",
                          "Device list reloaded from /sys/class/power_supply.");
}

static void
sync_power_source_label_from_profile (AppWidgets *w)
{
  const gchar *profile = get_combo_id_or_fallback (GTK_COMBO_BOX (w->profile_combo), "auto");

  if (g_strcmp0 (profile, "ac") == 0) {
    gtk_label_set_text (GTK_LABEL (w->power_source_label), "AC");
    return;
  }

  if (g_strcmp0 (profile, "battery") == 0) {
    gtk_label_set_text (GTK_LABEL (w->power_source_label), _("On battery"));
    return;
  }

  refresh_power_source (w, FALSE);
}

static void
profile_combo_changed (GtkComboBox *combo,
                       gpointer user_data)
{
  (void) combo;
  sync_power_source_label_from_profile ((AppWidgets *) user_data);
}

static void
slider_value_changed (GtkRange *range,
                      gpointer user_data)
{
  AppWidgets *w = user_data;

  (void) range;

  update_slider_hints (w);
}

static void
screen_switch_toggled (GObject *switch_obj,
                       GParamSpec *pspec,
                       gpointer user_data)
{
  (void) switch_obj;
  (void) pspec;
  update_screen_tab_sensitivity ((AppWidgets *) user_data);
}

static void
sleep_action_combo_changed (GtkComboBox *combo,
                            gpointer user_data)
{
  (void) combo;
  (void) user_data;
}

static void
lid_action_combo_changed (GtkComboBox *combo,
                          gpointer user_data)
{
  (void) combo;
  (void) user_data;
}

static GtkWidget *
make_idle_action_combo (AppWidgets *w,
                        const gchar *default_id)
{
  GtkWidget *combo = gtk_combo_box_text_new ();

  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), "nothing", _("Do nothing"));
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), "lock", _("Lock screen"));
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), "suspend", _("Suspend"));
  if (!w->hibernate_check_known || w->can_hibernate)
    gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), "hibernate", _("Hibernate"));
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), "poweroff", _("Power off"));

  gtk_combo_box_set_active_id (GTK_COMBO_BOX (combo), default_id);
  return combo;
}

static GtkWidget *
make_logind_action_combo (AppWidgets *w,
                          const gchar *default_id)
{
  GtkWidget *combo = gtk_combo_box_text_new ();

  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), "ignore", _("Ignore"));
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), "lock", _("Lock"));
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), "suspend", _("Suspend"));
  if (!w->hibernate_check_known || w->can_hibernate)
    gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), "hibernate", _("Hibernate"));
  if (!w->hybrid_sleep_check_known || w->can_hybrid_sleep)
    gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), "hybrid-sleep", _("Hybrid sleep"));
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), "poweroff", _("Power off"));
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), "reboot", _("Reboot"));

  gtk_combo_box_set_active_id (GTK_COMBO_BOX (combo), default_id);
  return combo;
}

static GtkWidget *
make_lid_action_combo (AppWidgets *w,
                       const gchar *default_id)
{
  GtkWidget *combo = gtk_combo_box_text_new ();

  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), "ignore", _("Ignore"));
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), "lock", _("Lock"));
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), "suspend", _("Suspend"));
  if (!w->hibernate_check_known || w->can_hibernate)
    gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), "hibernate", _("Hibernate"));
  if (!w->hybrid_sleep_check_known || w->can_hybrid_sleep)
    gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), "hybrid-sleep", _("Hybrid sleep"));
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), "poweroff", _("Power off"));
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), "reboot", _("Reboot"));

  gtk_combo_box_set_active_id (GTK_COMBO_BOX (combo), default_id);
  return combo;
}

static void
set_combo_id_with_fallback (GtkComboBox *combo,
                            const gchar *id,
                            const gchar *fallback)
{
  if (id == NULL || *id == '\0')
    id = fallback;

  if (!gtk_combo_box_set_active_id (combo, id))
    gtk_combo_box_set_active_id (combo, fallback);
}

static const gchar *
get_combo_id_or_fallback (GtkComboBox *combo,
                          const gchar *fallback)
{
  const gchar *id = gtk_combo_box_get_active_id (combo);
  return id != NULL ? id : fallback;
}

static gboolean
get_dbus_bool_property (GBusType bus_type,
                        const gchar *bus_name,
                        const gchar *object_path,
                        const gchar *interface_name,
                        const gchar *property_name,
                        gboolean *out_value,
                        GError **error)
{
  g_autoptr(GDBusConnection) conn = NULL;
  g_autoptr(GVariant) reply = NULL;
  g_autoptr(GVariant) value = NULL;

  conn = g_bus_get_sync (bus_type, NULL, error);
  if (conn == NULL)
    return FALSE;

  reply = g_dbus_connection_call_sync (conn,
                                       bus_name,
                                       object_path,
                                       "org.freedesktop.DBus.Properties",
                                       "Get",
                                       g_variant_new ("(ss)", interface_name, property_name),
                                       G_VARIANT_TYPE ("(v)"),
                                       G_DBUS_CALL_FLAGS_NONE,
                                       -1,
                                       NULL,
                                       error);
  if (reply == NULL)
    return FALSE;

  g_variant_get (reply, "(v)", &value);

  if (value != NULL && g_variant_is_of_type (value, G_VARIANT_TYPE_VARIANT)) {
    GVariant *inner = g_variant_get_variant (value);
    g_variant_unref (value);
    value = inner;
  }

  if (value == NULL || !g_variant_is_of_type (value, G_VARIANT_TYPE_BOOLEAN)) {
    g_set_error (error,
                 G_IO_ERROR,
                 G_IO_ERROR_INVALID_DATA,
                 "Property %s is not boolean",
                 property_name);
    return FALSE;
  }

  *out_value = g_variant_get_boolean (value);
  return TRUE;
}

static gboolean
has_battery_device (void)
{
  g_autoptr(GDir) dir = g_dir_open ("/sys/class/power_supply", 0, NULL);
  const gchar *entry = NULL;

  if (dir == NULL)
    return FALSE;

  while ((entry = g_dir_read_name (dir)) != NULL) {
    g_autofree gchar *path = g_build_filename ("/sys/class/power_supply", entry, "type", NULL);
    g_autofree gchar *type = NULL;

    if (!g_file_get_contents (path, &type, NULL, NULL))
      continue;

    g_strstrip (type);
    if (g_strcmp0 (type, "Battery") == 0)
      return TRUE;
  }

  return FALSE;
}

static gboolean
detect_on_battery_sysfs (gboolean *on_battery,
                         gchar **source)
{
  const gchar *power_supply_dir = "/sys/class/power_supply";
  g_autoptr(GDir) dir = NULL;
  const gchar *entry = NULL;
  gboolean found_online_supply = FALSE;
  gboolean any_online_supply = FALSE;
  gboolean found_battery = FALSE;
  gboolean battery_discharging = FALSE;
  gboolean battery_charging_or_full = FALSE;

  dir = g_dir_open (power_supply_dir, 0, NULL);
  if (dir == NULL)
    return FALSE;

  while ((entry = g_dir_read_name (dir)) != NULL) {
    g_autofree gchar *type_path = g_build_filename (power_supply_dir, entry, "type", NULL);
    g_autofree gchar *type_contents = NULL;

    if (!g_file_get_contents (type_path, &type_contents, NULL, NULL))
      continue;

    g_strstrip (type_contents);

    if (g_strcmp0 (type_contents, "Battery") == 0) {
      found_battery = TRUE;

      g_autofree gchar *status_path = g_build_filename (power_supply_dir, entry, "status", NULL);
      g_autofree gchar *status_contents = NULL;
      if (!g_file_get_contents (status_path, &status_contents, NULL, NULL))
        continue;

      g_strstrip (status_contents);
      if (g_ascii_strcasecmp (status_contents, "Discharging") == 0)
        battery_discharging = TRUE;
      else if (g_ascii_strcasecmp (status_contents, "Charging") == 0
               || g_ascii_strcasecmp (status_contents, "Full") == 0
               || g_ascii_strcasecmp (status_contents, "Not charging") == 0)
        battery_charging_or_full = TRUE;

      continue;
    }

    g_autofree gchar *online_path = g_build_filename (power_supply_dir, entry, "online", NULL);
    g_autofree gchar *online_contents = NULL;
    if (!g_file_get_contents (online_path, &online_contents, NULL, NULL))
      continue;

    found_online_supply = TRUE;
    g_strstrip (online_contents);
    if (g_strcmp0 (online_contents, "1") == 0 || g_ascii_strcasecmp (online_contents, "Y") == 0) {
      any_online_supply = TRUE;
      break;
    }
  }

  if (found_online_supply) {
    *on_battery = !any_online_supply;
    *source = g_strdup ("sysfs-online");
    return TRUE;
  }

  if (found_battery) {
    if (battery_discharging)
      *on_battery = TRUE;
    else if (battery_charging_or_full)
      *on_battery = FALSE;
    else
      *on_battery = FALSE;

    *source = g_strdup ("sysfs-battery");
    return TRUE;
  }

  return FALSE;
}

static gboolean
detect_on_battery (gboolean *on_battery,
                   gchar **source,
                   GError **error)
{
  (void) error;
  gboolean value = FALSE;
  g_autoptr(GError) local_error = NULL;

  if (get_dbus_bool_property (G_BUS_TYPE_SYSTEM,
                              "org.freedesktop.UPower",
                              "/org/freedesktop/UPower",
                              "org.freedesktop.UPower",
                              "OnBattery",
                              &value,
                              &local_error)) {
    *on_battery = value;
    *source = g_strdup ("UPower");
    return TRUE;
  }

  g_clear_error (&local_error);

  if (get_dbus_bool_property (G_BUS_TYPE_SYSTEM,
                              "org.freedesktop.login1",
                              "/org/freedesktop/login1",
                              "org.freedesktop.login1.Manager",
                              "OnExternalPower",
                              &value,
                              &local_error)) {
    *on_battery = !value;
    *source = g_strdup ("logind");
    return TRUE;
  }

  if (detect_on_battery_sysfs (on_battery, source)) {
    g_clear_error (&local_error);
    return TRUE;
  }

  g_clear_error (&local_error);
  *on_battery = FALSE;
  *source = g_strdup ("default-ac");
  return TRUE;
}

static const gchar *
idle_action_to_command (const gchar *action,
                        const gchar *lock_cmd)
{
  if (g_strcmp0 (action, "lock") == 0)
    return lock_cmd;
  if (g_strcmp0 (action, "suspend") == 0)
    return "systemctl suspend";
  if (g_strcmp0 (action, "hibernate") == 0)
    return "systemctl hibernate";
  if (g_strcmp0 (action, "poweroff") == 0)
    return "systemctl poweroff";
  return NULL;
}

static void
refresh_power_source (AppWidgets *w,
                      gboolean update_profile)
{
  gboolean on_battery = FALSE;
  g_autofree gchar *source = NULL;
  g_autoptr(GError) error = NULL;

  if (!detect_on_battery (&on_battery, &source, &error)) {
    gtk_label_set_text (GTK_LABEL (w->power_source_label), _("unknown"));
    if (update_profile)
      set_status (w, error != NULL ? error->message : _("Could not detect power source."));
    return;
  }

  if (update_profile)
    gtk_combo_box_set_active_id (GTK_COMBO_BOX (w->profile_combo), on_battery ? "battery" : "ac");

  gtk_label_set_text (GTK_LABEL (w->power_source_label),
                      on_battery ? _("On battery") : _("Connected to AC"));

  if (update_profile) {
    g_autofree gchar *msg = g_strdup_printf (_("Profile switched by auto-detection (%s)."), source);
    set_status (w, msg);
  }
}

static void
load_settings (AppWidgets *w)
{
  g_autoptr(GKeyFile) key = g_key_file_new ();
  g_autofree gchar *path = get_app_config_path ();

  gtk_entry_set_text (GTK_ENTRY (w->lock_cmd_entry), "swaylock -f");
  gtk_entry_set_text (GTK_ENTRY (w->low_cmd_entry), "notify-send \\\"Low battery\\\" \\\"Check power\\\"");
  gtk_entry_set_text (GTK_ENTRY (w->critical_cmd_entry), "notify-send \\\"Critical battery\\\" \\\"Action required\\\"");
  gtk_combo_box_set_active_id (GTK_COMBO_BOX (w->profile_combo), "auto");
  gtk_spin_button_set_value (GTK_SPIN_BUTTON (w->ac_idle_spin), 300);
  gtk_spin_button_set_value (GTK_SPIN_BUTTON (w->bat_idle_spin), 180);
  gtk_combo_box_set_active_id (GTK_COMBO_BOX (w->ac_action_combo), "suspend");
  gtk_combo_box_set_active_id (GTK_COMBO_BOX (w->bat_action_combo), "suspend");
  gtk_combo_box_set_active_id (GTK_COMBO_BOX (w->system_sleep_action_combo), "suspend");
  gtk_range_set_value (GTK_RANGE (w->system_inactive_scale), 10);
  gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (w->system_lock_on_sleep_check), TRUE);
  gtk_spin_button_set_value (GTK_SPIN_BUTTON (w->system_low_level_spin), 20);
  gtk_combo_box_set_active_id (GTK_COMBO_BOX (w->system_low_action_combo), "notify");
  gtk_spin_button_set_value (GTK_SPIN_BUTTON (w->system_critical_level_spin), 10);
  gtk_combo_box_set_active_id (GTK_COMBO_BOX (w->system_critical_action_combo), "notify");
  gtk_combo_box_set_active_id (GTK_COMBO_BOX (w->lid_action_combo), "suspend");
  gtk_combo_box_set_active_id (GTK_COMBO_BOX (w->lid_action_combo_ac), "suspend");
  gtk_combo_box_set_active_id (GTK_COMBO_BOX (w->power_key_action_combo), "poweroff");
  gtk_combo_box_set_active_id (GTK_COMBO_BOX (w->suspend_key_action_combo), "suspend");

  if (!g_key_file_load_from_file (key, path, G_KEY_FILE_NONE, NULL))
    return;

  g_autofree gchar *lock_cmd = g_key_file_get_string (key, "general", "lock_command", NULL);
  g_autofree gchar *low_cmd = g_key_file_get_string (key, "general", "low_battery_command", NULL);
  g_autofree gchar *critical_cmd = g_key_file_get_string (key, "general", "critical_battery_command", NULL);
  g_autofree gchar *profile = g_key_file_get_string (key, "general", "default_profile", NULL);
  g_autofree gchar *ac_action = g_key_file_get_string (key, "ac", "idle_action", NULL);
  g_autofree gchar *bat_action = g_key_file_get_string (key, "battery", "idle_action", NULL);
  g_autofree gchar *system_action = g_key_file_get_string (key, "system", "sleep_action", NULL);
  g_autofree gchar *system_action_bat = g_key_file_get_string (key, "system", "sleep_action_battery", NULL);
  g_autofree gchar *system_action_ac = g_key_file_get_string (key, "system", "sleep_action_ac", NULL);
  g_autofree gchar *low_action = g_key_file_get_string (key, "system", "low_action", NULL);
  g_autofree gchar *critical_action = g_key_file_get_string (key, "system", "critical_action", NULL);
  g_autofree gchar *lid_action = g_key_file_get_string (key, "logind", "lid_action", NULL);
  g_autofree gchar *lid_action_ac = g_key_file_get_string (key, "logind", "lid_action_ac", NULL);
  g_autofree gchar *power_action = g_key_file_get_string (key, "logind", "power_key_action", NULL);
  g_autofree gchar *suspend_action = g_key_file_get_string (key, "logind", "suspend_key_action", NULL);

  gint ac_idle = g_key_file_get_integer (key, "ac", "idle_timeout_sec", NULL);
  gint bat_idle = g_key_file_get_integer (key, "battery", "idle_timeout_sec", NULL);
  gint system_idle = g_key_file_get_integer (key, "system", "inactive_timeout_sec", NULL);
  gint system_idle_bat = g_key_file_get_integer (key, "system", "inactive_timeout_sec_battery", NULL);
  gint system_idle_ac = g_key_file_get_integer (key, "system", "inactive_timeout_sec_ac", NULL);
  gint low_level = g_key_file_get_integer (key, "system", "low_level_percent", NULL);
  gint critical_level = g_key_file_get_integer (key, "system", "critical_level_percent", NULL);

  if (lock_cmd != NULL)
    gtk_entry_set_text (GTK_ENTRY (w->lock_cmd_entry), lock_cmd);
  if (low_cmd != NULL)
    gtk_entry_set_text (GTK_ENTRY (w->low_cmd_entry), low_cmd);
  if (critical_cmd != NULL)
    gtk_entry_set_text (GTK_ENTRY (w->critical_cmd_entry), critical_cmd);

  set_combo_id_with_fallback (GTK_COMBO_BOX (w->profile_combo), profile, "auto");
  set_combo_id_with_fallback (GTK_COMBO_BOX (w->ac_action_combo), ac_action, "nothing");
  set_combo_id_with_fallback (GTK_COMBO_BOX (w->bat_action_combo), bat_action, "nothing");
  set_combo_id_with_fallback (GTK_COMBO_BOX (w->system_sleep_action_combo),
                              system_action_bat != NULL ? system_action_bat : system_action,
                              "suspend");
  set_combo_id_with_fallback (GTK_COMBO_BOX (w->system_sleep_action_combo_ac),
                              system_action_ac != NULL ? system_action_ac : (system_action_bat != NULL ? system_action_bat : system_action),
                              "suspend");
  set_combo_id_with_fallback (GTK_COMBO_BOX (w->system_low_action_combo), low_action, "notify");
  set_combo_id_with_fallback (GTK_COMBO_BOX (w->system_critical_action_combo), critical_action, "notify");
  set_combo_id_with_fallback (GTK_COMBO_BOX (w->lid_action_combo), lid_action, "suspend");
  set_combo_id_with_fallback (GTK_COMBO_BOX (w->lid_action_combo_ac), lid_action_ac != NULL ? lid_action_ac : lid_action, "suspend");
  set_combo_id_with_fallback (GTK_COMBO_BOX (w->power_key_action_combo), power_action, "poweroff");
  set_combo_id_with_fallback (GTK_COMBO_BOX (w->suspend_key_action_combo), suspend_action, "suspend");

  if (ac_idle > 0)
    gtk_spin_button_set_value (GTK_SPIN_BUTTON (w->ac_idle_spin), ac_idle);
  if (bat_idle > 0)
    gtk_spin_button_set_value (GTK_SPIN_BUTTON (w->bat_idle_spin), bat_idle);
  if (g_key_file_has_key (key, "system", "inactive_timeout_sec", NULL))
    gtk_range_set_value (GTK_RANGE (w->system_inactive_scale), MAX (0, (system_idle + 30) / 60));
  if (g_key_file_has_key (key, "system", "inactive_timeout_sec_battery", NULL))
    gtk_range_set_value (GTK_RANGE (w->system_inactive_scale), MAX (0, (system_idle_bat + 30) / 60));
  if (g_key_file_has_key (key, "system", "inactive_timeout_sec_ac", NULL))
    gtk_range_set_value (GTK_RANGE (w->system_inactive_scale_ac), MAX (0, (system_idle_ac + 30) / 60));
  if (low_level > 0)
    gtk_spin_button_set_value (GTK_SPIN_BUTTON (w->system_low_level_spin), low_level);
  if (critical_level > 0)
    gtk_spin_button_set_value (GTK_SPIN_BUTTON (w->system_critical_level_spin), critical_level);

  if (g_key_file_has_key (key, "system", "lock_on_sleep", NULL)) {
    gboolean lock_on_sleep = g_key_file_get_boolean (key, "system", "lock_on_sleep", NULL);
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (w->system_lock_on_sleep_check), lock_on_sleep);
  }

  if (g_key_file_has_key (key, "screen", "battery_enabled", NULL))
    gtk_switch_set_active (GTK_SWITCH (w->screen_settings_switch_bat),
                           g_key_file_get_boolean (key, "screen", "battery_enabled", NULL));
  if (g_key_file_has_key (key, "screen", "battery_timeout_min", NULL))
    gtk_range_set_value (GTK_RANGE (w->screen_timeout_scale_bat),
                         MAX (0, g_key_file_get_integer (key, "screen", "battery_timeout_min", NULL)));
  if (g_key_file_has_key (key, "screen", "battery_dim_percent", NULL))
    gtk_range_set_value (GTK_RANGE (w->screen_dim_percent_scale_bat),
                         CLAMP (g_key_file_get_integer (key, "screen", "battery_dim_percent", NULL), 1, 100));
  if (g_key_file_has_key (key, "screen", "battery_dim_timeout_min", NULL))
    gtk_range_set_value (GTK_RANGE (w->screen_dim_timeout_scale_bat),
                         MAX (0, g_key_file_get_integer (key, "screen", "battery_dim_timeout_min", NULL)));

  if (g_key_file_has_key (key, "screen", "ac_enabled", NULL))
    gtk_switch_set_active (GTK_SWITCH (w->screen_settings_switch_ac),
                           g_key_file_get_boolean (key, "screen", "ac_enabled", NULL));
  if (g_key_file_has_key (key, "screen", "ac_timeout_min", NULL))
    gtk_range_set_value (GTK_RANGE (w->screen_timeout_scale_ac),
                         MAX (0, g_key_file_get_integer (key, "screen", "ac_timeout_min", NULL)));
  if (g_key_file_has_key (key, "screen", "ac_dim_percent", NULL))
    gtk_range_set_value (GTK_RANGE (w->screen_dim_percent_scale_ac),
                         CLAMP (g_key_file_get_integer (key, "screen", "ac_dim_percent", NULL), 1, 100));
  if (g_key_file_has_key (key, "screen", "ac_dim_timeout_min", NULL))
    gtk_range_set_value (GTK_RANGE (w->screen_dim_timeout_scale_ac),
                         MAX (0, g_key_file_get_integer (key, "screen", "ac_dim_timeout_min", NULL)));
}

static gboolean
resolve_profile (AppWidgets *w,
                 gboolean *use_battery)
{
  const gchar *profile = get_combo_id_or_fallback (GTK_COMBO_BOX (w->profile_combo), "auto");

  if (g_strcmp0 (profile, "ac") == 0) {
    *use_battery = FALSE;
    return TRUE;
  }

  if (g_strcmp0 (profile, "battery") == 0) {
    *use_battery = TRUE;
    return TRUE;
  }

  gboolean on_battery = FALSE;
  g_autofree gchar *source = NULL;
  g_autoptr(GError) error = NULL;

  if (!detect_on_battery (&on_battery, &source, &error)) {
    set_status (w, error != NULL ? error->message : _("Could not detect power source for Auto profile."));
    return FALSE;
  }

  *use_battery = on_battery;
  gtk_label_set_text (GTK_LABEL (w->power_source_label),
                      on_battery ? _("On battery") : _("Connected to AC"));
  return TRUE;
}

static gboolean
generate_swayidle_config_from_ui (AppWidgets *w,
                                  GError **error)
{
  gboolean use_battery = FALSE;
  const gchar *profile = get_combo_id_or_fallback (GTK_COMBO_BOX (w->profile_combo), "auto");
  const gchar *lock_cmd = gtk_entry_get_text (GTK_ENTRY (w->lock_cmd_entry));
  gint low_level = gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (w->system_low_level_spin));
  const gchar *low_action = get_combo_id_or_fallback (GTK_COMBO_BOX (w->system_low_action_combo), "notify");
  gint critical_level = gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (w->system_critical_level_spin));
  const gchar *critical_action = get_combo_id_or_fallback (GTK_COMBO_BOX (w->system_critical_action_combo), "notify");
  gint idle_timeout = 0;
  const gchar *action = NULL;
  const gchar *action_cmd = idle_action_to_command (action, lock_cmd);
  GtkWidget *screen_timeout_scale = NULL;
  GtkWidget *screen_switch = NULL;
  gint screen_timeout_sec = 0;
  gboolean lock_on_sleep = gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (w->system_lock_on_sleep_check));

  g_autoptr(GString) conf = g_string_new ("# Generated by wayland-power-manager\n");
  g_autofree gchar *path = get_swayidle_config_path ();

  if (!resolve_profile (w, &use_battery)) {
    use_battery = g_strcmp0 (profile, "battery") == 0;
  }

  idle_timeout = ((gint) gtk_range_get_value (GTK_RANGE (use_battery ? w->system_inactive_scale : w->system_inactive_scale_ac))) * 60;
  action = get_combo_id_or_fallback (GTK_COMBO_BOX (use_battery ? w->system_sleep_action_combo : w->system_sleep_action_combo_ac), "suspend");
  action_cmd = idle_action_to_command (action, lock_cmd);

  g_string_append_printf (conf,
                          "# battery daemon: low=%d%%/%s critical=%d%%/%s\n",
                          low_level,
                          low_action,
                          critical_level,
                          critical_action);

  screen_timeout_scale = use_battery ? w->screen_timeout_scale_bat : w->screen_timeout_scale_ac;
  screen_switch = use_battery ? w->screen_settings_switch_bat : w->screen_settings_switch_ac;
  if (gtk_switch_get_active (GTK_SWITCH (screen_switch)))
    screen_timeout_sec = ((gint) gtk_range_get_value (GTK_RANGE (screen_timeout_scale))) * 60;

  if (idle_timeout <= 0) {
    g_string_append (conf, "timeout 2147483 'true'\n");
  } else if (action_cmd != NULL) {
    g_string_append_printf (conf, "timeout %d '%s'\n", idle_timeout, action_cmd);
  } else {
    g_string_append_printf (conf, "timeout %d 'true'\n", idle_timeout);
  }

  if (screen_timeout_sec > 0) {
    g_autofree gchar *wlopm = g_find_program_in_path ("wlopm");
    g_autofree gchar *swaymsg = g_find_program_in_path ("swaymsg");

    if (wlopm != NULL) {
      if (lock_on_sleep) {
        g_autofree gchar *off = g_strdup_printf ("sh -c \"%s >/dev/null 2>&1 & sleep 0.2; wlopm --off \\\"*\\\"\"",
                                                 lock_cmd);
        g_string_append_printf (conf,
                                "timeout %d '%s' resume 'wlopm --on \"*\"'\n",
                                screen_timeout_sec,
                                off);
      } else {
        g_string_append_printf (conf,
                                "timeout %d 'wlopm --off \"*\"' resume 'wlopm --on \"*\"'\n",
                                screen_timeout_sec);
      }
    } else if (swaymsg != NULL) {
      if (lock_on_sleep) {
        g_autofree gchar *off = g_strdup_printf ("sh -c \"%s >/dev/null 2>&1 & sleep 0.2; swaymsg \\\"output * dpms off\\\"\"",
                                                 lock_cmd);
        g_string_append_printf (conf,
                                "timeout %d '%s' resume 'swaymsg \"output * dpms on\"'\n",
                                screen_timeout_sec,
                                off);
      } else {
        g_string_append_printf (conf,
                                "timeout %d 'swaymsg \"output * dpms off\"' resume 'swaymsg \"output * dpms on\"'\n",
                                screen_timeout_sec);
      }
    } else {
      if (lock_on_sleep) {
        g_string_append_printf (conf,
                                "timeout %d 'sh -c \"%s >/dev/null 2>&1 & sleep 0.2; notify-send \\\"wayland-power-manager\\\" \\\"No DPMS tool found (install wlopm or swaymsg)\\\"\"'\n",
                                screen_timeout_sec,
                                lock_cmd);
      } else {
        g_string_append_printf (conf,
                                "timeout %d 'notify-send \"wayland-power-manager\" \"No DPMS tool found (install wlopm or swaymsg)\"'\n",
                                screen_timeout_sec);
      }
    }
  }

  if (lock_on_sleep)
    g_string_append_printf (conf, "before-sleep '%s'\n", lock_cmd);

  return write_text_file (path, conf->str, error);
}

static gboolean
generate_logind_dropin_from_ui (AppWidgets *w,
                                GError **error)
{
  const gchar *lid = get_combo_id_or_fallback (GTK_COMBO_BOX (w->lid_action_combo), "suspend");
  const gchar *lid_ac = get_combo_id_or_fallback (GTK_COMBO_BOX (w->lid_action_combo_ac), "suspend");
  const gchar *power = get_combo_id_or_fallback (GTK_COMBO_BOX (w->power_key_action_combo), "poweroff");
  const gchar *suspend = get_combo_id_or_fallback (GTK_COMBO_BOX (w->suspend_key_action_combo), "suspend");

  g_autofree gchar *path = get_logind_dropin_path ();
  g_autofree gchar *contents = g_strdup_printf (
    "# Generated by wayland-power-manager\n"
    "[Login]\n"
    "HandleLidSwitch=%s\n"
    "HandleLidSwitchExternalPower=%s\n"
    "HandlePowerKey=%s\n"
    "HandleSuspendKey=%s\n",
    lid,
    lid_ac,
    power,
    suspend);

  return write_text_file (path, contents, error);
}

static gboolean
save_settings_from_ui (AppWidgets *w,
                       GError **error)
{
  g_autoptr(GKeyFile) key = g_key_file_new ();
  g_autofree gchar *path = get_app_config_path ();
  g_autofree gchar *contents = NULL;

  g_key_file_set_string (key,
                         "general",
                         "lock_command",
                         gtk_entry_get_text (GTK_ENTRY (w->lock_cmd_entry)));
  g_key_file_set_string (key,
                         "general",
                         "low_battery_command",
                         gtk_entry_get_text (GTK_ENTRY (w->low_cmd_entry)));
  g_key_file_set_string (key,
                         "general",
                         "critical_battery_command",
                         gtk_entry_get_text (GTK_ENTRY (w->critical_cmd_entry)));
  g_key_file_set_string (key,
                         "general",
                         "default_profile",
                         get_combo_id_or_fallback (GTK_COMBO_BOX (w->profile_combo), "auto"));

  g_key_file_set_integer (key,
                          "ac",
                          "idle_timeout_sec",
                          gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (w->ac_idle_spin)));
  g_key_file_set_string (key,
                         "ac",
                         "idle_action",
                         get_combo_id_or_fallback (GTK_COMBO_BOX (w->ac_action_combo), "nothing"));

  g_key_file_set_integer (key,
                          "battery",
                          "idle_timeout_sec",
                          gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (w->bat_idle_spin)));
  g_key_file_set_string (key,
                         "battery",
                         "idle_action",
                         get_combo_id_or_fallback (GTK_COMBO_BOX (w->bat_action_combo), "nothing"));

  g_key_file_set_integer (key,
                          "system",
                          "inactive_timeout_sec",
                          get_system_inactive_timeout (w));
  g_key_file_set_string (key,
                          "system",
                          "sleep_action",
                          get_system_sleep_action (w));
  g_key_file_set_integer (key,
                          "system",
                          "inactive_timeout_sec_battery",
                          ((gint) gtk_range_get_value (GTK_RANGE (w->system_inactive_scale))) * 60);
  g_key_file_set_string (key,
                         "system",
                         "sleep_action_battery",
                         get_combo_id_or_fallback (GTK_COMBO_BOX (w->system_sleep_action_combo), "suspend"));
  g_key_file_set_integer (key,
                          "system",
                          "inactive_timeout_sec_ac",
                          ((gint) gtk_range_get_value (GTK_RANGE (w->system_inactive_scale_ac))) * 60);
  g_key_file_set_string (key,
                         "system",
                         "sleep_action_ac",
                         get_combo_id_or_fallback (GTK_COMBO_BOX (w->system_sleep_action_combo_ac), "suspend"));
  g_key_file_set_boolean (key,
                          "system",
                          "lock_on_sleep",
                          gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (w->system_lock_on_sleep_check)));
  g_key_file_set_integer (key,
                          "system",
                          "low_level_percent",
                          gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (w->system_low_level_spin)));
  g_key_file_set_string (key,
                         "system",
                         "low_action",
                         get_combo_id_or_fallback (GTK_COMBO_BOX (w->system_low_action_combo), "notify"));
  g_key_file_set_integer (key,
                          "system",
                          "critical_level_percent",
                          gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (w->system_critical_level_spin)));
  g_key_file_set_string (key,
                         "system",
                         "critical_action",
                         get_combo_id_or_fallback (GTK_COMBO_BOX (w->system_critical_action_combo), "notify"));

  g_key_file_set_string (key,
                         "logind",
                         "lid_action",
                         get_combo_id_or_fallback (GTK_COMBO_BOX (w->lid_action_combo), "suspend"));
  g_key_file_set_string (key,
                         "logind",
                         "lid_action_ac",
                         get_combo_id_or_fallback (GTK_COMBO_BOX (w->lid_action_combo_ac), "suspend"));
  g_key_file_set_string (key,
                         "logind",
                         "power_key_action",
                         get_combo_id_or_fallback (GTK_COMBO_BOX (w->power_key_action_combo), "poweroff"));
  g_key_file_set_string (key,
                         "logind",
                         "suspend_key_action",
                         get_combo_id_or_fallback (GTK_COMBO_BOX (w->suspend_key_action_combo), "suspend"));

  g_key_file_set_boolean (key,
                          "screen",
                          "battery_enabled",
                          gtk_switch_get_active (GTK_SWITCH (w->screen_settings_switch_bat)));
  g_key_file_set_integer (key,
                          "screen",
                          "battery_timeout_min",
                          (gint) gtk_range_get_value (GTK_RANGE (w->screen_timeout_scale_bat)));
  g_key_file_set_integer (key,
                          "screen",
                          "battery_dim_percent",
                          (gint) gtk_range_get_value (GTK_RANGE (w->screen_dim_percent_scale_bat)));
  g_key_file_set_integer (key,
                          "screen",
                          "battery_dim_timeout_min",
                          (gint) gtk_range_get_value (GTK_RANGE (w->screen_dim_timeout_scale_bat)));

  g_key_file_set_boolean (key,
                          "screen",
                          "ac_enabled",
                          gtk_switch_get_active (GTK_SWITCH (w->screen_settings_switch_ac)));
  g_key_file_set_integer (key,
                          "screen",
                          "ac_timeout_min",
                          (gint) gtk_range_get_value (GTK_RANGE (w->screen_timeout_scale_ac)));
  g_key_file_set_integer (key,
                          "screen",
                          "ac_dim_percent",
                          (gint) gtk_range_get_value (GTK_RANGE (w->screen_dim_percent_scale_ac)));
  g_key_file_set_integer (key,
                          "screen",
                          "ac_dim_timeout_min",
                          (gint) gtk_range_get_value (GTK_RANGE (w->screen_dim_timeout_scale_ac)));

  contents = g_key_file_to_data (key, NULL, NULL);
  return write_text_file (path, contents, error);
}

static gchar *
read_logind_key_from_file (const gchar *path,
                           const gchar *key)
{
  g_autoptr(GKeyFile) kf = g_key_file_new ();

  if (!g_key_file_load_from_file (kf, path, G_KEY_FILE_NONE, NULL))
    return NULL;

  return g_key_file_get_string (kf, "Login", key, NULL);
}

static gchar *
read_logind_effective_action (const gchar *key,
                              const gchar *default_value)
{
  const gchar *main_conf = "/etc/systemd/logind.conf";
  const gchar *dropin_dirs[] = {
    "/usr/lib/systemd/logind.conf.d",
    "/run/systemd/logind.conf.d",
    "/etc/systemd/logind.conf.d"
  };
  gchar *result = NULL;
  g_autoptr(GHashTable) dropins = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);

  {
    g_autofree gchar *v = read_logind_key_from_file (main_conf, key);
    if (v != NULL && *v != '\0') {
      g_free (result);
      result = g_steal_pointer (&v);
    }
  }

  for (guint i = 0; i < G_N_ELEMENTS (dropin_dirs); i++) {
    g_autoptr(GDir) dir = g_dir_open (dropin_dirs[i], 0, NULL);
    const gchar *entry = NULL;

    if (dir == NULL)
      continue;

    while ((entry = g_dir_read_name (dir)) != NULL) {
      if (g_str_has_suffix (entry, ".conf")) {
        g_hash_table_replace (dropins,
                              g_strdup (entry),
                              g_build_filename (dropin_dirs[i], entry, NULL));
      }
    }
  }

  {
    GList *names = g_hash_table_get_keys (dropins);

    names = g_list_sort (names, (GCompareFunc) g_strcmp0);
    for (GList *l = names; l != NULL; l = l->next) {
      const gchar *p = g_hash_table_lookup (dropins, l->data);
      g_autofree gchar *v = read_logind_key_from_file (p, key);
      if (v != NULL && *v != '\0') {
        g_free (result);
        result = g_steal_pointer (&v);
      }
    }
    g_list_free (names);
  }

  if (result == NULL || *result == '\0') {
    g_free (result);
    return g_strdup (default_value);
  }

  return result;
}

static const gchar *
logind_action_label (const gchar *id)
{
  if (g_strcmp0 (id, "ignore") == 0)
    return _("Ignore");
  if (g_strcmp0 (id, "lock") == 0)
    return _("Lock");
  if (g_strcmp0 (id, "suspend") == 0)
    return _("Suspend");
  if (g_strcmp0 (id, "hibernate") == 0)
    return _("Hibernate");
  if (g_strcmp0 (id, "hybrid-sleep") == 0)
    return _("Hybrid sleep");
  if (g_strcmp0 (id, "poweroff") == 0)
    return _("Power off");
  if (g_strcmp0 (id, "reboot") == 0)
    return _("Reboot");
  return id;
}

static gchar *
read_logind_runtime_action (const gchar *key,
                            const gchar *default_value)
{
  g_autoptr(GDBusConnection) conn = NULL;
  g_autoptr(GVariant) reply = NULL;
  GVariant *boxed = NULL;
  gchar *out = NULL;

  conn = g_bus_get_sync (G_BUS_TYPE_SYSTEM, NULL, NULL);
  if (conn == NULL)
    return g_strdup (default_value);

  reply = g_dbus_connection_call_sync (conn,
                                       "org.freedesktop.login1",
                                       "/org/freedesktop/login1",
                                       "org.freedesktop.DBus.Properties",
                                       "Get",
                                       g_variant_new ("(ss)", "org.freedesktop.login1.Manager", key),
                                       G_VARIANT_TYPE ("(v)"),
                                       G_DBUS_CALL_FLAGS_NONE,
                                       -1,
                                       NULL,
                                       NULL);
  if (reply == NULL)
    return g_strdup (default_value);

  g_variant_get (reply, "(v)", &boxed);
  if (boxed != NULL && g_variant_is_of_type (boxed, G_VARIANT_TYPE_VARIANT)) {
    GVariant *inner = g_variant_get_variant (boxed);
    g_variant_unref (boxed);
    boxed = inner;
  }

  if (boxed != NULL && g_variant_is_of_type (boxed, G_VARIANT_TYPE_STRING)) {
    const gchar *str = g_variant_get_string (boxed, NULL);
    if (str != NULL && *str != '\0')
      out = g_strdup (str);
  }

  if (boxed != NULL)
    g_variant_unref (boxed);

  return out != NULL ? out : g_strdup (default_value);
}

static void
set_widget_pending_class (GtkWidget *widget,
                          gboolean pending)
{
  GtkStyleContext *ctx = NULL;

  if (widget == NULL)
    return;

  ctx = gtk_widget_get_style_context (widget);
  if (pending)
    gtk_style_context_add_class (ctx, "pending-change");
  else
    gtk_style_context_remove_class (ctx, "pending-change");
}

static void
update_logind_pending_notice (AppWidgets *w)
{
  if (w->logind_pending_label == NULL)
    return;

  g_autofree gchar *cfg_lid = read_logind_effective_action ("HandleLidSwitch", "suspend");
  g_autofree gchar *cfg_lid_ac = read_logind_effective_action ("HandleLidSwitchExternalPower", cfg_lid);
  g_autofree gchar *cfg_power = read_logind_effective_action ("HandlePowerKey", "poweroff");
  g_autofree gchar *cfg_suspend = read_logind_effective_action ("HandleSuspendKey", "suspend");
  /* Fall back to the on-disk value when D-Bus is unavailable so a failed
     read never raises a false "reboot pending" warning. */
  g_autofree gchar *run_lid = read_logind_runtime_action ("HandleLidSwitch", cfg_lid);
  g_autofree gchar *run_lid_ac = read_logind_runtime_action ("HandleLidSwitchExternalPower", run_lid);
  g_autofree gchar *run_power = read_logind_runtime_action ("HandlePowerKey", cfg_power);
  g_autofree gchar *run_suspend = read_logind_runtime_action ("HandleSuspendKey", cfg_suspend);
  gboolean lid_pending = g_strcmp0 (cfg_lid, run_lid) != 0;
  gboolean lid_ac_pending = g_strcmp0 (cfg_lid_ac, run_lid_ac) != 0;
  gboolean power_pending = g_strcmp0 (cfg_power, run_power) != 0;
  gboolean suspend_pending = g_strcmp0 (cfg_suspend, run_suspend) != 0;
  g_autoptr(GString) names = g_string_new (NULL);
  g_autoptr(GString) detail = g_string_new (NULL);

  set_widget_pending_class (w->lid_action_combo, lid_pending);
  set_widget_pending_class (w->lid_action_combo_ac, lid_ac_pending);
  set_widget_pending_class (w->power_key_action_combo, power_pending);
  set_widget_pending_class (w->suspend_key_action_combo, suspend_pending);

  if (lid_pending) {
    g_string_append_printf (names, "%s%s", names->len > 0 ? ", " : "", _("Lid close action (on battery)"));
    g_string_append_printf (detail, "\n%s: %s \xe2\x86\x92 %s",
                            _("Lid close action (on battery)"), logind_action_label (run_lid), logind_action_label (cfg_lid));
  }
  if (lid_ac_pending) {
    g_string_append_printf (names, "%s%s", names->len > 0 ? ", " : "", _("Lid close action (on AC)"));
    g_string_append_printf (detail, "\n%s: %s \xe2\x86\x92 %s",
                            _("Lid close action (on AC)"), logind_action_label (run_lid_ac), logind_action_label (cfg_lid_ac));
  }
  if (power_pending) {
    g_string_append_printf (names, "%s%s", names->len > 0 ? ", " : "", _("Power button"));
    g_string_append_printf (detail, "\n%s: %s \xe2\x86\x92 %s",
                            _("Power button"), logind_action_label (run_power), logind_action_label (cfg_power));
  }
  if (suspend_pending) {
    g_string_append_printf (names, "%s%s", names->len > 0 ? ", " : "", _("Sleep button"));
    g_string_append_printf (detail, "\n%s: %s \xe2\x86\x92 %s",
                            _("Sleep button"), logind_action_label (run_suspend), logind_action_label (cfg_suspend));
  }

  if (names->len > 0) {
    g_autofree gchar *line = g_strdup_printf ("%s %s",
                                              _("Changed logind settings (apply on reboot):"),
                                              names->str);
    g_autofree gchar *tip = g_strdup_printf ("%s%s",
                                             _("The following logind settings will take effect after a reboot:"),
                                             detail->str);
    gtk_label_set_text (GTK_LABEL (w->logind_pending_label), line);
    gtk_widget_set_tooltip_text (w->logind_pending_label, tip);
    gtk_widget_show (w->logind_pending_label);
  } else {
    gtk_widget_set_tooltip_text (w->logind_pending_label, NULL);
    gtk_widget_hide (w->logind_pending_label);
  }
}

static gboolean
ensure_swayidle_config_exists (AppWidgets *w,
                               gboolean *created,
                               GError **error)
{
  g_autofree gchar *path = get_swayidle_config_path ();

  *created = FALSE;
  if (g_file_test (path, G_FILE_TEST_EXISTS))
    return TRUE;

  if (!generate_swayidle_config_from_ui (w, error))
    return FALSE;

  *created = TRUE;
  return TRUE;
}

static gboolean
ensure_logind_dropin_exists (AppWidgets *w,
                             gboolean *created,
                             GError **error)
{
  g_autofree gchar *path = get_logind_dropin_path ();

  *created = FALSE;
  if (g_file_test (path, G_FILE_TEST_EXISTS))
    return TRUE;

  g_autofree gchar *lid = read_logind_effective_action ("HandleLidSwitch", "suspend");
  g_autofree gchar *lid_ac = read_logind_effective_action ("HandleLidSwitchExternalPower", lid);
  g_autofree gchar *power = read_logind_effective_action ("HandlePowerKey", "poweroff");
  g_autofree gchar *suspend = read_logind_effective_action ("HandleSuspendKey", "suspend");

  set_combo_id_with_fallback (GTK_COMBO_BOX (w->lid_action_combo), lid, "suspend");
  set_combo_id_with_fallback (GTK_COMBO_BOX (w->lid_action_combo_ac), lid_ac, "suspend");
  set_combo_id_with_fallback (GTK_COMBO_BOX (w->power_key_action_combo), power, "poweroff");
  set_combo_id_with_fallback (GTK_COMBO_BOX (w->suspend_key_action_combo), suspend, "suspend");

  if (!generate_logind_dropin_from_ui (w, error))
    return FALSE;

  save_settings_from_ui (w, NULL);

  *created = TRUE;
  return TRUE;
}

static void
cancel_clicked (GtkButton *button,
                gpointer user_data)
{
  (void) button;
  AppWidgets *w = user_data;

  gtk_window_close (GTK_WINDOW (w->window));
}

static void
apply_clicked (GtkButton *button,
               gpointer user_data)
{
  (void) button;
  AppWidgets *w = user_data;
  g_autoptr(GError) error = NULL;

  if (!thresholds_are_valid (w)) {
    update_threshold_validation_ui (w);
    set_status (w, _("Low threshold must be higher than critical threshold"));
    return;
  }

  if (!save_settings_from_ui (w, &error)) {
    set_status (w, error->message);
    return;
  }

  g_clear_error (&error);
  if (!generate_swayidle_config_from_ui (w, &error)) {
    set_status (w, error->message);
    return;
  }

  g_clear_error (&error);
  if (!generate_logind_dropin_from_ui (w, &error)) {
    set_status (w, error->message);
    return;
  }

  {
    g_autofree gchar *old_lid = read_logind_effective_action ("HandleLidSwitch", "suspend");
    g_autofree gchar *old_lid_ac = read_logind_effective_action ("HandleLidSwitchExternalPower", old_lid);
    g_autofree gchar *old_power = read_logind_effective_action ("HandlePowerKey", "poweroff");
    g_autofree gchar *old_suspend = read_logind_effective_action ("HandleSuspendKey", "suspend");
    const gchar *new_lid = get_combo_id_or_fallback (GTK_COMBO_BOX (w->lid_action_combo), "suspend");
    const gchar *new_lid_ac = get_combo_id_or_fallback (GTK_COMBO_BOX (w->lid_action_combo_ac), new_lid);
    const gchar *new_power = get_combo_id_or_fallback (GTK_COMBO_BOX (w->power_key_action_combo), "poweroff");
    const gchar *new_suspend = get_combo_id_or_fallback (GTK_COMBO_BOX (w->suspend_key_action_combo), "suspend");
    g_autoptr(GString) changes = g_string_new (NULL);

    if (g_strcmp0 (old_lid, new_lid) != 0)
      g_string_append_printf (changes, "\n\xe2\x80\xa2 %s: %s \xe2\x86\x92 %s",
                              _("Lid close action (on battery)"), logind_action_label (old_lid), logind_action_label (new_lid));
    if (g_strcmp0 (old_lid_ac, new_lid_ac) != 0)
      g_string_append_printf (changes, "\n\xe2\x80\xa2 %s: %s \xe2\x86\x92 %s",
                              _("Lid close action (on AC)"), logind_action_label (old_lid_ac), logind_action_label (new_lid_ac));
    if (g_strcmp0 (old_power, new_power) != 0)
      g_string_append_printf (changes, "\n\xe2\x80\xa2 %s: %s \xe2\x86\x92 %s",
                              _("Power button"), logind_action_label (old_power), logind_action_label (new_power));
    if (g_strcmp0 (old_suspend, new_suspend) != 0)
      g_string_append_printf (changes, "\n\xe2\x80\xa2 %s: %s \xe2\x86\x92 %s",
                              _("Sleep button"), logind_action_label (old_suspend), logind_action_label (new_suspend));

    if (changes->len > 0) {
      GtkWidget *dialog = gtk_message_dialog_new (
        GTK_WINDOW (w->window),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_MESSAGE_QUESTION,
        GTK_BUTTONS_NONE,
        _("System logind changes detected"));

      gtk_message_dialog_format_secondary_text (
        GTK_MESSAGE_DIALOG (dialog),
        "%s\n%s",
        _("The following logind settings will take effect after a reboot:"),
        changes->str);
      gtk_dialog_add_buttons (GTK_DIALOG (dialog),
                              _("Reboot later"), GTK_RESPONSE_NO,
                              _("Reboot now"), GTK_RESPONSE_YES,
                              NULL);
      gint response = gtk_dialog_run (GTK_DIALOG (dialog));
      gtk_widget_destroy (dialog);

      if (response == GTK_RESPONSE_YES || response == GTK_RESPONSE_NO)
        run_logind_apply (w, response == GTK_RESPONSE_YES);
    }
  }

  if (!g_spawn_command_line_async ("systemctl --user restart swayidle.service", &error)) {
    set_status (w, error->message);
    return;
  }

  g_clear_error (&error);
  if (!g_spawn_command_line_async ("systemctl --user restart wayland-powerd.service", &error)) {
    g_autofree gchar *msg = g_strdup_printf (
      _("Settings applied, but failed to restart wayland-powerd.service: %s"),
      error->message);
    sync_power_source_label_from_profile (w);
    set_status (w, msg);
    return;
  }

  sync_power_source_label_from_profile (w);
  diagnostics_refresh (w);
  update_logind_pending_notice (w);

  set_status (w, _("Settings applied."));
}

static gboolean
run_logind_apply (AppWidgets *w,
                  gboolean reboot_now)
{

  g_autofree gchar *src = get_logind_dropin_path ();
  if (!g_file_test (src, G_FILE_TEST_EXISTS)) {
    set_status (w, _("Generate logind drop-in first."));
    set_last_operation_log (w,
                            "logind apply",
                            "Operation aborted: user drop-in file not found.\\n"
                            "Expected path: ~/.config/wayland-power-manager/logind/50-wayland-power-manager.conf");
    return FALSE;
  }

  g_autofree gchar *src_q = g_shell_quote (src);
  g_autofree gchar *cmd = reboot_now
    ? g_strdup_printf (
        "pkexec /bin/sh -c \"install -Dm644 %s /etc/systemd/logind.conf.d/50-wayland-power-manager.conf && systemctl reboot\"",
        src_q)
    : g_strdup_printf (
        "pkexec /bin/sh -c \"install -Dm644 %s /etc/systemd/logind.conf.d/50-wayland-power-manager.conf\"",
        src_q);
  g_autofree gchar *std_out = NULL;
  g_autofree gchar *std_err = NULL;
  gint wait_status = 0;
  g_autoptr(GError) error = NULL;

  if (!g_spawn_command_line_sync (cmd, &std_out, &std_err, &wait_status, &error)) {
    set_status (w, error->message);
    {
      g_autofree gchar *log = g_strdup_printf ("Command:\\n%s\\n\\nLaunch error:\\n%s",
                                                cmd,
                                                error->message);
      set_last_operation_log (w, "logind apply: launch error", log);
    }
    return FALSE;
  }

  if (!g_spawn_check_wait_status (wait_status, &error)) {
    if (std_err != NULL && *std_err != '\0') {
      g_strstrip (std_err);
      if (*std_err != '\0') {
        set_status (w, std_err);
        {
          g_autofree gchar *log = g_strdup_printf ("Command:\\n%s\\n\\nSTDERR:\\n%s",
                                                    cmd,
                                                    std_err);
          set_last_operation_log (w, "logind apply: error", log);
        }
        return FALSE;
      }
    }

    set_status (w, error->message);
    {
      g_autofree gchar *log = g_strdup_printf ("Command:\\n%s\\n\\nExit code: %d\\nMessage: %s",
                                                cmd,
                                                wait_status,
                                                error->message);
      set_last_operation_log (w, "logind apply: error", log);
    }
    return FALSE;
  }

  set_status (w, reboot_now
              ? _("logind settings applied.")
              : _("logind settings saved. They will take effect after the next reboot."));
  {
    const gchar *out = (std_out != NULL && *std_out != '\0') ? std_out : "(empty)";
    const gchar *err = (std_err != NULL && *std_err != '\0') ? std_err : "(empty)";
    g_autofree gchar *log = g_strdup_printf ("Command:\\n%s\\n\\nSTDOUT:\\n%s\\n\\nSTDERR:\\n%s",
                                              cmd,
                                              out,
                                              err);
    set_last_operation_log (w, "logind apply: success", log);
  }

  return TRUE;
}

static void
status_clicked (GtkButton *button,
                gpointer user_data)
{
  (void) button;
  AppWidgets *w = user_data;
  if (w->status_toggle_runtime) {
    g_autofree gchar *runtime = build_runtime_status_message ();
    set_status (w, runtime);
    w->status_toggle_runtime = FALSE;
    return;
  }

  gboolean use_battery = FALSE;
  const gchar *profile = get_combo_id_or_fallback (GTK_COMBO_BOX (w->profile_combo), "auto");

  if (!resolve_profile (w, &use_battery)) {
    use_battery = g_strcmp0 (profile, "battery") == 0;
  }

  GtkWidget *screen_timeout_scale = use_battery ? w->screen_timeout_scale_bat : w->screen_timeout_scale_ac;
  GtkWidget *screen_switch = use_battery ? w->screen_settings_switch_bat : w->screen_settings_switch_ac;
  GtkWidget *sleep_combo = use_battery || w->system_sleep_action_combo_ac == NULL
    ? w->system_sleep_action_combo
    : w->system_sleep_action_combo_ac;
  GtkWidget *sleep_scale = use_battery || w->system_inactive_scale_ac == NULL
    ? w->system_inactive_scale
    : w->system_inactive_scale_ac;
  gint sleep_minutes = (gint) gtk_range_get_value (GTK_RANGE (sleep_scale));
  gint screen_minutes = (gint) gtk_range_get_value (GTK_RANGE (screen_timeout_scale));
  gboolean screen_on = gtk_switch_get_active (GTK_SWITCH (screen_switch));
  gboolean lock = gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (w->system_lock_on_sleep_check));

  const gchar *action_id = get_combo_id_or_fallback (GTK_COMBO_BOX (sleep_combo), "suspend");
  const gchar *action_short = _("Suspend");
  if (g_strcmp0 (action_id, "lock") == 0)
    action_short = _("Lock");
  else if (g_strcmp0 (action_id, "hibernate") == 0)
    action_short = _("Hibernate");
  else if (g_strcmp0 (action_id, "poweroff") == 0)
    action_short = _("Off");
  else if (g_strcmp0 (action_id, "nothing") == 0)
    action_short = _("No");

  g_autofree gchar *mode_part = NULL;
  g_autofree gchar *screen_part = NULL;

  if (sleep_minutes <= 0)
    mode_part = g_strdup_printf (_("%s: never"), action_short);
  else
    mode_part = g_strdup_printf (_("%s: in %dm"), action_short, sleep_minutes);

  if (!screen_on)
    screen_part = g_strdup (_("Screen: disabled"));
  else if (screen_minutes <= 0)
    screen_part = g_strdup (_("Screen: never"));
  else
    screen_part = g_strdup_printf (_("Screen: off in %dm"), screen_minutes);

  g_autofree gchar *msg = g_strdup_printf (
    _("%s. %s. %s. %s."),
    g_strcmp0 (profile, "auto") == 0
      ? (use_battery ? _("Battery (auto)") : _("AC (auto)"))
      : (g_strcmp0 (profile, "battery") == 0 ? _("Battery") : _("AC")),
    mode_part,
    screen_part,
    lock ? _("Lock") : _("No lock"));

  set_status (w, msg);
  w->status_toggle_runtime = TRUE;
}

static void
help_clicked (GtkButton *button,
              gpointer user_data)
{
  (void) button;
  AppWidgets *w = user_data;

  GtkWidget *dialog = gtk_message_dialog_new (GTK_WINDOW (w->window),
                                              GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
                                              GTK_MESSAGE_INFO,
                                              GTK_BUTTONS_CLOSE,
                                              _("Wayland Power Manager"));
  gtk_message_dialog_format_secondary_text (
    GTK_MESSAGE_DIALOG (dialog),
    _("1) Configure options on the tabs and click 'Apply'.\n"
      "2) Settings are saved to ~/.config/wayland-power-manager/settings.ini and "
      "~/.config/swayidle/config is generated; swayidle.service is restarted.\n"
      "3) On the System and Screen tabs the sub-tab matching the current power source opens "
      "by default. Without a battery the 'On battery' sub-tabs and the 'Devices' tab are "
      "hidden (start with -d to keep them).\n"
      "4) Lid/power/sleep key actions use a systemd-logind drop-in "
      "(50-wayland-power-manager.conf). On first launch it is created from the current logind "
      "configuration and shown in the fields.\n"
      "5) Changing those actions needs a reboot: 'Apply' lists what changes and offers "
      "'Reboot later' (install now, reboot yourself) or 'Reboot now'. While a change is "
      "pending, a line at the bottom names the affected parameters and the changed combos are "
      "highlighted.\n"
      "6) wayland-powerd.service runs in the background: it switches AC/Battery policy and "
      "handles battery thresholds.\n"
      "7) If batticonplus is installed, wayland-powerd battery alerts are disabled and the "
      "alert fields are hidden (start with -d to keep them); policy switching stays active.\n"
      "8) 'Status' toggles messages: normal -> Runtime (daemon). Runtime data is in "
      "~/.config/wayland-power-manager/runtime-state.ini.") );
  gtk_dialog_run (GTK_DIALOG (dialog));
  gtk_widget_destroy (dialog);
}

static void
log_clicked (GtkButton *button,
             gpointer user_data)
{
  (void) button;
  AppWidgets *w = user_data;
  const gchar *title = w->last_op_title != NULL ? w->last_op_title : _("Operation log");
  const gchar *body = w->last_op_body != NULL ? w->last_op_body : _("No data yet.");

  GtkWidget *dialog = gtk_dialog_new_with_buttons (title,
                                                    GTK_WINDOW (w->window),
                                                    GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
                                                    _("Close"),
                                                    GTK_RESPONSE_CLOSE,
                                                    NULL);
  GtkWidget *content = gtk_dialog_get_content_area (GTK_DIALOG (dialog));
  GtkWidget *scroller = gtk_scrolled_window_new (NULL, NULL);
  GtkWidget *text = gtk_text_view_new ();
  GtkTextBuffer *buffer = gtk_text_view_get_buffer (GTK_TEXT_VIEW (text));

  gtk_widget_set_size_request (dialog, 640, 300);
  gtk_container_set_border_width (GTK_CONTAINER (content), 8);
  gtk_widget_set_vexpand (scroller, TRUE);
  gtk_widget_set_hexpand (scroller, TRUE);
  gtk_text_view_set_editable (GTK_TEXT_VIEW (text), FALSE);
  gtk_text_view_set_cursor_visible (GTK_TEXT_VIEW (text), FALSE);
  gtk_text_view_set_wrap_mode (GTK_TEXT_VIEW (text), GTK_WRAP_WORD_CHAR);
  gtk_text_buffer_set_text (buffer, body, -1);

  gtk_container_add (GTK_CONTAINER (scroller), text);
  gtk_box_pack_start (GTK_BOX (content), scroller, TRUE, TRUE, 0);

  gtk_widget_show_all (dialog);
  gtk_dialog_run (GTK_DIALOG (dialog));
  gtk_widget_destroy (dialog);
}

static void
copy_status_clicked (GtkButton *button,
                     gpointer user_data)
{
  (void) button;
  AppWidgets *w = user_data;
  const gchar *text = gtk_label_get_text (GTK_LABEL (w->status_label));

  if (text == NULL || *text == '\0') {
    set_status (w, _("Status line is empty."));
    return;
  }

  GtkClipboard *clipboard = gtk_clipboard_get (GDK_SELECTION_CLIPBOARD);
  gtk_clipboard_set_text (clipboard, text, -1);
  set_status (w, _("Status copied to clipboard."));
}

static GtkWidget *
make_labeled_row (GtkWidget *grid,
                  const gchar *label_text,
                  GtkWidget *child,
                  gint row)
{
  GtkWidget *label = gtk_label_new (_(label_text));
  gtk_label_set_xalign (GTK_LABEL (label), 0.0);
  gtk_widget_set_halign (label, GTK_ALIGN_START);
  gtk_grid_attach (GTK_GRID (grid), label, 0, row, 1, 1);
  gtk_grid_attach (GTK_GRID (grid), child, 1, row, 1, 1);
  return label;
}

static GtkWidget *
make_form_row (GtkWidget *grid,
               const gchar *label_text,
               GtkWidget *child,
               gint row)
{
  GtkWidget *label = make_labeled_row (grid, label_text, child, row);
  gtk_widget_set_size_request (label, 255, -1);
  gtk_widget_set_margin_start (label, 26);

  if (GTK_IS_ENTRY (child) || GTK_IS_COMBO_BOX (child) || GTK_IS_RANGE (child)) {
    gtk_widget_set_hexpand (child, TRUE);
    gtk_widget_set_halign (child, GTK_ALIGN_FILL);
  }

  return label;
}

static GtkWidget *
make_button_with_icon (const gchar *label,
                       const gchar *icon_name)
{
  GtkWidget *button = gtk_button_new ();
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
  GtkWidget *image = gtk_image_new_from_icon_name (icon_name, GTK_ICON_SIZE_MENU);
  GtkWidget *text = gtk_label_new (_(label));

  gtk_box_pack_start (GTK_BOX (box), image, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), text, FALSE, FALSE, 0);
  gtk_container_add (GTK_CONTAINER (button), box);
  return button;
}

static void
set_section_header (GtkWidget *label,
                    const gchar *title)
{
  g_autofree gchar *markup = g_strdup_printf ("<b>%s</b>", _(title));
  gtk_label_set_markup (GTK_LABEL (label), markup);
}

static gchar *
run_command_capture_stdout (const gchar *command,
                            gint *exit_status)
{
  g_autofree gchar *out = NULL;
  g_autofree gchar *err = NULL;
  g_autoptr(GError) error = NULL;
  gint status = 1;

  if (!g_spawn_command_line_sync (command, &out, &err, &status, &error)) {
    if (exit_status != NULL)
      *exit_status = 1;
    return g_strdup (error != NULL ? error->message : _("spawn failed"));
  }

  if (!g_spawn_check_wait_status (status, NULL)) {
    if (exit_status != NULL)
      *exit_status = 1;
    if (err != NULL && *err != '\0')
      return g_strdup (g_strstrip (err));
    return g_strdup (_("command failed"));
  }

  if (exit_status != NULL)
    *exit_status = 0;

  if (out == NULL)
    return g_strdup ("");

  g_strstrip (out);
  return g_strdup (out);
}

static gchar *
get_service_state_line (const gchar *service)
{
  g_autofree gchar *cmd_active = g_strdup_printf ("systemctl --user is-active %s", service);
  g_autofree gchar *cmd_enabled = g_strdup_printf ("systemctl --user is-enabled %s", service);
  gint st_active = 1;
  gint st_enabled = 1;
  g_autofree gchar *active = run_command_capture_stdout (cmd_active, &st_active);
  g_autofree gchar *enabled = run_command_capture_stdout (cmd_enabled, &st_enabled);

  if (st_active != 0)
    active = g_strdup ("unknown");
  if (st_enabled != 0)
    enabled = g_strdup ("unknown");

  return g_strdup_printf ("%s (enabled: %s)", active, enabled);
}

static void
diagnostics_refresh (AppWidgets *w)
{
  if (!w->debug_mode || w->diag_errors_view == NULL)
    return;

  g_autofree gchar *settings_path = get_app_config_path ();
  g_autofree gchar *swayidle_path = get_swayidle_config_path ();
  g_autofree gchar *runtime_path = get_runtime_state_path ();
  g_autofree gchar *swayidle_state = get_service_state_line ("swayidle.service");
  g_autofree gchar *powerd_state = get_service_state_line ("wayland-powerd.service");
  g_autofree gchar *errors = run_command_capture_stdout (
    "journalctl --user -u swayidle.service -u wayland-powerd.service -p err -n 20 --no-pager",
    NULL);

  gtk_label_set_text (GTK_LABEL (w->diag_status_swayidle), swayidle_state);
  gtk_label_set_text (GTK_LABEL (w->diag_status_powerd), powerd_state);
  gtk_label_set_text (GTK_LABEL (w->diag_path_settings), settings_path);
  gtk_label_set_text (GTK_LABEL (w->diag_path_swayidle), swayidle_path);
  gtk_label_set_text (GTK_LABEL (w->diag_path_runtime), runtime_path);
  set_diagnostics_open_path (w->diag_open_settings_btn, settings_path);
  set_diagnostics_open_path (w->diag_open_swayidle_btn, swayidle_path);
  set_diagnostics_open_path (w->diag_open_runtime_btn, runtime_path);

  GtkTextBuffer *buf = gtk_text_view_get_buffer (GTK_TEXT_VIEW (w->diag_errors_view));
  if (errors == NULL || *errors == '\0')
    gtk_text_buffer_set_text (buf, _("No recent errors in swayidle/wayland-powerd journals."), -1);
  else
    gtk_text_buffer_set_text (buf, errors, -1);
}

static void
diagnostics_refresh_clicked (GtkButton *button,
                             gpointer user_data)
{
  (void) button;
  AppWidgets *w = user_data;
  diagnostics_refresh (w);
  set_status (w, _("Diagnostics refreshed."));
}

static void
simulate_battery_action (AppWidgets *w,
                         gboolean critical)
{
  const gchar *action = get_combo_id_or_fallback (GTK_COMBO_BOX (critical ? w->system_critical_action_combo : w->system_low_action_combo),
                                                   "notify");
  const gchar *command = gtk_entry_get_text (GTK_ENTRY (critical ? w->critical_cmd_entry : w->low_cmd_entry));
  g_autofree gchar *spawn_cmd = NULL;

  if (g_strcmp0 (action, "notify") == 0) {
    spawn_cmd = g_strdup_printf ("notify-send \"%s\" \"%s\"",
                                 critical ? _("Critical battery") : _("Low battery"),
                                 _("Simulation triggered from Diagnostics tab"));
  } else if (g_strcmp0 (action, "suspend") == 0) {
    spawn_cmd = g_strdup ("systemctl suspend");
  } else if (g_strcmp0 (action, "poweroff") == 0) {
    spawn_cmd = g_strdup ("systemctl poweroff");
  } else if (g_strcmp0 (action, "command") == 0 && command != NULL && *command != '\0') {
    spawn_cmd = g_strdup_printf ("sh -c %s", g_shell_quote (command));
  } else {
    set_status (w, _("Simulation skipped: no command configured."));
    return;
  }

  if (!g_spawn_command_line_async (spawn_cmd, NULL)) {
    set_status (w, _("Simulation failed to start command."));
    return;
  }

  set_status (w, critical ? _("Critical action simulation started.") : _("Low action simulation started."));
}

static void
simulate_low_clicked (GtkButton *button,
                      gpointer user_data)
{
  (void) button;
  simulate_battery_action ((AppWidgets *) user_data, FALSE);
}

static void
simulate_critical_clicked (GtkButton *button,
                           gpointer user_data)
{
  (void) button;
  simulate_battery_action ((AppWidgets *) user_data, TRUE);
}

static gboolean
thresholds_are_valid (AppWidgets *w)
{
  gint low = gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (w->system_low_level_spin));
  gint critical = gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (w->system_critical_level_spin));
  return low > critical;
}

static void
update_threshold_validation_ui (AppWidgets *w)
{
  gboolean valid = thresholds_are_valid (w);
  GtkStyleContext *low_ctx = gtk_widget_get_style_context (w->system_low_level_spin);
  GtkStyleContext *critical_ctx = gtk_widget_get_style_context (w->system_critical_level_spin);

  if (valid) {
    gtk_style_context_remove_class (low_ctx, "threshold-error");
    gtk_style_context_remove_class (critical_ctx, "threshold-error");
    gtk_widget_set_tooltip_text (w->system_low_level_spin, NULL);
    gtk_widget_set_tooltip_text (w->system_critical_level_spin, NULL);
  } else {
    gtk_style_context_add_class (low_ctx, "threshold-error");
    gtk_style_context_add_class (critical_ctx, "threshold-error");
    gtk_widget_set_tooltip_text (w->system_low_level_spin, _("Low threshold must be higher than critical threshold"));
    gtk_widget_set_tooltip_text (w->system_critical_level_spin, _("Low threshold must be higher than critical threshold"));
  }

  if (w->apply_button != NULL)
    gtk_widget_set_sensitive (w->apply_button, valid);
}

static void
threshold_spin_changed (GtkSpinButton *spin,
                        gpointer user_data)
{
  (void) spin;
  update_threshold_validation_ui ((AppWidgets *) user_data);
}

static void
update_slider_hints (AppWidgets *w)
{
  if (w->system_inactive_hint_label != NULL) {
    gint mins = (gint) gtk_range_get_value (GTK_RANGE (w->system_inactive_scale));
    if (mins <= 0)
      gtk_label_set_text (GTK_LABEL (w->system_inactive_hint_label), _("Never"));
    else {
      g_autofree gchar *txt = g_strdup_printf (_("%d min."), mins);
      gtk_label_set_text (GTK_LABEL (w->system_inactive_hint_label), txt);
    }
  }
  if (w->system_inactive_hint_label_ac != NULL && w->system_inactive_scale_ac != NULL) {
    gint mins = (gint) gtk_range_get_value (GTK_RANGE (w->system_inactive_scale_ac));
    if (mins <= 0)
      gtk_label_set_text (GTK_LABEL (w->system_inactive_hint_label_ac), _("Never"));
    else {
      g_autofree gchar *txt = g_strdup_printf (_("%d min."), mins);
      gtk_label_set_text (GTK_LABEL (w->system_inactive_hint_label_ac), txt);
    }
  }

  if (w->screen_timeout_hint_bat != NULL) {
    gint mins = (gint) gtk_range_get_value (GTK_RANGE (w->screen_timeout_scale_bat));
    if (mins <= 0)
      gtk_label_set_text (GTK_LABEL (w->screen_timeout_hint_bat), _("Never"));
    else {
      g_autofree gchar *txt = g_strdup_printf (_("%d min."), mins);
      gtk_label_set_text (GTK_LABEL (w->screen_timeout_hint_bat), txt);
    }
  }
  if (w->screen_dim_percent_hint_bat != NULL) {
    g_autofree gchar *txt = g_strdup_printf ("%d %%", (gint) gtk_range_get_value (GTK_RANGE (w->screen_dim_percent_scale_bat)));
    gtk_label_set_text (GTK_LABEL (w->screen_dim_percent_hint_bat), txt);
  }
  if (w->screen_dim_timeout_hint_bat != NULL) {
    gint mins = (gint) gtk_range_get_value (GTK_RANGE (w->screen_dim_timeout_scale_bat));
    if (mins <= 0)
      gtk_label_set_text (GTK_LABEL (w->screen_dim_timeout_hint_bat), _("Never"));
    else {
      g_autofree gchar *txt = g_strdup_printf (_("%d min."), mins);
      gtk_label_set_text (GTK_LABEL (w->screen_dim_timeout_hint_bat), txt);
    }
  }

  if (w->screen_timeout_hint_ac != NULL) {
    gint mins = (gint) gtk_range_get_value (GTK_RANGE (w->screen_timeout_scale_ac));
    if (mins <= 0)
      gtk_label_set_text (GTK_LABEL (w->screen_timeout_hint_ac), _("Never"));
    else {
      g_autofree gchar *txt = g_strdup_printf (_("%d min."), mins);
      gtk_label_set_text (GTK_LABEL (w->screen_timeout_hint_ac), txt);
    }
  }
  if (w->screen_dim_percent_hint_ac != NULL) {
    g_autofree gchar *txt = g_strdup_printf ("%d %%", (gint) gtk_range_get_value (GTK_RANGE (w->screen_dim_percent_scale_ac)));
    gtk_label_set_text (GTK_LABEL (w->screen_dim_percent_hint_ac), txt);
  }
  if (w->screen_dim_timeout_hint_ac != NULL) {
    gint mins = (gint) gtk_range_get_value (GTK_RANGE (w->screen_dim_timeout_scale_ac));
    if (mins <= 0)
      gtk_label_set_text (GTK_LABEL (w->screen_dim_timeout_hint_ac), _("Never"));
    else {
      g_autofree gchar *txt = g_strdup_printf (_("%d min."), mins);
      gtk_label_set_text (GTK_LABEL (w->screen_dim_timeout_hint_ac), txt);
    }
  }
}

static void
update_screen_tab_sensitivity (AppWidgets *w)
{
  gboolean bat_on = gtk_switch_get_active (GTK_SWITCH (w->screen_settings_switch_bat));
  gboolean ac_on = gtk_switch_get_active (GTK_SWITCH (w->screen_settings_switch_ac));

  gtk_widget_set_sensitive (w->screen_timeout_scale_bat, bat_on);
  gtk_widget_set_sensitive (w->screen_dim_percent_scale_bat, bat_on);
  gtk_widget_set_sensitive (w->screen_dim_timeout_scale_bat, bat_on);
  gtk_widget_set_sensitive (w->screen_timeout_hint_bat, bat_on);
  gtk_widget_set_sensitive (w->screen_dim_percent_hint_bat, bat_on);
  gtk_widget_set_sensitive (w->screen_dim_timeout_hint_bat, bat_on);

  gtk_widget_set_sensitive (w->screen_timeout_scale_ac, ac_on);
  gtk_widget_set_sensitive (w->screen_dim_percent_scale_ac, ac_on);
  gtk_widget_set_sensitive (w->screen_dim_timeout_scale_ac, ac_on);
  gtk_widget_set_sensitive (w->screen_timeout_hint_ac, ac_on);
  gtk_widget_set_sensitive (w->screen_dim_percent_hint_ac, ac_on);
  gtk_widget_set_sensitive (w->screen_dim_timeout_hint_ac, ac_on);
}

static void
apply_css (void)
{
  static const gchar *css =
    "window { background: #d8d8d8; }"
    "notebook > header { margin-bottom: 3px; }"
    "notebook > stack { background: #d8d8d8; }"
    "notebook tab { padding: 4px 10px; }"
    "scale slider { min-width: 16px; min-height: 16px; }"
    "scale trough { min-height: 4px; }"
    "frame.main-pane > border { border: 1px solid #9f9f9f; box-shadow: inset 1px 1px #ededed; padding: 5px; }"
    "frame.group-pane > border { border: none; padding: 3px 0; }"
    "spinbutton.threshold-error entry { border: 1px solid #c82f2f; background-color: #fff0f0; }"
    "combobox.pending-change button { background-image: none; background-color: #fff0c4; border: 1px solid #e0a000; }"
    "label.status { color: #2f2f2f; }";

  g_autoptr(GtkCssProvider) provider = gtk_css_provider_new ();
  gtk_css_provider_load_from_data (provider, css, -1, NULL);
  gtk_style_context_add_provider_for_screen (gdk_screen_get_default (),
                                             GTK_STYLE_PROVIDER (provider),
                                             GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

static GtkWidget *
build_ui (AppWidgets *w)
{
  GtkWidget *root = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
  GtkWidget *notebook = gtk_notebook_new ();
  GtkWidget *actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  GtkWidget *left_actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  GtkWidget *right_actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);

  GtkWidget *help_btn = make_button_with_icon ("Help", "help-browser");
  GtkWidget *log_btn = make_button_with_icon ("Log", "text-x-generic");
  GtkWidget *copy_status_btn = make_button_with_icon ("Copy", "edit-copy");
  GtkWidget *status_btn = make_button_with_icon ("Status", "dialog-information");
  GtkWidget *cancel_btn = make_button_with_icon ("Close", "window-close");
  GtkWidget *apply_btn = make_button_with_icon ("Apply", "document-save");
  GtkWidget *actions_spacer = gtk_label_new (NULL);
  g_autofree gchar *status_tip = NULL;

  if (w->debug_mode) {
    status_tip = g_strdup (_(
      "Shows 2 messages alternately:\n"
      "1st click: normal profile/display status.\n"
      "2nd click: Runtime (what daemon actually applied).\n"
      "'Copy' button copies current message."));
  } else {
    status_tip = g_strdup (_(
      "Shows 2 messages alternately:\n"
      "1st click: normal profile/display status.\n"
      "2nd click: Runtime (what daemon actually applied)."));
  }

  gtk_widget_set_tooltip_text (status_btn, status_tip);

  GtkWidget *general_page = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
  GtkWidget *system_page = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
  GtkWidget *screen_page = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
  GtkWidget *devices_page = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
  GtkWidget *diagnostics_page = NULL;

  GtkWidget *general_frame = gtk_frame_new (NULL);
  GtkWidget *general_grid = gtk_grid_new ();

  GtkWidget *system_outer_frame = gtk_frame_new (NULL);
  GtkWidget *system_outer_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
  GtkWidget *system_mode_tabs = gtk_notebook_new ();
  GtkWidget *system_battery_page = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
  GtkWidget *system_ac_page = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
  GtkWidget *system_battery_grid = gtk_grid_new ();
  GtkWidget *system_ac_grid = gtk_grid_new ();

  GtkWidget *screen_outer_frame = gtk_frame_new (NULL);
  GtkWidget *screen_outer_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
  GtkWidget *screen_mode_tabs = gtk_notebook_new ();
  GtkWidget *screen_battery_page = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
  GtkWidget *screen_ac_page = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
  GtkWidget *screen_battery_grid = gtk_grid_new ();
  GtkWidget *screen_ac_grid = gtk_grid_new ();

  GtkWidget *devices_frame = gtk_frame_new (NULL);
  GtkWidget *devices_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
  GtkWidget *devices_refresh_btn = make_button_with_icon ("Refresh devices", "view-refresh");
  GtkWidget *devices_paned = gtk_paned_new (GTK_ORIENTATION_HORIZONTAL);
  GtkWidget *device_list_scroller = gtk_scrolled_window_new (NULL, NULL);
  GtkWidget *device_detail_grid = gtk_grid_new ();

  GtkWidget *diag_frame = NULL;
  GtkWidget *diag_grid = NULL;
  GtkWidget *diag_refresh_btn = NULL;
  GtkWidget *diag_sim_low_btn = NULL;
  GtkWidget *diag_sim_critical_btn = NULL;
  GtkWidget *diag_errors_scroller = NULL;

  gtk_container_set_border_width (GTK_CONTAINER (root), 6);
  gtk_notebook_set_scrollable (GTK_NOTEBOOK (notebook), FALSE);
  gtk_notebook_set_show_border (GTK_NOTEBOOK (notebook), TRUE);
  gtk_notebook_set_show_tabs (GTK_NOTEBOOK (notebook), TRUE);
  gtk_box_pack_start (GTK_BOX (root), notebook, TRUE, TRUE, 0);

  gtk_notebook_set_show_border (GTK_NOTEBOOK (system_mode_tabs), FALSE);
  gtk_notebook_set_show_border (GTK_NOTEBOOK (screen_mode_tabs), FALSE);

  w->apply_button = apply_btn;

  gtk_style_context_add_class (gtk_widget_get_style_context (general_frame), "main-pane");
  gtk_style_context_add_class (gtk_widget_get_style_context (system_outer_frame), "main-pane");
  gtk_style_context_add_class (gtk_widget_get_style_context (screen_outer_frame), "main-pane");
  gtk_style_context_add_class (gtk_widget_get_style_context (devices_frame), "main-pane");

  gtk_frame_set_shadow_type (GTK_FRAME (general_frame), GTK_SHADOW_NONE);
  gtk_frame_set_shadow_type (GTK_FRAME (system_outer_frame), GTK_SHADOW_NONE);
  gtk_frame_set_shadow_type (GTK_FRAME (screen_outer_frame), GTK_SHADOW_NONE);
  gtk_frame_set_shadow_type (GTK_FRAME (devices_frame), GTK_SHADOW_NONE);

  gtk_grid_set_row_spacing (GTK_GRID (general_grid), 8);
  gtk_grid_set_column_spacing (GTK_GRID (general_grid), 8);
  gtk_grid_set_row_spacing (GTK_GRID (system_battery_grid), 8);
  gtk_grid_set_column_spacing (GTK_GRID (system_battery_grid), 8);
  gtk_grid_set_row_spacing (GTK_GRID (system_ac_grid), 8);
  gtk_grid_set_column_spacing (GTK_GRID (system_ac_grid), 8);
  gtk_grid_set_row_spacing (GTK_GRID (screen_battery_grid), 8);
  gtk_grid_set_column_spacing (GTK_GRID (screen_battery_grid), 8);
  gtk_grid_set_row_spacing (GTK_GRID (screen_ac_grid), 8);
  gtk_grid_set_column_spacing (GTK_GRID (screen_ac_grid), 8);
  gtk_grid_set_row_spacing (GTK_GRID (device_detail_grid), 8);
  gtk_grid_set_column_spacing (GTK_GRID (device_detail_grid), 14);

  w->lock_cmd_entry = gtk_entry_new ();
  w->low_cmd_entry = gtk_entry_new ();
  w->critical_cmd_entry = gtk_entry_new ();
  w->profile_combo = gtk_combo_box_text_new ();
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (w->profile_combo), "auto", _("Auto"));
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (w->profile_combo), "ac", _("Connected to AC"));
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (w->profile_combo), "battery", _("On battery"));
  w->power_source_label = gtk_label_new (_("unknown"));
  gtk_widget_set_halign (w->power_source_label, GTK_ALIGN_START);
  w->power_key_action_combo = make_logind_action_combo (w, "poweroff");
  w->suspend_key_action_combo = make_logind_action_combo (w, "suspend");
  w->system_lock_on_sleep_check = gtk_check_button_new_with_label (_("Lock screen"));

  {
    GtkWidget *sec1 = gtk_label_new (NULL);
    GtkWidget *sec2 = gtk_label_new (NULL);
    GtkWidget *sec3 = gtk_label_new (NULL);
    GtkWidget *sec4 = gtk_label_new (NULL);
    GtkWidget *hibernate_value = gtk_label_new (_("unavailable"));

    gtk_label_set_xalign (GTK_LABEL (hibernate_value), 0.0);
    gtk_widget_set_halign (hibernate_value, GTK_ALIGN_START);

    set_section_header (sec1, "General");
    set_section_header (sec2, "Commands");
    set_section_header (sec3, "Power buttons");
    set_section_header (sec4, "Security");
    gtk_widget_set_halign (sec1, GTK_ALIGN_START);
    gtk_widget_set_halign (sec2, GTK_ALIGN_START);
    gtk_widget_set_halign (sec3, GTK_ALIGN_START);
    gtk_widget_set_halign (sec4, GTK_ALIGN_START);

    gtk_grid_attach (GTK_GRID (general_grid), sec1, 0, 0, 2, 1);
    make_form_row (general_grid, "Profile", w->profile_combo, 1);
    make_form_row (general_grid, "Power source", w->power_source_label, 2);
    w->hibernate_unavailable_row_label = make_form_row (general_grid, "Hibernate", hibernate_value, 3);

    gtk_grid_attach (GTK_GRID (general_grid), sec2, 0, 5, 2, 1);
    make_form_row (general_grid, "Lock", w->lock_cmd_entry, 6);
    GtkWidget *low_cmd_lbl = make_form_row (general_grid, "Low battery", w->low_cmd_entry, 7);
    GtkWidget *crit_cmd_lbl = make_form_row (general_grid, "Critical battery", w->critical_cmd_entry, 8);
    w->alert_widgets = g_list_prepend (w->alert_widgets, low_cmd_lbl);
    w->alert_widgets = g_list_prepend (w->alert_widgets, w->low_cmd_entry);
    w->alert_widgets = g_list_prepend (w->alert_widgets, crit_cmd_lbl);
    w->alert_widgets = g_list_prepend (w->alert_widgets, w->critical_cmd_entry);
    gtk_grid_attach (GTK_GRID (general_grid), sec3, 0, 9, 2, 1);
    make_form_row (general_grid, "Power button", w->power_key_action_combo, 10);
    make_form_row (general_grid, "Sleep button", w->suspend_key_action_combo, 11);
    gtk_grid_attach (GTK_GRID (general_grid), sec4, 0, 12, 2, 1);
    gtk_widget_set_halign (w->system_lock_on_sleep_check, GTK_ALIGN_START);
    gtk_widget_set_margin_start (w->system_lock_on_sleep_check, 26);
    gtk_grid_attach (GTK_GRID (general_grid), w->system_lock_on_sleep_check, 0, 13, 2, 1);

    w->hibernate_unavailable_label = hibernate_value;
    if (!w->hibernate_check_known || w->can_hibernate) {
      gtk_widget_hide (w->hibernate_unavailable_row_label);
      gtk_widget_hide (w->hibernate_unavailable_label);
    }
  }
  gtk_container_add (GTK_CONTAINER (general_frame), general_grid);
  gtk_box_pack_start (GTK_BOX (general_page), general_frame, TRUE, TRUE, 0);

  w->ac_idle_spin = gtk_spin_button_new_with_range (10, 7200, 10);
  w->ac_action_combo = make_idle_action_combo (w, "suspend");
  w->bat_idle_spin = gtk_spin_button_new_with_range (10, 7200, 10);
  w->bat_action_combo = make_idle_action_combo (w, "suspend");

  w->system_sleep_action_combo = make_idle_action_combo (w, "suspend");
  w->system_inactive_scale = gtk_scale_new_with_range (GTK_ORIENTATION_HORIZONTAL, 0, 120, 1);
  gtk_scale_set_digits (GTK_SCALE (w->system_inactive_scale), 0);
  gtk_scale_set_value_pos (GTK_SCALE (w->system_inactive_scale), GTK_POS_RIGHT);
  gtk_scale_set_draw_value (GTK_SCALE (w->system_inactive_scale), FALSE);
  w->lid_action_combo = make_lid_action_combo (w, "suspend");
  w->system_low_action_combo = gtk_combo_box_text_new ();
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (w->system_low_action_combo), "notify", _("Notify"));
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (w->system_low_action_combo), "suspend", _("Suspend"));
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (w->system_low_action_combo), "poweroff", _("Power off"));
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (w->system_low_action_combo), "command", _("Run command"));
  gtk_combo_box_set_active_id (GTK_COMBO_BOX (w->system_low_action_combo), "notify");
  w->system_critical_action_combo = gtk_combo_box_text_new ();
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (w->system_critical_action_combo), "notify", _("Notify"));
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (w->system_critical_action_combo), "suspend", _("Suspend"));
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (w->system_critical_action_combo), "poweroff", _("Power off"));
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (w->system_critical_action_combo), "command", _("Run command"));
  gtk_combo_box_set_active_id (GTK_COMBO_BOX (w->system_critical_action_combo), "notify");

  {
    GtkWidget *sec1 = gtk_label_new (NULL);
    GtkWidget *sec2 = gtk_label_new (NULL);
    GtkWidget *sec3 = gtk_label_new (NULL);
    GtkWidget *sec4 = gtk_label_new (NULL);
    GtkWidget *inactive_hint = gtk_label_new (_("Never"));
    GtkWidget *low_level_box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *low_suffix = gtk_label_new (_("%"));
    GtkWidget *critical_level_box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *critical_suffix = gtk_label_new (_("%"));

    set_section_header (sec1, "System power saving");
    set_section_header (sec2, "Laptop lid");
    set_section_header (sec3, "Low battery");
    set_section_header (sec4, "Critical battery");
    gtk_widget_set_halign (sec1, GTK_ALIGN_START);
    gtk_widget_set_halign (sec2, GTK_ALIGN_START);
    gtk_widget_set_halign (sec3, GTK_ALIGN_START);
    gtk_widget_set_halign (sec4, GTK_ALIGN_START);
    gtk_widget_set_halign (inactive_hint, GTK_ALIGN_CENTER);

    w->system_inactive_hint_label = inactive_hint;

    w->system_low_level_spin = gtk_spin_button_new_with_range (1, 100, 1);
    gtk_box_pack_start (GTK_BOX (low_level_box), w->system_low_level_spin, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (low_level_box), low_suffix, FALSE, FALSE, 0);

    w->system_critical_level_spin = gtk_spin_button_new_with_range (1, 100, 1);
    gtk_box_pack_start (GTK_BOX (critical_level_box), w->system_critical_level_spin, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (critical_level_box), critical_suffix, FALSE, FALSE, 0);

    gtk_grid_attach (GTK_GRID (system_battery_grid), sec1, 0, 0, 2, 1);
    make_form_row (system_battery_grid, "Mode:", w->system_sleep_action_combo, 1);
    make_form_row (system_battery_grid, "If inactive for", w->system_inactive_scale, 2);
    gtk_grid_attach (GTK_GRID (system_battery_grid), inactive_hint, 1, 3, 1, 1);
    gtk_grid_attach (GTK_GRID (system_battery_grid), sec2, 0, 4, 2, 1);
    make_form_row (system_battery_grid, "When laptop lid is closed:", w->lid_action_combo, 5);
    gtk_grid_attach (GTK_GRID (system_battery_grid), sec3, 0, 6, 2, 1);
    make_form_row (system_battery_grid, "Low battery level:", low_level_box, 7);
    GtkWidget *low_act_lbl = make_form_row (system_battery_grid, "On low battery", w->system_low_action_combo, 8);
    gtk_grid_attach (GTK_GRID (system_battery_grid), sec4, 0, 9, 2, 1);
    make_form_row (system_battery_grid, "Critical battery level:", critical_level_box, 10);
    GtkWidget *crit_act_lbl = make_form_row (system_battery_grid, "On critical battery", w->system_critical_action_combo, 11);
    w->alert_widgets = g_list_prepend (w->alert_widgets, low_act_lbl);
    w->alert_widgets = g_list_prepend (w->alert_widgets, w->system_low_action_combo);
    w->alert_widgets = g_list_prepend (w->alert_widgets, crit_act_lbl);
    w->alert_widgets = g_list_prepend (w->alert_widgets, w->system_critical_action_combo);
  }

  {
    GtkWidget *dummy_sleep = make_idle_action_combo (w, "suspend");
    GtkWidget *dummy_scale = gtk_scale_new_with_range (GTK_ORIENTATION_HORIZONTAL, 0, 120, 1);
    GtkWidget *dummy_lid = make_lid_action_combo (w, "suspend");
    GtkWidget *inactive_hint = gtk_label_new (_("Never"));
    GtkWidget *sec1 = gtk_label_new (NULL);
    GtkWidget *sec2 = gtk_label_new (NULL);

    set_section_header (sec1, "System power saving");
    set_section_header (sec2, "Laptop lid");
    gtk_widget_set_halign (sec1, GTK_ALIGN_START);
    gtk_widget_set_halign (sec2, GTK_ALIGN_START);
    gtk_widget_set_halign (inactive_hint, GTK_ALIGN_CENTER);
    gtk_scale_set_draw_value (GTK_SCALE (dummy_scale), FALSE);
    w->system_inactive_scale_ac = dummy_scale;
    w->system_inactive_hint_label_ac = inactive_hint;
    w->system_sleep_action_combo_ac = dummy_sleep;
    w->lid_action_combo_ac = dummy_lid;
    gtk_range_set_value (GTK_RANGE (dummy_scale), gtk_range_get_value (GTK_RANGE (w->system_inactive_scale)));
    gtk_combo_box_set_active_id (GTK_COMBO_BOX (dummy_sleep),
                                 get_combo_id_or_fallback (GTK_COMBO_BOX (w->system_sleep_action_combo), "suspend"));
    gtk_combo_box_set_active_id (GTK_COMBO_BOX (dummy_lid),
                                 get_combo_id_or_fallback (GTK_COMBO_BOX (w->lid_action_combo), "suspend"));
    g_signal_connect (dummy_scale, "value-changed", G_CALLBACK (slider_value_changed), w);
    g_signal_connect (dummy_sleep, "changed", G_CALLBACK (sleep_action_combo_changed), w);
    g_signal_connect (dummy_lid, "changed", G_CALLBACK (lid_action_combo_changed), w);
    gtk_grid_attach (GTK_GRID (system_ac_grid), sec1, 0, 0, 2, 1);
    make_form_row (system_ac_grid, "Mode:", dummy_sleep, 1);
    make_form_row (system_ac_grid, "If inactive for", dummy_scale, 2);
    gtk_grid_attach (GTK_GRID (system_ac_grid), inactive_hint, 1, 3, 1, 1);
    gtk_grid_attach (GTK_GRID (system_ac_grid), sec2, 0, 4, 2, 1);
    GtkWidget *lid_ac_lbl = make_form_row (system_ac_grid, "When laptop lid is closed:", dummy_lid, 5);
    w->lid_widgets = g_list_prepend (w->lid_widgets, sec2);
    w->lid_widgets = g_list_prepend (w->lid_widgets, lid_ac_lbl);
    w->lid_widgets = g_list_prepend (w->lid_widgets, dummy_lid);
  }

  gtk_box_pack_start (GTK_BOX (system_battery_page), system_battery_grid, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (system_ac_page), system_ac_grid, FALSE, FALSE, 0);
  gtk_notebook_append_page (GTK_NOTEBOOK (system_mode_tabs), system_battery_page, gtk_label_new (_("On battery")));
  gtk_notebook_append_page (GTK_NOTEBOOK (system_mode_tabs), system_ac_page, gtk_label_new (_("Connected to AC")));
  gtk_box_pack_start (GTK_BOX (system_outer_box), system_mode_tabs, FALSE, FALSE, 0);
  gtk_container_add (GTK_CONTAINER (system_outer_frame), system_outer_box);
  gtk_box_pack_start (GTK_BOX (system_page), system_outer_frame, TRUE, TRUE, 0);

  {
    GtkWidget *screen_switch = gtk_switch_new ();
    GtkWidget *screen_timeout = gtk_scale_new_with_range (GTK_ORIENTATION_HORIZONTAL, 0, 120, 1);
    GtkWidget *dim_percent = gtk_scale_new_with_range (GTK_ORIENTATION_HORIZONTAL, 1, 100, 1);
    GtkWidget *dim_timeout = gtk_scale_new_with_range (GTK_ORIENTATION_HORIZONTAL, 0, 60, 1);
    GtkWidget *screen_timeout_hint = gtk_label_new (_("10 min."));
    GtkWidget *dim_percent_hint = gtk_label_new (_("20 %"));
    GtkWidget *dim_timeout_hint = gtk_label_new (_("5 min."));
    GtkWidget *screen_switch_ac = gtk_switch_new ();
    GtkWidget *screen_timeout_ac = gtk_scale_new_with_range (GTK_ORIENTATION_HORIZONTAL, 0, 120, 1);
    GtkWidget *dim_percent_ac = gtk_scale_new_with_range (GTK_ORIENTATION_HORIZONTAL, 1, 100, 1);
    GtkWidget *dim_timeout_ac = gtk_scale_new_with_range (GTK_ORIENTATION_HORIZONTAL, 0, 60, 1);
    GtkWidget *screen_timeout_ac_hint = gtk_label_new (_("10 min."));
    GtkWidget *dim_percent_ac_hint = gtk_label_new (_("20 %"));
    GtkWidget *dim_timeout_ac_hint = gtk_label_new (_("5 min."));
    GtkWidget *sec1 = gtk_label_new (NULL);
    GtkWidget *sec2 = gtk_label_new (NULL);
    GtkWidget *sec1_ac = gtk_label_new (NULL);
    GtkWidget *sec2_ac = gtk_label_new (NULL);

    w->screen_timeout_scale_bat = screen_timeout;
    w->screen_timeout_hint_bat = screen_timeout_hint;
    w->screen_dim_percent_scale_bat = dim_percent;
    w->screen_dim_percent_hint_bat = dim_percent_hint;
    w->screen_dim_timeout_scale_bat = dim_timeout;
    w->screen_dim_timeout_hint_bat = dim_timeout_hint;
    w->screen_settings_switch_bat = screen_switch;

    w->screen_timeout_scale_ac = screen_timeout_ac;
    w->screen_timeout_hint_ac = screen_timeout_ac_hint;
    w->screen_dim_percent_scale_ac = dim_percent_ac;
    w->screen_dim_percent_hint_ac = dim_percent_ac_hint;
    w->screen_dim_timeout_scale_ac = dim_timeout_ac;
    w->screen_dim_timeout_hint_ac = dim_timeout_ac_hint;
    w->screen_settings_switch_ac = screen_switch_ac;

    gtk_switch_set_active (GTK_SWITCH (screen_switch), TRUE);
    gtk_switch_set_active (GTK_SWITCH (screen_switch_ac), TRUE);

    gtk_range_set_value (GTK_RANGE (screen_timeout), 10);
    gtk_range_set_value (GTK_RANGE (dim_percent), 20);
    gtk_range_set_value (GTK_RANGE (dim_timeout), 5);
    gtk_range_set_value (GTK_RANGE (screen_timeout_ac), 10);
    gtk_range_set_value (GTK_RANGE (dim_percent_ac), 20);
    gtk_range_set_value (GTK_RANGE (dim_timeout_ac), 5);

    g_signal_connect (screen_timeout, "value-changed", G_CALLBACK (slider_value_changed), w);
    g_signal_connect (dim_percent, "value-changed", G_CALLBACK (slider_value_changed), w);
    g_signal_connect (dim_timeout, "value-changed", G_CALLBACK (slider_value_changed), w);
    g_signal_connect (screen_timeout_ac, "value-changed", G_CALLBACK (slider_value_changed), w);
    g_signal_connect (dim_percent_ac, "value-changed", G_CALLBACK (slider_value_changed), w);
    g_signal_connect (dim_timeout_ac, "value-changed", G_CALLBACK (slider_value_changed), w);
    g_signal_connect (w->system_inactive_scale, "value-changed", G_CALLBACK (slider_value_changed), w);
    g_signal_connect (screen_switch, "notify::active", G_CALLBACK (screen_switch_toggled), w);
    g_signal_connect (screen_switch_ac, "notify::active", G_CALLBACK (screen_switch_toggled), w);

    set_section_header (sec1, "Display power settings");
    set_section_header (sec2, "Dimming");
    set_section_header (sec1_ac, "Display power settings");
    set_section_header (sec2_ac, "Dimming");
    gtk_widget_set_halign (sec1, GTK_ALIGN_START);
    gtk_widget_set_halign (sec2, GTK_ALIGN_START);
    gtk_widget_set_halign (sec1_ac, GTK_ALIGN_START);
    gtk_widget_set_halign (sec2_ac, GTK_ALIGN_START);
    gtk_widget_set_halign (screen_switch, GTK_ALIGN_END);
    gtk_widget_set_halign (screen_switch_ac, GTK_ALIGN_END);
    gtk_widget_set_hexpand (screen_switch, FALSE);
    gtk_widget_set_hexpand (screen_switch_ac, FALSE);
    gtk_widget_set_halign (screen_timeout_hint, GTK_ALIGN_CENTER);
    gtk_widget_set_halign (dim_percent_hint, GTK_ALIGN_CENTER);
    gtk_widget_set_halign (dim_timeout_hint, GTK_ALIGN_CENTER);
    gtk_widget_set_halign (screen_timeout_ac_hint, GTK_ALIGN_CENTER);
    gtk_widget_set_halign (dim_percent_ac_hint, GTK_ALIGN_CENTER);
    gtk_widget_set_halign (dim_timeout_ac_hint, GTK_ALIGN_CENTER);

    gtk_scale_set_draw_value (GTK_SCALE (screen_timeout), FALSE);
    gtk_scale_set_draw_value (GTK_SCALE (dim_percent), FALSE);
    gtk_scale_set_draw_value (GTK_SCALE (dim_timeout), FALSE);
    gtk_scale_set_draw_value (GTK_SCALE (screen_timeout_ac), FALSE);
    gtk_scale_set_draw_value (GTK_SCALE (dim_percent_ac), FALSE);
    gtk_scale_set_draw_value (GTK_SCALE (dim_timeout_ac), FALSE);

    gtk_grid_attach (GTK_GRID (screen_battery_grid), sec1, 0, 0, 1, 1);
    gtk_grid_attach (GTK_GRID (screen_battery_grid), screen_switch, 1, 0, 1, 1);
    make_form_row (screen_battery_grid, "Turn off in", screen_timeout, 1);
    gtk_grid_attach (GTK_GRID (screen_battery_grid), screen_timeout_hint, 1, 2, 1, 1);
    gtk_grid_attach (GTK_GRID (screen_battery_grid), sec2, 0, 3, 2, 1);
    make_form_row (screen_battery_grid, "Dim level", dim_percent, 4);
    gtk_grid_attach (GTK_GRID (screen_battery_grid), dim_percent_hint, 1, 5, 1, 1);
    make_form_row (screen_battery_grid, "Dim in", dim_timeout, 6);
    gtk_grid_attach (GTK_GRID (screen_battery_grid), dim_timeout_hint, 1, 7, 1, 1);

    gtk_grid_attach (GTK_GRID (screen_ac_grid), sec1_ac, 0, 0, 1, 1);
    gtk_grid_attach (GTK_GRID (screen_ac_grid), screen_switch_ac, 1, 0, 1, 1);
    make_form_row (screen_ac_grid, "Turn off in", screen_timeout_ac, 1);
    gtk_grid_attach (GTK_GRID (screen_ac_grid), screen_timeout_ac_hint, 1, 2, 1, 1);
    gtk_grid_attach (GTK_GRID (screen_ac_grid), sec2_ac, 0, 3, 2, 1);
    make_form_row (screen_ac_grid, "Dim level", dim_percent_ac, 4);
    gtk_grid_attach (GTK_GRID (screen_ac_grid), dim_percent_ac_hint, 1, 5, 1, 1);
    make_form_row (screen_ac_grid, "Dim in", dim_timeout_ac, 6);
    gtk_grid_attach (GTK_GRID (screen_ac_grid), dim_timeout_ac_hint, 1, 7, 1, 1);
  }

  gtk_box_pack_start (GTK_BOX (screen_battery_page), screen_battery_grid, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (screen_ac_page), screen_ac_grid, FALSE, FALSE, 0);
  gtk_notebook_append_page (GTK_NOTEBOOK (screen_mode_tabs), screen_battery_page, gtk_label_new (_("On battery")));
  gtk_notebook_append_page (GTK_NOTEBOOK (screen_mode_tabs), screen_ac_page, gtk_label_new (_("Connected to AC")));
  gtk_box_pack_start (GTK_BOX (screen_outer_box), screen_mode_tabs, FALSE, FALSE, 0);
  gtk_container_add (GTK_CONTAINER (screen_outer_frame), screen_outer_box);
  gtk_box_pack_start (GTK_BOX (screen_page), screen_outer_frame, TRUE, TRUE, 0);

  {
    GtkTreeSelection *selection = NULL;
    GtkCellRenderer *renderer = gtk_cell_renderer_text_new ();
    GtkTreeViewColumn *column = gtk_tree_view_column_new_with_attributes ("", renderer, "markup", 0, NULL);

    w->devices_store = gtk_list_store_new (2, G_TYPE_STRING, G_TYPE_STRING);
    w->devices_tree = gtk_tree_view_new_with_model (GTK_TREE_MODEL (w->devices_store));

    gtk_tree_view_append_column (GTK_TREE_VIEW (w->devices_tree), column);
    selection = gtk_tree_view_get_selection (GTK_TREE_VIEW (w->devices_tree));
    g_signal_connect (selection, "changed", G_CALLBACK (devices_selection_changed), w);

    gtk_container_add (GTK_CONTAINER (device_list_scroller), w->devices_tree);
    gtk_widget_set_size_request (device_list_scroller, 230, 280);
    gtk_paned_pack1 (GTK_PANED (devices_paned), device_list_scroller, FALSE, FALSE);

    w->device_value_name = gtk_label_new ("-");
    w->device_value_type = gtk_label_new ("-");
    w->device_value_power = gtk_label_new ("-");
    w->device_value_model = gtk_label_new ("-");
    w->device_value_technology = gtk_label_new ("-");
    w->device_value_level = gtk_label_new ("-");
    w->device_value_full_design = gtk_label_new ("-");
    w->device_value_full = gtk_label_new ("-");
    w->device_value_rate = gtk_label_new ("-");
    w->device_value_voltage = gtk_label_new ("-");
    w->device_value_serial = gtk_label_new ("-");

    make_labeled_row (device_detail_grid, "Device", w->device_value_name, 0);
    make_labeled_row (device_detail_grid, "Type", w->device_value_type, 1);
    make_labeled_row (device_detail_grid, "Power source", w->device_value_power, 2);
    make_labeled_row (device_detail_grid, "Model", w->device_value_model, 3);
    make_labeled_row (device_detail_grid, "Technology", w->device_value_technology, 4);
    make_labeled_row (device_detail_grid, "Current charge level", w->device_value_level, 5);
    make_labeled_row (device_detail_grid, "Full charge (design)", w->device_value_full_design, 6);
    make_labeled_row (device_detail_grid, "Full charge", w->device_value_full, 7);
    make_labeled_row (device_detail_grid, "Charge rate", w->device_value_rate, 8);
    make_labeled_row (device_detail_grid, "Voltage", w->device_value_voltage, 9);
    make_labeled_row (device_detail_grid, "Serial", w->device_value_serial, 10);

    gtk_paned_pack2 (GTK_PANED (devices_paned), device_detail_grid, TRUE, FALSE);
  }

  reload_devices (w);

  gtk_widget_set_hexpand (devices_refresh_btn, FALSE);
  gtk_widget_set_halign (devices_refresh_btn, GTK_ALIGN_START);
  gtk_box_pack_start (GTK_BOX (devices_box), devices_paned, TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (devices_box), devices_refresh_btn, FALSE, FALSE, 0);
  gtk_container_add (GTK_CONTAINER (devices_frame), devices_box);
  gtk_box_pack_start (GTK_BOX (devices_page), devices_frame, TRUE, TRUE, 0);

  if (w->debug_mode) {
    GtkWidget *sec1 = gtk_label_new (NULL);
    GtkWidget *sec2 = gtk_label_new (NULL);
    GtkWidget *sec3 = gtk_label_new (NULL);
    GtkWidget *diag_buttons = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *diag_status_swayidle = gtk_label_new ("-");
    GtkWidget *diag_status_powerd = gtk_label_new ("-");
    GtkWidget *diag_open_settings_btn = gtk_button_new_with_label (_("settings.ini"));
    GtkWidget *diag_open_swayidle_btn = gtk_button_new_with_label (_("swayidle config"));
    GtkWidget *diag_open_runtime_btn = gtk_button_new_with_label (_("runtime-state.ini"));
    GtkWidget *diag_path_settings = gtk_label_new ("-");
    GtkWidget *diag_path_swayidle = gtk_label_new ("-");
    GtkWidget *diag_path_runtime = gtk_label_new ("-");

    diagnostics_page = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
    diag_frame = gtk_frame_new (NULL);
    diag_grid = gtk_grid_new ();
    diag_refresh_btn = make_button_with_icon ("Refresh diagnostics", "view-refresh");
    diag_sim_low_btn = make_button_with_icon ("Simulate low", "dialog-warning");
    diag_sim_critical_btn = make_button_with_icon ("Simulate critical", "dialog-error");
    diag_errors_scroller = gtk_scrolled_window_new (NULL, NULL);
    w->diag_errors_view = gtk_text_view_new ();

    w->diag_status_swayidle = diag_status_swayidle;
    w->diag_status_powerd = diag_status_powerd;
    w->diag_open_settings_btn = diag_open_settings_btn;
    w->diag_open_swayidle_btn = diag_open_swayidle_btn;
    w->diag_open_runtime_btn = diag_open_runtime_btn;
    w->diag_path_settings = diag_path_settings;
    w->diag_path_swayidle = diag_path_swayidle;
    w->diag_path_runtime = diag_path_runtime;

    gtk_grid_set_row_spacing (GTK_GRID (diag_grid), 8);
    gtk_grid_set_column_spacing (GTK_GRID (diag_grid), 8);
    gtk_style_context_add_class (gtk_widget_get_style_context (diag_frame), "main-pane");
    gtk_frame_set_shadow_type (GTK_FRAME (diag_frame), GTK_SHADOW_NONE);

    set_section_header (sec1, "Services");
    set_section_header (sec2, "Paths");
    set_section_header (sec3, "Recent errors");
    gtk_widget_set_halign (sec1, GTK_ALIGN_START);
    gtk_widget_set_halign (sec2, GTK_ALIGN_START);
    gtk_widget_set_halign (sec3, GTK_ALIGN_START);

    gtk_widget_set_halign (diag_status_swayidle, GTK_ALIGN_START);
    gtk_widget_set_halign (diag_status_powerd, GTK_ALIGN_START);
    gtk_widget_set_halign (diag_path_settings, GTK_ALIGN_START);
    gtk_widget_set_halign (diag_path_swayidle, GTK_ALIGN_START);
    gtk_widget_set_halign (diag_path_runtime, GTK_ALIGN_START);
    gtk_widget_set_halign (diag_open_settings_btn, GTK_ALIGN_START);
    gtk_widget_set_halign (diag_open_swayidle_btn, GTK_ALIGN_START);
    gtk_widget_set_halign (diag_open_runtime_btn, GTK_ALIGN_START);

    gtk_text_view_set_editable (GTK_TEXT_VIEW (w->diag_errors_view), FALSE);
    gtk_text_view_set_cursor_visible (GTK_TEXT_VIEW (w->diag_errors_view), FALSE);
    gtk_text_view_set_wrap_mode (GTK_TEXT_VIEW (w->diag_errors_view), GTK_WRAP_WORD_CHAR);
    gtk_widget_set_vexpand (diag_errors_scroller, TRUE);
    gtk_widget_set_hexpand (diag_errors_scroller, TRUE);
    gtk_container_add (GTK_CONTAINER (diag_errors_scroller), w->diag_errors_view);

    gtk_grid_attach (GTK_GRID (diag_grid), sec1, 0, 0, 2, 1);
    make_labeled_row (diag_grid, "swayidle.service", diag_status_swayidle, 1);
    make_labeled_row (diag_grid, "wayland-powerd.service", diag_status_powerd, 2);

    gtk_grid_attach (GTK_GRID (diag_grid), sec2, 0, 3, 2, 1);
    gtk_grid_attach (GTK_GRID (diag_grid), diag_open_settings_btn, 0, 4, 1, 1);
    gtk_grid_attach (GTK_GRID (diag_grid), diag_path_settings, 1, 4, 1, 1);
    gtk_grid_attach (GTK_GRID (diag_grid), diag_open_swayidle_btn, 0, 5, 1, 1);
    gtk_grid_attach (GTK_GRID (diag_grid), diag_path_swayidle, 1, 5, 1, 1);
    gtk_grid_attach (GTK_GRID (diag_grid), diag_open_runtime_btn, 0, 6, 1, 1);
    gtk_grid_attach (GTK_GRID (diag_grid), diag_path_runtime, 1, 6, 1, 1);

    gtk_grid_attach (GTK_GRID (diag_grid), sec3, 0, 7, 2, 1);
    gtk_grid_attach (GTK_GRID (diag_grid), diag_errors_scroller, 0, 8, 2, 1);

    gtk_box_pack_start (GTK_BOX (diag_buttons), diag_refresh_btn, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (diag_buttons), diag_sim_low_btn, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (diag_buttons), diag_sim_critical_btn, FALSE, FALSE, 0);
    gtk_grid_attach (GTK_GRID (diag_grid), diag_buttons, 0, 9, 2, 1);

    gtk_container_add (GTK_CONTAINER (diag_frame), diag_grid);
    gtk_box_pack_start (GTK_BOX (diagnostics_page), diag_frame, TRUE, TRUE, 0);
  }

  gtk_notebook_append_page (GTK_NOTEBOOK (notebook), general_page, gtk_label_new (_("General")));
  gtk_notebook_append_page (GTK_NOTEBOOK (notebook), system_page, gtk_label_new (_("System")));
  gtk_notebook_append_page (GTK_NOTEBOOK (notebook), screen_page, gtk_label_new (_("Screen")));
  gtk_notebook_append_page (GTK_NOTEBOOK (notebook), devices_page, gtk_label_new (_("Devices")));
  if (w->debug_mode && diagnostics_page != NULL)
    gtk_notebook_append_page (GTK_NOTEBOOK (notebook), diagnostics_page, gtk_label_new (_("Diagnostics")));

  w->system_mode_tabs = system_mode_tabs;
  w->screen_mode_tabs = screen_mode_tabs;

  {
    gboolean battery_present = has_battery_device ();
    gboolean hide_battery_tabs = (!w->debug_mode && !battery_present);
    gboolean on_battery = FALSE;
    g_autofree gchar *power_source = NULL;

    detect_on_battery (&on_battery, &power_source, NULL);

    if (hide_battery_tabs) {
      /* no_show_all() stops the later show_all() from re-showing these pages;
         a GtkNotebook hides a tab whenever its page child is not visible. */
      gtk_widget_set_no_show_all (system_battery_page, TRUE);
      gtk_widget_hide (system_battery_page);
      gtk_widget_set_no_show_all (screen_battery_page, TRUE);
      gtk_widget_hide (screen_battery_page);
      gtk_widget_set_no_show_all (devices_page, TRUE);
      gtk_widget_hide (devices_page);

      for (GList *l = w->lid_widgets; l != NULL; l = l->next) {
        gtk_widget_set_no_show_all (GTK_WIDGET (l->data), TRUE);
        gtk_widget_hide (GTK_WIDGET (l->data));
      }
    }

    /* page 0 = "On battery", page 1 = "Connected to AC"; applied after show_all(). */
    w->default_mode_page = (on_battery && !hide_battery_tabs) ? 0 : 1;
  }

  {
    g_autofree gchar *batticonplus = g_find_program_in_path ("batticonplus");

    if (!w->debug_mode && batticonplus != NULL) {
      for (GList *l = w->alert_widgets; l != NULL; l = l->next) {
        gtk_widget_set_no_show_all (GTK_WIDGET (l->data), TRUE);
        gtk_widget_hide (GTK_WIDGET (l->data));
      }
    }
  }

  w->logind_pending_label = gtk_label_new (NULL);
  gtk_widget_set_halign (w->logind_pending_label, GTK_ALIGN_START);
  gtk_label_set_xalign (GTK_LABEL (w->logind_pending_label), 0.0);
  gtk_label_set_ellipsize (GTK_LABEL (w->logind_pending_label), PANGO_ELLIPSIZE_END);
  gtk_style_context_add_class (gtk_widget_get_style_context (w->logind_pending_label), "status");
  gtk_widget_set_margin_top (w->logind_pending_label, 2);
  gtk_widget_set_no_show_all (w->logind_pending_label, TRUE);
  gtk_widget_hide (w->logind_pending_label);
  gtk_box_pack_start (GTK_BOX (root), w->logind_pending_label, FALSE, FALSE, 0);

  w->status_label = gtk_label_new ("");
  gtk_widget_set_halign (w->status_label, GTK_ALIGN_START);
  gtk_style_context_add_class (gtk_widget_get_style_context (w->status_label), "status");
  gtk_widget_set_margin_top (w->status_label, 2);
  gtk_widget_hide (w->status_label);

  gtk_box_pack_start (GTK_BOX (root), w->status_label, FALSE, FALSE, 0);

  gtk_widget_set_hexpand (actions_spacer, TRUE);
  gtk_box_pack_start (GTK_BOX (left_actions), help_btn, FALSE, FALSE, 0);
  if (w->debug_mode) {
    gtk_box_pack_start (GTK_BOX (left_actions), log_btn, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (left_actions), copy_status_btn, FALSE, FALSE, 0);
  }
  gtk_box_pack_start (GTK_BOX (left_actions), status_btn, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (right_actions), cancel_btn, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (right_actions), apply_btn, FALSE, FALSE, 0);

  gtk_box_pack_start (GTK_BOX (actions), left_actions, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (actions), actions_spacer, TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (actions), right_actions, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (root), actions, FALSE, FALSE, 0);

  g_signal_connect (help_btn, "clicked", G_CALLBACK (help_clicked), w);
  g_signal_connect (log_btn, "clicked", G_CALLBACK (log_clicked), w);
  g_signal_connect (copy_status_btn, "clicked", G_CALLBACK (copy_status_clicked), w);
  g_signal_connect (status_btn, "clicked", G_CALLBACK (status_clicked), w);
  g_signal_connect (cancel_btn, "clicked", G_CALLBACK (cancel_clicked), w);
  g_signal_connect (apply_btn, "clicked", G_CALLBACK (apply_clicked), w);
  g_signal_connect (devices_refresh_btn, "clicked", G_CALLBACK (devices_refresh_clicked), w);
  g_signal_connect (w->profile_combo, "changed", G_CALLBACK (profile_combo_changed), w);
  g_signal_connect (w->system_sleep_action_combo, "changed", G_CALLBACK (sleep_action_combo_changed), w);
  g_signal_connect (w->lid_action_combo, "changed", G_CALLBACK (lid_action_combo_changed), w);
  g_signal_connect (w->system_low_level_spin, "value-changed", G_CALLBACK (threshold_spin_changed), w);
  g_signal_connect (w->system_critical_level_spin, "value-changed", G_CALLBACK (threshold_spin_changed), w);
  if (w->debug_mode && diag_refresh_btn != NULL) {
    g_signal_connect (diag_refresh_btn, "clicked", G_CALLBACK (diagnostics_refresh_clicked), w);
    g_signal_connect (diag_sim_low_btn, "clicked", G_CALLBACK (simulate_low_clicked), w);
    g_signal_connect (diag_sim_critical_btn, "clicked", G_CALLBACK (simulate_critical_clicked), w);
    g_signal_connect (w->diag_open_settings_btn, "clicked", G_CALLBACK (diagnostics_open_path_clicked), w);
    g_signal_connect (w->diag_open_swayidle_btn, "clicked", G_CALLBACK (diagnostics_open_path_clicked), w);
    g_signal_connect (w->diag_open_runtime_btn, "clicked", G_CALLBACK (diagnostics_open_path_clicked), w);
  }

  return root;
}

static gboolean
periodic_refresh (gpointer user_data)
{
  AppWidgets *w = user_data;
  sync_power_source_label_from_profile (w);
  update_logind_pending_notice (w);
  return G_SOURCE_CONTINUE;
}

int
main (int argc,
      char **argv)
{
  AppWidgets w = { 0 };

  setlocale (LC_ALL, "");
  bindtextdomain (GETTEXT_PACKAGE, LOCALEDIR);
  bind_textdomain_codeset (GETTEXT_PACKAGE, "UTF-8");
  textdomain (GETTEXT_PACKAGE);

  extract_debug_flag (&argc, &argv, &w.debug_mode);
  gtk_init (&argc, &argv);
  apply_css ();
  set_last_operation_log (&w, _("Operation log"), _("No operations have been performed yet."));
  detect_power_capabilities (&w);

  w.window = gtk_window_new (GTK_WINDOW_TOPLEVEL);
  gtk_window_set_title (GTK_WINDOW (w.window), _("Power Manager"));
  gtk_window_set_icon_name (GTK_WINDOW (w.window), "wayland-power-manager");
  gtk_window_set_role (GTK_WINDOW (w.window), "wayland-power-manager");
  gtk_window_set_default_size (GTK_WINDOW (w.window), 640, 540);

  GtkWidget *root = build_ui (&w);
  gtk_container_add (GTK_CONTAINER (w.window), root);

  load_settings (&w);
  update_threshold_validation_ui (&w);
  update_slider_hints (&w);
  update_screen_tab_sensitivity (&w);
  {
    gboolean created = FALSE;
    g_autoptr(GError) error = NULL;

    if (!ensure_swayidle_config_exists (&w, &created, &error)) {
      if (error != NULL)
        set_status (&w, error->message);
    } else if (created) {
      set_status (&w, _("Created default ~/.config/swayidle/config."));
    }
  }
  {
    gboolean created = FALSE;
    g_autoptr(GError) error = NULL;

    if (!ensure_logind_dropin_exists (&w, &created, &error)) {
      if (error != NULL)
        set_status (&w, error->message);
    } else if (created) {
      set_status (&w, _("Initialized logind settings from current system configuration."));
    }
  }
  sync_power_source_label_from_profile (&w);
  diagnostics_refresh (&w);

  g_signal_connect (w.window, "destroy", G_CALLBACK (gtk_main_quit), NULL);
  gtk_widget_show_all (w.window);

  gtk_notebook_set_current_page (GTK_NOTEBOOK (w.system_mode_tabs), w.default_mode_page);
  gtk_notebook_set_current_page (GTK_NOTEBOOK (w.screen_mode_tabs), w.default_mode_page);

  update_logind_pending_notice (&w);
  g_timeout_add_seconds (5, periodic_refresh, &w);

  gtk_main ();

  g_list_free (w.alert_widgets);
  g_list_free (w.lid_widgets);
  g_free (w.last_op_title);
  g_free (w.last_op_body);
  return 0;
}
