// rextty's command line: what `rextty --help` prints, and the commands that do their work and end (sessions,
// sessionclose, serverstop, events, help). main.c reads the arguments.

static void cli_usage(FILE *f)
{
    fputs("usage: rextty [session]              a window attached to {session} (created if it doesn't\n"
          "                                     exist), or to the server's current session\n"
          "       rextty --tui [session]        the same in this terminal (with no display: always)\n"
          "       rextty --clean ...            the same with the defaults: no init.lua\n"
          "       rextty -S {server} ...        the same on another Rex server: a label of `rex hosts`,\n"
          "                                     a host, https://{host}, http://{host}:{port} or\n"
          "                                     ssh://[{user}@]{host} (also $REX_SERVER)\n"
          "       rextty sessions               list the sessions\n"
          "       rextty sessionrestore [name]  bring back a saved session and attach to it\n"
          "                                     (open already: attach; no name: list them)\n"
          "       rextty sessionclose {name}    end a session and its programs\n"
          "       rextty serverstop [-y]        close every session and stop the Rex server\n"
          "       rextty events [N]             print the server's events for N seconds (10)\n"
          "       rextty help [topic]           read the help (:help) from {topic} on\n"
          "\n"
          "The commands are the ones of rextty's command line (:sessions, :sessionrestore...).\n"
          "Configuration: ~/.config/rextty/init.lua. Keys: <Space>fk, or :keys.\n",
          f);
}

static s32 cli_connect(Rex *rex, bool start)
{
    if (servers_connect(rex, app_server, start))
    {
        fprintf(stderr, "rextty: %s\n", error_message());
        return -1;
    }
    return 0;
}

static void cli_disconnect(Rex *rex)
{
    rex_disconnect(rex);
    address_close(&rex->address);
}

static s32 cli_sessions(void)
{
    Rex rex;
    if (cli_connect(&rex, true))
    {
        return 1;
    }
    ArenaTemp scratch = scratch_begin(NULL);
    SessionInfo *sessions;
    s32 count = session_list_from(&rex, scratch.arena, &sessions);
    if (count < 0)
    {
        fprintf(stderr, "rextty: %s\n", error_message());
    }
    for (s32 i = 0; i < count; i++)
    {
        text_drop_controls(sessions[i].label); // (whoever named it could hold escapes in it)
        text_drop_controls(sessions[i].id);
        printf("%-20s %s\n", sessions[i].label[0] ? sessions[i].label : "?", sessions[i].id);
    }
    scratch_end(scratch);
    cli_disconnect(&rex);
    return count < 0;
}

static s32 cli_sessionclose(const char *name)
{
    Rex rex;
    if (cli_connect(&rex, false))
    {
        return 1;
    }
    ArenaTemp scratch = scratch_begin(NULL);
    SessionInfo *sessions;
    s32 count = session_list_from(&rex, scratch.arena, &sessions);
    char id[96] = "";
    s32 same_name_count, found = session_index(sessions, count, name, &same_name_count);
    if (found >= 0)
    {
        copy_text(id, sizeof id, sessions[found].id);
    }
    scratch_end(scratch);
    if (same_name_count > 1)
    {
        fprintf(stderr, "rextty: %d sessions are named %s: give its id (rextty sessions)\n", same_name_count, name);
        cli_disconnect(&rex);
        return 1;
    }
    if (count < 0)
    { // (not "no session": the list itself failed, and why)
        fprintf(stderr, "rextty: can't list the sessions: %s\n", error_message());
        cli_disconnect(&rex);
        return 1;
    }
    s32 status = 1;
    if (!id[0])
    {
        fprintf(stderr, "rextty: no session %s\n", name);
    }
    else
    {
        Buffer b = {0};
        session_payload(&b, id);
        // (a connection may only destroy a session it's attached to)
        Json *r = rex_call_sync(&rex, "session.attach", (char *)b.p, 10000);
        if (r)
        {
            json_free(r);
            r = rex_call_sync(&rex, "session.destroy", (char *)b.p, 10000);
        }
        buffer_free(&b);
        if (r)
        {
            status = 0;
        }
        else
        {
            fprintf(stderr, "rextty: %s\n", error_message());
        }
        json_free(r);
    }
    cli_disconnect(&rex);
    return status;
}

