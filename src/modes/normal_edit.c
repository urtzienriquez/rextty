// NORMAL mode changing the shell's command line, as Neovim changes a buffer: d, c, g~, gu and gU with a motion or a
// text object, dd cc x X s S C D r ~ p P u ., the selection's d c ~ u U, and i a I A putting the shell's cursor where
// they say. The line is the one typed at the shell's prompt: the prompt's marks (OSC 133) mark the cells typed there
// as input. The shell owns the line (readline, zle), so a change is keys sent to it (arrows to the place,
// backspaces, the new text) and the shell draws what comes of it. Other text can't change, as a buffer that isn't
// 'modifiable'; cc on a command run before puts it at the prompt again.
//
// A change is read from the screen, so the keys after a change wait until the shell has drawn it (they would read the
// text it changes): they are kept, and typed again once it shows.

#define EDIT_MAX_CHARS 4096
#define EDIT_WAIT_MS 1000 // (the longest a change takes to show, a remote shell's included; then the keys go on)
#define EDIT_MAX_HELD 512 // (a long change in a program's text box takes a while: what is typed meanwhile is kept)

// a command line: its characters, each with its cell
typedef struct
{
    bool live; // typed at the shell's prompt now (else a command run before)
    s32 count;
    Point at[EDIT_MAX_CHARS]; // (a line break's: past its row's end)
    u32 cp[EDIT_MAX_CHARS];   // ('\n': a line break)
    s32 cursor;               // the shell's cursor: before this character
} EditLine;

// the command being changed (read again for each change), and what the shell should show when the last change is done
static EditLine normal_edit_line, normal_edit_expected;

// a command line as it was, which undo and redo put back
typedef struct
{
    char *text;
    s32 cursor;
} EditState;

// the command line's undo and redo, as Neovim's for a buffer: rextty's, as the shell's undo can't group a change's
// keys into one step (readline undoes a backspace at a time)
typedef struct
{
    Arena *arena; // the states: released when the command line is done (a command runs) or another pane's is changed
    u64 pane_gen;
    u32 commands_run;
    EditState *undo, *redo;
    s32 undo_count, undo_capacity, redo_count, redo_capacity;
} EditHistory;
static EditHistory normal_edit_history;

// a NORMAL command, as . runs it again
typedef struct
{
    s32 cmd, op, count;
    u32 ch;
    bool visual; // (a selection's change isn't done again)
} EditCommand;

typedef struct
{
    Key key;
    u8 raw[32];
    u64 raw_length;
    bool unmapped; // (fed with its built-in meaning)
} HeldKey;

static struct
{
    EditCommand now;  // the command running
    EditCommand last; // the last change (cmd -1: none)
    bool repeating;   // . runs it: what was typed after it is typed again
    // a change that went to TERMINAL mode (c, i...): what is typed there is taken when NORMAL mode comes back
    bool typing;
    u64 typing_gen;
    s32 before, after; // the characters around what is typed
    char typed[512];
    // a change sent, not drawn yet: the keys after it wait in held
    bool waiting, drawn, expect_known; // (expect_known: normal_edit_expected is what it draws)
    bool then_terminal;                // (c, i...: TERMINAL mode once it is drawn)
    u64 waiting_gen;
    f64 waiting_until;
    HeldKey held[EDIT_MAX_HELD];
    s32 held_count;
} normal_edit = {.last = {.cmd = -1}};

// a row of NORMAL mode's text holds a command: a prompt's row, or one with characters typed at a prompt
static bool normal_edit_row_has_command(s32 y)
{
    if (!normal_load_row(y))
    {
        return false;
    }
    if (normal_row_text.sem != GHOSTTY_ROW_SEMANTIC_NONE)
    {
        return true;
    }
    for (s32 x = 0; x < MIN(normal_width, MAX_ROW_CELLS); x++)
    {
        if (normal_row_text.input[x])
        {
            return true;
        }
    }
    return false;
}

// a row that begins with a prompt (primary: the first line's, PS1; else a continuation's, PS2, too)
static bool normal_edit_row_begins_prompt(s32 y, bool primary)
{
    return normal_load_row(y) && normal_row_text.starts_prompt &&
           (primary ? normal_row_text.sem == GHOSTTY_ROW_SEMANTIC_PROMPT
                    : normal_row_text.sem != GHOSTTY_ROW_SEMANTIC_NONE);
}

