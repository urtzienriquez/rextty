// What the rest of rextty uses from edit.c (the file says what it does).
#ifndef REXTTY_COMMANDS_EDIT_H
#define REXTTY_COMMANDS_EDIT_H

// a file as programs name one in their output
typedef struct
{
    char path[1024];
    s32 line, column; // (from 1; 0: not said)
} FilePlace;

// The file a line of text names at a byte of it, or after it: "src/main.c:42:7", "main.c(42)", "File "a.py", line 42".
// False if there is no word there.
static bool file_place_in(const char *text, u64 at, FilePlace *place);
#define MAX_FILE_PATH (4096 + 1024 + 2) // (a directory and a FilePlace's path)
// gx where there is no link: the file named under NORMAL mode's cursor, in the desktop's app for it. Its whole path in
// path; -1 with an error.
static s32 file_open_at_cursor(char *path, u64 size);
static s32 command_edit(Args *a);
static s32 command_sfind(Args *a);

#endif
