// The keymap: Rex resolves it (client.keymap), layering rextty's defaults, the
// account's Rex init.lua, and the bindings from rextty's own init.lua on top.
// rextty matches keys against it, waits through sequences (ctrl+b>c), keeps the
// active modes, and performs what a key is bound to: its own action, a server
// action, or a Lua function on the server (by sending the key to client.key).

#define KEYMAP_MAX_KEYS 8
// the layers rextty gives Rex, by name (a binding's source): its defaults, and rextty's init.lua
#define KEYMAP_SOURCE_DEFAULTS "rextty"
#define KEYMAP_SOURCE_USER "rextty-init"

typedef struct
{
    char *spell[KEYMAP_MAX_KEYS]; // as Rex spells the keys (sent back as client.key's prefix)
    Key keys[KEYMAP_MAX_KEYS];
    s32 key_count;
    char *action, *args; // args: JSON text, or NULL
    char *mode;          // NULL outside every mode
    char *source;
    bool ok; // something here can perform it
} Binding;

typedef struct
{
    char *name;
    bool exclusive;
    Key *blocked;
    s32 blocked_count;
} Mode;

typedef struct
{
    char *name, *title;
} ServerAction;

// a binding (or removal) from rextty's init.lua
typedef struct
{
    char *mode;   // NULL: outside modes
    char *keys;   // Rex spelling, keys joined with '>'
    char *action; // NULL: a removal
    char *args;
    char *desc;
    s32 lua_ref;
} UserEntry;

static struct
{
    // the resolved keymap (the bindings and the modes), rebuilt with each reply
    Arena *resolved_arena;
    Binding *bindings;
    s32 binding_count, binding_capacity;
    Mode *modes;
    s32 mode_count, mode_capacity;
    // the server's actions, rebuilt with each reply
    Arena *actions_arena;
    ServerAction *server_actions;
    s32 server_action_count, server_action_capacity;
    char hash[80];
    bool fetching, fetch_again;
    // the state of the keyboard
    Key pending[KEYMAP_MAX_KEYS];
    Key pending_raw[KEYMAP_MAX_KEYS]; // (as they came: NORMAL mode replays them)
    char pending_spell[KEYMAP_MAX_KEYS][64];
    s32 pending_count;
    Key replay[KEYMAP_MAX_KEYS + 1];
    s32 replay_count;
    const char *pending_mode;
    s32 typed_count; // the count typed before the keys (3gt), during keymap_key; 0: none
    struct
    {
        char name[64];
        bool once;
    } active[8];
    s32 active_count;
    // rextty's init.lua (until the config is read again)
    Arena *user_arena;
    UserEntry *user;
    s32 user_binding_count, user_binding_capacity;
} keymap_state;

// ---------------------------------------------------------------------------
// rextty's defaults. L is the leader (space). Modes: "normal" and "terminal"
// are rextty's own (NORMAL and TERMINAL); NULL works in both.

