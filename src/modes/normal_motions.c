// Motions (where the cursor goes, count times), text objects (a range around the cursor), and yanking.

static Point normal_word_forward(Point p, bool big)
{
    s32 c = normal_class(p, big);
    Point t = p;
    if (c) // (the rest of this word)
    {
        while (normal_step_forward(&t) && normal_class(t, big) == c && t.y == p.y)
        {
        }
    }
    else
    {
        t = p;
    }
    Point last = t;
    while (normal_class(t, big) == 0)
    { // (the spaces after it, rows included)
        last = t;
        if (!normal_step_forward(&t))
        {
            return last;
        }
        if (t.y != last.y && normal_empty_row(last.y) && last.y != p.y)
        {
            return last; // (an empty line is a word)
        }
    }
    return t;
}

static Point normal_word_back(Point p, bool big)
{
    Point t = p;
    if (!normal_back(&t))
    {
        return p;
    }
    while (normal_class(t, big) == 0)
    {
        if (normal_empty_row(t.y) && t.y != p.y)
        {
            return (Point){0, t.y};
        }
        if (!normal_back(&t))
        {
            return t;
        }
    }
    s32 c = normal_class(t, big);
    Point s = t;
    while (normal_back(&s) && s.y == t.y && normal_class(s, big) == c)
    {
        t = s;
    }
    return t;
}

static Point normal_word_end(Point p, bool big)
{
    Point t = p;
    if (!normal_step_forward(&t))
    {
        return p;
    }
    while (normal_class(t, big) == 0)
    {
        if (!normal_step_forward(&t))
        {
            return t;
        }
    }
    s32 c = normal_class(t, big);
    Point s = t;
    while (normal_step_forward(&s) && s.y == t.y && normal_class(s, big) == c)
    {
        t = s;
    }
    return t;
}

static Point normal_word_back_end(Point p, bool big)
{
    Point t = p;
    s32 c = normal_class(t, big);
    if (c)
    {
        while (normal_class(t, big) == c)
        {
            if (!normal_back(&t))
            {
                return t;
            }
        }
    }
    while (normal_class(t, big) == 0 && !(t.y < p.y && t.x == 0 && normal_empty_row(t.y)))
    { // (an empty line is a word, as Neovim's)
        if (!normal_back(&t))
        {
            return t;
        }
    }
    return t;
}

static s32 normal_find_in_row(Point p, s32 cmd, u32 ch, s32 count, bool again)
{
    s32 x = p.x;
    bool forward = cmd == M_FIND || cmd == M_TILL;
    bool till = cmd == M_TILL || cmd == M_TILL_BACK;
    if (!normal_load_row(p.y))
    {
        return -1;
    }
    s32 w = MIN(normal_width, MAX_ROW_CELLS);
    for (s32 k = 0; k < count; k++)
    {
        s32 start = x + (forward ? 1 : -1);
        if (till && again && k == 0 && count == 1)
        {
            start += forward ? 1 : -1; // (; from just before a match: the next one)
        }
        s32 found = -1;
        if (!forward)
        {
            start = MIN(start, w - 1); // (a cursor past the row text kept: rows wider than that)
        }
        for (s32 i = start; forward ? i < w : i >= 0; i += forward ? 1 : -1)
        {
            if (normal_row_text.cp[i] == ch && !normal_row_text.tail[i])
            {
                found = i;
                break;
            }
        }
        if (found < 0)
        {
            return -1;
        }
        x = found;
    }
    if (till)
    {
        x += forward ? -1 : 1;
    }
    return x;
}

static const char *normal_pairs = "()[]{}<>";

