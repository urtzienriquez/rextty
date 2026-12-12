// Where the Rex server is: the forms rex's -S takes, and where plain HTTP to a bare host is allowed.

#include "../src/rextty.c"
#include "frontend_none.c"

static s32 failures;

#define CHECK(what, cond)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            printf("FAIL %s\n", what);                                                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

// text reads as kind, host, port, path, user and tries
static void parses(const char *text, AddressKind kind, const char *host, s32 port, const char *path, const char *user,
                   bool tries)
{
    RexAddress a;
    clear_error();
    s32 r = address_parse(text, &a);
    if (r)
    {
        printf("FAIL %s: %s\n", text, error_message());
        failures++;
        return;
    }
    bool ok = a.kind == kind && !strcmp(a.host, host) && a.port == port && !strcmp(a.path, path) &&
              !strcmp(a.user, user) && a.tries == tries && !strcmp(a.text, text);
    if (!ok)
    {
        printf("FAIL %s: kind %d host '%s' port %d path '%s' user '%s' tries %d\n", text, a.kind, a.host, a.port,
               a.path, a.user, a.tries);
        failures++;
    }
}

static void refuses(const char *text)
{
    RexAddress a;
    clear_error();
    char what[200];
    snprintf(what, sizeof what, "%s is refused", text);
    CHECK(what, address_parse(text, &a) < 0 && strstr(error_message(), "not a server address"));
    clear_error();
}

// the link class of an IPv4 or IPv6 address
static s32 link_of(const char *ip)
{
    struct sockaddr_storage s = {0};
    if (strchr(ip, ':'))
    {
        s.ss_family = AF_INET6;
        inet_pton(AF_INET6, ip, &((struct sockaddr_in6 *)&s)->sin6_addr);
    }
    else
    {
        s.ss_family = AF_INET;
        inet_pton(AF_INET, ip, &((struct sockaddr_in *)&s)->sin_addr);
    }
    return address_link_of(&s);
}

s32 main(void)
{
    // a bare host tries the list; with a port or a scheme it is one address
    parses("studio", ADDRESS_HTTPS, "studio", 0, "", "", true);
    parses("rex.tail1234.ts.net", ADDRESS_HTTPS, "rex.tail1234.ts.net", 0, "", "", true);
    parses("rex.example:7297", ADDRESS_HTTPS, "rex.example", 7297, "", "", false);
    parses("https://rex.example", ADDRESS_HTTPS, "rex.example", 443, "", "", false);
    parses("https://rex.example/", ADDRESS_HTTPS, "rex.example", 443, "", "", false);
    parses("wss://rex.example:8443", ADDRESS_HTTPS, "rex.example", 8443, "", "", false);
    parses("http://127.0.0.1:7297", ADDRESS_HTTP, "127.0.0.1", 7297, "", "", false);
    parses("ws://box", ADDRESS_HTTP, "box", 80, "", "", false);
    parses("[::1]:7297", ADDRESS_HTTPS, "::1", 7297, "", "", false);
    parses("http://[fd7a:115c:a1e0::1]:7297", ADDRESS_HTTP, "fd7a:115c:a1e0::1", 7297, "", "", false);
    // sockets
    parses("/run/user/1000/rex/server.sock", ADDRESS_UNIX, "", 0, "/run/user/1000/rex/server.sock", "", false);
    parses("unix:///tmp/t.sock", ADDRESS_UNIX, "", 0, "/tmp/t.sock", "", false);
    parses("./t.sock", ADDRESS_UNIX, "", 0, "./t.sock", "", false);
    // ssh
    parses("ssh://box", ADDRESS_SSH, "box", 0, "", "", false);
    parses("ssh://me@box:2222", ADDRESS_SSH, "box", 2222, "", "me", false);
    parses("ssh://me@box/run/rex/server.sock", ADDRESS_SSH, "box", 0, "/run/rex/server.sock", "me", false);
    parses("ssh://box/", ADDRESS_SSH, "box", 0, "", "", false);
    // what rex refuses, and what isn't an address at all
    refuses("");
    refuses("ftp://box");
    refuses("https://me:secret@box");
    refuses("https://box/path");
    refuses("https://box?x=1");
    refuses("https://box:0");
    refuses("https://box:70000");
    refuses("box:");
    refuses("my box");
    refuses("::1");
    refuses("ssh://@box");
    refuses("ssh://box/run/$(rm)/s.sock");
    refuses("ssh://box/a b");
    refuses("unix://");
    // plain HTTP to a bare host: loopback or the tailnet (not 4via6), both ends the same kind
    CHECK("127.0.0.1 loopback", link_of("127.0.0.1") == ADDRESS_LINK_LOOPBACK);
    CHECK("::1 loopback", link_of("::1") == ADDRESS_LINK_LOOPBACK);
    CHECK("::ffff:127.0.0.1 loopback", link_of("::ffff:127.0.0.1") == ADDRESS_LINK_LOOPBACK);
    CHECK("100.64.0.1 tailnet", link_of("100.64.0.1") == ADDRESS_LINK_TAILSCALE);
    CHECK("100.127.255.254 tailnet", link_of("100.127.255.254") == ADDRESS_LINK_TAILSCALE);
    CHECK("100.128.0.1 not", link_of("100.128.0.1") == ADDRESS_LINK_OTHER);
    CHECK("100.63.0.1 not", link_of("100.63.0.1") == ADDRESS_LINK_OTHER);
    CHECK("fd7a:115c:a1e0::5 tailnet", link_of("fd7a:115c:a1e0::5") == ADDRESS_LINK_TAILSCALE);
    CHECK("4via6 not", link_of("fd7a:115c:a1e0:b1a::5") == ADDRESS_LINK_OTHER);
    CHECK("192.168.1.2 not", link_of("192.168.1.2") == ADDRESS_LINK_OTHER);
    // the name a list shows
    RexAddress a;
    address_parse("https://rex.example", &a);
    CHECK("name: as given", !strcmp(address_name(&a), "https://rex.example"));
    copy_text(a.label, sizeof a.label, "studio");
    CHECK("name: the label", !strcmp(address_name(&a), "studio"));
    CHECK("not local", !address_is_local(&a));
    address_parse("/tmp/t.sock", &a);
    CHECK("a socket is local", address_is_local(&a));
    if (failures)
    {
        return 1;
    }
    printf("address: all passed\n");
    return 0;
}
