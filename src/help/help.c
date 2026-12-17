// rextty's help (:help): pages in Neovim's help format (doc/*.txt, compiled in as help_pages.h), shown in a floating
// pane that NORMAL mode reads, with |links| to *tags*. The pane runs a small reader (help_reader_command) that
// prints a file rextty writes and waits for the next one; rextty jumps to a tag by finding it in the pane's text.

typedef struct
{
    const char *name; // "options.txt"
    const char *text;
} HelpPage;

#include "help_pages.h"

typedef struct
{
    char *name; // without its stars: "'leader'", ":tabnew"
    s32 page;   // its page in help_pages; the index's: array_count(help_pages)
} HelpTag;

enum
{
    HELP_MAX_JUMPS = 64, // the places ctrl+o and ctrl+i go through
    HELP_MAX_TAG = 120,
};

static struct
{
    Arena *arena; // the tags and the index (until the program ends)
    HelpTag *tags;
    s32 tag_count, tag_capacity;
    char *index_text; // index.txt, made from rextty's own tables (help_index)
    char path[1024];  // the help, as the pane shows it, in the data folder (written once a run)
    HelpReader reader;
    HelpPlace jumps[HELP_MAX_JUMPS]; // where jumps came from, oldest first (Neovim's jump list)
    s32 jump_count;
    s32 jump_index; // the place shown; jump_count: the newest, not stored yet
} help_state;

// ---------------------------------------------------------------------------
// the text: tags and links

// a tag's or a link's name at s (after its opening * or |), its size; 0 if it isn't one (the same rule as Neovim's
// helptags: no spaces, and the closing mark followed by a space, the line's end or punctuation)
static u64 help_mark_size(const char *s, char mark)
{
    u64 size = 0;
    while (s[size] && s[size] != mark && s[size] != ' ' && s[size] != '\t' && s[size] != '\n' && s[size] != '|' &&
           s[size] != '*')
    {
        size++;
    }
    if (!size || size >= HELP_MAX_TAG || s[size] != mark)
    {
        return 0;
    }
    char after = s[size + 1];
    return !after || strchr(" \t\n.,;:)'\"", after) ? size : 0;
}

// a mark (* or |) starts at s: after the line's start, a space, or an opening bracket
static bool help_mark_starts(const char *text, const char *s)
{
    return s == text || strchr(" \t\n(", s[-1]);
}

// (a star in code is a tag too: no tags in code)
static void help_tags_add(const char *text, s32 page)
{
    for (const char *s = text; *s; s++)
    {
        if (*s != '*' || !help_mark_starts(text, s))
        {
            continue;
        }
        u64 size = help_mark_size(s + 1, '*');
        if (size)
        {
            *arena_array_push(help_state.arena, help_state.tags, help_state.tag_count, help_state.tag_capacity) =
                (HelpTag){arena_push_text(help_state.arena, s + 1, size), page};
            s += size + 1;
        }
    }
}

static void help_index(Buffer *out);

static void help_load(void)
{
    if (help_state.arena)
    {
        return;
    }
    help_state.arena = arena_create(64 * 1024);
    for (u64 i = 0; i < array_count(help_pages); i++)
    {
        help_tags_add(help_pages[i].text, (s32)i);
    }
    Buffer index = {.arena = help_state.arena};
    help_index(&index);
    help_state.index_text = (char *)index.p;
    help_tags_add(help_state.index_text, (s32)array_count(help_pages));
}

static s32 help_tag_find(const char *name, bool any_case)
{
    for (s32 i = 0; i < help_state.tag_count; i++)
    {
        if (any_case ? !strcasecmp(help_state.tags[i].name, name) : !strcmp(help_state.tags[i].name, name))
        {
            return i;
        }
    }
    return -1;
}

