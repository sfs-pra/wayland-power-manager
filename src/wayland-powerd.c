#include <gio/gio.h>
#include <glib-unix.h>
#include <libintl.h>
#include <locale.h>
#include <signal.h>

#define _(String) gettext (String)

#ifndef GETTEXT_PACKAGE
#define GETTEXT_PACKAGE "wayland-power-manager"
#endif

#ifndef LOCALEDIR
#define LOCALEDIR "/usr/share/locale"
#endif

typedef struct {
  gint low_threshold;
  gchar *low_action;
  gint critical_threshold;
  gchar *critical_action;
  gchar *low_command;
  gchar *critical_command;
} BatterySettings;

typedef struct {
  gchar *default_profile;
  gchar *lock_command;
  gboolean lock_on_sleep;
  gint sleep_timeout_battery_sec;
  gchar *sleep_action_battery;
  gint sleep_timeout_ac_sec;
  gchar *sleep_action_ac;
  gboolean screen_battery_enabled;
  gint screen_battery_timeout_min;
  gboolean screen_ac_enabled;
  gint screen_ac_timeout_min;
} PowerPolicySettings;

typedef struct {
  gboolean low_triggered;
  gboolean critical_triggered;
  gboolean battery_alerts_enabled;
  GMainLoop *loop;
} YesemonState;

static gchar *
read_sysfs_attr (const gchar *dev,
                 const gchar *attr);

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
is_valid_action (const gchar *action)
{
  return g_strcmp0 (action, "notify") == 0 ||
         g_strcmp0 (action, "suspend") == 0 ||
         g_strcmp0 (action, "poweroff") == 0 ||
         g_strcmp0 (action, "command") == 0;
}

static void
settings_init_defaults (BatterySettings *s)
{
  s->low_threshold = 20;
  s->low_action = g_strdup ("notify");
  s->critical_threshold = 10;
  s->critical_action = g_strdup ("notify");
  s->low_command = g_strdup ("notify-send \\\"Low battery\\\" \\\"Check power\\\"");
  s->critical_command = g_strdup ("notify-send \\\"Critical battery\\\" \\\"Action required\\\"");
}

static void
settings_clear (BatterySettings *s)
{
  g_free (s->low_action);
  g_free (s->critical_action);
  g_free (s->low_command);
  g_free (s->critical_command);
  s->low_action = NULL;
  s->critical_action = NULL;
  s->low_command = NULL;
  s->critical_command = NULL;
}

static void
policy_init_defaults (PowerPolicySettings *p)
{
  p->default_profile = g_strdup ("auto");
  p->lock_command = g_strdup ("swaylock -f");
  p->lock_on_sleep = TRUE;
  p->sleep_timeout_battery_sec = 600;
  p->sleep_action_battery = g_strdup ("suspend");
  p->sleep_timeout_ac_sec = 600;
  p->sleep_action_ac = g_strdup ("suspend");
  p->screen_battery_enabled = TRUE;
  p->screen_battery_timeout_min = 10;
  p->screen_ac_enabled = TRUE;
  p->screen_ac_timeout_min = 10;
}

static void
policy_clear (PowerPolicySettings *p)
{
  g_free (p->default_profile);
  g_free (p->lock_command);
  g_free (p->sleep_action_battery);
  g_free (p->sleep_action_ac);
  p->default_profile = NULL;
  p->lock_command = NULL;
  p->sleep_action_battery = NULL;
  p->sleep_action_ac = NULL;
}

static gchar *
get_settings_path (void)
{
  return g_build_filename (g_get_user_config_dir (), "wayland-power-manager", "settings.ini", NULL);
}

static gchar *
get_runtime_state_path (void)
{
  return g_build_filename (g_get_user_config_dir (), "wayland-power-manager", "runtime-state.ini", NULL);
}

