// Moving a program's cursor in its text box (Claude Code, opencode, Python's prompt...), for normal_box.c. Such a
// program doesn't mark what is typed in it, as a shell does (normal_edit.c), but its cursor only moves in that text: it
// gets left and right arrows, and the screen says where they took it. Up and down aren't used: at the text's first or
// last line they bring back an older message.
//
// How many arrows a place on another line is away is a guess (the box's border and indent aren't text), so after going
// past it the cursor comes back by at most half as many each time. A place that isn't in the text is never reached.

#define WALK_ANSWER_MS 150.0 // (no move by then: the text ends there)
#define WALK_FAR_MS 900.0    // (the same, for a program on another machine)
#define WALK_REST_MS 30.0    // (moved, but not where expected: where it is when it has rested this long)
#define WALK_CAREFUL_MS 50.0 // (the same, where text is deleted by what is found)
#define WALK_KEY_MS 3.0      // (longer for each key sent: a program can draw after each)
#define WALK_LONGEST_MS 1000.0
#define WALK_WHOLE_MS 3000.0 // (a way in several goes: no more after this, for a cursor that never gets there)
#define WALK_ANSWERS 4.0     // (once it moved: no move in this many times what that took is no move)
#define WALK_MAX_ARROWS 2000
#define WALK_GAP 3    // (this many blanks end a line's text: what is after them is a border or a sidebar)
#define WALK_RULE 20  // (this many line-drawing characters in a row of the screen: the edge of a box)
#define WALK_SHIFT 20 // (how far output above can move the text while the cursor goes)

static struct
{
    bool on;       // keys were sent, and the screen doesn't show yet what they did
    bool to_place; // arrows to the target (else any keys: what they do is only waited for)
    bool careful;  // the cursor passing where it is expected isn't enough: it has to rest there
    bool exact;    // (unless how far it is is known for sure)
    bool tracked;  // the text stays as it is: its rows are found again where output moves them
    u64 pane_gen;
    Point target;
    Point kept[WALK_KEPT]; // places in the text that normal_box.c keeps: they move with it
    u32 row[WALK_ROW];     // the text of the row row_y, by which it is found again
    s32 row_y;
    s32 limit;     // the most arrows at once: half as many each time the cursor went past the target
    s32 direction; // of the arrows sent last (-1 left, 1 right, 0 none yet)
    s32 sent;      // the keys sent last
    Point from, expected, seen;
    f64 began_at; // the way to the target
    f64 sent_at, seen_at, until;
    f64 answer_ms; // how long the program took to move the cursor, on this way (0: it hasn't yet)
} normal_walk;

static bool normal_walk_is_on(void)
{
    return normal_walk.on;
}

static void normal_walk_stop(void)
{
    normal_walk.on = false;
}

static bool normal_walk_is_line_drawing(u32 c)
{
    return c >= 0x2500 && c <= 0x259f; // (box drawing and blocks)
}

static bool normal_walk_program_is(const Pane *pane, const char *const *names, u64 count)
{
    const char *title = title_get(pane->buffer_id);
    const char *slash = title ? strrchr(title, '/') : NULL;
    const char *name = slash ? slash + 1 : title;
    for (u64 i = 0; name && i < count; i++)
    {
        if (!strcmp(name, names[i]))
        {
            return true;
        }
    }
    return false;
}

static bool normal_walk_is_editor(const Pane *pane)
{
    static const char *const names[] = {"nvim",        "vim", "vi",    "view", "vimdiff", "emacs",
                                        "emacsclient", "hx",  "helix", "kak",  "nano"};
    return normal_walk_program_is(pane, names, array_count(names));
}

// programs whose keys aren't a text box's, though they take pastes: editors, and what shows another terminal's
// programs, when they have the whole screen
static bool normal_walk_has_own_keys(const Pane *pane)
{
    static const char *const names[] = {"tmux", "screen", "ssh", "mosh-client", "zellij"};
    return (pane_mode_on(pane->term, GHOSTTY_MODE_ALT_SCREEN) ||
            pane_mode_on(pane->term, GHOSTTY_MODE_ALT_SCREEN_SAVE_CURSOR_CLEAR_ENTER) ||
            pane_mode_on(pane->term, GHOSTTY_MODE_ALT_SCREEN_LEGACY)) &&
           (normal_walk_is_editor(pane) || normal_walk_program_is(pane, names, array_count(names)));
}

// A shell whose prompt has no marks (one that was open when rextty started, until its next prompt): its command is a
// text box like others, but in vi's insert mode ctrl+a and ctrl+e are typed into it.
static bool normal_walk_is_shell(const Pane *pane)
{
    static const char *const names[] = {"zsh", "bash", "fish", "sh", "dash", "ksh", "mksh"};
    return normal_walk_program_is(pane, names, array_count(names));
}

