// Where the Rex server is: reading an address as rex's -S does, and the ssh forward that reaches a server's socket
// on another machine.

static s32 address_fail(const char *text)
{
    fail("%s: not a server address (a host, HOST:PORT, https://HOST, http://HOST:PORT, ssh://[USER@]HOST[/SOCKET] "
         "or a socket path)",
         text);
    return -1;
}

static bool address_host_is_valid(const char *host)
{
    if (!host[0])
    {
        return false;
    }
    for (const char *c = host; *c; c++)
    {
        if (!isalnum((u8)*c) && *c != '.' && *c != '-' && *c != '_' && *c != ':')
        {
            return false;
        }
    }
    return true;
}

// HOST, HOST:PORT, [IPV6] or [IPV6]:PORT, length bytes of text. port stays as it is when none is given.
static s32 address_parse_host(const char *text, u64 length, RexAddress *address, bool *has_port)
{
    *has_port = false;
    const char *end = text + length;
    const char *host_end = end;
    const char *after = end;
    const char *host = text;
    if (length && text[0] == '[')
    {
        const char *close = memchr(text, ']', length);
        if (!close)
        {
            return -1;
        }
        host = text + 1;
        host_end = close;
        after = close + 1;
        if (after < end && *after != ':')
        {
            return -1;
        }
    }
    else
    {
        const char *colon = memchr(text, ':', length);
        if (colon)
        {
            host_end = after = colon;
        }
    }
    if ((u64)(host_end - host) >= sizeof address->host)
    {
        return -1;
    }
    memcpy(address->host, host, (u64)(host_end - host));
    address->host[host_end - host] = 0;
    if (!address_host_is_valid(address->host) || (text[0] != '[' && strchr(address->host, ':')))
    {
        return -1;
    }
    if (after < end)
    { // ":PORT"
        s32 port = 0;
        const char *c = after + 1;
        if (c == end)
        {
            return -1;
        }
        for (; c < end; c++)
        {
            if (!isdigit((u8)*c) || port > 65535)
            {
                return -1;
            }
            port = port * 10 + (*c - '0');
        }
        if (port < 1 || port > 65535)
        {
            return -1;
        }
        address->port = port;
        *has_port = true;
    }
    return 0;
}

static s32 address_parse(const char *text, RexAddress *address)
{
    *address = (RexAddress){0};
    if (strlen(text) >= sizeof address->text)
    {
        return address_fail(text);
    }
    copy_text(address->text, sizeof address->text, text);
    // clang-format off
    static const struct { const char *scheme; AddressKind kind; s32 port; } schemes[] = {
        {"https://", ADDRESS_HTTPS, 443},
        {"wss://",   ADDRESS_HTTPS, 443},
        {"http://",  ADDRESS_HTTP,  80},
        {"ws://",    ADDRESS_HTTP,  80},
    };
    // clang-format on
    if (!strncmp(text, "unix://", 7) || (!strstr(text, "://") && strchr(text, '/')))
    {
        const char *path = !strncmp(text, "unix://", 7) ? text + 7 : text;
        if (!path[0] || strlen(path) >= sizeof address->path)
        {
            return address_fail(text);
        }
        address->kind = ADDRESS_UNIX;
        copy_text(address->path, sizeof address->path, path);
        return 0;
    }
    for (u64 i = 0; i < array_count(schemes); i++)
    {
        u64 scheme_length = strlen(schemes[i].scheme);
        if (strncmp(text, schemes[i].scheme, scheme_length))
        {
            continue;
        }
        const char *rest = text + scheme_length;
        u64 length = strcspn(rest, "/");
        if (strcmp(rest + length, "") && strcmp(rest + length, "/"))
        { // (a path, a query or a fragment: rex refuses them too)
            return address_fail(text);
        }
        bool has_port;
        address->kind = schemes[i].kind;
        address->port = schemes[i].port;
        return address_parse_host(rest, length, address, &has_port) ? address_fail(text) : 0;
    }
    if (!strncmp(text, "ssh://", 6))
    {
        const char *rest = text + 6;
        const char *at = strchr(rest, '@');
        u64 length = strcspn(rest, "/");
        if (at && at < rest + length)
        {
            if (at == rest || (u64)(at - rest) >= sizeof address->user)
            {
                return address_fail(text);
            }
            memcpy(address->user, rest, (u64)(at - rest));
            address->user[at - rest] = 0;
            length -= (u64)(at + 1 - rest);
            rest = at + 1;
        }
        bool has_port;
        address->kind = ADDRESS_SSH;
        if (address_parse_host(rest, length, address, &has_port))
        {
            return address_fail(text);
        }
        const char *socket_path = rest + length;
        if (socket_path[0] && socket_path[1])
        { // (rex-rune's rule: the path goes into a command line on that machine)
            if (strlen(socket_path) >= sizeof address->path || strpbrk(socket_path, "'\"$`\\ "))
            {
                return address_fail(text);
            }
            copy_text(address->path, sizeof address->path, socket_path);
        }
        return 0;
    }
    if (strstr(text, "://"))
    {
        return address_fail(text);
    }
    bool has_port;
    address->kind = ADDRESS_HTTPS;
    if (address_parse_host(text, strlen(text), address, &has_port))
    {
        return address_fail(text);
    }
    address->tries = !has_port; // (a value with a port is always one address, as rex says)
    return 0;
}