static void
read_policy_settings (PowerPolicySettings *p)
{
  g_autoptr(GKeyFile) key = g_key_file_new ();
  g_autofree gchar *path = get_settings_path ();

  policy_init_defaults (p);

  if (!g_key_file_load_from_file (key, path, G_KEY_FILE_NONE, NULL))
    return;

  if (g_key_file_has_key (key, "general", "default_profile", NULL)) {
    g_free (p->default_profile);
    p->default_profile = g_key_file_get_string (key, "general", "default_profile", NULL);
    if (p->default_profile == NULL || *p->default_profile == '\0') {
      g_free (p->default_profile);
      p->default_profile = g_strdup ("auto");
    }
  }

  if (g_key_file_has_key (key, "general", "lock_command", NULL)) {
    g_free (p->lock_command);
    p->lock_command = g_key_file_get_string (key, "general", "lock_command", NULL);
    if (p->lock_command == NULL || *p->lock_command == '\0') {
      g_free (p->lock_command);
      p->lock_command = g_strdup ("swaylock -f");
    }
  }

  if (g_key_file_has_key (key, "system", "lock_on_sleep", NULL))
    p->lock_on_sleep = g_key_file_get_boolean (key, "system", "lock_on_sleep", NULL);

  if (g_key_file_has_key (key, "system", "inactive_timeout_sec_battery", NULL))
    p->sleep_timeout_battery_sec = MAX (0, g_key_file_get_integer (key, "system", "inactive_timeout_sec_battery", NULL));
  else if (g_key_file_has_key (key, "system", "inactive_timeout_sec", NULL))
    p->sleep_timeout_battery_sec = MAX (0, g_key_file_get_integer (key, "system", "inactive_timeout_sec", NULL));

  if (g_key_file_has_key (key, "system", "inactive_timeout_sec_ac", NULL))
    p->sleep_timeout_ac_sec = MAX (0, g_key_file_get_integer (key, "system", "inactive_timeout_sec_ac", NULL));
  else if (g_key_file_has_key (key, "system", "inactive_timeout_sec", NULL))
    p->sleep_timeout_ac_sec = MAX (0, g_key_file_get_integer (key, "system", "inactive_timeout_sec", NULL));

  if (g_key_file_has_key (key, "system", "sleep_action_battery", NULL)) {
    g_free (p->sleep_action_battery);
    p->sleep_action_battery = g_key_file_get_string (key, "system", "sleep_action_battery", NULL);
  } else if (g_key_file_has_key (key, "system", "sleep_action", NULL)) {
    g_free (p->sleep_action_battery);
    p->sleep_action_battery = g_key_file_get_string (key, "system", "sleep_action", NULL);
  }

  if (g_key_file_has_key (key, "system", "sleep_action_ac", NULL)) {
    g_free (p->sleep_action_ac);
    p->sleep_action_ac = g_key_file_get_string (key, "system", "sleep_action_ac", NULL);
  } else if (g_key_file_has_key (key, "system", "sleep_action", NULL)) {
    g_free (p->sleep_action_ac);
    p->sleep_action_ac = g_key_file_get_string (key, "system", "sleep_action", NULL);
  }

  if (g_key_file_has_key (key, "screen", "battery_enabled", NULL))
    p->screen_battery_enabled = g_key_file_get_boolean (key, "screen", "battery_enabled", NULL);
  if (g_key_file_has_key (key, "screen", "battery_timeout_min", NULL))
    p->screen_battery_timeout_min = MAX (0, g_key_file_get_integer (key, "screen", "battery_timeout_min", NULL));

  if (g_key_file_has_key (key, "screen", "ac_enabled", NULL))
    p->screen_ac_enabled = g_key_file_get_boolean (key, "screen", "ac_enabled", NULL);
  if (g_key_file_has_key (key, "screen", "ac_timeout_min", NULL))
    p->screen_ac_timeout_min = MAX (0, g_key_file_get_integer (key, "screen", "ac_timeout_min", NULL));

  if (p->sleep_action_battery == NULL || *p->sleep_action_battery == '\0') {
    g_clear_pointer (&p->sleep_action_battery, g_free);
    p->sleep_action_battery = g_strdup ("suspend");
  }

  if (p->sleep_action_ac == NULL || *p->sleep_action_ac == '\0') {
    g_clear_pointer (&p->sleep_action_ac, g_free);
    p->sleep_action_ac = g_strdup ("suspend");
  }
}

