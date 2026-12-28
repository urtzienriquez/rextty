# rextty: rules for the code, its layout and its API

Read this before changing anything. rextty is a Rex client (the installed `rex` server) that
draws terminals with libghostty-vt. One program, `rextty`, with two front ends: a GTK4 window
(`apps/gui`, the default) and the terminal it was started in (`apps/tui`: `rextty --tui`, and
always where there is no display). It is plain C11, written after Casey Muratori's advice
(computer_enhance) in the way of `~/Documents/GitHub/ectophys/docs/style.md`, which is the longer reference for every rule
here. When a rule and the code disagree, fix the code or, if the rule is wrong, the rule.

## Writing code

- Write the calls first: the code that will use a function or struct, as it should read,
  before the function. What it needs and returns follows from them.
- Usable before reusable. A case is written out where it happens; a function or struct is
  made from it when the same code appears a second time, from what the two have in common.
  A struct gathers what several pieces of code need at once, not a thing designed ahead.
- A function made of others stays replaceable by them: a higher-level call is a few
  lower-level calls, and those stay available for the case it does not fit.
- Judge a choice by its whole cost (writing, reading, changing, running), not its looks.
- Know what each choice asks of the machine: data used together lies together in plain
  arrays of plain structs; a table indexed by a kind replaces a branch per kind; an id is
  turned into a pointer or index once, not looked up inside a loop; a frame does no work
  for what did not change (rows are compared before they are drawn or sent).
