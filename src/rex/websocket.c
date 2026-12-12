

// largest message accepted (Rex caps records at 1 MiB; streams send chunks)
#define MAX_WEBSOCKET_MESSAGE (64u << 20)

// ---------------------------------------------------------------------------
// SHA-1 and base64, for Sec-WebSocket-Accept

typedef struct
{
    u32 h[5];
    u64 len;
    u8 block[64];
    u64 used;
} Sha1;

static u32 sha1_rotate(u32 x, s32 n)
{
    return (x << n) | (x >> (32 - n));
}

static void sha1_block(Sha1 *s, const u8 *p)
{
    u32 w[80];
    for (s32 i = 0; i < 16; i++)
    {
        w[i] = (u32)p[i * 4] << 24 | (u32)p[i * 4 + 1] << 16 | (u32)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    }
    for (s32 i = 16; i < 80; i++)
    {
        w[i] = sha1_rotate(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }
    u32 a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4];
    for (s32 i = 0; i < 80; i++)
    {
        u32 f, k;
        if (i < 20)
        {
            f = (b & c) | (~b & d), k = 0x5A827999;
        }
        else if (i < 40)
        {
            f = b ^ c ^ d, k = 0x6ED9EBA1;
        }
        else if (i < 60)
        {
            f = (b & c) | (b & d) | (c & d), k = 0x8F1BBCDC;
        }
        else
        {
            f = b ^ c ^ d, k = 0xCA62C1D6;
        }
        u32 t = sha1_rotate(a, 5) + f + e + k + w[i];
        e = d, d = c, c = sha1_rotate(b, 30), b = a, a = t;
    }
    s->h[0] += a, s->h[1] += b, s->h[2] += c, s->h[3] += d, s->h[4] += e;
}

static void sha1_init(Sha1 *s)
{
    *s = (Sha1){{0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0}, 0, {0}, 0};
}

static void sha1_add(Sha1 *s, const void *data, u64 n)
{
    const u8 *p = data;
    s->len += n;
    while (n)
    {
        u64 k = MIN(n, 64 - s->used);
        memcpy(s->block + s->used, p, k);
        s->used += k, p += k, n -= k;
        if (s->used == 64)
        {
            sha1_block(s, s->block);
            s->used = 0;
        }
    }
}

static void sha1_end(Sha1 *s, u8 out[20])
{
    u64 bits = s->len * 8;
    u8 pad = 0x80;
    sha1_add(s, &pad, 1);
    pad = 0;
    while (s->used != 56)
    {
        sha1_add(s, &pad, 1);
    }
    u8 l[8];
    for (s32 i = 0; i < 8; i++)
    {
        l[i] = (u8)(bits >> (56 - 8 * i));
    }
    sha1_add(s, l, 8);
    for (s32 i = 0; i < 5; i++)
    {
        for (s32 k = 0; k < 4; k++)
        {
            out[i * 4 + k] = (u8)(s->h[i] >> (24 - 8 * k));
        }
    }
}

// ---------------------------------------------------------------------------

// What an OpenSSL call that didn't finish waits for: POLLIN, POLLOUT, or 0 (it failed).
static s16 websocket_tls_waits_for(SSL *tls, s32 result)
{
    s32 error = SSL_get_error(tls, result);
    return error == SSL_ERROR_WANT_READ ? POLLIN : error == SSL_ERROR_WANT_WRITE ? POLLOUT : 0;
}

// Read up to n bytes: how many, 0 when nothing has come yet, -1 when the connection ended.
static s64 websocket_io_read(WebSocket *ws, void *into, u64 n)
{
    if (ws->tls)
    {
        u64 got = 0;
        s32 result = SSL_read_ex(ws->tls, into, n, &got) ? 1 : 0;
        if (result)
        {
            return (s64)got;
        }
        return websocket_tls_waits_for(ws->tls, result) ? 0 : -1;
    }
    for (;;)
    {
        s64 r = read(ws->fd, into, n);
        if (r < 0 && errno == EINTR)
        {
            continue;
        }
        if (r < 0 && errno == EAGAIN)
        {
            return 0;
        }
        return r > 0 ? r : -1;
    }
}