#define N "normal"
#define T "terminal"
static const struct
{
    const char *mode, *keys;
    const char *command; // the command line it runs (NULL: it opens the command line, as Neovim's ':')
    const char *desc;
} keymap_defaults[] = {
    {N, "L 1", "tabnext 1", "tab 1"},
    {N, "L 2", "tabnext 2", "tab 2"},
    {N, "L 3", "tabnext 3", "tab 3"},
    {N, "L 4", "tabnext 4", "tab 4"},
    {N, "L 5", "tabnext 5", "tab 5"},
    {N, "L 6", "tabnext 6", "tab 6"},
    {N, "L 7", "tabnext 7", "tab 7"},
    {N, "L 8", "tabnext 8", "tab 8"},
    {N, "L 9", "tabnext 9", "tab 9"},
    {N, "L space", "commands", "command palette"},
    {N, "L u", "undo", "undo the last close"},
    {N, "L shift+,", "historyback", "back (where the focus was)"},
    {N, "L shift+.", "historyforward", "forward"},
    {N, "L r", "reload", "reload the configuration"},
    {N, "L f f", "sessions", "sessions"},
    {N, "L f b", "buffers", "buffers"},
    {N, "L f shift+b", "allbuffers", "buffers of every session"},
    {N, "L f k", "keys", "keys"},
    {N, "L f a", "activity", "activity of every terminal"},
    {N, "] a", "activitynext", "next agent that needs you"},
    {N, "[ a", "activityprevious", "previous agent that needs you"},
    {N, "L f r", "resumes", "what Program Resume brings back"},
    {N, "L s n", "sessionnew", "new session"},
    {N, "L s s", "sessionsave", "save the session (to restore any time)"},
    {N, "L f s", "sessionrestore", "saved sessions: restore one"},
    {N, "L s r", "sessionrename", "rename the session"},
    {N, "L s ]", "sessionnext", "next session"},
    {N, "L s [", "sessionprevious", "previous session"},
    {N, "L t n", "tabnew", "new tab"},
    {N, "L t r", "tabrename", "rename the tab"},
    {N, "L t s", "tabtosession", "move the tab to a session"},
    {N, "L w f", "floatnew", "new floating window"},
    {N, "L w o", "windowfloat", "float or unfloat the window"},
    {N, "L w t", "windowtotab", "move the window to a tab"},
    {N, "L b r", "bufferrename", "rename the buffer"},
    {N, "L b s", "buffertosession", "move the buffer to a session"},
    {N, "L b d", "bdelete", "end the buffer and its program"},
    {N, "shift+;", NULL, "command line"},
    {N, "ctrl+l", "redraw", "redraw"},
    {N, "shift+=", "fontincrease", "zoom in"},
    {N, "-", "fontdecrease", "zoom out"},
    {N, "=", "fontreset", "zoom: 100%"},
    {N, "g t", "tabnext", "next tab (N: tab N)"},
    {N, "g shift+t", "tabprevious", "previous tab (N: N tabs back)"},
    {N, "g tab", "tabnext #", "the tab shown before"},
    {N, "ctrl+pagedown", "tabnext", "next tab (N: tab N)"},
    {N, "ctrl+pageup", "tabprevious", "previous tab (N: N tabs back)"},
    {N, "ctrl+shift+6", "buffer #", "the buffer before this one (N: buffer N)"},
    {N, "ctrl+6", "buffer #", "the buffer before this one (N: buffer N)"},
    {N, "g f", "edit", "open the file under the cursor"},
    {N, "] b", "bnext", "next buffer"},
    {N, "[ b", "bprevious", "previous buffer"},
    {N, "g shift+/", "help", "help"},
    {N, "ctrl+w h", "windowfocus left", "focus left"},
    {N, "ctrl+w ctrl+h", "windowfocus left", "focus left"},
    {N, "ctrl+w j", "windowfocus down", "focus down"},
    {N, "ctrl+w ctrl+j", "windowfocus down", "focus down"},
    {N, "ctrl+w k", "windowfocus up", "focus up"},
    {N, "ctrl+w ctrl+k", "windowfocus up", "focus up"},
    {N, "ctrl+w l", "windowfocus right", "focus right"},
    {N, "ctrl+w ctrl+l", "windowfocus right", "focus right"},
    {N, "ctrl+w left", "windowfocus left", "focus left"},
    {N, "ctrl+w down", "windowfocus down", "focus down"},
    {N, "ctrl+w up", "windowfocus up", "focus up"},
    {N, "ctrl+w right", "windowfocus right", "focus right"},
    {N, "ctrl+w shift+h", "windowmove left", "move the window to the left edge"},
    {N, "ctrl+w shift+j", "windowmove down", "move the window to the bottom edge"},
    {N, "ctrl+w shift+k", "windowmove up", "move the window to the top edge"},
    {N, "ctrl+w shift+l", "windowmove right", "move the window to the right edge"},
    {N, "ctrl+w w", "windowfocus next", "next window"},
    {N, "ctrl+w ctrl+w", "windowfocus next", "next window"},
    {N, "ctrl+w shift+w", "windowfocus previous", "previous window"},
    {N, "ctrl+w p", "windowfocus #", "the window focused before"},
    {N, "ctrl+w ctrl+p", "windowfocus #", "the window focused before"},
    {N, "ctrl+w v", "vsplit", "split right: the same buffer"},
    {N, "ctrl+w ctrl+v", "vsplit", "split right: the same buffer"},
    {N, "ctrl+w s", "split", "split down: the same buffer"},
    {N, "ctrl+w ctrl+s", "split", "split down: the same buffer"},
    {N, "ctrl+w n", "vnew", "a new window on the right: a new shell"},
    {N, "ctrl+w ctrl+n", "vnew", "a new window on the right: a new shell"},
    {N, "ctrl+w f", "sfind", "split: open the file under the cursor"},
    {N, "ctrl+w ctrl+f", "sfind", "split: open the file under the cursor"},
    {N, "ctrl+w t", "windowfocus first", "first window"},
    {N, "ctrl+w ctrl+t", "windowfocus first", "first window"},
    {N, "ctrl+w b", "windowfocus last", "last window"},
    {N, "ctrl+w ctrl+b", "windowfocus last", "last window"},
    {N, "ctrl+w shift+t", "windowtotab new", "move the window to a new tab"},
    {N, "ctrl+w g t", "tabnext", "next tab (N: tab N)"},
    {N, "ctrl+w g shift+t", "tabprevious", "previous tab (N: N tabs back)"},
    {N, "ctrl+w g tab", "tabnext #", "the tab shown before"},
    {N, "ctrl+w x", "windowswap", "swap the window with the next"},
    {N, "ctrl+w ctrl+x", "windowswap", "swap the window with the next"},
    {N, "ctrl+w shift+=", "resize +", "taller (N: N rows)"},
    {N, "ctrl+w -", "resize -", "shorter (N: N rows)"},
    {N, "ctrl+w shift+.", "vertical resize +", "wider (N: N columns)"},
    {N, "ctrl+w shift+,", "vertical resize -", "narrower (N: N columns)"},
    {N, "ctrl+w shift+6", "sbuffer #", "split: the buffer before this one"},
    {N, "ctrl+w ctrl+shift+6", "sbuffer #", "split: the buffer before this one"},
    {N, "ctrl+w ctrl+6", "sbuffer #", "split: the buffer before this one"},
    {N, "ctrl+w q", "close", "close the window"},
    {N, "ctrl+w c", "close", "close the window"},
    {N, "ctrl+w ctrl+q", "close", "close the window"},
    {N, "ctrl+w o", "only", "close the other windows"},
    {N, "ctrl+w ctrl+o", "only", "close the other windows"},
    {N, "ctrl+w z", "windowzoom", "zoom the window (again: back)"},
    {N, "ctrl+w ctrl+z", "windowzoom", "zoom the window (again: back)"},
    {N, "ctrl+w =", "windowbalance", "balance the windows"},
    {N, "shift+z shift+d", "detach", "detach (the session keeps running)"},
    {N, "shift+z shift+z", "sessionclose", "close the session (asks first)"},
    {N, "shift+z shift+q", "serverstop", "close every session and stop the Rex server (asks first)"},
    {T, "ctrl+\\ ctrl+n", "mode normal", "NORMAL mode"},
    {NULL, "alt+space", "normal", "one NORMAL command, then TERMINAL again (again: back now)"},
    {T, "ctrl+\\ ctrl+v", "buffersend", "send the next key to the program as it is (a rextty inside gets ctrl+\\)"},
    {N, "ctrl+\\ ctrl+v", "buffersend", "send the next key to the program as it is"},
    {NULL, "alt+h", "windownavigate left", "focus left (Neovim's windows first)"},
    {NULL, "alt+j", "windownavigate down", "focus down (Neovim's windows first)"},
    {NULL, "alt+k", "windownavigate up", "focus up (Neovim's windows first)"},
    {NULL, "alt+l", "windownavigate right", "focus right (Neovim's windows first)"},
    {NULL, "alt+shift+h", "resize left", "resize left"},
    {NULL, "alt+shift+j", "resize down", "resize down"},
    {NULL, "alt+shift+k", "resize up", "resize up"},
    {NULL, "alt+shift+l", "resize right", "resize right"},
    {NULL, "ctrl+alt+h", "tabprevious", "previous tab"},
    {NULL, "ctrl+alt+l", "tabnext", "next tab"},
};
#undef N
#undef T