- Frames are paced as Ghostty paces its renderer: the first change goes out at once (typing
  stays immediate), and a flood of output makes one frame per display refresh, not one per
  read (`TUI_FRAME_MS`; the GUI draws on GTK's frame clock, and its streams are read at a priority
  below GTK's redraw, in 64 KiB turns, so a flood can't starve or delay the frames; its frames go to
  a subsurface of their own, `GtkGraphicsOffload`, as Ghostty's do). Rows that scrolled are scrolled
  by the host terminal, not sent again (`screen_flush_scroll`); in the GUI they keep the glyphs
  already built for them (`gui_cells_reuse_moved`).
- The focus moves here before Rex answers (`view_focus`), so that a pane or tab change shows in the next frame and the
  keys after it reach the new pane. Only where Rex's answer is known: floating panes and zooms wait for it, and a
  direction with several panes beside goes to the one focused last, as Rex's (`pane_to_focus`). While a request is
  unanswered, a view doesn't take the focus back (`view_focus_is_old`).
- A pane shows from its snapshot's READY record on; its history is restored after, a page at a time from `app_tick`
  (`pane_history_restore`). Rows are then added above: what keeps a row counted from the top moves with them
  (`app_on_pane_history`). The shown panes' streams open first, the other tabs' one by one after (`pane_open_next`).
- The session shown before stays attached with its panes in `app.kept_panes` (`session_swap_panes`): going back shows
  them at once. They are apart from `app.panes` so that no lookup finds a pane that isn't shown; only the loops that
  read streams see both (`pane_stream_at`), and what a kept pane's output would tell the user is left out (`Pane.kept`).
- A closed pane is hidden (`session/hidden.c`; Rex: a detached block), its terminal kept in `app.panes` as another
  tab's, so that showing it is as quick. Rex's view hasn't it: `app.hidden` (from `session.list_blocks`) does, asked for
  before each view. A change made of several requests goes between `view_change_begin` and `_end`: Rex
  does changes in order, but can read for a view before it does them, so the view is asked for after the last answer.
- In the code a `Pane` is a window with the terminal of the buffer it shows: `Pane.block_id` is its place in Rex's layout,
  `Pane.buffer_id` what it shows; `app.focused` and `app.focused_buffer` likewise. They differ in a second window on a
  buffer (`session/views.c`): Rex holds its place with a block labelled `rextty-view ID`, and since Rex gives a client one
  stream for a block, its terminal is a copy that follows the stream of the buffer's own window (`pane_follow`). Both
  have the program's one size; a smaller window wraps it when drawing. So a cell of a window isn't the terminal's: go
  through `viewport_to_window` and `viewport_from_window`, never `x - pane->x` alone. Ask by
  place for the layout, by buffer for everything about the program.
- A program that takes a window's place (`:te PROGRAM`, `:edit`) says when it ends (OSC 7701;Q, `shell_send_new`) and
  waits a second, so that the buffer that was there takes the place again while there is one (`shell_give_place_back`).
- Work that can wait has a budget per tick, for all panes together (`HISTORY_TICK_MS`, `COMPRESS_TICK_MS`; a search
  that is being typed, `SEARCH_SLICE_MS`);
  with `REXTTY_LOG` a tick over 4 ms is logged, and how long each focus, tab or session change took.
- Understand a problem before fixing it. A change that hides a symptom is not a fix.
- Leave the code at least as sound as you found it.

## Data and functions

- Every type is a struct with public fields, or an enum. No hidden state behind handles
  except the libraries' own (`GhosttyTerminal`, `lua_State`, GTK).
- The work is done by functions that take the data they need. State that the whole client
  shares is one global, `app` (`client/app.h`): one instance, so no pointer to it is passed.
- Names say what the thing holds, in full words: `session_id`, `block_id`, `pane`,
  `window_id`, `count`, `context`; not `sid`, `p`, `n`, `ud`. A loop index is `i` (`j`, `k`
  nested); a symmetric pair is `a` and `b`; `x`, `y`, `w`, `h` are cells.
- A count is `..._count` (`pane_count`), a capacity `..._capacity`, a bound `max_...`
  (`max_args`), a time carries its unit (`..._ms`, `..._seconds`, `..._at` for a moment on
  the monotonic clock, in ms).
- A function that answers yes or no reads as a question: `is_`, `has_`, `can_`, or a verb in
  the third person (`pane_is_visible`, `picker_takes_keys`).
- A name at file scope is seen by the whole program (the unity build), so it starts with its
  topic: `pane_open`, `picker_close`, `keymap_set`, `rex_call`, `screen_flush`. One name
  does not serve two meanings.
- Types are `PascalCase` (`Pane`, `Picker`, `RexReply`), functions and variables
  `snake_case`, enum values `TOPIC_VALUE` (`MODE_NORMAL`), macros `UPPER_CASE`.
- Zero is the default: a struct set to `{0}` is valid. Where another value is the default,
  the function that makes the struct gives it (`options_default()`).

## Types and the C library

- Sized types with short names (`base/types.h`): `u8 u16 u32 u64 s8 s16 s32 s64 f32 f64`,
  `bool`, and `char` for text. A cell coordinate or count on screen is `s32`; a size in bytes
  or an index into memory `u64`; times `f64` ms. They are the same types as C's on this
  platform (`s32` is `int`, `u64` is `size_t`), so `main` and library callbacks use them too;
  a library's own types (`gboolean`, `lua_Integer`, `FT_Pos`) stay as the library names them.
- A 64-bit value is printed and scanned with `<inttypes.h>`'s macros (`"%" PRId64`).
- The C library through its C headers; `snprintf` for formatted text and `copy_text` to copy
  a string into a buffer, never `sprintf` or `strcpy`.
- The length of an array is `array_count(a)`, never `sizeof a / sizeof a[0]`.
- Casts are written as in C, `(s32)count`.

## Files and the build

- One translation unit (a unity build), as in Casey Muratori's sim86 and ectophys:
  `src/rextty.h` includes the system headers and then every module's header, and
  `src/rextty.c` includes `rextty.h` and then every shared module's `.c`.
  `src/apps/main.c` includes `rextty.c`, then the front ends' headers, then their `.c` files,
  `apps/frontend.c` and `apps/cli.c`, and has `main`. The compiler sees the whole program; a
  build is one compiler call.
- A module includes nothing. Every system header is in `rextty.h`; the front ends' own
  libraries (GTK, epoxy, FreeType, termios) are included at the top of `apps/main.c`.
- Every `.c` that others use has a `.h` beside it with its interface: the types other files
  use, then the declarations of the functions they call, in the order of the `.c`. A type
  or function used only in its own file stays in the `.c`, with no declaration; its comment
  is at its definition. `rextty.h` includes the headers after the ones they use (`base/`,
  then `input/`, `rex/`, `terminal/`, then the client's topics), and `client/app.h` last:
  `App` is made of the other modules' types.
- Every function and global is `static`.
- Each file holds one topic, in the folder of its topic (the layout below): everything of
  the topic is in that file, and nothing of another. A rule used in two places is one
  function in the file of its topic.
- The front ends call the shared code, and the shared code calls the front end through the
  functions of `apps/frontend.h`. `apps/frontend.c` defines them: a `switch` on `frontend_kind`
  (set by `main`) calls the running front end's own (`tui_theme_changed`, `gui_theme_changed`);
  no function-pointer hooks.
- A file that grows past one topic is split by topic (`client/`, `modes/normal_*.c`,
  `session/save.c` and `restore.c` were one file each); the files are included in the order
  that keeps every definition before its first use.
- `make` builds `build/rextty`, `make debug` `build/rextty-debug` with AddressSanitizer and
  UBSan, `make test` the unit tests in
  `tests/` (each includes `src/rextty.c` and `tests/frontend_none.c`, the empty front end). Builds have zero warnings with
  `-Wall -Wextra -Wshadow -Wformat=2 -Wvla`.

### Layout

| folder | topic |
|---|---|
| `src/rextty.h`, `src/rextty.c` | the unity build: every header, then every shared `.c`, in order |
| `src/base/` | under everything: `types.h`, `arena`, `errors`, `util` (byte buffers, text and UTF-8, logging, time, files in rextty's data folder, a detached process, `die`), `json`, `fuzzy` |
| `src/rex/` | the Rex server: `address` (where it is: a socket, HTTPS, HTTP, ssh), `websocket` (over a socket, TCP or TLS), `rex` (the control connection: requests, replies, events), `keymap` (the keymap Rex resolves), `key_spelling` |
| `src/input/` | `keys`: decoding what the host sends, key notation (`<C-x>`) |
| `src/terminal/` | `pane` (a pane's libghostty mirror and data stream), `viewport` (the part of its terminal a window shows: wrapped where it is narrower), `screen` (the grid and flushing it), `images` |
| `src/client/` | the attached client: `app` (its state), `panes`, `pane_input`, `view` (layout), `titles` (the names of panes and tabs), `sessions`, `events`, `keyboard`, `mouse`, `draw` (bar, borders), `messages`, `compose`, `startup`, `colors`, `themes` (the theme shown, light and dark, `:themes`), `links` (opening links: `:open`, `gx`, `rex open`), `servers` (which server: `-S`, the host list, `:servers`), `clients` (the server's other clients: `:clients`, attaching and leaving), `clipboard` (programs' copies, OSC 52), `shells` (the shell a pane runs, rextty's bash integration, where a new shell starts), `run` (start and the tick) |
| `src/modes/` | `modes` (TERMINAL and NORMAL, the clue box), `normal*` (NORMAL's text: its commands, text, a window's place in it (`normal_place`), search, motions, running, changing the shell's command line, changing the text typed in a program (`normal_box`, its cursor moved by `normal_walk`), keys, drawing) |
| `src/commands/` | `options`, `mappings` (the user's mappings: keys to keys or a function, `:map`, `:keys`), `commands` (session, tab and rextty commands), `edit` (files in the user's editor: `:edit`, `gf`), `command_line` (the `:` table and completion), `actions`, `lua` (the state, calling into it), `autocmds` (events and what runs on them), `lua_api` (the `rextty` module), `lua_complete`, `bufferplugin` (buffertypes and a pane's own keys), `async` (Lua's timers and programs) |
| `src/ui/` | `picker` (the minibuffer: lists, prompts, completion, history), `ui` (messages, prompts, choosing a session) |
| `src/session/` | saved sessions (`saved`, `saved_programs`, `save`, `restore`, `saved_list`), `navigation` (undo, focus history), `marks` (marks and the jump list), `hidden` (hidden buffers: closing, showing, `:undo` of a hide), `views` (several windows on one buffer), `closing` (the events before something closes, which can stop it), `targets` (naming sessions, tabs and panes; the list of every pane), `pane_commands`, `activity`, `watch` (agents that report nothing, seen by their screen), `resume`, `nvim` |
| `src/help/` | `help` (`:help`: the pages compiled in, tags, rendering, the reader pane both use, `K`), `tutor` (`:tutor`: the lessons and their exercises); `help_pages.h` is made from `doc/` |
| `doc/` | the help's pages in Neovim's help format (`help.txt` is the contents), and `tutor.txt`; `tools/gen_help.py` makes `src/help/help_pages.h` from them (a Makefile rule) |
| `src/apps/` | `main.c` (the unity file, the arguments, which front end runs), `frontend` (what the shared code asks of a front end, sent to the running one), `cli` (the commands that do their work and end: `rextty sessions`, `help`...) |
| `src/apps/tui/` | the terminal front end: `tui` (the loop, the host's colors and clipboard), `term` (the host terminal), `host_images` |
| `src/apps/gui/` | the GTK4 + OpenGL front end: `gui` (its state, starting and ending it), `events`, `scheme` (the desktop's light or dark), `defaults`, `cells`, `images`, `render` (a frame: cells, cursor, images, GL), `window`, `keyboard`, `selection`, `mouse`, `gl`, `font`, `keyenc` |
| `tests/` | unit tests and `frontend_none.c`, outside `src/` |

## Errors

- Errors are values (`base/errors.h`). A function that finds one records it with
  `fail("format", ...)` (printf-style, checked by the compiler) and returns a value the code
  after it can use (-1, false, NULL); only the first error is kept. No `char *err, size_t
  errlen` parameters.
- Each thing the user or Rex starts (`command_run`, an action from Rex, a call from Lua)
  begins with `clear_error()`, so an error nobody took can't hide the next one.
- The place that reports an error takes it: `notify_failure(prefix)` (the message box, red),
  `take_error(text, size)` (into Lua, or the reply to Rex), or `error_message()` on stderr
  before the program exits. A place that only logs it calls `clear_error()` after.
- Context goes in front with `prefix_error("%s: ", name)`. `command_run` puts the command's
  name in front of any error that doesn't start with it, and an action's error names the
  action in place of the command it ran, so a message never names two things
  (`pane.resize: left, down, up or right`).
- A command fails with a message a user can act on: what was wrong and, if not obvious, the
  words allowed (`tabmove: backward or forward`).
- Asserts check the code's own invariants; they are cheap (no search, no allocation).
- Out of memory ends the program (`die`), after the host terminal is restored.

## Security

- A server on another machine is untrusted (Neovim's `dev-ui-security`): nothing it sends (a reply, an event, a key's
  binding, a cell of a snapshot) chooses a file, a program, a link or a command of this machine, or reaches the host
  terminal, sh, Lua or a path as it is. What works only with files of this machine asks `servers_refuse_remote` first;
  `address_is_local` says which server it is (any Unix socket counts as local).
- What a program prints, and names given by others (sessions, tabs, buffers, folders), are data: quoted for what reads
  them (`shell_quote`, `json_quote_str`), without control characters when shown (`text_drop_controls`).
- A server that doesn't answer doesn't hold the client: a stream's handshake is waited for 5 s, by one pane for all of
  them (`pane_on_ticket`), and after a reply waited for in vain the next waits are short (`Rex.silent_since`).
- What output can make rextty do is bounded, as anyone's file can be printed: images placed (`IMAGES_PLACED_MAX`) and
  the time spent on their commands (`IMAGE_BUDGET_MS`, and more for the bytes sent: a picture is never lost), the time a pane's output takes before keys are read
  (`PANE_TURN_MS`: the rest waits in `Pane.waiting`), an image sent again (`HOST_IMAGE_PACE`), a search's matches
  (`SEARCH_MATCHES_MAX`), a pane's events in the queue (`AUTOCMD_FLOOD`), the glyphs kept (`font_is_full`).
- A new way in gets a case in `tests/hostile_test.c`.

## Memory

- All memory comes from arenas (`base/arena.h`), one per lifetime: blocks from `malloc`, given
  out in zeroed pieces (`arena_push`, `arena_push_struct`, `arena_push_array`,
  `arena_push_text`, `arena_copy_text`) and given back together with `arena_release`.
  Nothing in an arena is freed alone; no other code calls `malloc` or `free`.
- Each lifetime's arena is in the struct that owns it, with a comment that says when it is
  released: a JSON tree (`json_free` on any node), the session view (a `json_clone`; the
  tabs live in it), the resolved keymap and the server's actions (each reply), the user's
  mappings and the config (`config_arena`: until the config is read again), a
  choice list, an open minibuffer and its items, each history, a pane (the `Pane` itself is
  in its arena), the screen grids (until the next resize), the connection's requests and
  queued events, the client's arrays (`app_arena()`), the fonts, the GUI window.
- Temporary memory is a scratch scope: `ArenaTemp scratch = scratch_begin(conflict);` …
  `scratch_end(scratch);` on every path out. Pass the arena the function returns results in
  as `conflict` (or NULL), so the scratch arena is the other one. Scopes nest; end them in
  reverse order.
- An array that grows uses `arena_array_push(arena, items, count, capacity)`: a full array is
  copied to one twice as big in the same arena, so it wastes at most its own size. An array
  that is emptied and filled again keeps its room (set the count to 0, keep the pointer).
- Callbacks get their data as a copy, not as a pointer to free: a Rex request
  (`rex_call_with`), the minibuffer (`picker_open`), a prompt and a select take a `context`
  and its size, keep a copy, and give the callback a pointer to it. A context that needs
  more (a list) points into an arena handed over with it (`PickerOptions.arena`: the
  minibuffer releases it after `done`).
- `Buffer` (a growable byte string) is the one exception: without an `arena` it grows on the
  heap and its owner frees it (`buffer_free`); with one, it grows in that arena.
- Text that the code keeps is a `char name[N]` in its struct where it has a natural bound
  (ids, labels, key spellings), else a copy in the arena of its lifetime.

## Formatting and comments

- clang-format (`.clang-format`): Microsoft style, Allman braces, 4 spaces, 120 columns,
  braces on every body (`InsertBraces`), includes kept in order by hand. Run
  `clang-format -i` on what you change. A table laid out to be read is kept between
  `// clang-format off` and `// clang-format on`.
- A `switch` on an enum lists every value and has no `default`, so that the compiler names
  a value without a case.
- Comments say why, and where a number comes from; what the code does is in its names. A
  file starts with a comment that says its topic.

## The API: one vocabulary everywhere

rextty is used like Neovim: modes, a `:` command line, `rextty.*` in Lua, options in
`rextty.opt`. Every surface uses the same objects and verbs, so that knowing one command
tells you the others.

- **Objects**: `session`, `tab`, `window`, `buffer`, `float`, `font`, `theme`, `color`, `server`, `client`, `mode`. (Neovim's words: a
  buffer is a running shell or program, a window a place that shows one, a tab a layout of windows. Rex's "window" is
  a tab here, its "block" a buffer, and "pane" is said only of Rex's actions. The GTK window is "the app window" in the
  help.)
- **Look**: a list is columns with lowercase titles (`PickerOptions.titles`, rows of `picker_cell`), its prompt the thing
  it lists (`tab `, no colon), what its keys do in `keys` (F1), where you are marked `%`;
  a key that closes or deletes acts on the marked rows and leaves the list open (`many`, `stays`, `act`), asking over it (`asks`); a line to type has a colon
  (`rename tab: `). Arguments are `{name}`, optional ones `[name]`, as in the help. Words in capitals are only the mode's,
  on the bar (`NORMAL`): messages, descriptions and the help say "normal mode".
- **Verbs**: `new close only next previous rename move split focus navigate resize swap zoom
  balance send save restore delete increase decrease reset mute unread clear raise lower`.
- **Arguments**: directions `left down up right`; neighbours `next previous` (`+` and `-`
  too); a number counts from `rextty.opt.tab_base_index`. A missing name asks for it in the
  minibuffer (with completion) or uses the current one.
- **`!`** after a command skips its question (`:sessionclose!`), and an autocmd that would stop it (`:close!`); `:normal!` skips mappings, as Neovim's. It means nothing else.

### Commands (`:`)

A command is its object and verb fused, lowercase, as in Neovim (`:tabnew`, `:tabclose`):
`:sessionnew`, `:sessionclose`, `:tabrename`, `:windowfocus`, `:bufferrename`, `:floatnew`. A
command that only acts on rextty itself is one word (`:detach`, `:redraw`, `:reload`,
`:undo`, `:normal`, `:echo`, `:open`, `:lua`, `:action`, `:help`, `:tutor`). A command that lists things to choose from is the
plural noun (`:keys`, `:commands`, `:sessions`, `:servers`, `:clients`, `:resumes`, `:floats`, `:buffers`, `:allbuffers`, `:messages`, `:ports`), or the noun where
it has no plural (`:activity`). A list of places (`:buffers`, `:tabs`,
`:sessions`, `:servers`) shows the current one above the choices (`PickerOptions.header`) and has the one before first (of
servers, none is remembered), so that enter alone goes back to it; `#` names it in a command. A command with an object and no verb takes the thing's name
(`:session NAME`). Every command has a one-line help, `ARGS what it does`, shown by
`:commands` and completion. `:` runs commands only, as Neovim's runs Ex commands: an action
runs with `:action NAME`, Lua with `:lua`. What Neovim has a command for has Neovim's name and
its short forms (`:split :vsplit :new :vnew :close :only :resize :terminal :buffer :bnext :bprevious :bdelete :sbuffer :edit :sfind :messages`,
`:ls`), its modifiers too where they help (`:tab split`, `:vertical resize`); the rest of a window's or buffer's are fused as the others (`:windowzoom`, `:buffersend`). The full list is the table `commands` in
`commands/command_line.c`; adding one is a line there, its function, (if it takes words)
its completions in the same table, and its help.

### Help (`:help`)

Everything a user can name has a tag in `doc/*.txt`, in Neovim's help format: a command
`*:name*`, an option `*'name'*`, a Lua function `*rextty.x.y()*`, an event, a NORMAL key as it is
typed (`*gx*`, `*v_o*`). Actions and NORMAL commands by name get theirs in `index.txt`, which
rextty writes from its tables. `tests/help_test.c` fails when something has no tag, a tag is
twice, or a link names no tag: adding a command, option, function or key means adding its help.
Pages stay short, as Neovim's are: what it does, its arguments, a line of example.

### Actions

A user of rextty meets commands and Lua, as in Neovim; actions are Rex's side. They are the
names Rex's keymap binds keys to (`pane.split`, `client.tab.new`, `session.save`, the same in
every Rex client): rextty performs each by running one of its commands, and never renames
them. An action is a line of the table `actions` in `commands/actions.c`: its name, title,
category and the command it runs. rextty adds no action of its own for a command: its keys
reach Rex as `rextty.cmd` (a command line) and `rextty.cmdline` (`:`), which no other client may ask for. The defaults (`keymap_defaults`) are command
lines. An action is run by `:action NAME` and `rextty.action.run`, for what only Rex has
(`rex.action`, block methods), and named in the help's `index-actions` and `rex.txt` only.

### Lua (`rextty.*`)

- `rextty.cmd("tabnew work")` runs a command line; `rextty.cmd.tabnew("work")` the same
  (as `vim.cmd`). There are no other wrappers of commands. `rextty.feedkeys(keys)` types keys
  as if pressed (`nvim_feedkeys`; mode `"n"`: whatever is mapped), and `:normal KEYS` in NORMAL mode, as Neovim's. `rextty.v.count`
  is the count typed before a mapping (`vim.v`).
- Registries have the same three functions, `set`, `del`, `list`:
  `rextty.keymap.set(mode, lhs, rhs, opts)`, `rextty.command.set(name, fn, opts)`,
  `rextty.autocmd.set(event, fn, opts)` (returns an id for `del`; also `group` and `run`), `rextty.theme.set(name, colors)`
  (and `rextty.theme.get(name)`: its colours), `rextty.mark.set(name, opts)` (and `rextty.jump.list()`,
  as Neovim's `getjumplist()`).
- Colours, as Neovim's highlight groups: `rextty.color.set(name, value)`, `get`, `list` change and read one
  colour of what is shown (a theme's, by name or palette number, or rextty's own); in a `theme_changed`
  autocmd (Neovim's `ColorScheme`) they go with every theme.
- Scope: a session is what an instance of Neovim is: its buffers and tabs are its own, and
  a command, completion or list sees only them. What sees the others says so by its name (`:sessions`, `:allbuffers`, `:tabtosession`,
  `:buffertosession`), is about what needs you anywhere (`:activity`, `]a`), or goes back to where you were (`<C-o>`,
  global marks). A buffer's whole Rex id names it from any session, for scripts and events.
- Naming things: a session, tab or buffer is named as `rex` names it (a *target*, `session/targets.c`): `0`
  the current one, its id or the end of it (Rex's lists show the last 6), or its name (a tab, a buffer: its number
  too; a buffer's is rextty's, `Pane.number`). One name works in rextty (`:buffer tests`), Lua (`{ buffer = "tests" }`) and a script
  (`rex send -b tests`); a name two have is an error asking for the number. A command that acts on a buffer
  takes a target, as Neovim's API takes a buffer (0: the current one).
- Data, as Neovim's `nvim_list_bufs` and `getbufinfo`: a `list` lists the session's, or another's
  (`rextty.tab.list({ session = "work" })`), or a tab's (`rextty.buffer.list({ tab = 0 })`);
  `rextty.session.list()`, `rextty.session.current()`, `rextty.server.list()`, `rextty.server.current()`, `rextty.client.list()`, `rextty.buffer.get(target)`, `rextty.buffer.current()`, and the windows of the session shown (`rextty.window.list()`, `current()`: the buffer each shows, its tab and place).
  `:buffers` is the same list for a person (`:ls`), with Neovim-like marks.
- Terminals, as Neovim's channels: `rextty.buffer.send(text, { buffer, keys, submit })` (keys in Neovim's
  notation; submit: paste then Enter, Rex's `input` method), `rextty.buffer.text(target, opts)` (Rex's
  `format`). `:buffersend` reads the notation (`:buffersend make<CR>`).
- Later, as Neovim's `vim.defer_fn` and `vim.system`: `rextty.timer.set/del/list` and
  `rextty.system(argv, opts, on_exit)` (`commands/async.c`); their functions run from `app_tick`, and
  the front ends poll the programs' pipes.
- `rextty.action.run(name, args)`, `rextty.action.list()` (Rex's actions), `rextty.notify(msg, level)`
  (levels `"info"`, `"warn"`, `"error"`), `rextty.ui.select`, `rextty.ui.input`.
- `rextty.opt.<name>`: read and set any option; a wrong value is an error naming what is
  allowed. A table option (`theme = {dark = …, light = …}`) is assigned whole.
- Events (`rextty.autocmd`): `attached`, `session_changed`, `session_closing`, `leaving`, `tab_changed`, `tab_closing`,
  `window_changed`, `window_closing`, `buffertype`, `buffer_opened`, `buffer_closing`, `buffer_closed`, `buffer_hidden`,
  `buffer_shown`, `command_finished`, `buffer_exited`, `bell`, `agent_changed`, `theme_changed`, `mode_changed`,
  `client_attached`, `client_detached`, `user`. They are the table `autocmd_events` in `commands/autocmds.c`, with what
  the patterns of each are compared with. The options are Neovim's (`pattern`, `buffer`, `once`, `group`, `desc`), and so
  is the callback's table: `id`, `event`, `match`, `group`, `data`, `session`, and what the event is about (`tab`,
  `buffer`, `buffertype`, `theme`, `mode`, `client`, `agent`, `status`, `exit_code`). An event found where Lua can't run
  (a pane's output being read) is queued for `app_tick` (`autocmd_emit_later`).
- A `..._closing` event comes before anything changed, and an autocmd that fails stops the closing (`session/closing.c`);
  a command that closes something asks there first, passes its `!` as `force`, and looks again for what it had found.
- Keymap modes are Neovim's letters or names: `n`/`normal`, `t`/`terminal`, `v`/`x`/`visual`,
  `o` (after an operator), `""` for every mode, a Rex mode's name, or a list `{"n", "t"}`.
  One spelling each: no other synonyms. A `rhs` is, as Neovim's, the keys to type
  (`"<C-d>zz"`, `":tabnew<CR>"`), with `<Cmd>LINE<CR>`, `<Plug>(NORMAL command)` and `<Nop>`, or a Lua function
  (with `expr`: it returns the keys). They have their built-in meaning unless `remap`. Mappings stay in rextty
  (`commands/mappings.c`): Rex gets the defaults and what was taken away from them, so a server never sends one.
- A buffer's own keys, as Neovim's filetypes and ftplugins: a buffer's buffertype is `help`, `tutor`
  or its program; when the focused buffer's changes, rextty runs its own bufferplugin (the help's
  keys), `<config>/bufferplugin/<buffertype>.lua`, then the `buffertype` autocmds
  (`commands/bufferplugin.c`). There `rextty.keymap.set(..., { buffer = true })` binds a key of
  that buffer only (NORMAL mode's, before every other).
- No compatibility names: when a name changes, the old one goes (README and
  `examples/init.lua` change with it).

### Options (`rextty.opt`)

Named object first, then what they set, with the unit where there is one:
`tab_base_index`, `window_resize_step`, `window_borders`, `hidden`, `window_dim_unfocused`, `window_cursor_unfocused`,
`undo_seconds`, `clue_delay_ms`, `timeout_ms`, `minibuffer_lines`, `scroll_enters_normal`,
`yank_enters_terminal`, `yank_highlight_ms`, `bar`, `activity_marks`, `activity_agents`, `bar_right`, `tab_title`, `notify_desktop`,
`notify_command_seconds`, `remote_control`, `shell`, `shell_integration`, `start_mode`, `leader`, `mouse`,
`mouse_hide_while_typing`, `paste_protection`, `resize_overlay`, `scrollbar`, `minimum_contrast`, `title`,
`confirm_kill`, `theme`, `font_family`, `font_size`, `font_features`.
An option is one row of the table `options` in `commands/options.c` (name, kind, field,
range or words, whether `false` turns it off, what it changes); reading, setting, errors and
completion go through that table, and `:set` (Neovim's: `name?`, `name=value`, `name`, `noname`)
too. Defaults are in `options_default()` only; README and
`examples/init.lua` list them all. `false` turns off what can be off (`bar`,
`clue_delay_ms`, `timeout_ms`, `window_dim_unfocused`, `window_cursor_unfocused`, `undo_seconds`, `yank_highlight_ms`, `theme`, `remote_control`,
`notify_command_seconds`, `minimum_contrast`).

### Command line (`rextty ...`)

The same names as the commands: `rextty [SESSION]` attaches in a window (`--tui`: in this
terminal; `--clean`: with the defaults, reading no init.lua; `-S SERVER`: on another Rex server, as
`rex -S` names it, also `$REX_SERVER`), `rextty sessions` lists,
`rextty sessionrestore [NAME]` (no name: lists the saved ones), `rextty sessionclose NAME`,
`rextty serverstop [-y]`, `rextty help [TOPIC]`, and `rextty events [N]` (a debugging aid).

## Testing

- `make all debug test` after every change: zero warnings, every test passes.
- Try a change in the real program, under the debug build, against a Rex server of its own,
  never the user's: `rex server run --listen unix://$DIR/t.sock --state-dir $DIR/state`
  (both flags), with `REX_SOCKET=$DIR/t.sock` for rextty and scratch `XDG_*_HOME` dirs,
  driven in a detached `tmux -L <name>` as `rextty --tui` (without `--tui` it opens a window on
  the user's desktop; the window is tried in Xephyr, with `DISPLAY` set to it and
  `WAYLAND_DISPLAY` unset) (capture with `capture-pane -e`). The `rex` CLI
  ignores `REX_SOCKET`: give it `-S unix://$DIR/t.sock --autostart=false`, or it talks to
  the user's server. A terminal of the test server doesn't name its socket either: `rex` typed
in it (`rex open`, `rex do`) reaches the user's server unless it has `-S` too. Run rextty
directly, not under `script`: when its input ends `script` types ctrl-d into the program, and
in TERMINAL mode that ends the focused shell. Stop only processes you started, by pid; never
`pkill -f`.
- In tmux, send `Escape` and the next key in separate `send-keys` calls: together they
  arrive as alt+key.
- Do not install (`~/.local/bin` is the user's), and do not touch the user's
  `~/.config/rextty`, their Rex server or its socket.
- A change that reorganises code keeps the behaviour identical: the same output, the same
  messages.
- The GUI cannot be seen from here: say so when a change touches it.

## Where the code is not there yet

The rules above are how code is written from now on. These parts of the older code don't
follow them yet; fix them in a file when you change it, and update this list:

- **Local names.** Every file-scope name has its topic, but many locals and some fields are
  still one letter or abbreviated (`n`, `s`, `b`, `r`; `Row.n`
  and `Row.cap` in the GUI; `RexPending.cb`).
- **Local `Buffer`s** (about 100) grow on the heap; each could be a scratch buffer, which
  needs a conflict-free scratch scope at its call sites.
- **The GUI** builds with zero warnings but cannot be seen here (only in Xephyr); every GUI
  change is untested until the user runs `rextty`.