// The command on row y (false if the row has none, or has a line the shell took already): its characters, and
// whether it is the one at the prompt now, with the shell's cursor in it.
static bool normal_edit_find(s32 y, EditLine *line)
{
    line->count = line->cursor = 0;
    line->live = false;
    if (!normal_edit_row_has_command(y))
    {
        return false;
    }
    s32 first = y, last = y;
    while (first > 0 && !normal_edit_row_begins_prompt(first, true) && normal_edit_row_has_command(first - 1))
    {
        first--;
    }
    while (last + 1 < normal_rows && last - first < 200 && normal_edit_row_has_command(last + 1) &&
           !normal_edit_row_begins_prompt(last + 1, true))
    {
        last++;
    }
    Point shell = normal_program_cursor();
    line->live = normal_pane->at_prompt && shell.y >= first && shell.y <= last + 1;
    if (line->live)
    { // (the lines before a continuation prompt's went to the shell already: only the last is being typed)
        for (s32 row = MIN(shell.y, last); row > first; row--)
        {
            if (normal_edit_row_begins_prompt(row, false))
            {
                first = row;
                break;
            }
        }
        if (y < first)
        {
            line->live = false;
            return false;
        }
    }
    bool clusters = false;
    s32 breaks = 0; // (line breaks waiting for the characters after them)
    for (s32 row = first; row <= last && normal_load_row(row); row++)
    {
        for (s32 x = 0; x < MIN(normal_width, MAX_ROW_CELLS) && line->count < EDIT_MAX_CHARS - 1; x++)
        {
            if (!normal_row_text.input[x] || !normal_row_text.cp[x] || normal_row_text.tail[x])
            {
                continue;
            }
            for (; breaks > 0 && line->count < EDIT_MAX_CHARS - 1; breaks--)
            {
                line->at[line->count] = (Point){normal_width, row - breaks};
                line->cp[line->count++] = '\n';
            }
            line->at[line->count] = (Point){x, row};
            line->cp[line->count++] = normal_row_text.cp[x];
            u32 cluster[64];
            u64 count = 0;
            GhosttyGridRef ref;
            if (normal_row_text.more[x] && (!normal_grid_ref(x, row, &ref) ||
                                            ghostty_grid_ref_graphemes(&ref, cluster, array_count(cluster), &count)))
            { // (longer than any real one: the places of what follows wouldn't be known)
                line->live = false;
                return false;
            }
            clusters |= count > 1;
            for (u64 i = 1; i < count && line->count < EDIT_MAX_CHARS - 1; i++)
            { // (the shell counts each: an accent of its own, the parts of a joined emoji)
                line->at[line->count] = (Point){x, row};
                line->cp[line->count++] = cluster[i];
            }
        }
        if (line->count && !normal_row_text.wrap)
        {
            breaks++; // (a row that ends without wrapping: a line break, if more is typed after it)
        }
    }
    if (line->count >= EDIT_MAX_CHARS - 1 || (line->live && clusters && !normal_pane->shell_edits))
    { // (not all of it was read, or an arrow key's steps in it aren't known: a change would be made in the wrong place)
        line->live = false;
        return false;
    }
    if (line->live && normal_pane->line_known)
    { // (zsh says how long the command is: what is drawn after it isn't part of it, an autosuggestion or the space
      // that erased a character; bash erases with the terminal's own sequences)
        line->count = MIN(line->count, normal_pane->line_chars);
    }
    if (line->live)
    {
        while (line->cursor < line->count && normal_point_compare(line->at[line->cursor], shell) < 0)
        {
            line->cursor++;
        }
    }
    return true;
}

// the command at the shell's prompt now (false: the shell isn't at its prompt)
static bool normal_edit_find_live(EditLine *line)
{
    return normal_pane->at_prompt && normal_edit_find(normal_program_cursor().y, line) && line->live;
}

// the first character at or after cell p
static s32 normal_edit_index(const EditLine *line, Point p)
{
    s32 i = 0;
    while (i < line->count && normal_point_compare(line->at[i], p) < 0)
    {
        i++;
    }
    return i;
}

// one past the last character at or before cell p
static s32 normal_edit_index_after(const EditLine *line, Point p)
{
    s32 i = line->count;
    while (i > 0 && normal_point_compare(line->at[i - 1], p) > 0)
    {
        i--;
    }
    return i;
}

// the character count cells after i (before it: a negative count), start and end at most (a cell can hold several: an
// accent of its own, the parts of a joined emoji)
static s32 normal_edit_step(const EditLine *line, s32 i, s32 count, s32 start, s32 end)
{
    for (; count > 0 && i < end; count--)
    {
        i++;
        while (i < end && !normal_point_compare(line->at[i], line->at[i - 1]))
        {
            i++;
        }
    }
    for (; count < 0 && i > start; count++)
    {
        i--;
        while (i > start && !normal_point_compare(line->at[i], line->at[i - 1]))
        {
            i--;
        }
    }
    return i;
}

// the start and the end (its line break, or the end) of the line of the command that character i is on
static s32 normal_edit_line_start(const EditLine *line, s32 i)
{
    while (i > 0 && line->cp[i - 1] != '\n')
    {
        i--;
    }
    return i;
}

static s32 normal_edit_line_end(const EditLine *line, s32 i)
{
    while (i < line->count && line->cp[i] != '\n')
    {
        i++;
    }
    return i;
}

// characters from..to (to: one past) as UTF-8, into out; its size
static u64 normal_edit_text(const EditLine *line, s32 from, s32 to, char *out, u64 size)
{
    u64 used = 0;
    for (s32 i = from; i < to && used + 5 < size; i++)
    {
        used += (u64)utf8_encode(line->cp[i], out + used);
    }
    out[used] = 0;
    return used;
}

// ---------------------------------------------------------------------------
// a change: made to the line here first, then sent to the shell as one (normal_edit_send)

// the line as the change found it: normal_edit_send sends what differs from it
static struct
{
    u32 cp[EDIT_MAX_CHARS];
    s32 count, cursor;
} normal_edit_before;