static void keymap_leader_name(char *buf, u64 n)
{
    key_spelling_name(key_spelling_normalize(app.opt.leader), buf, n);
}

// the next key of a binding as the defaults table writes it ("L c": L is the leader), into spelling; where the key
// after it starts, or NULL after the last
static const char *keymap_default_key_next(const char *keys, char *spelling, u64 n)
{
    u64 size = strcspn(keys, " ");
    if (size == 1 && keys[0] == 'L')
    {
        keymap_leader_name(spelling, n);
    }
    else
    {
        snprintf(spelling, n, "%.*s", (s32)size, keys);
    }
    keys += size;
    keys += strspn(keys, " ");
    return *keys ? keys : NULL;
}

// the same for a binding of init.lua's ("ctrl+b>c"; a key can be ">" itself, though shift+. is safer)
static const char *keymap_user_key_next(const char *keys, char *spelling, u64 n)
{
    const char *gt = strchr(keys + (*keys == '>'), '>');
    u64 size = gt ? (u64)(gt - keys) : strlen(keys);
    snprintf(spelling, n, "%.*s", (s32)MIN(size, n - 1), keys);
    return gt ? gt + 1 : NULL;
}

typedef const char *KeymapKeyNext(const char *keys, char *spelling, u64 n);

// a binding's keys, split by next_key: "L c" or "ctrl+b>c" -> ["ctrl+b","c"]
static void keymap_keys_json(Buffer *b, KeymapKeyNext *next_key, const char *keys)
{
    buffer_append_byte(b, '[');
    for (const char *next = keys; next;)
    {
        char spelling[64];
        next = next_key(next, spelling, sizeof spelling);
        json_quote_str(b, spelling);
        buffer_append_byte(b, next ? ',' : ']');
    }
}

// a binding as client.keymap takes it, after the ones before it in the list; action NULL: one to remove, args (JSON)
// and mode NULL: none
static void keymap_binding_json(Buffer *b, KeymapKeyNext *next_key, const char *keys, const char *action,
                                const char *args, const char *mode)
{
    buffer_append_text(b, b->p[b->len - 1] == '[' ? "{\"keys\":" : ",{\"keys\":");
    keymap_keys_json(b, next_key, keys);
    if (action)
    {
        json_kv(b, "action", action);
    }
    if (args)
    {
        buffer_printf(b, ",\"args\":%s", args);
    }
    if (mode)
    {
        json_kv(b, "mode", mode);
    }
    buffer_append_byte(b, '}');
}

// what a default binding asks Rex for: the action and its arguments (JSON, into args): its command line, run by
// rextty.cmd, or the command line itself opened (rextty.cmdline)
static const char *keymap_default_action(u64 i, Buffer *args)
{
    if (!keymap_defaults[i].command)
    {
        return "rextty.cmdline";
    }
    buffer_append_text(args, "{\"command\":");
    json_quote_str(args, keymap_defaults[i].command);
    buffer_append_byte(args, '}');
    return "rextty.cmd";
}

// a binding's keys as rextty spells them, split (keymap_keys_from)
typedef struct
{
    const char *spelling[KEYMAP_MAX_KEYS]; // the first keys (into text, or the server's reply)
    char text[KEYMAP_MAX_KEYS][64];
    s32 count; // every key: more than KEYMAP_MAX_KEYS is a binding too long
} KeymapKeys;

// a binding's keys from the defaults table (is_default) or init.lua
static void keymap_keys_from(KeymapKeys *keys, const char *spelled, bool is_default)
{
    keys->count = 0;
    for (const char *next = spelled; next; keys->count++)
    {
        char spelling[64];
        next = is_default ? keymap_default_key_next(next, spelling, sizeof spelling)
                          : keymap_user_key_next(next, spelling, sizeof spelling);
        if (keys->count < KEYMAP_MAX_KEYS)
        {
            copy_text(keys->text[keys->count], sizeof keys->text[0], spelling);
            keys->spelling[keys->count] = keys->text[keys->count];
        }
    }
}

// ---------------------------------------------------------------------------
// the resolved keymap

static void keymap_clear_pending(void);

static void keymap_clear_resolved(void)
{
    keymap_clear_pending(); // (it points into the bindings)
    arena_release(keymap_state.resolved_arena);
    keymap_state.resolved_arena = arena_create(64 * 1024);
    keymap_state.bindings = NULL;
    keymap_state.binding_count = keymap_state.binding_capacity = 0;
    keymap_state.modes = NULL;
    keymap_state.mode_count = keymap_state.mode_capacity = 0;
}

static void keymap_clear_server_actions(void)
{
    arena_release(keymap_state.actions_arena);
    keymap_state.actions_arena = arena_create(16 * 1024);
    keymap_state.server_actions = NULL;
    keymap_state.server_action_count = keymap_state.server_action_capacity = 0;
}

static bool keymap_server_has(const char *action)
{
    for (s32 i = 0; i < keymap_state.server_action_count; i++)
    {
        if (!strcmp(keymap_state.server_actions[i].name, action))
        {
            return true;
        }
    }
    return false;
}

static bool keymap_is_performable(const char *action)
{
    return !strcmp(action, "client.key.forward") || action_find(action) || keymap_server_has(action);
}

static void keymap_add_binding(const KeymapKeys *keys, const char *action, const char *args, const char *mode,
                               const char *source)
{
    Binding b = {0};
    bool readable = true;
    for (; b.key_count < MIN(keys->count, KEYMAP_MAX_KEYS); b.key_count++)
    {
        const char *spelling = keys->spelling[b.key_count];
        b.spell[b.key_count] = arena_copy_text(keymap_state.resolved_arena, spelling);
        if (!key_spelling_parse(spelling, &b.keys[b.key_count]))
        {
            readable = false;
        }
    }
    b.action = arena_copy_text(keymap_state.resolved_arena, action);
    b.args = arena_copy_text(keymap_state.resolved_arena, args);
    b.mode = arena_copy_text(keymap_state.resolved_arena, mode);
    b.source = arena_copy_text(keymap_state.resolved_arena, source);
    bool too_long = keys->count > KEYMAP_MAX_KEYS; // (cut short, it would fire on its first keys)
    b.ok = readable && !too_long && b.key_count > 0 && keymap_is_performable(action);
    *arena_array_push(keymap_state.resolved_arena, keymap_state.bindings, keymap_state.binding_count,
                      keymap_state.binding_capacity) = b;
}

