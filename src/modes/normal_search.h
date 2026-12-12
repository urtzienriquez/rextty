// What the rest of rextty uses from normal_search.c (the file says what it does).
#ifndef REXTTY_MODES_NORMAL_SEARCH_H
#define REXTTY_MODES_NORMAL_SEARCH_H

static void normal_matches_clear(void);
static s32 normal_match_from(Point p, bool backward, bool include_here);
static void normal_search_open(bool backward);
static void normal_search_word(bool backward);
// where needle first appears in a terminal's text, as it is (a search of its own)
static bool normal_search_first(GhosttyTerminal term, const char *needle, Point *at);

#endif
