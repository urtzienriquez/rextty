// rextty: Ghostty with sessions, a Rex client. It opens a window of its own (gui/: GTK 4 and OpenGL), or runs in
// the terminal it was started in (tui/: `rextty --tui`, and always where there is no display). The whole program as
// one translation unit: the shared program, then the terminal's files, the window's, and the command line.

#ifdef __SANITIZE_ADDRESS__
#include <sanitizer/asan_interface.h>
#endif
#include <sys/ioctl.h>
#include <termios.h>
#include <zlib.h>

#include <epoxy/gl.h>
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include FT_TRUETYPE_TABLES_H
#include <gio/gio.h>
#include <glib-unix.h>
#include <gtk/gtk.h>
#include <hb-ft.h>
#include <hb.h>

#include "../rextty.c"

#include "tui/term.h"
#include "tui/tui.h"
#include "tui/host_images.h"

#include "gui/keycodes.h"
#include "gui/emoji.h"
#include "gui/keyenc.h"
#include "gui/font.h"
#include "gui/gl.h"
#include "gui/scheme.h"
#include "gui/gui.h"
#include "gui/defaults.h"
#include "gui/cells.h"
#include "gui/images.h"
#include "gui/render.h"
#include "gui/window.h"
#include "gui/keyboard.h"
#include "gui/selection.h"
#include "gui/mouse.h"

#include "cli.h"

#include "tui/term.c"
#include "tui/tui.c"
#include "tui/host_images.c"

#include "gui/keyenc.c"
#include "gui/font.c"
#include "gui/gl.c"
#include "gui/gui.c"
#include "gui/events.c"
#include "gui/scheme.c"
#include "gui/defaults.c"
#include "gui/cells.c"
#include "gui/images.c"
#include "gui/render.c"
#include "gui/window.c"
#include "gui/keyboard.c"
#include "gui/selection.c"
#include "gui/mouse.c"

#include "frontend.c"
#include "cli.c"

s32 main(s32 argc, char **argv)
{
    bool in_terminal = false;
    signal(SIGPIPE, SIG_IGN); // (a server that hung up: a write that fails. OpenSSL's can't ask for that itself)
    if (getenv("REX_SERVER") && *getenv("REX_SERVER"))
    {
        app_server = getenv("REX_SERVER"); // (as rex reads it: -S goes first)
    }
    for (s32 i = 1; i < argc;)
    { // --clean, --tui and -S SERVER anywhere: the defaults, the terminal, the server; the others as without them
        bool clean = !strcmp(argv[i], "--clean"), tui = !strcmp(argv[i], "--tui");
        bool server = !strcmp(argv[i], "-S") || !strcmp(argv[i], "--server");
        if (server && i + 1 >= argc)
        {
            fprintf(stderr, "rextty: %s needs a server: a label of `rex hosts`, or an address\n", argv[i]);
            return 1;
        }
        if (!strncmp(argv[i], "--server=", 9))
        {
            app_server = argv[i] + 9;
        }
        if (server)
        {
            app_server = argv[i + 1];
        }
        s32 taken = server ? 2 : clean || tui || !strncmp(argv[i], "--server=", 9) ? 1 : 0;
        if (taken)
        {
            app_clean |= clean;
            in_terminal |= tui;
            memmove(&argv[i], &argv[i + taken], (u64)(argc - i - taken + 1) * sizeof *argv); // (with the NULL)
            argc -= taken;
        }
        else
        {
            i++;
        }
    }
    const char *cmd = argc > 1 ? argv[1] : NULL;
    if (cmd && !strcmp(cmd, "help"))
    {
        return cli_help(argc > 2 ? argv[2] : "");
    }
    if (cmd && (!strcmp(cmd, "-h") || !strcmp(cmd, "--help")))
    {
        cli_usage(stdout);
        return 0;
    }
    if (cmd && !strcmp(cmd, "sessions"))
    {
        return cli_sessions();
    }
    if (cmd && !strcmp(cmd, "sessionrestore"))
    {
        if (argc == 2)
        {
            return saved_print();
        }
        if (argc != 3)
        {
            cli_usage(stderr);
            return 1;
        }
        app_restore = argv[2];
        cmd = NULL, argc = 1;
    }
    if (cmd && !strcmp(cmd, "sessionclose"))
    {
        if (argc != 3)
        {
            cli_usage(stderr);
            return 1;
        }
        return cli_sessionclose(argv[2]);
    }
    if (cmd && !strcmp(cmd, "serverstop"))
    {
        return cli_serverstop(argc > 2 && (!strcmp(argv[2], "-y") || !strcmp(argv[2], "--yes")));
    }
    if (cmd && !strcmp(cmd, "events"))
    {
        return cli_events(argc > 2 ? atoi(argv[2]) : 10);
    }
    if (argc > 2 || (cmd && cmd[0] == '-'))
    { // (an option it hasn't isn't a session's name)
        cli_usage(stderr);
        return 1;
    }
    if (!in_terminal && (getenv("WAYLAND_DISPLAY") || getenv("DISPLAY")))
    {
        frontend_kind = FRONTEND_WINDOW;
        return gui_run(cmd);
    }
    // in this terminal; inside a Rex terminal already (like tmux inside tmux): only if asked
    frontend_kind = FRONTEND_TERMINAL;
    const char *tp = getenv("TERM_PROGRAM");
    copy_text(app.own_block_id, sizeof app.own_block_id, getenv("REX_BLOCK") ? getenv("REX_BLOCK") : "");
    // (another server, or a session named: rextty runs, and won't show the session it is in)
    if ((getenv("REX_BLOCK") || (tp && !strcmp(tp, "rex"))) && !app_server && !cmd && !getenv("REXTTY_NESTED"))
    {
        fputs("rextty: this terminal is already inside a Rex session (switch sessions with <Space>ff;\n"
              "        name another session or server, or set REXTTY_NESTED=1, to nest anyway)\n",
              stderr);
        return 1;
    }
    return tui_run(cmd);
}