// The program takes text at its cursor: it asked for bracketed pastes and shows its cursor (a menu or a pager does
// only one of them, or neither). Not a shell at a prompt with marks: normal_edit.c knows its command.
static bool normal_walk_has_text_box(void)
{
    return !normal_pane->at_prompt && pane_mode_on(normal_term, GHOSTTY_MODE_BRACKETED_PASTE) &&
           pane_mode_on(normal_term, GHOSTTY_MODE_CURSOR_VISIBLE) && !normal_walk_has_own_keys(normal_pane);
}

// the column after row y's text that column x is in, or that ends before x
static s32 normal_walk_text_end(s32 y, s32 x)
{
    s32 width = MIN(normal_width, MAX_ROW_CELLS), blanks = 0;
    if (!normal_load_row(y))
    {
        return 0;
    }
    s32 end = MIN(x, width);
    while (end > 0 && normal_is_blank(normal_row_text.cp[end - 1]) && !normal_row_text.tail[end - 1])
    {
        end--;
    }
    for (s32 i = end; i < width && blanks < WALK_GAP; i++)
    {
        bool blank = normal_is_blank(normal_row_text.cp[i]) && !normal_row_text.tail[i];
        blanks = blank ? blanks + 1 : 0;
        end = blank ? end : i + 1;
    }
    return end;
}

// the column row y's text starts in, after a box's border
static s32 normal_walk_text_start(s32 y)
{
    s32 x = normal_first_char(y);
    if (normal_walk_is_line_drawing(normal_codepoint_at((Point){x, y})))
    {
        x++;
        while (x < normal_width - 1 && normal_is_blank(normal_codepoint_at((Point){x, y})))
        {
            x++;
        }
    }
    return x;
}

// the characters in columns from..to (to: one past) of row y
static s32 normal_walk_characters(s32 y, s32 from, s32 to)
{
    s32 count = 0;
    for (s32 x = MAX(from, 0); normal_load_row(y) && x < MIN(to, MIN(normal_width, MAX_ROW_CELLS)); x++)
    {
        count += !normal_row_text.tail[x];
    }
    return count;
}

// about how many arrows lead from a to b (a first)
static s32 normal_walk_distance(Point a, Point b)
{
    if (a.y == b.y)
    {
        return normal_walk_characters(a.y, a.x, b.x);
    }
    s32 count = normal_walk_characters(a.y, a.x, normal_walk_text_end(a.y, a.x)) + 1; // (and the line's end)
    for (s32 y = a.y + 1; y < b.y; y++)
    {
        s32 start = normal_walk_text_start(y);
        count += normal_walk_characters(y, start, normal_walk_text_end(y, start)) + 1;
    }
    return count + normal_walk_characters(b.y, normal_walk_text_start(b.y), b.x);
}

// row y goes on from the one above, in a program that draws no border: that one wrapped, or y is empty, or indented
// under a prompt (Claude Code, Codex), or begins with Python's second prompt. A row with something else in its first
// column is a prompt's, or output.
static bool normal_walk_row_continues(s32 y)
{
    if (!normal_load_row(y - 1) || normal_row_text.wrap)
    {
        return y > 0;
    }
    static const char python[] = "... ";
    bool is_python = true;
    for (s32 x = 0; x < 3; x++)
    {
        is_python = is_python && normal_codepoint_at((Point){x, y}) == (u32)python[x];
    }
    return normal_is_blank(normal_codepoint_at((Point){0, y})) ||
           (is_python && normal_is_blank(normal_codepoint_at((Point){3, y})));
}

// row y is empty but for its box's border, and so is every row above it in the box: the box's padding, over its text
static bool normal_walk_is_padding(s32 y)
{
    s32 border_x = normal_first_char(y);
    u32 border = normal_codepoint_at((Point){border_x, y});
    for (; normal_walk_is_line_drawing(border) && normal_codepoint_at((Point){border_x, y}) == border; y--)
    {
        if (!normal_is_blank(normal_codepoint_at((Point){normal_walk_text_start(y), y})))
        {
            return false;
        }
    }
    return normal_walk_is_line_drawing(border);
}