static s32 address_default(RexAddress *address)
{
    *address = (RexAddress){.kind = ADDRESS_UNIX};
    const char *socket_path = getenv("REX_SOCKET");
    const char *runtime = getenv("REX_RUNTIME_DIR");
    s32 length;
    if (socket_path && *socket_path)
    {
        length = snprintf(address->path, sizeof address->path, "%s",
                          strncmp(socket_path, "unix://", 7) ? socket_path : socket_path + 7);
    }
    else if (runtime && runtime[0] == '/')
    {
        length = snprintf(address->path, sizeof address->path, "%s/server.sock", runtime);
    }
    else
    {
        length = snprintf(address->path, sizeof address->path, "/run/user/%u/rex/server.sock", (u32)getuid());
    }
    if (length < 0 || (u64)length >= sizeof address->path)
    { // (a path cut short would name another socket)
        fail("the Rex socket path is too long");
        return -1;
    }
    copy_text(address->text, sizeof address->text, address->path);
    return 0;
}

static bool address_is_local(const RexAddress *address)
{
    return address->kind == ADDRESS_UNIX;
}

enum
{
    ADDRESS_LINK_OTHER,
    ADDRESS_LINK_LOOPBACK,
    ADDRESS_LINK_TAILSCALE,
};

static s32 address_link_of(const struct sockaddr_storage *storage)
{
    if (storage->ss_family == AF_INET)
    {
        const u8 *ip = (const u8 *)&((const struct sockaddr_in *)storage)->sin_addr;
        return ip[0] == 127                                  ? ADDRESS_LINK_LOOPBACK
               : ip[0] == 100 && ip[1] >= 64 && ip[1] <= 127 ? ADDRESS_LINK_TAILSCALE
                                                             : ADDRESS_LINK_OTHER;
    }
    if (storage->ss_family != AF_INET6)
    {
        return ADDRESS_LINK_OTHER;
    }
    const u8 *ip = ((const struct sockaddr_in6 *)storage)->sin6_addr.s6_addr;
    static const u8 loopback[16] = {[15] = 1};
    static const u8 mapped[12] = {[10] = 0xff, [11] = 0xff};
    static const u8 tailscale[6] = {0xfd, 0x7a, 0x11, 0x5c, 0xa1, 0xe0};
    if (!memcmp(ip, loopback, 16))
    {
        return ADDRESS_LINK_LOOPBACK;
    }
    if (!memcmp(ip, mapped, 12))
    { // (an IPv4 address in IPv6's clothes)
        struct sockaddr_storage v4 = {.ss_family = AF_INET};
        memcpy(&((struct sockaddr_in *)&v4)->sin_addr, ip + 12, 4);
        return address_link_of(&v4);
    }
    if (!memcmp(ip, tailscale, 6) && !(ip[6] == 0x0b && ip[7] == 0x1a))
    { // (fd7a:115c:a1e0:b1a::/64 is 4via6, a route to another network: not a tailnet node)
        return ADDRESS_LINK_TAILSCALE;
    }
    return ADDRESS_LINK_OTHER;
}

