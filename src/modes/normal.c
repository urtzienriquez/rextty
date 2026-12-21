// The text side of NORMAL mode: move through a pane's text, scrollback
// included, with Neovim's keys, select it and yank it to the clipboard.
//
// A block cursor starts on the program's cursor; the view holds still while
// output arrives (normal_on_output), so the text doesn't move under it. Keys work as in Neovim: motions with counts
// (5j, 3w), f/t, %, [[ and ]] between shell prompts, / and ? to search (incremental, every match highlighted),
// v/V/ctrl-v, text objects (iw, a", i(, ip, ...), y with a motion or an object. i (a, I, A) goes to TERMINAL mode.
// On the command typed at the shell's prompt, d, c, x and the rest change it (normal_edit.c).
// Every key can be remapped: rextty.keymap.set("n", lhs, command) (or "v", "o").
//
// Positions are cells of the terminal's whole screen: y counts rows from the
// top of the scrollback. libghostty-vt does the searching, selecting and
// turning a selection into text.

static s32 normal_point_compare(Point a, Point b)
{
    return a.y != b.y ? (a.y < b.y ? -1 : 1) : (a.x > b.x) - (a.x < b.x);
}

// ---------------------------------------------------------------------------
// the commands keys can run

enum
{
    MOTION,
    OBJECT,
    ACTION
};
enum
{
    LINEWISE = 1,
    INCLUSIVE = 2,
    NEEDS_CHAR = 4,
    JUMP = 8,  // (where it starts goes on the jump list, as Neovim's jump-motions)
    MOVES = 16 // an action that only moves about (the view, a search, a selection): one NORMAL command from TERMINAL
               // goes on after it (mode_trip_done), as after a motion
};

typedef enum
{
    // motions
    M_LEFT,
    M_DOWN,
    M_UP,
    M_RIGHT,
    M_WORD,
    M_BIGWORD,
    M_BACK,
    M_BIGBACK,
    M_END,
    M_BIGEND,
    M_BACKEND,
    M_BIGBACKEND,
    M_LINE_START,
    M_FIRST_CHAR,
    M_LINE_END,
    M_TOP,
    M_BOTTOM,
    M_SCREEN_TOP,
    M_SCREEN_MIDDLE,
    M_SCREEN_BOTTOM,
    M_HALF_UP,
    M_HALF_DOWN,
    M_PAGE_UP,
    M_PAGE_DOWN,
    M_FIND,
    M_FIND_BACK,
    M_TILL,
    M_TILL_BACK,
    M_REPEAT_FIND,
    M_REPEAT_FIND_BACK,
    M_MATCH_PAIR,
    M_PREV_PROMPT,
    M_NEXT_PROMPT,
    M_PREV_PARAGRAPH,
    M_NEXT_PARAGRAPH,
    M_PREV_HEADING,
    M_NEXT_HEADING,
    M_SEARCH_NEXT,
    M_SEARCH_PREV,
    M_MARK,
    M_MARK_LINE,
    // text objects
    O_INNER_WORD,
    O_A_WORD,
    O_INNER_BIGWORD,
    O_A_BIGWORD,
    O_INNER_PARAGRAPH,
    O_A_PARAGRAPH,
    O_INNER_DQUOTE,
    O_A_DQUOTE,
    O_INNER_SQUOTE,
    O_A_SQUOTE,
    O_INNER_BACKTICK,
    O_A_BACKTICK,
    O_INNER_PAREN,
    O_A_PAREN,
    O_INNER_BRACKET,
    O_A_BRACKET,
    O_INNER_BRACE,
    O_A_BRACE,
    O_INNER_ANGLE,
    O_A_ANGLE,
    // the rest
    A_SCROLL_UP,
    A_SCROLL_DOWN,
    A_CENTER,
    A_VIEW_TOP,
    A_VIEW_BOTTOM,
    A_SEARCH,
    A_SEARCH_BACK,
    A_SEARCH_WORD,
    A_SEARCH_WORD_BACK,
    A_VISUAL,
    A_VISUAL_LINE,
    A_VISUAL_BLOCK,
    A_OTHER_END,
    A_YANK,
    A_YANK_LINE,
    A_YANK_TO_END,
    A_ESCAPE,
    A_TERMINAL,
    A_OPEN_LINK,
    A_HELP,
    A_HELP_FOLLOW,
    A_HELP_BACK,
    A_MARK,
    A_JUMP_BACK,
    A_JUMP_FORWARD,
    A_HELP_FORWARD,
    // changing the command typed at the shell's prompt (normal_edit.c)
    A_DELETE,
    A_CHANGE,
    A_SWAP_CASE,
    A_LOWER,
    A_UPPER,
    A_LINES,
    A_DELETE_CHAR,
    A_DELETE_BEFORE,
    A_SUBSTITUTE,
    A_SUBSTITUTE_LINE,
    A_CHANGE_TO_END,
    A_DELETE_TO_END,
    A_REPLACE_CHAR,
    A_SWAP_CASE_CHAR,
    A_PUT_AFTER,
    A_PUT_BEFORE,
    A_UNDO,
    A_REDO,
    A_REPEAT,
    A_INSERT,
    A_APPEND,
    A_INSERT_START,
    A_APPEND_END,
    NCMDS
} NormalCommandId;