static gboolean
get_dbus_bool_property (GDBusConnection *conn,
                        const gchar *bus_name,
                        const gchar *object_path,
                        const gchar *interface_name,
                        const gchar *property_name,
                        gboolean *value)
{
  g_autoptr(GVariant) reply = NULL;
  g_autoptr(GVariant) v = NULL;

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
                                       NULL);
  if (reply == NULL)
    return FALSE;

  g_variant_get (reply, "(@v)", &v);
  if (!g_variant_is_of_type (v, G_VARIANT_TYPE_BOOLEAN))
    return FALSE;

  *value = g_variant_get_boolean (v);
  return TRUE;
}

static gboolean
detect_on_battery_with_source (gboolean *on_battery,
                               gchar **source_out)
{
  g_autoptr(GDBusConnection) conn = NULL;
  gboolean value = FALSE;
  gboolean saw_battery = FALSE;
  g_autoptr(GDir) dir = NULL;
  const gchar *entry = NULL;

  conn = g_bus_get_sync (G_BUS_TYPE_SYSTEM, NULL, NULL);
  if (conn != NULL) {
    if (get_dbus_bool_property (conn,
                                "org.freedesktop.UPower",
                                "/org/freedesktop/UPower",
                                "org.freedesktop.UPower",
                                "OnBattery",
                                &value)) {
      *on_battery = value;
      *source_out = g_strdup ("UPower");
      return TRUE;
    }

    if (get_dbus_bool_property (conn,
                                "org.freedesktop.login1",
                                "/org/freedesktop/login1",
                                "org.freedesktop.login1.Manager",
                                "OnExternalPower",
                                &value)) {
      *on_battery = !value;
      *source_out = g_strdup ("logind");
      return TRUE;
    }
  }

  dir = g_dir_open ("/sys/class/power_supply", 0, NULL);
  if (dir == NULL)
    return FALSE;

  while ((entry = g_dir_read_name (dir)) != NULL) {
    g_autofree gchar *type = read_sysfs_attr (entry, "type");
    if (g_strcmp0 (type, "Battery") == 0)
      saw_battery = TRUE;

    if (g_strcmp0 (type, "Mains") == 0 || g_strcmp0 (type, "AC") == 0 || g_strcmp0 (type, "USB") == 0) {
      g_autofree gchar *online = read_sysfs_attr (entry, "online");
      if (online != NULL && g_strcmp0 (online, "1") == 0) {
        *on_battery = FALSE;
        *source_out = g_strdup ("sysfs-mains");
        return TRUE;
      }
    }
  }

  if (saw_battery) {
    *on_battery = TRUE;
    *source_out = g_strdup ("sysfs-battery");
    return TRUE;
  }

  return FALSE;
}

static gboolean
store_settings (GKeyFile *key,
                const gchar *path,
                const BatterySettings *s)
{
  g_autofree gchar *dir = g_path_get_dirname (path);
  g_autofree gchar *data = NULL;
  gsize len = 0;

  if (g_mkdir_with_parents (dir, 0700) != 0)
    return FALSE;

  g_key_file_set_integer (key, "system", "low_level_percent", s->low_threshold);
  g_key_file_set_string (key, "system", "low_action", s->low_action);
  g_key_file_set_integer (key, "system", "critical_level_percent", s->critical_threshold);
  g_key_file_set_string (key, "system", "critical_action", s->critical_action);
  g_key_file_set_string (key, "general", "low_battery_command", s->low_command != NULL ? s->low_command : "");
  g_key_file_set_string (key, "general", "critical_battery_command", s->critical_command != NULL ? s->critical_command : "");

  data = g_key_file_to_data (key, &len, NULL);
  if (data == NULL)
    return FALSE;

  return g_file_set_contents (path, data, (gssize) len, NULL);
}

