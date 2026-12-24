// What the rest of rextty uses from picker.c (the file says what it does).
#ifndef REXTTY_UI_PICKER_H
#define REXTTY_UI_PICKER_H

// the minibuffer, at the bottom of the screen like Emacs's or Neovim's command
// line. Everything you type or answer goes there: choosing one of a list
// (fuzzy), a line of text (with completion and history), a y/n question.
//
// Callbacks get the open minibuffer's context: a copy of what picker_open() was given.
typedef void (*PickDone)(void *context, s32 idx, const char *query, const char *key);
// input with completion: add the choices for the word at the cursor with
// picker_complete_add(), return where that word starts
typedef u64 (*CompleteFn)(void *context, const char *line, u64 cur);

enum
{
    PICKER_CONTEXT_SIZE = 1024
};

enum
{
    PICKER_MAX_KEYS = 6
};

// a key of one list's own, and what it does there: what <F1> shows
typedef struct
{
    const char *key, *does; // "<C-x>", "close it" (they outlive the minibuffer: literals)
} PickerKey;

typedef struct
{
    const char *prompt; // "session "
    const char *note;   // something to know about the list, shown dim on the right (what its keys do is in `keys`)
    const char *badge;  // a list: a description that starts with this word shows it bold, in the `ok` colour
    // a list: a line above the choices that can't be chosen: where you are (the current buffer, session...), so that
    // the first choice, chosen at the start, is where you were before
    const char *header;
    const char *titles; // a list in columns: their names, above everything (picker_align)
    // keys that end it, given to `done` as written here; "<CR>" only says what enter does (given as NULL)
    PickerKey keys[PICKER_MAX_KEYS];
    bool keep_order; // filter only: don't sort by how well they match
    // a line of text instead of a choice (done gets idx -1 and the text)
    bool input;
    bool confirm;                                     // a y/n question: the first key answers ("y" or cancelled)
    const char *initial;                              // the text to start with
    CompleteFn complete;                              // choices for the word at the cursor (tab cycles through them)
    void (*changed)(void *context, const char *text); // after every edit (incremental search)
    void (*moved)(void *context, s32 idx);            // a list: another item is chosen, by a move or by typing
    s32 selected;                                     // a list in keep_order: the item chosen at the start
    const char *history;                              // up/down go through earlier lines with this name
    const char *refresh; // a list: the command that makes it, run again when Rex says it changed (picker_refresh)
    Arena *arena; // the minibuffer's from now on: released when it ends, after done (the context may point into it)
} PickerOptions;
// A list in columns. A row is its cells, each put with picker_cell (text from elsewhere is safe there), and
// picker_align pads them (in place, into the arena), leaving out a column that is empty in every row; the last one has
// the room left. titles: the columns' names, cells too ("#\tname": empty for one that says itself); returned as the
// rows are.
static void picker_cell(Buffer *row, const char *text);
static char *picker_align(Arena *arena, const char **rows, s32 count, const char *titles);
typedef struct
{
    bool on, dirty;
    char prompt[96], note[200];
    PickerKey keys[PICKER_MAX_KEYS]; // PickerOptions.keys
    bool help;                       // <F1>: its keys are shown
    char badge[32];                  // PickerOptions.badge
    char refresh[32];                // PickerOptions.refresh
    bool refresh_due;                // what it lists changed: made again in the next tick
    bool keep_order, input, confirm;
    CompleteFn complete;
    void (*changed)(void *context, const char *text);
    void (*moved)(void *context, s32 idx);
    s32 moved_item; // the item moved last told of
    s32 history;    // which history (-1: none), and where in it we are
    s32 hpos;
    Buffer typed;          // what was typed before going up: only lines that start with it
    bool listed;           // input mode: tab showed the choices (an edit hides them)
    bool in_history;       // (going through the history: not an edit)
    Arena *items_arena;    // the choices, given back when they are cleared
    char *titles;          // PickerOptions.titles, and
    char *header;          // PickerOptions.header (NULL: none; with the choices)
    char **items, **descs; // the choices (descs: dim text after them, may be NULL)
    s32 item_count, item_capacity;
    s32 *match; // the items that match, best first
    s32 match_count;
    s32 *scores;  // each item's, for the query
    s32 sel, top; // the chosen line among the matches, and the first one shown
    s32 rows;     // lines of choices shown (a list: fixed, its titles and header too; input: as many as there are)
    u64 word;     // input mode: where the word being completed starts
    bool cycling; // tab put a choice in the text
    Buffer query;
    u64 cur;
    PickDone done;
    Arena *owned; // PickerOptions.arena
    u64 context_size;
    _Alignas(16) u8 context[PICKER_CONTEXT_SIZE];
} Picker;

static void picker_free_history(void);
// (from a CompleteFn)
static void picker_complete_add(const char *word, const char *desc);
static s32 picker_open_desc(const char *const *items, const char *const *descs, s32 n, const PickerOptions *o,
                            PickDone done, const void *context, u64 context_size);
// the minibuffer (items are copied)
static s32 picker_open(const char *const *items, s32 n, const PickerOptions *o, PickDone done, const void *context,
                       u64 context_size);
static void picker_close(void);
// the open list, if the command named made it, is made again in the next tick (what it lists changed)
static void picker_refresh(const char *command);
static void picker_refresh_tick(void);
static void picker_text(const char *s, u64 n);
static void picker_key(Key k);
// the minibuffer's first row (the screen's height when closed)
static s32 picker_top(void);
static void picker_draw(void);
// (from the frame, before it) every key that works in it, above it
static void picker_help_draw(void);

#endif
