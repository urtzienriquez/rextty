// What the rest of rextty uses from events.c (the file says what it does).
#ifndef REXTTY_CLIENT_EVENTS_H
#define REXTTY_CLIENT_EVENTS_H

static void title_set(const char *block_id, const char *title);
static const char *title_own(const char *block_id);
static void title_ask_names(const char *block_id);
static void title_on_reply(void *context, const Json *payload, const Json *error);
// the block's foreground program (or NULL)
static const char *title_get(const char *block_id);
static void event_on_rex(void *context, const Json *ev);

#endif