// The tag for a topic, as Neovim finds one: the tag itself, else one that differs only in case, else the topic as
// a command (":"), an option ('quotes'), a function ("()"), and last the shortest tag that has the topic in it.
// -1 if none (fail(), naming the closest tags).
static s32 help_lookup(const char *topic)
{
    help_load();
    if (!*topic)
    {
        return help_tag_find("help.txt", false);
    }
    s32 found = help_tag_find(topic, false);
    for (s32 any_case = 0; found < 0 && any_case < 2; any_case++)
    {
        char forms[4][HELP_MAX_TAG + 8];
        snprintf(forms[0], sizeof forms[0], "%s", topic);
        snprintf(forms[1], sizeof forms[1], ":%s", topic);
        snprintf(forms[2], sizeof forms[2], "'%s'", topic);
        snprintf(forms[3], sizeof forms[3], "%s()", topic);
        for (u64 i = 0; i < array_count(forms) && found < 0; i++)
        {
            found = help_tag_find(forms[i], any_case);
        }
    }
    u64 best_size = 0;
    for (s32 i = 0; found < 0 && i < help_state.tag_count; i++)
    {
        const char *name = help_state.tags[i].name;
        if (strcasestr(name, topic) && (!best_size || strlen(name) < best_size))
        {
            best_size = strlen(name);
            found = i;
        }
    }
    for (s32 i = 0; i < help_state.tag_count && found < 0; i++)
    {
        if (strcasestr(help_state.tags[i].name, topic))
        {
            found = i;
        }
    }
    if (found >= 0)
    {
        return found;
    }
    // the closest, for the message
    s32 best[3] = {-1, -1, -1}, best_score[3] = {-1, -1, -1};
    for (s32 i = 0; i < help_state.tag_count; i++)
    {
        s32 score = fuzzy_score(help_state.tags[i].name, topic, NULL, 0);
        for (s32 k = 0; k < 3 && score >= 0; k++)
        {
            if (score > best_score[k])
            {
                for (s32 m = 2; m > k; m--)
                {
                    best[m] = best[m - 1], best_score[m] = best_score[m - 1];
                }
                best[k] = i, best_score[k] = score;
                break;
            }
        }
    }
    char closest[400] = "";
    u64 used = 0;
    for (s32 k = 0; k < 3 && best[k] >= 0; k++)
    {
        text_append(closest, sizeof closest, &used, k ? ", " : " (closest: ", help_state.tags[best[k]].name);
    }
    if (used)
    {
        text_append(closest, sizeof closest, &used, "", ")");
    }
    fail("help: no help for %.80s%s", topic, closest);
    return -1;
}

static inline const char *help_tag_name(s32 tag)
{
    return tag >= 0 && tag < help_state.tag_count ? help_state.tags[tag].name : "";
}

// ---------------------------------------------------------------------------
// the text as the pane shows it: colours from the theme's palette (so they follow it), links as OSC 8 links

#define HELP_SGR_TAG "\x1b[35m"
#define HELP_SGR_LINK "\x1b[36;4m"
#define HELP_SGR_CODE "\x1b[33m"
#define HELP_SGR_ARG "\x1b[32m"
#define HELP_SGR_KEY "\x1b[34m"
#define HELP_SGR_HEADING "\x1b[1m"
#define HELP_SGR_RULE "\x1b[90m"
#define HELP_SGR_EXAMPLE "\x1b[32m"
#define HELP_SGR_OFF "\x1b[0m"

// a key in Neovim's notation: <CR>, <C-o>, <leader>
static u64 help_key_size(const char *s)
{
    if (s[0] != '<')
    {
        return 0;
    }
    u64 size = 1;
    while (isalnum((u8)s[size]) || s[size] == '-')
    {
        size++;
    }
    return size > 1 && s[size] == '>' ? size + 1 : 0;
}

// The two marks hidden before i (a link's bars, code's backticks) given back as spaces where a column of a table
// follows (two spaces or more), so the columns stay where they were written; in prose, the words close up.
static void help_keep_column(Buffer *out, const char *line, u64 size, u64 i)
{
    if (i + 1 < size && line[i] == ' ' && line[i + 1] == ' ')
    {
        buffer_append_text(out, "  ");
    }
}

