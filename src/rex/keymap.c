// The keymap: Rex resolves it (client.keymap), layering rextty's defaults and the
// account's Rex init.lua, less the bindings rextty's own init.lua takes away.
// rextty matches keys against the user's mappings (mappings.c), then against it, waits
// through sequences (ctrl+b>c), keeps the active modes, and performs what a key is
// bound to: its own action, a server action, or a Lua function on the server (by
// sending the key to client.key).
//
// Keys can be fed with the meaning they have by themselves (a mapping's right side, :normal!): then only rextty's
// defaults are looked at (keymap_state.builtin), whatever was mapped over them or taken away.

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
    Arena *arena;
    Binding *items;
    s32 count, capacity;
} BindingList;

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

// a default or a binding of Rex's that rextty's init.lua takes away
typedef struct
{
    char *mode; // NULL: outside modes
    char *keys; // Rex spelling, keys joined with '>'
} KeymapRemoval;

// what the keys typed so far are
typedef struct
{
    const Mapping *mapping; // the user's, of exactly these keys
    const Binding *binding; // else Rex's
    bool waits;             // a longer one can come of them, and goes before what they are now
    bool binding_waits;     // (that one is Rex's: what a program would do with the keys can't be told apart by time)
} KeymapMatch;

static struct
{
    BindingList bindings; // the resolved keymap, rebuilt with each reply
    BindingList builtin;  // rextty's defaults alone
    Mode *modes;          // (in the bindings' arena)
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
    s32 pending_count;
    bool pending_unmapped; // (fed so: the key after them goes on in the same way)
    f64 pending_at;        // when the last of them came
    KeymapReplay replay;
    bool unmapped; // the keys that come now are fed with their built-in meaning
    struct
    {
        char name[64];
        bool once;
    } active[8];
    s32 active_count;
    // what rextty's init.lua takes away (until the config is read again)
    Arena *removals_arena;
    KeymapRemoval *removals;
    s32 removal_count, removal_capacity;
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
    {N, "ctrl+l", "redraw", "redraw, clear highlights and the done mark"},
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
    {T, "ctrl+\\ ctrl+n", "mode normal", "normal mode"},
    {NULL, "alt+space", "normal", "one normal command, then back again (again: back now)"},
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

static void keymap_clear_list(BindingList *list)
{
    arena_release(list->arena);
    *list = (BindingList){.arena = arena_create(64 * 1024)};
}

static void keymap_clear_resolved(void)
{
    keymap_clear_pending();
    keymap_clear_list(&keymap_state.bindings);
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

static bool keymap_same_mode(const char *a, const char *b)
{
    return a == b || (a && b && !strcmp(a, b));
}

// are these a binding's keys?
static bool keymap_keys_match(const KeymapKeys *keys, const Binding *b)
{
    bool same = keys->count == b->key_count;
    for (s32 i = 0; i < b->key_count && same; i++)
    {
        Key key;
        same = key_spelling_parse(keys->spelling[i], &key) &&
               key_eq(key_spelling_normalize(key), key_spelling_normalize(b->keys[i]));
    }
    return same;
}

static void keymap_add_binding(BindingList *list, const KeymapKeys *keys, const char *action, const char *args,
                               const char *mode, const char *source)
{
    Binding b = {0};
    bool readable = true;
    for (; b.key_count < MIN(keys->count, KEYMAP_MAX_KEYS); b.key_count++)
    {
        const char *spelling = keys->spelling[b.key_count];
        b.spell[b.key_count] = arena_copy_text(list->arena, spelling);
        if (!key_spelling_parse(spelling, &b.keys[b.key_count]))
        {
            readable = false;
        }
    }
    b.action = arena_copy_text(list->arena, action);
    b.args = arena_copy_text(list->arena, args);
    b.mode = arena_copy_text(list->arena, mode);
    b.source = arena_copy_text(list->arena, source);
    bool too_long = keys->count > KEYMAP_MAX_KEYS; // (cut short, it would fire on its first keys)
    b.ok = readable && !too_long && b.key_count > 0 && keymap_is_performable(action);
    *arena_array_push(list->arena, list->items, list->count, list->capacity) = b;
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

// A binding the server sent that runs a command line: is it one of rextty's defaults? They run on this machine (:lua,
// :open), so a server on another one adds none of its own.
static bool keymap_is_ours(const char *action, const Json *args)
{
    if (!strcmp(action, "rextty.cmdline"))
    {
        return true; // (it only opens the command line)
    }
    const char *command = json_get_str(args, "command", NULL);
    for (u64 i = 0; command && i < array_count(keymap_defaults); i++)
    {
        if (keymap_defaults[i].command && !strcmp(keymap_defaults[i].command, command))
        {
            return true;
        }
    }
    return false;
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
        ArenaTemp scratch = scratch_begin(keymap_state.bindings.arena);
        char *args = keymap_json_text(scratch.arena, json_get(e, "args"));
        KeymapKeys keys = {0};
        for (const Json *k = json_first(e, "keys"); k; k = k->next, keys.count++)
        {
            if (keys.count < KEYMAP_MAX_KEYS)
            {
                keys.spelling[keys.count] = k->type == J_STR ? k->s : "";
            }
        }
        keymap_add_binding(&keymap_state.bindings, &keys, action, args, json_get_str(e, "mode", NULL),
                           json_get_str(e, "source", NULL));
        scratch_end(scratch);
    }
}

static void keymap_load_modes(const Json *modes)
{
    for (const Json *m = modes ? modes->child : NULL; m; m = m->next)
    {
        Mode *md = arena_array_push(keymap_state.bindings.arena, keymap_state.modes, keymap_state.mode_count,
                                    keymap_state.mode_capacity);
        *md = (Mode){arena_copy_text(keymap_state.bindings.arena, json_get_str(m, "name", "")),
                     json_get_bool(m, "exclusive", false), NULL, 0};
        const Json *bl = json_get(m, "blocked");
        md->blocked = arena_push_array(keymap_state.bindings.arena, Key, json_len(bl));
        for (const Json *k = bl ? bl->child : NULL; k; k = k->next)
        {
            if (k->type == J_STR && key_spelling_parse(k->s, &md->blocked[md->blocked_count]))
            {
                md->blocked_count++;
            }
        }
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

static void keymap_add_defaults(BindingList *list)
{
    for (s32 i = (s32)array_count(keymap_defaults) - 1; i >= 0; i--)
    {
        KeymapKeys keys;
        keymap_keys_from(&keys, keymap_defaults[i].keys, true);
        Buffer args = {0};
        const char *action = keymap_default_action((u64)i, &args);
        keymap_add_binding(list, &keys, action, (char *)args.p, keymap_defaults[i].mode, KEYMAP_SOURCE_DEFAULTS);
        buffer_free(&args);
    }
}

// without the server (offline, or it refused): rextty's own layers
static void keymap_build_local(void)
{
    keymap_clear_resolved();
    keymap_add_defaults(&keymap_state.bindings);
    keymap_clear_list(&keymap_state.builtin); // (again: the leader may be another)
    keymap_add_defaults(&keymap_state.builtin);
    for (s32 i = 0; i < keymap_state.removal_count; i++)
    {
        const KeymapRemoval *removal = &keymap_state.removals[i];
        KeymapKeys keys;
        keymap_keys_from(&keys, removal->keys, false);
        for (s32 j = 0; j < keymap_state.bindings.count; j++)
        {
            Binding *binding = &keymap_state.bindings.items[j];
            if (keymap_same_mode(removal->mode, binding->mode) && keymap_keys_match(&keys, binding))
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
    { // (it answers what rextty had before a change; the local keymap stays)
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
        s32 nd = 0;
        const char *first = NULL;
        for (const Json *d = json_first(payload, "diagnostics"); d; d = d->next, nd++)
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
        if (!keymap_mode_named(keymap_state.active[i].name))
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
    // what rextty knows now, usable while the server answers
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
    if (keymap_state.removal_count)
    {
        buffer_append_text(&b, ",\"overrides\":[{\"name\":\"" KEYMAP_SOURCE_USER "\",\"bindings\":[],\"removals\":[");
        for (s32 i = 0; i < keymap_state.removal_count; i++)
        {
            const KeymapRemoval *removal = &keymap_state.removals[i];
            keymap_binding_json(&b, keymap_user_key_next, removal->keys, NULL, NULL, removal->mode);
        }
        buffer_append_text(&b, "]}]");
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

// lhs -> Rex keys joined with '>': a Rex sequence ("ctrl+b>c"), one key in any
// notation ("<C-a>", "space", "K"), or keys in Neovim notation ("gx", "<C-w>v",
// "<leader>aa": <leader> is the leader)
static s32 keymap_spell_keys(const char *lhs, char *spelled, u64 n)
{
    u64 used = 0;
    spelled[0] = 0;
    char one[64], k[64];
    const char *plus = strchr(lhs, '+');                                         // (Rex's ctrl+w>h: a modifier's name
    bool seq = strchr(lhs, '>') && !strchr(lhs, '<') && plus && plus - lhs >= 3; // before it, not +> or g+<C-a>)
    bool single = !seq && key_spelling_from_any(lhs, k, sizeof k);
    if (single)
    {
        return snprintf(spelled, n, "%s", k) >= (s32)n ? -1 : 0;
    }
    const char *p = lhs;
    while (*p)
    {
        u64 len;
        const char *close = strchr(p + 1, '>');
        if (seq)
        {
            const char *gt = strchr(p + 1, '>');
            len = gt ? (u64)(gt - p) : strlen(p);
        }
        else if (p[0] == '<' && close && close - p >= 2 && !memchr(p + 1, '<', (u64)(close - p - 2)))
        { // (<<Space> is a < and a space)
            len = (u64)(close - p + 1);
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

static s32 keymap_parse_keys(const char *lhs, Key *keys)
{
    char spelled[160];
    if (keymap_spell_keys(lhs, spelled, sizeof spelled))
    {
        return -1;
    }
    KeymapKeys split;
    keymap_keys_from(&split, spelled, false);
    if (split.count > KEYMAP_MAX_KEYS)
    {
        fail("%s: at most %d keys", lhs, KEYMAP_MAX_KEYS);
        return -1;
    }
    for (s32 i = 0; i < split.count; i++)
    {
        if (!key_spelling_parse(split.spelling[i], &keys[i]))
        {
            fail("can't read the key '%s'", split.spelling[i]);
            return -1;
        }
        keys[i] = key_spelling_normalize(keys[i]);
    }
    return split.count;
}

static s32 keymap_remove(const char *mode, const char *lhs)
{
    char keys[160];
    if (keymap_spell_keys(lhs, keys, sizeof keys))
    {
        return -1;
    }
    mode = mapping_mode_of(mode);
    for (s32 i = 0; i < keymap_state.removal_count; i++)
    {
        if (!strcmp(keymap_state.removals[i].keys, keys) && keymap_same_mode(mode, keymap_state.removals[i].mode))
        {
            return 0;
        }
    }
    if (!keymap_state.removals_arena)
    {
        keymap_state.removals_arena = arena_create(4 * 1024);
    }
    Arena *arena = keymap_state.removals_arena;
    *arena_array_push(arena, keymap_state.removals, keymap_state.removal_count, keymap_state.removal_capacity) =
        (KeymapRemoval){arena_copy_text(arena, mode), arena_copy_text(arena, keys)};
    return 0;
}

static void keymap_removals_clear(void)
{
    arena_release(keymap_state.removals_arena);
    keymap_state.removals_arena = NULL;
    keymap_state.removals = NULL;
    keymap_state.removal_count = keymap_state.removal_capacity = 0;
}

static void keymap_free(void)
{
    keymap_removals_clear();
    keymap_clear_pending();
    keymap_clear_server_actions();
    keymap_mode_exit_all();
    arena_release(keymap_state.bindings.arena);
    arena_release(keymap_state.builtin.arena);
    arena_release(keymap_state.actions_arena);
    keymap_state.bindings = keymap_state.builtin = (BindingList){0};
    keymap_state.modes = NULL;
    keymap_state.mode_count = keymap_state.mode_capacity = 0;
    keymap_state.actions_arena = NULL;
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

// ---------------------------------------------------------------------------
// keys

static void keymap_clear_pending(void)
{
    keymap_state.pending_count = 0;
    app.bar_dirty = true;
}

static void keymap_perform(const Binding *b, Key last)
{
    key_flush_forward();
    s32 count = normal_count_alone();
    normal_count_drop();
    mode_trip_done();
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
        rex_call(&app.rex, "client.key", (char *)r.p, NULL);
        buffer_free(&r);
        return;
    }
    if (count && !strcmp(b->action, "rextty.cmdline"))
    { // (3: opens the command line with the count in it: a mapping to :tabnext<CR> gets it too)
        char typed[16];
        snprintf(typed, sizeof typed, "%d", count);
        command_line(typed);
        return;
    }
    // (copies: the action may change the keymap, which frees the binding)
    ArenaTemp scratch = scratch_begin(NULL);
    char *action = arena_copy_text(scratch.arena, b->action);
    char *args = arena_copy_text(scratch.arena, b->args);
    if (count && args && !strcmp(action, "rextty.cmd"))
    { // the count goes before the command, as a Neovim mapping gets it as a range: 3gt runs :3tabnext
        Json *j = json_parse(args, strlen(args));
        Buffer line = {.arena = scratch.arena}, counted = {.arena = scratch.arena};
        buffer_printf(&line, "%d%s", count, json_get_str(j, "command", ""));
        buffer_append_text(&counted, "{\"command\":");
        json_quote_str(&counted, (char *)line.p);
        buffer_append_byte(&counted, '}');
        args = (char *)counted.p;
        json_free(j);
    }
    action_run(action, args, "key");
    scratch_end(scratch);
}

// is binding i hidden by a mapping, or by a binding before it, for the same keys in the same mode?
static bool keymap_is_shadowed(s32 i)
{
    const Binding *b = &keymap_state.bindings.items[i];
    bool longer;
    if (mapping_find(b->mode, "", b->keys, b->key_count, &longer) ||
        mapping_find(NULL, "", b->keys, b->key_count, &longer))
    {
        return true;
    }
    for (s32 j = 0; j < i; j++)
    {
        const Binding *before = &keymap_state.bindings.items[j];
        if (before->ok && before->key_count == b->key_count && keymap_same_mode(before->mode, b->mode) &&
            keys_equal(before->keys, b->keys, b->key_count))
        {
            return true;
        }
    }
    return false;
}

static void keymap_match_mapping(KeymapMatch *match, const char *mode, const char *buffer_id, const Key *keys,
                                 s32 count)
{
    const Mapping *mapping = mapping_find(mode, buffer_id, keys, count, &match->waits);
    match->mapping = match->mapping ? match->mapping : mapping;
}

// the first binding we can perform that begins with these keys, in this mode
static void keymap_match_binding(KeymapMatch *match, const BindingList *list, const char *mode, const Key *keys,
                                 s32 count)
{
    for (s32 i = 0; i < list->count && !match->mapping && !match->binding && !match->binding_waits; i++)
    {
        const Binding *b = &list->items[i];
        if (b->ok && b->key_count >= count && keymap_same_mode(b->mode, mode) && keys_equal(b->keys, keys, count))
        {
            match->binding_waits = b->key_count > count;
            match->binding = match->binding_waits ? NULL : b;
        }
    }
}

// the Rex mode that is on, or NULL
static const char *keymap_active_mode(void)
{
    return keymap_state.active_count ? keymap_state.active[keymap_state.active_count - 1].name : NULL;
}

// What these keys are. First the focused buffer's own mappings, then a Rex mode that is on, then the user's mappings,
// then Rex's bindings; each in the mode rextty is in, then in every mode. (After an operator, the bindings wait for
// NORMAL's text keys: mode_key.) unmapped: the keys' built-in meaning only.
static KeymapMatch keymap_match(const Key *keys, s32 count, bool unmapped)
{
    KeymapMatch match = {0};
    bool has_bindings = app.mode != MODE_NORMAL || !normal_busy() || normal_count_alone();
    const char *mode = app.mode != MODE_NORMAL ? "terminal" : normal_mode_word();
    const BindingList *list = unmapped ? &keymap_state.builtin : &keymap_state.bindings;
    if (!unmapped)
    {
        if (app.focused_buffer[0])
        {
            keymap_match_mapping(&match, mode, app.focused_buffer, keys, count);
        }
        const char *active = keymap_active_mode();
        bool blocked = false;
        if (active)
        {
            keymap_match_mapping(&match, active, "", keys, count);
            if (has_bindings)
            {
                keymap_match_binding(&match, list, active, keys, count);
            }
            const Mode *known = keymap_mode_named(active);
            blocked = known && known->exclusive;
            for (s32 i = 0; known && i < known->blocked_count && !blocked; i++)
            {
                blocked = key_eq(known->blocked[i], keys[0]);
            }
            has_bindings &= !blocked;
        }
        if (!blocked)
        {
            keymap_match_mapping(&match, mode, "", keys, count);
            keymap_match_mapping(&match, NULL, "", keys, count);
        }
    }
    if (has_bindings)
    {
        keymap_match_binding(&match, list, mode_name(), keys, count);
        keymap_match_binding(&match, list, NULL, keys, count);
    }
    match.waits = (match.waits && !(match.mapping && match.mapping->nowait)) || match.binding_waits;
    return match;
}

// what the first count of the pending keys are now runs
static void keymap_run_match(const KeymapMatch *match, s32 count)
{
    Key last = keymap_state.pending[count - 1];
    keymap_clear_pending();
    s32 active = keymap_state.active_count - 1;
    const char *mode = match->mapping ? match->mapping->mode : match->binding->mode;
    if (active >= 0 && keymap_state.active[active].once && mode && !strcmp(mode, keymap_state.active[active].name))
    {
        keymap_mode_exit();
    }
    if (match->mapping)
    {
        key_flush_forward();
        mapping_run(match->mapping);
    }
    else
    {
        keymap_perform(match->binding, last);
    }
}

// The pending keys won't become a longer sequence: next came after them (NULL: time passed). What their first keys are
// runs, and the rest are typed again; if they are nothing, all are, the first with no mapping, as in Neovim. True if
// escape only cancelled them.
static bool keymap_give_up(const Key *next)
{
    s32 count = keymap_state.pending_count, used = count;
    KeymapMatch match = {0};
    for (; used > 0; used--)
    {
        match = keymap_match(keymap_state.pending, used, keymap_state.pending_unmapped);
        if (match.mapping || match.binding)
        {
            break;
        }
    }
    bool is_escape = next && next->cp == KEY_ESC && !next->mods;
    if (!used && is_escape && app.mode == MODE_NORMAL && !normal_keys_run(keymap_state.pending_raw, count))
    {
        keymap_clear_pending();
        return true;
    }
    KeymapReplay replay = {.first_plain = !used, .unmapped = keymap_state.pending_unmapped};
    for (s32 i = used; i < count; i++)
    {
        replay.keys[replay.count++] = keymap_state.pending_raw[i];
    }
    if (next)
    {
        replay.keys[replay.count++] = *next;
    }
    if (used)
    {
        keymap_run_match(&match, used);
    }
    else
    {
        keymap_clear_pending();
    }
    keymap_state.replay = replay; // (what ran may have had keys of its own)
    return false;
}

static bool keymap_key(Key k)
{
    Key raw = k;
    k = key_spelling_normalize(k);
    s32 count = keymap_state.pending_count;
    bool unmapped = count ? keymap_state.pending_unmapped : keymap_state.unmapped;
    keymap_state.replay.count = 0;
    if (count < KEYMAP_MAX_KEYS)
    {
        keymap_state.pending[count] = k; // (it counts only once pending_count says so)
        keymap_state.pending_raw[count] = raw;
        KeymapMatch match = keymap_match(keymap_state.pending, count + 1, unmapped);
        if (match.waits)
        { // wait for the rest of the sequence
            keymap_state.pending_count = count + 1;
            keymap_state.pending_unmapped = unmapped;
            keymap_state.pending_at = time_now_ms();
            app.bar_dirty = true;
            return true;
        }
        if (match.mapping || match.binding)
        {
            keymap_run_match(&match, count + 1);
            return true;
        }
    }
    if (count)
    {
        return keymap_give_up(&raw);
    }
    const char *active = unmapped ? NULL : keymap_active_mode();
    if (active && k.cp == KEY_ESC && !k.mods)
    { // escape leaves the mode
        keymap_mode_exit();
        return true;
    }
    const Mode *mode = active ? keymap_mode_named(active) : NULL;
    return mode && mode->exclusive; // (ignored)
}

static bool keymap_timeout(f64 now, f64 *wake)
{
    s32 count = keymap_state.pending_count;
    if (!count || app.opt.timeout_ms < 0)
    {
        return false;
    }
    KeymapMatch match = keymap_match(keymap_state.pending, count, keymap_state.pending_unmapped);
    bool runs = match.mapping || match.binding ||
                (!match.binding_waits && (app.mode != MODE_NORMAL || normal_keys_run(keymap_state.pending_raw, count)));
    if (!runs)
    {
        return false; // (they are only a beginning: the clue box says what of)
    }
    f64 due = keymap_state.pending_at + app.opt.timeout_ms;
    if (now < due)
    {
        *wake = MIN(*wake, due);
        return false;
    }
    keymap_give_up(NULL);
    return true;
}

static KeymapReplay keymap_take_replay(void)
{
    KeymapReplay replay = keymap_state.replay;
    keymap_state.replay.count = 0;
    return replay;
}

static bool keymap_is_unmapped(void)
{
    return keymap_state.unmapped;
}

static bool keymap_set_unmapped(bool unmapped)
{
    bool before = keymap_state.unmapped;
    keymap_state.unmapped = unmapped;
    return before;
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

// rextty's own description of a binding that does what the default of its keys does, else NULL
static const char *keymap_default_desc(const Binding *b)
{
    for (u64 i = 0; i < array_count(keymap_defaults); i++)
    {
        KeymapKeys keys;
        keymap_keys_from(&keys, keymap_defaults[i].keys, true);
        if (keymap_same_mode(keymap_defaults[i].mode, b->mode) && keymap_keys_match(&keys, b) &&
            keymap_runs_default(b, i))
        {
            return keymap_defaults[i].desc;
        }
    }
    return NULL;
}

static void keymap_each_continuation(ClueFn fn, void *context)
{
    s32 count = keymap_state.pending_count;
    const Key *pending = keymap_state.pending;
    bool unmapped = keymap_state.pending_unmapped;
    const char *active = keymap_active_mode(), *own = app.mode != MODE_NORMAL ? "terminal" : normal_mode_word();
    for (s32 i = 0; count && !unmapped && i < mapping_count(); i++)
    {
        const Mapping *mapping = mapping_at(i);
        bool here = !mapping->mode || !strcmp(mapping->mode, own) || (active && !strcmp(mapping->mode, active));
        if (here && mapping->key_count > count && keys_equal(mapping->keys, pending, count) &&
            (!mapping->buffer_id[0] || !strcmp(mapping->buffer_id, app.focused_buffer)))
        {
            fn(context, mapping->keys, mapping->key_count, mapping->desc ? mapping->desc : mapping_runs(mapping));
        }
    }
    const BindingList *list = unmapped ? &keymap_state.builtin : &keymap_state.bindings;
    for (s32 i = 0; count && i < list->count; i++)
    {
        const Binding *b = &list->items[i];
        bool here = !b->mode || !strcmp(b->mode, mode_name()) || (active && !strcmp(b->mode, active));
        if (here && b->ok && b->key_count > count && keys_equal(b->keys, pending, count) &&
            (unmapped || !keymap_is_shadowed(i)))
        {
            char title[160];
            const char *desc = keymap_default_desc(b);
            if (!desc)
            {
                action_title(b->action, b->args, title, sizeof title), desc = title;
            }
            fn(context, b->keys, b->key_count, desc);
        }
    }
}

static void keymap_notation(const Key *keys, s32 count, char *out, u64 size)
{
    u64 used = 0;
    out[0] = 0;
    for (s32 i = 0; i < count; i++)
    {
        char name[32];
        key_name(key_spelling_denormalize(keys[i]), name, sizeof name);
        text_append(out, size, &used, "", name);
    }
}

// "<C-w>" while a sequence waits; the mode's name in a mode; else NULL
static const char *keymap_status(char *buf, u64 n)
{
    if (keymap_state.pending_count)
    {
        u64 used = 0;
        buf[0] = 0;
        for (s32 i = 0; i < keymap_state.pending_count; i++)
        {
            char name[32];
            key_name(key_spelling_denormalize(keymap_state.pending[i]), name, sizeof name);
            text_append(buf, n, &used, "", name);
        }
        return buf;
    }
    const char *active = keymap_active_mode();
    if (active)
    {
        snprintf(buf, n, "%s", active);
    }
    return active ? buf : NULL;
}

static bool keymap_waiting(void)
{
    return keymap_state.pending_count > 0;
}

// ---------------------------------------------------------------------------
// listing

static s32 keymap_count(void)
{
    return keymap_state.bindings.count;
}

static bool keymap_get(s32 i, KeymapInfo *out)
{
    if (i < 0 || i >= keymap_state.bindings.count)
    {
        return false;
    }
    const Binding *b = &keymap_state.bindings.items[i];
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
    out->desc = keymap_default_desc(b);
    out->key_list = b->keys, out->key_count = b->key_count;
    return true;
}
