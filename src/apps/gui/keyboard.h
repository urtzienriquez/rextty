// What the rest of rextty uses from keyboard.c (the file says what it does).
#ifndef REXTTY_APPS_GUI_KEYBOARD_H
#define REXTTY_APPS_GUI_KEYBOARD_H

static GhosttyMods gui_mods_of(GdkModifierType s);
// text pasted into the prompt, the minibuffer or the focused pane
static void gui_paste_text(char *text, u64 len);
// a path as a shell reads it, quoted when it needs to be
static void gui_quote_path(Buffer *b, const char *path);
static void gui_on_paste_done(GObject *src, GAsyncResult *res, gpointer user_data);
static void gui_on_im_commit(GtkIMContext *im, const char *text, gpointer user_data);
static void gui_on_preedit_changed(GtkIMContext *im, gpointer user_data);
static gboolean gui_on_key_pressed(GtkEventControllerKey *c, guint keyval, guint keycode, GdkModifierType state,
                                   gpointer user_data);
static void gui_on_key_released(GtkEventControllerKey *c, guint keyval, guint keycode, GdkModifierType state,
                                gpointer user_data);

#endif