// one line's text, with its marks shown (ansi) or as they are
static void help_render_line(Buffer *out, const char *line, u64 size)
{
    for (u64 i = 0; i < size;)
    {
        const char *s = line + i;
        u64 mark;
        if (*s == '|' && help_mark_starts(line, s) && (mark = help_mark_size(s + 1, '|')) && i + mark + 2 <= size)
        { // a link: OSC 8 to rextty-help:TAG, the bars hidden (and given back as spaces before spaces, for tables)
            buffer_printf(out,
                          "\x1b]8;;" HELP_LINK_SCHEME "%.*s\x1b\\" HELP_SGR_LINK "%.*s" HELP_SGR_OFF "\x1b]8;;\x1b\\",
                          (s32)mark, s + 1, (s32)mark, s + 1);
            i += mark + 2;
            help_keep_column(out, line, size, i);
            continue;
        }
        if (*s == '*' && help_mark_starts(line, s) && (mark = help_mark_size(s + 1, '*')) && i + mark + 2 <= size)
        {
            buffer_printf(out, HELP_SGR_TAG "%.*s" HELP_SGR_OFF, (s32)mark + 2, s);
            i += mark + 2;
            continue;
        }
        if (*s == '`')
        { // (code doesn't cross a table's gap between columns: a key that is a backtick, `{mark}, is plain)
            const char *end = memchr(s + 1, '`', size - i - 1);
            if (end && end > s + 1 && !memmem(s + 1, (u64)(end - s - 1), "   ", 3))
            {
                u64 code = (u64)(end - s - 1);
                buffer_printf(out, HELP_SGR_CODE "%.*s" HELP_SGR_OFF, (s32)code, s + 1);
                i += code + 2;
                help_keep_column(out, line, size, i);
                continue;
            }
        }
        if (*s == '{')
        {
            const char *end = memchr(s + 1, '}', size - i - 1);
            u64 arg = end ? (u64)(end - s + 1) : 0;
            bool plain = arg > 2;
            for (u64 k = 1; k + 1 < arg && plain; k++)
            {
                plain = isalnum((u8)s[k]) || s[k] == '-' || s[k] == '_';
            }
            if (plain)
            {
                buffer_printf(out, HELP_SGR_ARG "%.*s" HELP_SGR_OFF, (s32)arg, s);
                i += arg;
                continue;
            }
        }
        u64 key = help_key_size(s);
        if (key && i + key <= size)
        {
            buffer_printf(out, HELP_SGR_KEY "%.*s" HELP_SGR_OFF, (s32)key, s);
            i += key;
            continue;
        }
        buffer_append_byte(out, (u8)*s);
        i++;
    }
}

// a line of = or - only: a rule between sections
static bool help_line_is_rule(const char *line, u64 size)
{
    if (size < 10)
    {
        return false;
    }
    for (u64 i = 0; i < size; i++)
    {
        if (line[i] != line[0] || (line[0] != '=' && line[0] != '-'))
        {
            return false;
        }
    }
    return true;
}

// a heading: words in capitals before its tags ("OPTIONS  *options*")
static bool help_line_is_heading(const char *line, u64 size)
{
    s32 letters = 0;
    for (u64 i = 0; i < size && line[i] != '*'; i++)
    {
        if (islower((u8)line[i]))
        {
            return false;
        }
        letters += isupper((u8)line[i]) != 0;
    }
    return letters >= 2;
}

// one page: example blocks (after a line ending in ">", until "<" or a line that isn't indented) in their colour
static void help_render_page(Buffer *out, const char *text, bool ansi)
{
    if (!ansi)
    {
        buffer_append_text(out, text);
        return;
    }
    bool example = false;
    for (const char *line = text; *line;)
    {
        const char *newline = strchr(line, '\n');
        u64 size = newline ? (u64)(newline - line) : strlen(line);
        if (example && size && line[0] != ' ' && line[0] != '\t')
        {
            example = false;
            if (line[0] == '<')
            { // (the end mark itself isn't shown)
                line++, size--;
            }
        }
        if (example)
        {
            buffer_printf(out, HELP_SGR_EXAMPLE "%.*s" HELP_SGR_OFF, (s32)size, line);
        }
        else if (help_line_is_rule(line, size))
        {
            buffer_printf(out, HELP_SGR_RULE "%.*s" HELP_SGR_OFF, (s32)size, line);
        }
        else
        {
            bool starts_example = size && line[size - 1] == '>' && (size == 1 || line[size - 2] == ' ');
            u64 shown = starts_example ? size - 1 : size;
            bool heading = help_line_is_heading(line, shown);
            if (heading)
            {
                buffer_append_text(out, HELP_SGR_HEADING);
            }
            help_render_line(out, line, shown);
            if (heading)
            {
                buffer_append_text(out, HELP_SGR_OFF);
            }
            example = starts_example;
        }
        buffer_append_byte(out, '\n');
        line += size + (newline != NULL);
    }
}