// a value back to JSON text, in the arena (NULL for none)
static char *keymap_json_text(Arena *arena, const Json *j)
{
    if (!j)
    {
        return NULL;
    }
    Buffer b = {.arena = arena};
    json_write(&b, j);
    return (char *)b.p;
}

// A binding the server sent that runs a command line or a Lua function: is it one of those rextty asked it for? They
// run on this machine (:lua, :open), so a server on another one adds none of its own.
static bool keymap_is_ours(const char *action, const Json *args)
{
    const char *command = json_get_str(args, "command", NULL);
    s64 ref = json_get_int(args, "ref", 0, 0, INT32_MAX);
    if (!strcmp(action, "rextty.cmdline"))
    {
        return true; // (it only opens the command line)
    }
    if (!strcmp(action, "rextty.lua"))
    {
        for (s32 i = 0; ref && i < keymap_state.user_binding_count; i++)
        {
            if (keymap_state.user[i].lua_ref == ref)
            {
                return true;
            }
        }
        return false;
    }
    for (u64 i = 0; command && i < array_count(keymap_defaults); i++)
    {
        if (keymap_defaults[i].command && !strcmp(keymap_defaults[i].command, command))
        {
            return true;
        }
    }
    bool found = false;
    for (s32 i = 0; command && i < keymap_state.user_binding_count && !found; i++)
    {
        const UserEntry *user = &keymap_state.user[i];
        if (user->action && user->args && !strcmp(user->action, action))
        {
            Json *own = json_parse(user->args, strlen(user->args));
            found = !strcmp(json_get_str(own, "command", ""), command);
            json_free(own);
        }
    }
    return found;
}

static void keymap_load_bindings(const Json *bindings)
{
    bool is_local = address_is_local(&app.rex.address);
    for (const Json *e = bindings ? bindings->child : NULL; e; e = e->next)
    {
        const char *action = json_get_str(e, "action", "");
        if (!is_local && (!action_server_may_open(action) ||
                          (action_hidden(action) && !keymap_is_ours(action, json_get(e, "args")))))
        {
            LOG("keymap: the server binds %s itself: left out", action);
            continue;
        }
        ArenaTemp scratch = scratch_begin(keymap_state.resolved_arena);
        char *args = keymap_json_text(scratch.arena, json_get(e, "args"));
        KeymapKeys keys = {0};
        const Json *spelled = json_get(e, "keys");
        for (const Json *k = spelled ? spelled->child : NULL; k; k = k->next, keys.count++)
        {
            if (keys.count < KEYMAP_MAX_KEYS)
            {
                keys.spelling[keys.count] = k->type == J_STR ? k->s : "";
            }
        }
        keymap_add_binding(&keys, action, args, json_get_str(e, "mode", NULL), json_get_str(e, "source", NULL));
        scratch_end(scratch);
    }
}

static void keymap_load_modes(const Json *modes)
{
    for (const Json *m = modes ? modes->child : NULL; m; m = m->next)
    {
        Mode *md = arena_array_push(keymap_state.resolved_arena, keymap_state.modes, keymap_state.mode_count,
                                    keymap_state.mode_capacity);
        *md = (Mode){arena_copy_text(keymap_state.resolved_arena, json_get_str(m, "name", "")),
                     json_get_bool(m, "exclusive", false), NULL, 0};
        const Json *bl = json_get(m, "blocked");
        md->blocked = arena_push_array(keymap_state.resolved_arena, Key, json_len(bl));
        for (const Json *k = bl ? bl->child : NULL; k; k = k->next)
        {
            if (k->type == J_STR && key_spelling_parse(k->s, &md->blocked[md->blocked_count]))
            {
                md->blocked_count++;
            }
        }
    }
}

// without the server (offline, or it refused): rextty's own layers
static void keymap_build_local(void)
{
    keymap_clear_resolved();
    KeymapKeys keys;
    for (s32 i = keymap_state.user_binding_count - 1; i >= 0; i--)
    { // the latest first
        const UserEntry *u = &keymap_state.user[i];
        if (!u->action)
        {
            continue;
        }
        keymap_keys_from(&keys, u->keys, false);
        keymap_add_binding(&keys, u->action, u->args, u->mode, KEYMAP_SOURCE_USER);
    }
    for (s32 i = (s32)array_count(keymap_defaults) - 1; i >= 0; i--)
    {
        keymap_keys_from(&keys, keymap_defaults[i].keys, true);
        Buffer args = {0};
        const char *action = keymap_default_action((u64)i, &args);
        keymap_add_binding(&keys, action, (char *)args.p, keymap_defaults[i].mode, KEYMAP_SOURCE_DEFAULTS);
        buffer_free(&args);
    }
    // removals take the matching keys away
    for (s32 i = 0; i < keymap_state.user_binding_count; i++)
    {
        const UserEntry *u = &keymap_state.user[i];
        if (u->action)
        {
            continue;
        }
        keymap_keys_from(&keys, u->keys, false);
        for (s32 j = 0; j < keymap_state.binding_count; j++)
        {
            Binding *binding = &keymap_state.bindings[j];
            if (strcmp(binding->source ? binding->source : "", KEYMAP_SOURCE_USER) == 0)
            {
                continue;
            }
            bool same = keys.count == binding->key_count && (u->mode == NULL) == (binding->mode == NULL) &&
                        (!u->mode || !strcmp(u->mode, binding->mode));
            for (s32 k = 0; k < keys.count && same; k++)
            {
                Key key;
                same = key_spelling_parse(keys.spelling[k], &key) && key_eq(key, binding->keys[k]);
            }
            if (same)
            {
                binding->ok = false;
            }
        }
    }
}