static const struct
{
    const char *name;
    s32 kind, flags;
    const char *desc;
} normal_commands[NCMDS] = {
    [M_LEFT] = {"left", MOTION, 0, "a character left"},
    [M_DOWN] = {"down", MOTION, LINEWISE, "a line down"},
    [M_UP] = {"up", MOTION, LINEWISE, "a line up"},
    [M_RIGHT] = {"right", MOTION, 0, "a character right"},
    [M_WORD] = {"next-word", MOTION, 0, "the start of the next word"},
    [M_BIGWORD] = {"next-WORD", MOTION, 0, "the start of the next WORD (between spaces)"},
    [M_BACK] = {"previous-word", MOTION, 0, "the start of the word (or the one before)"},
    [M_BIGBACK] = {"previous-WORD", MOTION, 0, "the start of the WORD (or the one before)"},
    [M_END] = {"end-of-word", MOTION, INCLUSIVE, "the end of the word (or the next)"},
    [M_BIGEND] = {"end-of-WORD", MOTION, INCLUSIVE, "the end of the WORD (or the next)"},
    [M_BACKEND] = {"previous-end-of-word", MOTION, INCLUSIVE, "the end of the word before"},
    [M_BIGBACKEND] = {"previous-end-of-WORD", MOTION, INCLUSIVE, "the end of the WORD before"},
    [M_LINE_START] = {"line-start", MOTION, 0, "the start of the line"},
    [M_FIRST_CHAR] = {"first-character", MOTION, 0, "the line's first character that isn't a space"},
    [M_LINE_END] = {"line-end", MOTION, INCLUSIVE, "the end of the line"},
    [M_TOP] = {"top", MOTION, LINEWISE | JUMP, "the top of the scrollback (or line N)"},
    [M_BOTTOM] = {"bottom", MOTION, LINEWISE | JUMP, "the last line (or line N)"},
    [M_SCREEN_TOP] = {"screen-top", MOTION, LINEWISE | JUMP, "the top of the screen"},
    [M_SCREEN_MIDDLE] = {"screen-middle", MOTION, LINEWISE | JUMP, "the middle of the screen"},
    [M_SCREEN_BOTTOM] = {"screen-bottom", MOTION, LINEWISE | JUMP, "the bottom of the screen"},
    [M_HALF_UP] = {"half-page-up", MOTION, LINEWISE, "half a screen up"},
    [M_HALF_DOWN] = {"half-page-down", MOTION, LINEWISE, "half a screen down"},
    [M_PAGE_UP] = {"page-up", MOTION, LINEWISE, "a screen up"},
    [M_PAGE_DOWN] = {"page-down", MOTION, LINEWISE, "a screen down"},
    [M_FIND] = {"find", MOTION, INCLUSIVE | NEEDS_CHAR, "the next CHAR on the line"},
    [M_FIND_BACK] = {"find-backward", MOTION, NEEDS_CHAR, "the CHAR before, on the line"},
    [M_TILL] = {"till", MOTION, INCLUSIVE | NEEDS_CHAR, "just before the next CHAR on the line"},
    [M_TILL_BACK] = {"till-backward", MOTION, NEEDS_CHAR, "just after the CHAR before, on the line"},
    [M_REPEAT_FIND] = {"repeat-find", MOTION, INCLUSIVE, "repeat the last f, F, t or T"},
    [M_REPEAT_FIND_BACK] = {"repeat-find-backward", MOTION, INCLUSIVE, "repeat it the other way"},
    [M_MATCH_PAIR] = {"matching-pair", MOTION, INCLUSIVE | JUMP, "the bracket that matches this one"},
    [M_PREV_PROMPT] = {"previous-prompt", MOTION, LINEWISE | JUMP, "the shell prompt before"},
    [M_NEXT_PROMPT] = {"next-prompt", MOTION, LINEWISE | JUMP, "the next shell prompt"},
    [M_PREV_PARAGRAPH] = {"previous-paragraph", MOTION, JUMP, "the empty line before"},
    [M_NEXT_PARAGRAPH] = {"next-paragraph", MOTION, JUMP, "the next empty line"},
    [M_PREV_HEADING] = {"previous-heading", MOTION, LINEWISE | JUMP, "the heading before (the line after a rule of =)"},
    [M_NEXT_HEADING] = {"next-heading", MOTION, LINEWISE | JUMP, "the next heading (the line after a rule of =)"},
    [M_SEARCH_NEXT] = {"search-next", MOTION, JUMP, "the next match"},
    [M_SEARCH_PREV] = {"search-previous", MOTION, JUMP, "the match before"},
    [M_MARK] = {"goto-mark", MOTION, NEEDS_CHAR | JUMP, "the mark's place (`` : where the last jump came from)"},
    [M_MARK_LINE] = {"goto-mark-line", MOTION, LINEWISE | NEEDS_CHAR | JUMP,
                     "the mark's line, at its first character ('' : where the last jump came from)"},
    [O_INNER_WORD] = {"inner-word", OBJECT, 0, "the word"},
    [O_A_WORD] = {"a-word", OBJECT, 0, "the word and the spaces after it"},
    [O_INNER_BIGWORD] = {"inner-WORD", OBJECT, 0, "the WORD"},
    [O_A_BIGWORD] = {"a-WORD", OBJECT, 0, "the WORD and the spaces after it"},
    [O_INNER_PARAGRAPH] = {"inner-paragraph", OBJECT, LINEWISE, "the lines up to empty ones"},
    [O_A_PARAGRAPH] = {"a-paragraph", OBJECT, LINEWISE, "the paragraph and the empty lines after it"},
    [O_INNER_DQUOTE] = {"inner-\"", OBJECT, 0, "inside \"\""},
    [O_A_DQUOTE] = {"a-\"", OBJECT, 0, "\"\" and inside"},
    [O_INNER_SQUOTE] = {"inner-'", OBJECT, 0, "inside ''"},
    [O_A_SQUOTE] = {"a-'", OBJECT, 0, "'' and inside"},
    [O_INNER_BACKTICK] = {"inner-`", OBJECT, 0, "inside ``"},
    [O_A_BACKTICK] = {"a-`", OBJECT, 0, "`` and inside"},
    [O_INNER_PAREN] = {"inner-(", OBJECT, 0, "inside ()"},
    [O_A_PAREN] = {"a-(", OBJECT, 0, "() and inside"},
    [O_INNER_BRACKET] = {"inner-[", OBJECT, 0, "inside []"},
    [O_A_BRACKET] = {"a-[", OBJECT, 0, "[] and inside"},
    [O_INNER_BRACE] = {"inner-{", OBJECT, 0, "inside {}"},
    [O_A_BRACE] = {"a-{", OBJECT, 0, "{} and inside"},
    [O_INNER_ANGLE] = {"inner-<", OBJECT, 0, "inside <>"},
    [O_A_ANGLE] = {"a-<", OBJECT, 0, "<> and inside"},
    [A_SCROLL_UP] = {"scroll-up", ACTION, MOVES, "the screen a line up"},
    [A_SCROLL_DOWN] = {"scroll-down", ACTION, MOVES, "the screen a line down"},
    [A_CENTER] = {"center", ACTION, MOVES, "the cursor's line in the middle of the screen"},
    [A_VIEW_TOP] = {"view-top", ACTION, MOVES, "the cursor's line at the top of the screen"},
    [A_VIEW_BOTTOM] = {"view-bottom", ACTION, MOVES, "the cursor's line at the bottom of the screen"},
    [A_SEARCH] = {"search", ACTION, MOVES, "search forward"},
    [A_SEARCH_BACK] = {"search-backward", ACTION, MOVES, "search backward"},
    [A_SEARCH_WORD] = {"search-word", ACTION, MOVES, "search for the word under the cursor"},
    [A_SEARCH_WORD_BACK] = {"search-word-backward", ACTION, MOVES, "search backward for the word under the cursor"},
    [A_VISUAL] = {"visual", ACTION, MOVES, "select characters"},
    [A_VISUAL_LINE] = {"visual-line", ACTION, MOVES, "select lines"},
    [A_VISUAL_BLOCK] = {"visual-block", ACTION, MOVES, "select a block"},
    [A_OTHER_END] = {"other-end", ACTION, MOVES, "the cursor to the other end of the selection"},
    [A_YANK] = {"yank", ACTION, 0, "yank the selection (or the motion or text object after)"},
    [A_YANK_LINE] = {"yank-line", ACTION, 0, "yank the line (or the selection's lines)"},
    [A_YANK_TO_END] = {"yank-to-end", ACTION, 0, "yank to the end of the line"},
    [A_ESCAPE] = {"escape", ACTION, 0, "leave the selection (or the search's highlights)"},
    [A_TERMINAL] = {"terminal", ACTION, 0, "TERMINAL mode: type into the program"},
    [A_OPEN_LINK] = {"open-link", ACTION, 0, "open the link under the cursor (:open)"},
    [A_HELP] = {"help", ACTION, 0, "the help for the word under the cursor (:help)"},
    [A_HELP_FOLLOW] = {"help-follow", ACTION, 0, "the help's link under the cursor (else the word's help)"},
    [A_HELP_BACK] = {"help-back", ACTION, 0, "in the help: back to where the last jump came from"},
    [A_HELP_FORWARD] = {"help-forward", ACTION, 0, "in the help: forward again, to where help-back came from"},
    [A_MARK] = {"mark", ACTION, NEEDS_CHAR, "set the mark CHAR here (a-z: this pane's, A-Z: any pane's)"},
    [A_JUMP_BACK] = {"jump-back", ACTION, MOVES, "back to where the last jump came from, in any pane (the jump list)"},
    [A_JUMP_FORWARD] = {"jump-forward", ACTION, MOVES, "forward again on the jump list, to where jump-back came from"},
    [A_DELETE] = {"delete", ACTION, 0, "delete the selection (or the motion or text object after) in the command"},
    [A_CHANGE] = {"change", ACTION, 0, "change the selection (or the motion or text object after) in the command"},
    [A_SWAP_CASE] = {"swap-case", ACTION, 0, "swap the case of the selection (or the motion or object after)"},
    [A_LOWER] = {"lowercase", ACTION, 0, "make the selection (or the motion or object after) lowercase"},
    [A_UPPER] = {"uppercase", ACTION, 0, "make the selection (or the motion or object after) uppercase"},
    [A_LINES] = {"lines", ACTION, 0, "the operator on whole lines (yy, dd, cc, g~~, guu, gUU)"},
    [A_DELETE_CHAR] = {"delete-char", ACTION, 0, "delete the character under the cursor in the command"},
    [A_DELETE_BEFORE] = {"delete-char-before", ACTION, 0, "delete the character before the cursor in the command"},
    [A_SUBSTITUTE] = {"substitute", ACTION, 0, "change the character under the cursor in the command"},
    [A_SUBSTITUTE_LINE] = {"substitute-line", ACTION, 0,
                           "change the command's line (on an old one: put it at the prompt)"},
    [A_CHANGE_TO_END] = {"change-to-end", ACTION, 0, "change the command to the end of its line"},
    [A_DELETE_TO_END] = {"delete-to-end", ACTION, 0, "delete the command to the end of its line"},
    [A_REPLACE_CHAR] = {"replace-char", ACTION, NEEDS_CHAR, "replace the character under the cursor with CHAR"},
    [A_SWAP_CASE_CHAR] = {"swap-case-char", ACTION, 0, "swap the case of the character under the cursor, and go on"},
    [A_PUT_AFTER] = {"put", ACTION, 0, "put what was yanked or deleted after the cursor, in the command"},
    [A_PUT_BEFORE] = {"put-before", ACTION, 0, "put what was yanked or deleted before the cursor, in the command"},
    [A_UNDO] = {"undo", ACTION, 0, "undo the last change of the command"},
    [A_REDO] = {"redo", ACTION, 0, "redo the change undone last"},
    [A_REPEAT] = {"repeat", ACTION, 0, "the last change again, here"},
    [A_INSERT] = {"insert", ACTION, 0, "TERMINAL mode, typing before the cursor (on the command)"},
    [A_APPEND] = {"append", ACTION, 0, "TERMINAL mode, typing after the cursor (on the command)"},
    [A_INSERT_START] = {"insert-start", ACTION, 0, "TERMINAL mode, typing at the start of the command"},
    [A_APPEND_END] = {"append-end", ACTION, 0, "TERMINAL mode, typing at the end of the command"},
};

