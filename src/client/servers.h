// Which Rex server rextty is attached to: this machine's, or another one by a label of Rex's host list or by an
// address (rex's -S); :servers, :server and rextty.server.*.
#ifndef REXTTY_SERVERS_H
#define REXTTY_SERVERS_H

// a host of the host list, as rextty uses it
typedef struct
{
    char label[65];
    const char **endpoints; // in the order to try them (in the list's arena)
    s32 endpoint_count;
} ServerHost;

// Another rextty that tries a server on another machine (`rextty -S SERVER sessions`): one that doesn't answer holds a
// connection for many seconds, and this one goes on meanwhile.
typedef struct
{
    pid_t pid;    // 0: none
    s32 error_fd; // what it says when it can't connect
} ServerProbe;

enum
{
    SERVER_PROBE_POLL_MS = 100 // (how often a probe is looked at)
};

// false (and fail) if it can't be started
static bool servers_probe_start(ServerProbe *probe, const char *server);
// 1: the server answered; 0: not yet; -1 (and fail): it didn't
static s32 servers_probe_result(ServerProbe *probe);
static void servers_probe_end(ServerProbe *probe);

// the hosts of this machine's server's host list (hosts.list), in *hosts (in arena): their count, 0 when there are
// none or the server doesn't answer
static s32 servers_list(Arena *arena, ServerHost **hosts);
// Connect rex to server: a label of the host list, an address, or (NULL or "") this machine's server, started if
// it isn't running and start_local says so. 0, or -1 (and fail).
static s32 servers_connect(Rex *rex, const char *server, bool start_local);
// Leave this server for another (as servers_connect names it), attached to its current session: one on another machine
// once it has answered (servers_tick), this machine's at once.
static s32 servers_switch(const char *server);
static void servers_tick(f64 now, f64 *wake);
// rextty is attached to the server of that label of the host list (NULL: this machine's)
static bool servers_is_current(const char *label);
// Close every session for good and stop the server: it saves the sessions it has when it stops, and would bring them
// back when it next starts. 0, or -1 (and fail): the server still runs.
static s32 server_stop(Rex *rex);
static s32 command_servers(Args *a);
static s32 command_server(Args *a);
static void servers_complete(void);
// The server is on another machine, where what uses files or ports of this one doesn't work yet: true (and fail).
static bool servers_refuse_remote(void);

#endif
