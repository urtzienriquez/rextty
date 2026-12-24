// What normal_box.c uses from normal_walk.c (the file says what it does).
#ifndef REXTTY_MODES_NORMAL_WALK_H
#define REXTTY_MODES_NORMAL_WALK_H

#define WALK_ROW 512
#define WALK_NOWHERE ((Point){-1, -1})

typedef enum
{
    WALK_GOING,  // keys were sent: normal_walk_look says when they are done
    WALK_THERE,  // where it was sent (or, after keys that aren't arrows to a place, done)
    WALK_NEAR,   // the first place in the text after it, or the text's end
    WALK_FAILED, // not in time
} WalkResult;

// places in the text that stay on it when output moves it
enum
{
    KEPT_CURSOR, // where the program's cursor was
    KEPT_START,
    KEPT_END,
    KEPT_LAST, // the last row of the lines changed
    WALK_KEPT
};

// The program takes text at its cursor (normal_begin first): it asked for bracketed pastes and shows its cursor (a menu
// or a pager does only one of them, or neither). Not a shell at a prompt with marks, nor an editor.
static bool normal_walk_has_text_box(void);
// the target can be in the text the program's cursor is in
static bool normal_walk_can_reach(Point program, Point target);
// The program's cursor goes to the target (careful: it has to rest there, for what is deleted from there).
static WalkResult normal_walk_go(Point target, bool careful);
// a key count times, which moves the cursor and changes no text
static WalkResult normal_walk_press(Key key, s32 count, bool careful);
// the program's cursor goes to the start or the end of its line, waited for; or only the keys (how many)
static WalkResult normal_walk_line(Point program, bool to_end);
static s32 normal_walk_line_key(Point program, bool to_end);
// the pane's program is a shell (whose prompt has no marks, as it has a text box)
static bool normal_walk_is_shell(const Pane *pane);
static bool normal_walk_is_editor(const Pane *pane);
// the pane's program (as Rex names it: its output can't say another) is one of these
static bool normal_walk_program_is(const Pane *pane, const char *const *names, u64 count);
// left, right or backspace count times, not waited for
static void normal_walk_send_keys(s32 key, s32 count);
// count keys that change the text were sent: done when the cursor is at expected, or rests
static WalkResult normal_walk_changed(Point expected, s32 count);
// the program drew something, or the time normal_walk_due says came (normal_begin first)
static WalkResult normal_walk_look(void);
static f64 normal_walk_due(void);
// the keys sent to go to the line's start did nothing, though it is not there
static bool normal_walk_stands_after_text(Point program);
static bool normal_walk_is_on(void);
static void normal_walk_stop(void);

#endif
