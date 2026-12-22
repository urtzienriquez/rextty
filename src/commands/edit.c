// Files named in the text: in the user's editor (:edit and :sfind, which gf and <C-w>f run on the one under NORMAL
// mode's cursor), or in the desktop's app for them (gx).
// The editor runs where the programs do, on the server: $VISUAL or $EDITOR as the user's shell has them there.

// what a file's name goes on with; the rest ends it (blanks, quotes, brackets, a table's borders)
static bool file_name_takes(u8 c)
{
    return c > ' ' && c != 0x7f && !strchr("\"'`()[]{}<>|;,*", c);
}

// digits at text, into *number: where they end (text: there are none)
static const char *file_read_number(const char *text, s32 *number)
{
    s32 value = 0;
    const char *end = text;
    for (; isdigit((u8)*end); end++)
    {
        value = MIN(value * 10 + (*end - '0'), 1 << 24);
    }
    if (end > text)
    {
        *number = value;
    }
    return end;
}

// "name:42:7" and what follows it ("name:42:text", as grep -n) in place->path: the name, the line and the column
static void file_split_line(FilePlace *place)
{
    for (char *colon = strchr(place->path, ':'); colon; colon = strchr(colon + 1, ':'))
    {
        const char *end = file_read_number(colon + 1, &place->line);
        if (end == colon + 1 || colon == place->path)
        {
            continue;
        }
        if (*end == ':')
        {
            file_read_number(end + 1, &place->column);
        }
        *colon = 0;
        return;
    }
}

static bool file_place_in(const char *text, u64 at, FilePlace *place)
{
    *place = (FilePlace){0};
    u64 length = strlen(text), start = MIN(at, length);
    if (start > 0 && start < length && text[start] > ' ' && !file_name_takes((u8)text[start]) &&
        file_name_takes((u8)text[start - 1]))
    { // (on what ends a name: that one)
        start--;
    }
    while (start < length && !file_name_takes((u8)text[start]))
    { // (between two words: the next one, as Neovim's)
        start++;
    }
    u64 end = start;
    while (start > 0 && file_name_takes((u8)text[start - 1]))
    {
        start--;
    }
    while (end < length && file_name_takes((u8)text[end]))
    {
        end++;
    }
    const char *after = text + end;
    while (end > start && strchr(".,:!?", text[end - 1]))
    { // (a sentence's)
        end--;
    }
    if (end == start || end - start >= sizeof place->path)
    {
        return false;
    }
    memcpy(place->path, text + start, end - start);
    file_split_line(place);
    if (!place->line && *after == '(')
    { // main.c(42) and main.c(42,7)
        const char *number_end = file_read_number(after + 1, &place->line);
        if (place->line && *number_end == ',')
        {
            file_read_number(number_end + 1 + strspn(number_end + 1, " "), &place->column);
        }
    }
    else if (!place->line)
    { // File "main.py", line 42
        after += strspn(after, "\"'");
        if (!strncmp(after, ", line ", 7))
        {
            file_read_number(after + 7, &place->line);
        }
    }
    return true;
}

// the line of text the cursor is on, its wrapped rows joined, and the byte of the cursor in it
static char *file_line_at(Arena *arena, Point cursor, u64 *at)
{
    s32 y = cursor.y;
    while (y > 0 && cursor.y - y < 16 && normal_load_row(y - 1) && normal_row_text.wrap)
    {
        y--;
    }
    Buffer line = {.arena = arena};
    *at = 0;
    for (bool more = true; more && y - cursor.y < 16 && normal_load_row(y); y++)
    {
        for (s32 x = 0; x < MIN(normal_width, MAX_ROW_CELLS); x++)
        {
            if (y == cursor.y && x == cursor.x)
            {
                *at = line.len;
            }
            if (normal_row_text.tail[x])
            {
                continue;
            }
            char bytes[4];
            buffer_append(&line, bytes, (u64)utf8_encode(normal_row_text.cp[x] ? normal_row_text.cp[x] : ' ', bytes));
        }
        more = normal_row_text.wrap;
    }
    buffer_append_byte(&line, 0);
    return (char *)line.p;
}

// a path as a whole one: from a pane's directory, or from ~
static void file_whole_path(char *out, u64 size, const char *directory, const char *path)
{
    const char *home = getenv("HOME");
    bool from_home = !strncmp(path, "~/", 2) && home;
    bool whole = path[0] == '/';
    snprintf(out, size, "%s%s%s",
             from_home ? home
             : whole   ? ""
                       : directory,
             from_home || whole ? "" : "/", from_home ? path + 1 : path);
}

static bool file_is_here(const char *directory, const char *path)
{
    char whole[MAX_FILE_PATH];
    file_whole_path(whole, sizeof whole, directory, path);
    return access(whole, F_OK) == 0;
}

// The name as a file that is there: as it is written, or without what programs put before one (git diff's a/ and b/,
// an agent's @) or after it (grep's ":text"). Left as it is, and false, if none is.
static bool file_find(const char *directory, FilePlace *place)
{
    const char *path = place->path;
    if (file_is_here(directory, path))
    {
        return true;
    }
    u64 before = *path == '@' ? 1 : !strncmp(path, "a/", 2) || !strncmp(path, "b/", 2) ? 2 : 0;
    for (s32 pass = 0; pass < 2; pass++)
    {
        char name[sizeof place->path];
        copy_text(name, sizeof name, path + (pass ? 0 : before));
        name[strcspn(name, pass ? ":" : "")] = 0;
        if (name[0] && file_is_here(directory, name))
        {
            copy_text(place->path, sizeof place->path, name);
            return true;
        }
    }
    return false;
}

