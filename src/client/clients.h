// The other clients of the Rex server (another rextty, rex-ox, a phone, the rex CLI): :clients,
// rextty.client.list, and the message when one attaches to this session or leaves it.
#ifndef REXTTY_CLIENTS_H
#define REXTTY_CLIENTS_H

// a client of the server, as client.list describes it
typedef struct
{
    char id[96];
    char name[64]; // the program, as it names itself (rextty, rex, Rex.app); "" if it didn't say
    char version[32];
    char kind[16];      // app, cli, agent or other
    char platform[16];  // linux, macos, ios...
    char label[64];     // the device's name, as its user set it
    char user[128];     // who it is, as Rex identified it (uid 1000, alice@example.com)
    char transport[16]; // how it came: unix, tcp, tailscale, pairing
    char address[64];   // its network address ("" on a socket)
    char connected_at[40];
    bool lost;                // its connection dropped: Rex waits a minute for it to come back
    bool current;             // this rextty
    const char **session_ids; // the sessions it is attached to (in the list's arena)
    s32 session_count;
} ClientInfo;

// the clients of the server, or (session_id) of that session, in *clients (in arena): their count, or -1 (and fail)
static s32 clients_list(Arena *arena, const char *session_id, ClientInfo **clients);
// a client that joined the server or changed (client_joined, client_changed): its name, for the messages
static void clients_note(const Json *client);
static void clients_forget(const char *client_id);
// a client attached to this session, or left it (client_connected, client_disconnected)
static void clients_on_session(const char *client_id, bool attached, const Json *principal);
static s32 command_clients(Args *a);

#endif
