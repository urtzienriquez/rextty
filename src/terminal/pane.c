// A pane: one Rex terminal block, mirrored with libghostty-vt from its data stream (a snapshot, then live output
// with Rex's records in it).

// snapshot records: u16 tag, u32 length, u32 crc, then the payload
#define SNAP_ENVELOPE 10
#define SNAP_RECORD_HEADER 10
#define SNAP_TAG_READY 5 // what the terminal shows is before it, its history after it
#define SNAP_TAG_FINISH 6
#define MAX_SNAP (256u << 20) // give up on a snapshot larger than this

// The pixels of images a screen keeps, the oldest going first: as Ghostty's image-storage-limit. (libghostty-vt's own
// 10 MB is less than one picture that fills a large window, and an image over the limit is dropped.)
#define PANE_IMAGE_BYTES 320000000u

#define APC_PREFIX "\x1b_rex1;"
#define APC_PREFIX_LEN 7
#define MAX_APC (1u << 20)

static Pane *pane_new(const char *block_id, const char *buffer_id)
{
    Arena *arena = arena_create(16 * 1024);
    Pane *pane = arena_push_struct(arena, Pane);
    pane->arena = arena;
    copy_text(pane->block_id, sizeof pane->block_id, block_id);
    copy_text(pane->buffer_id, sizeof pane->buffer_id, buffer_id);
    pane->ws.fd = -1;
    pane->state = PANE_CLOSED;
    return pane;
}

static bool pane_is_second(const Pane *pane)
{
    return strcmp(pane->block_id, pane->buffer_id) != 0;
}

static void pane_title_changed(GhosttyTerminal t, void *context)
{
    (void)t, (void)context;
    app_title_mark_dirty();
}

static void pane_history_drop(Pane *pane)
{
    ghostty_snapshot_decoder_free(pane->snapshot_decoder); // (NULL: nothing)
    pane->snapshot_decoder = NULL;
    buffer_free(&pane->snapshot);
    pane->snapshot_whole = pane->snapshot_read = 0;
    pane->snapshot_ready = pane->snapshot_finished = false;
}

static void pane_free_mirror(Pane *pane)
{
    if (pane->term)
    {
        app_on_pane_unmirror(pane);
    }
    pane_history_drop(pane);
    pane_images_free(pane);
    ghostty_render_state_row_cells_free(pane->cells); // (each takes NULL)
    ghostty_render_state_row_iterator_free(pane->rows);
    ghostty_render_state_free(pane->rs);
    ghostty_terminal_free(pane->term);
    pane->cells = NULL;
    pane->rows = NULL;
    pane->rs = NULL;
    pane->term = NULL;
}

static void pane_drop_waiting(Pane *pane)
{
    buffer_free(&pane->waiting);
    pane->waiting_at = 0;
}

static void pane_free(Pane *pane)
{
    if (!pane)
    {
        return;
    }
    frontend_pane_freed(pane);
    websocket_close(&pane->ws);
    pane_drop_waiting(pane);
    pane_free_mirror(pane);
    buffer_free(&pane->pre);
    arena_release(pane->arena); // (the Pane too)
}

// a data ticket: 16 bytes in base64url (22 characters, and maybe ==)
static bool pane_ticket_decode(const char *ticket, u8 out[16])
{
    char text[25] = "======================"
                    "==";
    u64 size = strcspn(ticket, "=");
    u8 bytes[18];
    if (size != 22)
    {
        return false;
    }
    for (u64 i = 0; i < size; i++)
    {
        text[i] = ticket[i] == '-' ? '+' : ticket[i] == '_' ? '/' : ticket[i];
    }
    if (EVP_DecodeBlock(bytes, (const u8 *)text, 24) != 18)
    {
        return false;
    }
    memcpy(out, bytes, 16);
    return true;
}

#define PANE_HANDSHAKE_MS 5000

static s32 pane_open(Pane *pane, RexAddress *address, const char *ticket)
{
    u8 t[16];
    if (!pane_ticket_decode(ticket, t))
    {
        fail("bad data ticket");
        return -1;
    }
    websocket_close(&pane->ws);
    pane_drop_waiting(pane);
    if (websocket_connect(&pane->ws, address, "/api/data", "rex.data.terminal.v1", PANE_HANDSHAKE_MS))
    {
        return -1;
    }
    u8 hello[17] = {0x01};
    memcpy(hello + 1, t, 16);
    if (websocket_send(&pane->ws, WS_BINARY, hello, sizeof hello))
    {
        fail("can't send the data hello");
        return -1;
    }
    pane_free_mirror(pane);
    buffer_clear(&pane->pre);
    pane->state = PANE_CONNECTING;
    pane->output_count++; // (what it wrote meanwhile is in the snapshot)
    pane->exited = false;
    pane->at_prompt = pane->prompt_redraw_last = false; // (a snapshot doesn't say: known again at the next mark)
    pane->mark_tail_size = 0;
    return 0;
}

// ---------------------------------------------------------------------------
// live output

// rextty's shell integration (OSC 7701): "E" in the prompt, the shell takes rextty's changes in one step; and from
// zsh, the command line's length and cursor in characters at each redraw (an autosuggestion drawn after it is input
// too, but not the command's). A new prompt or a command forgets them (pane_note_prompt_marks). "F=left": the focus
// goes left from the program (Neovim's edge). "Q=ID;CODE": a program that took a window's place ended (shells.c).
// value: after "7701;".
static void pane_note_shell_line(Pane *pane, const u8 *value, u64 rest)
{
    static const char *const directions[] = {"left", "down", "up", "right"};
    for (s32 i = 0; i < 4 && rest > 2 && value[0] == 'F' && value[1] == '='; i++)
    { // Neovim at its edge, handing alt+h/j/k/l back (navigation_hand_back). Whole, up to its end: BEL or ST
        u64 size = strlen(directions[i]);
        if (rest > 2 + size && !memcmp(value + 2, directions[i], size) &&
            (value[2 + size] == 0x07 || value[2 + size] == 0x1b))
        {
            navigation_hand_back(pane, i);
            return;
        }
    }
    if (rest > 2 && value[0] == 'Q' && value[1] == '=')
    {
        shell_on_place_back(pane, value + 2, rest - 2);
        return;
    }
    if (rest >= 2 && value[0] == 'E' && value[1] == 0x07)
    {
        pane->shell_edits = true;
        return;
    }
    s32 chars = 0, cursor = 0;
    u64 i = 0;
    for (; i < rest && isdigit(value[i]); i++)
    {
        chars = MIN(chars * 10 + (value[i] - '0'), 1 << 20);
    }
    bool has_chars = i > 0, has_cursor = has_chars && i < rest && value[i++] == ';' && i < rest && isdigit(value[i]);
    for (; i < rest && isdigit(value[i]); i++)
    {
        cursor = MIN(cursor * 10 + (value[i] - '0'), 1 << 20);
    }
    if (has_cursor && i < rest && value[i] == 0x07)
    {
        pane->line_chars = chars, pane->line_cursor = cursor, pane->line_known = true;
    }
}