static s32 websocket_write_all(WebSocket *ws, const void *data, u64 n)
{
    const u8 *p = data;
    while (n)
    {
        s16 wait_for;
        if (ws->tls)
        {
            u64 written = 0;
            s32 result = SSL_write_ex(ws->tls, p, n, &written) ? 1 : 0;
            if (result)
            {
                p += written;
                n -= written;
                continue;
            }
            wait_for = websocket_tls_waits_for(ws->tls, result);
        }
        else
        {
            s64 w = send(ws->fd, p, n, MSG_NOSIGNAL); // (a server that hung up: an error, not SIGPIPE)
            if (w >= 0)
            {
                p += w;
                n -= (u64)w;
                continue;
            }
            wait_for = errno == EINTR || errno == EAGAIN ? POLLOUT : 0;
        }
        if (!wait_for)
        {
            return -1;
        }
        // (the server is slow to read: wait for room)
        struct pollfd pfd = {ws->fd, wait_for, 0};
        if (poll(&pfd, 1, 5000) <= 0)
        {
            return -1;
        }
    }
    return 0;
}

// a connection to the Unix socket at sock: its fd, or -1
static s32 websocket_connect_unix(const char *sock)
{
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    if (strlen(sock) >= sizeof addr.sun_path)
    {
        fail("socket path too long: %s", sock);
        return -1;
    }
    copy_text(addr.sun_path, sizeof addr.sun_path, sock);
    s32 fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0 || connect(fd, (struct sockaddr *)&addr, sizeof addr) < 0)
    {
        fail("can't connect to %s: %s", sock, strerror(errno));
        if (fd >= 0)
        {
            close(fd);
        }
        return -1;
    }
    return fd;
}

// TCP keepalive, as rex-rune's: a server that went away while the network was gone (a laptop asleep) never says so,
// and a connection that only listens would wait forever. Idle 30 s, then a probe every 10 s, 3 times; data the
// server doesn't acknowledge in 30 s ends it too.
static void websocket_detect_silent_peer(s32 fd)
{
    s32 on = 1, idle = 30, interval = 10, count = 3, unacknowledged_ms = 30000;
    setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof on);
    setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof idle);
    setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &interval, sizeof interval);
    setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &count, sizeof count);
    setsockopt(fd, IPPROTO_TCP, TCP_USER_TIMEOUT, &unacknowledged_ms, sizeof unacknowledged_ms);
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on); // (keys go out as typed)
}

// a TCP connection to host:port (non-blocking), within timeout_ms: its fd, or -1 (and fail)
static s32 websocket_connect_tcp(const char *host, s32 port, s32 timeout_ms)
{
    char service[8];
    snprintf(service, sizeof service, "%d", port);
    struct addrinfo hints = {.ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM};
    struct addrinfo *found = NULL;
    s32 lookup = getaddrinfo(host, service, &hints, &found);
    if (lookup)
    {
        fail("%s: %s", host, gai_strerror(lookup));
        return -1;
    }
    f64 deadline = time_now_ms() + timeout_ms;
    s32 fd = -1, error = ECONNREFUSED;
    for (struct addrinfo *a = found; a && fd < 0; a = a->ai_next)
    {
        fd = socket(a->ai_family, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        if (fd < 0)
        {
            error = errno;
            continue;
        }
        if (connect(fd, a->ai_addr, a->ai_addrlen) && errno != EINPROGRESS)
        {
            error = errno;
            close(fd), fd = -1;
            continue;
        }
        struct pollfd pfd = {fd, POLLOUT, 0};
        s32 left = (s32)(deadline - time_now_ms());
        socklen_t size = sizeof error;
        if (left <= 0 || poll(&pfd, 1, left) <= 0)
        {
            error = ETIMEDOUT;
            close(fd), fd = -1;
        }
        else if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size) || error)
        {
            close(fd), fd = -1;
        }
    }
    freeaddrinfo(found);
    if (fd < 0)
    {
        fail("can't connect to %s:%d: %s", host, port, strerror(error));
        return -1;
    }
    websocket_detect_silent_peer(fd);
    return fd;
}

