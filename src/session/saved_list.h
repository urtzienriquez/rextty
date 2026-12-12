// What the rest of rextty uses from saved_list.c (the file says what it does).
#ifndef REXTTY_SESSION_SAVED_LIST_H
#define REXTTY_SESSION_SAVED_LIST_H

// "rextty sessionrestore": print the saved sessions
static inline s32 saved_print(void);
static void saved_complete(void);
// saved sessions (saved.c)
static s32 command_sessionsave(Args *a);
static s32 command_sessionrestore(Args *a);
static s32 command_sessiondelete(Args *a);

#endif
