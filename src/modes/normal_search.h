// What the rest of rextty uses from normal_search.c (the file says what it does).
#ifndef REXTTY_MODES_NORMAL_SEARCH_H
#define REXTTY_MODES_NORMAL_SEARCH_H

static void normal_matches_clear(void);
static bool normal_has_matches(void);
static Point normal_matches_from(void);
// (past `stop`, none found)
static bool normal_match_look(Point from, Point to, bool backward, Point *start, Point *end, f64 stop);
static bool normal_match_from(Point p, bool backward, Point *start, s32 *index);
static void normal_search_open(bool backward);
static void normal_search_word(bool backward);
// n and N with no matches at hand: the last search, done again (false, and says so: none, or not found)
static bool normal_search_again(void);
// <C-l>: the search's highlights go; n and N bring them back
static void normal_search_hide(void);
// from app_tick: a search that takes long goes on. When it is due again (0: none is on).
static f64 normal_search_tick(void);
// where needle first appears in a terminal's text, as it is (a search of its own)
static bool normal_search_first(GhosttyTerminal term, const char *needle, Point *at);

#endif
