// What the rest of rextty uses from saved_programs.c (the file says what it does).
#ifndef REXTTY_SESSION_SAVED_PROGRAMS_H
#define REXTTY_SESSION_SAVED_PROGRAMS_H

// what one save collects as it goes through the panes
typedef struct
{
    char used[64][64]; // Claude conversations already given to a pane of this save
    s32 used_count;
    char warn[512]; // what the save couldn't keep
    char programs[256];
    s32 pane_count;
    bool write_failed; // a file of it couldn't be written whole (a full disk): nothing is saved
    s32 nvims_waiting; // Neovims at a prompt (-- More --): their sessions can't be asked for
} SaveContext;

static void saved_add_program(SaveContext *c, const char *name);
static void saved_add_warning(SaveContext *c, const char *fmt, const char *arg);
static bool saved_resume_record(const char *sid, const char *bid, s32 pid, Buffer *run);
static bool saved_is_claude(const Json *fg);
static bool saved_claude_command(SaveContext *c, s32 pid, const char *cwd, Buffer *run);
static bool nvim_save_session(SaveContext *c, s32 pid, const char *file);
static bool proc_cmdline(s32 pid, const char *name, const char *path, Buffer *run);

#endif