// The shell's prompt marks (OSC 133) in data: where the shell is (at_prompt), and whether it redraws only its
// prompt's last line (prompt_redraw_last). A command's end (D, with its status) is the command_finished event, once
// the mark's own end has come. seam: 0, or where the last read's end joins this one's start (see pane_vt_write):
// then only a mark across it is an event (the others are each read's own).
static void pane_note_prompt_marks(Pane *pane, const u8 *data, u64 size, u64 seam)
{
    static const char mark[] = "\x1b]133;", line[] = "\x1b]7701;";
    u64 mark_size = sizeof mark - 1, line_size = sizeof line - 1;
    for (const u8 *at = memmem(data, size, "\x1b]", 2); at;
         at = memmem(at + 2, size - (u64)(at + 2 - data), "\x1b]", 2))
    { // (both kinds in the order they came: a command's C after the last line report forgets it)
        u64 left = size - (u64)(at - data), length = 2;
        while (length < left && at[length] != 0x07 && at[length] != 0x1b)
        {
            length++;
        }
        if (seam && (u64)(at - data) >= seam)
        { // (this read's own: its pass has it)
            break;
        }
        if (seam && (u64)(at - data) + length < seam)
        { // (whole in the last read, which had it: a command that ended would begin again)
            continue;
        }
        if (left >= line_size && !memcmp(at, line, line_size))
        {
            pane_note_shell_line(pane, at + line_size, left - line_size);
            continue;
        }
        if (left < mark_size || memcmp(at, mark, mark_size))
        {
            continue;
        }
        u64 rest = left - mark_size;
        const u8 *letter = at + mark_size;
        if (rest > 0)
        {
            pane->at_prompt = *letter == 'A' || *letter == 'B' || *letter == 'P';
            u64 options = 0; // (up to BEL or ST's ESC: what follows is another sequence's)
            while (options < rest && letter[options] != 0x07 && letter[options] != 0x1b)
            {
                options++;
            }
            if (*letter == 'A')
            {
                pane->prompt_redraw_last = memmem(letter, options, "redraw=last", 11) != NULL;
            }
            if (*letter == 'C')
            {
                pane->commands_run++;
            }
            if (*letter == 'A' || *letter == 'C')
            { // (until the shell says them again: bash never says the line; another shell run in it, neither)
                pane->line_known = pane->shell_edits = false;
            }
            if (*letter == 'C' && !pane->command_at)
            {
                pane->command_at = time_now_ms(); // (a mark seen again across a seam: the first time stays)
            }
            u64 start = (u64)(at - data), end = start + mark_size + options;
            if (*letter == 'D' && (pane->kept || pane_is_second(pane)))
            { // (another session's: nothing here hears of it; or the buffer's own window tells it)
                pane->command_at = 0;
            }
            else if (*letter == 'D' && options < rest && (!seam || end >= seam))
            {
                AutocmdArgs args = {0};
                copy_text(args.pane, sizeof args.pane, pane->block_id);
                args.has_exit_code = options > 2 && letter[1] == ';' && isdigit(letter[2]);
                for (u64 i = 2; args.has_exit_code && i < options && isdigit(letter[i]); i++)
                {
                    args.exit_code = MIN(args.exit_code * 10 + (letter[i] - '0'), 1 << 20);
                }
                autocmd_emit_later("command_finished", &args);
                if (pane->command_at)
                {
                    activity_command_finished(pane, time_now_ms() - pane->command_at, args.has_exit_code,
                                              args.exit_code);
                }
                pane->command_at = 0;
            }
        }
    }
}

// Output to the mirror, noting the shell's prompt marks on the way. A mark cut between two reads is seen in the end
// of the last one put before the start of this one.
static void pane_vt_write(Pane *pane, const u8 *data, u64 size)
{
    if (pane->resize_applied && size)
    {
        pane->resize_applied = false, pane->resize_redraw_until = 0;
    }
    if (pane->mark_tail_size && size)
    {
        u8 joined[2 * sizeof pane->mark_tail];
        u64 take = MIN(size, sizeof joined - pane->mark_tail_size);
        memcpy(joined, pane->mark_tail, pane->mark_tail_size);
        memcpy(joined + pane->mark_tail_size, data, take);
        pane_note_prompt_marks(pane, joined, pane->mark_tail_size + take, pane->mark_tail_size);
    }
    pane_note_prompt_marks(pane, data, size, 0); // (after: the last mark is the one that counts)
    if (size >= sizeof pane->mark_tail)
    {
        memcpy(pane->mark_tail, data + size - sizeof pane->mark_tail, sizeof pane->mark_tail);
        pane->mark_tail_size = sizeof pane->mark_tail;
    }
    else if (size)
    { // (a short read: what it ends with is the old tail's end and it)
        u64 keep = MIN(pane->mark_tail_size, sizeof pane->mark_tail - size);
        memmove(pane->mark_tail, pane->mark_tail + pane->mark_tail_size - keep, keep);
        memcpy(pane->mark_tail + keep, data, size);
        pane->mark_tail_size = keep + size;
    }
    pane->output_count++;
    images_vt_write(pane, data, size);
}

// whether row y (counted as tag says) continues on the row under it
static bool pane_row_wraps(GhosttyTerminal term, GhosttyPointTag tag, s32 y)
{
    GhosttyPoint point = {.tag = tag, .value = {.coordinate = {.x = 0, .y = (u32)MAX(y, 0)}}};
    GhosttyGridRef ref = {0};
    GhosttyRow row;
    bool wraps = false;
    if (y >= 0 && ghostty_terminal_grid_ref(term, point, &ref) == GHOSTTY_SUCCESS &&
        ghostty_grid_ref_row(&ref, &row) == GHOSTTY_SUCCESS)
    {
        ghostty_row_get(row, GHOSTTY_ROW_DATA_WRAP, &wraps);
    }
    return wraps;
}