// ---------------------------------------------------------------------------
// keys -> commands. Modes: n (moving), v (selecting), o (after y, waiting
// for a motion or a text object)

#define NORMAL_MAX_KEYS 6
typedef struct
{
    char modes[4];
    Key keys[NORMAL_MAX_KEYS];
    s32 key_count;
    s32 cmd; // or -1 with lua_ref or command
    s32 lua_ref;
    char *command; // a command line (a pane's own keys only: the others reach Rex's keymap)
    char *desc;
    char pane[96]; // a pane's own key (its block id: |paneplugin|), else empty
} Bind;

static const struct
{
    const char *modes, *lhs;
    NormalCommandId cmd;
} normal_defaults[] = {
    {"nvo", "h", M_LEFT},
    {"nvo", "<Left>", M_LEFT},
    {"nvo", "j", M_DOWN},
    {"nvo", "<Down>", M_DOWN},
    {"nvo", "k", M_UP},
    {"nvo", "<Up>", M_UP},
    {"nvo", "l", M_RIGHT},
    {"nvo", "<Right>", M_RIGHT},
    {"nvo", "w", M_WORD},
    {"nvo", "W", M_BIGWORD},
    {"nvo", "b", M_BACK},
    {"nvo", "B", M_BIGBACK},
    {"nvo", "e", M_END},
    {"nvo", "E", M_BIGEND},
    {"nvo", "ge", M_BACKEND},
    {"nvo", "gE", M_BIGBACKEND},
    {"nvo", "0", M_LINE_START},
    {"nvo", "<Home>", M_LINE_START},
    {"nvo", "^", M_FIRST_CHAR},
    {"nvo", "$", M_LINE_END},
    {"nvo", "<End>", M_LINE_END},
    {"nvo", "gg", M_TOP},
    {"nvo", "G", M_BOTTOM},
    {"nvo", "H", M_SCREEN_TOP},
    {"nvo", "M", M_SCREEN_MIDDLE},
    {"nvo", "L", M_SCREEN_BOTTOM},
    {"nvo", "<C-u>", M_HALF_UP},
    {"nvo", "<C-d>", M_HALF_DOWN},
    {"nvo", "<C-b>", M_PAGE_UP},
    {"nvo", "<C-f>", M_PAGE_DOWN},
    {"nvo", "<PageUp>", M_PAGE_UP},
    {"nvo", "<PageDown>", M_PAGE_DOWN},
    {"nvo", "f", M_FIND},
    {"nvo", "F", M_FIND_BACK},
    {"nvo", "t", M_TILL},
    {"nvo", "T", M_TILL_BACK},
    {"nvo", ";", M_REPEAT_FIND},
    {"nvo", ",", M_REPEAT_FIND_BACK},
    {"nvo", "%", M_MATCH_PAIR},
    {"nvo", "[[", M_PREV_PROMPT},
    {"nvo", "]]", M_NEXT_PROMPT},
    {"nvo", "{", M_PREV_PARAGRAPH},
    {"nvo", "}", M_NEXT_PARAGRAPH},
    {"nvo", "n", M_SEARCH_NEXT},
    {"nvo", "N", M_SEARCH_PREV},
    {"nvo", "`", M_MARK},
    {"nvo", "'", M_MARK_LINE},
    {"vo", "iw", O_INNER_WORD},
    {"vo", "aw", O_A_WORD},
    {"vo", "iW", O_INNER_BIGWORD},
    {"vo", "aW", O_A_BIGWORD},
    {"vo", "ip", O_INNER_PARAGRAPH},
    {"vo", "ap", O_A_PARAGRAPH},
    {"vo", "i\"", O_INNER_DQUOTE},
    {"vo", "a\"", O_A_DQUOTE},
    {"vo", "i'", O_INNER_SQUOTE},
    {"vo", "a'", O_A_SQUOTE},
    {"vo", "i`", O_INNER_BACKTICK},
    {"vo", "a`", O_A_BACKTICK},
    {"vo", "i(", O_INNER_PAREN},
    {"vo", "i)", O_INNER_PAREN},
    {"vo", "ib", O_INNER_PAREN},
    {"vo", "a(", O_A_PAREN},
    {"vo", "a)", O_A_PAREN},
    {"vo", "ab", O_A_PAREN},
    {"vo", "i[", O_INNER_BRACKET},
    {"vo", "i]", O_INNER_BRACKET},
    {"vo", "a[", O_A_BRACKET},
    {"vo", "a]", O_A_BRACKET},
    {"vo", "i{", O_INNER_BRACE},
    {"vo", "i}", O_INNER_BRACE},
    {"vo", "iB", O_INNER_BRACE},
    {"vo", "a{", O_A_BRACE},
    {"vo", "a}", O_A_BRACE},
    {"vo", "aB", O_A_BRACE},
    {"vo", "i<", O_INNER_ANGLE},
    {"vo", "i>", O_INNER_ANGLE},
    {"vo", "a<", O_A_ANGLE},
    {"vo", "a>", O_A_ANGLE},
    {"nv", "<C-y>", A_SCROLL_UP},
    {"nv", "<C-e>", A_SCROLL_DOWN},
    {"nv", "zz", A_CENTER},
    {"nv", "zt", A_VIEW_TOP},
    {"nv", "zb", A_VIEW_BOTTOM},
    {"nv", "/", A_SEARCH},
    {"nv", "?", A_SEARCH_BACK},
    {"nv", "*", A_SEARCH_WORD},
    {"nv", "#", A_SEARCH_WORD_BACK},
    {"nv", "v", A_VISUAL},
    {"nv", "V", A_VISUAL_LINE},
    {"nv", "<C-v>", A_VISUAL_BLOCK},
    {"v", "o", A_OTHER_END},
    {"v", "O", A_OTHER_END},
    {"nv", "y", A_YANK},
    {"v", "<CR>", A_YANK},
    {"o", "y", A_LINES},
    {"nv", "Y", A_YANK_LINE},
    {"nv", "d", A_DELETE},
    {"v", "x", A_DELETE},
    {"nv", "c", A_CHANGE},
    {"v", "s", A_CHANGE},
    {"n", "g~", A_SWAP_CASE},
    {"v", "~", A_SWAP_CASE},
    {"n", "gu", A_LOWER},
    {"v", "u", A_LOWER},
    {"n", "gU", A_UPPER},
    {"v", "U", A_UPPER},
    {"o", "d", A_LINES},
    {"o", "c", A_LINES},
    {"o", "~", A_LINES},
    {"o", "g~", A_LINES},
    {"o", "u", A_LINES},
    {"o", "gu", A_LINES},
    {"o", "U", A_LINES},
    {"o", "gU", A_LINES},
    {"n", "x", A_DELETE_CHAR},
    {"n", "<Del>", A_DELETE_CHAR},
    {"n", "X", A_DELETE_BEFORE},
    {"n", "s", A_SUBSTITUTE},
    {"n", "S", A_SUBSTITUTE_LINE},
    {"n", "C", A_CHANGE_TO_END},
    {"n", "D", A_DELETE_TO_END},
    {"n", "r", A_REPLACE_CHAR},
    {"n", "~", A_SWAP_CASE_CHAR},
    {"n", "p", A_PUT_AFTER},
    {"n", "P", A_PUT_BEFORE},
    {"n", "u", A_UNDO},
    {"n", "<C-r>", A_REDO},
    {"n", ".", A_REPEAT},
    {"nvo", "<Esc>", A_ESCAPE},
    {"nvo", "<C-c>", A_ESCAPE},
    {"nvo", "<C-[>", A_ESCAPE},
    {"n", "m", A_MARK},
    {"n", "<C-o>", A_JUMP_BACK},
    {"n", "<C-i>", A_JUMP_FORWARD},
    {"n", "<Tab>", A_JUMP_FORWARD},
    {"n", "gx", A_OPEN_LINK},
    {"n", "K", A_HELP},
    {"n", "i", A_INSERT},
    {"n", "a", A_APPEND},
    {"n", "I", A_INSERT_START},
    {"n", "A", A_APPEND_END},
};