// The rows the text can be on that the program's cursor is in, seen from its row y. What is above a prompt's row isn't
// in it, and nothing needs to be tried to know.
static void normal_walk_text_rows(s32 y, s32 *first, s32 *last)
{
    s32 top = MAX(normal_rows - (s32)view_len, 0);
    *first = *last = y;
    while (*first > top && normal_walk_row_continues(*first))
    {
        (*first)--;
    }
    for (s32 row = y + 1; row < normal_rows && normal_walk_row_continues(row); row++)
    {
        if (!normal_empty_row(row))
        {
            *last = row; // (the empty rows after the text aren't its)
        }
    }
}

// The target can be in the text the program's cursor is in: on the screen, no edge of a box between them (its rows
// begin with the same border, if any), and, to go left, something typed there (in an empty box, left can be a command).
static bool normal_walk_can_reach(Point program, Point target)
{
    if (target.y < program.y && normal_walk_is_padding(target.y))
    {
        return false;
    }
    s32 first = 0, last = 0;
    if (target.y < normal_rows - (s32)view_len)
    {
        return false;
    }
    s32 border_x = normal_first_char(program.y);
    u32 border = normal_codepoint_at((Point){border_x, program.y});
    bool letters = false;
    if (!normal_walk_is_line_drawing(border))
    {
        normal_walk_text_rows(program.y, &first, &last);
        if (target.y < first || target.y > last)
        {
            return false;
        }
    }
    for (s32 y = MIN(program.y, target.y); y <= MAX(program.y, target.y); y++)
    {
        if (normal_walk_is_line_drawing(border) && normal_codepoint_at((Point){border_x, y}) != border)
        {
            return false;
        }
        s32 drawing = 0;
        for (s32 x = 0; normal_load_row(y) && x < MIN(normal_width, MAX_ROW_CELLS); x++)
        {
            u32 c = normal_row_text.cp[x];
            drawing += normal_walk_is_line_drawing(c);
            bool before = y < program.y || x < program.x;
            letters = letters || (before && (c >= 0x80 ? iswalnum((wint_t)c) != 0 : isalnum((s32)c) != 0));
        }
        if (drawing >= WALK_RULE)
        {
            return false;
        }
    }
    return letters || normal_point_compare(target, program) >= 0;
}

// the character at p is a suggestion, drawn faint or grey after what is typed (right would take it)
static bool normal_walk_is_suggestion(Point p)
{
    GhosttyGridRef ref;
    GhosttyStyle style = {0};
    if (normal_is_blank(normal_codepoint_at(p)) || !normal_grid_ref(p.x, p.y, &ref) ||
        ghostty_grid_ref_style(&ref, &style) != GHOSTTY_SUCCESS)
    {
        return false;
    }
    return (style.flags & GHOSTTY_STYLE_FLAG_FAINT) ||
           (style.fg_color.tag == GHOSTTY_STYLE_COLOR_PALETTE && style.fg_color.value.palette == 8);
}

// when the keys sent have done what they do, if the program's cursor doesn't move till then
static f64 normal_walk_rests_at(void)
{
    if (!normal_point_compare(normal_walk.seen, normal_walk.from))
    {
        static const char *const far[] = {"ssh", "mosh-client"};
        f64 answer = normal_walk_program_is(normal_pane, far, array_count(far)) ? WALK_FAR_MS : WALK_ANSWER_MS;
        f64 longest = answer + normal_walk.sent * WALK_KEY_MS;
        bool known = !normal_walk.careful && normal_walk.answer_ms > 0; // (nothing is deleted by it)
        return normal_walk.sent_at +
               (known ? MIN(MAX(normal_walk.answer_ms * WALK_ANSWERS, WALK_REST_MS), longest) : longest);
    }
    return normal_walk.seen_at + (normal_walk.careful ? WALK_CAREFUL_MS : WALK_REST_MS);
}

// The cells a..b are on one row, a character each: arrows from one to the other are known, not guessed. Not where a
// program can show several characters as one ([Image #1], @file), or a tab as spaces.
static bool normal_walk_is_exact(Point a, Point b)
{
    if (a.y != b.y || !normal_load_row(a.y))
    {
        return false;
    }
    for (s32 x = MIN(a.x, b.x), start = x, end = MIN(MAX(a.x, b.x), MAX_ROW_CELLS); x < end; x++)
    {
        u32 c = normal_row_text.cp[x];
        bool blanks = x > start && normal_is_blank(c) && normal_is_blank(normal_row_text.cp[x - 1]);
        if (c >= 0x80 || c == '[' || c == ']' || c == '@' || blanks)
        {
            return false;
        }
    }
    return true;
}

static void normal_walk_copy_row(s32 y, u32 row[WALK_ROW])
{
    memset(row, 0, sizeof normal_walk.row);
    if (normal_load_row(y))
    {
        memcpy(row, normal_row_text.cp, sizeof row[0] * (u64)MIN(normal_width, WALK_ROW));
    }
}

