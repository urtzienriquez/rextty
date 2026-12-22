# rextty

A client for the [Rex](https://www.superlogical.com/rex) server. `rextty` opens a window of its
own; `rextty --tui` runs inside your terminal instead and looks like a plain terminal: no bar
and no frames, so every cell belongs to your panes. Where there is no display (over ssh), it
always runs in the terminal.

Your shells live in the Rex server, so they keep running when you close the terminal. Rex
saves your sessions and brings them back after a restart, including the programs Rex knows
how to resume. rextty draws panes with Ghostty's own terminal engine (libghostty-vt). In a
terminal, it writes only the cells that changed, and the focused program talks to your terminal
directly (kitty keyboard protocol, bracketed paste, mouse), so it feels like plain Ghostty.

rextty is a Rex client, not a tmux clone. Keys, actions and modes come from Rex's own
keymap, so a binding in `~/.config/rex/init.lua` works here as it does in the other Rex apps.
rextty also uses what Rex offers beyond tmux:

- closes you can undo
- going back and forward through where you've been, across sessions
- floating panes
- program status (OSC 7501) and notifications from every session, with why an agent waits
  (permission, a question, a sign-in)
- Program Resume
- questions from your own Rex actions
- what a program copies (OSC 52) reaches your clipboard, and `rex open` opens links in your browser
- the ports your programs listen on (`:ports`)
- `rex do -C rextty …`, with what other clients may do in `rextty.opt.remote_control`
- Rex servers on other machines: `rextty -S HOST` over HTTPS (Tailscale), plain HTTP on a
  network you trust, or ssh; the labels of `rex hosts`; `:servers` to switch

If the Rex server isn't running, `rextty` (and `rextty sessions`) start it. With Rex's systemd
units, that means restarting `rex.socket`, which recreates the socket so systemd starts the
server; without them it runs `rex server start`. This only applies to the default socket
(not `REX_SOCKET`), and never to `rextty serverstop`.

```
rextty                       a window on the server's current session
rextty NAME                  a window on session NAME (created if it doesn't exist)
rextty --tui [NAME]          the same, inside this terminal
rextty sessions              list sessions
rextty sessionrestore [NAME] bring back a saved session (no NAME: list the saved ones)
rextty sessionclose NAME     end a session and its programs
rextty serverstop [-y]       close every session and stop the Rex server
rextty --clean [NAME]        the same with the defaults: no init.lua
rextty -S SERVER ...         the same on another Rex server (also $REX_SERVER)
rextty help [TOPIC]          read the help in your pager (piped: as text)
```

These are the names of rextty's own commands (`:sessions`, `:sessionrestore`, see
[Commands](#commands)).

A SERVER is what `rex -S` takes: a label of `rex hosts`, a host (HTTPS on 443, then 7297, then plain
HTTP on 7297 only on loopback or the tailnet), `HOST:PORT` or `https://HOST`, `http://HOST:PORT`,
`ssh://[USER@]HOST[/SOCKET]` (your ssh forwards the server's socket), or a socket path. A server with
Tailscale (`rex server tailscale on`) is `rextty -S rex.tail1234.ts.net` from another machine of the
tailnet. On another machine's server, `:help`, `:tutor`, saving sessions, `:ports`, localhost links
and dropped files say they need this machine's, for now (`:help remote`).

With no theme set (see [Themes](#themes)), the programs inside see the colours of the terminal
`rextty --tui` runs in. rextty asks it for them at start and again whenever it switches between light and
dark (mode 2031), and passes them to Rex. So Neovim, say, gets a light or dark background along
with the terminal. A terminal that doesn't answer leaves things as they were. With a theme set,
rextty gives the terminal the theme's colours while it runs, and puts the terminal's own back when
it leaves.

`kill -TSTP` gives the terminal back as it was, and rextty redraws when it continues (`fg`).
`kill -STOP` can't be caught, so the terminal stays raw until the process continues.

## Help and the tutor

rextty has help as Neovim's: short pages with tags and links, for everything (Rex, the modes,
every command, option, key and Lua function). `:help` opens it in a floating pane, read in
NORMAL mode: enter (or ctrl+]) follows a link, ctrl+o goes back, `q` closes it. `:help TOPIC`
goes to a topic (`:help :tabnew`, `:help 'leader'`, `:help rextty.keymap.set()`, `:help gx`), with
tab to complete; `K` on a word in any pane looks it up, and `g?` opens the contents.
`rextty help TOPIC` reads the same pages from a shell. The pages are in [doc/](doc/).

`:tutor` teaches rextty by doing, as Neovim's `:Tutor`: nine short lessons (modes, reading, panes,
floats, tabs, the command line, sessions, help, your config) in a session of their own, beside a
shell to practise in. Each exercise shows ✗ until rextty sees it done, then ✓.

## The window

`rextty` opens a window of its own, so no terminal runs underneath. It is the same client as
`rextty --tui` (sessions, tabs, splits, floats, undo, the keymap, `init.lua`), drawn by the window
itself. Tabs sit in a slim bar at the top, borders are thin lines, and the colours are
`rextty.opt.theme`'s ([Themes](#themes)). It reads no other program's configuration.

It draws the way Ghostty does on Linux: GTK4 and OpenGL 4.3, FreeType with light hinting,
HarfBuzz shaping (ligatures), linear-corrected blending, and its own crisp box-drawing and
powerline glyphs. The font is `rextty.opt.font_family`, `font_size` and `font_features`. It
follows the desktop when it switches between light and dark, at once, with the theme for each.
The programs inside hear of it too: rextty gives Rex the colours, so Neovim, say, sees a light or
dark background. `rextty.opt.font_features = "-calt"` turns off a font's contextual ligatures; with
JetBrains Mono that makes shaping text about three times cheaper. Symbols are drawn as Ghostty
draws them: as emoji only where Unicode says so by default (⚡ is an emoji, ⚠ is a text symbol in
the text's colour), or where the program asks with a variation selector (`⚠️` is an emoji).

- **Keys:** libghostty-vt's encoder, so the kitty keyboard protocol, modifyOtherKeys and
  input methods (dead keys, compose) work as in Ghostty.
- **Mouse:** click a tab to switch to it, click a pane to focus it, drag a border to resize.
  Drag to select, double-click for a word, triple-click for a line (ctrl+triple
  for a command's output), alt+drag for a block. Selecting copies to the primary selection;
  middle-click pastes it. Programs that read the mouse get it; hold shift to select anyway.
  Right-click for a menu (copy, paste, open a link, split, close). A link under the pointer
  or NORMAL's cursor is underlined (a URL in the text while ctrl is held), and where a
  program's link goes shows in a box at it (`K` on a link in NORMAL mode shows it too). Click in the line at a shell's prompt to move the cursor there.
- **Clipboard:** ctrl+shift+c copies, ctrl+shift+v pastes (bracketed when the program asks).
- **Scrolling:** the wheel scrolls back through history; typing returns to the bottom. A
  scrollbar shows while a pane is scrolled back.

Set `REXTTY_STATS=1` with `REXTTY_LOG` to log how long frames take.

## The minibuffer

Everything you type or answer opens at the bottom of the screen, as in Emacs or Neovim's
command line: choosing a session, `:commands`, `:keys`, the `:` command line,
names, y/n questions, NORMAL mode's searches and questions from your Rex actions. It takes only
the lines it needs, and fzf isn't needed. Messages appear in a small floating box in the top-right
corner (red for errors), and go away on their own: after 3 seconds, 6 for an error.

- **Choosing from a list:** type to filter. Matching is fuzzy, space-separated words must all
  match, and a capital letter makes it case-sensitive. Enter picks; esc or ctrl-g cancels;
  up/down, ctrl-n/p and tab move.
- **The `:` command line:** tab shows the choices for the word at the cursor, with their
  descriptions (none chosen yet); then tab/shift-tab or ctrl-n/ctrl-p put one in and move
  through them, like Neovim's wildmenu. Typing narrows them to those that still match;
  a space, or moving to another word, closes them. The first word lists the commands; after
  `:action`, every action's name, Rex's block methods (`com.superlogical.terminal.format`…)
  too. After a command,
  tab completes its argument: directions, session names,
  saved sessions, tab numbers. After `:lua`, it completes Lua's own names from
  the running Lua: `:lua rextty.pane.` tab lists what `rextty.pane` holds, `rextty.opt.` the
  options.
  Up/down (and ctrl-p/ctrl-n while no choices are shown) go through earlier commands; with something typed, only those that start with it
  (`:lua` then up: your earlier `:lua` lines). The history is kept between runs, in
  `~/.local/state/rextty/history`.
- **Editing:** ctrl-u, ctrl-w, ctrl-a/e, ctrl-b/f and the arrows work everywhere.
  Backspace on an empty line closes it.

## Images and resizing

Programs can show images with the Kitty graphics protocol: Neovim's built-in
`vim.ui.img`, `kitten icat`, `chafa -f kitty`, image previews. The window draws them
itself. In a terminal, rextty sends them on to the terminal it runs in, so that one
needs the protocol too (Ghostty and kitty have it). Either way they're cut to their pane
and stay out of the minibuffer. A pane keeps up to 320 MB of images (their pixels,
uncompressed), as Ghostty does; past that the oldest go.

A pane can be squeezed down to one column, but its terminal never gets narrower
than 12 columns (the pane shows the left part), as with a narrow Ghostty window.
While a border moves, the programs get each new size at once, so text reflows as you
drag. When two rextty windows show the same session, the one you used last sets the
panes' sizes.

Bash doesn't mark its prompt, so resizing a pane makes it redraw the prompt over
the wrong lines. As Ghostty does, rextty starts bash (4.4 or later) with a shell integration of
its own: it marks the prompt and each command's output (OSC 133), and says the directory (OSC 7).
Your startup files still run, through `~/.local/share/rextty/bash-startup.bash`, and `~/.bashrc`
isn't touched. That applies to shells started after you upgrade. `rextty.opt.shell_integration
= false` turns it off. With the marks, a bash at its prompt gets the next size once it has
redrawn for the last one, and while a border moves its terminal stays wider than its prompt:
below that, bash miscounts its own lines.

A bash that rextty doesn't start (one you run from zsh, or on another machine over ssh) has
no marks, and a quick drag piles up copies of its prompt. To give it the marks, add this at the
end of its `~/.bashrc` (rextty writes the file when it starts; `REX_BLOCK` is set only in
Rex's panes):

```bash
if [ -n "$REX_BLOCK" ] && [ -r "${XDG_DATA_HOME:-$HOME/.local/share}/rextty/bash-integration.bash" ]; then
  . "${XDG_DATA_HOME:-$HOME/.local/share}/rextty/bash-integration.bash"
fi
```

A bash that rextty starts loads it once either way.

zsh gets the same, as Ghostty's: rextty starts it with `ZDOTDIR` pointing at
`~/.local/share/rextty/zsh/`, whose `.zshenv` puts your `ZDOTDIR` back and reads your own
`.zshenv`, so your startup files run as always; at the first prompt it adds the marks to your
prompt, and at each redraw tells rextty the command line's length (an autosuggestion drawn after
it isn't part of it), for NORMAL mode's editing of the command.

## Modes

rextty is modal, like Neovim, and starts in NORMAL mode:

- **NORMAL**: keys move through the focused pane's text and run rextty's keys. Space is
  the leader. Nothing you type reaches the program. `NORMAL` and your position show in
  the bar (or in the bottom-right corner with no bar).
- **TERMINAL**: `i` (or `a`, `I`, `A`). Every key goes to the program (your shell,
  Neovim and its own modes) except `ctrl+\ ctrl+n`, which goes back to NORMAL, and the keys
  mapped for every mode (`ctrl+alt+h/l`, `alt+shift+h/j/k/l`, your keys of mode `""`).

For one NORMAL command from TERMINAL, `alt+space` (Vim's `ctrl+o` in insert mode): the bar
says `(NORMAL)`, you can move about first, and the first command (a yank, `gt`, `ctrl+w l`,
`<leader>ff`, a `:` line) takes you back to TERMINAL. `alt+space k k yy` copies the line two
up without leaving the program; `esc` or `alt+space` again goes back with nothing done.

`ctrl+\ ctrl+n` is Neovim's own way out of its terminal mode, and works in any terminal.
As in Neovim, `ctrl+\` followed by any other key sends both to the program, so `ctrl+\`
still reaches it. Inside Neovim the key leaves Neovim's own mode first, as Neovim expects:
from its terminal, insert or visual mode, it goes to Neovim's normal mode; pressed again
(Neovim already in normal mode), it goes to rextty's NORMAL. rextty asks Neovim its mode
through Neovim's socket, so this needs no setup. To use another key, map it in mode `t`
(see below): `ctrl+[`, say, which needs a terminal with the kitty keyboard protocol, such as
Ghostty, to tell it from `esc`.

The bar reads `MODE session  1 tab  2 tab …` from the left, and at the right the keys of a
sequence you're typing (`space`, `2y`) and, in NORMAL mode, your line (`12/340`). The mode is a
pill in its colour and the tab you're on another; a tab's marks follow its name: `󰊓` a zoomed
pane, `󰈉 2` minimized floating panes, `󰂛` muted, `●` something needs you. The pills' round ends
and the marks are Nerd Font symbols: Ghostty has them built in, and the window's default font
(JetBrainsMono Nerd Font) has them; another font may show boxes. With no bar, the bottom-right
corner shows the same marks for the tab you're on. The mode's name has a fixed width, so the
tabs don't move when the mode changes. The whole bar, tabs
included, takes a tint in TERMINAL mode (teal) and in VISUAL (purple), so you see at a glance
where keys go: the tab you're on keeps a block in its own shade of the tint, and the text is
kept readable on it. NORMAL mode keeps the plain bar, with the mode a quiet grey pill and the
tab you're on a little lifted from it. `rextty.opt.bar_right` adds text of your own at the right end. The colours are `mode_text` (the name) and `mode_terminal`,
`mode_visual` (the tints), set with `rextty.color.set` (see [Themes](#themes)).

In NORMAL mode the block cursor starts on the program's cursor, and the pane holds still:
output that keeps coming (Claude writing an answer, a build) doesn't scroll the text or the
cursor away while you read or select. TERMINAL mode shows what came meanwhile. Scrolling
back with the wheel in TERMINAL mode goes to NORMAL mode, and back to TERMINAL at the bottom
(`rextty.opt.scroll_enters_normal`).

**Clues.** If you stop partway through a key sequence (`space`, `g`, `ctrl+w`, `yi`…)
for half a second, a box in the bottom-right corner lists the keys that can come next
and what they do, like mini.clue. `+name` marks a group of more keys.

**Moving and yanking** work as in Neovim:

| keys | |
|---|---|
| `h j k l`, `w b e ge`, `W B E gE` | characters, words, WORDs, with counts (`5j`, `3w`) |
| `0 ^ $` | start, first character, end of the line |
| `gg G`, `H M L` | top and bottom of the scrollback, of the screen |
| `ctrl+u/d`, `ctrl+b/f`, PageUp/PageDown, `ctrl+y/e` | half a screen, a screen, a line |
| `f F t T ; ,` | to a character on the line |
| `%` | the matching bracket |
| `{ }` | empty lines |
| `[[ ]]` | the shell prompt before or after (needs shell integration, OSC 133) |
| `/ ?`, `n N`, `* #` | search forward or back (incremental, every match highlighted) |
| `zz zt zb` | the cursor's line in the middle, top or bottom |
| `m{a-z}`, `m{A-Z}`, `'{mark}` `` `{mark} `` | set a mark of the pane, or a global one (any pane, any session, kept for the next start); go to its line or its place (`''` back where the last jump came from; `:marks`, `:markdelete`) |
| `ctrl+o`, `ctrl+i` (`tab`) | back and forward along the jump list (`gg G`, searches, marks, and going to another pane, tab or session, as Neovim's); `:jumps` |
| `v V ctrl+v`, `o` | select characters, lines or a block; jump to the other end |
| `iw aw iW aW ip ap i" a" i' i( a( i[ i{ i< …` | text objects, after `v` or `y` |
| `y` | yank the selection, or `y` + a motion or object (`yw`, `y$`, `yi(`, `2yy`) |
| `yy Y` | yank lines |
| `d c`, `dd cc`, `x X s S C D r ~`, `g~ gu gU`, `p P`, `u ctrl+r`, `.` | change the command typed at the shell's prompt, as text in Neovim (`ciw`, `dt)`, `xp`); `cc` on a command run before puts it at the prompt again; deletes don't touch the clipboard |
| `i a`, `I A` | TERMINAL mode: on the command, before or after the cursor; at its start or end (from anywhere) |
| `esc` | leave the selection, then the search's highlights |
| `:`, `ctrl+l` | the command line; redraw |
| `K`, `gx` | the help for the word under the cursor; open the link under it |
| `gt gT`, `ctrl+pagedown ctrl+pageup` | next and previous tab (round from the last to the first); `3gt` tab 3, `2gT` two back |
| `g tab` | the tab you were on before |
| `+ - =` | zoom in, out, back to 100% (the window: its font, a point at a time; in a terminal the zoom is the terminal's own) |
| `ZD` | detach: leave, the session keeps running |
| `ZZ` | close the session and its programs (asks first) |
| `ZQ` | close every session and stop the Rex server: the next `rextty` starts clean (asks first; `rex server stop` keeps the sessions) |
| `ctrl+w h/j/k/l`, arrows, `w p` | focus a pane; the next, the previous |
| `ctrl+w H/J/K/L` | move the pane (swap with the neighbour) |
| `ctrl+w v / s` | split right / down |
| `ctrl+w t / b` | the first pane (top left) / the last |
| `ctrl+w T` | move the pane to a new tab |
| `ctrl+w gt / gT / g tab` | as `gt`, `gT`, `g tab` |
| `ctrl+w q / o` | close the pane / the others (hidden, still running) |
| `ctrl+w z / =` | zoom the pane (again: back) / balance the panes |

As in Neovim, the `ctrl+w` keys also work with ctrl held on the second key
(`ctrl+w ctrl+v`).

A zoomed pane shows `[Z]` on its tab, or `ZOOM` in the bottom-right corner
with no bar. A tab has two zooms, as in Rex: a tiled pane zooms behind the floating
panes, and a floating pane zooms in front of everything.

A closed pane is hidden, not ended, as Neovim hides a buffer when its window closes: its program
keeps running, and the bar says how many are hidden (with the mark of an agent there that needs
you). `:ls` lists them, `:b NAME` shows one in this pane's place (which is hidden in turn), `:b #`
the one before, `:bn` and `:bp` the next and previous, `:sb NAME` shows one in a split, and
`:bd [NAME]` ends one. Their full names are `:panes`, `:pane`, `:panenext`, `:paneprevious`,
`:panerestore` and `:panedelete`. `:tabclose`, `:tabonly` and `:floatclose` hide their panes too;
`:undo` puts back what was hidden last, a tab with its layout. The session's last visible pane ends
when closed, and a hidden one takes its place. `rextty.opt.pane_hidden = false`: closing ends panes.

Only a floating pane can be minimized (`:floatminimize`; Rex's `pane.minimize_floating`).
Its program keeps running, and the tab shows `[min N]` (with no bar, the corner says
`N minimized`). `:floatminimize` with no float focused brings them all back,
`:floatminimize all` minimizes every float of the tab (`pane.minimize_all_floating`), and
`:floats` lists them: enter brings one back and focuses it, ctrl-x minimizes it. A tab
keeps one pane visible, so its last visible panes can't be minimized. `:floatmove DIR` and
`:floatresize DIR` move a float and its right or bottom edge, `:floatraise` and `:floatlower`
put it in front of the others or behind them, and `:floatclose` closes it.

`ctrl+\ ctrl+v` sends the next key to the pane as it is (`:panesend` with no text), as Vim's
`ctrl+v`: a rextty inside this one gets `ctrl+\` (then `ctrl+n`: its NORMAL mode).

`zz`, `zt` and `zb` scroll within the scrollback; a terminal can't scroll past its last
line, so near the bottom they move the view only as far as the text goes.

A yank goes to the clipboard. In the window it also goes to the primary selection; in a
terminal it uses OSC 52, so Ghostty puts it on the clipboard.

## Keys

In NORMAL mode the leader is space. It holds what Neovim has no key for; panes, splits and
tabs use Neovim's keys (above). Keys are written in Rex's spelling: `shift+5` is `%`.

| after the leader | command | |
|---|---|---|
| `space` | `:commands` | every command, with its keys: yours too |
| `?` | `:help` | the help |
| `1`–`9` | `:tabnext N` | |
| `u` | `:undo` | bring back the last closed pane, tab or session, programs and all |
| `<` / `>` | `:historyback` / `:historyforward` | where you were, even in another session |
| `r` | `:reload` | rextty's and Rex's config |
| **`f`** | **find** | |
| `ff` | `:sessions` | enter switches (or creates), ctrl-x closes, ctrl-r renames |
| `fk` | `:keys` | the keys in force and the file that set each one |
| `fa` | `:activity` | panes that need you, are working, or finished |
| `fr` | `:resumes` | what Program Resume will bring back after a restart |
| **`s`** | **session** | |
| `sn` / `sr` | `:sessionnew` / `:sessionrename` | |
| `s]` / `s[` | `:sessionnext` / `:sessionprevious` | |
| `ss` / `fs` | `:sessionsave` / `:sessionrestore` | save the session; restore a saved one |
| **`t`** | **tab** | |
| `tn` | `:tabnew` | a new tab, after this one |
| `tr` | `:tabrename` | |
| `ts` | `:tabtosession` | move the tab to another session |
| `ps` | `:panetosession` | move the pane to another session |
| **`p`** | **pane** | |
| `pf` / `po` | `:floatnew` / `:panefloat` | a floating shell / float or unfloat this pane |
| `pt` | `:panetotab` | move the pane to another tab |

Your own groups get a name in the clue box with `rextty.keymap.group("n", "<leader>g", "git")`.

In both modes, `alt+h/j/k/l` move between panes, `alt+shift+h/j/k/l` resize and
`ctrl+alt+h` / `ctrl+alt+l` switch tabs. In TERMINAL mode these keys don't reach the
program (zsh's `alt+h`, for one). In a vim or Neovim pane, `alt+h/j/k/l` go to Neovim in
either mode, so one key moves through Neovim's windows and rextty's panes alike. Neovim needs to hand
back at its edge; in its config:

```lua
for dir, name in pairs({ h = "left", j = "down", k = "up", l = "right" }) do
  vim.keymap.set({ "n", "t" }, "<M-" .. dir .. ">", function()
    local win = vim.fn.winnr()
    vim.cmd("wincmd " .. dir)
    if vim.fn.winnr() == win and vim.env.TERM_PROGRAM == "rex" then
      io.stderr:write("\27]7701;F=" .. name .. "\a") -- (to rextty, which takes it as its answer to the key)
    end
  end)
end
```

When a pane in a session you aren't looking at finishes, errors or waits for you, a note
appears at the bottom. The terminal title shows `● N` and you get a desktop
notification (`rextty.opt.notify_desktop = false`: only rextty's own notes and marks).
A program's progress (OSC 9;4) fills its tab from the left and a `42%` in the title, and a long command
can notify when it ends (`notify_command_seconds`). Pasting lines into a program that would run
them one by one asks first (`paste_protection`).

The mouse works too:

- Click a pane to focus it.
- Drag a border to resize.
- Scroll back with the wheel. Programs that use the mouse get it themselves.
- Hold shift to select text with Ghostty.

## Rex's keymap

rextty sends Rex its defaults. Rex layers them, bottom to top:

1. rextty's defaults
2. `~/.config/rex/init.lua`
3. rextty's `init.lua`

So you can bind keys in either file:

```lua
-- ~/.config/rex/init.lua: shared with every Rex client
rex.bind("normal/space>g", "pane.split", { direction = "down" })
rex.action{ name = "dev", title = "Dev Layout", run = function(ctx, args)
  rex.client.queue("pane.split", { direction = "right" })
  rex.client.queue("pane.zoom")
end }
rex.bind("normal/space>e", "dev")
rex.mode("resize", { exclusive = true })                 -- modes work too
rex.bind("normal/space>m", "client.mode.enter", { name = "resize" })
rex.bind("resize/h", "pane.resize", { direction = "left" })
rex.bind("normal/space>h", "rextty.cmd", { command = "help" })   -- any rextty command
```

Rex's init.lua names actions: Rex's (`pane.split`, `client.tab.new`, `session.save`, the same in
every Rex client; rextty performs each by running one of its commands), yours (`rex.action`) and
the terminals' methods. rextty's own init.lua, and everything else in rextty, uses its commands; an
action is reached with `:action NAME` or `rextty.action.run`.

An action that asks with `rex.ui.input` or `rex.ui.pick` gets rextty's prompt or minibuffer.
Another program can drive rextty with `rex -C rextty do pane.zoom`. By default only actions
that change the view are taken this way (moving between sessions, tabs and panes, zoom, opening a
link): `rextty.opt.remote_control = "all"` takes any of Rex's actions rextty performs (never a
command line or Lua, which stay rextty's own), `false` none. A link never opens a program: an executable or a
`.desktop` file is refused.

**nvim:** with `TERM_PROGRAM=rex`, nvim hands off at its edge by writing `ESC ] 7701 ; F=left BEL` to its
terminal (the snippet under the keys above): no program to start, and it works over ssh. rextty takes it only
from the focused pane, once, within a second of `alt+h/j/k/l` going to it.
`rex --autostart=false -C rextty do pane.focus direction=left` does the same from a script, more slowly.

**Program Resume:** to bring nvim back after a restart, add this to Rex's `init.lua`:

```lua
rex.set("resume.trust.nvim", { command = { "nvim" }, detect = true })
```

`<leader>fr` (`:resumes`) lists what Rex would start again in this pane after a restart:
▶ "comes back", or why it won't (no rule, a flag the rule doesn't list…). When there is
nothing, a message says so and shows the rule to add.

**Agents and links.** A program's copy (OSC 52: an editor's yank, Claude Code's `/copy`) goes
to your clipboard when it comes from the focused pane; a pane out of sight can't overwrite
it. Rex sets `BROWSER=rex-open` in its terminals, so a link a program opens (a pull request,
a sign-in page) opens in your browser through rextty, from the `rex` command on this machine
only, at most 5 in 30 seconds. `:open URL` opens one yourself, `gx` in NORMAL mode opens the
link under the cursor, and in the window ctrl+click opens a link (the pointer becomes a hand
while ctrl is held). In the window, files dropped on a pane are typed into it as paths, and
an image pasted with ctrl+shift+v (a screenshot) is kept in `~/.cache/rextty/pasted` and its
path typed: how a screenshot reaches Claude Code.

There is nothing to set up in the agents. Claude Code reports what it does (OSC 7501); one that reports
nothing and that rextty knows by name (opencode, Codex, Gemini CLI, Copilot, Aider and more) is watched
from outside: a screen that keeps moving by itself is work, one that stops is done, or waits for you if
it shows a prompt rextty recognises. `rextty.opt.activity_agents = "myagent"` adds a program rextty doesn't know.

When an agent waits, its mark and `:activity` say why: "needs permission", "has a question"
or "needs a sign-in" (OSC 7501's kind). What agents do shows where they are: `✻` works (it
turns while it does), `?` waits for you, `✓` is done and `✗` failed until you are on its pane in TERMINAL mode (in NORMAL mode, even on that
pane, the mark stays: you may be scrolled back, reading).
A tab carries its most urgent agent's mark (`2 docs ?`), and a pane out of the focus that waits
or finished has its outline in that colour. Another session shows only when an agent there needs
you, as a tinted badge after the session's name (`default  work ?`, a click goes there);
`:sessions` lists each session's agents, working ones too. `]a` and `[a` go to the next and
previous agent that needs you in every session, the waiting ones first, and `<C-o>` comes back: you can stay
in NORMAL mode and still see, and answer, what needs you (`rextty.opt.activity_marks = false`
leaves only the tab's ●). A session is what a running Neovim is:
its panes, as buffers, and its tabs are its own. `:ls` (`:panes`) lists its panes: number, marks
(`%` focused, `#` the one before, `a` in a tab, `h` hidden, `R` running, `F` finished, `>` at its
prompt), name, program, tab and state: type `claude` or `blocked` and enter goes there. `:b 3` and
`:b tests` (`:panerename tests`) go to one; in Lua and in a script a pane has the same name, or its
Rex id. `:sessions` goes to another session, and `:tabtosession` and `:panetosession` move a tab or
a pane there, still running. `:ports` lists the ports
the tab's programs listen on; enter opens `http://localhost:PORT`. `:panerename NAME` names
a pane (empty gives back its own name): the name shows on its float, its tab and the lists.
`:tabmute` keeps a tab quiet (no bells, marks or notifications; again unmutes), and
`:tabunread` marks it with `•` until you come back to it.

**Saved sessions:** Rex keeps your live sessions by itself. To keep one for later, even
after you close it or reboot, save it: `:sessionsave NAME` (or `<leader>ss`, which uses the
session's name). `:sessionrestore` (`<leader>fs`) lists what you saved and brings one back, or
run `rextty sessionrestore NAME` from a shell; `rextty sessionrestore` lists them. A save holds the session's tabs,
splits and floats, each pane's directory and scrollback, and its programs. These start
again by themselves:

- Claude Code on the conversation it had open (`claude --resume …`);
- Neovim from the session rextty has it write (its files, windows and tabs; save your
  changes first: `:sessionsave` warns when there are unsaved ones);
- what Rex's Program Resume knows how to resume.

Any other program (a server, `make`, `htop`, R in a Neovim terminal…) comes back typed at
the prompt, waiting for your Enter: a command saved mid-run (`make deploy`, `rm -rf build`)
never runs again by surprise. The save message marks these as "typed".

Each save is a directory in `~/.local/share/rextty/sessions` (readable only by you: commands
can hold secrets). `:sessionsave` with an existing name replaces it; `:sessiondelete NAME` (or
`ctrl-x` in the list) deletes one. Restoring a session that's open makes a second copy.

## Themes

A theme is a table of colours: `foreground` and `background`, and if it likes `cursor`,
`cursor_text`, `selection_background`, `selection_foreground` and `palette` (the 256 colours
programs ask for by number: `palette = { [0] = "#1d1f21", "#cc6666", ... }`; the ones left out
are the usual ones). `rextty.opt.theme` names the theme to use, one for both or one for a dark
desktop and one for a light one:

```lua
rextty.opt.theme = "catppuccin_mocha"
rextty.opt.theme = { dark = "catppuccin_mocha", light = "catppuccin_latte" }
rextty.opt.theme = false   -- none: in a terminal, the terminal's own colours
```

rextty switches between the two at once when the desktop does (the window) or the terminal it
runs in does (rextty, which asks it). `:themes` lists them all and shows each as you move to it;
enter keeps it, escape goes back. `:theme NAME` changes it at once. Either is for now: to keep it,
set `rextty.opt.theme` in init.lua.

Themes come from three places, the first that has the name:
- `rextty.theme.set("mine", { foreground = "#c0caf5", background = "#1a1b26", ... })` in init.lua;
- a file `~/.config/rextty/themes/NAME.lua` that returns such a table;
- the ones rextty ships with: `catppuccin_latte`, `catppuccin_mocha`, `dracula`, `gruvbox_dark`,
  `gruvbox_light`, `kanagawa_lotus`, `kanagawa_wave`, `nord`, `nord_light`, `nvim_dark`,
  `nvim_light`, `one_half_dark`, `one_half_light`, `rose_pine`, `rose_pine_dawn`,
  `solarized_dark`, `solarized_light`, `tokyonight_day`, `tokyonight_night` (from
  iTerm2-Color-Schemes, MIT, and Neovim's own).

rextty's own colours (the bar, borders, the minibuffer) are made from the theme's. With no
theme, the window uses `nvim_dark` and `nvim_light`.

### Changing a theme's colours

As in Neovim, where `:colorscheme` sets the colours and `nvim_set_hl` changes one of them,
`rextty.opt.theme` shows a theme at once (in init.lua too) and `rextty.color.set` changes one
colour of what is shown:

```lua
rextty.opt.theme = "nord"
rextty.color.set("background", "#000000")     -- the theme's colours by name...
rextty.color.set(1, "#ff5555")                -- ...the palette's by number...
rextty.color.set("border_active", "#ff8800")  -- ...and rextty's own the same way
```

The names are the theme's (`foreground`, `background`, `cursor`, `cursor_text`,
`selection_background`, `selection_foreground`, and 0 to 255 for the palette) and rextty's own
(`bar_bg`, `bar_fg`, `tab_bg`, `tab_fg`, `session`, `border`, `border_active`, `message`, `warn`, `error`,
`select`, `match`, `search`, `search_current`, `mode_text`, `mode_terminal`, `mode_visual`;
these also take a palette number or `"default"`). `rextty.color.get(name)` reads one and
`rextty.color.list()` gives them all.

A colour set this way lasts until the next theme is shown: `:theme`, `:themes`, or the switch
between light and dark. To change a colour of every theme, set it in a `theme_changed` autocmd,
as you would in Neovim's `ColorScheme`. It runs after each theme is shown, previews in
`:themes` included, and gets the theme's name (`args.theme`):

```lua
rextty.autocmd.set("theme_changed", function(args)
  rextty.color.set("border_active", "#ff8800")
  if args.theme == "nord" then rextty.color.set("background", "#000000") end
end)
```

Or make a theme of your own from another one: `rextty.theme.get(name)` gives its colours.

```lua
local t = rextty.theme.get("nord")
t.background, t.palette[1] = "#000000", "#ff5555"
rextty.theme.set("my_nord", t)
rextty.opt.theme = "my_nord"
```

## Commands

One vocabulary runs through the commands, Lua and the options: the objects
`session`, `tab`, `pane`, `float`, `font`, `theme`, `server`, `mode`, and verbs such as `new`, `close`,
`only`, `next`, `previous`, `rename`, `move`, `split`, `focus`, `resize`, `swap`, `zoom`,
`save`, `restore`. A command is its object and its verb fused, as in Neovim (`:tabnew`,
`:tabclose`); a command that lists things to choose from is the plural (`:keys`).
`:commands` (leader space) lists them all, with their keys and arguments.
A command runs from any beginning of its name no other has (`:tabc`, `:floatc`), and the ones
Neovim has take Neovim's short forms (`:tabn`, `:se`, `:h`, `:u`); an ambiguous one (`:tab`) runs nothing.

| | |
|---|---|
| rextty | `:detach`, `:server [SERVER]`, `:serverstop[!]`, `:redraw`, `:reload`, `:lua CODE`, `:echo [TEXT]`, `:open URL`, `:help [TOPIC]`, `:tutor [LESSON]`, `:action NAME ARGS`, `:undo`, `:historyback`, `:historyforward`, `:mode normal\|terminal`, `:normal [KEYS]`, `:search [backward\|next\|previous]` |
| lists | `:keys`, `:commands`, `:sessions`, `:servers`, `:clients`, `:normalcommands`, `:activity`, `:resumes`, `:themes`, `:floats`, `:panes`, `:ports` |
| sessions | `:session NAME`, `:sessionnew`, `:sessionnext`, `:sessionprevious`, `:sessionrename`, `:sessionclose[!]`, `:sessionsave`, `:sessionrestore`, `:sessiondelete[!]` |
| tabs | `:tabs`, `:tabnew`, `:tabnext [N\|+N\|-N\|$\|#]`, `:tabprevious [N]`, `:tabfirst`, `:tablast`, `:tabrename`, `:tabmove [N\|+N\|-N\|$]`, `:tabtosession [next\|previous\|NAME]`, `:tabclose [N]`, `:tabonly [N]`, `:tabmute`, `:tabunread`; a count before the name as in Neovim (`:3tabnext`, `:0tabnew`) |
| panes | `:panesplit [right\|left\|down\|up\|auto] [PROGRAM]`, `:panefocus DIR\|next\|previous`, `:panenavigate DIR`, `:paneresize DIR [N]`, `:paneswap DIR`, `:panetotab`, `:panetosession [next\|previous\|NAME]`, `:panezoom`, `:panerename [NAME]`, `:panebalance`, `:panefloat`, `:pane N\|NAME`, `:panesend [TEXT]` (`make<CR>`, `<C-c>`, `<leader>`; none: the next key as it is), `:panescroll N\|pageup\|pagedown\|top\|bottom\|prompt next\|prompt previous`, `:paneclear [PANE]`, `:panereset [PANE]`, `:paneclose`, `:paneonly`, `:panedelete[!] [PANE]`, `:panerestore [DIR] [PANE]`, `:panenext`, `:paneprevious` |
| floats | `:floatnew [PROGRAM]`, `:floatmove DIR [N]`, `:floatresize DIR [N]`, `:floatraise`, `:floatlower`, `:floatclose`, `:floatminimize [all]`, `:floats` |
| the theme | `:theme [NAME]` (none: which is shown) |
| the font | `:fontincrease`, `:fontdecrease`, `:fontreset` (the window) |

`DIR` is `left`, `down`, `up` or `right`. A `!` after a command skips its question, and means
nothing else. `:` runs commands only, as Neovim's runs Ex commands: Lua runs with `:lua`, and
one of Rex's actions (Rex's keymap above) with `:action dev`.

## Configuration

`~/.config/rextty/init.lua`. Every setting is optional; [examples/init.lua](examples/init.lua)
lists them with the defaults. The API is Neovim's shape: `rextty.opt`, `rextty.keymap`,
`rextty.cmd`, `rextty.notify`, `rextty.ui`. `:set` changes an option for now, as Neovim's
(`:set bar?`, `:set bar=top`, `:set nomouse`; alone, it lists them).

```lua
local r = rextty
r.opt.leader = ","                 -- NORMAL mode's leader (default: space)
r.opt.start_mode = "terminal"      -- (default: "normal")
r.opt.clue_delay_ms = 1000         -- before the clue box shows; false: never (default: 500)
r.opt.pane_hidden = true            -- closing a pane hides it, still running; false: it ends
r.opt.pane_dim_unfocused = 0.25    -- fade the panes without the focus, text and background; 0: off (default: 0.18)
r.opt.minimum_contrast = 4.5       -- text too faint for its background made readable (default: 1, as the program set it)
r.opt.notify_command_seconds = 30  -- notify when a command that ran 30 s ends out of sight (default: false)
r.opt.bar = "bottom"               -- or "top"; false: no bar (the default)
r.opt.activity_marks = false       -- no agents' marks on tabs, sessions and outlines (default: shown)
r.opt.activity_agents = "myagent"  -- more programs to watch as agents (default "")
r.opt.shell = "/usr/bin/fish"      -- for new shells (default: your login shell)
r.opt.scroll_enters_normal = false -- the wheel just scrolls (default: it goes to NORMAL mode)
r.opt.yank_highlight_ms = false    -- a yank's text not lit (default: lit for 150 ms, as vim.hl.on_yank)
r.opt.shell_integration = false    -- bash without rextty's prompt marks (default: with them)
r.opt.theme = { dark = "tokyonight_night", light = "tokyonight_day" } -- or one name for both
r.opt.font_family = "Iosevka Term"  -- the window (default: "JetBrainsMono Nerd Font", 13)

-- modes: "n" NORMAL, "t" TERMINAL, "" every mode, "v" selecting, "o" after y, or a list.
-- Keys in Neovim notation. The right side, as Neovim's: a command line, a text command
-- (:normalcommands), or a function.
r.keymap.set("n", "<leader>aa", ":panesplit down", { desc = "split down" })
r.keymap.set("", "<M-n>", function() r.cmd.panefocus("left") end)
r.keymap.set("t", "<C-[>", ":mode normal")                    -- another way back (kitty protocol)
r.keymap.set("n", "Q", "next-word")
r.keymap.group("n", "<leader>a", "apps")                    -- the clue box shows +apps
r.keymap.del("n", "<leader>po")

-- a pane's own keys, as Neovim's ftplugins: ~/.config/rextty/paneplugin/<panetype>.lua runs when
-- the focused pane's panetype (help, tutor, or its program: nvim, lazygit...) changes, e.g. lazygit.lua:
--   r.keymap.set("n", "q", ":paneclose", { pane = true })

-- commands and events of your own; every registry has set, del and list
r.command.set("work", function(c) r.cmd.session("work") end, { desc = "go to work" }) -- c: name, args, fargs, bang
r.autocmd.set("session_changed", function() r.notify(r.session.current().name) end)

-- run any command: r.cmd("tabnew logs"), or r.cmd.tabnew("logs")
```

| Lua | |
|---|---|
| `rextty.cmd(line)`, `rextty.cmd.NAME(...)` | run a command |
| `rextty.feedkeys(keys)` | keys as if typed (`"<leader>ff"`), as `nvim_feedkeys`; `:normal KEYS` runs them in NORMAL mode |
| `rextty.keymap.set/del/list/group` | key bindings |
| `rextty.command.set/del/list` | your own commands |
| `rextty.autocmd.set/del/list` | events: `attached`, `session_changed`, `tab_changed`, `pane_changed`, `panetype`, `theme_changed`, `mode_changed`, `pane_opened`, `pane_closed`, `pane_hidden`, `pane_shown`, `command_finished`, `pane_exited`, `bell`, `client_attached`, `client_detached`; the callback gets a table (`args.pane`, `args.exit_code`...) |
| `rextty.action.run(name, args)`, `rextty.action.list()` | Rex's actions (`:action`) |
| `rextty.server.list/current` | this machine's Rex server and those of `rex hosts`; the one attached to |
| `rextty.client.list({session})` | the server's clients (other rextty, `rex`, apps, phones), as `:clients` |
| `rextty.session.list/current`, `rextty.tab.list`, `rextty.pane.list/get/current` | what is open: the session's tabs and panes (`{ session = "work" }`: another's; `{ tab = 0 }`: this tab's) |
| `rextty.pane.send(text, { pane, keys, submit })`, `rextty.pane.text(pane, { scrollback, lines })` | type into a pane (`"make<CR>"`), read its lines: any pane, in any session |
| `rextty.timer.set/del/list`, `rextty.system(argv, opts, on_exit)` | timers, and programs run without waiting for them (as `vim.system`) |
| `rextty.notify(msg, level)`, `rextty.ui.select`, `rextty.ui.input` | messages and questions |
| `rextty.theme.set/del/list/get` | themes of your own, and any theme's colours |
| `rextty.color.set/get/list` | one colour of what is shown |
| `rextty.opt.NAME` | options (a wrong value is an error that says what is allowed); `:set` the same from the command line |

## Build

You need Zig 0.17 and curl: the first `make` downloads the pinned libghostty-vt release
(checked against its SHA-256) and builds it into `vendor/libghostty-vt`. LuaJIT comes with
the source. To use a libghostty-vt you installed already, `make VT=$HOME/.local`.

```
make            # build/rextty (needs gtk4, epoxy, freetype2, harfbuzz, fontconfig)
make debug      # build/rextty-debug: AddressSanitizer + UBSan
make test       # unit tests
make install    # ~/.local/bin/rextty
```

The program is one translation unit, so a build is one compiler call. How the code is
written and organised is in [CLAUDE.md](CLAUDE.md).

Set `REXTTY_LOG=/path/to/file` to write a log. Set `REX_SOCKET` to use another Rex server on this machine, `REX_SERVER` (or `-S`) for one anywhere.