// A file whose name has blanks or brackets ("my report (1).docx"): text doesn't say where such a name ends, so the
// longest stretch of words around the cursor that is a file's.
static bool file_find_long(const char *directory, const char *line, u64 at, FilePlace *place)
{
    enum
    {
        REACH = 200 // (bytes to each side of the cursor)
    };
    u64 length = strlen(line), last = MIN(length, at + REACH);
    for (u64 start = at > REACH ? at - REACH : 0; start <= at && start < length; start++)
    {
        if (!file_name_takes((u8)line[start]) || (start > 0 && file_name_takes((u8)line[start - 1])))
        {
            continue; // (not where a word starts)
        }
        for (u64 end = last; end > at; end--)
        {
            if (line[end - 1] == ' ' || file_name_takes((u8)line[end]) || end - start >= sizeof place->path)
            {
                continue; // (not where one ends)
            }
            FilePlace found = {0};
            memcpy(found.path, line + start, end - start);
            file_split_line(&found);
            for (u64 size = strlen(found.path); size && strchr(".,:!?", found.path[size - 1]); size--)
            {
                found.path[size - 1] = 0; // (a sentence's)
            }
            u64 rest = start + strlen(found.path); // (":12", a full stop: no more words, or the name ends before them)
            bool is_all = !memchr(line + rest, ' ', end - rest);
            if (is_all && strpbrk(found.path, " ()[]{}") && file_is_here(directory, found.path))
            {
                *place = found;
                return true;
            }
        }
    }
    return false;
}

// The file named under NORMAL mode's cursor. can_look: it is looked for on this machine, from the directory; else its
// name is taken as the text has it. -1 with an error: no name there, or no such file.
static s32 file_at_cursor(const char *directory, bool can_look, FilePlace *place)
{
    ArenaTemp scratch = scratch_begin(NULL);
    Pane *pane;
    Point cursor;
    u64 at = 0;
    const char *line = normal_where(&pane, &cursor) ? file_line_at(scratch.arena, cursor, &at) : NULL;
    bool found = line && can_look && file_find_long(directory, line, at, place);
    if (!found && (!line || !file_place_in(line, at, place)))
    {
        fail("no file's name under the cursor");
    }
    else if (!found && can_look && !file_find(directory, place))
    {
        fail("no file %.200s in %.200s", place->path, directory);
    }
    else
    {
        found = true;
    }
    scratch_end(scratch);
    return found ? 0 : -1;
}

static s32 file_open_at_cursor(char *path, u64 size)
{
    char directory[4096];
    FilePlace place;
    pane_cwd(pane_focused(), directory, sizeof directory);
    if (file_at_cursor(directory, address_is_local(&app.rex.address), &place))
    {
        return -1;
    }
    file_whole_path(path, size, directory, place.path);
    return link_open(path);
}

// the command line (for sh) that opens it; +N is every editor's, a column only Vim's
static void file_editor_command(Buffer *b, const FilePlace *place)
{
    buffer_append_text(b, "e=${VISUAL:-$EDITOR}\n"
                          "for i in nvim vim vi; do [ \"$e\" ] || ! command -v $i >/dev/null || e=$i; done\n");
    if (place->column)
    {
        buffer_printf(b, "case ${e%%%% *} in *vim) set -- '+call cursor(%d,%d)';; *) set -- +%d;; esac\n", place->line,
                      place->column, place->line);
    }
    else if (place->line)
    {
        buffer_printf(b, "set -- +%d\n", place->line);
    }
    buffer_append_text(b, "$e \"$@\" ");
    const char *path = place->path;
    if (!strncmp(path, "~/", 2))
    { // (sh's to expand: the server's home)
        buffer_append_text(b, "~/"), path += 2;
    }
    else if (*path && *path != '/')
    { // (a file's name, never an option, nor a URL: Neovim runs what follows "term://")
        buffer_append_text(b, "./");
    }
    if (*path)
    {
        shell_quote(b, path);
    }
    buffer_append_byte(b, 0);
}

static s32 file_edit(Args *a, bool split)
{
    FilePlace place = {0};
    bool named = a->rest && *a->rest, local = address_is_local(&app.rex.address);
    char directory[4096];
    pane_cwd(pane_focused(), directory, sizeof directory);
    // (else it can't be looked for: the editor starts in the right directory, and says so if it isn't there)
    bool can_look = local && directory[0];
    if (named)
    {
        copy_text(place.path, sizeof place.path, a->rest);
        if (!can_look || !file_is_here(directory, place.path))
        {
            file_split_line(&place);
        }
    }
    else if (file_at_cursor(directory, can_look, &place))
    {
        return -1;
    }
    ArenaTemp scratch = scratch_begin(NULL);
    Buffer program = {.arena = scratch.arena};
    file_editor_command(&program, &place);
    app.type_at_focus_until = time_now_ms() + 2000;
    // (with 'nohidden' the buffer in this window would end)
    Args opens = {.rest = (char *)program.p};
    s32 result = split || !app.opt.hidden ? command_vnew(&opens) : command_terminal(&opens);
    scratch_end(scratch);
    return result;
}

// :edit [FILE[:LINE[:COLUMN]]], Neovim's: in this window; its buffer comes back when the editor ends (shell_send_new)
static s32 command_edit(Args *a)
{
    return file_edit(a, false);
}

// :sfind, Neovim's: in a split
static s32 command_sfind(Args *a)
{
    return file_edit(a, true);
}