// OpenSSL's settings for every connection: the system's trusted certificates, and checking them (made once)
static SSL_CTX *websocket_tls_context;

// TLS on fd, for host, its certificate checked, within the deadline. 0, or -1 (and fail).
static s32 websocket_start_tls(WebSocket *ws, const char *host, f64 deadline)
{
    if (!websocket_tls_context)
    {
        websocket_tls_context = SSL_CTX_new(TLS_client_method());
        if (!websocket_tls_context || !SSL_CTX_set_default_verify_paths(websocket_tls_context) ||
            !SSL_CTX_set_min_proto_version(websocket_tls_context, TLS1_2_VERSION))
        {
            fail("TLS: OpenSSL could not start");
            return -1;
        }
        SSL_CTX_set_verify(websocket_tls_context, SSL_VERIFY_PEER, NULL);
    }
    ws->tls = SSL_new(websocket_tls_context);
    u8 ip[16];
    bool is_ip = inet_pton(AF_INET, host, ip) == 1 || inet_pton(AF_INET6, host, ip) == 1;
    if (!ws->tls || !SSL_set_fd(ws->tls, ws->fd) ||
        (is_ip ? !X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(ws->tls), host)               // (no SNI for an IP)
               : !SSL_set_tlsext_host_name(ws->tls, host) || !SSL_set1_host(ws->tls, host))) // (the name it checks)
    {
        fail("TLS: OpenSSL could not start");
        return -1;
    }
    for (;;)
    {
        ERR_clear_error();
        s32 result = SSL_connect(ws->tls);
        if (result == 1)
        {
            return 0;
        }
        s16 wait_for = websocket_tls_waits_for(ws->tls, result);
        s32 left = (s32)(deadline - time_now_ms());
        struct pollfd pfd = {ws->fd, wait_for, 0};
        if (!wait_for)
        {
            long verified = SSL_get_verify_result(ws->tls);
            char reason[160];
            if (verified != X509_V_OK)
            {
                fail("%s: its certificate is not trusted (%s)", host, X509_verify_cert_error_string(verified));
                return -1;
            }
            const char *why = ERR_reason_error_string(ERR_peek_last_error()); // ("wrong version number": plain HTTP)
            snprintf(reason, sizeof reason, "%s", why ? why : "the server ended the connection");
            fail("%s: no HTTPS there (%s)", host, reason);
            return -1;
        }
        if (left <= 0 || poll(&pfd, 1, left) <= 0)
        {
            fail("%s: no TLS reply", host);
            return -1;
        }
    }
}

// The Host header: the name as the server knows it, with a port that isn't the scheme's own
static void websocket_host_header(const RexAddress *address, char *out, u64 size)
{
    if (address->kind != ADDRESS_HTTPS && address->kind != ADDRESS_HTTP)
    {
        copy_text(out, size, "localhost");
        return;
    }
    bool ipv6 = strchr(address->host, ':') != NULL;
    s32 usual_port = address->kind == ADDRESS_HTTPS ? 443 : 80;
    if (address->port == usual_port)
    {
        snprintf(out, size, ipv6 ? "[%s]" : "%s", address->host);
    }
    else
    {
        snprintf(out, size, ipv6 ? "[%s]:%d" : "%s:%d", address->host, address->port);
    }
}