static gboolean
read_settings (BatterySettings *s)
{
  g_autoptr(GKeyFile) key = g_key_file_new ();
  g_autofree gchar *path = get_settings_path ();
  gboolean changed = FALSE;

  settings_init_defaults (s);

  if (!g_key_file_load_from_file (key, path, G_KEY_FILE_NONE, NULL))
    changed = TRUE;

  if (g_key_file_has_key (key, "system", "low_level_percent", NULL)) {
    gint v = g_key_file_get_integer (key, "system", "low_level_percent", NULL);
    if (v >= 1 && v <= 100) {
      s->low_threshold = v;
    } else {
      changed = TRUE;
    }
  } else {
    changed = TRUE;
  }

  if (g_key_file_has_key (key, "system", "critical_level_percent", NULL)) {
    gint v = g_key_file_get_integer (key, "system", "critical_level_percent", NULL);
    if (v >= 1 && v <= 100) {
      s->critical_threshold = v;
    } else {
      changed = TRUE;
    }
  } else {
    changed = TRUE;
  }

  if (g_key_file_has_key (key, "system", "low_action", NULL)) {
    g_autofree gchar *v = g_key_file_get_string (key, "system", "low_action", NULL);
    if (is_valid_action (v)) {
      g_free (s->low_action);
      s->low_action = g_strdup (v);
    } else {
      changed = TRUE;
    }
  } else {
    changed = TRUE;
  }

  if (g_key_file_has_key (key, "system", "critical_action", NULL)) {
    g_autofree gchar *v = g_key_file_get_string (key, "system", "critical_action", NULL);
    if (is_valid_action (v)) {
      g_free (s->critical_action);
      s->critical_action = g_strdup (v);
    } else {
      changed = TRUE;
    }
  } else {
    changed = TRUE;
  }

  if (g_key_file_has_key (key, "general", "low_battery_command", NULL)) {
    g_free (s->low_command);
    s->low_command = g_key_file_get_string (key, "general", "low_battery_command", NULL);
    if (s->low_command == NULL)
      s->low_command = g_strdup ("");
  } else {
    changed = TRUE;
  }

  if (g_key_file_has_key (key, "general", "critical_battery_command", NULL)) {
    g_free (s->critical_command);
    s->critical_command = g_key_file_get_string (key, "general", "critical_battery_command", NULL);
    if (s->critical_command == NULL)
      s->critical_command = g_strdup ("");
  } else {
    changed = TRUE;
  }

  if (s->critical_threshold >= s->low_threshold) {
    s->critical_threshold = MAX (1, s->low_threshold - 1);
    changed = TRUE;
  }

  if (changed && !store_settings (key, path, s))
    g_warning ("failed to update %s with battery settings", path);

  return TRUE;
}

static gchar *
read_sysfs_attr (const gchar *dev,
                 const gchar *attr)
{
  g_autofree gchar *path = g_build_filename ("/sys/class/power_supply", dev, attr, NULL);
  g_autofree gchar *contents = NULL;

  if (!g_file_get_contents (path, &contents, NULL, NULL))
    return NULL;

  g_strstrip (contents);
  return g_steal_pointer (&contents);
}

static gboolean
read_battery_upower (gdouble *percent,
                     gboolean *discharging)
{
  g_autoptr(GDBusConnection) conn = NULL;
  g_autoptr(GVariant) reply = NULL;
  g_autoptr(GVariant) value = NULL;
  g_autoptr(GError) error = NULL;
  gdouble p = 0.0;
  guint32 state = 0;

  conn = g_bus_get_sync (G_BUS_TYPE_SYSTEM, NULL, &error);
  if (conn == NULL)
    return FALSE;

  reply = g_dbus_connection_call_sync (conn,
                                       "org.freedesktop.UPower",
                                       "/org/freedesktop/UPower/devices/DisplayDevice",
                                       "org.freedesktop.DBus.Properties",
                                       "Get",
                                       g_variant_new ("(ss)", "org.freedesktop.UPower.Device", "Percentage"),
                                       G_VARIANT_TYPE ("(v)"),
                                       G_DBUS_CALL_FLAGS_NONE,
                                       -1,
                                       NULL,
                                       &error);
  if (reply == NULL)
    return FALSE;

  g_variant_get (reply, "(@v)", &value);
  if (!g_variant_is_of_type (value, G_VARIANT_TYPE_DOUBLE))
    return FALSE;
  p = g_variant_get_double (value);

  g_clear_pointer (&value, g_variant_unref);
  g_clear_pointer (&reply, g_variant_unref);
  g_clear_error (&error);

  reply = g_dbus_connection_call_sync (conn,
                                       "org.freedesktop.UPower",
                                       "/org/freedesktop/UPower/devices/DisplayDevice",
                                       "org.freedesktop.DBus.Properties",
                                       "Get",
                                       g_variant_new ("(ss)", "org.freedesktop.UPower.Device", "State"),
                                       G_VARIANT_TYPE ("(v)"),
                                       G_DBUS_CALL_FLAGS_NONE,
                                       -1,
                                       NULL,
                                       &error);
  if (reply == NULL)
    return FALSE;

  g_variant_get (reply, "(@v)", &value);
  if (!g_variant_is_of_type (value, G_VARIANT_TYPE_UINT32))
    return FALSE;
  state = g_variant_get_uint32 (value);

  *percent = p;
  *discharging = (state == 2);
  return TRUE;
}

