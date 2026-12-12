// The keyboard: GTK's key events through libghostty-vt's encoder, input methods, and the keys the window keeps.

static GhosttyMods gui_mods_of(GdkModifierType s)
{
    GhosttyMods m = 0;
    if (s & GDK_SHIFT_MASK)
    {
        m |= GHOSTTY_MODS_SHIFT;
    }
    if (s & GDK_CONTROL_MASK)
    {
        m |= GHOSTTY_MODS_CTRL;
    }
    if (s & GDK_ALT_MASK)
    {
        m |= GHOSTTY_MODS_ALT;
    }
    if (s & GDK_SUPER_MASK)
    {
        m |= GHOSTTY_MODS_SUPER;
    }
    if (s & GDK_LOCK_MASK)
    {
        m |= GHOSTTY_MODS_CAPS_LOCK;
    }
    return m;
}

static s32 gui_key_mods(GhosttyMods m)
{ // rextty's
    return (m & GHOSTTY_MODS_SHIFT ? MOD_SHIFT : 0) | (m & GHOSTTY_MODS_CTRL ? MOD_CTRL : 0) |
           (m & GHOSTTY_MODS_ALT ? MOD_ALT : 0) | (m & GHOSTTY_MODS_SUPER ? MOD_SUPER : 0);
}

// the key as rextty's keymap names it (-1: none, such as shift alone)
static s32 gui_key_codepoint(guint keyval)
{
    switch (keyval)
    {
        case GDK_KEY_Return:
        case GDK_KEY_KP_Enter:
        case GDK_KEY_ISO_Enter:
            return KEY_ENTER;
        case GDK_KEY_Tab:
        case GDK_KEY_ISO_Left_Tab:
        case GDK_KEY_KP_Tab:
            return KEY_TAB;
        case GDK_KEY_Escape:
            return KEY_ESC;
        case GDK_KEY_BackSpace:
            return KEY_BACKSPACE;
        case GDK_KEY_space:
        case GDK_KEY_KP_Space:
            return KEY_SPACE;
        case GDK_KEY_Up:
        case GDK_KEY_KP_Up:
            return KEY_UP;
        case GDK_KEY_Down:
        case GDK_KEY_KP_Down:
            return KEY_DOWN;
        case GDK_KEY_Left:
        case GDK_KEY_KP_Left:
            return KEY_LEFT;
        case GDK_KEY_Right:
        case GDK_KEY_KP_Right:
            return KEY_RIGHT;
        case GDK_KEY_Home:
        case GDK_KEY_KP_Home:
            return KEY_HOME;
        case GDK_KEY_End:
        case GDK_KEY_KP_End:
            return KEY_END;
        case GDK_KEY_Page_Up:
        case GDK_KEY_KP_Page_Up:
            return KEY_PAGEUP;
        case GDK_KEY_Page_Down:
        case GDK_KEY_KP_Page_Down:
            return KEY_PAGEDOWN;
        case GDK_KEY_Insert:
        case GDK_KEY_KP_Insert:
            return KEY_INSERT;
        case GDK_KEY_Delete:
        case GDK_KEY_KP_Delete:
            return KEY_DELETE;
        default:
            break;
    }
    if (keyval >= GDK_KEY_F1 && keyval <= GDK_KEY_F12)
    {
        return KEY_F1 + (s32)(keyval - GDK_KEY_F1);
    }
    gunichar u = gdk_keyval_to_unicode(keyval);
    return u >= 0x20 && u != 0x7f ? (s32)u : -1;
}

// the character the key makes without shift, in the current layout
static u32 gui_key_unshifted(GdkEvent *ev, guint keycode)
{
    GdkDisplay *d = gtk_widget_get_display(gui.area);
    GdkKeymapKey *keys = NULL;
    guint *vals = NULL;
    s32 n = 0;
    u32 cp = 0;
    guint layout = gdk_key_event_get_layout(ev);
    if (gdk_display_map_keycode(d, keycode, &keys, &vals, &n))
    {
        for (s32 i = 0; i < n; i++)
        {
            if (keys[i].group == (s32)layout && keys[i].level == 0)
            {
                cp = gdk_keyval_to_unicode(vals[i]);
            }
        }
        g_free(keys);
        g_free(vals);
    }
    return cp;
}