static void normal_edit_start(const EditLine *line)
{
    memcpy(normal_edit_before.cp, line->cp, sizeof line->cp[0] * (u64)line->count);
    normal_edit_before.count = line->count, normal_edit_before.cursor = line->cursor;
}

// (the cells of the line are those read before the change: its characters and cursor are what it makes)
static void normal_edit_delete(EditLine *line, s32 from, s32 to)
{
    if (to <= from)
    {
        return;
    }
    memmove(line->cp + from, line->cp + to, sizeof line->cp[0] * (u64)(line->count - to));
    line->count -= to - from;
    line->cursor = from;
}

// text typed at the cursor (control characters but line breaks and tabs left out: only text goes in a command)
static void normal_edit_type(EditLine *line, const char *text, u64 size)
{
    for (u64 i = 0; i < size && line->count < EDIT_MAX_CHARS - 1;)
    {
        s32 length = 1, cp = utf8_decode((const u8 *)text + i, size - i, &length);
        i += (u64)MAX(length, 1);
        if (cp < 0 || (cp < ' ' && cp != '\n' && cp != '\t') || (cp >= 0x7f && cp < 0xa0))
        {
            continue;
        }
        memmove(line->cp + line->cursor + 1, line->cp + line->cursor,
                sizeof line->cp[0] * (u64)(line->count - line->cursor));
        line->cp[line->cursor++] = (u32)cp;
        line->count++;
    }
}

// The change, to the shell: the characters that differ from the line as it was. In one step where the shell takes
// rextty's changes (its prompt says so: rextty's shell integration), so it draws the line once; else as keys (arrows
// to them, backspaces, the new text, arrows to the cursor). False if nothing changed.
static bool normal_edit_send(const EditLine *line)
{
    const u32 *was = normal_edit_before.cp, *now = line->cp;
    s32 was_count = normal_edit_before.count, now_count = line->count, same_start = 0, same_end = 0;
    while (same_start < was_count && same_start < now_count && was[same_start] == now[same_start])
    {
        same_start++;
    }
    while (same_end < was_count - same_start && same_end < now_count - same_start &&
           was[was_count - 1 - same_end] == now[now_count - 1 - same_end])
    {
        same_end++;
    }
    s32 from = same_start, to = was_count - same_end, new_end = now_count - same_end;
    if (from == to && from == new_end && line->cursor == normal_edit_before.cursor)
    {
        return false;
    }
    static char text[EDIT_MAX_CHARS * 4 + 64];
    bool has_break = false;
    for (s32 i = from; i < new_end; i++)
    {
        has_break |= now[i] == '\n';
    }
    // (any output can say that the shell takes changes: a shell that doesn't would run a line at each line break, so
    // text with one is always pasted)
    if (normal_pane->shell_edits && !has_break)
    { // ESC [ 7701 ~ FROM;TO;CURSOR;COUNT; and the COUNT characters (rextty's shell integration reads it)
        s32 head = snprintf(text, 64, "\x1b[7701~%d;%d;%d;%d;", from, to, line->cursor, new_end - from);
        u64 size = (u64)head + normal_edit_text(line, from, new_end, text + head, sizeof text - (u64)head);
        pane_input_send_to(normal_pane, text, size);
        return true;
    }
    if (to != normal_edit_before.cursor)
    {
        pane_input_send_key(normal_pane, (Key){.cp = to > normal_edit_before.cursor ? KEY_RIGHT : KEY_LEFT},
                            abs(to - normal_edit_before.cursor));
    }
    if (to > from)
    {
        pane_input_send_key(normal_pane, (Key){.cp = KEY_BACKSPACE}, to - from);
    }
    u64 size = normal_edit_text(line, from, new_end, text, sizeof text);
    if (size)
    {
        pane_input_type(normal_pane, text, size);
    }
    if (line->cursor != new_end)
    {
        pane_input_send_key(normal_pane, (Key){.cp = line->cursor > new_end ? KEY_RIGHT : KEY_LEFT},
                            abs(line->cursor - new_end));
    }
    return true;
}

// The change is made: sent, NORMAL mode's cursor goes where the shell's goes, and the keys after wait till the shell
// has drawn it (what the line is now). False if nothing changed (nothing to wait for).
static bool normal_edit_done(const EditLine *line)
{
    if (!normal_edit_send(line))
    {
        return false;
    }
    normal_edit.waiting = true, normal_edit.drawn = false, normal_edit.expect_known = true;
    normal_edit_expected = *line;
    normal_edit.waiting_gen = normal_pane->gen;
    normal_edit.waiting_until = time_now_ms() + EDIT_WAIT_MS;
    normal_state.follow = true;
    normal_state.follow_output = false;
    app.bar_dirty = true;
    return true;
}

// the change made, TERMINAL mode once the shell has drawn it (so its cursor isn't seen where it was first)
static void normal_edit_done_then_terminal(const EditLine *line)
{
    if (normal_edit_done(line))
    {
        normal_edit.then_terminal = true;
    }
    else
    {
        mode_set(MODE_TERMINAL);
    }
}

// the command line's history goes
static void normal_edit_free(void)
{
    if (normal_edit_history.arena)
    {
        arena_release(normal_edit_history.arena);
    }
    normal_edit_history = (EditHistory){0};
}