static void keymap_on_reply(void *context, const Json *payload, const Json *error)
{
    keymap_state.fetching = false;
    if (keymap_state.fetch_again)
    { // (it answers what rextty had before a change: its Lua functions may be released; the local keymap stays)
        keymap_state.fetch_again = false;
        keymap_fetch();
        return;
    }
    if (error)
    {
        LOG("client.keymap: %s", json_get_str(error, "message", "?"));
        notify(true, "keymap: %s (using rextty's own)", json_get_str(error, "message", "?"));
        keymap_state.hash[0] = 0; // (so the next change asks again, even with the hash it had)
        keymap_build_local();
    }
    else
    {
        keymap_clear_server_actions();
        for (const Json *a = json_get(payload, "actions") ? json_get(payload, "actions")->child : NULL; a; a = a->next)
        {
            Arena *arena = keymap_state.actions_arena;
            *arena_array_push(arena, keymap_state.server_actions, keymap_state.server_action_count,
                              keymap_state.server_action_capacity) =
                (ServerAction){arena_copy_text(arena, json_get_str(a, "name", "")),
                               arena_copy_text(arena, json_get_str(a, "title", NULL))};
        }
        keymap_clear_resolved();
        keymap_load_bindings(json_get(payload, "bindings"));
        keymap_load_modes(json_get(payload, "modes"));
        snprintf(keymap_state.hash, sizeof keymap_state.hash, "%s",
                 json_get_str(json_get(payload, "config"), "hash", ""));
        const Json *diags = json_get(payload, "diagnostics");
        s32 nd = 0;
        const char *first = NULL;
        for (const Json *d = diags ? diags->child : NULL; d; d = d->next, nd++)
        {
            LOG("keymap %s: %s (%s)", json_get_str(d, "severity", "?"), json_get_str(d, "message", ""),
                json_get_str(d, "source", ""));
            if (!first)
            {
                first = json_get_str(d, "message", "");
            }
        }
        if (first)
        {
            notify(true, "keymap: %s%s", first, nd > 1 ? " (and more: see the log)" : "");
        }
    }
    // modes that went away end
    for (s32 i = 0; i < keymap_state.active_count; i++)
    {
        bool found = false;
        for (s32 j = 0; j < keymap_state.mode_count; j++)
        {
            found |= !strcmp(keymap_state.modes[j].name, keymap_state.active[i].name);
        }
        if (!found)
        {
            keymap_mode_exit_all();
            break;
        }
    }
}

static void keymap_fetch_dropped(void *context)
{
    keymap_state.fetching = keymap_state.fetch_again = false;
} // (the connection went)

static void keymap_fetch(void)
{
    // what rextty knows now, usable while the server answers (and never stale: a
    // replaced Lua mapping's function is released at once, its ref may be reused)
    keymap_build_local();
    if (keymap_state.fetching)
    { // (asked again when the answer comes, which is dropped)
        keymap_state.fetch_again = true;
        return;
    }
    Buffer b = {0};
    buffer_append_text(&b, "{\"actions\":");
    action_declarations_json(&b);
    buffer_append_text(&b, ",\"defaults\":[{\"name\":\"" KEYMAP_SOURCE_DEFAULTS "\",\"bindings\":[");
    for (u64 i = 0; i < array_count(keymap_defaults); i++)
    {
        Buffer args = {0};
        const char *action = keymap_default_action(i, &args);
        keymap_binding_json(&b, keymap_default_key_next, keymap_defaults[i].keys, action, (char *)args.p,
                            keymap_defaults[i].mode);
        buffer_free(&args);
    }
    buffer_append_text(&b, "]}]");
    if (keymap_state.user_binding_count)
    {
        buffer_append_text(&b, ",\"overrides\":[{\"name\":\"" KEYMAP_SOURCE_USER "\",\"bindings\":[");
        for (s32 removals = 0; removals < 2; removals++)
        {
            for (s32 i = 0; i < keymap_state.user_binding_count; i++)
            {
                const UserEntry *u = &keymap_state.user[i];
                if ((u->action == NULL) == removals)
                {
                    keymap_binding_json(&b, keymap_user_key_next, u->keys, u->action, removals ? NULL : u->args,
                                        u->mode);
                }
            }
            buffer_append_text(&b, removals ? "]}]" : "],\"removals\":[");
        }
    }
    buffer_append_byte(&b, '}');
    if (!rex_call_with(&app.rex, "client.keymap", (char *)b.p, keymap_on_reply, keymap_fetch_dropped, NULL, 0))
    {
        keymap_state.fetching = true;
    }
    buffer_free(&b);
}

static void keymap_on_changed(const char *hash)
{
    if (hash && *hash && !strcmp(hash, keymap_state.hash))
    {
        return;
    }
    keymap_fetch();
}

// ---------------------------------------------------------------------------
// rextty's init.lua

// (its text stays in the user arena until the config is read again)
static void keymap_user_forget(UserEntry *u)
{
    if (u->lua_ref)
    {
        config_unref(u->lua_ref);
    }
}

// lhs -> Rex keys joined with '>': a Rex sequence ("ctrl+b>c"), one key in any
// notation ("<C-a>", "space", "K"), or keys in Neovim notation ("gx", "<C-w>v",
// "<leader>aa": <leader> is the leader)
static s32 keymap_spell_keys(const char *lhs, char *spelled, u64 n)
{
    u64 used = 0;
    spelled[0] = 0;
    char one[64], k[64];
    bool seq = strchr(lhs, '>') && lhs[0] != '<' && strlen(lhs) > 1 && strchr(lhs, '+');
    bool single = !seq && key_spelling_from_any(lhs, k, sizeof k);
    if (single)
    {
        return snprintf(spelled, n, "%s", k) >= (s32)n ? -1 : 0;
    }
    const char *p = lhs;
    while (*p)
    {
        u64 len;
        if (seq)
        {
            const char *gt = strchr(p + 1, '>');
            len = gt ? (u64)(gt - p) : strlen(p);
        }
        else if (p[0] == '<' && strchr(p + 1, '>') && strchr(p + 1, '>') - p >= 2)
        {
            len = (u64)(strchr(p + 1, '>') - p + 1);
        }
        else
        {
            len = (u64)utf8_len((u8)*p);
        }
        snprintf(one, sizeof one, "%.*s", (s32)MIN(len, sizeof one - 1), p);
        if (!strcasecmp(one, "<leader>"))
        {
            keymap_leader_name(k, sizeof k);
        }
        else if (!key_spelling_from_any(one, k, sizeof k))
        {
            fail("can't read the key '%s'", one);
            return -1;
        }
        s32 w = snprintf(spelled + used, n - used, "%s%s", used ? ">" : "", k);
        if (w < 0 || (u64)w >= n - used)
        {
            fail("the key sequence is too long");
            return -1;
        }
        used += (u64)w;
        p += len;
        if (seq && *p == '>')
        {
            p++;
        }
    }
    if (!used)
    {
        fail("no keys");
        return -1;
    }
    return 0;
}