// Whether row y of the screen is a prompt's: marked so (the terminal marks the rows a prompt wraps onto), or begun by
// what is typed at it (a newline in what is typed leaves the row unmarked). starts_prompt: the row begins with the
// prompt's own text.
static bool pane_row_is_prompt(GhosttyTerminal term, s32 y, bool *starts_prompt)
{
    GhosttyPoint point = {.tag = GHOSTTY_POINT_TAG_ACTIVE, .value = {.coordinate = {.x = 0, .y = (u32)MAX(y, 0)}}};
    GhosttyGridRef ref = {0};
    GhosttyRow row;
    GhosttyCell cell;
    GhosttyRowSemanticPrompt kind = GHOSTTY_ROW_SEMANTIC_NONE;
    GhosttyCellSemanticContent content = GHOSTTY_CELL_SEMANTIC_OUTPUT;
    *starts_prompt = false;
    if (ghostty_terminal_grid_ref(term, point, &ref) != GHOSTTY_SUCCESS ||
        ghostty_grid_ref_row(&ref, &row) != GHOSTTY_SUCCESS)
    {
        return false;
    }
    ghostty_row_get(row, GHOSTTY_ROW_DATA_SEMANTIC_PROMPT, &kind);
    if (ghostty_grid_ref_cell(&ref, &cell) == GHOSTTY_SUCCESS)
    {
        ghostty_cell_get(cell, GHOSTTY_CELL_DATA_SEMANTIC_CONTENT, &content);
    }
    *starts_prompt = content == GHOSTTY_CELL_SEMANTIC_PROMPT;
    return kind != GHOSTTY_ROW_SEMANTIC_NONE || content != GHOSTTY_CELL_SEMANTIC_OUTPUT;
}

// The first row of the line holding the cursor at a prompt: the row its prompt's (last) line begins on. -1 if the
// cursor isn't on a prompt's rows, or the line began above the screen. The rows are found by the prompt's marks, not
// by wrapping: readline also moves to a new row with a newline, which leaves a row unwrapped.
static s32 pane_prompt_first_row(GhosttyTerminal term, s32 cursor_y)
{
    s32 first = cursor_y;
    for (bool starts_prompt = false;; first--)
    {
        if (!pane_row_is_prompt(term, first, &starts_prompt) && first != cursor_y)
        {
            return -1; // (the cursor's own row may be empty)
        }
        if (starts_prompt)
        {
            break;
        }
        if (first == 0)
        {
            return -1;
        }
    }
    while (first > 0 && pane_row_wraps(term, GHOSTTY_POINT_TAG_ACTIVE, first - 1))
    {
        first--; // (a prompt line wider than the screen)
    }
    return first;
}

// The columns bash's prompt takes (its last line), or 0 when the pane isn't at bash's prompt. Below that width
// readline miscounts its own rows (a prompt that fills a row exactly, or wraps), and its redraw after a resize leaves
// a copy whatever the terminal does: so while at its prompt, its terminal is kept wider (pane_columns_wanted).
static s32 pane_prompt_columns(Pane *pane)
{
    if (!pane->term || !pane->at_prompt || !pane->prompt_redraw_last)
    {
        return 0;
    }
    u16 cursor_y = 0, rows = 0, columns = 0;
    ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &cursor_y);
    ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_ROWS, &rows);
    ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_COLS, &columns);
    s32 first = cursor_y < rows ? pane_prompt_first_row(pane->term, cursor_y) : -1, count = 0;
    for (s32 y = first; y >= 0 && y < rows; y++)
    {
        GhosttyPoint point = {.tag = GHOSTTY_POINT_TAG_ACTIVE, .value = {.coordinate = {.x = 0, .y = (u32)y}}};
        GhosttyGridRef ref = {0};
        if (ghostty_terminal_grid_ref(pane->term, point, &ref) != GHOSTTY_SUCCESS)
        {
            break;
        }
        for (s32 x = 0; x < columns; x++)
        {
            ref.x = (u16)x; // (the same row: one lookup for all of it)
            GhosttyCell cell;
            GhosttyCellSemanticContent content = GHOSTTY_CELL_SEMANTIC_OUTPUT;
            if (ghostty_grid_ref_cell(&ref, &cell) == GHOSTTY_SUCCESS)
            {
                ghostty_cell_get(cell, GHOSTTY_CELL_DATA_SEMANTIC_CONTENT, &content);
            }
            if (content != GHOSTTY_CELL_SEMANTIC_PROMPT)
            {
                return count;
            }
            count++;
        }
        if (!pane_row_wraps(pane->term, GHOSTTY_POINT_TAG_ACTIVE, y))
        {
            break;
        }
    }
    return count;
}

// Before the columns change under bash's prompt. On SIGWINCH bash (readline 8) goes down to the last row of its
// line as the line took rows at the old width, then up, clearing each row, to the line's first row (its prompt's
// last line), and redraws from there: it counts on the line taking the same rows as before, with the cursor in the
// same one of them. bash marks its prompt redraw=last, and on a resize the terminal clears only the cursor's row and
// reflows the line's other rows to the new width; the line then takes more or fewer rows, bash's climb ends inside
// or above it, and a copy stays behind, one more at each step of a drag. (zsh is marked redraw=1: the terminal keeps
// its rows, blank.) So from the line's first row to the bottom (all bash's at its prompt) the rows are made blank
// rows that don't wrap (deleted, then as many inserted: IL's rows carry no wrap), which the resize keeps as they are,
// and bash's climb lands on the first. The rows are found by the prompt's marks, not by wrapping: readline also
// moves to a new row with a newline (when a row fills exactly), which leaves a row unwrapped.
static void pane_prompt_clear_line(Pane *pane, s32 columns)
{
    u16 old_columns = 0, cursor_y = 0, rows = 0;
    ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_COLS, &old_columns);
    ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &cursor_y);
    ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_ROWS, &rows);
    if (!pane->at_prompt || !pane->prompt_redraw_last || columns == old_columns || cursor_y >= rows)
    {
        return;
    }
    s32 first = pane_prompt_first_row(pane->term, cursor_y);
    if (first < 0)
    {
        return;
    }
    s32 above = cursor_y - first, line_rows = rows - first;
    char sequence[64];
    s32 length = 0;
    if (above)
    {
        length += snprintf(sequence + length, sizeof sequence - (u64)length, "\x1b[%dA", above); // (CUU)
    }
    length += snprintf(sequence + length, sizeof sequence - (u64)length, "\x1b[%dM\x1b[%dL", line_rows, line_rows);
    if (above)
    {
        length += snprintf(sequence + length, sizeof sequence - (u64)length, "\x1b[%dB", above); // (CUD)
    }
    ghostty_terminal_vt_write(pane->term, (const u8 *)sequence, (u64)length);
}