// the history of the command line being changed (another one's goes)
static void normal_edit_history_check(void)
{
    if (normal_edit_history.arena && normal_edit_history.pane_gen == normal_pane->gen &&
        normal_edit_history.commands_run == normal_pane->commands_run)
    {
        return;
    }
    normal_edit_free();
    normal_edit_history.arena = arena_create(64 << 10);
    normal_edit_history.pane_gen = normal_pane->gen;
    normal_edit_history.commands_run = normal_pane->commands_run;
}

// the command line now, with NORMAL mode's cursor (where undo puts it back, as Neovim's goes to the change)
static EditState normal_edit_state_of(const EditLine *line)
{
    static char text[EDIT_MAX_CHARS * 4 + 1];
    u64 size = normal_edit_text(line, 0, line->count, text, sizeof text);
    s32 cursor = MIN(normal_edit_index(line, normal_state.cur), line->count);
    return (EditState){arena_push_text(normal_edit_history.arena, text, size), cursor};
}

static void normal_edit_refuse(void)
{
    notify(true, "can't change this text: only the command typed at the shell's prompt");
}

// a change of the command line begins: the line as it was, for undo, and the command running, the last change (.
// does it again)
static void normal_edit_record(const EditLine *line)
{
    normal_edit_start(line);
    normal_edit_history_check();
    *arena_array_push(normal_edit_history.arena, normal_edit_history.undo, normal_edit_history.undo_count,
                      normal_edit_history.undo_capacity) = normal_edit_state_of(line);
    normal_edit_history.redo_count = 0;
    if (!normal_edit.repeating && !normal_edit.now.visual)
    {
        normal_edit.last = normal_edit.now;
        normal_edit.typing = false;
        normal_edit.typed[0] = 0;
    }
}

// what d, c, x... delete: kept for p, in rextty only (the clipboard keeps what was yanked)
static void normal_edit_keep(const EditLine *line, s32 from, s32 to, bool lines)
{
    if (to <= from)
    {
        return;
    }
    static char text[EDIT_MAX_CHARS * 4 + 1];
    u64 size = normal_edit_text(line, from, to, text, sizeof text);
    buffer_clear(&normal_state.register_text);
    buffer_append(&normal_state.register_text, text, size);
    normal_state.register_lines = lines;
}

// TERMINAL mode with the shell's cursor before character at (c, s, i, a...); when . does it again, what was typed
static void normal_edit_insert(EditLine *line, s32 at)
{
    line->cursor = at;
    if (normal_edit.repeating)
    {
        normal_edit_type(line, normal_edit.typed, strlen(normal_edit.typed));
        normal_edit_done(line);
        return;
    }
    if (!normal_edit.now.visual)
    {
        normal_edit.typing = true;
        normal_edit.typing_gen = normal_pane->gen;
        normal_edit.before = at, normal_edit.after = line->count - at;
    }
    normal_edit_done_then_terminal(line);
}

// an insert that changed nothing (i, then <Esc>) is no step to undo, as in Neovim
static void normal_edit_drop_unchanged(const EditLine *line)
{
    if (!normal_edit_history.undo_count || normal_edit_history.pane_gen != normal_pane->gen ||
        normal_edit_history.commands_run != normal_pane->commands_run)
    {
        return;
    }
    static char text[EDIT_MAX_CHARS * 4 + 1];
    normal_edit_text(line, 0, line->count, text, sizeof text);
    if (!strcmp(text, normal_edit_history.undo[normal_edit_history.undo_count - 1].text))
    {
        normal_edit_history.undo_count--;
    }
}

// NORMAL mode is back on a pane: what was typed after a change is taken, for .; and its cursor goes on the
// character before the shell's (back_one, as Neovim's when insert mode ends), or on the last when the shell's is after
// it
static void normal_edit_entered(bool back_one)
{
    if (normal_walk_has_text_box())
    {
        normal_edit.typing = false;
        normal_box_entered();
        return;
    }
    EditLine *line = &normal_edit_line;
    if (!normal_edit_find_live(line))
    {
        normal_edit.typing = false;
        return;
    }
    if (normal_edit.typing && normal_pane->gen == normal_edit.typing_gen)
    {
        s32 end = line->count - normal_edit.after;
        normal_edit.typed[0] = 0;
        if (end >= normal_edit.before)
        {
            normal_edit_text(line, normal_edit.before, end, normal_edit.typed, sizeof normal_edit.typed);
        }
        normal_edit_drop_unchanged(line);
    }
    normal_edit.typing = false;
    s32 on = back_one || line->cursor >= line->count ? line->cursor - 1 : -1;
    if (on >= 0 && line->cp[on] != '\n')
    {
        normal_state.cur = line->at[on];
        normal_state.want_x = normal_state.cur.x;
        normal_state.follow = false;
    }
}

// a character in another case: swapped, lower or upper (in any script: the C.UTF-8 locale's rules)
static u32 normal_edit_case(s32 op, u32 cp)
{
    static locale_t utf8;
    if (!utf8)
    {
        utf8 = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
    }
    wint_t c = (wint_t)cp;
    bool upper = utf8 ? iswupper_l(c, utf8) : iswupper(c);
    bool to_upper = op == OP_UPPER || (op == OP_SWAP_CASE && !upper);
    if (utf8)
    {
        return (u32)(to_upper ? towupper_l(c, utf8) : towlower_l(c, utf8));
    }
    return (u32)(to_upper ? towupper(c) : towlower(c));
}