// the bindings, defaults and the config's, in their own arena
static Arena *normal_binds_arena;
static Bind *normal_binds;
static s32 normal_bind_count, normal_bind_capacity;

// keys as NORMAL mode compares them: what the key types (G, $, %), with ctrl and
// alt; shift only for keys that type nothing (shift+tab)
static Key normal_canonical_key(Key k)
{
    if (k.cp >= 'a' && k.cp <= 'z' && (k.mods & MOD_SHIFT))
    {
        k.cp -= 'a' - 'A', k.mods &= ~MOD_SHIFT;
    }
    else if (k.cp > ' ' && k.cp < 0x110000 && k.cp != KEY_BACKSPACE)
    {
        k.mods &= ~MOD_SHIFT;
    }
    return k;
}

static s32 normal_parse_lhs(const char *s, Key *out, s32 max)
{
    s32 n = 0;
    while (*s)
    {
        if (n == max)
        {
            return -1;
        }
        const char *e = s[0] == '<' ? strchr(s, '>') : NULL;
        if (e && e - s >= 2)
        { // <C-u>, <Esc>, <Space>
            char tok[64];
            u64 len = (u64)(e - s + 1);
            if (len >= sizeof tok)
            {
                return -1;
            }
            memcpy(tok, s, len);
            tok[len] = 0;
            Key k;
            if (!key_parse(tok, &k))
            {
                return -1;
            }
            out[n++] = normal_canonical_key(k);
            s = e + 1;
            continue;
        }
        u8 c = (u8)*s;
        s32 len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        u32 cp = len == 1 ? c : len == 2 ? c & 0x1F : len == 3 ? c & 0x0F : c & 0x07;
        for (s32 i = 1; i < len; i++)
        {
            if (!s[i])
            {
                return -1;
            }
            cp = cp << 6 | ((u8)s[i] & 0x3F);
        }
        out[n++] = (Key){(s32)cp, 0};
        s += len;
    }
    return n;
}