// a keymap mode as Lua names it: Neovim's letter or the full name; "" is every mode, and any
// other name a mode of the Rex init.lua's (client.mode.enter)
static const char *keymap_mode_of(const char *mode)
{
    if (!strcmp(mode, "n") || !strcmp(mode, "normal"))
    {
        return "normal";
    }
    if (!strcmp(mode, "t") || !strcmp(mode, "terminal"))
    {
        return "terminal";
    }
    if (!*mode)
    {
        return NULL;
    }
    return mode;
}

static s32 keymap_user_keys(const char *mode, const char *lhs, const char **mode_out, char *keys, u64 n)
{
    *mode_out = NULL;
    char spelled[160];
    if (keymap_spell_keys(lhs, spelled, sizeof spelled))
    {
        return -1;
    }
    const char *m = keymap_mode_of(mode);
    snprintf(keys, n, "%s", spelled);
    *mode_out = m;
    return 0;
}

static s32 keymap_user_find(const char *mode, const char *keys)
{
    for (s32 i = 0; i < keymap_state.user_binding_count; i++)
    {
        if (!strcmp(keymap_state.user[i].keys, keys) && !((mode == NULL) != (keymap_state.user[i].mode == NULL)) &&
            (!mode || !strcmp(mode, keymap_state.user[i].mode)))
        {
            return i;
        }
    }
    return -1;
}

static s32 keymap_user_set(const char *mode, const char *lhs, const char *action, const char *args, s32 lua_ref,
                           const char *desc)
{
    char keys[200];
    const char *m;
    if (keymap_user_keys(mode, lhs, &m, keys, sizeof keys))
    {
        return -1;
    }
    s32 i = keymap_user_find(m, keys);
    if (i >= 0)
    { // replaces it, in its place
        keymap_user_forget(&keymap_state.user[i]);
        memmove(&keymap_state.user[i], &keymap_state.user[i + 1],
                sizeof *keymap_state.user * (u64)(keymap_state.user_binding_count - i - 1));
        keymap_state.user_binding_count--;
    }
    if (!keymap_state.user_arena)
    {
        keymap_state.user_arena = arena_create(16 * 1024);
    }
    Arena *arena = keymap_state.user_arena;
    *arena_array_push(arena, keymap_state.user, keymap_state.user_binding_count, keymap_state.user_binding_capacity) =
        (UserEntry){arena_copy_text(arena, m),    arena_copy_text(arena, keys), arena_copy_text(arena, action),
                    arena_copy_text(arena, args), arena_copy_text(arena, desc), lua_ref};
    return 0;
}

static s32 keymap_user_del(const char *mode, const char *lhs)
{
    return keymap_user_set(mode, lhs, NULL, NULL, 0, NULL);
}

static void keymap_user_clear(void)
{
    for (s32 i = 0; i < keymap_state.user_binding_count; i++)
    {
        keymap_user_forget(&keymap_state.user[i]);
    }
    arena_release(keymap_state.user_arena);
    keymap_state.user_arena = NULL;
    keymap_state.user = NULL;
    keymap_state.user_binding_count = keymap_state.user_binding_capacity = 0;
}

static void keymap_forget_lua_refs(void)
{ // (the Lua state is going away)
    for (s32 i = 0; i < keymap_state.user_binding_count; i++)
    {
        keymap_state.user[i].lua_ref = 0;
    }
}

static void keymap_free(void)
{
    keymap_user_clear();
    keymap_clear_resolved();
    keymap_clear_server_actions();
    keymap_mode_exit_all();
    keymap_state.pending_count = 0;
    arena_release(keymap_state.resolved_arena);
    arena_release(keymap_state.actions_arena);
    keymap_state.resolved_arena = keymap_state.actions_arena = NULL;
}

// ---------------------------------------------------------------------------
// modes

static void keymap_mode_enter(const char *name, bool once)
{
    if (keymap_state.active_count == (s32)array_count(keymap_state.active))
    {
        return;
    }
    copy_text(keymap_state.active[keymap_state.active_count].name, sizeof keymap_state.active[0].name, name);
    keymap_state.active[keymap_state.active_count++].once = once;
    app.bar_dirty = true;
}

static void keymap_mode_exit(void)
{
    if (!keymap_state.active_count)
    {
        return;
    }
    keymap_state.active_count--;
    app.bar_dirty = true;
}

static void keymap_mode_exit_all(void)
{
    while (keymap_state.active_count)
    {
        keymap_mode_exit();
    }
}

static const Mode *keymap_mode_named(const char *name)
{
    for (s32 i = 0; i < keymap_state.mode_count; i++)
    {
        if (!strcmp(keymap_state.modes[i].name, name))
        {
            return &keymap_state.modes[i];
        }
    }
    return NULL;
}

// ---------------------------------------------------------------------------
// keys

static void keymap_clear_pending(void)
{
    keymap_state.pending_count = 0;
    keymap_state.pending_mode = NULL;
    app.bar_dirty = true;
}

static bool keymap_same_mode(const char *a, const char *b)
{
    return a == b || (a && b && !strcmp(a, b));
}