// an operator on characters from..to of the command at the prompt (to: one past; lines: whole lines of it)
static void normal_edit_apply(EditLine *line, s32 op, s32 from, s32 to, bool lines)
{
    normal_edit_record(line);
    switch (op)
    {
        case OP_DELETE:
            normal_edit_keep(line, from, to, lines);
            normal_edit_delete(line, from, to);
            break;
        case OP_CHANGE:
            normal_edit_keep(line, from, to, lines);
            normal_edit_delete(line, from, to);
            normal_edit_insert(line, from);
            return;
        case OP_SWAP_CASE:
        case OP_LOWER:
        case OP_UPPER:
            for (s32 i = from; i < to; i++)
            {
                line->cp[i] = normal_edit_case(op, line->cp[i]);
            }
            line->cursor = from; // (on the first, as Neovim's)
            break;
        case OP_NONE:
        case OP_YANK:
            return;
    }
    normal_edit_done(line);
}

// Lines for a shell on another machine, which isn't known: one without bracketed paste runs each at once, and what is
// printed there can say that it has it. Asked first.
#define NORMAL_LINES_QUESTION "put these lines at the other machine's prompt? an old shell runs them at once (y/n) "

static bool normal_edit_lines_may_run(const char *text, u64 size)
{
    static const char *const elsewhere[] = {"ssh", "mosh-client"};
    return memchr(text, '\n', size) && pane_takes_paste(normal_pane) &&
           normal_walk_program_is(normal_pane, elsewhere, array_count(elsewhere));
}

// p or P of lines, asked about
typedef struct
{
    u64 pane_gen;
    s32 cmd, count;
} EditPut;
static bool normal_edit_put_confirmed;

static void normal_edit_put_on_confirm(void *context, s32 index, const char *text, const char *key)
{
    const EditPut *put = context;
    if (text && (text[0] == 'y' || text[0] == 'Y') && normal_begin() && normal_pane->gen == put->pane_gen)
    {
        normal_edit_put_confirmed = true;
        normal_run(put->cmd, put->count, 0);
        normal_edit_put_confirmed = false;
    }
}

// p or P of text that could run elsewhere: true if it is asked about first (yes: the same command again)
static bool normal_edit_asks_lines(s32 cmd, s32 count, const char *text, u64 size)
{
    if (normal_edit_put_confirmed || !normal_edit_lines_may_run(text, size))
    {
        return false;
    }
    EditPut put = {normal_pane->gen, cmd, count};
    prompt_open(NORMAL_LINES_QUESTION, NULL, true, normal_edit_put_on_confirm, &put, sizeof put);
    return true;
}

// cc on a command run before: it takes the place of the one at the prompt, to be changed and run again
static char normal_edit_recalled[EDIT_MAX_CHARS * 4 + 1];

static void normal_edit_recall_put(void)
{
    EditLine *line = &normal_edit_line;
    if (!normal_edit_find_live(line))
    {
        notify(true, "the shell isn't at its prompt: nothing to put the command in");
        return;
    }
    normal_edit_record(line);
    normal_edit_delete(line, 0, line->count);
    normal_edit_type(line, normal_edit_recalled, strlen(normal_edit_recalled));
    if (normal_edit.repeating)
    {
        normal_edit_done(line);
        return;
    }
    normal_edit.typing = false; // (. puts the same command again)
    normal_edit_done_then_terminal(line);
}

static void normal_edit_recall_on_confirm(void *context, s32 index, const char *text, const char *key)
{
    const u64 *gen = context;
    if (text && (text[0] == 'y' || text[0] == 'Y') && normal_begin() && normal_pane->gen == *gen)
    {
        normal_edit_recall_put();
    }
}

static void normal_edit_recall(const EditLine *old)
{
    normal_edit_text(old, 0, old->count, normal_edit_recalled, sizeof normal_edit_recalled);
    if (normal_edit_lines_may_run(normal_edit_recalled, strlen(normal_edit_recalled)))
    {
        prompt_open(NORMAL_LINES_QUESTION, NULL, true, normal_edit_recall_on_confirm, &normal_pane->gen,
                    sizeof normal_pane->gen);
        return;
    }
    normal_edit_recall_put();
}

// u and <C-r>: the command line as it was count changes before (or after), its cursor where it was
static void normal_edit_undo(EditLine *line, s32 count, bool redo)
{
    normal_edit_history_check();
    EditState **from = redo ? &normal_edit_history.redo : &normal_edit_history.undo,
              **to = redo ? &normal_edit_history.undo : &normal_edit_history.redo;
    s32 *from_count = redo ? &normal_edit_history.redo_count : &normal_edit_history.undo_count,
        *to_count = redo ? &normal_edit_history.undo_count : &normal_edit_history.redo_count,
        *to_capacity = redo ? &normal_edit_history.undo_capacity : &normal_edit_history.redo_capacity;
    if (!*from_count)
    {
        notify(false, redo ? "already at the newest change" : "already at the oldest change");
        return;
    }
    normal_edit_start(line);
    EditState state = normal_edit_state_of(line);
    for (s32 i = 0; i < count && *from_count; i++)
    {
        *arena_array_push(normal_edit_history.arena, *to, *to_count, *to_capacity) = state;
        state = (*from)[--*from_count];
    }
    normal_edit_delete(line, 0, line->count);
    normal_edit_type(line, state.text, strlen(state.text));
    line->cursor = MIN(state.cursor, line->count);
    normal_edit_done(line);
}

