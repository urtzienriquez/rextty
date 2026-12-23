// What the rest of rextty uses from actions.c (the file says what it does).
#ifndef REXTTY_COMMANDS_ACTIONS_H
#define REXTTY_COMMANDS_ACTIONS_H

typedef struct ClientAction ClientAction;

// the actions rextty performs, by index (NULL past the end)
static bool action_next(s32 *i, const char **name, const char **title);
// not offered in the lists (what needs a binding's arguments, and Rex's own)
static bool action_hidden(const char *name);
// false: it opens a link here, and the server is another machine's
static bool action_server_may_open(const char *name);
static const ClientAction *action_find(const char *name);
// the actions rextty performs, for client.keymap
static void action_declarations_json(Buffer *b);
// the command line a binding runs (false: none)
static bool action_command_line(const char *name, const char *args, Buffer *out);
static void action_run(const char *name, const char *args_json, const char *origin);
// "pane.split direction=down" / JSON args
static s32 action_line(const char *line);
// another client asked us (client_perform_requested)
static void action_on_perform(const Json *payload);
// what an action (or a binding to it) does, for people: its title and argument, or the command line it runs
static bool action_title(const char *name, const char *args, char *buf, u64 n);
// a Rex action asks a question (rex.ui.input / pick)
static void action_on_prompt(const Json *pl);
static void action_on_prompt_ended(const Json *pl);
static void action_ask_free_items(void);

#endif
