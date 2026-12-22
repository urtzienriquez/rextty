// What the rest of rextty uses from panes.c (the file says what it does).
#ifndef REXTTY_CLIENT_PANES_H
#define REXTTY_CLIENT_PANES_H

// app.c
static Pane *pane_by_id(const char *block_id);
static Pane *pane_by_gen(u64 gen);
// every pane with a stream: this session's, then those kept of the one before (app.kept_panes)
static s32 pane_count_streams(void);
static Pane *pane_stream_at(s32 i);
// the panes of the tab shown (app.panes has the other tabs' too, at no size)
static s32 pane_count_in_tab(void);
// numbers for the panes that have none, in the order they were made
static void pane_number_new(void);
static Pane *pane_focused(void);
static Pane *pane_at(s32 x, s32 y);
static s32 pane_float_at(s32 x, s32 y);
static void pane_request_ticket(Pane *p);
// streams for the panes that have none: the shown panes' now, the other tabs' after them (pane_open_next)
static void pane_open_all(void);
// (from app_tick) the next stream that waited for the shown panes'
static void pane_open_next(void);
// a block.method request of a pane in any session, in b
static void pane_block_method_payload(Buffer *b, const char *session_id, const char *block_id, const char *method,
                                      const char *args_json);
static void pane_block_method_with(const char *block_id, const char *method, const char *args_json, RexReply cb,
                                   const void *context, u64 context_size);
// a block method of a pane in any session, waited for: its reply, or NULL with an error
static Json *pane_block_method_sync(const char *session_id, const char *block_id, const char *method,
                                    const char *args_json, s32 timeout_ms);
// a pane's text, the screen or (scrollback) all of it, in out: 0, or -1 with an error
static s32 pane_text(const char *session_id, const char *block_id, bool scrollback, Buffer *out);
static void pane_block_method(const char *block_id, const char *method, const char *args_json, RexReply cb,
                              void *context);
static void pane_send_resize(Pane *p);
// this client is in use: take back the panes another one took
static void app_claim(void);
static void pane_own_blocks(void);
static void pane_cwd(Pane *p, char *buf, u64 n);

#endif