// An operator other than y on cells a..b (in order, b included): characters, lines, or a block (on one row).
static void normal_edit_range(s32 op, Point a, Point b, s32 mode)
{
    if (normal_walk_has_text_box())
    {
        normal_box_range(op, a, b, mode);
        return;
    }
    EditLine *line = &normal_edit_line;
    if (!normal_edit_find(a.y, line))
    {
        normal_edit_refuse();
        return;
    }
    if (!line->live)
    {
        if (op == OP_CHANGE && mode == V_LINE)
        {
            normal_edit_recall(line);
        }
        else
        {
            normal_edit_refuse();
        }
        return;
    }
    if (mode == V_BLOCK)
    {
        if (a.y != b.y)
        {
            notify(true, "a block changes one row of the command");
            return;
        }
        s32 left = MIN(a.x, b.x), right = MAX(a.x, b.x);
        a.x = left, b.x = right;
    }
    Point input = line->count ? line->at[0] : normal_program_cursor(); // (where the command starts)
    if (mode != V_LINE && normal_point_compare(b, input) < 0)
    {
        normal_edit_refuse(); // (the prompt's own text: ciw on its words)
        return;
    }
    s32 from = normal_edit_index(line, a), to = normal_edit_index_after(line, b);
    if (mode == V_LINE)
    { // whole lines of the command (a line break's cell is past its row's end)
        from = normal_edit_line_start(line, normal_edit_index(line, (Point){0, a.y}));
        to = normal_edit_index_after(line, (Point){normal_width + 1, b.y});
        to = normal_edit_line_end(line, to > from && line->cp[to - 1] == '\n' ? to - 1 : to);
        if (op == OP_DELETE && to < line->count)
        {
            to++; // (and the line break after them)
        }
        else if (op == OP_DELETE && from > 0)
        {
            from--; // (or the one before)
        }
    }
    normal_edit_apply(line, op, from, MAX(to, from), mode == V_LINE);
}

// the selection's d, c, ~, u, U: on the command at the prompt; the selection ends
static void normal_edit_selection(s32 op)
{
    Point a = normal_state.anchor, b = normal_state.cur;
    if (normal_point_compare(a, b) > 0)
    {
        a = normal_state.cur, b = normal_state.anchor;
    }
    s32 mode = normal_state.vmode;
    normal_visual_marks();
    normal_state.vmode = V_NONE;
    normal_update_selection();
    normal_edit_range(op, a, b, mode);
}

// An editor's or NeoMutt's own cursor goes where NORMAL mode's was moved: Neovim is asked to put it there, another that
// reads the mouse gets a click. Only an editor: in other programs a click can open or choose something. NeoMutt has a
// message for it, ESC [ 7701 ~ ROW;COLUMN; from 1, in the version that reports its status: another would take it for
// keys.
static void normal_edit_place_program(void)
{
    Point at = normal_state.cur, program = normal_program_cursor();
    u16 rows = 0;
    ghostty_terminal_get(normal_term, GHOSTTY_TERMINAL_DATA_ROWS, &rows);
    s32 row = at.y - (normal_rows - rows);
    if (!normal_point_compare(at, normal_state.entered) || !normal_point_compare(at, program) || row < 0 ||
        view_off + view_len < (u64)normal_rows)
    {
        return;
    }
    static const char *const neomutt[] = {"neomutt"};
    if (normal_walk_program_is(normal_pane, neomutt, 1) && activity_reports_as(normal_pane->buffer_id, neomutt[0]))
    {
        char place[40];
        s32 size = snprintf(place, sizeof place, "\x1b[7701~%d;%d;", row + 1, at.x + 1);
        pane_input_send_to(normal_pane, place, (u64)size);
        return;
    }
    if (!normal_walk_is_editor(normal_pane))
    {
        return;
    }
    static const char *const nvim[] = {"nvim"};
    if ((normal_walk_program_is(normal_pane, nvim, 1) && nvim_place_cursor(at.x, row)) ||
        !pane_wants_mouse(normal_pane))
    {
        return;
    }
    mouse_send(normal_pane, 0, false, at.x, row);
    mouse_send(normal_pane, 0, true, at.x, row);
}