static bool normal_match_pair(Point p, Point *out)
{
    // the bracket under the cursor, or the first one after it on the line
    s32 w = MIN(normal_width, MAX_ROW_CELLS);
    const char *k = NULL;
    for (s32 x = p.x; x < w && !k; x++)
    {
        u32 c = normal_codepoint_at((Point){x, p.y});
        if (c && c < 128 && strchr(normal_pairs, (s32)c))
        {
            k = strchr(normal_pairs, (s32)c), p.x = x;
        }
    }
    if (!k)
    {
        return false;
    }
    s32 i = (s32)(k - normal_pairs);
    bool open = i % 2 == 0;
    u32 me = (u32)normal_pairs[i], other = (u32)normal_pairs[open ? i + 1 : i - 1];
    s32 depth = 0;
    Point t = p;
    for (s32 steps = 0; steps < 200000; steps++)
    {
        u32 c = normal_codepoint_at(t);
        if (c == me)
        {
            depth++;
        }
        else if (c == other && --depth == 0)
        {
            *out = t;
            return true;
        }
        if (!(open ? normal_step_forward(&t) : normal_back(&t)))
        {
            break;
        }
    }
    return false;
}

static s32 normal_prompt_row(s32 y, s32 dir)
{ // the next row (going dir) a prompt starts on, or -1
    for (s32 r = y + dir; r >= 0 && r < normal_rows; r += dir)
    {
        if (normal_row_semantic(r) == GHOSTTY_ROW_SEMANTIC_PROMPT)
        {
            return r;
        }
    }
    return -1;
}

static s32 normal_paragraph_row(s32 y, s32 dir)
{
    s32 r = y;
    while (normal_empty_row(y) && r + dir >= 0 && r + dir < normal_rows && normal_empty_row(r + dir))
    {
        r += dir; // (out of these empty lines)
    }
    while (r + dir >= 0 && r + dir < normal_rows && !normal_empty_row(r + dir))
    {
        r += dir;
    }
    return MIN(MAX(r + dir, 0), normal_rows - 1);
}

// a rule between the help's sections: = and nothing else (a rule wider than the pane wraps into more of them)
static bool normal_rule_row(s32 y)
{
    if (!normal_load_row(y))
    {
        return false;
    }
    s32 rules = 0;
    for (s32 x = 0; x < normal_width && x < MAX_ROW_CELLS; x++)
    {
        u32 cp = normal_row_text.cp[x];
        if (cp == '=')
        {
            rules++;
        }
        else if (cp && cp != ' ')
        {
            return false;
        }
    }
    return rules >= 10;
}

// the next heading from y in this direction (-1: none): a line after a rule, as the help's (|help-keys|)
static s32 normal_heading_row(s32 y, s32 dir)
{
    for (s32 r = y + dir; r > 0 && r < normal_rows; r += dir)
    {
        if (!normal_rule_row(r) && !normal_empty_row(r) && normal_rule_row(r - 1))
        {
            return r;
        }
    }
    return -1;
}

static bool normal_any_prompts(void)
{
    for (s32 r = 0; r < normal_rows; r++)
    {
        if (normal_row_semantic(r) != GHOSTTY_ROW_SEMANTIC_NONE)
        {
            return true;
        }
    }
    return false;
}

// a move or an object that goes by the prompts found none: true, and a message, if the shell marks none at all
static bool normal_say_no_prompts(void)
{
    if (normal_any_prompts())
    {
        return false;
    }
    notify(true, "no prompt marks: the shell needs shell integration (OSC 133)");
    return true;
}

