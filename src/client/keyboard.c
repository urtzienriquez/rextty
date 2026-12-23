// Keys: the keymap and the modes first, and everything else to the focused pane.

static Buffer key_forward_input; // input on its way to the focused pane

static void key_flush_forward(void)
{
    if (key_forward_input.len)
    {
        pane_input_send(key_forward_input.p, key_forward_input.len);
    }
    buffer_clear(&key_forward_input);
}

// the key being handled, as the focused program would get it (for app_pass_key)
static const u8 *key_raw;
static u64 key_raw_length;

// TERMINAL mode, as in Neovim: a sequence's first keys wait (ctrl+\ of ctrl+\ ctrl+n);
// if it then matches nothing, or escape cancels it, the program gets them all
static Buffer key_held;

static bool app_key_held(void)
{
    return key_raw_length > 0;
}

// the key being handled goes to the program after all, with the sequence it ends
static bool app_pass_key(void)
{
    if (!key_raw_length)
    {
        return false;
    }
    buffer_append(&key_forward_input, key_held.p, key_held.len);
    buffer_clear(&key_held);
    buffer_append(&key_forward_input, key_raw, key_raw_length);
    key_raw_length = 0;
    return true;
}

// the focused pane runs vim or nvim (it moves between its own windows itself)
static bool key_focused_runs_vim(void)
{
    Pane *pane = pane_focused();
    const char *t = pane ? title_get(pane->buffer_id) : NULL;
    if (!t || !*t)
    {
        return false;
    }
    const char *b = strrchr(t, '/');
    b = b ? b + 1 : t;
    return !strncmp(b, "nvim", 4) || !strcmp(b, "vim") || !strcmp(b, "vi") || !strcmp(b, "view") ||
           !strcmp(b, "vimdiff");
}

static void app_key(Key k, const u8 *raw, u64 len)
{
    app_claim();
    if (app.pick.on)
    {
        picker_key(k);
        mode_trip_check(); // (the minibuffer of a trip's command closed: back to TERMINAL)
        clue_update();
        return;
    }
    if (app.send_next_key)
    { // (:buffersend: this key is the program's, in either mode, whatever rextty binds it to)
        app.send_next_key = false;
        app.message[0] = 0, app.bar_dirty = true; // ("the next key goes to the pane": it went)
        if (len)
        {
            buffer_append(&key_forward_input, raw, len);
        }
        else if (app.focused[0])
        {
            key_flush_forward();
            char notation[32];
            key_name(k, notation, sizeof notation);
            pane_input_send_text(app.session_id, app.focused_buffer, notation, strlen(notation),
                                 (PaneSendOptions){.keys = true});
        }
        return;
    }
    if (app.mode == MODE_NORMAL)
    { // nothing reaches the program (but what app_pass_key gives it)
        if (normal_edit_holds_key(k, raw, len))
        {
            app.swallow_release = k; // (typed again once the shell has drawn the change before it)
            return;
        }
        key_raw = raw, key_raw_length = len;
        mode_key(k);
        key_raw_length = 0;
        app.swallow_release = k;
        mode_trip_check();
        clue_update();
        return;
    }
    bool was_waiting = keymap_waiting();
    key_raw = raw, key_raw_length = len;
    bool took = keymap_key(k);
    key_raw_length = 0;
    Key unmatched[16];
    bool missed = keymap_take_replay(unmatched, (s32)array_count(unmatched)) > 0 ||
                  (was_waiting && took && !keymap_waiting() && k.cp == KEY_ESC && !k.mods); // (escape: cancelled)
    clue_update();
    if (took && keymap_waiting())
    { // (waiting for the rest)
        buffer_append(&key_held, raw, len);
        app.swallow_release = k;
        return;
    }
    if (missed)
    {
        buffer_append(&key_forward_input, key_held.p, key_held.len), took = false;
    }
    buffer_clear(&key_held);
    if (took)
    {
        app.swallow_release = k;
        return;
    }
    if (!len && app.focused[0])
    { // (a key with no bytes of its own, a fed arrow or F1, or a window's key before its pane's modes are known:
      // Rex encodes it for the program's keyboard modes)
        key_flush_forward();
        char notation[32];
        key_name(k, notation, sizeof notation);
        pane_input_send_text(app.session_id, app.focused_buffer, notation, strlen(notation),
                             (PaneSendOptions){.keys = true});
        return;
    }
    buffer_append(&key_forward_input, raw, len);
}

static s32 key_feed_depth; // keys fed by fed keys (a binding that feeds its own keys): Neovim's 'maxmapdepth'