// index.txt: every command, option, action, NORMAL command and default key, from rextty's own tables (so it can't
// fall behind them), each linking to its help
static void help_index(Buffer *out)
{
    buffer_append_text(out, "*index.txt*  Every command, option, action and key, in one list\n\n"
                            "rextty writes this page itself, from its own tables.\n\n");
    buffer_append_text(out, "==============================================================================\n"
                            "COMMANDS                                                     *index-commands*\n\n");
    for (u64 i = 0; i < array_count(commands); i++)
    {
        char tag[64];
        snprintf(tag, sizeof tag, "|:%s|", commands[i].name);
        buffer_printf(out, "%-22s %s\n", tag, commands[i].help);
    }
    buffer_append_text(out, "\n==============================================================================\n"
                            "OPTIONS                                                       *index-options*\n\n");
    for (u64 i = 0; i < array_count(options); i++)
    {
        char tag[64];
        snprintf(tag, sizeof tag, "|'%s'|", options[i].name);
        buffer_printf(out, "%s\n", tag);
    }
    buffer_append_text(out, "\n==============================================================================\n"
                            "ACTIONS                                                       *index-actions*\n\n"
                            "Rex's actions that rextty performs: what a key in Rex's init.lua can be bound\n"
                            "to (|rex-actions|). Each runs the command named; |:action| runs one.\n\n");
    for (u64 i = 0; i < array_count(actions); i++)
    {
        buffer_printf(out, "*%s*\n    %s", actions[i].name, actions[i].title);
        if (actions[i].cmd)
        {
            const char *space = strchr(actions[i].cmd, ' ');
            buffer_printf(out, ": |:%.*s|%s", space ? (s32)(space - actions[i].cmd) : (s32)strlen(actions[i].cmd),
                          actions[i].cmd, space ? space : "");
        }
        buffer_append_byte(out, '\n');
    }
    buffer_append_text(out, "\n==============================================================================\n"
                            "NORMAL MODE                                                    *index-normal*\n\n"
                            "NORMAL mode's commands by name (what |rextty.keymap.set()| takes), with their\n"
                            "keys (|normal.txt|). n: NORMAL, v: visual, o: after an operator.\n\n");
    for (s32 cmd = 0; cmd < NCMDS; cmd++)
    {
        char keys[160] = "";
        u64 used = 0;
        for (u64 i = 0; i < array_count(normal_defaults); i++)
        {
            if ((s32)normal_defaults[i].cmd == cmd)
            {
                text_append(keys, sizeof keys, &used, used ? "  " : "", normal_defaults[i].lhs);
            }
        }
        buffer_printf(out, "*normal-%s*\n    %s.  %s\n", normal_commands[cmd].name, normal_commands[cmd].desc, keys);
    }
    char leader[48];
    keymap_leader_name(leader, sizeof leader);
    buffer_printf(out,
                  "\n==============================================================================\n"
                  "DEFAULT KEYS                                                    *index-keys*\n\n"
                  "rextty's own keys (|keys.txt|), with the leader (|'leader'|) as it is now:\n"
                  "%s. In TERMINAL mode: t; in NORMAL mode: n; in both: nt.\n\n",
                  leader);
    for (u64 i = 0; i < array_count(keymap_defaults); i++)
    {
        char spelled[96] = "";
        u64 used = 0;
        for (const char *next = keymap_defaults[i].keys; next;)
        {
            char key[64];
            next = keymap_default_key_next(next, key, sizeof key);
            text_append(spelled, sizeof spelled, &used, used ? " " : "", key);
        }
        const char *mode = keymap_defaults[i].mode, *command = keymap_defaults[i].command;
        u64 name_size = command ? strcspn(command, " ") : 0;
        buffer_printf(out, "%-3s %-24s %s (",
                      !mode                     ? "nt"
                      : !strcmp(mode, "normal") ? "n"
                                                : "t",
                      spelled, keymap_defaults[i].desc ? keymap_defaults[i].desc : "");
        if (command)
        {
            buffer_printf(out, "|:%.*s|%s)\n", (s32)name_size, command, command + name_size);
        }
        else
        {
            buffer_append_text(out, "|:|)\n");
        }
    }
}

// where a tag is defined in a text: the offset of its line, or -1
static inline s64 help_tag_line_offset(const char *text, const char *tag)
{
    u64 size = strlen(tag);
    for (const char *s = text; (s = strchr(s, '*')); s++)
    {
        if (help_mark_starts(text, s) && !strncmp(s + 1, tag, size) && s[size + 1] == '*' &&
            help_mark_size(s + 1, '*') == size)
        {
            while (s > text && s[-1] != '\n')
            {
                s--;
            }
            return s - text;
        }
    }
    return -1;
}

// The whole help: every page, then the index. ansi: as the pane shows it, else as written.
static void help_text(Buffer *out, bool ansi)
{
    help_load();
    for (u64 i = 0; i < array_count(help_pages); i++)
    {
        help_render_page(out, help_pages[i].text, ansi);
        buffer_append_byte(out, '\n');
    }
    help_render_page(out, help_state.index_text, ansi);
}

// ---------------------------------------------------------------------------
// the help pane

