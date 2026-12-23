// What the rest of rextty uses from titles.c (the file says what it does).
#ifndef REXTTY_CLIENT_TITLES_H
#define REXTTY_CLIENT_TITLES_H

static void title_set(const char *block_id, const char *title);
static const char *title_own(const char *block_id);
// the block's foreground program (or NULL)
static const char *title_get(const char *block_id);
static void app_title_mark_dirty(void);
static void title_set_program(const char *block_id, const Json *foreground);
static void title_on_process(void *context, const Json *payload, const Json *error);
static void title_ask_names(const char *block_id);
// a pane's name: the user's, its program's title, the one rextty gave it, or its terminal's ("shell")
static const char *title_of_block(const char *block_id, char *buf, u64 n);
// is a tab's label a name you gave it (not Rex's "Window 2")?
static bool tab_has_name(const char *label);
static const char *tab_name(const Tab *w, char *buf, u64 n);
static void title_forget(const Json *view);

#endif
