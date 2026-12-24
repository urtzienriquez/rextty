// NORMAL mode changing the text typed in a program's text box (Claude Code, opencode, Python's prompt...), as
// normal_edit.c changes a shell's command line: the same commands. Nothing says which cells are that text, so the
// program's cursor finds it (normal_walk.c): it goes to both ends of what is to change, and the arrows it took from
// one to the other are the characters there are. As many backspaces delete them, and the new text is typed. If the
// cursor can't get to an end, or the count doesn't come out, nothing is changed.
//
// It takes several looks at the screen, so a change is a list of steps (BoxStep), each waiting for the one before.
// Undo is rextty's own, of the changes made here: programs differ in theirs, and many have none.

#define BOX_MAX_TRIES 8     // (of counting the characters)
#define BOX_MAX_CHANGES 100 // (kept for undo)
#define BOX_MAX_TEXT 16384

typedef enum
{
    BOX_NOTHING,
    BOX_INSERT,       // i a I A: at the place to type at
    BOX_FIRST_ROW,    // lines: in the first one
    BOX_LINE_START,   // at its start
    BOX_LAST_ROW,     // in the last one
    BOX_LINE_END,     // at its end
    BOX_BREAK_AFTER,  // dd: past the line break after it
    BOX_START,        // at the start of what changes
    BOX_END,          // at its end
    BOX_COUNT,        // back at the start, by arrows that are counted
    BOX_COUNT_AGAIN,  // at the end, to count again
    BOX_BREAK_BEFORE, // dd on the last line: past the line break before it
    BOX_COUNTED,      // at the end, the count known
    BOX_PLACE,        // u <C-r> p: where the text goes
    BOX_CHANGED,      // changed
    BOX_RETURN,       // it can't be done: the cursor is back where it was
} BoxStep;

// a change, for undo and redo: the text before and after it, and the program's cursor after it with its row's text
// (the change can be undone while that row is as it was)
typedef struct
{
    char *before, *after;
    Point place;
    u32 row[WALK_ROW];
} BoxChange;

static struct
{
    Arena *arena; // the changes: released when another pane's text is changed
    u64 pane_gen;
    BoxChange *changes;
    s32 count, capacity;
    s32 done; // (the changes after these were undone)
} normal_box_history;

static struct
{
    BoxStep step;
    s32 op;            // OP_DELETE, OP_CHANGE, a case; OP_NONE: only text is put
    s32 cmd;           // the command, where it isn't an operator (A_PUT_AFTER...), or -1
    bool lines;        // whole lines
    bool break_before; // dd: with the line break before them, as there is none after
    bool to_end;       // C, D: to the line's end
    bool to_type;      // TERMINAL mode after it
    bool type_own;     // `text` goes in place of what is deleted
    s32 count;         // the characters to delete
    s32 tries;
    u32 ch;                  // r's
    s32 times;               // u <C-r>: how many are still to do after this one
    BoxChange *change;       // u <C-r>: the one
    char text[BOX_MAX_TEXT]; // the text to type
    char old[BOX_MAX_TEXT];  // the text deleted, read from the screen
    bool old_known;          // (as many characters as were counted)
    bool has_cursor;         // NORMAL mode's cursor goes to `cursor` when it is done
    Point cursor;
} normal_box;

// what is typed in TERMINAL mode after a change or an insert: taken when NORMAL mode comes back
static struct
{
    bool on, before_known;
    u64 pane_gen;
    s32 x;      // it starts in this column, after the row's cells before it (-1: normal_box_typed_from says)
    s32 near_x; // (a column in the text of the row)
    u32 row[WALK_ROW];
    char before[BOX_MAX_TEXT]; // the text deleted for it
} normal_box_typing;

static void normal_box_free(void)
{
    if (normal_box_history.arena)
    {
        arena_release(normal_box_history.arena);
    }
    memset(&normal_box_history, 0, sizeof normal_box_history);
    normal_box.change = NULL; // (it was one of them)
}

static void normal_box_refuse(void)
{
    notify(true, "can't change this text: only what is typed in the program");
}

static s32 normal_box_characters(const char *text)
{
    s32 count = 0;
    for (; *text; text++)
    {
        count += ((u8)*text & 0xc0) != 0x80;
    }
    return count;
}

// ---------------------------------------------------------------------------
// reading the text from the screen

// the background of a cell of a row, to see where a box ends (0: the terminal's)
static u32 normal_box_background(GhosttyGridRef *ref, s32 x)
{
    GhosttyCell cell;
    GhosttyCellContentTag tag = GHOSTTY_CELL_CONTENT_CODEPOINT;
    ref->x = (u16)x;
    if (ghostty_grid_ref_cell(ref, &cell) != GHOSTTY_SUCCESS)
    {
        return 0;
    }
    ghostty_cell_get(cell, GHOSTTY_CELL_DATA_CONTENT_TAG, &tag);
    if (tag == GHOSTTY_CELL_CONTENT_BG_COLOR_RGB)
    {
        GhosttyColorRgb color = {0};
        ghostty_cell_get(cell, GHOSTTY_CELL_DATA_COLOR_RGB, &color);
        return COLOR_RGB(color.r, color.g, color.b);
    }
    if (tag == GHOSTTY_CELL_CONTENT_BG_COLOR_PALETTE)
    {
        GhosttyColorPaletteIndex color = 0;
        ghostty_cell_get(cell, GHOSTTY_CELL_DATA_COLOR_PALETTE, &color);
        return COLOR_PALETTE(color);
    }
    GhosttyStyle style = {0};
    return ghostty_grid_ref_style(ref, &style) == GHOSTTY_SUCCESS ? screen_style_color(style.bg_color) : 0;
}