static void keymap_perform(const Binding *b, Key last)
{
    key_flush_forward();
    if (!strcmp(b->action, "client.key.forward"))
    { // a Lua function on the server
        Buffer r = {0};
        buffer_append_text(&r, "{\"session_id\":");
        json_quote_str(&r, app.session_id);
        buffer_append_text(&r, ",\"key\":");
        key_spelling_event_json(&r, last, "press");
        if (b->key_count > 1)
        {
            buffer_append_text(&r, ",\"prefix\":[");
            for (s32 i = 0; i < b->key_count - 1; i++)
            {
                if (i)
                {
                    buffer_append_byte(&r, ',');
                }
                json_quote_str(&r, b->spell[i]);
            }
            buffer_append_byte(&r, ']');
        }
        buffer_append_byte(&r, '}');
        rex_call(&app.rex, "client.key", (char *)r.p, NULL, NULL);
        buffer_free(&r);
        return;
    }
    // (copies: the action may change the keymap, which frees the binding)
    ArenaTemp scratch = scratch_begin(NULL);
    char *action = arena_copy_text(scratch.arena, b->action);
    char *args = arena_copy_text(scratch.arena, b->args);
    if (keymap_state.typed_count && args && !strcmp(action, "rextty.cmd"))
    { // the count goes before the command, as a Neovim mapping gets it as a range: 3gt runs :3tabnext
        Json *j = json_parse(args, strlen(args));
        Buffer line = {.arena = scratch.arena}, counted = {.arena = scratch.arena};
        buffer_printf(&line, "%d%s", keymap_state.typed_count, json_get_str(j, "command", ""));
        buffer_append_text(&counted, "{\"command\":");
        json_quote_str(&counted, (char *)line.p);
        buffer_append_byte(&counted, '}');
        args = (char *)counted.p;
        json_free(j);
    }
    action_run(action, args, "key");
    scratch_end(scratch);
}

// is binding i hidden by one before it, for the same keys in the same mode (keymap_find takes the first)?
static bool keymap_is_shadowed(s32 i)
{
    const Binding *b = &keymap_state.bindings[i];
    for (s32 j = 0; j < i; j++)
    {
        const Binding *before = &keymap_state.bindings[j];
        bool same = before->ok && before->key_count == b->key_count && keymap_same_mode(before->mode, b->mode);
        for (s32 k = 0; k < b->key_count && same; k++)
        {
            same = key_eq(before->keys[k], b->keys[k]);
        }
        if (same)
        {
            return true;
        }
    }
    return false;
}

// the first binding we can perform for these keys in this mode
static const Binding *keymap_find(const char *mode, const Key *keys, s32 n, bool *longer)
{
    for (s32 i = 0; i < keymap_state.binding_count; i++)
    {
        const Binding *b = &keymap_state.bindings[i];
        if (!b->ok || b->key_count < n || !keymap_same_mode(b->mode, mode))
        {
            continue;
        }
        bool match = true;
        for (s32 j = 0; j < n && match; j++)
        {
            match = key_eq(b->keys[j], keys[j]);
        }
        if (!match)
        {
            continue;
        }
        *longer = b->key_count > n;
        return b;
    }
    return NULL;
}

static bool keymap_start(const char *mode, Key k, Key raw)
{ // a first key in a mode (or outside, mode NULL)
    bool longer;
    const Binding *b = keymap_find(mode, &k, 1, &longer);
    if (!b)
    {
        return false;
    }
    if (longer)
    { // wait for the rest of the sequence
        keymap_state.pending[0] = k;
        keymap_state.pending_raw[0] = raw;
        copy_text(keymap_state.pending_spell[0], sizeof keymap_state.pending_spell[0], b->spell[0]);
        keymap_state.pending_count = 1;
        keymap_state.pending_mode = b->mode;
        app.bar_dirty = true;
        return true;
    }
    if (keymap_state.active_count && mode && keymap_state.active[keymap_state.active_count - 1].once)
    {
        keymap_mode_exit();
    }
    keymap_perform(b, k);
    return true;
}

static bool keymap_key(Key k)
{
    Key raw = k;
    k = key_spelling_normalize(k);
    keymap_state.replay_count = 0;
    if (keymap_state.pending_count)
    {
        Key keys[KEYMAP_MAX_KEYS];
        memcpy(keys, keymap_state.pending, sizeof *keys * (u64)keymap_state.pending_count);
        keys[keymap_state.pending_count] = k;
        bool longer;
        const Binding *b = keymap_state.pending_count + 1 <= KEYMAP_MAX_KEYS
                               ? keymap_find(keymap_state.pending_mode, keys, keymap_state.pending_count + 1, &longer)
                               : NULL;
        if (!b)
        {
            bool esc = k.cp == KEY_ESC && !k.mods;
            if (!esc)
            { // (NORMAL mode gives these keys to its text side: g, then g, is gg)
                memcpy(keymap_state.replay, keymap_state.pending_raw,
                       sizeof *keymap_state.replay * (u64)keymap_state.pending_count);
                keymap_state.replay[keymap_state.pending_count] = raw;
                keymap_state.replay_count = keymap_state.pending_count + 1;
            }
            keymap_clear_pending();
            return esc; // (escape cancels; another key goes to the pane, the prefix never does)
        }
        if (longer)
        {
            keymap_state.pending[keymap_state.pending_count] = k;
            keymap_state.pending_raw[keymap_state.pending_count] = raw;
            copy_text(keymap_state.pending_spell[keymap_state.pending_count], sizeof keymap_state.pending_spell[0],
                      b->spell[keymap_state.pending_count]);
            keymap_state.pending_count++;
            app.bar_dirty = true;
            return true;
        }
        const char *mode = keymap_state.pending_mode;
        keymap_clear_pending();
        if (mode && keymap_state.active_count && keymap_state.active[keymap_state.active_count - 1].once)
        {
            keymap_mode_exit();
        }
        keymap_perform(b, k);
        return true;
    }
    if (keymap_state.active_count)
    {
        const char *name = keymap_state.active[keymap_state.active_count - 1].name;
        if (keymap_start(name, k, raw))
        {
            return true;
        }
        if (k.cp == KEY_ESC && !k.mods)
        { // escape leaves the mode
            keymap_mode_exit();
            return true;
        }
        const Mode *m = keymap_mode_named(name);
        if (m)
        {
            if (m->exclusive)
            {
                return true; // (ignored)
            }
            for (s32 i = 0; i < m->blocked_count; i++)
            {
                if (key_eq(m->blocked[i], k))
                {
                    return false;
                }
            }
        }
    }
    return keymap_start(mode_name(), k, raw) ||
           keymap_start(NULL, k, raw); // rextty's mode (NORMAL, TERMINAL), then every mode
}