static bool normal_walk_row_is(s32 y, const u32 row[WALK_ROW])
{
    return normal_load_row(y) && !memcmp(row, normal_row_text.cp, sizeof row[0] * (u64)MIN(normal_width, WALK_ROW));
}

// the row is found again where output moved it, with the places in the text (false: it is gone)
static bool normal_walk_find_row(void)
{
    for (s32 i = 0; i <= WALK_SHIFT * 2; i++)
    { // (0, -1, 1, -2, 2...: the nearest)
        s32 shift = i % 2 ? -(i + 1) / 2 : i / 2;
        if (normal_walk_row_is(normal_walk.row_y + shift, normal_walk.row))
        {
            normal_walk.row_y += shift, normal_walk.target.y += shift, normal_walk.from.y += shift;
            normal_walk.expected.y += shift, normal_walk.seen.y += shift;
            for (s32 k = 0; k < WALK_KEPT; k++)
            {
                normal_walk.kept[k].y += shift;
            }
            return true;
        }
    }
    return false;
}

// An arrow or a backspace count times, in one write: a program that reads them together draws once, where a key at a
// time can take it a second for a few hundred.
static void normal_walk_send_keys(s32 key, s32 count)
{
    bool application = pane_mode_on(normal_term, GHOSTTY_MODE_CURSOR_KEYS);
    const char *bytes = key == KEY_BACKSPACE ? "\x7f"
                        : key == KEY_RIGHT   ? (application ? "\x1bOC" : "\x1b[C")
                                             : (application ? "\x1bOD" : "\x1b[D");
    ArenaTemp scratch = scratch_begin(NULL);
    u64 size = strlen(bytes);
    char *keys = arena_push(scratch.arena, size * (u64)count);
    for (s32 i = 0; i < count; i++)
    {
        memcpy(keys + size * (u64)i, bytes, size);
    }
    pane_input_send_to(normal_pane, keys, size * (u64)count);
    scratch_end(scratch);
}

// The program's cursor to the start or the end of its line, by the keys text boxes have for them, or in a shell without
// marks by arrows (at the start more of them do nothing; at the end a suggestion would be taken, so they are counted).
// How many keys were sent: none if it is there.
static s32 normal_walk_line_key(Point program, bool to_end)
{
    if (!normal_walk_is_shell(normal_pane))
    {
        pane_input_send_key(normal_pane, (Key){.cp = to_end ? 'e' : 'a', .mods = MOD_CTRL}, 1);
        return 1;
    }
    s32 first = 0, last = 0, count = 0;
    normal_walk_text_rows(program.y, &first, &last);
    for (s32 y = to_end ? program.y : first; y <= (to_end ? last : program.y); y++)
    {
        s32 from = to_end && y == program.y ? program.x : 0;
        s32 to = to_end ? normal_row_end(y) + 1 : y == program.y ? program.x : normal_width;
        for (s32 x = from; x < to && to_end; x++)
        {
            if (normal_walk_is_suggestion((Point){x, y}))
            {
                to = x, last = y;
            }
        }
        count += normal_walk_characters(y, from, to);
    }
    if (count)
    {
        normal_walk_send_keys(to_end ? KEY_RIGHT : KEY_LEFT, count);
    }
    return count;
}

// count keys were sent: what they do is waited for
static WalkResult normal_walk_sent(Point expected, s32 count)
{
    normal_walk.sent = count;
    normal_walk.until = time_now_ms() + WALK_LONGEST_MS + count * WALK_KEY_MS;
    normal_walk.on = true;
    normal_walk.pane_gen = normal_pane->gen;
    normal_walk.from = normal_walk.seen = normal_program_cursor();
    normal_walk.expected = expected;
    normal_walk.sent_at = normal_walk.seen_at = time_now_ms();
    return WALK_GOING;
}

// arrows from the program's cursor towards the target, if there are any to send
static WalkResult normal_walk_send(Point program)
{
    s32 compared = normal_point_compare(normal_walk.target, program);
    if (!compared)
    {
        return WALK_THERE;
    }
    if (compared > 0 && normal_walk_is_suggestion(program))
    {
        return WALK_NEAR;
    }
    s32 direction = compared > 0 ? 1 : -1;
    if (normal_walk.direction && direction != normal_walk.direction)
    { // (it went past)
        if (normal_walk.limit == 1 && direction < 0)
        {
            return WALK_NEAR; // (one arrow right went past: the target is between two characters' cells)
        }
        normal_walk.limit = MAX(normal_walk.limit / 2, 1);
    }
    s32 distance = compared > 0 ? normal_walk_distance(program, normal_walk.target)
                                : normal_walk_distance(normal_walk.target, program);
    s32 count = MIN(MAX(distance, 1), normal_walk.limit);
    normal_walk.limit = count;
    normal_walk.direction = direction;
    normal_walk.exact = count == distance && normal_walk_is_exact(program, normal_walk.target);
    normal_walk_send_keys(direction > 0 ? KEY_RIGHT : KEY_LEFT, count);
    return normal_walk_sent(count == distance ? normal_walk.target : WALK_NOWHERE, count);
}

