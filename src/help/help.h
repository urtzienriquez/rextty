// What the rest of rextty uses from help.c (the file says what it does).
#ifndef REXTTY_HELP_HELP_H
#define REXTTY_HELP_HELP_H

#define HELP_LABEL "rextty-help"        // the help pane's label (Rex's block label)
#define HELP_LINK_SCHEME "rextty-help:" // a link in the help: rextty-help:TAG
#define TUTOR_LABEL "rextty-tutor"      // the tutor pane's

// where a reader's text is read: the row at the top of its view, and NORMAL mode's cursor
typedef struct
{
    s32 top;
    Point cursor;
} HelpPlace;

// A pane that shows a file rextty writes (the help, the tutor): help_reader_command runs in it. What it is to show
// once the text is there waits in pending (a tag) or pending_place.
typedef struct
{
    char block_id[96];       // its pane (empty: none yet)
    char made_block_id[96];  // the last pane this run made for it: one another run made may read another way
    u64 generation;          // the text it was last given: it marks the end of it with this
    char pending[120];       // a tag to show at the top (empty: none)
    HelpPlace pending_place; // else this place, if place_pending
    bool place_pending;
    HelpPlace shown;       // where it is read: the last jump, or where NORMAL mode left it
    bool opening;          // a pane was asked of Rex for it and isn't there yet
    char old_block_id[96]; // the pane it takes the place of, being closed (empty: none)
} HelpReader;

// :help TOPIC (none: the table of contents); K's word as it stands in text. -1: fail()
static s32 help_open(const char *topic);
static s32 help_word(const char *word);
// the whole help, as the pane shows it (ansi) or as written; where a tag's line is in it (-1: nowhere)
static void help_text(Buffer *out, bool ansi);
static inline s64 help_tag_line_offset(const char *text, const char *tag);
// the tag a topic finds (-1: fail()), and its name
static s32 help_lookup(const char *topic);
static inline const char *help_tag_name(s32 tag);
static bool help_pane_is(const Pane *pane);
static bool help_block_is_unsaved(const char *label);
// a reader being shown hasn't all of its text yet: a frame would show its end, or the pane it takes the place of
static bool help_is_loading(void);
// output reached a pane; the focus moved
static void help_on_output(Pane *pane);
static void help_on_focus(void);
// NORMAL's help-follow, help-back (-1) and help-forward (1): the help's own keys (its bufferplugin)
static s32 help_follow(void);
static s32 help_jump(s32 direction);
static s32 command_help(Args *a);
static void help_complete(void);
// the reader (the tutor's too)
static void help_reader_command(Buffer *b, u64 generation, const char *path, const char *label);
static Pane *help_reader_pane(HelpReader *reader, const char *label, const char *path);
static void help_reader_send(HelpReader *reader, Pane *pane, const char *path);
static u64 help_reader_next(HelpReader *reader);
static void help_reader_hold(void);
static void help_reader_try_jump(HelpReader *reader);
static HelpPlace help_reader_place(const HelpReader *reader, Pane *pane);
static s32 help_view_row(Pane *pane);
static void help_focus(Pane *pane);
// help.c's text, for the tutor's
static void help_render_page(Buffer *out, const char *text, bool ansi);

#endif