// text pasted: into the prompt or the minibuffer when one is open, else into the focused pane (bracketed when its
// program asked for it)
static void gui_paste_text(char *text, u64 len)
{
    if (app_modal())
    {
        app_paste_line(text, len);
    }
    else if (pane_focused() && pane_focused()->term)
    {
        bool bracketed = pane_mode_on(pane_focused()->term, GHOSTTY_MODE_BRACKETED_PASTE);
        u64 need = 0, wrote = 0;
        ghostty_paste_encode(text, len, bracketed, NULL, 0, &need);
        ArenaTemp scratch = scratch_begin(NULL);
        u8 *out = arena_push(scratch.arena, need + 1);
        if (ghostty_paste_encode(text, len, bracketed, out, need, &wrote) == GHOSTTY_SUCCESS)
        {
            app_forward(out, wrote);
        }
        scratch_end(scratch);
    }
}

// a path as a shell reads it: as it is when it's plain, else in single quotes (a ' in it as '\'')
static void gui_quote_path(Buffer *b, const char *path)
{
    bool plain = *path != 0;
    for (const char *c = path; *c && plain; c++)
    {
        plain = isalnum((u8)*c) || strchr("_./-+@%:,", *c);
    }
    if (plain)
    {
        buffer_append_text(b, path);
        return;
    }
    buffer_append_byte(b, '\'');
    for (const char *c = path; *c; c++)
    {
        if (*c == '\'')
        {
            buffer_append_text(b, "'\\''");
        }
        else
        {
            buffer_append_byte(b, *c);
        }
    }
    buffer_append_byte(b, '\'');
}

// An image pasted (a screenshot: no text on the clipboard): kept as a PNG in rextty's cache and its path typed, so
// a program such as Claude Code can read it. The Rex server is on this machine (a Unix socket), so the path is
// valid where the program runs.
static void gui_on_paste_texture(GObject *src, GAsyncResult *res, gpointer user_data)
{
    GdkTexture *texture = gdk_clipboard_read_texture_finish(GDK_CLIPBOARD(src), res, NULL);
    if (!texture || !gui.started)
    {
        g_clear_object(&texture);
        return;
    }
    char dir[600], path[700];
    const char *cache = getenv("XDG_CACHE_HOME");
    if (cache && *cache)
    {
        snprintf(dir, sizeof dir, "%s/rextty/pasted", cache);
    }
    else
    {
        snprintf(dir, sizeof dir, "%s/.cache/rextty/pasted", getenv("HOME") ? getenv("HOME") : "/tmp");
    }
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    struct tm tm;
    localtime_r(&now.tv_sec, &tm);
    snprintf(path, sizeof path, "%s/%04d%02d%02d-%02d%02d%02d-%03ld.png", dir, tm.tm_year + 1900, tm.tm_mon + 1,
             tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, now.tv_nsec / 1000000);
    if (g_mkdir_with_parents(dir, 0700) != 0 || !gdk_texture_save_to_png(texture, path))
    {
        notify(true, "couldn't keep the pasted image in %s", dir);
    }
    else
    {
        Buffer b = {0};
        gui_quote_path(&b, path);
        gui_paste_text((char *)b.p, b.len);
        buffer_free(&b);
    }
    g_object_unref(texture);
    gui_after_events();
}

static void gui_on_paste_done(GObject *src, GAsyncResult *res, gpointer user_data)
{
    char *text = gdk_clipboard_read_text_finish(GDK_CLIPBOARD(src), res, NULL);
    if (!gui.started)
    {
        g_free(text);
        return;
    }
    if (!text)
    { // (no text: maybe an image)
        GdkContentFormats *formats = gdk_clipboard_get_formats(GDK_CLIPBOARD(src));
        if (gdk_content_formats_contain_gtype(formats, GDK_TYPE_TEXTURE))
        {
            gdk_clipboard_read_texture_async(GDK_CLIPBOARD(src), NULL, gui_on_paste_texture, NULL);
        }
        return;
    }
    gui_paste_text(text, strlen(text));
    g_free(text);
    gui_after_events();
}

static void gui_on_im_commit(GtkIMContext *im, const char *text, gpointer user_data)
{
    u64 n = strlen(text);
    if (gui.in_key && n < sizeof gui.im_text)
    { // (during a key press: it becomes that key's text)
        memcpy(gui.im_text, text, n + 1);
        return;
    }
    if (gui.in_key)
    { // (too long for a key's text, a phrase say: typed as text, whole)
        if (gui.started)
        {
            app_text(text, n);
        }
        gui_after_events();
        return;
    }
    if (gui.started)
    { // (an input method committing on its own)
        app_text(text, strlen(text));
        gui_after_events();
    }
}

static void gui_on_preedit_changed(GtkIMContext *im, gpointer user_data)
{
    char *s = NULL;
    gtk_im_context_get_preedit_string(im, &s, NULL, NULL);
    gui.composing = s && *s;
    g_free(s);
}

