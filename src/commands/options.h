// Options: rextty.opt.<name>, read and set from Lua, each one row of one table.
#ifndef REXTTY_OPTIONS_H
#define REXTTY_OPTIONS_H

enum
{
    BORDERS_HEAVY,
    BORDERS_THIN
};

// what marks the cursor's place in a pane without the focus (window_cursor_unfocused)
enum
{
    CURSOR_MARK_OFF,
    CURSOR_MARK_CELL,
    CURSOR_MARK_LINE
};

// what other clients may ask rextty to do (rex do -C rextty …): nothing, what only changes the view, or anything
enum
{
    REMOTE_OFF,
    REMOTE_VIEW,
    REMOTE_ALL
};

typedef struct
{
    Key leader;
    bool mouse;
    s32 bar;             // 0 off (the default), 1 top, 2 bottom
    bool title;          // set the terminal's title (session, program, activity)
    bool notify_desktop; // notify-send too for what happens out of sight (false: told in rextty only)
    s32 remote_control;  // REMOTE_VIEW (the default), REMOTE_ALL or REMOTE_OFF
    bool hidden;         // closing a pane hides it, its program running (Neovim's 'hidden'); false: it ends
    s32 undo_seconds;    // how long a closed pane, window or session can be undone
    s32 tab_base_index;  // first window's number
    s32 window_resize_step;
    bool confirm_kill; // ask before kill-session / kill-server
    // rextty's own colours: made from the theme (theme_ui_colors), changed by rextty.color.set
    u32 c_bar_bg, c_bar_fg, c_tab_bg, c_tab_fg, c_session, c_border, c_border_active, c_message, c_warn, c_error;
    u32 c_ok;                           // what went well: a terminal done, in the bar
    u32 c_select, c_match;              // the minibuffer's chosen line, and the letters that matched
    u32 c_search, c_search_current;     // copy mode: what a search found, and the one you're on
    bool scroll_enters_normal;          // scrolling back with the wheel goes to NORMAL mode (and back at the bottom)
    bool yank_enters_terminal;          // y goes back to TERMINAL mode
    s32 yank_highlight_ms;              // how long a yank's text is lit (0: not)
    s32 start_mode;                     // MODE_NORMAL (the default) or MODE_TERMINAL
    s32 clue_delay_ms;                  // ms before the clue box shows the next keys (<0: never)
    s32 timeout_ms;                     // ms before keys that also begin a longer mapping run by themselves (<0: never)
    u32 c_mode_text;                    // the mode's name in the bar (bold, whatever the mode)
    u32 c_mode_terminal, c_mode_visual; // the bar's tint in TERMINAL and VISUAL
    bool shell_integration;             // new bash shells mark their prompts (rextty's own script)
    char shell[256];                    // the shell for new panes ("": the account's login shell)
    s32 window_borders;                 // BORDERS_HEAVY "┃" or BORDERS_THIN "│" between panes
    s32 minibuffer_lines;               // the minibuffer's most lines of choices
    s32 window_cursor_unfocused;        // CURSOR_MARK_*: where the cursor will be in a pane without the focus
    f64 window_dim_unfocused;           // how much the panes without the focus fade (0: not at all)
    s32 bar_right_ref;                  // Lua function: text at the bar's right end (0: none)
    s32 tab_title_ref;                  // Lua function(win) -> title (0: built in)
    char theme_dark[64], theme_light[64]; // the theme's name for a dark desktop and a light one ("": none)
    char font_family[128];                // the window's font, its size (points) and HarfBuzz's features ("-calt,ss01")
    f64 font_size;
    char font_features[256];
    bool mouse_hide_while_typing; // the window hides the pointer while you type
    bool paste_protection;        // ask before pasting lines into a program that would run them one by one
    bool resize_overlay;          // the size in cells, in the middle of a pane, while it is resized
    bool scrollbar;               // the window shows a pane's scrollbar while it is scrolled back
    char activity_agents[256];    // more programs to watch as agents (watch.c), by name
    bool activity_marks;          // what agents do, on the tabs, beside the session's name and on the panes' borders
    f64 minimum_contrast;         // a text colour's least contrast with its background (WCAG, 1: any)
    s32 notify_command_seconds;   // a command that ran longer, out of sight, notifies when it ends (0: none)
} Options;

// every option to its default (and then the front end's own defaults)
static void options_default(void);
// rextty's own colours as they are with no theme (into o)
static void options_default_colors(Options *o);
// the options' names, for completion (NULL past the last)
static const char *options_name(s32 index);
// rextty.opt's __index and __newindex
static s32 options_get(lua_State *lua);
static s32 options_set(lua_State *lua);
// :set: show options, or set them, as Neovim's
static s32 command_set(Args *a);
// the options and their values, for :set's completion; with_off: noNAME too, for those that can be off
static void options_complete(bool with_off);
// the values an option takes, for :set NAME=
static void options_complete_values(Arena *arena, const char *name);

#endif