// A pane that shows a file and waits for the next: rextty types "GENERATION PATH" into it. Each text ends with a
// hidden mark of its generation, so rextty knows when all of it is there.
static void help_reader_command(Buffer *b, u64 generation, const char *path, const char *label)
{
    // (what is typed into it by mistake, in TERMINAL mode, is not a generation and a file: it's left alone, and
    // ctrl+c and ctrl+d don't end it)
    static const char script[] =
        "stty -echo 2>/dev/null; trap '' INT QUIT TSTP; printf '\\033[?25l'; n=$1; f=$2\n"
        "while :; do\n"
        "  printf '\\033[0m\\033[H\\033[2J\\033[3J'; cat -- \"$f\"; printf '\\033[8mrextty-page-%s.\\033[0m' \"$n\"\n"
        "  while :; do\n"
        "    IFS=' ' read -r n f || { [ -t 0 ] || exit 0; continue; }\n"
        "    case $n in ''|*[!0-9]*) continue ;; esac\n"
        "    [ -r \"$f\" ] && break\n"
        "  done\n"
        "done\n";
    buffer_append_text(b, "{\"flavor\":\"" SHELL_FLAVOR "\",\"label\":");
    json_quote_str(b, label);
    buffer_append_text(b, ",\"options\":{\"shell\":\"none\",\"login\":false,\"command\":[\"sh\",\"-c\",");
    json_quote_str(b, script);
    buffer_append_byte(b, ',');
    json_quote_str(b, label);
    buffer_printf(b, ",\"%" PRIu64 "\",", generation);
    json_quote_str(b, path);
    buffer_append_text(b, "]}}");
}

// the hidden mark at the end of a text the reader shows
static void help_reader_mark(char *out, u64 n, u64 generation)
{
    snprintf(out, n, "rextty-page-%" PRIu64 ".", generation); // (the dot: 1 isn't found in 12)
}

// The reader's next generation. Generations start from a number of this run's own (its pid and the time), so the
// mark of a text another run gave a pane it adopts isn't taken for this run's.
static u64 help_reader_next(HelpReader *reader)
{
    if (!reader->generation)
    {
        reader->generation = ((u64)getpid() << 32) | ((u64)time(NULL) & 0xffffffffu);
    }
    return ++reader->generation;
}

static Pane *help_pane_find(const char *block_id)
{
    for (s32 i = 0; i < app.pane_count && *block_id; i++)
    {
        if (!strcmp(app.panes[i]->block_id, block_id))
        {
            return app.panes[i];
        }
    }
    return NULL;
}

// a pane of the help or the tutor: not saved with the session (session/save.c)
static bool help_block_is_unsaved(const char *label)
{
    return !strcmp(label, HELP_LABEL) || !strcmp(label, TUTOR_LABEL);
}

static bool help_reader_is(const HelpReader *reader, const Pane *p)
{
    return p && reader->block_id[0] && !strcmp(p->block_id, reader->block_id);
}

static bool help_pane_is(const Pane *p)
{
    return help_reader_is(&help_state.reader, p);
}

// The reader shows a file again, from its top, marked with a new generation.
static void help_reader_send(HelpReader *reader, Pane *p, const char *path)
{
    char line[1200];
    s32 size = snprintf(line, sizeof line, "%" PRIu64 " %s\n", help_reader_next(reader), path);
    pane_input_send_to(p, line, (u64)MIN(size, (s32)sizeof line - 1));
}

typedef struct
{
    HelpReader *reader;
    char old_block_id[96];
} HelpReplace;

static void help_on_replaced(void *context, const Json *payload, const Json *error)
{
    HelpReplace *replace = context;
    replace->reader->opening = false;
    const Json *ids = json_get(payload, "block_ids");
    if (error || !ids || !ids->child || ids->child->type != J_STR)
    {
        notify(true, "help: %s", json_get_str(error, "message", "Rex made no pane"));
        return;
    }
    copy_text(replace->reader->block_id, sizeof replace->reader->block_id, ids->child->s);
    copy_text(replace->reader->made_block_id, sizeof replace->reader->made_block_id, ids->child->s);
    Buffer b = {0}; // (now that the new one holds its place: a float with one pane would go with it)
    buffer_append_text(&b, "\"block_id\":");
    json_quote_str(&b, replace->old_block_id);
    session_call("block.close", (char *)b.p);
    buffer_free(&b);
}

static void help_on_replace_dropped(void *context)
{
    ((HelpReplace *)context)->reader->opening = false;
}