// A screen this big takes 64 MB (8 bytes a cell), and is far more than any display shows: only a server that means
// harm asks for more, and it could take all the memory.
#define PANE_MAX_CELLS (8 << 20)

static bool pane_size_is_sane(s32 cols, s32 rows)
{
    return cols > 0 && rows > 0 && cols < 65536 && rows < 65536 && (s64)cols * rows <= PANE_MAX_CELLS;
}

static void pane_apply_record(Pane *pane, const char *json, u64 len)
{
    Json *r = json_parse(json, len);
    if (!r)
    {
        return;
    }
    const char *type = json_get_str(r, "type", "");
    if (!strcmp(type, "resize") && pane->term)
    {
        s32 cols = (s32)json_get_int(r, "cols", 0, 0, 65535), rows = (s32)json_get_int(r, "rows", 0, 0, 65535);
        s32 cw = (s32)json_get_int(r, "cell_width_px", 0, 0, 65535),
            ch = (s32)json_get_int(r, "cell_height_px", 0, 0, 65535);
        if (pane_size_is_sane(cols, rows))
        {
            pane_history_finish(pane); // (it is of the old width: it can't join a terminal of another)
            pane_prompt_clear_line(pane, cols);
            pane->resize_applied = pane->resize_redraw_until > 0;
            app_on_pane_resize(pane, true);
            if (ghostty_terminal_resize(pane->term, (u16)cols, (u16)rows, (u32)MAX(cw, 0), (u32)MAX(ch, 0)) !=
                GHOSTTY_SUCCESS)
            { // (the terminal can't be used after)
                die("out of memory");
            }
            app_on_pane_resize(pane, false);
            pane->dirty = true;
        }
    }
    else if (!strcmp(type, "child_exited"))
    {
        pane->exited = true;
        pane->exit_code = (s32)json_get_int(r, "exit_code", 0, INT32_MIN, INT32_MAX);
    }
    json_free(r);
}

// a record "ESC _ rex1;<nonce>;<json> ESC \" starting at s (len n): its total
// length and its JSON, 0 if incomplete, -1 if it isn't one of ours (pass it through)
static s64 pane_parse_apc(const Pane *pane, const u8 *s, u64 n, const char **json, u64 *json_length)
{
    if (n < APC_PREFIX_LEN)
    {
        return memcmp(s, APC_PREFIX, n) ? -1 : 0;
    }
    if (memcmp(s, APC_PREFIX, APC_PREFIX_LEN))
    {
        return -1;
    }
    u64 i = APC_PREFIX_LEN;
    // the nonce (decimal or hex digits) up to ';'
    char nb[24];
    u64 k = 0;
    while (i < n && s[i] != ';' && k < sizeof nb - 1)
    {
        nb[k++] = (char)s[i++];
    }
    if (i >= n)
    {
        return n > MAX_APC ? -1 : 0;
    }
    if (s[i] != ';')
    {
        return -1;
    }
    nb[k] = 0;
    char want_dec[24], want_hex[24];
    snprintf(want_dec, sizeof want_dec, "%" PRIu64, pane->nonce);
    snprintf(want_hex, sizeof want_hex, "%016" PRIx64, pane->nonce);
    if (strcmp(nb, want_dec) && strcasecmp(nb, want_hex))
    {
        return -1;
    }
    u64 js = ++i;
    for (; i < n; i++)
    {
        if (s[i] == 0x07)
        { // (BEL ends it too)
            *json = (const char *)s + js, *json_length = i - js;
            return (s64)(i + 1);
        }
        if (s[i] == 0x1b)
        {
            if (i + 1 >= n)
            {
                return 0;
            }
            if (s[i + 1] != '\\')
            { // (JSON holds no ESC, and one ends the sequence)
                return -1;
            }
            *json = (const char *)s + js, *json_length = i - js;
            return (s64)(i + 2);
        }
        if (i - js > MAX_APC)
        {
            return -1;
        }
    }
    return 0;
}

static void pane_live_write(Pane *pane, const u8 *d, u64 n);
static u64 pane_live_turn(Pane *pane, const u8 *d, u64 n, f64 until);

// the buffer's other windows get what came for its own
static void pane_live_followers(const Pane *own, const u8 *d, u64 n) // (n 0: those not started yet start)
{
    for (s32 i = 0; i < pane_count_streams(); i++)
    {
        Pane *pane = pane_stream_at(i);
        // (a second window, not the block itself: moved to the session kept, it can be here twice for a moment)
        if (pane != own && pane_is_second(pane) && !strcmp(pane->buffer_id, own->block_id))
        {
            if (pane->state != PANE_LIVE)
            {
                pane_follow(pane, own);
            }
            else if (n)
            {
                pane_live(pane, d, n);
            }
        }
    }
}

// output bytes: to the mirror, minus our records
static void pane_live(Pane *pane, const u8 *d, u64 n)
{
    pane_live_turn(pane, d, n, INFINITY);
}

// A few sequences take long (each of `x CSI 65535 b` in insert mode, 20 ms: a read full of them, a minute), so output
// is taken in turns of this long, a slice after another: what is left waits while keys are read and a frame is drawn,
// and nothing more is read of that pane's stream meanwhile.
#define PANE_TURN_MS 8.0
#define PANE_SLICE_MAX 512
#define PANE_SLICE_MIN 64 // (after a slow one)

// the same till the turn ends, at least a slice: how much of it was taken
static u64 pane_live_turn(Pane *pane, const u8 *d, u64 n, f64 until)
{
    static u64 slice = PANE_SLICE_MAX;
    normal_on_output(pane, false);
    if (pane->pre.len || memmem(d, n, APC_PREFIX, APC_PREFIX_LEN))
    { // (a resize needs the history, and that starts the buffer's other windows as copies: before any of this is in)
        pane_history_finish(pane);
    }
    u64 taken = 0;
    for (f64 now = 0; taken < n && now < until;)
    {
        u64 size = until == INFINITY ? n : MIN(n - taken, slice);
        f64 began = time_now_ms();
        pane_live_write(pane, d + taken, size);
        taken += size;
        now = time_now_ms();
        slice = now - began > 1 ? PANE_SLICE_MIN : MIN(slice * 2, PANE_SLICE_MAX);
    }
    normal_on_output(pane, true);
    help_on_output(pane); // (after NORMAL's: a jump to a tag wins over holding the view still)
    if (!pane_is_second(pane))
    {
        pane_live_followers(pane, d, taken);
    }
    return taken;
}

