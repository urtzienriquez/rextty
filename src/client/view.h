// What the rest of rextty uses from view.c (the file says what it does).
#ifndef REXTTY_CLIENT_VIEW_H
#define REXTTY_CLIENT_VIEW_H

// a floating layer of the active tab, for drawing
typedef struct
{
    s32 x, y, w, h;
} FloatLayer;

typedef struct
{
    char id[96];
    char label[128];
    char focused[96];
} Tab;

typedef struct
{
    s32 x, y, len;
    bool vertical; // a vertical line (between left and right)
    // the split it divides, for resizing
    s32 start, size;            // along the split's axis: its first cell and its cells
    char before[96], after[96]; // a block on each side (nearest the border)
    s32 z;                      // the layer: 0 the layout, 1+ a float
    s32 min_a, min_b;           // the least each side may get (its panes' minimum sizes)
} Divider;

typedef struct
{
    char block_id[96];
    char title[192]; // its foreground program, from Rex ("": nothing useful)
    char own[192];   // the title its program set (OSC 0/2: Rex sends it as an event)
} Title;

static void view_side_limits(s32 usable, s32 min_a, s32 min_b, s32 *lo, s32 *hi);
// in the active window of the session on screen
static bool view_block_visible(const char *block_id);
// the tab of a view that has the block, NULL: none (a hidden one)
static const Json *view_tab_of(const Json *view, const char *block_id);
static bool view_has_block(const Json *view, const char *id);
// a block's entry in a tab's view, NULL if the tab hasn't it; its layer too (layer NULL: not wanted)
static const Json *view_tab_block(const Json *tab, const char *block_id, const Json **layer);
// the block at an edge of a part of a layout: the first one, or the last (take_after); "" if none
static const char *view_edge_block(const Json *node, bool take_after);
// a block's own name, from its view (any session's), or NULL while it has the one Rex made up
static const char *view_label_of(const Json *block);
// a pane's own name, or NULL while it has the one Rex made up
static const char *view_block_label(const char *block_id);
// a tab's zoom shows (a zoom in a minimized layer doesn't)
static bool view_tab_zoomed(const char *window_id);
// a tab's minimized floating panes
static s32 view_tab_minimized_count(const char *window_id);
static void view_relayout(void);
static void view_apply(Json *view);
// a stage of a focus or tab change, logged with the time since it was asked (app.switch_at)
static void view_switch_note(const char *stage);
static void view_request(void);
// Around session_calls that change the view in several steps: no view from between them is drawn, and the one they
// leave is asked for once Rex has answered them all (it does changes in order, but may read for a view before it does
// them).
static void view_change_begin(void);
static void view_change_end(void);
// one of them was sent (session_call): its reply
static void view_on_changed(void *context, const Json *payload, const Json *error);
// focus a pane (block_id), or a tab (window_id: block_id NULL): shown at once where rextty knows what Rex will do, and
// asked of Rex
static void view_focus(const char *window_id, const char *block_id);
// the focus requests not answered yet count no more: another session, or the connection they were made on ended
static void view_focus_forget(void);
// the pane `steps` after the focused one in the tab's layout, round its ends, as Rex orders them; NULL when only Rex
// knows (floating panes, a zoom)
static const char *view_block_after(s32 steps);

#endif
