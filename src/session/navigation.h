// What the rest of rextty uses from navigation.c (the file says what it does).
#ifndef REXTTY_SESSION_NAVIGATION_H
#define REXTTY_SESSION_NAVIGATION_H

// a place in the focus history
typedef struct
{
    char session_id[96], block_id[96];
} HistoryPlace;

static const Json *view_tab_json(const char *window_id);
static const Json *view_layer_of(const char *block_id);
static const Json *view_tiled_layer(void);
static void navigation_defer_switch(const char *session_id, const char *block_id);
static void navigation_run_deferred(void);
// a Neovim got a key of :windownavigate: at its edge it may hand the focus back (OSC 7701;F=left, doc/layout.txt)
static void navigation_may_hand_back(const Pane *pane);
// it did (0 left, 1 down, 2 up, 3 right): app_tick moves the focus
static void navigation_hand_back(const Pane *pane, s32 direction);
// workspace.c: what Rex has that tmux hasn't
static s32 command_undo(Args *a);
// focus moved some other way
static void navigation_history_reset(void);
static s32 command_historyback(Args *a);
static s32 command_historyforward(Args *a);

#endif
