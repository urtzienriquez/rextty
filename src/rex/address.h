// Where the Rex server is: a Unix socket on this machine, an HTTPS or HTTP address, or a machine reached through
// ssh. The forms are rex's own (-S): see doc/remote.txt.
#ifndef REXTTY_ADDRESS_H
#define REXTTY_ADDRESS_H

typedef enum
{
    ADDRESS_UNIX,
    ADDRESS_HTTPS,
    ADDRESS_HTTP,
    ADDRESS_SSH,
} AddressKind;

typedef struct
{
    AddressKind kind;
    char host[256]; // HTTPS, HTTP, SSH: the machine (an IPv6 address without its brackets)
    s32 port;       // HTTPS, HTTP; SSH: 0 for ssh's own
    char path[108]; // UNIX: the socket; SSH: the socket on that machine ("": ask it)
    char user[64];  // SSH: "" for ssh's own
    bool tries;     // a bare host: HTTPS on 443, then on 7297, then HTTP on 7297 where that is safe
    char text[512]; // as it was given (for messages)
    char label[65]; // the host list's label it was found by, else ""
    // SSH: the forward of that machine's socket to one here, made when first connecting
    s32 ssh_pid;
    char forward[108];
} RexAddress;

// The port rex tries after 443 on a bare host.
#define ADDRESS_REX_PORT 7297

// text as an address. -1 (and fail) when it is none of the forms.
static s32 address_parse(const char *text, RexAddress *address);
// the local server's socket: $REX_SOCKET, else $REX_RUNTIME_DIR/server.sock, else /run/user/UID/rex/server.sock
static s32 address_default(RexAddress *address);
// the server is this machine's (a Unix socket, not reached through ssh): its files and ports are ours
static bool address_is_local(const RexAddress *address);
// both ends of a TCP connection are loopback, or both are in Tailscale's ranges (100.64.0.0/10,
// fd7a:115c:a1e0::/48): plain HTTP to a bare host is allowed there, as rex allows it
static bool address_is_private_link(s32 fd);
// the Unix socket to connect to: UNIX's own, or SSH's forward (made, or made again when its ssh ended). NULL (and
// fail) when there is none.
static const char *address_socket(RexAddress *address);
// end SSH's forward (nothing for the others)
static void address_close(RexAddress *address);
// how the address reads in a list: its label, else what was given
static const char *address_name(const RexAddress *address);

#endif