// a motion from p; false if it can't move (then nothing happens)
static bool normal_motion(s32 cmd, Point p, s32 count, u32 ch, Point *out)
{
    bool has_count = count > 0;
    if (count < 1)
    {
        count = 1;
    }
    Point t = p;
    s32 first, last; // (the rows of the view that the window shows)
    viewport_visible(normal_pane, &first, &last);
    last = MIN(last, (s32)view_len - 1);
    s32 shown = last - first + 1, half = MAX(shown / 2, 1), page = MAX(shown, 2) - 1;
    switch (cmd)
    {
        case M_LEFT:
            t.x = MAX(p.x - count, 0);
            break;
        case M_RIGHT:
            t.x = MIN(p.x + count, normal_width - 1);
            if (t.x + 1 < normal_width && normal_is_tail(t))
            {
                t.x++; // (past a wide character's second half: the clamp would take it back to where it was)
            }
            break;
        case M_DOWN:
            t.y = MIN(p.y + count, normal_rows - 1);
            break;
        case M_UP:
            t.y = MAX(p.y - count, 0);
            break;
        case M_WORD:
        case M_BIGWORD:
            for (s32 i = 0; i < count; i++)
            {
                t = normal_word_forward(t, cmd == M_BIGWORD);
            }
            break;
        case M_BACK:
        case M_BIGBACK:
            for (s32 i = 0; i < count; i++)
            {
                t = normal_word_back(t, cmd == M_BIGBACK);
            }
            break;
        case M_END:
        case M_BIGEND:
            for (s32 i = 0; i < count; i++)
            {
                t = normal_word_end(t, cmd == M_BIGEND);
            }
            break;
        case M_BACKEND:
        case M_BIGBACKEND:
            for (s32 i = 0; i < count; i++)
            {
                t = normal_word_back_end(t, cmd == M_BIGBACKEND);
            }
            break;
        case M_LINE_START:
            t.x = 0;
            break;
        case M_FIRST_CHAR:
            t.x = normal_first_char(p.y);
            break;
        case M_LINE_END:
            t.y = MIN(p.y + count - 1, normal_rows - 1);
            t.x = normal_line_end(t.y);
            break;
        case M_TOP:
            t.y = has_count ? MIN(count - 1, normal_rows - 1) : 0;
            t.x = normal_first_char(t.y);
            break;
        case M_BOTTOM:
            if (has_count)
            {
                t.y = MIN(count - 1, normal_rows - 1);
            }
            else
            {
                t.y = normal_last_line();
            }
            t.x = normal_first_char(t.y);
            break;
        case M_SCREEN_TOP:
            t.y = (s32)view_off + first + (has_count ? count - 1 : 0);
            t.x = normal_first_char(t.y);
            break;
        case M_SCREEN_MIDDLE:
            t.y = (s32)view_off + first + shown / 2;
            t.x = normal_first_char(t.y);
            break;
        case M_SCREEN_BOTTOM:
            t.y = (s32)view_off + last + 1 - (has_count ? count : 1);
            t.x = normal_first_char(t.y);
            break;
        case M_HALF_UP:
        case M_HALF_DOWN:
        case M_PAGE_UP:
        case M_PAGE_DOWN: {
            s32 d = (cmd == M_HALF_UP || cmd == M_HALF_DOWN ? half : page) * count;
            if (cmd == M_HALF_UP || cmd == M_PAGE_UP)
            {
                d = -d;
            }
            t.y = MIN(MAX(p.y + d, 0), normal_rows - 1);
            // the screen moves with it, as in Neovim
            s64 off = (s64)view_off + d;
            off = MAX(off, 0);
            normal_scroll_to((u64)off);
            break;
        }
        case M_FIND:
        case M_FIND_BACK:
        case M_TILL:
        case M_TILL_BACK:
        case M_REPEAT_FIND:
        case M_REPEAT_FIND_BACK: {
            s32 c = cmd;
            if (cmd == M_REPEAT_FIND || cmd == M_REPEAT_FIND_BACK)
            {
                if (normal_state.last_find < 0)
                {
                    return false;
                }
                c = normal_state.last_find, ch = normal_state.last_find_ch;
                if (cmd == M_REPEAT_FIND_BACK)
                {
                    c = c == M_FIND ? M_FIND_BACK : c == M_FIND_BACK ? M_FIND : c == M_TILL ? M_TILL_BACK : M_TILL;
                }
            }
            else
            {
                normal_state.last_find = cmd, normal_state.last_find_ch = ch;
            }
            s32 x = normal_find_in_row(p, c, ch, count, c != cmd);
            if (x < 0)
            {
                return false;
            }
            t.x = x;
            break;
        }
        case M_MATCH_PAIR:
            if (!normal_match_pair(p, &t))
            {
                return false;
            }
            break;
        case M_PREV_PROMPT:
        case M_NEXT_PROMPT: {
            s32 r = p.y;
            for (s32 i = 0; i < count; i++)
            {
                s32 n = normal_prompt_row(r, cmd == M_PREV_PROMPT ? -1 : 1);
                if (n < 0)
                {
                    break;
                }
                r = n;
            }
            if (r == p.y)
            {
                normal_say_no_prompts();
                return false;
            }
            t = (Point){0, r};
            break;
        }
        case M_PREV_PARAGRAPH:
        case M_NEXT_PARAGRAPH:
            for (s32 i = 0; i < count; i++)
            {
                t.y = normal_paragraph_row(t.y, cmd == M_PREV_PARAGRAPH ? -1 : 1);
            }
            t.x = 0;
            if (cmd == M_NEXT_PARAGRAPH && !normal_empty_row(t.y))
            { // (the text ends without an empty line: its last character, and an operator takes it too)
                t.x = normal_line_end(t.y) + (normal_state.op != OP_NONE);
            }
            break;
        case M_PREV_HEADING:
        case M_NEXT_HEADING: {
            s32 r = p.y;
            for (s32 i = 0; i < count; i++)
            {
                s32 next = normal_heading_row(r, cmd == M_PREV_HEADING ? -1 : 1);
                if (next < 0)
                {
                    break;
                }
                r = next;
            }
            if (r == p.y)
            {
                return false;
            }
            t = (Point){normal_first_char(r), r};
            break;
        }
        case M_SEARCH_NEXT:
        case M_SEARCH_PREV: {
            if (!normal_has_matches())
            {
                notify(true, normal_state.search ? "no matches" : "no search yet: / or ?");
                return false;
            }
            bool backward = (cmd == M_SEARCH_PREV) != normal_state.search_back;
            if (!normal_state.match_more)
            { // (99999n: round and round is the same)
                count = (count - 1) % normal_state.match_count + 1;
            }
            t = p;
            f64 until = time_now_ms() + SEARCH_COUNT_MS;
            for (s32 i = 0; i < count && (i == 0 || time_now_ms() < until); i++)
            {
                if (!normal_match_from(t, backward, &t, &normal_state.cur_match))
                {
                    return false;
                }
            }
            if (normal_point_compare(t, p) * (backward ? -1 : 1) <= 0)
            {
                notify(false, backward ? "search hit the top, continuing at the bottom"
                                       : "search hit the bottom, continuing at the top");
            }
            normal_pane->redraw = true;
            break;
        }
        case M_MARK:
        case M_MARK_LINE:
            switch (mark_where(ch, &t))
            {
                case MARK_UNSET:
                    notify(true, "mark not set: %c", ch < 0x80 ? (char)ch : '?');
                    return false;
                case MARK_ELSEWHERE: // (another pane: a jump there, not a motion; y can't reach it, as in Neovim)
                    if (normal_state.op)
                    {
                        notify(true, "mark %c is in another window", (char)ch);
                    }
                    else
                    {
                        clear_error();
                        if (mark_go(ch, cmd == M_MARK_LINE))
                        {
                            notify_failure(NULL);
                        }
                    }
                    return false;
                case MARK_HERE:
                    break;
            }
            if (cmd == M_MARK_LINE)
            {
                t.x = normal_first_char(t.y);
            }
            break;
        default:
            return false;
    }
    normal_clamp(&t);
    *out = t;
    return true;
}

