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

// rows of a list that a key acts on: the marked ones, else the one chosen
typedef struct
{
    const char *key, *query;
    const char *const *ids; // PickerOptions.ids
    const s32 *indexes;     // in the list as it was given
    s32 count, current;     // current: which of them is the one chosen (0 if it isn't among them)
} PickerRows;
typedef void (*PickerAct)(void *context, const PickerRows *rows);
// true: the question to ask first, without its "(y/n)"
typedef bool (*PickerAsk)(void *context, const PickerRows *rows, char *question, u64 size);

typedef struct
{
    const char *prompt; // "session " (a list: the thing it lists), "rename tab: " (a line to type)
    const char *note;   // something to know about the list, shown dim on the right (what its keys do is in `keys`)
    // a list: a line above the choices that can't be chosen: where you are (the current buffer, session...), so that
    // the first choice, chosen at the start, is where you were before
    const char *header;
    // a list in columns: their names, above everything, a tab between two ("\tname\tstate": empty for one that says
    // itself). Its rows, and the header, are cells then, each put with picker_cell: a column is as wide as what is in
    // it, the last one has the room left, and one that is empty in every row is left out.
    const char *titles;
    // keys that end it, given to `done` as written here; "<CR>" only says what enter does (given as NULL)
    PickerKey keys[PICKER_MAX_KEYS];
    // which of them ("<C-x> <CR>") act on several rows (with any, tab marks rows), leave the list open (it is made
    // again by `refresh` after), or open another minibuffer after which the list comes back. The first two go to `act`
    // instead of `done`, after `asks` if it has a question; when the list ends with one, `done` isn't called.
    const char *many, *stays, *returns;
    PickerAct act;
    PickerAsk asks;
    const char *const *ids; // a list: what finds each row again when it is made again (NULL: its text)
    const bool *marked;     // the rows marked at the start (NULL: none)
    bool keep_order;        // filter only: don't sort by how well they match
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
// "work, mail, notes and 2 more"
static void picker_names(char *out, u64 size, const char *const *names, s32 count);
// does something to each row, an error of one not stopping the rest, and says it in one message: "closed 3 sessions",
// "1 of 3 sessions not closed: ..." (each: 0, or -1 with an error)
static void picker_each(const PickerRows *rows, s32 (*each)(const char *id), const char *did, const char *noun);
// a cell of a list's row (PickerOptions.titles): text from elsewhere is safe there
static void picker_cell(Buffer *row, const char *text);
typedef struct
{
    bool on, dirty;
    char prompt[96], note[200];
    PickerKey keys[PICKER_MAX_KEYS];    // PickerOptions.keys
    bool help;                          // <F1>: its keys are shown
    const char *many, *stays, *returns; // PickerOptions'
    PickerAct act;
    PickerAsk asks;
    char question[320]; // asked over the list ("": none), about the rows with PICKER_ASKED
    const char *question_key;
    bool comes_back;  // the list picker_left comes back after this one
    char **ids;       // a list's (with the choices), and
    u8 *flags;        // PICKER_MARKED, PICKER_ASKED
    char refresh[32]; // PickerOptions.refresh
    bool refresh_due; // what it lists changed: made again in the next tick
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
// a line added to a history by its name, and the newest of one (NULL: none; until the next is added)
static void picker_history_note(const char *name, const char *line);
static const char *picker_history_last(const char *name);
// (from a CompleteFn)
static void picker_complete_add(const char *word, const char *desc);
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