static Bind *normal_bind_add(const char *modes, const Key *keys, s32 n, s32 cmd, s32 lua_ref, const char *desc)
{
    Bind *b = arena_array_push(normal_binds_arena, normal_binds, normal_bind_count, normal_bind_capacity);
    memset(b, 0, sizeof *b);
    snprintf(b->modes, sizeof b->modes, "%s", modes);
    memcpy(b->keys, keys, sizeof *keys * (u64)n);
    b->key_count = n;
    b->cmd = cmd;
    b->lua_ref = lua_ref;
    b->desc = arena_copy_text(normal_binds_arena, desc);
    return b;
}

// a binding of these keys, and of this pane ("": every pane's)
static bool normal_bind_is(const Bind *b, const Key *k, s32 n, const char *pane)
{
    bool same = b->key_count == n && !strcmp(b->pane, pane);
    for (s32 m = 0; same && m < n; m++)
    {
        same = key_eq(b->keys[m], k[m]);
    }
    return same;
}

static void normal_binds_default(void)
{
    if (normal_binds_arena)
    {
        return;
    }
    normal_binds_arena = arena_create(16 * 1024);
    for (u64 i = 0; i < array_count(normal_defaults); i++)
    {
        Key k[NORMAL_MAX_KEYS];
        s32 n = normal_parse_lhs(normal_defaults[i].lhs, k, NORMAL_MAX_KEYS);
        if (n > 0)
        {
            normal_bind_add(normal_defaults[i].modes, k, n, (s32)normal_defaults[i].cmd, 0, NULL);
        }
    }
}

