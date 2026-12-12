// What the rest of rextty uses from clipboard.c (the file says what it does).
#ifndef REXTTY_CLIENT_CLIPBOARD_H
#define REXTTY_CLIENT_CLIPBOARD_H

// a copy being read from the server in parts (one at a time: a newer copy replaces it)
typedef struct
{
    u64 serial;        // which copy; a reply for an older one is dropped
    char block_id[96]; // the pane that copied
    u64 id;            // the server's id for the copy
    u64 total;         // its length in bytes
    Buffer text;       // what has arrived (on the heap; freed when it's done)
} ClipboardCopy;

// a program in a pane copied text (Rex's clipboard_written event)
static void clipboard_on_written(const char *block_id, const Json *payload);

#endif