static void pane_live_write(Pane *pane, const u8 *d, u64 n)
{
    if (pane->pre.len)
    { // (a record split across chunks)
        // past its nonce (longer than any), only its end is news: looked for in what came, not from its start again
        bool begun = pane->pre.len > 64 && pane->pre.p[pane->pre.len - 1] != 0x1b;
        buffer_append(&pane->pre, d, n);
        if (begun && pane->pre.len <= MAX_APC && !memchr(d, 0x1b, n) && !memchr(d, 0x07, n))
        {
            return;
        }
        Buffer b = pane->pre;
        pane->pre = (Buffer){0};
        pane_live_write(pane, b.p, b.len);
        buffer_free(&b);
        return;
    }
    // (records are found by their whole prefix: colored output has an ESC every few bytes, and stopping at each costs
    // more than the search)
    u64 start = 0, i = 0;
    while (i < n)
    {
        const u8 *record = memmem(d + i, n - i, APC_PREFIX, APC_PREFIX_LEN);
        if (!record)
        {
            break;
        }
        i = (u64)(record - d);
        const char *json = NULL;
        u64 json_length = 0;
        s64 r = pane_parse_apc(pane, d + i, n - i, &json, &json_length);
        if (r < 0)
        {
            i++;
            continue;
        }
        if (i > start)
        {
            pane_vt_write(pane, d + start, i - start);
        }
        if (r == 0)
        { // incomplete: keep it for the next chunk
            buffer_append(&pane->pre, d + i, n - i);
            pane->dirty = true;
            return;
        }
        pane_apply_record(pane, json, json_length); // (after the output before it: a resize reflows what is there)
        i += (u64)r;
        start = i;
    }
    u64 cut = 0; // the start of a record cut by the chunk's end: kept for the next chunk
    for (u64 k = MIN(APC_PREFIX_LEN - 1, n - start); k > 0 && !cut; k--)
    {
        if (d[n - k] == 0x1b && !memcmp(d + n - k, APC_PREFIX, k))
        {
            cut = k;
        }
    }
    if (n - cut > start)
    {
        pane_vt_write(pane, d + start, n - cut - start);
    }
    if (cut)
    {
        buffer_append(&pane->pre, d + n - cut, cut);
    }
    pane->dirty = true;
}

// ---------------------------------------------------------------------------
// snapshot

// The snapshot's records that are whole in what came so far (snapshot_whole), and whether READY and FINISH are among
// them. Each record is looked at once.
static void pane_snapshot_scan(Pane *pane)
{
    const Buffer *b = &pane->snapshot;
    if (!pane->snapshot_whole && b->len >= SNAP_ENVELOPE)
    {
        pane->snapshot_whole = SNAP_ENVELOPE;
    }
    while (pane->snapshot_whole && !pane->snapshot_finished && pane->snapshot_whole + SNAP_RECORD_HEADER <= b->len)
    {
        const u8 *h = b->p + pane->snapshot_whole;
        u16 tag = (u16)(h[0] | h[1] << 8);
        u32 len = (u32)h[2] | (u32)h[3] << 8 | (u32)h[4] << 16 | (u32)h[5] << 24;
        if (pane->snapshot_whole + SNAP_RECORD_HEADER + len > b->len)
        {
            return;
        }
        pane->snapshot_whole += SNAP_RECORD_HEADER + len;
        pane->snapshot_ready |= tag == SNAP_TAG_READY;
        pane->snapshot_finished |= tag == SNAP_TAG_FINISH;
    }
}

// the decoder's reads: from the whole records (it is only called when what it needs is in them)
static bool pane_snapshot_read(void *context, u8 *buffer, u64 capacity, u64 *read_size)
{
    Pane *pane = context;
    u64 size = MIN(capacity, pane->snapshot_whole - pane->snapshot_read);
    if (!size)
    {
        return false;
    }
    memcpy(buffer, pane->snapshot.p + pane->snapshot_read, size);
    pane->snapshot_read += size;
    *read_size = size;
    return true;
}

// The mirror, from the start of the snapshot (READY is in): the terminal as it shows. Its history comes after
// (pane_history_restore), so a pane with a long one shows as soon as any other.
static s32 pane_make_mirror(Pane *pane)
{
    GhosttyReader reader = {.read = pane_snapshot_read, .userdata = pane};
    if (ghostty_snapshot_decoder_new(NULL, &pane->snapshot_decoder, reader) != GHOSTTY_SUCCESS)
    {
        return -1;
    }
    bool compress = true; // (history pages stay compressed until read)
    ghostty_snapshot_decoder_set(pane->snapshot_decoder, GHOSTTY_SNAPSHOT_DECODER_OPT_COMPRESS_HISTORY, &compress);
    u64 image_bytes = PANE_IMAGE_BYTES; // (here, so that the snapshot's own images have it too)
    ghostty_snapshot_decoder_set(pane->snapshot_decoder, GHOSTTY_SNAPSHOT_DECODER_OPT_KITTY_IMAGE_STORAGE_LIMIT,
                                 &image_bytes);
    GhosttyTerminal t = NULL;
    GhosttyResult r = ghostty_snapshot_decoder_ready(pane->snapshot_decoder, &t);
    if (r != GHOSTTY_SUCCESS || !t)
    {
        LOG("pane %s: snapshot decode failed (%d)", pane->block_id, r);
        return -1;
    }
    pane->term = t;
    u16 cols = 0, rows = 0;
    ghostty_terminal_get(t, GHOSTTY_TERMINAL_DATA_COLS, &cols);
    ghostty_terminal_get(t, GHOSTTY_TERMINAL_DATA_ROWS, &rows);
    if (!pane_size_is_sane(cols, rows))
    {
        LOG("pane %s: a snapshot of %d x %d", pane->block_id, cols, rows);
        return -1;
    }
    // images: only what arrives in the stream, never from files or shared memory
    bool off = false;
    ghostty_terminal_set(t, GHOSTTY_TERMINAL_OPT_KITTY_IMAGE_MEDIUM_FILE, &off);
    ghostty_terminal_set(t, GHOSTTY_TERMINAL_OPT_KITTY_IMAGE_MEDIUM_TEMP_FILE,
                         NULL); // (it takes a folder's name, not a bool)
    ghostty_terminal_set(t, GHOSTTY_TERMINAL_OPT_KITTY_IMAGE_MEDIUM_SHARED_MEM, &off);
    ghostty_terminal_set(t, GHOSTTY_TERMINAL_OPT_TITLE_CHANGED, (const void *)pane_title_changed);
    if (ghostty_render_state_new(NULL, &pane->rs) != GHOSTTY_SUCCESS ||
        ghostty_render_state_row_iterator_new(NULL, &pane->rows) != GHOSTTY_SUCCESS ||
        ghostty_render_state_row_cells_new(NULL, &pane->cells) != GHOSTTY_SUCCESS)
    {
        die("out of memory");
    }
    pane_images_limit(pane);
    frontend_pane_created(pane);
    return 0;
}

