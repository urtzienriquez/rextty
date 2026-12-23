// What the rest of rextty uses from links.c (the file says what it does).
#ifndef REXTTY_CLIENT_LINKS_H
#define REXTTY_CLIENT_LINKS_H

#define LINK_MAX_BYTES 8192 // (as rex-rune: longer is not a link someone means to open)

// open a link (http, https, mailto, file, or a local file's path) in the desktop's app for it; 0, or -1 with an error
static s32 link_open(const char *url);
static s32 command_open(Args *a);
// the link under the window's pointer at cell x, y (-1: none), ctrl held or not; true if there is one it shows
static bool link_hover_at(s32 x, s32 y, bool ctrl);
// K: the link under NORMAL mode's cursor in a box (false: no link there, or the help's own)
static bool link_box_at_cursor(void);
// before panes are drawn: the links under the pointer and the cursor again (the text moves, the cursor too)
static void link_check(void);
// after a pane is drawn: its links shown underlined
static void link_after_draw(Pane *pane);
// the box with a link's address, at the link
static void link_box_draw(void);

#endif