static WalkResult normal_walk_go(Point target, bool careful)
{
    normal_walk.to_place = normal_walk.tracked = true;
    normal_walk.careful = careful;
    normal_walk.target = target;
    normal_walk.limit = WALK_MAX_ARROWS;
    normal_walk.direction = 0;
    normal_walk.answer_ms = 0;
    normal_walk.began_at = time_now_ms();
    normal_walk.row_y = target.y;
    normal_walk_copy_row(target.y, normal_walk.row);
    return normal_walk_send(normal_program_cursor());
}

static WalkResult normal_walk_press(Key key, s32 count, bool careful)
{
    normal_walk.to_place = false, normal_walk.tracked = true;
    normal_walk.careful = careful;
    normal_walk.row_y = normal_program_cursor().y;
    normal_walk_copy_row(normal_walk.row_y, normal_walk.row);
    if (key.mods)
    {
        pane_input_send_key(normal_pane, key, count);
    }
    else
    {
        normal_walk_send_keys((s32)key.cp, count);
    }
    return normal_walk_sent(WALK_NOWHERE, count);
}

static WalkResult normal_walk_line(Point program, bool to_end)
{
    normal_walk.to_place = false, normal_walk.tracked = true;
    normal_walk.row_y = program.y;
    normal_walk_copy_row(program.y, normal_walk.row);
    s32 count = normal_walk_line_key(program, to_end);
    normal_walk.careful = count > 1;
    return count ? normal_walk_sent(WALK_NOWHERE, count) : WALK_THERE;
}

static WalkResult normal_walk_changed(Point expected, s32 count)
{
    normal_walk.to_place = normal_walk.tracked = normal_walk.careful = false;
    return normal_walk_sent(expected, count);
}

static WalkResult normal_walk_look(void)
{
    f64 now = time_now_ms();
    if (!normal_walk.on || normal_pane->gen != normal_walk.pane_gen || now >= normal_walk.until)
    {
        normal_walk.on = false;
        return WALK_FAILED;
    }
    if (normal_walk.tracked && !normal_walk_find_row())
    {
        return WALK_GOING; // (being drawn, or gone: until the time is up)
    }
    Point program = normal_program_cursor();
    if (normal_point_compare(program, normal_walk.seen))
    {
        normal_walk.seen = program, normal_walk.seen_at = now;
        normal_walk.answer_ms = MAX(normal_walk.answer_ms, now - normal_walk.sent_at);
    }
    bool arrived = (!normal_walk.careful || normal_walk.exact) && !normal_point_compare(program, normal_walk.expected);
    if (!arrived && now < normal_walk_rests_at())
    {
        return WALK_GOING;
    }
    normal_walk.on = false;
    if (!normal_walk.to_place)
    {
        return WALK_THERE;
    }
    bool moved = normal_point_compare(program, normal_walk.from) && now - normal_walk.began_at < WALK_WHOLE_MS;
    WalkResult result = moved ? normal_walk_send(program) : WALK_NEAR;
    return result;
}

// The keys sent didn't move the program's cursor, and a character is right before it: it isn't at its line's start (a
// prompt or a border ends with a space), so the program didn't take them, or hasn't yet.
static bool normal_walk_stands_after_text(Point program)
{
    s32 x = program.x - 1;
    u32 before = x >= 0 ? normal_codepoint_at((Point){x, program.y}) : 0;
    bool typed = !normal_is_blank(before) && !normal_walk_is_line_drawing(before);
    while (x > 0 && normal_is_blank(before))
    {
        before = normal_codepoint_at((Point){--x, program.y});
    }
    typed = typed || before >= 0x80 ? typed
                                    : isalnum((s32)before) || strchr("/\"'=.,;*?", (s32)before); // (no prompt ends so)
    return !normal_point_compare(program, normal_walk.from) && typed;
}

static f64 normal_walk_due(void)
{
    f64 due = normal_walk_rests_at(), now = time_now_ms();
    return MIN(due > now ? due : now + WALK_REST_MS, normal_walk.until);
}