static bool keymap_key_counted(Key k, s32 count)
{
    keymap_state.typed_count = count;
    bool took = keymap_key(k);
    keymap_state.typed_count = 0;
    return took;
}

static s32 keymap_take_replay(Key *out, s32 max)
{
    s32 n = MIN(keymap_state.replay_count, max);
    if (out)
    {
        memcpy(out, keymap_state.replay, sizeof *out * (u64)n);
    }
    keymap_state.replay_count = 0;
    return n;
}

static s32 keymap_pending(Key *keys, s32 max)
{
    s32 n = MIN(keymap_state.pending_count, max);
    memcpy(keys, keymap_state.pending, sizeof *keys * (u64)n);
    return n;
}

// does the binding do what the default i does (not something else bound to its keys)?
static bool keymap_runs_default(const Binding *b, u64 i)
{
    if (!keymap_defaults[i].command)
    {
        return !strcmp(b->action, "rextty.cmdline");
    }
    if (strcmp(b->action, "rextty.cmd") || !b->args)
    {
        return false;
    }
    Json *args = json_parse(b->args, strlen(b->args));
    bool same = !strcmp(json_get_str(args, "command", ""), keymap_defaults[i].command);
    json_free(args);
    return same;
}

// what a binding does, for the clue box: the description from init.lua, rextty's
// own, or what it runs (action_title)
static const char *keymap_binding_desc(const Binding *b, char *buf, u64 n)
{
    char joined[200];
    u64 used = 0;
    joined[0] = 0;
    for (s32 j = 0; j < b->key_count; j++)
    {
        text_append(joined, sizeof joined, &used, j ? ">" : "", b->spell[j]);
    }
    for (s32 u = keymap_state.user_binding_count - 1; u >= 0; u--)
    {
        if (keymap_state.user[u].action && keymap_state.user[u].desc && !strcmp(keymap_state.user[u].keys, joined) &&
            keymap_same_mode(keymap_state.user[u].mode, b->mode))
        {
            return keymap_state.user[u].desc;
        }
    }
    char leader[48];
    keymap_leader_name(leader, sizeof leader);
    for (u64 i = 0; i < array_count(keymap_defaults); i++)
    {
        if (!keymap_same_mode(keymap_defaults[i].mode, b->mode))
        {
            continue;
        }
        char tmp[64];
        snprintf(tmp, sizeof tmp, "%s", keymap_defaults[i].keys);
        s32 k = 0;
        bool same = true;
        for (char *save = NULL, *t = strtok_r(tmp, " ", &save); t && same; t = strtok_r(NULL, " ", &save), k++)
        {
            Key key;
            same = k < b->key_count && key_spelling_parse(!strcmp(t, "L") ? leader : t, &key) &&
                   key_eq(key_spelling_normalize(key), b->keys[k]);
        }
        if (same && k == b->key_count && keymap_runs_default(b, i))
        {
            return keymap_defaults[i].desc;
        }
    }
    action_title(b->action, b->args, buf, n);
    return buf;
}

static void keymap_each_continuation(ClueFn fn, void *context)
{
    if (!keymap_state.pending_count)
    {
        return;
    }
    for (s32 i = 0; i < keymap_state.binding_count; i++)
    {
        const Binding *b = &keymap_state.bindings[i];
        if (!b->ok || b->key_count <= keymap_state.pending_count ||
            !keymap_same_mode(b->mode, keymap_state.pending_mode) || keymap_is_shadowed(i))
        {
            continue;
        }
        bool match = true;
        for (s32 j = 0; j < keymap_state.pending_count && match; j++)
        {
            match = key_eq(b->keys[j], keymap_state.pending[j]);
        }
        if (!match)
        {
            continue;
        }
        char buf[160];
        fn(context, b->keys, b->key_count, keymap_binding_desc(b, buf, sizeof buf));
    }
}

// "ctrl+b" while a sequence waits; the mode's name in a mode; else NULL
static const char *keymap_status(char *buf, u64 n)
{
    if (keymap_state.pending_count)
    {
        u64 used = 0;
        buf[0] = 0;
        for (s32 i = 0; i < keymap_state.pending_count; i++)
        {
            text_append(buf, n, &used, i ? " " : "", keymap_state.pending_spell[i]);
        }
        return buf;
    }
    if (keymap_state.active_count)
    {
        snprintf(buf, n, "%s", keymap_state.active[keymap_state.active_count - 1].name);
        return buf;
    }
    return NULL;
}

static bool keymap_waiting(void)
{
    return keymap_state.pending_count > 0;
}

// ---------------------------------------------------------------------------
// listing

static s32 keymap_count(void)
{
    return keymap_state.binding_count;
}

static bool keymap_get(s32 i, KeymapInfo *out)
{
    if (i < 0 || i >= keymap_state.binding_count)
    {
        return false;
    }
    const Binding *b = &keymap_state.bindings[i];
    u64 used = 0;
    out->keys[0] = 0;
    for (s32 j = 0; j < b->key_count; j++)
    {
        text_append(out->keys, sizeof out->keys, &used, j ? " " : "", b->spell[j]);
    }
    out->action = b->action;
    out->args = b->args;
    out->mode = b->mode;
    out->source = b->source;
    out->ok = b->ok && !keymap_is_shadowed(i); // (in force: what the keys do)
    out->desc = NULL;
    out->lua_ref = 0;
    // the description (and function) from rextty's init.lua, for its own bindings
    for (s32 u = 0; b->source && !strcmp(b->source, KEYMAP_SOURCE_USER) && u < keymap_state.user_binding_count; u++)
    {
        char joined[200];
        snprintf(joined, sizeof joined, "%s", keymap_state.user[u].keys);
        for (char *c = joined; *c; c++)
        {
            if (*c == '>' && c != joined)
            {
                *c = ' ';
            }
        }
        if (!strcmp(joined, out->keys) && keymap_same_mode(keymap_state.user[u].mode, b->mode))
        {
            out->desc = keymap_state.user[u].desc;
            out->lua_ref = keymap_state.user[u].lua_ref;
        }
    }
    return true;
}