// connect to the address: ws->fd (non-blocking), with TLS for HTTPS. 0, or -1 (and fail).
static s32 websocket_open(WebSocket *ws, RexAddress *address, f64 deadline)
{
    if (address->kind == ADDRESS_HTTPS || address->kind == ADDRESS_HTTP)
    {
        ws->fd = websocket_connect_tcp(address->host, address->port, (s32)(deadline - time_now_ms()));
        if (ws->fd < 0)
        {
            return -1;
        }
        if (address->kind == ADDRESS_HTTP && address->tries && !address_is_private_link(ws->fd))
        { // (rex's rule for a bare host: nothing on the way can read plain HTTP on loopback or the tailnet)
            fail("%s: no HTTPS, and plain HTTP only on this machine or the tailnet (http://%s:%d asks for it)",
                 address->host, address->host, address->port);
            return -1;
        }
        return address->kind == ADDRESS_HTTPS ? websocket_start_tls(ws, address->host, deadline) : 0;
    }
    const char *socket_path = address_socket(address);
    if (!socket_path)
    {
        return -1;
    }
    ws->fd = websocket_connect_unix(socket_path);
    if (ws->fd < 0)
    {
        return -1;
    }
    fcntl(ws->fd, F_SETFL, fcntl(ws->fd, F_GETFL) | O_NONBLOCK); // (reads after poll, as TCP's)
    return 0;
}

static s32 websocket_connect(WebSocket *ws, RexAddress *address, const char *path, const char *subprotocol)
{
    *ws = (WebSocket){.fd = -1};
    f64 deadline = time_now_ms() + 10000;
    Buffer in = {0};
    if (websocket_open(ws, address, deadline))
    {
        goto fail;
    }
    u8 nonce[16];
    char key[32];
    if (!random_fill(nonce, sizeof nonce))
    {
        fail("no randomness");
        goto fail;
    }
    base64_encode(nonce, sizeof nonce, key);
    char host[300];
    websocket_host_header(address, host, sizeof host);
    Buffer req = {0};
    buffer_printf(&req,
                  "GET %s HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                  "Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Protocol: %s\r\n\r\n",
                  path, host, key, subprotocol);
    s32 w = websocket_write_all(ws, req.p, req.len);
    buffer_free(&req);
    if (w)
    {
        fail("write: %s", strerror(errno));
        goto fail;
    }
    // the response headers (whatever follows them is the first frames)
    char *hdr_end = NULL;
    while (!hdr_end)
    {
        buffer_reserve(&in, 4096);
        s64 r = websocket_io_read(ws, in.p + in.len, 4096);
        if (r < 0)
        {
            fail("connection closed during handshake");
            goto fail;
        }
        if (r == 0)
        {
            struct pollfd pfd = {ws->fd, POLLIN, 0};
            s32 left = (s32)(deadline - time_now_ms());
            if (left <= 0 || poll(&pfd, 1, left) <= 0)
            {
                fail("no handshake reply from %s", address_name(address));
                goto fail;
            }
            continue;
        }
        in.len += (u64)r;
        in.p[in.len] = 0;
        hdr_end = strstr((char *)in.p, "\r\n\r\n");
        if (!hdr_end && in.len > 16384)
        {
            fail("handshake reply too large");
            goto fail;
        }
    }
    u64 hdr_len = (u64)(hdr_end - (char *)in.p) + 4;
    if (strncmp((char *)in.p, "HTTP/1.1 101", 12) != 0)
    {
        char status[64]; // (its first line, printable: it is shown to the user)
        snprintf(status, sizeof status, "%.*s", (s32)strcspn((char *)in.p, "\r\n"), (char *)in.p);
        text_drop_controls(status);
        fail("upgrade refused: %s", status);
        goto fail;
    }
    // check Sec-WebSocket-Accept
    Sha1 s;
    sha1_init(&s);
    sha1_add(&s, key, strlen(key));
    sha1_add(&s, "258EAFA5-E914-47DA-95CA-C5AB0DC85B11", 36);
    u8 digest[20];
    sha1_end(&s, digest);
    char expect[32];
    base64_encode(digest, sizeof digest, expect);
    bool ok = false;
    for (char *l = (char *)in.p; l < hdr_end;)
    {
        char *e = strstr(l, "\r\n");
        if (!e)
        {
            break;
        }
        if (!strncasecmp(l, "Sec-WebSocket-Accept:", 21))
        {
            char *v = l + 21;
            while (*v == ' ')
            {
                v++;
            }
            ok = (u64)(e - v) == strlen(expect) && !strncmp(v, expect, strlen(expect));
        }
        l = e + 2;
    }
    if (!ok)
    {
        fail("bad Sec-WebSocket-Accept");
        goto fail;
    }
    buffer_consume(&in, hdr_len);
    ws->in_off = 0;
    ws->in = in;
    return 0;
fail:
    buffer_free(&in);
    if (ws->tls)
    {
        SSL_free(ws->tls);
    }
    if (ws->fd >= 0)
    {
        close(ws->fd);
    }
    *ws = (WebSocket){.fd = -1};
    return -1;
}