// x X s S C D r ~ p P u, and i a I A: on the command at the prompt, where NORMAL mode's cursor is (I and A: from
// anywhere; i and a elsewhere: TERMINAL mode, as it was)
static void normal_edit_command(s32 cmd, s32 count, u32 ch)
{
    if (normal_walk_has_text_box())
    {
        normal_box_command(cmd, count, ch);
        return;
    }
    s32 n = MAX(count, 1);
    EditLine *line = &normal_edit_line;
    bool found = normal_edit_find(normal_state.cur.y, line), here = found && line->live;
    if (cmd == A_INSERT || cmd == A_APPEND || cmd == A_INSERT_START || cmd == A_APPEND_END)
    {
        if (cmd == A_INSERT_START || cmd == A_APPEND_END)
        {
            here = normal_edit_find_live(line);
        }
        if (!here)
        {
            if (!normal_edit.repeating)
            {
                if (cmd == A_INSERT || cmd == A_APPEND)
                {
                    normal_edit_place_program();
                }
                mode_set(MODE_TERMINAL);
            }
            return;
        }
        s32 at = normal_edit_index(line, normal_state.cur);
        bool on_character = at < line->count && !normal_point_compare(line->at[at], normal_state.cur);
        at = cmd == A_INSERT_START             ? 0
             : cmd == A_APPEND_END             ? line->count
             : cmd == A_APPEND && on_character ? normal_edit_step(line, at, 1, 0, line->count)
                                               : at;
        normal_edit_record(line);
        normal_edit_insert(line, at);
        return;
    }
    if (cmd == A_UNDO || cmd == A_REDO)
    {
        if (!normal_edit_find_live(line))
        {
            normal_edit_refuse();
            return;
        }
        normal_edit_undo(line, n, cmd == A_REDO);
        return;
    }
    if (!here)
    {
        if (found && cmd == A_SUBSTITUTE_LINE)
        {
            normal_edit_recall(line); // (S is cc)
        }
        else
        {
            normal_edit_refuse();
        }
        return;
    }
    s32 i = normal_edit_index(line, normal_state.cur), start = normal_edit_line_start(line, i),
        end = normal_edit_line_end(line, i);
    if (cmd != A_PUT_AFTER && cmd != A_PUT_BEFORE && line->count &&
        normal_point_compare(normal_state.cur, line->at[0]) < 0)
    {
        normal_edit_refuse(); // (on the prompt's own text)
        return;
    }
    bool on_character = i < line->count && !normal_point_compare(line->at[i], normal_state.cur);
    if (!on_character && (cmd == A_DELETE_CHAR || cmd == A_SUBSTITUTE || cmd == A_SWAP_CASE_CHAR))
    {
        return; // (after the command's end: nothing there, as on an empty line in Neovim)
    }
    s32 after = normal_edit_step(line, i, n, start, end);
    switch (cmd)
    {
        case A_DELETE_CHAR:
            normal_edit_apply(line, OP_DELETE, i, after, false);
            break;
        case A_DELETE_BEFORE:
            normal_edit_apply(line, OP_DELETE, normal_edit_step(line, i, -n, start, end), i, false);
            break;
        case A_SUBSTITUTE:
            normal_edit_apply(line, OP_CHANGE, i, after, false);
            break;
        case A_SUBSTITUTE_LINE:
            normal_edit_apply(line, OP_CHANGE, start, end, true);
            break;
        case A_CHANGE_TO_END:
            normal_edit_apply(line, OP_CHANGE, i, end, false);
            break;
        case A_DELETE_TO_END:
            normal_edit_apply(line, OP_DELETE, i, end, false);
            break;
        case A_SWAP_CASE_CHAR:
            normal_edit_record(line);
            for (s32 k = i; k < after; k++)
            {
                line->cp[k] = normal_edit_case(OP_SWAP_CASE, line->cp[k]);
            }
            line->cursor = after; // (the cursor goes on, as Neovim's)
            normal_edit_done(line);
            break;
        case A_REPLACE_CHAR: {
            if (!on_character || normal_edit_step(line, i, n - 1, start, end) >= end)
            {
                return; // (fewer characters than the count: nothing, as in Neovim)
            }
            normal_edit_record(line);
            normal_edit_delete(line, i + n, MAX(after, i + n)); // (cells of several characters)
            for (s32 k = i; k < i + n; k++)
            {
                line->cp[k] = ch;
            }
            line->cursor = i + n - 1;
            normal_edit_done(line);
            break;
        }
        case A_PUT_AFTER:
        case A_PUT_BEFORE: {
            const Buffer *text = &normal_state.register_text;
            u64 size = text->len;
            while (size && (text->p[size - 1] == '\n' || text->p[size - 1] == '\r'))
            {
                size--; // (no line break after it: in a command line that would run it)
            }
            if (!size)
            {
                notify(false, "nothing yanked or deleted yet");
                return;
            }
            if (size * (u64)n >= (u64)(EDIT_MAX_CHARS - 1 - line->count))
            {
                notify(true, "too long to put in a command line (at most %d characters)", EDIT_MAX_CHARS);
                return;
            }
            if (normal_edit_asks_lines(cmd, n, (const char *)text->p, size))
            {
                return;
            }
            normal_edit_record(line);
            line->cursor = cmd == A_PUT_AFTER && on_character ? normal_edit_step(line, i, 1, start, end) : i;
            for (s32 k = 0; k < n; k++)
            {
                normal_edit_type(line, (const char *)text->p, size);
            }
            line->cursor--; // (on its last character, as Neovim's)
            normal_edit_done(line);
            break;
        }
        default:
            break;
    }
}