// A reader's pane that another run made (its reader may be another build's, which reads what it is sent another
// way) is replaced by a new one in its place.
static void help_reader_replace(HelpReader *reader, Pane *p, const char *label, const char *path)
{
    HelpReplace replace = {.reader = reader};
    copy_text(replace.old_block_id, sizeof replace.old_block_id, p->block_id);
    reader->block_id[0] = 0;
    reader->shown = (HelpPlace){0};
    reader->opening = true;
    Buffer b = {0};
    buffer_append_text(&b, "{\"session_id\":");
    json_quote_str(&b, app.session_id);
    buffer_append_text(&b, ",\"anchor_id\":");
    json_quote_str(&b, p->block_id);
    buffer_append_text(&b, ",\"direction\":\"horizontal\",\"side\":\"before\",\"focus\":true,\"layout\":{\"block\":");
    help_reader_command(&b, help_reader_next(reader), path, label);
    buffer_append_text(&b, "}}");
    rex_call_with(&app.rex, "session.new_split", (char *)b.p, help_on_replaced, help_on_replace_dropped, &replace,
                  sizeof replace);
    buffer_free(&b);
}

// The reader's pane: the one it has, else one in this session's view with its label. One this run made (before a
// session switch) is given the file again; another run's is replaced, and NULL returned until the new one is there
// (reader->opening). NULL if there's none.
static Pane *help_reader_pane(HelpReader *reader, const char *label, const char *path)
{
    Pane *p = help_pane_find(reader->block_id);
    if (p || reader->opening)
    {
        return p;
    }
    const Json *tabs = json_get(app.view, "windows");
    for (const Json *w = tabs ? tabs->child : NULL; w; w = w->next)
    {
        const Json *layers = json_get(w, "layers");
        for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
        {
            const Json *blocks = json_get(l, "blocks");
            for (const Json *b = blocks ? blocks->child : NULL; b; b = b->next)
            {
                p = help_pane_find(json_get_str(b, "block_id", ""));
                if (p && !strcmp(json_get_str(b, "label", ""), label))
                {
                    if (strcmp(p->block_id, reader->made_block_id) != 0)
                    {
                        help_reader_replace(reader, p, label, path);
                        return NULL;
                    }
                    copy_text(reader->block_id, sizeof reader->block_id, p->block_id);
                    if (!reader->pending[0] && !reader->place_pending)
                    { // (its text again, where it was read)
                        reader->pending_place = reader->shown;
                        reader->place_pending = true;
                    }
                    help_reader_send(reader, p, path);
                    return p;
                }
            }
        }
    }
    return NULL;
}

// Shows what is pending (a tag, else a row) once the pane holds all of its text: the reader's mark is there.
static void help_reader_try_jump(HelpReader *reader)
{
    Pane *p = help_pane_find(reader->block_id);
    if ((!reader->pending[0] && !reader->place_pending) || !p || !p->term)
    {
        return;
    }
    char mark[64], needle[HELP_MAX_TAG + 2];
    help_reader_mark(mark, sizeof mark, reader->generation);
    Point at;
    if (!normal_search_first(p->term, mark, &at))
    {
        return; // (not all of it yet)
    }
    HelpPlace to = reader->place_pending ? reader->pending_place : (HelpPlace){0};
    if (reader->pending[0])
    {
        snprintf(needle, sizeof needle, "*%s*", reader->pending);
        if (normal_search_first(p->term, needle, &at)) // (not found: the top)
        {
            to = (HelpPlace){at.y, at};
        }
    }
    reader->pending[0] = 0;
    reader->place_pending = false;
    reader->shown = to;
    if (p == pane_focused())
    {
        normal_sync(); // (NORMAL mode on it now, not at the next frame: the cursor goes on the tag)
    }
    normal_view_row(p, to.top, to.cursor);
}

// where a reader's pane is read now: NORMAL mode's view and cursor when NORMAL mode is on it, else where it was left
static HelpPlace help_reader_place(const HelpReader *reader, Pane *p)
{
    if (normal_state.on && p->gen == normal_state.gen)
    {
        return (HelpPlace){help_view_row(p), normal_state.cur};
    }
    return reader->shown;
}

// the row at the top of a pane's view
static s32 help_view_row(Pane *p)
{
    GhosttyTerminalScrollbar bar = {0};
    if (!p || !p->term || ghostty_terminal_get(p->term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &bar) != GHOSTTY_SUCCESS)
    {
        return 0;
    }
    return (s32)bar.offset;
}

// the help, written to the data folder once a run (its path; NULL: fail())
static const char *help_file(void)
{
    if (help_state.path[0])
    {
        return help_state.path;
    }
    Buffer text = {0};
    help_text(&text, true);
    bool ok = data_file_write("help.txt", (const char *)text.p, text.len, help_state.path, sizeof help_state.path);
    buffer_free(&text);
    if (!ok)
    {
        help_state.path[0] = 0;
        fail("help: can't write the help in rextty's data folder");
        return NULL;
    }
    return help_state.path;
}