static bool address_is_private_link(s32 fd)
{
    struct sockaddr_storage here = {0}, there = {0};
    socklen_t here_size = sizeof here, there_size = sizeof there;
    if (getsockname(fd, (struct sockaddr *)&here, &here_size) ||
        getpeername(fd, (struct sockaddr *)&there, &there_size))
    {
        return false;
    }
    s32 a = address_link_of(&here), b = address_link_of(&there);
    return a != ADDRESS_LINK_OTHER && a == b;
}

// ssh's arguments to reach the machine, then `extra` (NULL-terminated), in argv (room for max_args)
static void address_ssh_argv(const RexAddress *address, const char **argv, s32 max_args, char *port, u64 port_size,
                             char *destination, u64 destination_size, const char *const *extra)
{
    s32 count = 0;
    argv[count++] = "ssh";
    argv[count++] = "-o";
    argv[count++] = "BatchMode=yes"; // (it can't ask for a password or a new host key: rextty owns the screen)
    argv[count++] = "-o";
    argv[count++] = "ConnectTimeout=10";
    if (address->port)
    {
        snprintf(port, port_size, "%d", address->port);
        argv[count++] = "-p";
        argv[count++] = port;
    }
    for (; *extra && count < max_args - 3; extra++)
    {
        argv[count++] = *extra;
    }
    snprintf(destination, destination_size, "%s%s%s", address->user, address->user[0] ? "@" : "", address->host);
    argv[count++] = "--";
    argv[count++] = destination;
    argv[count] = NULL;
}

// start ssh with argv; its stdout in *out_fd if out_fd isn't NULL. Its pid, or -1.
static pid_t address_ssh_spawn(const char *const *argv, s32 *out_fd)
{
    s32 pipe_fds[2] = {-1, -1};
    if (out_fd && pipe2(pipe_fds, O_CLOEXEC))
    {
        return -1;
    }
    pid_t pid = fork();
    if (pid == 0)
    {
        setsid();                         // (away from rextty's terminal)
        prctl(PR_SET_PDEATHSIG, SIGTERM); // (a forward ends with the rextty it was made for)
        s32 null_fd = open("/dev/null", O_RDWR);
        dup2(null_fd, 0), dup2(out_fd ? pipe_fds[1] : null_fd, 1), dup2(null_fd, 2);
        close_range(3, ~0u, 0);
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }
    if (out_fd)
    {
        close(pipe_fds[1]);
        *out_fd = pid < 0 ? (close(pipe_fds[0]), -1) : pipe_fds[0];
    }
    return pid;
}

static void address_ssh_stop(pid_t pid)
{
    kill(pid, SIGTERM);
    while (waitpid(pid, NULL, 0) < 0 && errno == EINTR)
    {
    }
}

static s32 address_ssh_failed(const RexAddress *address)
{
    char destination[sizeof address->user + sizeof address->host + 1];
    snprintf(destination, sizeof destination, "%s%s%s", address->user, address->user[0] ? "@" : "", address->host);
    fail("ssh %s: no connection (ssh runs without asking for a password or a new host key: try `ssh %s` in a shell "
         "first)",
         destination, destination);
    return -1;
}