// keys as if typed, in Neovim's notation ("<leader>ff", "3k", "<C-w>"), in the mode rextty is in
static s32 key_feed(const char *text, u64 n)
{
    if (key_feed_depth >= 20)
    {
        fail("keys fed by keys %d deep: does a binding feed its own keys?", key_feed_depth);
        return -1;
    }
    key_feed_depth++;
    for (u64 i = 0; i < n;)
    {
        Key key;
        u64 length = pane_input_key_at(text + i, n - i, &key);
        if (!length)
        {
            s32 size;
            s32 cp = utf8_decode((const u8 *)text + i, n - i, &size);
            if (cp < 0)
            { // (a character cut off at the end: one U+FFFD for what is left)
                cp = 0xfffd, size = (s32)(n - i);
            }
            key = cp < 0x80 ? key_from_byte((u8)cp) : key_make(cp, 0);
            length = (u64)size;
        }
        u8 raw[16];
        u64 raw_length = key_legacy(key, raw, sizeof raw);
        app_key(key, raw, raw_length);
        i += length;
    }
    key_flush_forward();
    key_feed_depth--;
    return 0;
}

static void app_release(Key k, const u8 *raw, u64 len)
{
    if (!app_modal() && app.mode == MODE_TERMINAL && !keymap_waiting() && !key_eq(k, app.swallow_release))
    {
        buffer_append(&key_forward_input, raw, len);
    }
}

// pastes and the like (focus reports): to the program in either mode
static void app_forward(const u8 *raw, u64 len)
{
    if (!app_modal())
    {
        buffer_append(&key_forward_input, raw, len);
    }
}

// what the terminal tells the focused program without the user typing (focus in and out, a modifier alone): after
// what was typed, and the pane stays where it is scrolled to (a key would bring it to the bottom)
static void app_report(const u8 *raw, u64 len)
{
    key_flush_forward();
    pane_input_send_to(pane_focused(), raw, len);
}

static void app_text(const char *s, u64 n)
{
    app_claim();
    if (app.pick.on)
    {
        picker_text(s, n);
    }
    else if (app.mode == MODE_TERMINAL)
    {
        buffer_append(&key_forward_input, s, n);
    }
}

// Text pasted while the minibuffer is open: one line (a line break or a tab is a space), without control characters.
static void app_paste_line(const char *text, u64 size)
{
    ArenaTemp scratch = scratch_begin(NULL);
    char *line = arena_push(scratch.arena, size + 1);
    u64 kept = 0;
    for (u64 i = 0; i < size; i++)
    {
        u8 c = (u8)text[i];
        if (c == '\n' || c == '\r' || c == '\t')
        {
            line[kept++] = ' ';
        }
        else if (c >= 0x20 && c != 0x7F)
        {
            line[kept++] = (char)c;
        }
    }
    app_text(line, kept);
    scratch_end(scratch);
}

// a paste into pane p, encoded as its program asked (bracketed or not)
static void app_paste_send(Pane *pane, const char *text, u64 size, bool after_typed)
{
    bool bracketed = pane_mode_on(pane->term, GHOSTTY_MODE_BRACKETED_PASTE);
    u64 need = 0, wrote = 0;
    ArenaTemp scratch = scratch_begin(NULL);
    char *copy = arena_push(scratch.arena, size + 1); // (the encoder changes what it reads)
    memcpy(copy, text, size);
    ghostty_paste_encode(copy, size, bracketed, NULL, 0, &need);
    u8 *out = arena_push(scratch.arena, need + 1);
    if (ghostty_paste_encode(copy, size, bracketed, out, need, &wrote) == GHOSTTY_SUCCESS)
    {
        if (after_typed)
        {
            app_forward(out, wrote);
        }
        else
        {
            key_flush_forward();
            pane_input_send_to(pane, out, wrote);
        }
    }
    scratch_end(scratch);
}

static void app_on_paste_confirm(void *context, s32 index, const char *answer, const char *key)
{
    Pane *pane = pane_by_gen(*(u64 *)context);
    if (answer && (answer[0] == 'y' || answer[0] == 'Y') && pane && pane->term)
    {
        app_paste_send(pane, (const char *)app.paste_waiting.p, app.paste_waiting.len, false);
    }
    buffer_free(&app.paste_waiting);
}

static void app_paste(const char *text, u64 size)
{
    Pane *pane = pane_focused();
    if (!pane || !pane->term)
    {
        return;
    }
    s32 lines = 1;
    for (u64 i = 0; i < size; i++)
    {
        lines += text[i] == '\n' || (text[i] == '\r' && (i + 1 == size || text[i + 1] != '\n'));
    }
    if (text[size - 1] == '\n' || text[size - 1] == '\r')
    {
        lines--; // (a line break at the end ends the last line)
    }
    bool runs_each = size && (lines > 1 || text[size - 1] == '\n' || text[size - 1] == '\r');
    if (!app.opt.paste_protection || !runs_each || pane_takes_paste(pane))
    {
        app_paste_send(pane, text, size, true);
        return;
    }
    // A shell runs a pasted line at its line break: it could run what the text only shows (Ghostty's
    // clipboard-paste-protection). A program that asked for bracketed paste gets it as text, so it isn't asked.
    buffer_free(&app.paste_waiting);
    buffer_append(&app.paste_waiting, text, size);
    char question[128];
    snprintf(question, sizeof question, "paste %d line%s, run as typed? (y/n) ", lines, lines == 1 ? "" : "s");
    prompt_open(question, NULL, true, app_on_paste_confirm, &pane->gen, sizeof pane->gen);
}

static bool app_modal(void)
{
    return app.pick.on;
}