static void help_on_layer(void *context, const Json *payload, const Json *error)
{
    help_state.reader.opening = false;
    const Json *ids = json_get(payload, "block_ids");
    if (error || !ids || !ids->child || ids->child->type != J_STR)
    {
        notify(true, "help: %s", json_get_str(error, "message", "Rex made no pane"));
        return;
    }
    copy_text(help_state.reader.block_id, sizeof help_state.reader.block_id, ids->child->s);
    copy_text(help_state.reader.made_block_id, sizeof help_state.reader.made_block_id, ids->child->s);
}

static void help_on_layer_dropped(void *context)
{
    help_state.reader.opening = false;
}

static void help_focus(Pane *p)
{
    if (strcmp(app.focused, p->block_id))
    {
        char focus[160];
        snprintf(focus, sizeof focus, "\"block_id\":\"%s\"", p->block_id);
        session_call("session.focus_block", focus);
    }
}

// a place stored at the end of the jump list (full: its oldest goes)
static void help_jumps_store(HelpPlace place)
{
    if (help_state.jump_count == HELP_MAX_JUMPS)
    {
        memmove(help_state.jumps, help_state.jumps + 1, (HELP_MAX_JUMPS - 1) * sizeof help_state.jumps[0]);
        help_state.jump_count--;
    }
    help_state.jumps[help_state.jump_count++] = place;
}

// the help pane shows the place at an index of the jump list
static void help_jump_to(Pane *p, s32 index)
{
    help_state.reader.shown = help_state.jumps[index];
    normal_view_row(p, help_state.reader.shown.top, help_state.reader.shown.cursor);
}

// The help pane shows a tag: the one there is, focused, else a new float. -1: fail().
static s32 help_show(const char *tag)
{
    if (servers_refuse_remote())
    { // (the reader pane shows a file of this machine)
        return -1;
    }
    HelpReader *reader = &help_state.reader;
    const char *path = help_file();
    if (!path)
    {
        return -1;
    }
    Pane *p = help_reader_pane(reader, HELP_LABEL, path);
    if (p && !reader->pending[0] && !reader->place_pending)
    { // (a new jump: what was ahead of the place it leaves goes)
        help_state.jump_count = help_state.jump_index;
        help_jumps_store(help_reader_place(reader, p));
        help_state.jump_index = help_state.jump_count;
    }
    copy_text(reader->pending, sizeof reader->pending, tag);
    reader->place_pending = false;
    if (p)
    {
        help_focus(p);
        help_reader_try_jump(reader);
        return 0;
    }
    if (reader->opening)
    {
        return 0;
    }
    help_reader_next(reader);
    reader->shown = (HelpPlace){0};
    reader->block_id[0] = 0;
    help_state.jump_count = help_state.jump_index = 0;
    reader->opening = true;
    Buffer b = {0};
    buffer_append_text(&b, "{\"session_id\":");
    json_quote_str(&b, app.session_id);
    buffer_append_text(&b, ",\"bounds\":[0.1,0.08,0.8,0.84],\"focus\":true,\"layout\":{\"block\":");
    help_reader_command(&b, reader->generation, path, HELP_LABEL);
    buffer_append_text(&b, "}}");
    rex_call_with(&app.rex, "session.new_layer", (char *)b.p, help_on_layer, help_on_layer_dropped, NULL, 0);
    buffer_free(&b);
    return 0;
}

// :help TOPIC (none: the table of contents)
static s32 help_open(const char *topic)
{
    s32 tag = help_lookup(topic ? topic : "");
    return tag < 0 ? -1 : help_show(help_state.tags[tag].name);
}

// The tag for a word as it stands in text ("|:tabnew|", "rextty.keymap.set()," or "'leader'."): as it is, then
// without what surrounds it. -1: fail().
static s32 help_word_tag(const char *word)
{
    char trimmed[256];
    copy_text(trimmed, sizeof trimmed, word);
    char *start = trimmed;
    while (*start && strchr("|*`(\"", *start))
    {
        start++;
    }
    u64 size = strlen(start);
    while (size && strchr("|*`.,;:)\"", start[size - 1]) &&
           !(start[size - 1] == ')' && size >= 2 && start[size - 2] == '('))
    {
        start[--size] = 0;
    }
    help_load();
    s32 tag = help_tag_find(word, false);
    return tag >= 0 ? tag : help_lookup(start);
}

// K: the help for a word as it stands in text
static s32 help_word(const char *word)
{
    s32 tag = help_word_tag(word);
    return tag < 0 ? -1 : help_show(help_state.tags[tag].name);
}

