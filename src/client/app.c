// The attached client's state (`app`), shared by the files in client/: panes (panes.c) and what
// is typed into them (pane_input.c), the session's view and layout (view.c), sessions
// (sessions.c), Rex's events (events.c), keys and the mouse (keyboard.c, mouse.c), drawing
// and composing the screen (draw.c, messages.c, compose.c), and the client's life (startup.c,
// colors.c, run.c). The frontends (apps/tui, apps/gui) run the event loop and show the screen.

#define WRITE_CHUNK 16384 // bytes of input per block.method write
#define SYNC_HOLD_MS 150  // longest we wait for a pane's synchronized update
#define MARK_SETTLE_MS 16 // how long the mark of an unfocused window's cursor waits to move (a frame)
#define PING_MS 20000

// the client's own arena, for as long as it runs: the arrays that grow with the panes, titles and activity it has
// seen (their removals leave room for the next ones)
static Arena *app_arena(void)
{
    if (!app.arena)
    {
        app.arena = arena_create(64 * 1024);
    }
    return app.arena;
}