static s32 cli_serverstop(bool yes)
{
    if (!yes)
    {
        if (!isatty(STDIN_FILENO))
        {
            fputs("rextty: serverstop closes every session and its programs; pass -y to confirm\n", stderr);
            return 1;
        }
        fputs("Close every session and stop the Rex server? [y/N] ", stderr);
        char line[16];
        if (!fgets(line, sizeof line, stdin) || (line[0] != 'y' && line[0] != 'Y'))
        {
            return 1;
        }
    }
    Rex rex;
    if (cli_connect(&rex, false))
    {
        return 1;
    }
    signal(SIGHUP, SIG_IGN); // (typed in one of its panes: that pane goes before the server is stopped)
    s32 status = server_stop(&rex) ? 1 : 0;
    if (status)
    {
        fprintf(stderr, "rextty: %s\n", error_message());
    }
    cli_disconnect(&rex);
    return status;
}

// debug: print every raw message for a while
static s32 cli_events(s32 seconds)
{
    Rex rex;
    if (cli_connect(&rex, false))
    {
        return 1;
    }
    Json *r = rex_call_sync(&rex, "session.bootstrap", "{\"event_scope\":\"all\",\"attach_session_ids\":[]}", 5000);
    json_free(r);
    f64 end = time_now_ms() + seconds * 1000.0;
    while (time_now_ms() < end)
    {
        struct pollfd pfd = {rex.ws.fd, POLLIN, 0};
        if (poll(&pfd, 1, 200) <= 0)
        {
            continue;
        }
        if (websocket_read(&rex.ws) < 0)
        {
            break;
        }
        s32 op;
        const u8 *d;
        u64 len;
        while (websocket_next(&rex.ws, &op, &d, &len) == 1)
        {
            ArenaTemp scratch = scratch_begin(NULL);
            char *text = arena_push_text(scratch.arena, (const char *)d, len);
            text_drop_controls(text);
            puts(text);
            scratch_end(scratch);
        }
        if (fflush(stdout))
        {
            break; // (whoever read them ended: rextty events | head)
        }
    }
    cli_disconnect(&rex);
    return 0;
}

// rextty help TOPIC: the help, in $PAGER (else less) from the topic's tag on; piped, the plain text from there
static s32 cli_help(const char *topic)
{
    options_default(); // (the index names the default leader: init.lua isn't read here)
    s32 tag = help_lookup(topic);
    if (tag < 0)
    {
        fprintf(stderr, "rextty: %s\n", error_message());
        return 1;
    }
    Buffer plain = {0}, shown = {0};
    help_text(&plain, false);
    s64 at = help_tag_line_offset((const char *)plain.p, help_tag_name(tag));
    at = MAX(at, 0);
    if (!isatty(STDOUT_FILENO))
    {
        fwrite(plain.p + at, 1, plain.len - (u64)at, stdout);
        buffer_free(&plain);
        return 0;
    }
    s64 line = 1;
    for (s64 i = 0; i < at; i++)
    {
        line += plain.p[i] == '\n';
    }
    help_text(&shown, true);
    const char *pager = getenv("PAGER");
    char command[256];
    if (pager && *pager)
    {
        copy_text(command, sizeof command, pager);
    }
    else
    {
        snprintf(command, sizeof command, "less -R +%" PRId64 "g", line);
    }
    FILE *f = popen(command, "w");
    s32 status = 1;
    if (f)
    {
        signal(SIGPIPE, SIG_IGN); // (the pager quits before reading it all)
        fwrite(shown.p, 1, shown.len, f);
        status = pclose(f) == 0 ? 0 : 1;
    }
    else
    {
        fprintf(stderr, "rextty: can't run %s\n", command);
    }
    buffer_free(&plain);
    buffer_free(&shown);
    return status;
}