// ask the machine where its Rex server listens (rex-rune asks the same way)
static s32 address_ssh_ask_socket(RexAddress *address)
{
    const char *extra[] = {"printf %s \"${REX_SOCKET:-${REX_RUNTIME_DIR:-/run/user/$(id -u)/rex}/server.sock}\"", NULL};
    const char *argv[16];
    char port[8], destination[sizeof address->user + sizeof address->host + 1];
    address_ssh_argv(address, argv, array_count(argv), port, sizeof port, destination, sizeof destination, extra);
    // (the command goes after the destination)
    s32 count = 0;
    while (argv[count])
    {
        count++;
    }
    const char *command = argv[count - 3];
    argv[count - 3] = argv[count - 2], argv[count - 2] = argv[count - 1], argv[count - 1] = command;
    s32 out_fd;
    pid_t pid = address_ssh_spawn(argv, &out_fd);
    if (pid < 0)
    {
        return address_ssh_failed(address);
    }
    char answer[sizeof address->path];
    u64 length = 0;
    f64 deadline = time_now_ms() + 15000;
    for (;;)
    {
        s32 left = (s32)(deadline - time_now_ms());
        struct pollfd pfd = {out_fd, POLLIN, 0};
        if (left <= 0 || poll(&pfd, 1, left) <= 0)
        {
            break;
        }
        s64 got = read(out_fd, answer + length, sizeof answer - 1 - length);
        if (got <= 0)
        {
            break;
        }
        length += (u64)got;
        if (length == sizeof answer - 1)
        {
            break;
        }
    }
    close(out_fd);
    address_ssh_stop(pid);
    answer[length] = 0;
    if (answer[0] != '/' || strpbrk(answer, "\r\n'\"$`\\ "))
    {
        return address_ssh_failed(address);
    }
    copy_text(address->path, sizeof address->path, answer);
    return 0;
}

static const char *address_socket(RexAddress *address)
{
    if (address->kind == ADDRESS_UNIX)
    {
        return address->path;
    }
    if (address->kind != ADDRESS_SSH)
    {
        fail("%s: not a socket", address->text);
        return NULL;
    }
    if (address->ssh_pid > 0)
    {
        if (waitpid(address->ssh_pid, NULL, WNOHANG) == 0)
        {
            return address->forward; // (still forwarding)
        }
        address->ssh_pid = 0; // (it ended: the network went, or the machine restarted)
        unlink(address->forward);
    }
    if (!address->path[0] && address_ssh_ask_socket(address))
    {
        return NULL;
    }
    static u32 forward_count; // (one forward per address this process makes)
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    s32 length = snprintf(address->forward, sizeof address->forward, "%s/rextty-ssh-%d-%u.sock",
                          runtime && runtime[0] == '/' ? runtime : "/tmp", (s32)getpid(), forward_count++);
    if (length < 0 || (u64)length >= sizeof address->forward)
    {
        fail("ssh %s: the forward's socket path is too long", address->host);
        return NULL;
    }
    unlink(address->forward);
    char spec[sizeof address->forward + sizeof address->path + 2];
    snprintf(spec, sizeof spec, "%s:%s", address->forward, address->path);
    const char *extra[] = {"-N", "-o", "ExitOnForwardFailure=yes", "-o", "StreamLocalBindMask=0177", "-L", spec, NULL};
    const char *argv[24];
    char port[8], destination[sizeof address->user + sizeof address->host + 1];
    address_ssh_argv(address, argv, array_count(argv), port, sizeof port, destination, sizeof destination, extra);
    pid_t pid = address_ssh_spawn(argv, NULL);
    if (pid < 0)
    {
        return address_ssh_failed(address), NULL;
    }
    // ssh makes the socket once it is in and the forward is set up (ours: in /tmp anyone can make one with its name)
    for (s32 i = 0; i < 300; i++)
    { // (up to 15 s: ConnectTimeout and the login)
        struct stat st;
        if (!lstat(address->forward, &st) && S_ISSOCK(st.st_mode) && st.st_uid == geteuid())
        {
            address->ssh_pid = pid;
            return address->forward;
        }
        if (waitpid(pid, NULL, WNOHANG) == pid)
        {
            return address_ssh_failed(address), NULL;
        }
        usleep(50000);
    }
    address_ssh_stop(pid);
    unlink(address->forward);
    return address_ssh_failed(address), NULL;
}

static void address_close(RexAddress *address)
{
    if (address->kind == ADDRESS_SSH && address->ssh_pid > 0)
    {
        address_ssh_stop(address->ssh_pid);
        unlink(address->forward);
        address->ssh_pid = 0;
    }
}

static const char *address_name(const RexAddress *address)
{
    return address->label[0] ? address->label : address->text;
}