static s32 websocket_send(WebSocket *ws, s32 opcode, const void *data, u64 len)
{
    if (ws->fd < 0)
    {
        return -1;
    }
    u8 hdr[14];
    u64 h = 0;
    hdr[h++] = (u8)(0x80 | opcode);
    if (len < 126)
    {
        hdr[h++] = (u8)(0x80 | len);
    }
    else if (len < 65536)
    {
        hdr[h++] = 0x80 | 126;
        hdr[h++] = (u8)(len >> 8);
        hdr[h++] = (u8)len;
    }
    else
    {
        hdr[h++] = 0x80 | 127;
        for (s32 i = 7; i >= 0; i--)
        {
            hdr[h++] = (u8)((u64)len >> (8 * i));
        }
    }
    u8 mask[4];
    if (!random_fill(mask, 4))
    {
        return -1;
    }
    memcpy(hdr + h, mask, 4);
    h += 4;
    // one write for small frames (keystrokes): header and payload together
    ArenaTemp scratch = scratch_begin(NULL);
    u8 *frame = arena_push(scratch.arena, h + len);
    memcpy(frame, hdr, h);
    const u8 *src = data;
    for (u64 i = 0; i < len; i++)
    {
        frame[h + i] = src[i] ^ mask[i & 3];
    }
    s32 r = websocket_write_all(ws, frame, h + len);
    scratch_end(scratch);
    return r;
}

// one read, parsed before the main loop turns again: 64 KiB is under a millisecond of parsing, so a frame that comes
// due waits at most that long (at 256 KiB, 2.4 ms of unicode, 1.5% of the GUI's frames missed their refresh, against
// 0.5%); more reads cost no measurable throughput
#define WEBSOCKET_READ_BYTES (64 * 1024)

static s32 websocket_read(WebSocket *ws)
{
    if (ws->fd < 0)
    {
        return -1;
    }
    // TLS hands out a record (at most 16 KiB) per read: records up to the same 64 KiB, and every byte it has
    // decrypted, so none waits behind a poll that sees nothing more on the socket
    u64 got = 0;
    do
    {
        buffer_reserve(&ws->in, WEBSOCKET_READ_BYTES);
        s64 r = websocket_io_read(ws, ws->in.p + ws->in.len, WEBSOCKET_READ_BYTES);
        if (r < 0)
        {
            if (!ws->closed)
            {
                ws->close_code = 1006;
            }
            ws->closed = true;
            return -1;
        }
        if (r == 0)
        {
            break;
        }
        ws->in.len += (u64)r;
        ws->in.p[ws->in.len] = 0;
        got += (u64)r;
    } while (ws->tls && (got < WEBSOCKET_READ_BYTES || SSL_pending(ws->tls) > 0));
    return 0;
}

// drop the parsed bytes (once per batch, not per frame)
static void websocket_compact(WebSocket *ws)
{
    if (ws->in_off)
    {
        buffer_consume(&ws->in, ws->in_off);
        ws->in_off = 0;
    }
}

static void websocket_skip(WebSocket *ws, u64 n)
{
    ws->in_off += n;
}