static bool pane_history_pending(const Pane *pane)
{
    return pane->snapshot_decoder != NULL;
}

// The rows of its history not restored yet, a page at a time (a fraction of a ms each) until the time is `stop`, once
// all of the snapshot has come. True: there is more to do now.
static bool pane_history_restore(Pane *pane, f64 stop)
{
    if (!pane->snapshot_decoder || !pane->snapshot_finished)
    {
        return false;
    }
    GhosttyTerminalScrollbar before = {0}, after = {0};
    ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &before);
    GhosttyResult r;
    do
    {
        r = ghostty_snapshot_decoder_next(pane->snapshot_decoder);
    } while (r == GHOSTTY_SUCCESS && time_now_ms() < stop);
    ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &after);
    if (after.total > before.total)
    {
        app_on_pane_history(pane, (s32)(after.total - before.total));
    }
    if (r == GHOSTTY_SUCCESS)
    {
        return true;
    }
    if (r != GHOSTTY_NO_VALUE)
    { // (the terminal stays, with the history it has)
        LOG("pane %s: its history can't be restored (%d)", pane->block_id, r);
    }
    pane_history_drop(pane);
    pane_images_limit(pane);
    pane->dirty = true; // (images whose pixels came last)
    help_on_output(pane);
    if (!pane_is_second(pane))
    {
        pane_live_followers(pane, NULL, 0);
    }
    return false;
}

static void pane_history_finish(Pane *pane)
{
    pane_history_restore(pane, INFINITY);
}

static f64 pane_turn_until = INFINITY; // (no turn: all of it is taken at once)

static void pane_take(Pane *pane, const u8 *data, u64 size)
{
    bool waits = pane->waiting.len || time_now_ms() >= pane_turn_until;
    u64 taken = waits ? 0 : pane_live_turn(pane, data, size, pane_turn_until);
    if (taken < size)
    {
        buffer_append(&pane->waiting, data + taken, size - taken);
    }
}

// what waited: true if it is all taken
static bool pane_take_waiting(Pane *pane)
{
    if (pane->waiting.len)
    {
        pane->waiting_at += pane_live_turn(pane, pane->waiting.p + pane->waiting_at,
                                           pane->waiting.len - pane->waiting_at, pane_turn_until);
    }
    if (pane->waiting_at < pane->waiting.len)
    {
        return false;
    }
    buffer_clear(&pane->waiting);
    pane->waiting_at = 0;
    return true;
}

static void pane_on_stream_bytes(Pane *pane, const u8 *d, u64 n)
{
    if (pane->state == PANE_LIVE)
    {
        pane_take(pane, d, n);
        return;
    }
    if (pane->state != PANE_SNAPSHOT)
    {
        return;
    }
    buffer_append(&pane->snapshot, d, n);
    pane_snapshot_scan(pane);
    if (!pane->term && pane->snapshot_ready)
    {
        if (pane_make_mirror(pane))
        { // (not half of one left: it would count as a stream that was live)
            pane_free_mirror(pane);
            pane->state = PANE_CLOSED;
            return;
        }
        view_switch_note("snapshot");
        pane->dirty = true;
    }
    if (!pane->snapshot_finished)
    {
        if (pane->snapshot.len > MAX_SNAP)
        {
            LOG("pane %s: snapshot too large", pane->block_id);
            pane->state = PANE_CLOSED;
        }
        return;
    }
    if (!pane->term)
    {
        LOG("pane %s: a snapshot that never was ready", pane->block_id);
        pane->state = PANE_CLOSED;
        return;
    }
    LOG("pane %s: snapshot %" PRIu64 " bytes", pane->block_id, pane->snapshot_whole);
    pane->state = PANE_LIVE;
    for (s32 i = 0; i < pane_count_streams(); i++)
    { // (a stream begun again: its other windows begin again too, once its history is in)
        Pane *other = pane_stream_at(i);
        if (other != pane && pane_is_second(other) && !strcmp(other->buffer_id, pane->block_id))
        {
            other->state = PANE_CLOSED;
        }
    }
    pane->fails = 0;
    pane->dirty = true;
    if (pane->snapshot.len > pane->snapshot_whole)
    { // (live output already: a copy, since a resize in it restores the history and lets the snapshot go)
        ArenaTemp scratch = scratch_begin(NULL);
        u64 size = pane->snapshot.len - pane->snapshot_whole;
        u8 *rest = arena_push(scratch.arena, size);
        memcpy(rest, pane->snapshot.p + pane->snapshot_whole, size);
        pane_take(pane, rest, size);
        scratch_end(scratch);
    }
}

// Rex gives a client one stream for a block, so a second window on a buffer has none: it starts as a copy of the
// terminal of the buffer's own window, and gets the output that comes for that one (pane_live). Not while an escape
// sequence is cut by the end of what came (libghostty can't copy that terminal): the next output tries again.
static void pane_follow(Pane *pane, const Pane *own)
{
    u8 *bytes = NULL;
    u64 size = 0;
    f64 began = time_now_ms();
    if (own->state != PANE_LIVE || !own->term || pane_history_pending(own) ||
        ghostty_snapshot_encode_alloc(own->term, NULL, &bytes, &size) != GHOSTTY_SUCCESS)
    {
        return;
    }
    pane_free_mirror(pane);
    buffer_append(&pane->snapshot, bytes, size);
    ghostty_free(NULL, bytes, size);
    pane_snapshot_scan(pane);
    if (!pane->snapshot_ready || !pane->snapshot_finished || pane_make_mirror(pane))
    {
        pane_free_mirror(pane);
        return;
    }
    LOG("pane %s: a copy of %s, %" PRIu64 " bytes, %.1f ms", pane->block_id, own->block_id, size,
        time_now_ms() - began);
    pane->state = PANE_LIVE;
    pane->nonce = own->nonce;
    buffer_clear(&pane->pre);
    buffer_append(&pane->pre, own->pre.p, own->pre.len);
    pane->at_prompt = own->at_prompt, pane->prompt_redraw_last = own->prompt_redraw_last;
    pane->commands_run = own->commands_run, pane->command_at = own->command_at;
    pane->line_chars = own->line_chars, pane->line_cursor = own->line_cursor;
    pane->line_known = own->line_known, pane->shell_edits = own->shell_edits;
    memcpy(pane->mark_tail, own->mark_tail, sizeof pane->mark_tail);
    pane->mark_tail_size = own->mark_tail_size;
    pane->exited = own->exited, pane->exit_code = own->exit_code;
    pane->output_count++;
    pane->dirty = true;
    const Pane *from = own; // (the window split: the one of the buffer focused last)
    for (s32 i = 0; i < app.pane_count; i++)
    {
        const Pane *other = app.panes[i];
        if (other != pane && other->term && !strcmp(other->buffer_id, pane->buffer_id) &&
            other->focus_order > from->focus_order)
        {
            from = other;
        }
    }
    normal_place_copy(pane, from);
    help_on_output(pane);
}