// the column after the box on row y: where its background ends, or the screen
static s32 normal_box_right(s32 y)
{
    GhosttyGridRef ref;
    s32 x = normal_walk_text_start(y);
    if (!normal_grid_ref(0, y, &ref))
    {
        return normal_width;
    }
    u32 background = normal_box_background(&ref, x);
    while (x < normal_width && normal_box_background(&ref, x) == background)
    {
        x++;
    }
    return x;
}

// What is between row y's text and the next row's: a line break, or a space where the program wrapped the line (the
// next word didn't fit), or nothing where it cut a word longer than a row.
static char normal_box_break(s32 y)
{
    if (!normal_load_row(y))
    {
        return '\n';
    }
    if (normal_row_text.wrap)
    {
        return 0;
    }
    s32 right = normal_box_right(y), start = normal_walk_text_start(y + 1);
    s32 end = normal_walk_text_end(y, normal_walk_text_start(y)), word = start;
    while (word < normal_width && !normal_is_blank(normal_codepoint_at((Point){word, y + 1})))
    {
        word++;
    }
    if (word == start)
    {
        return '\n'; // (an empty line)
    }
    return end + 1 + word - start > right - 3 ? ' ' : '\n'; // (3: the box's padding and the cursor's cell)
}

// the text in cells a..b (b: one past), lines joined as they were typed, into out; how many characters
static s32 normal_box_read(Point a, Point b, bool lines, char *out, u64 size)
{
    u64 used = 0;
    s32 count = 0;
    for (s32 y = a.y; y <= b.y; y++)
    {
        s32 from = y == a.y ? a.x : normal_walk_text_start(y);
        s32 to = y == b.y ? b.x : normal_walk_text_end(y, from);
        for (s32 x = from; x < MIN(to, MIN(normal_width, MAX_ROW_CELLS)) && normal_load_row(y) && used + 6 < size; x++)
        {
            if (!normal_row_text.tail[x])
            {
                u32 c = normal_row_text.cp[x];
                used += (u64)utf8_encode(c ? c : ' ', out + used);
                count++;
            }
        }
        bool last_break = lines && y + 1 == b.y && b.x <= normal_walk_text_start(b.y);
        char between = y == b.y ? 0 : last_break ? '\n' : normal_box_break(y);
        if (between && used + 6 < size)
        {
            out[used++] = between, count++;
        }
    }
    out[used] = 0;
    return count;
}

// The cells a..b are plain text on one row, after other text there (so a is surely in the text): their characters
// needn't be counted.
static bool normal_box_is_plain(Point a, Point b)
{
    if (!normal_walk_is_exact(a, b))
    {
        return false;
    }
    for (s32 x = 0; x < MIN(a.x, MAX_ROW_CELLS); x++)
    {
        u32 c = normal_row_text.cp[x];
        if (c < 0x80 && isalnum((s32)c))
        {
            return true;
        }
    }
    return false;
}

// there is text on the cursor's row from it on
static bool normal_box_has_text_after(Point p)
{
    for (s32 x = p.x, right = normal_box_right(p.y); x < right; x++)
    {
        u32 c = normal_codepoint_at((Point){x, p.y});
        if (!normal_is_blank(c))
        {
            return !normal_walk_is_line_drawing(c) && !normal_walk_is_suggestion((Point){x, p.y});
        }
    }
    return false;
}

static bool normal_box_has_text_before(Point p)
{
    for (s32 x = normal_walk_text_start(p.y); x < p.x; x++)
    {
        if (!normal_is_blank(normal_codepoint_at((Point){x, p.y})))
        {
            return true;
        }
    }
    return false;
}

// the cell after the character at p
static Point normal_box_after(Point p)
{
    p.x++;
    while (p.x < MIN(normal_width, MAX_ROW_CELLS) && normal_load_row(p.y) && normal_row_text.tail[p.x])
    {
        p.x++;
    }
    return p;
}

// ---------------------------------------------------------------------------
// undo

// a change was made, the program's cursor after it at place
static void normal_box_remember(const char *before, const char *after, Point place)
{
    if (!*before && !*after)
    {
        return;
    }
    if (normal_box_history.pane_gen != normal_pane->gen || normal_box_history.done >= BOX_MAX_CHANGES)
    {
        normal_box_free();
    }
    if (!normal_box_history.arena)
    {
        normal_box_history.arena = arena_create(64 << 10);
        normal_box_history.pane_gen = normal_pane->gen;
    }
    normal_box_history.count = normal_box_history.done;
    BoxChange *change = arena_array_push(normal_box_history.arena, normal_box_history.changes, normal_box_history.count,
                                         normal_box_history.capacity);
    *change = (BoxChange){.before = arena_push_text(normal_box_history.arena, before, strlen(before)),
                          .after = arena_push_text(normal_box_history.arena, after, strlen(after)),
                          .place = place};
    normal_walk_copy_row(place.y, change->row);
    normal_box_history.done = normal_box_history.count;
}