// ---------------------------------------------------------------------------
// text objects: a range around the cursor

#define NORMAL_NO_COMMAND "no command above in the scrollback" // (long output pushes its command out)

// a row of the shell's prompt or of the command typed at it
static bool normal_row_is_command(s32 y)
{
    if (!normal_load_row(y))
    {
        return false;
    }
    bool is_command = normal_row_text.sem != GHOSTTY_ROW_SEMANTIC_NONE || normal_row_text.starts_prompt;
    for (s32 x = 0; x < MIN(normal_width, MAX_ROW_CELLS) && !is_command; x++)
    {
        is_command = normal_row_text.input[x]; // (a line after a typed newline: only its cells say so)
    }
    return is_command;
}

// The command that row y is of: the row its prompt starts on, and its output's rows (first > last: it printed nothing).
// On the prompt that waits for a command, the command before it. False: no prompt above, which a message says.
static bool normal_command_at(s32 y, s32 *prompt, s32 *first, s32 *last)
{
    bool on_prompt = normal_load_row(y) && normal_row_text.sem == GHOSTTY_ROW_SEMANTIC_PROMPT;
    *prompt = on_prompt ? y : normal_prompt_row(y, -1);
    for (s32 pass = 0; pass < 2 && *prompt >= 0; pass++)
    {
        s32 next = normal_prompt_row(*prompt, 1);
        *last = next < 0 ? normal_last_line() : next - 1;
        *first = *prompt + 1;
        while (*first <= *last && (normal_row_is_command(*first) ||
                                   (normal_empty_row(*first) && *first < *last && normal_row_is_command(*first + 1))))
        { // (an empty line in a command of several is part of it)
            (*first)++;
        }
        while (*last >= *first && normal_empty_row(*last))
        {
            (*last)--;
        }
        s32 before = next < 0 && *first > *last ? normal_prompt_row(*prompt, -1) : -1;
        if (before < 0)
        {
            return true;
        }
        *prompt = before;
    }
    if (!normal_say_no_prompts())
    {
        notify(false, NORMAL_NO_COMMAND);
    }
    return false;
}