// Compress the history of a pane that has been quiet for a while, in short steps until the time is `stop`
// (scrollback is up to 64 MiB a pane, and mostly compresses well). Returns when to come back (0: nothing to do);
// *finished is set when the last of it is done.
#define ZIP_IDLE_MS 1000
static f64 pane_compress(Pane *pane, f64 now, f64 stop, bool *finished)
{
    if (!pane->term || pane->state != PANE_LIVE || pane_history_pending(pane))
    {
        return 0;
    }
    u64 act = 0;
    if (ghostty_terminal_compression_activity(pane->term, &act) != GHOSTTY_SUCCESS)
    {
        return 0;
    }
    if (act != pane->zip_activity)
    { // (new output, a resize, ...: wait for quiet)
        pane->zip_activity = act;
        pane->zip_at = now + ZIP_IDLE_MS;
    }
    if (!pane->zip_at)
    {
        return 0;
    }
    if (now < pane->zip_at)
    {
        return pane->zip_at;
    }
    while (time_now_ms() < stop)
    {
        GhosttyTerminalCompressionResult r = GHOSTTY_TERMINAL_COMPRESSION_RESULT_UNSUPPORTED;
        if (ghostty_terminal_compress(pane->term, GHOSTTY_TERMINAL_COMPRESSION_MODE_INCREMENTAL, &r) !=
                GHOSTTY_SUCCESS ||
            r != GHOSTTY_TERMINAL_COMPRESSION_RESULT_PENDING)
        {
            pane->zip_at = 0;
            ghostty_terminal_compression_activity(pane->term, &pane->zip_activity);
            *finished = true;
            return 0;
        }
    }
    return time_now_ms() + 1; // (more to do: after a look at input)
}