// . : the last change again, here (a count: in place of its count)
static void normal_edit_repeat(s32 count)
{
    EditCommand change = normal_edit.last;
    if (change.cmd < 0)
    {
        notify(false, "no change to repeat yet");
        return;
    }
    if (normal_edit_lines_may_run(normal_edit.typed, strlen(normal_edit.typed)))
    {
        notify(true, "not repeated: it has several lines, and the other machine could run them");
        return;
    }
    normal_edit.repeating = true;
    normal_state.op = change.op;
    normal_run(change.cmd, count ? count : change.count, change.ch);
    normal_state.op = OP_NONE;
    normal_edit.repeating = false;
}

// a NORMAL command starts: what it is, for .
static void normal_edit_begin(s32 cmd, s32 count, u32 ch)
{
    normal_edit.now = (EditCommand){cmd, normal_state.op, count, ch, normal_state.vmode != V_NONE};
}

// ---------------------------------------------------------------------------
// waiting for the shell to draw a change

// A change is waited for, and NORMAL mode is still in its pane. If it isn't (another pane was clicked), the rest of the
// change and the keys kept for that pane are dropped: here they would go to this one.
static bool normal_edit_is_waiting(void)
{
    if (normal_edit.waiting && !(normal_begin() && normal_pane->gen == normal_edit.waiting_gen))
    {
        normal_walk_stop();
        normal_edit.waiting = normal_edit.then_terminal = false;
        normal_edit.held_count = 0;
    }
    return normal_edit.waiting;
}

// a key for NORMAL mode while a change isn't drawn: kept, to be typed again after (false: it goes on now)
static bool normal_edit_holds_key(Key key, const u8 *raw, u64 raw_length)
{
    if (!normal_edit_is_waiting())
    {
        return false;
    }
    if (key.cp == KEY_ESC && !key.mods && normal_walk_is_on())
    { // (a program that answers slowly: enough of it)
        normal_walk_stop();
        normal_edit.waiting = normal_edit.then_terminal = false;
        normal_edit.held_count = 0;
        app.bar_dirty = true;
        return true;
    }
    if (normal_edit.held_count < EDIT_MAX_HELD && raw_length <= sizeof normal_edit.held[0].raw)
    {
        HeldKey *held = &normal_edit.held[normal_edit.held_count++];
        held->key = key, held->raw_length = raw_length;
        held->unmapped = keymap_is_unmapped();
        memcpy(held->raw, raw, raw_length);
    }
    return true;
}

// The pane NORMAL mode is on drew something: the change, if it shows now. Whether a change is being drawn (NORMAL
// mode's cursor follows the shell's).
static bool normal_edit_on_output(void)
{
    if (!normal_edit.waiting || normal_pane->gen != normal_edit.waiting_gen)
    {
        return false;
    }
    if (normal_edit.drawn)
    {
        return true;
    }
    if (normal_walk_is_on())
    {
        normal_edit.drawn = !normal_box_step();
        return false; // (NORMAL mode's cursor stays while the program's goes to it)
    }
    EditLine *line = &normal_edit_line;
    normal_edit.drawn = !normal_edit.expect_known ||
                        (normal_edit_find_live(line) && line->count == normal_edit_expected.count &&
                         line->cursor == normal_edit_expected.cursor &&
                         !memcmp(line->cp, normal_edit_expected.cp, sizeof line->cp[0] * (u64)line->count));
    return true;
}

// From app_tick: a change drawn (or not in time) lets the keys kept go on. When it is due again (0: nothing waits).
static f64 normal_edit_tick(void)
{
    if (!normal_edit_is_waiting())
    {
        return 0;
    }
    if (normal_walk_is_on())
    {
        if (normal_box_step())
        {
            return normal_walk_due();
        }
        normal_walk_stop();
        normal_edit.drawn = true;
    }
    if (!normal_edit.drawn && time_now_ms() < normal_edit.waiting_until)
    {
        return normal_edit.waiting_until;
    }
    bool late = !normal_edit.drawn, to_terminal = normal_edit.then_terminal;
    normal_edit.waiting = normal_edit.then_terminal = false;
    if (to_terminal && normal_state.on && normal_state.gen == normal_edit.waiting_gen)
    {
        mode_set(MODE_TERMINAL); // (the keys kept are typed there)
    }
    else if (normal_state.on && normal_state.gen == normal_edit.waiting_gen && normal_begin())
    {
        if (!normal_box_place_cursor() && !normal_walk_has_text_box())
        {
            normal_cursor_to_program();
            normal_edit_entered(false); // (on the last character, not after it)
        }
        normal_moved();
        if (late && normal_edit.expect_known)
        {
            notify(true, "the shell's command line isn't what the change should have made (u undoes it)");
        }
    }
    HeldKey held[EDIT_MAX_HELD];
    s32 held_count = normal_edit.held_count;
    memcpy(held, normal_edit.held, sizeof held[0] * (u64)held_count);
    normal_edit.held_count = 0;
    for (s32 i = 0; i < held_count; i++)
    {
        bool before = keymap_set_unmapped(held[i].unmapped);
        app_key(held[i].key, held[i].raw, held[i].raw_length); // (a change among them holds the rest again)
        keymap_set_unmapped(before);
    }
    key_flush_forward();
    return !normal_edit.waiting ? 0 : normal_walk_is_on() ? normal_walk_due() : normal_edit.waiting_until;
}