static s32 normal_command_by_name(const char *name)
{
    for (s32 i = 0; i < NCMDS; i++)
    {
        if (!strcmp(normal_commands[i].name, name))
        {
            return i;
        }
    }
    return -1;
}

static bool normal_is_command(const char *name)
{
    return normal_command_by_name(name) >= 0;
}

// these keys of this pane ("": every pane's) away from these modes (every binding of exactly these keys with no
// mode left goes; Lua is alive); true if any had them
static bool normal_bind_drop_modes(const Key *k, s32 n, const char *modes, const char *pane)
{
    s32 j = 0;
    bool any = false;
    for (s32 i = 0; i < normal_bind_count; i++)
    {
        if (normal_bind_is(&normal_binds[i], k, n, pane))
        {
            char left[4] = "";
            s32 nl = 0;
            for (const char *c = normal_binds[i].modes; *c; c++)
            {
                if (!strchr(modes, *c))
                {
                    left[nl++] = *c;
                }
                else
                {
                    any = true;
                }
            }
            left[nl] = 0;
            if (nl)
            {
                snprintf(normal_binds[i].modes, sizeof normal_binds[i].modes, "%s", left);
                normal_binds[j++] = normal_binds[i];
                continue;
            }
            if (normal_binds[i].lua_ref)
            {
                config_unref(normal_binds[i].lua_ref);
            }
        }
        else
        {
            normal_binds[j++] = normal_binds[i];
        }
    }
    normal_bind_count = j;
    return any;
}