static s32 pane_on_readable(Pane *pane)
{
    pane_turn_until = time_now_ms() + PANE_TURN_MS;
    if (!pane_take_waiting(pane))
    {
        pane_turn_until = INFINITY;
        return 0;
    }
    s32 r = websocket_read(&pane->ws);
    s32 op;
    const u8 *d;
    u64 len;
    while (websocket_next(&pane->ws, &op, &d, &len) == 1)
    {
        if (op != WS_BINARY)
        {
            continue;
        }
        if (pane->state == PANE_CONNECTING)
        {
            if (len >= 32 && d[0] == 0x81)
            { // WELCOME: type, token[16], pad[3], u32 window, u64 nonce
                u64 nonce = 0;
                for (s32 i = 0; i < 8; i++)
                {
                    nonce |= (u64)d[24 + i] << (8 * i);
                }
                pane->nonce = nonce;
                pane->state = PANE_SNAPSHOT;
                if (len > 32)
                {
                    pane_on_stream_bytes(pane, d + 32, len - 32);
                }
            }
            else if (len >= 1 && d[0] == 0x82)
            {
                LOG("pane %s: data stream rejected (%d)", pane->block_id, len > 1 ? d[1] : -1);
                pane->state = PANE_CLOSED;
            }
            continue;
        }
        pane_on_stream_bytes(pane, d, len);
    }
    pane_turn_until = INFINITY;
    if (pane->waiting.len && pane->state == PANE_LIVE)
    {
        return 0; // (a stream that ended has more to show first)
    }
    if (r < 0 || pane->ws.closed || pane->state == PANE_CLOSED)
    { // (also: rejected, or a snapshot we can't use)
        LOG("pane %s: stream closed (%d %s)", pane->block_id, pane->ws.close_code, pane->ws.close_reason);
        if (pane->ws.close_code == 4000)
        {
            pane->exited = true;
        }
        pane->state = PANE_CLOSED;
        websocket_close(&pane->ws);
        buffer_free(&pane->pre);
        pane_drop_waiting(pane);
        return -1;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// links in the text

#define PANE_URL_CELLS 1024 // (the rows read around the cell: a link longer than this is cut)

// a cell a link may hold (as Ghostty's link matching: no space, no quote or bracket that ends a link in prose)
static bool pane_url_takes(u32 cp)
{
    return cp > ' ' && cp != 0x7f && !strchr("<>\"'`{}|\\^", cp < 0x80 ? (s32)cp : 'a');
}

static bool pane_url_at(GhosttyTerminal term, GhosttyPointTag tag, s32 x, s32 y, char *buf, u64 size)
{
    return pane_link_find(term, tag, x, y, buf, size, NULL);
}

// the OSC 8 link of a cell (y counted as tag says) into buf: its length, 0 if none
static u64 pane_cell_uri(GhosttyTerminal term, GhosttyPointTag tag, s32 x, s32 y, char *buf, u64 size)
{
    GhosttyPoint point = {.tag = tag, .value = {.coordinate = {.x = (u16)MAX(x, 0), .y = (u32)MAX(y, 0)}}};
    GhosttyGridRef ref = {0};
    u64 written = 0;
    if (x < 0 || y < 0 || size < 2 || ghostty_terminal_grid_ref(term, point, &ref) != GHOSTTY_SUCCESS ||
        ghostty_grid_ref_hyperlink_uri(&ref, (u8 *)buf, size - 1, &written) != GHOSTTY_SUCCESS)
    {
        return 0;
    }
    buf[written] = 0;
    return written;
}

static bool pane_cell_has_uri(GhosttyTerminal term, GhosttyPointTag tag, s32 x, s32 y, const char *uri)
{
    ArenaTemp scratch = scratch_begin(NULL);
    u64 length = strlen(uri);
    char *other = arena_push(scratch.arena, length + 2);
    bool same = pane_cell_uri(term, tag, x, y, other, length + 2) == length && !strcmp(other, uri);
    scratch_end(scratch);
    return same;
}

#define PANE_OSC8_ROWS 32 // (the rows of a link looked at, above the cell and below it)

// An OSC 8 link's cells: from the cell at span's start, back and on while they have the same link. It goes on in the
// next row wherever that row has it: a program that wraps its own text (neomutt) writes each row apart, indented or
// beside a sidebar, so the cells between span's start and its end aren't all the link's (pane_cell_has_uri says).
static void pane_osc8_span(GhosttyTerminal term, GhosttyPointTag tag, const char *uri, PaneLinkSpan *span)
{
    u16 columns = 0;
    ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_COLS, &columns);
    for (s32 rows = 0, x = span->x0; x >= 0; rows++)
    {
        while (pane_cell_has_uri(term, tag, x - 1, span->y0, uri))
        {
            x--;
        }
        span->x0 = x;
        x = rows < PANE_OSC8_ROWS ? columns - 1 : -1;
        while (x >= 0 && !pane_cell_has_uri(term, tag, x, span->y0 - 1, uri))
        {
            x--;
        }
        span->y0 -= x >= 0;
    }
    for (s32 rows = 0, x = span->x1; x < columns; rows++)
    {
        while (x + 1 < columns && pane_cell_has_uri(term, tag, x + 1, span->y1, uri))
        {
            x++;
        }
        span->x1 = x;
        x = rows < PANE_OSC8_ROWS ? 0 : columns;
        while (x < columns && !pane_cell_has_uri(term, tag, x, span->y1 + 1, uri))
        {
            x++;
        }
        span->y1 += x < columns;
    }
}

static bool pane_link_find(GhosttyTerminal term, GhosttyPointTag tag, s32 x, s32 y, char *buf, u64 size,
                           PaneLinkSpan *span)
{
    GhosttyPoint point = {.tag = tag, .value = {.coordinate = {.x = (u16)MAX(x, 0), .y = (u32)MAX(y, 0)}}};
    GhosttyGridRef ref = {0};
    if (!term || size < 2 || ghostty_terminal_grid_ref(term, point, &ref) != GHOSTTY_SUCCESS)
    {
        return false;
    }
    if (pane_cell_uri(term, tag, x, y, buf, size))
    {
        if (span)
        {
            *span = (PaneLinkSpan){.is_osc8 = true, .x0 = x, .y0 = y, .x1 = x, .y1 = y};
            pane_osc8_span(term, tag, buf, span);
        }
        return true;
    }
    // the logical line: back to the row that doesn't continue one before it, then forward while rows wrap
    u16 columns = 0;
    ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_COLS, &columns);
    s32 first = y;
    for (s32 back = 0; back < 4 && pane_row_wraps(term, tag, first - 1); back++)
    {
        first--;
    }
    ArenaTemp scratch = scratch_begin(NULL);
    u32 *cells = arena_push_array(scratch.arena, u32, PANE_URL_CELLS);
    s32 *cell_x = arena_push_array(scratch.arena, s32, PANE_URL_CELLS); // (where each is: span)
    s32 *cell_y = arena_push_array(scratch.arena, s32, PANE_URL_CELLS);
    s32 count = 0, at = -1;
    for (s32 row_y = first; count < PANE_URL_CELLS; row_y++)
    {
        GhosttyGridRef line = {0};
        point.value.coordinate = (GhosttyPointCoordinate){.x = 0, .y = (u32)row_y};
        if (ghostty_terminal_grid_ref(term, point, &line) != GHOSTTY_SUCCESS)
        {
            break;
        }
        for (s32 column = 0; column < columns && count < PANE_URL_CELLS; column++)
        {
            line.x = (u16)column;
            GhosttyCell cell;
            u32 cp = 0;
            GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
            if (ghostty_grid_ref_cell(&line, &cell) == GHOSTTY_SUCCESS)
            {
                ghostty_cell_get(cell, GHOSTTY_CELL_DATA_CODEPOINT, &cp);
                ghostty_cell_get(cell, GHOSTTY_CELL_DATA_WIDE, &wide);
            }
            if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL || wide == GHOSTTY_CELL_WIDE_SPACER_HEAD)
            {
                continue; // (a wide character's other half)
            }
            if (row_y == y && column <= x)
            {
                at = count;
            }
            cell_x[count] = column, cell_y[count] = row_y;
            cells[count++] = cp;
        }
        if (!pane_row_wraps(term, tag, row_y) || row_y - y >= 4)
        {
            break;
        }
    }
    bool found = false;
    if (at >= 0 && pane_url_takes(cells[at]))
    {
        s32 start = at, end = at + 1;
        while (start > 0 && pane_url_takes(cells[start - 1]))
        {
            start--;
        }
        while (end < count && pane_url_takes(cells[end]))
        {
            end++;
        }
        // the word as text, then the last http(s):// in it that begins at or before the cell
        char *text = arena_push_array(scratch.arena, char, (u64)(end - start) * 4 + 1);
        u64 length = 0, cell_byte = 0;
        for (s32 i = start; i < end; i++)
        {
            if (i == at)
            {
                cell_byte = length;
            }
            length += (u64)utf8_encode(cells[i], text + length);
        }
        text[length] = 0;
        const char *url = NULL;
        for (const char *s = text; (s = strstr(s, "http")) && (u64)(s - text) <= cell_byte; s++)
        {
            if (!strncmp(s, "http://", 7) || !strncmp(s, "https://", 8))
            {
                url = s;
            }
        }
        if (url)
        {
            u64 url_length = length - (u64)(url - text);
            // prose around a link: a full stop or a comma after it, or a bracket it doesn't open, isn't part of it
            while (url_length && strchr(".,;:!?", url[url_length - 1]))
            {
                url_length--;
            }
            if (url_length && strchr(")]", url[url_length - 1]))
            {
                char open = url[url_length - 1] == ')' ? '(' : '[';
                if (!memchr(url, open, url_length))
                {
                    url_length--;
                }
            }
            found = url_length > 8 && url_length < size;
            if (found)
            {
                memcpy(buf, url, url_length);
                buf[url_length] = 0;
            }
            if (found && span)
            { // (the cells its first and last byte came from)
                u64 from = (u64)(url - text), to = from + url_length, bytes = 0;
                char unused[4];
                *span = (PaneLinkSpan){0};
                for (s32 i = start; i < end; i++)
                {
                    u64 next = bytes + (u64)utf8_encode(cells[i], unused);
                    if (bytes <= from && from < next)
                    {
                        span->x0 = cell_x[i], span->y0 = cell_y[i];
                    }
                    if (bytes < to && to <= next)
                    {
                        span->x1 = cell_x[i], span->y1 = cell_y[i];
                    }
                    bytes = next;
                }
            }
        }
    }
    scratch_end(scratch);
    return found;
}