static bool normal_object(s32 cmd, Point p, Point *a, Point *b, bool *linewise)
{
    *linewise = normal_commands[cmd].flags & LINEWISE;
    switch (cmd)
    {
        case O_INNER_WORD:
        case O_A_WORD:
        case O_INNER_BIGWORD:
        case O_A_BIGWORD: {
            bool big = cmd == O_INNER_BIGWORD || cmd == O_A_BIGWORD;
            s32 c = normal_class(p, big);
            Point s = p, e = p, t = p;
            while (normal_back(&t) && t.y == p.y && normal_class(t, big) == c)
            {
                s = t;
            }
            t = p;
            while (normal_step_forward(&t) && t.y == p.y && normal_class(t, big) == c)
            {
                e = t;
            }
            if (cmd == O_A_WORD || cmd == O_A_BIGWORD)
            { // and the spaces after (or before, at the end)
                Point e2 = e;
                t = e;
                while (normal_step_forward(&t) && t.y == p.y && normal_class(t, big) == 0 &&
                       t.x <= normal_line_end(p.y))
                {
                    e2 = t;
                }
                if (normal_point_compare(e2, e) == 0)
                {
                    t = s;
                    while (normal_back(&t) && t.y == p.y && normal_class(t, big) == 0)
                    {
                        s = t;
                    }
                }
                e = e2;
            }
            *a = s, *b = e;
            return true;
        }
        case O_INNER_PARAGRAPH:
        case O_A_PARAGRAPH: {
            bool emp = normal_empty_row(p.y);
            s32 s = p.y, e = p.y;
            while (s > 0 && normal_empty_row(s - 1) == emp)
            {
                s--;
            }
            while (e + 1 < normal_rows && normal_empty_row(e + 1) == emp)
            {
                e++;
            }
            if (cmd == O_A_PARAGRAPH)
            {
                while (e + 1 < normal_rows && normal_empty_row(e + 1) != emp)
                {
                    e++;
                }
            }
            *a = (Point){0, s}, *b = (Point){normal_width - 1, e};
            return true;
        }
        case O_INNER_OUTPUT:
        case O_AN_OUTPUT: {
            s32 prompt, first, last;
            if (!normal_command_at(p.y, &prompt, &first, &last))
            {
                return false;
            }
            if (cmd == O_INNER_OUTPUT && first > last)
            {
                bool waits = normal_prompt_row(prompt, 1) < 0; // (the only prompt: no command was run before it)
                notify(false, waits ? NORMAL_NO_COMMAND : "the command printed nothing");
                return false;
            }
            *a = (Point){0, cmd == O_INNER_OUTPUT ? first : prompt};
            *b = (Point){normal_width - 1, MAX(last, first - 1)};
            return true;
        }
        case O_INNER_DQUOTE:
        case O_A_DQUOTE:
        case O_INNER_SQUOTE:
        case O_A_SQUOTE:
        case O_INNER_BACKTICK:
        case O_A_BACKTICK: {
            u32 q = cmd <= O_A_DQUOTE ? '"' : cmd <= O_A_SQUOTE ? '\'' : '`';
            bool inner = cmd == O_INNER_DQUOTE || cmd == O_INNER_SQUOTE || cmd == O_INNER_BACKTICK;
            if (!normal_load_row(p.y))
            {
                return false;
            }
            s32 w = MIN(normal_width, MAX_ROW_CELLS), qs[256], n = 0;
            for (s32 x = 0; x < w && n < 256; x++)
            {
                if (normal_row_text.cp[x] == q)
                {
                    qs[n++] = x;
                }
            }
            for (s32 i = 0; i + 1 < n; i += 2) // (pairs from the start of the line, as Neovim does)
            {
                if ((p.x >= qs[i] && p.x <= qs[i + 1]) || p.x < qs[i])
                {
                    *a = (Point){inner ? qs[i] + 1 : qs[i], p.y}, *b = (Point){inner ? qs[i + 1] - 1 : qs[i + 1], p.y};
                    return inner ? qs[i + 1] > qs[i] + 1 : true;
                }
            }
            return false;
        }
        default: { // brackets, across lines
            s32 i = cmd <= O_A_PAREN ? 0 : cmd <= O_A_BRACKET ? 2 : cmd <= O_A_BRACE ? 4 : 6;
            bool inner = cmd == O_INNER_PAREN || cmd == O_INNER_BRACKET || cmd == O_INNER_BRACE || cmd == O_INNER_ANGLE;
            u32 open = (u32)normal_pairs[i], close = (u32)normal_pairs[i + 1];
            Point s = p, e = p;
            u32 here = normal_codepoint_at(p);
            if (here == close)
            { // (on the closing one: its partner)
                if (!normal_match_pair(p, &s))
                {
                    return false;
                }
            }
            else if (here != open)
            { // (look back for the open bracket this is inside)
                s32 depth = 0, steps = 0;
                for (;;)
                {
                    if (!normal_back(&s) || ++steps > 200000)
                    {
                        return false;
                    }
                    u32 c = normal_codepoint_at(s);
                    if (c == close)
                    {
                        depth++;
                    }
                    else if (c == open && depth-- == 0)
                    {
                        break;
                    }
                }
            }
            if (!normal_match_pair(s, &e) || normal_point_compare(e, p) < 0)
            {
                return false;
            }
            if (inner)
            {
                if (!normal_step_forward(&s) || !normal_back(&e) || normal_point_compare(s, e) > 0)
                {
                    return false;
                }
            }
            *a = s, *b = e;
            return true;
        }
    }
}