static void normal_bind_drop(const Key *k, s32 n)
{ // every pane's binding of exactly these keys (Lua is alive)
    s32 j = 0;
    for (s32 i = 0; i < normal_bind_count; i++)
    {
        if (normal_bind_is(&normal_binds[i], k, n, ""))
        {
            if (normal_binds[i].lua_ref)
            {
                config_unref(normal_binds[i].lua_ref);
            }
        }
        else
        {
            normal_binds[j++] = normal_binds[i];
        }
    }
    normal_bind_count = j;
}

static s32 normal_map_set(const char *lhs, const char *command, s32 lua_ref, const char *desc)
{
    normal_binds_default();
    Key k[NORMAL_MAX_KEYS];
    s32 n = normal_parse_lhs(lhs, k, NORMAL_MAX_KEYS);
    if (n <= 0)
    {
        fail("keymap: can't read the keys %s", lhs);
        return -1;
    }
    s32 cmd = -1;
    if (!lua_ref)
    {
        cmd = normal_command_by_name(command ? command : "");
        if (cmd < 0)
        {
            fail("NORMAL mode has no command %s (:normalcommands lists them)", command ? command : "");
            return -1;
        }
    }
    normal_bind_drop(k, n);
    // an object or a motion works after y and while selecting, the rest where it makes sense
    const char *modes = cmd < 0                               ? "nv"
                        : normal_commands[cmd].kind == OBJECT ? "vo"
                        : normal_commands[cmd].kind == MOTION ? "nvo"
                                                              : "nv";
    normal_bind_add(modes, k, n, cmd, lua_ref, desc);
    return 0;
}