// where a change left the program's cursor, on the screen now (false: that row isn't as it was)
static bool normal_box_find_change(BoxChange *change)
{
    for (s32 y = normal_rows - 1; y >= MAX(normal_rows - (s32)view_len, 0); y--)
    {
        if (normal_walk_row_is(y, change->row))
        {
            change->place.y = y;
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// the steps

static Point *const normal_box_kept = normal_walk.kept;

// a change begins: its keys go from the steps, and NORMAL mode's keys wait (normal_edit.c)
static void normal_box_begin(s32 op, s32 cmd)
{
    normal_box.op = op, normal_box.cmd = cmd;
    normal_box.lines = normal_box.break_before = normal_box.to_end = normal_box.to_type = normal_box.type_own = false;
    normal_box.count = normal_box.tries = normal_box.times = 0;
    normal_box.change = NULL;
    normal_box.text[0] = normal_box.old[0] = 0;
    normal_box.old_known = true;
    normal_box.has_cursor = false;
    normal_box_kept[KEPT_CURSOR] = normal_program_cursor();
    if (cmd != A_UNDO && cmd != A_REDO && !normal_edit.repeating && !normal_edit.now.visual)
    { // (what . does again)
        normal_edit.last = normal_edit.now;
        normal_edit.typed[0] = 0;
    }
}

static WalkResult normal_box_go(Point target, bool careful, BoxStep step)
{
    normal_box.step = step;
    return normal_walk_go(target, careful);
}

static WalkResult normal_box_press(Key key, s32 count, BoxStep step)
{
    normal_box.step = step;
    return normal_walk_press(key, count, count > 1); // (one key moves the cursor once: no need to be careful)
}

static WalkResult normal_box_done(void)
{
    normal_box.step = BOX_NOTHING;
    return WALK_THERE;
}

// it can't be done, and nothing was changed: the cursor goes back
static WalkResult normal_box_give_up(void)
{
    normal_box_refuse();
    normal_edit.held_count = 0; // (typed for the change: not commands, nor for the text as it is)
    normal_box.to_type = false;
    normal_box.has_cursor = false;
    return normal_box_go(normal_box_kept[KEPT_CURSOR], false, BOX_RETURN);
}

static void normal_box_append(char *text, u64 size, u32 c)
{
    u64 used = strlen(text);
    if (used + 5 < size)
    {
        used += (u64)utf8_encode(c, text + used);
        text[used] = 0;
    }
}

// the text has a paste or a picture that the program shows by a name: typing the name again wouldn't bring it back
static bool normal_box_has_item(const char *text)
{
    static const char *const items[] = {"[Pasted ", "[Image", "[File", "[PDF", "[SVG"}; // (Claude Code, opencode)
    for (u64 i = 0; i < array_count(items); i++)
    {
        if (strstr(text, items[i]))
        {
            return true;
        }
    }
    return false;
}

// The program's cursor is at the end of what goes, normal_box.count characters after its start: they are deleted, and
// the new text typed.
static WalkResult normal_box_change(void)
{
    Point a = normal_box_kept[KEPT_START], b = normal_box_kept[KEPT_END];
    normal_box.step = BOX_CHANGED;
    if (normal_box.count && !normal_box.change)
    {
        s32 count = normal_box_read(a, b, normal_box.lines, normal_box.old, sizeof normal_box.old);
        bool has_item = normal_box_has_item(normal_box.old);
        normal_box.old_known = count == normal_box.count && !has_item;
        if (has_item && (normal_box.op == OP_DELETE || normal_box.op == OP_CHANGE))
        {
            notify(false, "a pasted item went with it: u can't bring it back");
        }
    }
    if (normal_box.op == OP_DELETE || normal_box.op == OP_CHANGE)
    { // (kept for p, in rextty only)
        const char *text = normal_box.old;
        u64 size = strlen(text);
        if (normal_box.lines && size && text[0] == '\n')
        {
            text++, size--;
        }
        else if (normal_box.lines && size && text[size - 1] == '\n')
        {
            size--;
        }
        if (size)
        {
            buffer_clear(&normal_state.register_text);
            buffer_append(&normal_state.register_text, text, size);
            normal_state.register_lines = normal_box.lines;
        }
    }
    bool changes_case = normal_box.op == OP_SWAP_CASE || normal_box.op == OP_LOWER || normal_box.op == OP_UPPER;
    if (changes_case || normal_box.cmd == A_REPLACE_CHAR)
    { // (the same text, its characters changed)
        if (!normal_box.old_known)
        {
            return normal_box_give_up();
        }
        const char *text = normal_box.old;
        for (u64 i = 0, size = strlen(text); i < size;)
        {
            s32 length = 1, c = utf8_decode((const u8 *)text + i, size - i, &length);
            i += (u64)MAX(length, 1);
            normal_box_append(normal_box.text, sizeof normal_box.text,
                              normal_box.cmd == A_REPLACE_CHAR ? normal_box.ch
                              : c > 0                          ? normal_edit_case(normal_box.op, (u32)c)
                                                               : ' ');
        }
    }
    if (!normal_box.count && !normal_box.text[0])
    {
        return WALK_THERE;
    }
    if (normal_box.count)
    {
        normal_walk_send_keys(KEY_BACKSPACE, normal_box.count);
    }
    if (normal_box.text[0])
    {
        pane_input_type(normal_pane, normal_box.text, strlen(normal_box.text));
    }
    // (the cursor is at a already when what goes was typed after it: then its coming there says nothing)
    bool known = !normal_box.text[0] && normal_point_compare(normal_program_cursor(), a);
    return normal_walk_changed(known ? a : WALK_NOWHERE, MAX(normal_box.count, 1));
}

// what is before the program's cursor on its row is the end of the text typed (a program can show a long paste as
// one word: then rextty doesn't know what is there)
static bool normal_box_shows(const char *text, Point program)
{
    const char *line = strrchr(text, '\n');
    line = line ? line + 1 : text;
    u32 last[8];
    s32 count = 0;
    for (u64 i = 0, size = strlen(line); i < size;)
    {
        s32 length = 1, c = utf8_decode((const u8 *)line + i, size - i, &length);
        i += (u64)MAX(length, 1);
        last[count++ % (s32)array_count(last)] = (u32)c;
    }
    for (s32 i = 1, x = program.x - 1; i <= MIN(count, (s32)array_count(last)) && x >= 0; i++, x--)
    {
        if (normal_is_tail((Point){x, program.y}))
        {
            x--;
        }
        if (x < normal_walk_text_start(program.y))
        {
            break; // (wrapped)
        }
        u32 want = last[(count - i) % (s32)array_count(last)], got = normal_codepoint_at((Point){x, program.y});
        if (want != got && !(normal_is_blank(want) && normal_is_blank(got)))
        {
            return false;
        }
    }
    return true;
}

// TERMINAL mode comes next: what is typed there, after the program's cursor
static void normal_box_type_from(Point program, const char *before, bool before_known)
{
    normal_box.to_type = true;
    normal_box_typing.on = true;
    normal_box_typing.before_known = before_known;
    normal_box_typing.pane_gen = normal_pane->gen;
    normal_box_typing.x = normal_box_typing.near_x = program.x;
    normal_walk_copy_row(program.y, normal_box_typing.row);
    copy_text(normal_box_typing.before, sizeof normal_box_typing.before, before);
}

static WalkResult normal_box_start_undo(bool redo);

// the change shows: undo knows it, and where NORMAL mode's cursor goes
static WalkResult normal_box_finish(Point program)
{
    Point a = normal_box_kept[KEPT_START];
    bool shown = normal_box.old_known && normal_box_shows(normal_box.text, program);
    if (normal_box.change)
    {
        bool redo = normal_box.cmd == A_REDO;
        if (!shown)
        {
            normal_box_free();
            return normal_box_done();
        }
        normal_box.change->place = program;
        normal_walk_copy_row(program.y, normal_box.change->row);
        normal_box_history.done += redo ? 1 : -1;
        if (normal_box.times > 0)
        {
            normal_box.times--;
            normal_box_kept[KEPT_CURSOR] = program;
            return normal_box_start_undo(redo);
        }
    }
    else if (normal_box.op == OP_CHANGE && !normal_box.type_own)
    {
        normal_box_type_from(program, normal_box.old, normal_box.old_known);
        return normal_box_done();
    }
    else if (shown)
    {
        normal_box_remember(normal_box.old, normal_box.text, program);
    }
    else
    {
        normal_box_free(); // (what was changed before can't be found by its place now)
    }
    s32 back = 0; // (on the last character put or replaced, as Neovim's)
    Point cursor = program;
    if (normal_box.cmd == A_PUT_AFTER || normal_box.cmd == A_PUT_BEFORE || normal_box.cmd == A_REPLACE_CHAR ||
        normal_box.type_own)
    {
        back = 1;
    }
    else if (normal_box.cmd != A_SWAP_CASE_CHAR && normal_box.op != OP_DELETE && a.y <= program.y)
    {
        cursor = a; // (on the first)
    }
    if (!back && !normal_box.lines && !normal_box_has_text_after(cursor))
    {
        back = 1; // (the end of the text went: on the last character left)
    }
    if (back && cursor.x > 0 && normal_box_has_text_before(cursor) &&
        !normal_is_blank(normal_codepoint_at((Point){cursor.x - 1, cursor.y})))
    {
        cursor.x--;
        cursor.x -= normal_is_tail(cursor);
    }
    normal_box.cursor = cursor;
    normal_box.has_cursor = true;
    return normal_box_done();
}

// i a I A: the cursor is on its line, or there. I and A go to that line's start or end. Nothing is waited for: what is
// typed next goes to the program after these keys.
static WalkResult normal_box_insert_here(Point program)
{
    bool moves = (normal_box.cmd == A_INSERT_START && normal_box_has_text_before(program)) ||
                 (normal_box.cmd == A_APPEND_END && normal_box_has_text_after(program));
    // (not when it is there already: opencode's ctrl+a and ctrl+e then go to another line)
    normal_box_type_from(program, "", true);
    if (moves && normal_walk_line_key(program, normal_box.cmd == A_APPEND_END))
    {
        normal_box_typing.x = -1; // (where that is, the text after the cursor says later)
    }
    return normal_box_done();
}

// the step before is done, with this result: the next one
static WalkResult normal_box_next(WalkResult result)
{
    static const Key left = {.cp = KEY_LEFT}, right = {.cp = KEY_RIGHT};
    Point program = normal_program_cursor();
    Point *a = &normal_box_kept[KEPT_START], *b = &normal_box_kept[KEPT_END], *last = &normal_box_kept[KEPT_LAST];
    BoxStep step = normal_box.step;
    if (result == WALK_FAILED && step != BOX_INSERT && step != BOX_CHANGED && step != BOX_RETURN)
    {
        return normal_box_give_up();
    }
    switch (step)
    {
        case BOX_NOTHING:
            return WALK_THERE;
        case BOX_INSERT:
            if (program.y != a->y)
            { // (not in the text: back where the cursor was)
                return normal_box_go(normal_box_kept[KEPT_CURSOR], false, BOX_RETURN);
            }
            return normal_box_insert_here(program);
        case BOX_FIRST_ROW:
            if (program.y != a->y)
            {
                return normal_box_give_up();
            }
            normal_box.step = BOX_LINE_START;
            return normal_box_has_text_before(program) ? normal_walk_line(program, false) : WALK_THERE;
        case BOX_LINE_START:
            if (normal_point_compare(program, *a) > 0 ||
                (normal_box_has_text_before(program) && normal_walk_stands_after_text(program)))
            {
                return normal_box_give_up();
            }
            *a = program;
            if (normal_box.cmd == A_PUT_BEFORE || normal_box.cmd == A_INSERT_START)
            {
                normal_box.step = BOX_PLACE;
                return WALK_THERE;
            }
            return normal_box_go(last->y == a->y ? *a : (Point){normal_walk_text_start(last->y), last->y}, true,
                                 BOX_LAST_ROW);
        case BOX_LAST_ROW:
            if (program.y != last->y || (normal_box.to_end && result != WALK_THERE))
            {
                return normal_box_give_up();
            }
            *b = program;
            normal_box.step = BOX_LINE_END;
            return normal_box_has_text_after(program) ? normal_walk_line(program, true) : WALK_THERE;
        case BOX_LINE_END:
            if (normal_point_compare(program, *b) < 0 || normal_box_has_text_after(program))
            { // (or it didn't go to the end: not yet, or it can't)
                return normal_box_give_up();
            }
            *b = program;
            if (normal_box.cmd == A_PUT_AFTER || normal_box.cmd == A_APPEND_END)
            {
                normal_box.step = BOX_PLACE;
                return WALK_THERE;
            }
            if (normal_box.lines && normal_box.op == OP_DELETE)
            { // (and the line break after them, or before if they are the last)
                normal_box.step = BOX_BREAK_AFTER;
                return normal_walk_is_suggestion(program) ? WALK_THERE : normal_box_press(right, 1, BOX_BREAK_AFTER);
            }
            return normal_box_go(*b, true, BOX_END);
        case BOX_BREAK_AFTER:
            if (normal_point_compare(program, *b) > 0)
            {
                *b = program;
                return normal_box_go(*b, true, BOX_END);
            }
            if (!normal_point_compare(*a, *b) && !normal_walk_can_reach(*a, (Point){0, a->y}) &&
                !normal_walk_can_reach(*a, (Point){0, a->y - 1}))
            {
                return normal_box_done(); // (an empty box: in one, left can be a command)
            }
            normal_box.break_before = true;
            return normal_box_go(*b, true, BOX_END);
        case BOX_START:
            if (program.y != a->y || normal_point_compare(program, *b) >= 0)
            {
                return normal_box_give_up();
            }
            *a = program;
            return normal_box_go(*b, true, BOX_END);
        case BOX_END: {
            // (at a row the program wrapped inside a word, the end is the next row's start)
            bool wrapped = program.y == b->y + 1 && program.x <= normal_walk_text_start(program.y) + 2 &&
                           !normal_box_has_text_after(*b);
            if (normal_point_compare(program, *b) && !wrapped)
            {
                return normal_box_give_up();
            }
            *b = program;
            s32 distance = normal_point_compare(*a, *b) < 0 ? normal_walk_distance(*a, *b) : 0;
            normal_box.count = distance;
            if (!distance && normal_box.break_before)
            {
                return normal_box_press(left, 1, BOX_BREAK_BEFORE);
            }
            if (!distance || normal_box_is_plain(*a, *b))
            {
                return normal_box_change();
            }
            return normal_box_press(left, distance, BOX_COUNT);
        }
        case BOX_COUNT: {
            s32 compared = normal_point_compare(program, *a);
            if (!compared)
            {
                return normal_box.break_before ? normal_box_press(left, 1, BOX_BREAK_BEFORE)
                                               : normal_box_go(*b, true, BOX_COUNTED);
            }
            s32 off = compared > 0 ? normal_walk_distance(*a, program) : normal_walk_distance(program, *a);
            off = MAX(off, 1);
            normal_box.count += compared > 0 ? off : -off;
            if (++normal_box.tries > BOX_MAX_TRIES || normal_box.count <= 0)
            {
                return normal_box_give_up();
            }
            return compared > 0 ? normal_box_press(left, off, BOX_COUNT) : normal_box_go(*b, true, BOX_COUNT_AGAIN);
        }
        case BOX_COUNT_AGAIN:
            return normal_point_compare(program, *b) ? normal_box_give_up()
                                                     : normal_box_press(left, normal_box.count, BOX_COUNT);
        case BOX_BREAK_BEFORE:
            if (normal_point_compare(program, *a) < 0)
            { // (else they are all there is)
                *a = program;
                normal_box.count++;
            }
            return normal_box_go(*b, true, BOX_COUNTED);
        case BOX_COUNTED:
            return normal_point_compare(program, *b) ? normal_box_give_up() : normal_box_change();
        case BOX_PLACE:
            if (program.y != normal_box_kept[KEPT_END].y && !normal_box.lines && normal_box.cmd != A_INSERT_START &&
                normal_box.cmd != A_APPEND_END)
            {
                return normal_box_give_up();
            }
            if (normal_box.change && normal_point_compare(program, *b))
            {
                return normal_box_give_up();
            }
            *a = *b = program;
            return normal_box_change();
        case BOX_CHANGED:
            return normal_box_finish(program);
        case BOX_RETURN:
            return normal_box_done();
    }
    return normal_box_done();
}

// the steps go on until one has to wait (true) or the last is done
static bool normal_box_run(WalkResult result)
{
    while (result != WALK_GOING && normal_box.step != BOX_NOTHING)
    {
        result = normal_box_next(result);
    }
    bool going = normal_box.step != BOX_NOTHING;
    normal_edit.then_terminal = normal_box.to_type;
    return going;
}

static bool normal_box_step(void)
{
    return normal_box_run(normal_walk_look());
}

// the first step was taken, with this result
static void normal_box_started(WalkResult result)
{
    normal_edit.waiting = true;
    normal_edit.expect_known = false;
    normal_edit.waiting_gen = normal_pane->gen;
    normal_edit.waiting_until = time_now_ms() + EDIT_WAIT_MS;
    normal_edit.drawn = !normal_box_run(result);
}

// ---------------------------------------------------------------------------
// the commands

// characters a..b (b: one past) are deleted, or changed
static void normal_box_start_range(Point a, Point b)
{
    Point program = normal_program_cursor();
    if (!normal_walk_can_reach(program, a) || !normal_walk_can_reach(program, b))
    {
        normal_box_refuse();
        return;
    }
    normal_box_kept[KEPT_START] = a, normal_box_kept[KEPT_END] = b;
    if (normal_box_is_plain(a, b))
    { // (its start is sure: only the end is gone to)
        normal_box_started(normal_box_go(b, true, BOX_END));
        return;
    }
    normal_box_started(normal_box_go(a, true, BOX_START));
}

// rows first..last, as whole lines
static void normal_box_start_lines(s32 first, s32 last)
{
    Point program = normal_program_cursor();
    if (!normal_walk_can_reach(program, (Point){normal_width - 1, first}) ||
        !normal_walk_can_reach(program, (Point){normal_width - 1, last}))
    {
        normal_box_refuse();
        return;
    }
    Point end = {normal_walk_text_end(first, normal_walk_text_start(first)), first};
    if (first == program.y && end.x < program.x)
    {
        end = program;
    }
    normal_box_kept[KEPT_START] = normal_box_kept[KEPT_END] = end;
    normal_box_kept[KEPT_LAST] = (Point){0, last};
    normal_box_started(normal_box_go(end, true, BOX_FIRST_ROW));
}

// c, s... done again by . type what was typed after them; else TERMINAL mode is next
static void normal_box_begin_change(s32 op, s32 cmd)
{
    normal_box_begin(op, cmd);
    if (op == OP_CHANGE && normal_edit.repeating)
    {
        normal_box.type_own = true;
        copy_text(normal_box.text, sizeof normal_box.text, normal_edit.typed);
    }
}

static void normal_box_range(s32 op, Point a, Point b, s32 mode)
{
    if (mode == V_BLOCK && a.y != b.y)
    {
        notify(true, "a block changes one row of the text");
        return;
    }
    if (mode == V_BLOCK)
    {
        s32 left = MIN(a.x, b.x), right = MAX(a.x, b.x);
        a.x = left, b.x = right;
    }
    Point program = normal_program_cursor();
    while (mode == V_CHAR && b.y > a.y &&
           (!normal_box_has_text_before(normal_box_after(b)) || !normal_walk_can_reach(program, b)))
    { // (dw on a line's last word stops at the line's end, as Neovim's; on the last line, at the text's)
        b.y--;
        b.x = MAX(normal_walk_text_end(b.y, normal_walk_text_start(b.y)) - 1, 0);
    }
    normal_box_begin_change(op, -1);
    if (mode == V_LINE)
    {
        normal_box.lines = true;
        normal_box_start_lines(a.y, b.y);
        return;
    }
    s32 end = normal_walk_text_end(b.y, b.x);
    b = b.x < end ? normal_box_after(b) : (Point){end, b.y};
    if (normal_point_compare(a, b) >= 0)
    {
        return; // (after the text's end: nothing there)
    }
    normal_box_start_range(a, b);
}

static WalkResult normal_box_start_undo(bool redo)
{
    if (normal_box_history.pane_gen != normal_pane->gen ||
        (redo ? normal_box_history.done >= normal_box_history.count : normal_box_history.done <= 0))
    {
        notify(false, redo ? "already at the newest change" : "already at the oldest change");
        return normal_box_done();
    }
    BoxChange *change = &normal_box_history.changes[normal_box_history.done - (redo ? 0 : 1)];
    if (!normal_box_find_change(change) || !normal_walk_can_reach(normal_program_cursor(), change->place))
    {
        notify(true, "the text isn't as the change left it: can't undo it");
        return normal_box_done();
    }
    normal_box.change = change;
    copy_text(normal_box.text, sizeof normal_box.text, redo ? change->after : change->before);
    normal_box.count = normal_box_characters(redo ? change->before : change->after);
    normal_box_kept[KEPT_START] = normal_box_kept[KEPT_END] = change->place;
    return normal_box_go(change->place, true, BOX_PLACE);
}

// how many characters begin every line of a yank of whole rows that aren't its text: spaces, and a box's border
static s32 normal_box_indent(const char *text, u64 size)
{
    s32 least = INT_MAX, indent = 0;
    bool in_indent = true;
    for (u64 i = 0; i < size;)
    {
        s32 length = 1, c = utf8_decode((const u8 *)text + i, size - i, &length);
        i += (u64)MAX(length, 1);
        if (c == '\n')
        {
            in_indent = true, indent = 0; // (an empty line has none)
        }
        else if (in_indent && (c == ' ' || normal_walk_is_line_drawing((u32)MAX(c, 0))))
        {
            indent++;
        }
        else if (in_indent)
        {
            least = MIN(least, indent), in_indent = false;
        }
    }
    return least == INT_MAX ? 0 : least;
}

static void normal_box_put(s32 cmd, s32 count, Point at, Point after)
{
    const Buffer *text = &normal_state.register_text;
    u64 size = text->len;
    while (size && (text->p[size - 1] == '\n' || text->p[size - 1] == '\r'))
    {
        size--;
    }
    if (!size)
    {
        notify(false, "nothing yanked or deleted yet");
        return;
    }
    if ((size + 1) * (u64)count > BOX_MAX_TEXT - 8)
    {
        notify(true, "too long to put here (at most %d characters)", BOX_MAX_TEXT);
        return;
    }
    Point program = normal_program_cursor();
    bool empty = !normal_box_has_text_after((Point){normal_walk_text_start(at.y), at.y}) ||
                 (at.y == program.y && !normal_walk_can_reach(program, (Point){0, at.y}) &&
                  !normal_box_has_text_after(program)); // (nothing typed)
    bool lines = normal_state.register_lines && !empty;
    if (normal_edit_asks_lines(cmd, count, lines ? "\n" : (const char *)text->p, lines ? 1 : size))
    {
        return;
    }
    normal_box_begin(OP_NONE, cmd);
    normal_box.lines = lines;
    s32 indent = normal_state.register_lines ? normal_box_indent((const char *)text->p, size) : 0;
    for (s32 i = 0; i < count; i++)
    {
        if (normal_box.lines && cmd == A_PUT_AFTER)
        {
            normal_box_append(normal_box.text, sizeof normal_box.text, '\n');
        }
        s32 skip = indent;
        for (u64 k = 0; k < size;)
        { // (only text: no control characters but line breaks and tabs)
            s32 length = 1, c = utf8_decode((const u8 *)text->p + k, size - k, &length);
            k += (u64)MAX(length, 1);
            if (c != '\n' && skip > 0)
            {
                skip--;
                continue;
            }
            skip = c == '\n' ? indent : 0;
            if (c >= ' ' ? !(c >= 0x7f && c < 0xa0) : c == '\n' || c == '\t')
            {
                normal_box_append(normal_box.text, sizeof normal_box.text, (u32)c);
            }
        }
        if (normal_box.lines && cmd == A_PUT_BEFORE)
        {
            normal_box_append(normal_box.text, sizeof normal_box.text, '\n');
        }
    }
    if (normal_box.lines)
    {
        normal_box_start_lines(at.y, at.y);
        return;
    }
    Point place = empty ? program : cmd == A_PUT_AFTER ? after : at;
    if (!normal_walk_can_reach(program, place))
    {
        normal_box_refuse();
        return;
    }
    normal_box_kept[KEPT_START] = normal_box_kept[KEPT_END] = place;
    normal_box_started(normal_box_go(place, true, BOX_PLACE));
}

// The arrows from the program's cursor to the place are known for sure, so what is typed next can follow them at once:
// on its row, a character a cell, and to the left in the text (not in what a box draws before it: from there left
// goes to the line above; a shell's cursor stops at the command's start).
static bool normal_box_can_send_ahead(Point program, Point place)
{
    if (place.y != program.y || place.x == program.x)
    {
        return false;
    }
    for (s32 x = program.x; x < place.x; x++)
    {
        if (normal_walk_is_suggestion((Point){x, place.y}))
        {
            return false;
        }
    }
    return place.x > program.x ? normal_walk_is_exact(program, place) : normal_box_is_plain(place, program);
}

// i a I A: TERMINAL mode with the program's cursor there; where that isn't in the text, where it was
static void normal_box_insert(s32 cmd, Point at, Point after)
{
    Point program = normal_program_cursor(), place = cmd == A_APPEND ? after : at;
    bool to_line = cmd == A_INSERT_START || cmd == A_APPEND_END;
    if (normal_edit.repeating)
    { // (what was typed, again here)
        if (!normal_edit.typed[0])
        {
            return;
        }
        normal_box_begin(OP_NONE, cmd);
        normal_box.type_own = true;
        copy_text(normal_box.text, sizeof normal_box.text, normal_edit.typed);
        if (to_line)
        {
            normal_box_start_lines(at.y, at.y);
        }
        else if (!normal_walk_can_reach(program, place))
        {
            normal_box_refuse();
        }
        else
        {
            normal_box_kept[KEPT_START] = normal_box_kept[KEPT_END] = place;
            normal_box_started(normal_box_go(place, true, BOX_PLACE));
        }
        return;
    }
    normal_box_begin(OP_NONE, cmd);
    normal_box.to_type = true;
    if ((to_line && place.y == program.y) || !normal_walk_can_reach(program, place))
    {
        place = program; // (I and A from anywhere, as on a shell's command)
    }
    normal_box_kept[KEPT_START] = place;
    if (normal_box_can_send_ahead(program, place))
    {
        s32 count = normal_walk_characters(place.y, MIN(place.x, program.x), MAX(place.x, program.x));
        normal_walk_send_keys(place.x > program.x ? KEY_RIGHT : KEY_LEFT, count);
        normal_box_type_from(place, "", true);
        normal_box_started(normal_box_done());
        return;
    }
    normal_box_started(normal_box_go(place, false, BOX_INSERT));
}

static void normal_box_command(s32 cmd, s32 count, u32 ch)
{
    s32 n = MAX(count, 1);
    Point at = normal_state.cur, program = normal_program_cursor();
    s32 end = normal_walk_text_end(at.y, at.x);
    if (at.x > end)
    { // (past the line's text: at its end, or where the program's cursor is after spaces typed)
        at.x = at.y == program.y && program.x > end ? MIN(at.x, program.x) : end;
    }
    bool on_character = at.x < end;
    Point after = on_character ? normal_box_after(at) : at;
    Point to = after; // (n characters on)
    for (s32 i = 1; i < n && to.x < end; i++)
    {
        to = normal_box_after(to);
    }
    switch (cmd)
    {
        case A_INSERT:
        case A_APPEND:
        case A_INSERT_START:
        case A_APPEND_END:
            normal_box_insert(cmd, at, after);
            return;
        case A_UNDO:
        case A_REDO:
            normal_box_begin(OP_NONE, cmd);
            normal_box.times = n - 1;
            normal_box_started(normal_box_start_undo(cmd == A_REDO));
            return;
        case A_PUT_AFTER:
        case A_PUT_BEFORE:
            normal_box_put(cmd, n, at, after);
            return;
        case A_SUBSTITUTE_LINE:
            normal_box_range(OP_CHANGE, at, at, V_LINE);
            return;
        case A_CHANGE_TO_END:
        case A_DELETE_TO_END:
            if (!on_character && cmd == A_DELETE_TO_END)
            {
                return;
            }
            if (!normal_walk_can_reach(program, at))
            {
                normal_box_refuse();
                return;
            }
            normal_box_begin_change(cmd == A_CHANGE_TO_END ? OP_CHANGE : OP_DELETE, cmd);
            normal_box.to_end = true;
            normal_box_kept[KEPT_START] = normal_box_kept[KEPT_LAST] = at;
            normal_box_started(normal_box_go(at, true, BOX_LAST_ROW));
            return;
        case A_DELETE_BEFORE: {
            Point from = at;
            for (s32 i = 0; i < n && from.x > normal_walk_text_start(at.y); i++)
            {
                from.x--;
                from.x -= normal_is_tail(from);
            }
            if (from.x < at.x)
            {
                normal_box_begin_change(OP_DELETE, cmd);
                normal_box_start_range(from, at);
            }
            return;
        }
        case A_DELETE_CHAR:
        case A_SUBSTITUTE:
        case A_SWAP_CASE_CHAR:
        case A_REPLACE_CHAR:
            if (!on_character)
            {
                return; // (nothing there, as on an empty line in Neovim)
            }
            normal_box_begin_change(cmd == A_DELETE_CHAR      ? OP_DELETE
                                    : cmd == A_SUBSTITUTE     ? OP_CHANGE
                                    : cmd == A_SWAP_CASE_CHAR ? OP_SWAP_CASE
                                                              : OP_NONE,
                                    cmd);
            normal_box.ch = ch;
            normal_box_start_range(at, to);
            return;
        default:
            return;
    }
}

// ---------------------------------------------------------------------------
// after it

static bool normal_box_place_cursor(void)
{
    if (!normal_box.has_cursor)
    {
        return false;
    }
    normal_box.has_cursor = false;
    normal_state.cur = normal_box.cursor;
    normal_state.want_x = normal_state.cur.x;
    normal_state.follow = false;
    return true;
}

// the column after a row's text around column x, as normal_walk_text_end finds it on the screen
static s32 normal_box_row_end(const u32 row[WALK_ROW], s32 x)
{
    s32 end = MIN(x, WALK_ROW);
    while (end > 0 && normal_is_blank(row[end - 1]))
    {
        end--;
    }
    for (s32 i = end, blanks = 0; i < WALK_ROW && blanks < WALK_GAP; i++)
    {
        blanks = normal_is_blank(row[i]) ? blanks + 1 : 0;
        end = blanks ? end : i + 1;
    }
    return end;
}

static bool normal_box_same_text(const u32 *a, const u32 *b, s32 count)
{
    for (s32 i = 0; i < count; i++)
    {
        if (a[i] != b[i] && !(normal_is_blank(a[i]) && normal_is_blank(b[i])))
        {
            return false;
        }
    }
    return true;
}

// The column where typing began in a row that was `before` (its text around column x), and is `now` with the cursor at
// column cursor_x: what is after the cursor was there before, and so was what is before that column. -1: the row
// changed in another way.
static s32 normal_box_typed_from(const u32 before[WALK_ROW], s32 x, const u32 now[WALK_ROW], s32 cursor_x)
{
    if (cursor_x > WALK_ROW)
    {
        return -1;
    }
    s32 before_end = normal_box_row_end(before, x), now_end = MAX(normal_box_row_end(now, cursor_x), cursor_x);
    s32 after = now_end - cursor_x, from = before_end - after;
    return from >= 0 && from <= cursor_x && normal_box_same_text(before, now, from) &&
                   normal_box_same_text(before + from, now + cursor_x, after)
               ? from
               : -1;
}

static void normal_box_entered(void)
{
    Point program = normal_program_cursor();
    if (normal_box_typing.on && normal_box_typing.pane_gen == normal_pane->gen)
    {
        normal_box_typing.on = false;
        s32 x = normal_box_typing.x;
        if (x < 0)
        {
            static u32 now[WALK_ROW];
            normal_walk_copy_row(program.y, now);
            x = normal_box_typed_from(normal_box_typing.row, normal_box_typing.near_x, now, program.x);
        }
        bool same_row = x >= 0 && program.x >= x && x <= WALK_ROW && normal_load_row(program.y) &&
                        !memcmp(normal_box_typing.row, normal_row_text.cp, sizeof(u32) * (u64)x);
        static char typed[BOX_MAX_TEXT];
        typed[0] = 0;
        if (same_row)
        {
            normal_box_read((Point){x, program.y}, program, false, typed, sizeof typed);
        }
        copy_text(normal_edit.typed, sizeof normal_edit.typed, typed);
        if (same_row && normal_box_typing.before_known)
        {
            normal_box_remember(normal_box_typing.before, typed, program);
        }
        else
        {
            normal_box_free(); // (typed on several lines, or sent: not known)
        }
    }
    // on the last character, not after it, as Neovim's cursor when insert mode ends
    if (program.x > 0 && !normal_box_has_text_after(program) && normal_walk_can_reach(program, (Point){0, program.y}) &&
        !normal_is_blank(normal_codepoint_at((Point){program.x - 1, program.y})))
    {
        normal_state.cur = (Point){program.x - 1, program.y};
        normal_state.cur.x -= normal_is_tail(normal_state.cur);
        normal_state.want_x = normal_state.cur.x;
        normal_state.follow = false;
    }
}