static gboolean gui_on_key(GtkEventControllerKey *c, guint keyval, guint keycode, GdkModifierType state, bool press)
{
    GdkEvent *ev = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(c));
    if (!ev || !gui.started)
    {
        return FALSE;
    }
    GhosttyMods mods = gui_mods_of(state);
    bool ctrl_shift = (mods & (GHOSTTY_MODS_CTRL | GHOSTTY_MODS_SHIFT)) == (GHOSTTY_MODS_CTRL | GHOSTTY_MODS_SHIFT);
    if (press && ctrl_shift && (keyval == GDK_KEY_V || keyval == GDK_KEY_v))
    {
        gdk_clipboard_read_text_async(gtk_widget_get_clipboard(gui.area), NULL, gui_on_paste_done, NULL);
        return TRUE;
    }
    if (press && ctrl_shift && (keyval == GDK_KEY_C || keyval == GDK_KEY_c))
    {
        gui_selection_from_normal(gtk_widget_get_clipboard(gui.area));
        return TRUE;
    }
    // the input method first (dead keys, compose, IMEs)
    bool was_composing = gui.composing;
    gui.im_text[0] = 0;
    gui.in_key = true;
    bool filtered = gtk_im_context_filter_keypress(gui.im, ev);
    gui.in_key = false;
    if (filtered && !gui.im_text[0])
    {
        return TRUE; // (composing)
    }
    if (filtered && was_composing)
    { // a finished composition: just its text
        app_text(gui.im_text, strlen(gui.im_text));
        gui_after_events();
        return TRUE;
    }
    bool repeat = press && keycode < array_count(gui.keys_down) && gui.keys_down[keycode];
    if (keycode < array_count(gui.keys_down))
    {
        gui.keys_down[keycode] = press;
    }
    char utf8[sizeof gui.im_text] = "";
    if (press)
    {
        if (gui.im_text[0])
        {
            snprintf(utf8, sizeof utf8, "%s", gui.im_text);
        }
        else
        {
            gunichar u = gdk_keyval_to_unicode(keyval);
            if (u >= 0x20 && u != 0x7f)
            {
                utf8[g_unichar_to_utf8(u, utf8)] = 0;
            }
        }
    }
    // its bytes for the focused pane, as that program asked (legacy, kitty, ...)
    // (room for kitty's "associated text": every codepoint of an input method's commit in decimal, ';'-separated,
    // up to 8 bytes each, past the key itself)
    u8 out[64 + 8 * sizeof gui.im_text];
    u64 n = 0;
    Pane *p = pane_focused();
    if (p && p->term)
    {
        KeyInput in = {
            .keycode = keycode,
            .action = !press   ? GHOSTTY_KEY_ACTION_RELEASE
                      : repeat ? GHOSTTY_KEY_ACTION_REPEAT
                               : GHOSTTY_KEY_ACTION_PRESS,
            .mods = mods,
            .consumed = gui_mods_of(gdk_key_event_get_consumed_modifiers(ev)) & ~GHOSTTY_MODS_CAPS_LOCK,
            .utf8 = utf8,
            .unshifted = gui_key_unshifted(ev, keycode),
        };
        n = keyenc_encode(&gui.keys, p->term, &in, out, sizeof out);
    }
    Key k = {gui_key_codepoint(keyval), gui_key_mods(mods)};
    if (k.cp < 0 && utf8[0])
    {
        k.cp = (s32)g_utf8_get_char(utf8);
    }
    bool typing = press && !app_modal() && app.mode == MODE_TERMINAL &&
                  !(mods & (GHOSTTY_MODS_CTRL | GHOSTTY_MODS_ALT | GHOSTTY_MODS_SUPER));
    if (k.cp < 0)
    {
        if (!app_modal())
        {
            app_report(out, n); // (a modifier alone: only the kitty protocol reports it)
        }
    }
    else if (press)
    {
        app_key(k, out, n);
    }
    else
    {
        app_release(k, out, n);
    }
    if (typing && n)
    {
        gui_selection_clear(); // (Ghostty's selection-clear-on-typing)
    }
    gui_after_events();
    return TRUE;
}

static gboolean gui_on_key_pressed(GtkEventControllerKey *c, guint keyval, guint keycode, GdkModifierType state,
                                   gpointer user_data)
{
    return gui_on_key(c, keyval, keycode, state, true);
}

static void gui_on_key_released(GtkEventControllerKey *c, guint keyval, guint keycode, GdkModifierType state,
                                gpointer user_data)
{
    gui_on_key(c, keyval, keycode, state, false);
}