// rextty.keymap.set("n" / "v" / "o", ...): only those modes
static s32 normal_map_set_modes(const char *modes, const char *lhs, const char *command, s32 lua_ref, const char *desc)
{
    normal_binds_default();
    Key k[NORMAL_MAX_KEYS];
    s32 n = normal_parse_lhs(lhs, k, NORMAL_MAX_KEYS);
    if (n <= 0)
    {
        fail("can't read the keys %s", lhs);
        return -1;
    }
    s32 cmd = -1;
    if (!lua_ref)
    {
        cmd = normal_command_by_name(command ? command : "");
        if (cmd < 0)
        {
            fail("NORMAL mode has no command %s (:normalcommands lists them)", command ? command : "");
            return -1;
        }
    }
    normal_bind_drop_modes(k, n, modes, "");
    normal_bind_add(modes, k, n, cmd, lua_ref, desc);
    return 0;
}

static bool normal_map_del_modes(const char *modes, const char *lhs)
{
    normal_binds_default();
    Key k[NORMAL_MAX_KEYS];
    s32 n = normal_parse_lhs(lhs, k, NORMAL_MAX_KEYS);
    return n > 0 && normal_bind_drop_modes(k, n, modes, "");
}

// A pane's own key (rextty.keymap.set's opts.pane, |paneplugin|): in that pane, it comes before every other key of
// NORMAL mode, Rex's keymap's included. rhs: a NORMAL command, else a command line; or lua_ref.
static s32 normal_map_set_pane(const char *pane, const char *modes, const char *lhs, const char *rhs, s32 lua_ref,
                               const char *desc)
{
    normal_binds_default();
    Key k[NORMAL_MAX_KEYS];
    s32 n = normal_parse_lhs(lhs, k, NORMAL_MAX_KEYS);
    if (n <= 0)
    {
        fail("can't read the keys %s", lhs);
        return -1;
    }
    s32 cmd = lua_ref ? -1 : normal_command_by_name(rhs ? rhs : "");
    const char *line = rhs && cmd < 0 && !lua_ref ? rhs + strspn(rhs, ": ") : NULL;
    if (!lua_ref && cmd < 0 && !*line)
    {
        fail("the right side is a command line, a NORMAL command or a function");
        return -1;
    }
    if (line && strcmp(modes, "n"))
    {
        fail("in mode %s, the right side is a NORMAL command (:normalcommands) or a function", modes);
        return -1;
    }
    normal_bind_drop_modes(k, n, modes, pane);
    Bind *b = normal_bind_add(modes, k, n, cmd, lua_ref, desc);
    copy_text(b->pane, sizeof b->pane, pane);
    b->command = line ? arena_copy_text(normal_binds_arena, line) : NULL;
    return 0;
}

static bool normal_map_del_pane(const char *pane, const char *modes, const char *lhs)
{
    normal_binds_default();
    Key k[NORMAL_MAX_KEYS];
    s32 n = normal_parse_lhs(lhs, k, NORMAL_MAX_KEYS);
    return n > 0 && normal_bind_drop_modes(k, n, modes, pane);
}

// every key of the pane goes (its panetype changed, or it closed)
static void normal_map_clear_pane(const char *pane)
{
    s32 j = 0;
    for (s32 i = 0; i < normal_bind_count; i++)
    {
        if (strcmp(normal_binds[i].pane, pane))
        {
            normal_binds[j++] = normal_binds[i];
        }
        else if (normal_binds[i].lua_ref)
        {
            config_unref(normal_binds[i].lua_ref);
        }
    }
    normal_bind_count = j;
}

static void normal_binds_free(void)
{ // (Lua functions go with the Lua state)
    arena_release(normal_binds_arena);
    normal_binds_arena = NULL;
    normal_binds = NULL;
    normal_bind_count = normal_bind_capacity = 0;
}

static void normal_map_clear(void)
{
    normal_binds_free();
} // (the normal_defaults come back when needed)

static s32 normal_command_count(void)
{
    return NCMDS;
}

static const char *normal_command(s32 i, const char **desc)
{
    if (i < 0 || i >= NCMDS)
    {
        return NULL;
    }
    if (desc)
    {
        *desc = normal_commands[i].desc;
    }
    return normal_commands[i].name;
}
