// The desktop's light or dark (the XDG portal, else GSettings), watched: rextty.opt.theme's theme for it follows
// at once (theme_set_scheme).

// the portal's color-scheme value: 1 dark, 2 light, 0 none, -1 not a number (the variant stays the caller's)
static s32 scheme_from_variant(GVariant *value)
{
    GVariant *inner = g_variant_ref(value);
    while (g_variant_is_of_type(inner, G_VARIANT_TYPE_VARIANT))
    { // (older portals wrap it twice)
        GVariant *unwrapped = g_variant_get_variant(inner);
        g_variant_unref(inner);
        inner = unwrapped;
    }
    s32 scheme = g_variant_is_of_type(inner, G_VARIANT_TYPE_UINT32) ? (s32)g_variant_get_uint32(inner) : -1;
    g_variant_unref(inner);
    return scheme;
}

// the XDG portal's say (what libadwaita and Ghostty follow): 1 dark, 2 light, 0 none, -1 no portal
static s32 scheme_portal(void)
{
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    if (!bus)
    {
        return -1;
    }
    GVariant *r = g_dbus_connection_call_sync(
        bus, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.Settings",
        "ReadOne", g_variant_new("(ss)", "org.freedesktop.appearance", "color-scheme"), NULL,
        G_DBUS_CALL_FLAGS_NO_AUTO_START, 500, NULL, NULL); // (none running: GSettings)
    g_object_unref(bus);
    if (!r)
    {
        return -1;
    }
    GVariant *value = NULL;
    g_variant_get(r, "(v)", &value);
    s32 scheme = scheme_from_variant(value);
    g_variant_unref(value);
    g_variant_unref(r);
    return scheme;
}

// dark, by the portal's say (scheme_portal), else GSettings'
static bool scheme_is_dark(s32 portal)
{
    if (portal == 1 || portal == 2)
    {
        return portal == 1;
    }
    GSettingsSchemaSource *src = g_settings_schema_source_get_default();
    GSettingsSchema *schema = src ? g_settings_schema_source_lookup(src, "org.gnome.desktop.interface", TRUE) : NULL;
    if (!schema)
    {
        return true; // (no desktop says otherwise: dark, like most terminals)
    }
    bool dark = true;
    if (g_settings_schema_has_key(schema, "color-scheme"))
    {
        GSettings *s = g_settings_new("org.gnome.desktop.interface");
        char *v = g_settings_get_string(s, "color-scheme");
        dark = !strcmp(v, "prefer-dark"); // (as libadwaita reads it: "default" is light)
        g_free(v);
        g_object_unref(s);
    }
    g_settings_schema_unref(schema);
    return dark;
}

static s32 scheme_last_dark = -1;

static void scheme_changed_to(bool dark)
{
    if (dark == scheme_last_dark)
    {
        return; // (the portal and GSettings both say it: once)
    }
    scheme_last_dark = dark;
    LOG("the desktop went %s", dark ? "dark" : "light");
    theme_set_scheme(dark ? 1 : 2); // (rextty.opt.theme's for it, at once)
}

// (the new value is in the signal: no call back to the portal, which would wait on the main loop)
static void scheme_on_portal(GDBusConnection *c, const char *sender, const char *path, const char *iface,
                             const char *sig, GVariant *params, gpointer user_data)
{
    if (!g_variant_is_of_type(params, G_VARIANT_TYPE("(ssv)")))
    {
        return;
    }
    const char *ns = NULL, *key = NULL;
    GVariant *value = NULL;
    g_variant_get(params, "(&s&sv)", &ns, &key, &value);
    if (!strcmp(ns, "org.freedesktop.appearance") && !strcmp(key, "color-scheme"))
    {
        scheme_changed_to(scheme_is_dark(scheme_from_variant(value)));
    }
    g_variant_unref(value);
}

static void scheme_on_gsettings(GSettings *s, const char *key, gpointer user_data)
{
    scheme_changed_to(scheme_is_dark(scheme_portal()));
}

static void scheme_watch(void)
{
    scheme_last_dark = scheme_is_dark(scheme_portal());
    app.scheme = scheme_last_dark ? 1 : 2; // (at the start: no theme shown yet to change)
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    if (bus) // (kept for the life of the program)
    {
        g_dbus_connection_signal_subscribe(bus, "org.freedesktop.portal.Desktop", "org.freedesktop.portal.Settings",
                                           "SettingChanged", "/org/freedesktop/portal/desktop", NULL,
                                           G_DBUS_SIGNAL_FLAGS_NONE, scheme_on_portal, NULL, NULL);
    }
    GSettingsSchemaSource *src = g_settings_schema_source_get_default();
    GSettingsSchema *schema = src ? g_settings_schema_source_lookup(src, "org.gnome.desktop.interface", TRUE) : NULL;
    if (schema && g_settings_schema_has_key(schema, "color-scheme"))
    {
        GSettings *s = g_settings_new("org.gnome.desktop.interface"); // (kept)
        g_signal_connect(s, "changed::color-scheme", G_CALLBACK(scheme_on_gsettings), NULL);
        g_free(g_settings_get_string(s, "color-scheme")); // (GSettings says "changed" only for a key read)
    }
    if (schema)
    {
        g_settings_schema_unref(schema);
    }
}