static gboolean
read_battery_sysfs (gdouble *percent,
                    gboolean *discharging)
{
  g_autoptr(GDir) dir = g_dir_open ("/sys/class/power_supply", 0, NULL);
  const gchar *entry = NULL;
  gint count = 0;
  gdouble total = 0.0;
  gboolean any_discharging = FALSE;

  if (dir == NULL)
    return FALSE;

  while ((entry = g_dir_read_name (dir)) != NULL) {
    g_autofree gchar *type = read_sysfs_attr (entry, "type");
    if (g_strcmp0 (type, "Battery") != 0)
      continue;

    g_autofree gchar *cap = read_sysfs_attr (entry, "capacity");
    g_autofree gchar *status = read_sysfs_attr (entry, "status");

    if (cap != NULL) {
      gchar *end = NULL;
      gdouble c = g_ascii_strtod (cap, &end);
      if (end != cap) {
        total += c;
        count++;
      }
    }

    if (status != NULL && g_ascii_strcasecmp (status, "Discharging") == 0)
      any_discharging = TRUE;
  }

  if (count == 0)
    return FALSE;

  *percent = total / count;
  *discharging = any_discharging;
  return TRUE;
}

static gboolean
read_battery_state (gdouble *percent,
                    gboolean *discharging,
                    const gchar **backend)
{
  if (read_battery_upower (percent, discharging)) {
    *backend = "upower";
    return TRUE;
  }

  if (read_battery_sysfs (percent, discharging)) {
    *backend = "sysfs";
    return TRUE;
  }

  return FALSE;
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

static gboolean
write_text_file (const gchar *path,
                 const gchar *contents)
{
  g_autofree gchar *dir = g_path_get_dirname (path);

  if (g_mkdir_with_parents (dir, 0700) != 0)
    return FALSE;

  return g_file_set_contents (path, contents, -1, NULL);
}

static gchar *
get_swayidle_config_path (void)
{
  return g_build_filename (g_get_user_config_dir (), "swayidle", "config", NULL);
}

static void
write_runtime_state (const gchar *configured_profile,
                     const gchar *active_profile,
                     const gchar *source,
                     gboolean battery_alerts_enabled)
{
  g_autoptr(GKeyFile) key = g_key_file_new ();
  g_autofree gchar *path = get_runtime_state_path ();
  g_autoptr(GDateTime) now = g_date_time_new_now_local ();
  g_autofree gchar *updated = g_date_time_format (now, "%H:%M:%S");
  g_autofree gchar *data = NULL;
  gsize len = 0;

  g_key_file_set_string (key, "runtime", "configured_profile", configured_profile != NULL ? configured_profile : "auto");
  g_key_file_set_string (key, "runtime", "active_profile", active_profile != NULL ? active_profile : "ac");
  g_key_file_set_string (key, "runtime", "source", source != NULL ? source : "n/a");
  g_key_file_set_boolean (key, "runtime", "battery_alerts_enabled", battery_alerts_enabled);
  g_key_file_set_string (key, "runtime", "updated_local", updated != NULL ? updated : "-");

  data = g_key_file_to_data (key, &len, NULL);
  if (data != NULL)
    write_text_file (path, data);
}

static void
apply_power_policy_if_needed (YesemonState *state)
{
  PowerPolicySettings policy = { 0 };
  g_autofree gchar *config_path = get_swayidle_config_path ();
  g_autofree gchar *current = NULL;
  g_autofree gchar *wlopm = g_find_program_in_path ("wlopm");
  g_autofree gchar *swaymsg = g_find_program_in_path ("swaymsg");
  g_autofree gchar *source = NULL;
  g_autoptr(GString) conf = g_string_new ("# Generated by wayland-powerd\n");
  gboolean on_battery = FALSE;
  gboolean use_battery = FALSE;
  const gchar *sleep_action = NULL;
  gint sleep_timeout = 0;
  gboolean screen_enabled = FALSE;
  gint screen_timeout_sec = 0;

  read_policy_settings (&policy);

  if (g_strcmp0 (policy.default_profile, "battery") == 0) {
    use_battery = TRUE;
    source = g_strdup ("profile-battery");
  } else if (g_strcmp0 (policy.default_profile, "ac") == 0) {
    use_battery = FALSE;
    source = g_strdup ("profile-ac");
  } else if (detect_on_battery_with_source (&on_battery, &source)) {
    use_battery = on_battery;
  } else {
    source = g_strdup ("fallback");
  }

  sleep_action = use_battery ? policy.sleep_action_battery : policy.sleep_action_ac;
  sleep_timeout = use_battery ? policy.sleep_timeout_battery_sec : policy.sleep_timeout_ac_sec;
  screen_enabled = use_battery ? policy.screen_battery_enabled : policy.screen_ac_enabled;
  screen_timeout_sec = (use_battery ? policy.screen_battery_timeout_min : policy.screen_ac_timeout_min) * 60;

  if (sleep_timeout <= 0) {
    g_string_append (conf, "timeout 2147483 'true'\n");
  } else {
    const gchar *cmd = idle_action_to_command (sleep_action, policy.lock_command);
    if (cmd != NULL)
      g_string_append_printf (conf, "timeout %d '%s'\n", sleep_timeout, cmd);
    else
      g_string_append_printf (conf, "timeout %d 'true'\n", sleep_timeout);
  }

  if (screen_enabled && screen_timeout_sec > 0) {
    if (wlopm != NULL) {
      if (policy.lock_on_sleep) {
        g_autofree gchar *off = g_strdup_printf ("sh -c \"%s >/dev/null 2>&1 & sleep 0.2; wlopm --off \\\"*\\\"\"",
                                                 policy.lock_command);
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
      if (policy.lock_on_sleep) {
        g_autofree gchar *off = g_strdup_printf ("sh -c \"%s >/dev/null 2>&1 & sleep 0.2; swaymsg \\\"output * dpms off\\\"\"",
                                                 policy.lock_command);
        g_string_append_printf (conf,
                                "timeout %d '%s' resume 'swaymsg \"output * dpms on\"'\n",
                                screen_timeout_sec,
                                off);
      } else {
        g_string_append_printf (conf,
                                "timeout %d 'swaymsg \"output * dpms off\"' resume 'swaymsg \"output * dpms on\"'\n",
                                screen_timeout_sec);
      }
    }
  }

  if (policy.lock_on_sleep)
    g_string_append_printf (conf, "before-sleep '%s'\n", policy.lock_command);

  if (!g_file_get_contents (config_path, &current, NULL, NULL) || g_strcmp0 (current, conf->str) != 0) {
    if (write_text_file (config_path, conf->str))
      g_spawn_command_line_async ("systemctl --user restart swayidle.service", NULL);
  }

  write_runtime_state (policy.default_profile,
                       use_battery ? "battery" : "ac",
                       source,
                       state->battery_alerts_enabled);

  policy_clear (&policy);
}

static void
execute_action (const gchar *kind,
                const gchar *action,
                const gchar *command,
                gdouble percent,
                gint threshold,
                const gchar *backend)
{
  if (g_strcmp0 (action, "notify") == 0) {
    g_autofree gchar *cmd = g_strdup_printf (
      "notify-send \\\"%s battery\\\" \\\"Charge %.0f%% (threshold %d%%) [%s]\\\"",
      kind,
      percent,
      threshold,
      backend != NULL ? backend : "n/a");
    g_spawn_command_line_async (cmd, NULL);
    return;
  }

  if (g_strcmp0 (action, "suspend") == 0) {
    g_spawn_command_line_async ("systemctl suspend", NULL);
    return;
  }

  if (g_strcmp0 (action, "poweroff") == 0) {
    g_spawn_command_line_async ("systemctl poweroff", NULL);
    return;
  }

  if (g_strcmp0 (action, "command") == 0 && command != NULL && *command != '\0') {
    g_autofree gchar *shell = g_strdup_printf ("sh -c %s", g_shell_quote (command));
    g_spawn_command_line_async (shell, NULL);
  }
}

static gboolean
tick_cb (gpointer user_data)
{
  YesemonState *state = user_data;
  BatterySettings settings = { 0 };
  gdouble percent = 0.0;
  gboolean discharging = FALSE;
  const gchar *backend = NULL;

  apply_power_policy_if_needed (state);

  if (!state->battery_alerts_enabled)
    return G_SOURCE_CONTINUE;

  read_settings (&settings);

  if (!read_battery_state (&percent, &discharging, &backend)) {
    settings_clear (&settings);
    return G_SOURCE_CONTINUE;
  }

  if (!discharging || percent > settings.low_threshold + 2.0)
    state->low_triggered = FALSE;
  if (!discharging || percent > settings.critical_threshold + 2.0)
    state->critical_triggered = FALSE;

  if (!discharging) {
    settings_clear (&settings);
    return G_SOURCE_CONTINUE;
  }

  if (percent <= settings.critical_threshold && !state->critical_triggered) {
    state->critical_triggered = TRUE;
    state->low_triggered = TRUE;
    execute_action ("Critical",
                    settings.critical_action,
                    settings.critical_command,
                    percent,
                    settings.critical_threshold,
                    backend);
    settings_clear (&settings);
    return G_SOURCE_CONTINUE;
  }

  if (percent <= settings.low_threshold && !state->low_triggered) {
    state->low_triggered = TRUE;
    execute_action ("Low",
                    settings.low_action,
                    settings.low_command,
                    percent,
                    settings.low_threshold,
                    backend);
  }

  settings_clear (&settings);
  return G_SOURCE_CONTINUE;
}

static gboolean
signal_quit_cb (gpointer user_data)
{
  YesemonState *state = user_data;
  g_main_loop_quit (state->loop);
  return G_SOURCE_REMOVE;
}

int
main (void)
{
  YesemonState state = { 0 };
  g_autofree gchar *batticonplus = g_find_program_in_path ("batticonplus");

  setlocale (LC_ALL, "");
  bindtextdomain (GETTEXT_PACKAGE, LOCALEDIR);
  bind_textdomain_codeset (GETTEXT_PACKAGE, "UTF-8");
  textdomain (GETTEXT_PACKAGE);

  if (!has_battery_device ()) {
    g_message ("No battery detected; battery alerts disabled, AC/Battery policy switching remains enabled.");
    state.battery_alerts_enabled = FALSE;
  } else if (batticonplus != NULL) {
    g_message ("batticonplus is installed; battery alerts disabled, AC/Battery policy switching remains enabled.");
    state.battery_alerts_enabled = FALSE;
  } else {
    state.battery_alerts_enabled = TRUE;
  }

  g_set_prgname ("wayland-powerd");
  state.loop = g_main_loop_new (NULL, FALSE);

  g_unix_signal_add (SIGINT, signal_quit_cb, &state);
  g_unix_signal_add (SIGTERM, signal_quit_cb, &state);

  g_timeout_add_seconds (20, tick_cb, &state);
  tick_cb (&state);

  g_main_loop_run (state.loop);
  g_main_loop_unref (state.loop);
  return 0;
}
