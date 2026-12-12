// Fuzzy matching for the minibuffer.
#ifndef REXTTY_FUZZY_H
#define REXTTY_FUZZY_H

// How well query matches text, higher is better (0 or more); -1 if it doesn't. The query's
// space-separated terms must all match (in any order), and it ignores case unless
// it has a capital. pos (if not NULL) gets the matched bytes, ended by -1.
static s32 fuzzy_score(const char *text, const char *query, s32 *pos, s32 maxpos);

#endif