static s32 websocket_next(WebSocket *ws, s32 *op, const u8 **data, u64 *len)
{
    for (;;)
    {
        u64 n = ws->in.len - ws->in_off;
        if (n < 2)
        {
            websocket_compact(ws);
            return 0;
        }
        u8 *p = ws->in.p + ws->in_off; // (after the check: closed, in.p is NULL)
        bool fin = p[0] & 0x80;
        s32 opcode = p[0] & 0x0F;
        bool masked = p[1] & 0x80;
        u64 plen = p[1] & 0x7F;
        u64 h = 2;
        if (plen == 126)
        {
            if (n < 4)
            {
                websocket_compact(ws);
                return 0;
            }
            plen = (u64)p[2] << 8 | p[3];
            h = 4;
        }
        else if (plen == 127)
        {
            if (n < 10)
            {
                websocket_compact(ws);
                return 0;
            }
            plen = 0;
            for (s32 i = 0; i < 8; i++)
            {
                plen = plen << 8 | p[2 + i];
            }
            h = 10;
        }
        if (masked)
        {
            h += 4; // (servers don't mask, but tolerate it)
        }
        if (opcode >= 8 && (plen > 125 || !fin))
        { // (RFC 6455 5.5: a control frame is whole and at most 125 bytes)
            LOG("ws: a malformed control frame (opcode %d, %" PRIu64 " bytes)", opcode, (u64)plen);
            ws->closed = true;
            ws->close_code = 1002;
            return 0;
        }
        if (plen > MAX_WEBSOCKET_MESSAGE)
        {
            LOG("ws: frame too large (%" PRIu64 ")", (u64)plen);
            ws->closed = true;
            ws->close_code = 1009;
            return 0;
        }
        if (n < h + plen)
        {
            websocket_compact(ws);
            return 0;
        }
        u8 *payload = p + h;
        if (masked)
        {
            for (u64 i = 0; i < plen; i++)
            {
                payload[i] ^= p[h - 4 + (i & 3)];
            }
        }
        if (opcode >= 8)
        { // control frames: never fragmented
            if (opcode == WS_PING)
            {
                websocket_send(ws, WS_PONG, payload, (u64)plen);
            }
            if (opcode == WS_CLOSE)
            {
                ws->closed = true;
                ws->close_code = plen >= 2 ? payload[0] << 8 | payload[1] : 1005;
                u64 rl = plen > 2 ? MIN((u64)plen - 2, sizeof ws->close_reason - 1) : 0;
                memcpy(ws->close_reason, payload + 2, rl);
                ws->close_reason[rl] = 0;
                text_drop_controls(ws->close_reason); // (shown to the user, on stderr too)
            }
            websocket_skip(ws, h + (u64)plen);
            continue;
        }
        if (opcode != 0)
        {
            buffer_clear(&ws->msg);
            ws->msg_op = opcode;
        }
        else if (!ws->msg_op)
        { // (a continuation of nothing)
            websocket_skip(ws, h + (u64)plen);
            continue;
        }
        if (ws->msg.len + plen > MAX_WEBSOCKET_MESSAGE)
        {
            ws->closed = true;
            ws->close_code = 1009;
            return 0;
        }
        buffer_append(&ws->msg, payload, (u64)plen);
        websocket_skip(ws, h + (u64)plen);
        if (!fin)
        {
            continue;
        }
        // hand out the whole message; the next call reuses `out`
        Buffer t = ws->out;
        ws->out = ws->msg;
        ws->msg = t;
        buffer_clear(&ws->msg);
        *op = ws->msg_op;
        ws->msg_op = 0;
        *data = ws->out.p;
        *len = ws->out.len;
        return 1;
    }
}

static void websocket_close(WebSocket *ws)
{
    if (ws->fd >= 0)
    {
        u8 code[2] = {1000 >> 8, 1000 & 0xFF};
        websocket_send(ws, WS_CLOSE, code, 2);
        if (ws->tls)
        {
            SSL_shutdown(ws->tls); // (its close_notify; the answer isn't waited for)
            SSL_free(ws->tls);
            ws->tls = NULL;
        }
        close(ws->fd);
    }
    buffer_free(&ws->in);
    buffer_free(&ws->msg);
    buffer_free(&ws->out);
    ws->fd = -1;
    ws->in_off = 0; // (with in emptied: websocket_next after a close finds nothing, not a length below zero)
    ws->msg_op = 0;
}