// ---------------------------------------------------------------------------
// yanking

// '< and '>, as Neovim's: the start and the end of the selection, as it ends
static void normal_visual_marks(void)
{
    if (!normal_state.vmode)
    {
        return;
    }
    bool before = normal_point_compare(normal_state.anchor, normal_state.cur) <= 0;
    mark_set_at('<', normal_pane, before ? normal_state.anchor : normal_state.cur);
    mark_set_at('>', normal_pane, before ? normal_state.cur : normal_state.anchor);
    normal_pane->visual_mode = normal_state.vmode;
    normal_pane->visual_to_end = normal_block_to_end();
}

static void normal_yank_range(Point a, Point b, s32 mode)
{
    GhosttySelection sel;
    if (!normal_make_selection(a, b, mode, &sel))
    {
        return;
    }
    u64 n = 0;
    ArenaTemp scratch = scratch_begin(NULL);
    char *text = normal_selection_text(scratch.arena, normal_term, &sel, &n);
    Point first = normal_point_compare(a, b) <= 0 ? a : b, last = normal_point_compare(a, b) <= 0 ? b : a;
    if (mode == V_CHAR && (last.x < normal_line_end(last.y) || (normal_load_row(last.y) && normal_row_text.wrap)))
    { // (libghostty leaves out the blanks at the end: these have text after them, as yw's)
        u64 blank_count = 0;
        for (Point at = last; normal_point_compare(at, first) >= 0 && normal_is_blank(normal_codepoint_at(at)) &&
                              !normal_row_text.tail[at.x];)
        {
            blank_count++;
            if (!at.x && !(at.y > 0 && normal_load_row(at.y - 1) && normal_row_text.wrap))
            {
                break; // (the line's start)
            }
            at = at.x ? (Point){at.x - 1, at.y} : (Point){normal_width - 1, at.y - 1};
        }
        char *whole = arena_push(scratch.arena, n + blank_count + 1);
        memcpy(whole, text ? text : "", n);
        while (n && whole[n - 1] == ' ')
        {
            n--;
        }
        memset(whole + n, ' ', blank_count);
        text = whole, n += blank_count;
    }
    if (!text || !n)
    {
        notify(true, "nothing to yank");
        scratch_end(scratch);
        return;
    }
    frontend_set_clipboard(text, n);
    normal_state.register_text.len = 0; // (p and P put it in the shell's command line)
    buffer_append(&normal_state.register_text, text, n);
    normal_state.register_lines = mode == V_LINE;
    { // '[ and '], as Neovim's: the start and the end of what was yanked
        bool before = normal_point_compare(a, b) <= 0;
        mark_set_at('[', normal_pane, before ? a : b);
        mark_set_at(']', normal_pane, before ? b : a);
    }
    if (app.opt.yank_highlight_ms > 0)
    {
        bool swap = mode != V_BLOCK && normal_point_compare(a, b) > 0;
        normal_state.yank_start = swap ? b : a, normal_state.yank_end = swap ? a : b;
        normal_state.yank_mode = mode;
        normal_state.yank_to_end = mode == V_BLOCK && normal_block_to_end();
        normal_state.yank_until = time_now_ms() + app.opt.yank_highlight_ms;
        normal_state.yank_gen = normal_state.gen;
        normal_pane->dirty = normal_pane->redraw = true; // (all of it: libghostty marks no row changed)
    }
    s32 lines = 1;
    for (u64 i = 0; i < n; i++)
    {
        lines += text[i] == '\n';
    }
    if (lines > 1)
    {
        notify(false, "yanked %d lines", lines);
    }
    else
    {
        notify(false, "yanked %" PRIu64 " characters", n);
    }
    scratch_end(scratch);
    tutor_note("yanked");
}

