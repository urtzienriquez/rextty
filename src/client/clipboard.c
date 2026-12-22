// The clipboard: text a program in a pane copies with OSC 52 (an editor's yank, an agent's copy). Rex takes the
// sequence out of the terminal's output and tells the clients (clipboard_written), because only a client can put
// text on the user's clipboard; a long copy is read in parts with the terminal's clipboard_read. Only the focused
// pane of the shown tab may copy (as Rex's other clients: a pane out of sight can't overwrite the clipboard).

#define CLIPBOARD_MAX_BYTES (16u << 20) // (as rex-ox: a bigger copy is not something to paste)

static void clipboard_read_next(void);

static void clipboard_on_part(void *context, const Json *payload, const Json *error)
{
    ClipboardCopy *copy = &app.clipboard;
    if (*(u64 *)context != copy->serial)
    {
        return; // (a newer copy took its place)
    }
    const Json *data = json_get(payload, "data");
    if (error || !data || data->type != J_STR || !data->slen)
    {
        LOG("clipboard: reading copy %" PRIu64 " failed: %s", copy->id, json_get_str(error, "message", "no data"));
        buffer_free(&copy->text);
        return;
    }
    buffer_append(&copy->text, data->s, data->slen);
    if (copy->text.len > copy->total)
    {
        LOG("clipboard: copy %" PRIu64 " is longer than the %" PRIu64 " bytes announced", copy->id, copy->total);
        buffer_free(&copy->text);
        return;
    }
    if (!json_get_bool(payload, "eof", false))
    {
        clipboard_read_next();
        return;
    }
    frontend_set_clipboard((const char *)copy->text.p, copy->text.len);
    buffer_free(&copy->text);
}

static void clipboard_read_next(void)
{
    ClipboardCopy *copy = &app.clipboard;
    char args[96];
    snprintf(args, sizeof args, "{\"id\":%" PRIu64 ",\"offset\":%" PRIu64 "}", copy->id, (u64)copy->text.len);
    pane_block_method_with(copy->block_id, "clipboard_read", args, clipboard_on_part, &copy->serial,
                           sizeof copy->serial);
}

static void clipboard_on_written(const char *block_id, const Json *payload)
{
    if (strcmp(block_id, app.focused_buffer) != 0)
    {
        LOG("clipboard: a copy from %s, not the focused pane, is not taken", block_id);
        return;
    }
    ClipboardCopy *copy = &app.clipboard;
    copy->serial++; // (a copy still being read is dropped: this one is newer)
    buffer_free(&copy->text);
    const Json *text = json_get(payload, "text");
    if (text && text->type == J_STR)
    {
        if (text->slen <= CLIPBOARD_MAX_BYTES)
        {
            frontend_set_clipboard(text->s, text->slen);
        }
        return;
    }
    f64 bytes = json_get_num(payload, "bytes", 0);
    if (bytes < 1 || bytes > CLIPBOARD_MAX_BYTES || !json_get(payload, "id"))
    {
        return;
    }
    copy_text(copy->block_id, sizeof copy->block_id, block_id);
    copy->id = (u64)json_get_int(payload, "id", 0, 0, (s64)1 << 53);
    copy->total = (u64)bytes;
    clipboard_read_next();
}