// ---------------------------------------------------------------------------
// what happens to the pane

// output reached a pane (terminal/pane.c): a reader's text may now hold what it is to show
static void help_on_output(Pane *p)
{
    if (help_pane_is(p))
    {
        help_reader_try_jump(&help_state.reader);
    }
    else if (tutor_pane_is(p))
    {
        help_reader_try_jump(tutor_reader());
    }
}

// The focus moved (client/view.c): the help and the tutor are read in NORMAL mode, from where they were left.
// (NORMAL mode, leaving a pane, puts its view at the bottom: a reader left is put back where it was read.)
static void help_on_focus(void)
{
    Pane *focused = pane_focused();
    HelpReader *readers[] = {&help_state.reader, tutor_reader()};
    Pane *left[array_count(readers)] = {0};
    for (s32 i = 0; i < (s32)array_count(readers); i++)
    {
        Pane *p = help_pane_find(readers[i]->block_id);
        if (p && p != focused && normal_state.on && p->gen == normal_state.gen)
        {
            readers[i]->shown = help_reader_place(readers[i], p);
            left[i] = p;
        }
    }
    HelpReader *reader = help_pane_is(focused) ? readers[0] : tutor_pane_is(focused) ? readers[1] : NULL;
    if (reader && app.mode != MODE_NORMAL)
    {
        mode_set(MODE_NORMAL);
    }
    else
    {
        normal_sync(); // (now, not at the next frame, so the places below are NORMAL mode's)
    }
    for (s32 i = 0; i < (s32)array_count(readers); i++)
    {
        if (left[i])
        {
            normal_view_row(left[i], readers[i]->shown.top, readers[i]->shown.cursor);
        }
    }
    if (reader && !reader->pending[0] && !reader->place_pending)
    {
        normal_view_row(focused, reader->shown.top, reader->shown.cursor);
    }
}

// NORMAL's help-follow (the help's <CR>, |help-keys|): the help's link under the cursor, else the word's help. In the
// tutor too, where a link opens the help.
static s32 help_follow(void)
{
    if (!normal_begin())
    {
        return 0;
    }
    char url[LINK_MAX_BYTES + 1], word[256];
    s32 r = 0;
    if (pane_url_at(normal_term, GHOSTTY_POINT_TAG_SCREEN, normal_state.cur.x, normal_state.cur.y, url, sizeof url) &&
        !strncmp(url, HELP_LINK_SCHEME, strlen(HELP_LINK_SCHEME)))
    {
        r = help_show(url + strlen(HELP_LINK_SCHEME));
    }
    else if (normal_word_under_cursor(word, sizeof word))
    {
        r = help_word(word);
    }
    else
    {
        notify(false, "no link or word under the cursor");
    }
    tutor_note(tutor_pane_is(pane_focused()) ? "tutor-link" : "help-link");
    return r;
}

// NORMAL's help-back (direction -1: <C-o>) and help-forward (1: <C-i>), in the help pane; past the ends of the help's
// own jumps, the jump list's
static s32 help_jump(s32 direction)
{
    Pane *p = pane_focused();
    if (!help_pane_is(p) || !normal_begin())
    {
        fail("%s works in the help", direction < 0 ? "help-back" : "help-forward");
        return -1;
    }
    if (direction > 0)
    {
        if (help_state.jump_index + 1 >= help_state.jump_count)
        {
            return jump_forward(1); // (the help's own list ends: the jump list's, as Neovim's one list)
        }
        help_jump_to(p, ++help_state.jump_index);
        return 0;
    }
    if (help_state.jump_index == help_state.jump_count && help_state.jump_count > 0)
    { // (from the newest place: kept, so that help-forward comes back to it)
        help_jumps_store(help_reader_place(&help_state.reader, p));
        help_state.jump_index = help_state.jump_count - 1;
    }
    if (help_state.jump_index <= 0)
    {
        return jump_back(1); // (back out of the help: where you were before it)
    }
    help_jump_to(p, --help_state.jump_index);
    tutor_note("help-back");
    return 0;
}

// ---------------------------------------------------------------------------
// the command

static s32 command_help(Args *a)
{
    return help_open(a->rest ? a->rest : "");
}

// :help's completion: every tag
static void help_complete(void)
{
    help_load();
    for (s32 i = 0; i < help_state.tag_count; i++)
    {
        HelpTag *t = &help_state.tags[i];
        picker_complete_add(t->name, t->page < (s32)array_count(help_pages) ? help_pages[t->page].name : "index.txt");
    }
}
