// What the rest of rextty uses from links.c (the file says what it does).
#ifndef REXTTY_CLIENT_LINKS_H
#define REXTTY_CLIENT_LINKS_H

#define LINK_MAX_BYTES 8192 // (as rex-rune: longer is not a link someone means to open)

// open a link (http, https, mailto, file, or a local file's path) in the desktop's app for it; 0, or -1 with an error
static s32 link_open(const char *url);
static s32 command_open(Args *a);

#endif