static void normal_after_yank(Point start)
{
    if (app.opt.yank_enters_terminal || normal_state.by_wheel)
    {
        mode_set(MODE_TERMINAL);
        return;
    }
    normal_visual_marks();
    normal_state.vmode = V_NONE;
    normal_state.cur = start;
    normal_update_selection();
}

// The word under NORMAL mode's cursor (big: the WORD, between spaces), into out. False on a space.
static bool normal_word_under_cursor(bool big, char *out, u64 n)
{
    Point a, b;
    bool linewise;
    out[0] = 0;
    if (!normal_object(big ? O_INNER_BIGWORD : O_INNER_WORD, normal_state.cur, &a, &b, &linewise) || a.y != b.y ||
        normal_class(normal_state.cur, big) == 0 || !normal_load_row(a.y))
    {
        return false;
    }
    u64 used = 0;
    for (s32 x = a.x; x <= b.x && x < MAX_ROW_CELLS; x++)
    {
        u32 cp = normal_row_text.cp[x];
        char bytes[4];
        s32 size = normal_row_text.tail[x] ? 0 : utf8_encode(cp ? cp : ' ', bytes);
        if (used + (u64)size + 1 > n)
        {
            break;
        }
        memcpy(out + used, bytes, (u64)size);
        used += (u64)size;
    }
    out[used] = 0;
    return used > 0;
}
