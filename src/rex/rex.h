// The Rex control connection: JSON requests and replies over /api/control,
// and the server's events.
#ifndef REXTTY_REX_H
#define REXTTY_REX_H

// a reply: payload (on success) or error (an object with code/message), never
// both. Both are freed after the callback returns.
typedef void (*RexReply)(void *context, const Json *payload, const Json *error);
typedef void (*RexEvent)(const Json *event);

// no reply will come: the connection ended first
typedef void (*RexDropped)(void *context);

enum
{
    REX_CONTEXT_SIZE = 2304 // (the largest is a new shell's, shells.c)
};

// a request waiting for its reply. Its context is a copy kept here: the reply's callback gets a pointer to it.
typedef struct
{
    s64 id;
    RexReply cb;
    RexDropped dropped;
    u64 context_size;
    _Alignas(16) u8 context[REX_CONTEXT_SIZE];
} RexPending;

typedef struct
{
    WebSocket ws;
    RexAddress address; // where the server is (a bare host: the try that answered)
    s32 api_revision;
    u64 max_message;
    char client_id[96];
    s64 next_id;
    u64 connection; // which connection of this process it is, from 1 (0: none)
    Arena *arena;   // the connection's: the pending requests and the queued events
    RexPending *pending;
    s32 pending_count, pending_capacity;
    RexEvent on_event;
    // what came during a synchronous call, in order: events and other requests' replies (handled after it, so no
    // callback runs inside the code that waited), and the replies of outer synchronous calls (found here by them)
    Json **queued;
    s32 queued_count, queued_capacity;
    f64 silent_since; // a reply was waited for in vain from then on (before ws.heard_at: it speaks again)
} Rex;

// someone accepts connections on this Unix socket
static bool rex_answers(const char *sock);
// the local server answers on sock, started if it wasn't (the default socket only)
static bool rex_ensure_server(const char *sock);
// Connect and do the hello/welcome handshake. 0, or -1 (and fail()); rex->address is where it connected, or tried
// to.
static s32 rex_connect(Rex *rex, const RexAddress *address);
static void rex_disconnect(Rex *rex);
// Send a request; `payload_json` is a JSON object's text. cb may be NULL.
static s32 rex_call(Rex *rex, const char *method, const char *payload_json, RexReply cb);
// the same with a context copied into the request (at most REX_CONTEXT_SIZE bytes): the callback gets the copy, and
// dropped (may be NULL) gets it if the connection ends before the reply
static s32 rex_call_with(Rex *rex, const char *method, const char *payload_json, RexReply cb, RexDropped dropped,
                         const void *context, u64 context_size);
// Send and wait for the reply (up to timeout_ms). Returns the payload (the caller frees it) or NULL (fail()). Other
// messages that arrive meanwhile (events, other replies) are queued and delivered by rex_dispatch_queued().
static Json *rex_call_sync(Rex *rex, const char *method, const char *payload_json, s32 timeout_ms);
// the two halves of it, for what can be done while the answer comes: the request's id (-1: not sent), and its reply
static s64 rex_send_request(Rex *rex, const char *method, const char *payload_json);
static Json *rex_wait_reply(Rex *rex, s64 id, const char *method, f64 deadline);
// several requests of one method at once: all are sent, then their replies waited for (one round trip, not one each).
// replies[i]: as rex_call_sync's (json_free), NULL for one that failed or didn't come in time.
static void rex_call_sync_many(Rex *rex, const char *method, const char **payloads, s32 count, s32 timeout_ms,
                               Json **replies);
// handle what's already read (after synchronous calls)
static void rex_drain(Rex *rex);
// Call when the socket is readable. -1 when the connection is gone.
static s32 rex_on_readable(Rex *rex);
// what is queued now; its handlers may queue more (rex->queued_count), for the next tick
static void rex_dispatch_queued(Rex *rex);

#endif
