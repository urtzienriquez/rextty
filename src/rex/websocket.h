// A WebSocket client (RFC 6455) to a Rex server: over its Unix socket, TCP, or TLS (HTTPS).
// Reads are driven by poll(): call websocket_read() when the fd is readable, then
// websocket_next() until it returns 0.
#ifndef REXTTY_WEBSOCKET_H
#define REXTTY_WEBSOCKET_H

enum
{
    WS_TEXT = 1,
    WS_BINARY = 2,
    WS_CLOSE = 8,
    WS_PING = 9,
    WS_PONG = 10
};

typedef struct
{
    s32 fd;    // non-blocking
    SSL *tls;  // HTTPS: OpenSSL's connection on fd, else NULL
    Buffer in; // received; parsed up to in_off
    u64 in_off;
    Buffer msg;     // the message being reassembled (fragments)
    s32 msg_op;     // its opcode (0: none)
    Buffer out;     // the message websocket_next() returned last
    bool closed;    // a close frame arrived, or the connection ended
    s32 close_code; // from the close frame (1005: none given, 1006: no frame)
    char close_reason[124];
} WebSocket;

// a connection to the Unix socket at sock: its fd, or -1
static s32 websocket_connect_unix(const char *sock);
// a TCP connection to host:port (non-blocking), within timeout_ms: its fd, or -1 (and fail)
static s32 websocket_connect_tcp(const char *host, s32 port, s32 timeout_ms);
// Connect to the server at `address` (a concrete one: not a bare host's tries) and upgrade to a WebSocket at `path`
// with `subprotocol`. 0 on success, else -1 (and fail()).
static s32 websocket_connect(WebSocket *ws, RexAddress *address, const char *path, const char *subprotocol);
// 0 or -1
static s32 websocket_send(WebSocket *ws, s32 opcode, const void *data, u64 len);
// Read what's available. -1 when the connection ended (ws->closed set).
static s32 websocket_read(WebSocket *ws);
// The next complete text/binary message: 1 and *op/*data/*len (valid until the
// next call), or 0 when there's none yet. Pings are answered here.
static s32 websocket_next(WebSocket *ws, s32 *op, const u8 **data, u64 *len);
// send a close frame (best effort) and free everything
static void websocket_close(WebSocket *ws);

#endif
