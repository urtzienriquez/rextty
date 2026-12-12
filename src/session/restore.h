// What the rest of rextty uses from restore.c (the file says what it does).
#ifndef REXTTY_SESSION_RESTORE_H
#define REXTTY_SESSION_RESTORE_H

static Json *saved_load(const char *name, char *dir, u64 dirlen);
// {"flavor":...,"options":{...}} for a new shell
static s32 saved_restore(const char *name, char *label, u64 labellen, char *sid_out, u64 sidlen);

#endif
