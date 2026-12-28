# rextty

A client for the [Rex](https://www.superlogical.com/rex) server. `rextty` opens a window of its
own; `rextty --tui` runs inside your terminal instead and looks like a plain terminal: no bar
and no frames, so every cell belongs to your windows. Where there is no display (over ssh), it
always runs in the terminal.

Your shells live in the Rex server, so they keep running when you close the terminal. Rex
saves your sessions and brings them back after a restart, including the programs Rex knows
how to resume. rextty draws them with Ghostty's own terminal engine (libghostty-vt). In a
terminal, it writes only the cells that changed, and the focused program talks to your terminal
directly (kitty keyboard protocol, bracketed paste, mouse), so it feels like plain Ghostty.

rextty is a Rex client, not a tmux clone. Keys, actions and modes come from Rex's own
keymap, so a binding in `~/.config/rex/init.lua` works here as it does in the other Rex apps.
rextty also uses what Rex offers beyond tmux:

- closes you can undo
- going back and forward through where you've been, across sessions
- floating windows
- program status (OSC 7501) and notifications from every session, with why an agent waits
  (permission, a question, a sign-in)
- Program Resume
- questions from your own Rex actions
- what a program copies (OSC 52) reaches your clipboard, and `rex open` opens links in your browser
- the ports your programs listen on (`:ports`)
- `rex do -C rextty …`, with what other clients may do in `rextty.opt.remote_control`
- Rex servers on other machines: `rextty -S {host}` over HTTPS (Tailscale), plain HTTP on a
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
every command, option, key and Lua function). `:help` opens it in a floating window, read in
normal mode: enter (or ctrl+]) follows a link, ctrl+o goes back, `q` closes it. `:help {topic}`
goes to a topic (`:help :tabnew`, `:help 'leader'`, `:help rextty.keymap.set()`, `:help gx`), with
tab to complete; `K` on a word in any window looks it up, and `g?` opens the contents.
`rextty help {topic}` reads the same pages from a shell. The pages are in [doc/](doc/).

`:tutor` teaches rextty by doing, as Neovim's `:Tutor`: nine short lessons (modes, reading, windows,
floats, tabs, the command line, sessions, help, your config) in a session of their own, beside a
shell to practise in. Each exercise shows ✗ until rextty sees it done, then ✓.

## The app window

`rextty` opens a window of its own, so no terminal runs underneath. It is the same client as
`rextty --tui` (sessions, tabs, splits, floats, undo, the keymap, `init.lua`), drawn by the app window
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
- **Mouse:** click a tab to switch to it, click a window to focus it, drag a border to resize.
  Drag to select, double-click for a word, triple-click for a line (ctrl+triple
  for a command's output), alt+drag for a block. Selecting copies to the primary selection;
  middle-click pastes it. Programs that read the mouse get it; hold shift to select anyway.
  Right-click for a menu (copy, paste, open a link, split, close). A link under the pointer
  or normal mode's cursor is underlined (a URL in the text while ctrl is held), and where a
  program's link goes shows in a box at it (`K` on a link in normal mode shows it too). Click in the line at a shell's prompt to move the cursor there.
- **Clipboard:** ctrl+shift+c copies, ctrl+shift+v pastes (bracketed when the program asks).
- **Scrolling:** the wheel scrolls back through history; typing returns to the bottom. A
  scrollbar shows while a window is scrolled back.

Set `REXTTY_STATS=1` with `REXTTY_LOG` to log how long frames take.

## The minibuffer

Everything you type or answer opens at the bottom of the screen, as in Emacs or Neovim's
command line: choosing a session, `:commands`, `:keys`, the `:` command line,
names, y/n questions, normal mode's searches and questions from your Rex actions. It takes only
the lines it needs, and fzf isn't needed. Messages appear in a small floating box in the top-right
corner (red for errors), and go away on their own: after 3 seconds, 6 for an error.

- **Choosing from a list:** type to filter. Matching is fuzzy, space-separated words must all
  match, and a capital letter makes it case-sensitive. Enter picks; esc or ctrl-g cancels;
  up/down and ctrl-n/p move (tab too, where lines can't be marked), alt-g and alt-G go to the top and the bottom. F1 shows every
  key that works in the list, its own first (`ctrl-v` to split in `:ls`), as fzf-lua does.
- **Several at once:** in `:sessions`, `:sessionrestore`, `:ls`, `:tabs`, `:floats`, `:marks` and
  `:messages`, tab marks a line and goes down, shift-tab marks and goes up, alt-a marks all that match.
  Then ctrl-x closes, ends or deletes the marked ones, and the list stays open; enter restores
  several saved sessions.
- **The `:` command line:** tab shows the choices for the word at the cursor, with their
  descriptions (none chosen yet); then tab/shift-tab or ctrl-n/ctrl-p put one in and move
  through them, like Neovim's wildmenu. Typing narrows them to those that still match;
  a space, or moving to another word, closes them. The first word lists the commands; after
  `:action`, every action's name, Rex's block methods (`com.superlogical.terminal.format`…)
  too. After a command,
  tab completes its argument: directions, session names,
  saved sessions, tab numbers. After `:lua`, it completes Lua's own names from
  the running Lua: `:lua rextty.buffer.` tab lists what `rextty.buffer` holds, `rextty.opt.` the
  options.
  Up/down (and ctrl-p/ctrl-n while no choices are shown) go through earlier commands; with something typed, only those that start with it
  (`:lua` then up: your earlier `:lua` lines). The history is kept between runs, in
  `~/.local/state/rextty/history`.
- **Editing:** ctrl-u, ctrl-w, ctrl-a/e, ctrl-b/f and the arrows work everywhere.
  Backspace on an empty line closes it.

## Images and resizing

Programs can show images with the Kitty graphics protocol: Neovim's built-in
`vim.ui.img`, `kitten icat`, `chafa -f kitty`, image previews. The app window draws them
itself. In a terminal, rextty sends them on to the terminal it runs in, so that one
needs the protocol too (Ghostty and kitty have it). Either way they're cut to their window
and stay out of the minibuffer. A buffer keeps up to 320 MB of images (their pixels,
uncompressed), as Ghostty does; past that the oldest go.

A window can be squeezed down to one column, but its terminal never gets narrower
than 12 columns (the window shows the left part), as with a narrow Ghostty window.
While a border moves, the programs get each new size at once, so text reflows as you
drag. When two rextty windows show the same session, the one you used last sets the
windows' sizes.

Bash doesn't mark its prompt, so resizing a window makes it redraw the prompt over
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
Rex's terminals):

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
it isn't part of it), for normal mode's editing of the command.

## Modes

rextty is modal, like Neovim, and starts in normal mode:

- **Normal mode**: keys move through the focused buffer's text and run rextty's keys. Space is
  the leader. Nothing you type reaches the program. `NORMAL` and your position show in
  the bar (or in the bottom-right corner with no bar).
- **Terminal mode**: `i` (or `a`, `I`, `A`). Every key goes to the program (your shell,
  Neovim and its own modes) except `ctrl+\ ctrl+n`, which goes back to normal mode, and the keys
  mapped for every mode (`ctrl+alt+h/l`, `alt+shift+h/j/k/l`, your keys of mode `""`).

For one normal command from terminal mode, `alt+space` (Vim's `ctrl+o` in insert mode): the bar
says `(NORMAL)`, you can move about first, and the first command (a yank, `gt`, `ctrl+w l`,
`<leader>ff`, a `:` line) takes you back to terminal mode. `alt+space k k yy` copies the line two
up without leaving the program; `esc` or `alt+space` again goes back with nothing done.

`ctrl+\ ctrl+n` is Neovim's own way out of its terminal mode, and works in any terminal.
As in Neovim, `ctrl+\` followed by any other key sends both to the program, so `ctrl+\`
still reaches it. Inside Neovim the key leaves Neovim's own mode first, as Neovim expects:
from its terminal, insert or visual mode, it goes to Neovim's normal mode; pressed again
(Neovim already in normal mode), it goes to rextty's normal mode. rextty asks Neovim its mode
through Neovim's socket, so this needs no setup. To use another key, map it in mode `t`
(see below): `ctrl+[`, say, which needs a terminal with the kitty keyboard protocol, such as
Ghostty, to tell it from `esc`.

The bar reads `MODE session  1 tab  2 tab …` from the left, and at the right the keys of a
sequence you're typing (`<Space>`, `2y`) and, in normal mode, your line (`12/340`). The mode is a
pill in its colour and the tab you're on another; a tab's marks follow its name: `󰊓` a zoomed
window, `󰈉 2` minimized floating windows, `󰂛` muted, `●` something needs you. The pills' round ends
and the marks are Nerd Font symbols: Ghostty has them built in, and the app window's default font
(JetBrainsMono Nerd Font) has them; another font may show boxes. With no bar, the bottom-right
corner shows the same marks for the tab you're on. The mode's name has a fixed width, so the
tabs don't move when the mode changes. The whole bar, tabs
included, takes a tint in terminal mode (teal) and in visual mode (purple), so you see at a glance
where keys go: the tab you're on keeps a block in its own shade of the tint, and the text is
kept readable on it. Normal mode keeps the plain bar, with the mode a quiet grey pill and the
tab you're on a little lifted from it. `rextty.opt.bar_right` adds text of your own at the right end. The colours are `mode_text` (the name) and `mode_terminal`,
`mode_visual` (the tints), set with `rextty.color.set` (see [Themes](#themes)).

In normal mode the block cursor starts on the program's cursor, and the window holds still:
output that keeps coming (Claude writing an answer, a build) doesn't scroll the text or the
cursor away while you read or select. Terminal mode shows what came meanwhile. Scrolling
back with the wheel in terminal mode goes to normal mode, and back to terminal mode at the bottom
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
| `/ ?`, `n N`, `* #` | search forward or back (incremental, every match highlighted; a capital typed makes the case count) |
| `zz zt zb` | the cursor's line in the middle, top or bottom |
| `m{a-z}`, `m{A-Z}`, `'{mark}` `` `{mark} `` | set a mark of the buffer, or a global one (any buffer, any session), both kept for the next start; go to its line or its place (`''` back where the last jump came from; `:marks`, `:markdelete`) |
| `ctrl+o`, `ctrl+i` (`tab`) | back and forward along the jump list (`gg G`, searches, marks, and going to another window, tab or session, as Neovim's); `:jumps` |
| `v V ctrl+v`, `o` | select characters, lines or a block; jump to the other end |
| `iw aw iW aW ip ap io ao i" a" i' i( a( i[ i{ i< …` | text objects, after `v` or `y` |
| `y` | yank the selection, or `y` + a motion or object (`yw`, `y$`, `yi(`, `2yy`) |
| `yio`, `yao` | yank the output of a command run at the shell (at the prompt: the last one's); with the command |
| `yy Y` | yank lines |
| `gv` | select what was selected last again |
| `d c`, `dd cc`, `x X s S C D r ~`, `g~ gu gU`, `p P`, `u ctrl+r`, `.` | change the command typed at the shell's prompt, as text in Neovim (`ciw`, `dt)`, `xp`); `cc` on a command run before puts it at the prompt again; deletes don't touch the clipboard |
| `i a`, `I A` | terminal mode: on the command, before or after the cursor; at its start or end (from anywhere) |
| `esc` | leave the selection |
| `ctrl+l` | redraw, and clear the search's highlights (`n` shows them again, also after a restart), the mouse's selection and the window's `✓` or `✗` |
| `:` | the command line |
| `K`, `gx` | the help for the word under the cursor; open the link under it, or the file (a PDF, a `.docx`) in the desktop's app for it |
| `gf`, `ctrl+w f` | open the file under the cursor (`src/main.c:42:7`) in your editor, here or in a split; `:q` brings back what was here |
| `gt gT`, `ctrl+pagedown ctrl+pageup` | next and previous tab (round from the last to the first); `3gt` tab 3, `2gT` two back |
| `g tab` | the tab you were on before |
| `+ - =` | zoom in, out, back to 100% (the app window: its font, a point at a time; in a terminal the zoom is the terminal's own) |
| `ZD` | detach: leave, the session keeps running |
| `ZZ` | close the session and its programs (asks first) |
| `ZQ` | close every session and stop the Rex server: the next `rextty` starts clean (asks first; `rex server stop` keeps the sessions) |
| `ctrl+w h/j/k/l`, arrows, `w W` | focus a window; the next, the previous |
| `ctrl+w p` | the window you were in before |
| `ctrl+w H/J/K/L` | move the window to that edge of the tab, at its full height or width |
| `ctrl+w x` | swap the window with the next |
| `ctrl+w + - < >` | taller, shorter, narrower, wider; `10 ctrl+w >` ten columns |
| `ctrl+^` (`ctrl+6`), `ctrl+w ^` | the buffer before this one, here / in a split |
| `]b [b` | the next and previous buffer, here |
| `ctrl+w v / s` | split, on the same buffer: right / below |
| `ctrl+w n` | a new window on the right with a new shell (below: `rextty.keymap.set("n", "<C-w>n", ":new<CR>")`) |
| `ctrl+w t / b` | the first window (top left) / the last |
| `ctrl+w T` | move the window to a new tab |
| `ctrl+w gt / gT / g tab` | as `gt`, `gT`, `g tab` |
| `ctrl+w q` (`c`) `/ o` | close the window / the others (their buffers keep running) |
| `ctrl+w z / =` | zoom the window (again: back) / balance the windows |

As in Neovim, the `ctrl+w` keys also work with ctrl held on the second key
(`ctrl+w ctrl+v`).

A zoomed window shows `[Z]` on its tab, or `ZOOM` in the bottom-right corner
with no bar. A tab has two zooms, as in Rex: a tiled window zooms behind the floating
windows, and a floating window zooms in front of everything.

Windows and buffers are Neovim's. A buffer is a running shell or program; a window is a place that
shows one. `ctrl+w v` and `ctrl+w s` split the window on the same buffer, and no new shell starts.
Closing a window keeps its buffer running, hidden if no other window shows it (`:ls` lists it;
the bar shows the mark of an agent there that needs you). `rextty.opt.hidden = false` ends it instead.

| | |
|---|---|
| `:ls` (`<leader>fb`) | the buffers, the last one used chosen (enter at once goes back to it): enter shows one here, ctrl-v and ctrl-s in a split, ctrl-t in a new tab; ctrl-g goes to its window, ctrl-x ends it |
| `:b {name}`, `:b 3`, `:b #` | show a buffer in this window (`#`: the one before) |
| `:bn`, `:bp` | the next, the previous |
| `:sb {name}` | show one in a split |
| `:te [program]` | a new shell in this window; the buffer it showed goes to the back, and returns when a PROGRAM ends |
| `ctrl+w n` (`:vnew`; `:new` below) | a split and a new shell in one step |
| `:bd [name]` | end a buffer, and close its windows |
| `:undo` | put back what was hidden last, a tab with its layout |

A program has one size: a buffer in two windows has the larger one's, and the smaller window wraps its lines
at its own width, as Neovim does with a file (a full-screen program is cut around the cursor instead). Each window scrolls, searches and selects by itself. The session's last window
ends its buffer when closed, and a hidden one takes its place. Rex's other clients show a second window
as an empty terminal named `rextty-view`.

Only a floating window can be minimized (`:floatminimize`; Rex's `pane.minimize_floating`).
Its program keeps running, and the tab shows `[min N]` (with no bar, the corner says
`N minimized`). `:floatminimize` with no float focused brings them all back,
`:floatminimize all` minimizes every float of the tab (`pane.minimize_all_floating`), and
`:floats` lists them: enter brings one back and focuses it, ctrl-x minimizes it. A tab
keeps one window visible, so its last visible windows can't be minimized. `:floatmove {dir}` and
`:floatresize {dir}` move a float and its right or bottom edge, `:floatraise` and `:floatlower`
put it in front of the others or behind them, and `:floatclose` closes it.

`ctrl+\ ctrl+v` sends the next key to the program as it is (`:buffersend` with no text), as Vim's
`ctrl+v`: a rextty inside this one gets `ctrl+\` (then `ctrl+n`: its normal mode).

`zz`, `zt` and `zb` scroll within the scrollback; a terminal can't scroll past its last
line, so near the bottom they move the view only as far as the text goes.
A search puts its match in the middle of the window (Neovim's `nzz`), and a jump to a place out of the view too.

A yank goes to the clipboard. In the app window it also goes to the primary selection; in a
terminal it uses OSC 52, so Ghostty puts it on the clipboard.

## Keys

In normal mode the leader is space. It holds what Neovim has no key for; windows, splits and
tabs use Neovim's keys (above). Keys are written in Rex's spelling: `shift+5` is `%`.

| after the leader | command | |
|---|---|---|
| `space` | `:commands` | every command, with its keys: yours too |
| `?` | `:help` | the help |
| `1`–`9` | `:tabnext N` | |
| `u` | `:undo` | bring back the last closed window, tab or session, programs and all |
| `<` / `>` | `:historyback` / `:historyforward` | where you were, even in another session |
| `r` | `:reload` | rextty's and Rex's config |
| **`f`** | **find** | |
| `ff` | `:sessions` | enter switches (or creates), ctrl-x closes, ctrl-r renames; the session before is chosen, so `ff` enter goes back to it |
| `fb` | `:buffers` | the session's buffers: enter shows one here |
| `fB` | `:allbuffers` | the buffers of every session: enter goes to one |
| `fk` | `:keys` | what every key does, its description and where it is from |
| `fa` | `:activity` | buffers that need you, are working, or finished |
| `fr` | `:resumes` | what Program Resume will bring back after a restart |
| **`s`** | **session** | |
| `sn` / `sr` | `:sessionnew` / `:sessionrename` | |
| `s]` / `s[` | `:sessionnext` / `:sessionprevious` | |
| `ss` / `fs` | `:sessionsave` / `:sessionrestore` | save the session; restore a saved one |
| **`t`** | **tab** | |
| `tn` | `:tabnew` | a new tab, after this one |
| `tr` | `:tabrename` | |
| `ts` | `:tabtosession` | move the tab to another session |
| **`w`** | **window** | (the rest are `ctrl+w`'s) |
| `wf` / `wo` | `:floatnew` / `:windowfloat` | a floating shell / float or unfloat this window |
| `wt` | `:windowtotab` | move the window to another tab |
| **`b`** | **buffer** | |
| `br` | `:bufferrename` | |
| `bs` | `:buffertosession` | move the buffer to another session |
| `bd` | `:bdelete` | end the buffer and its program |

Your own groups get a name in the clue box with `rextty.keymap.group("n", "<leader>g", "git")`.

In both modes, `alt+h/j/k/l` move between windows, `alt+shift+h/j/k/l` resize and
`ctrl+alt+h` / `ctrl+alt+l` switch tabs. In terminal mode these keys don't reach the
program (zsh's `alt+h`, for one). In a vim or Neovim buffer, `alt+h/j/k/l` go to Neovim in
either mode, so one key moves through Neovim's windows and rextty's windows alike. Neovim needs to hand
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

When a buffer in a session you aren't looking at finishes, errors or waits for you, a note
appears at the bottom. The terminal title shows `● N` and you get a desktop
notification (`rextty.opt.notify_desktop = false`: only rextty's own notes and marks).
A program's progress (OSC 9;4) fills its tab from the left and a `42%` in the title, and a long command
can notify when it ends (`notify_command_seconds`). Pasting lines into a program that would run
them one by one asks first (`paste_protection`).

The mouse works too:

- Click a window to focus it.
- Drag a border to resize.
- Scroll back with the wheel. Programs that use the mouse get it themselves.
- Hold shift to select text with Ghostty.

## Rex's keymap

Three layers, bottom to top (Rex resolves the first two; your mappings are keys, and stay in rextty):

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
action is reached with `:action {name}` or `rextty.action.run`.

An action that asks with `rex.ui.input` or `rex.ui.pick` gets rextty's prompt or minibuffer.
Another program can drive rextty with `rex -C rextty do pane.zoom`. By default only actions
that change the view are taken this way (moving between sessions, tabs and windows, zoom, opening a
link): `rextty.opt.remote_control = "all"` takes any of Rex's actions rextty performs (never a
command line or Lua, which stay rextty's own), `false` none. A link never opens a program: an executable or a
`.desktop` file is refused.

**nvim:** with `TERM_PROGRAM=rex`, nvim hands off at its edge by writing `ESC ] 7701 ; F=left BEL` to its
terminal (the snippet under the keys above): no program to start, and it works over ssh. rextty takes it only
from the focused window, once, within a second of `alt+h/j/k/l` going to it.
`rex --autostart=false -C rextty do pane.focus direction=left` does the same from a script, more slowly.

**Program Resume:** to bring nvim back after a restart, add this to Rex's `init.lua`:

```lua
rex.set("resume.trust.nvim", { command = { "nvim" }, detect = true })
```

`<leader>fr` (`:resumes`) lists what Rex would start again in this buffer after a restart:
▶ "comes back", or why it won't (no rule, a flag the rule doesn't list…). When there is
nothing, a message says so and shows the rule to add.

**Agents and links.** A program's copy (OSC 52: an editor's yank, Claude Code's `/copy`) goes
to your clipboard when it comes from the focused window; a buffer out of sight can't overwrite
it. Rex sets `BROWSER=rex-open` in its terminals, so a link a program opens (a pull request,
a sign-in page) opens in your browser through rextty, from the `rex` command on this machine
only, at most 5 in 30 seconds. `:open {url}` opens one yourself, `gx` in normal mode opens the
link or the file under the cursor, and in the app window ctrl+click opens a link (the pointer becomes a hand
while ctrl is held). In the app window, files dropped on a window are typed into it as paths, and
an image pasted with ctrl+shift+v (a screenshot) is kept in `~/.cache/rextty/pasted` and its
path typed: how a screenshot reaches Claude Code.

There is nothing to set up in the agents. Claude Code reports what it does (OSC 7501); one that reports
nothing and that rextty knows by name (opencode, Codex, Gemini CLI, Copilot, Aider and more) is watched
from outside: a screen that keeps moving by itself is work, one that stops is done, or waits for you if
it shows a prompt rextty recognises. `rextty.opt.activity_agents = "myagent"` adds a program rextty doesn't know.

When an agent waits, its mark and `:activity` say why: "needs permission", "has a question"
or "needs a sign-in" (OSC 7501's kind). What agents do shows where they are: `✻` works (it
turns while it does), `?` waits for you, `✓` is done and `✗` failed until you are on its window in terminal mode (in normal mode, even on that
window, the mark stays: you may be scrolled back, reading; `ctrl+l` clears it).
A tab carries its most urgent agent's mark (`2 docs ?`), and a window out of the focus that waits
or finished has its outline in that colour. Another session shows only when an agent there needs
you, as a tinted badge after the session's name (`default  work ?`, a click goes there);
`:sessions` lists each session's agents, working ones too. `]a` and `[a` go to the next and
previous agent that needs you in every session, the waiting ones first, and `<C-o>` comes back: you can stay
in normal mode and still see, and answer, what needs you (`rextty.opt.activity_marks = false`
leaves only the tab's ●). A session is what a running Neovim is:
its buffers and tabs are its own. `:ls` (`:buffers`) lists its buffers: number, marks
(`%` focused, `#` the one before, `a` in a window, `h` hidden, `R` running, `F` finished, `>` at its
prompt), name, program, tab and state: type `claude` or `blocked` and enter shows it here, ctrl-g goes to its window. `:b 3` and
`:b tests` (`:bufferrename tests`) show one; in Lua and in a script a buffer has the same name, or its
Rex id. `:sessions` goes to another session, and `:tabtosession` and `:buffertosession` move a tab or
a buffer there, still running. `:ports` lists the ports
the tab's programs listen on; enter opens `http://localhost:{port}`. `:bufferrename {name}` names
a buffer (empty gives back its own name): the name shows on its float, its tab and the lists.
`:tabmute` keeps a tab quiet (no bells, marks or notifications; again unmutes), and
`:tabunread` marks it with `•` until you come back to it.

**Saved sessions:** Rex keeps your live sessions by itself. To keep one for later, even
after you close it or reboot, save it: `:sessionsave {name}` (or `<leader>ss`, which uses the
session's name). `:sessionrestore` (`<leader>fs`) lists what you saved and brings one back, or
run `rextty sessionrestore {name}` from a shell; `rextty sessionrestore` lists them. A save holds the session's tabs,
splits and floats, each buffer's directory and scrollback, and its programs. These start
again by themselves:

- Claude Code on the conversation it had open (`claude --resume …`);
- Neovim from the session rextty has it write (its files, windows and tabs; save your
  changes first: `:sessionsave` warns when there are unsaved ones);
- what Rex's Program Resume knows how to resume.

Any other program (a server, `make`, `htop`, R in a Neovim terminal…) comes back typed at
the prompt, waiting for your Enter: a command saved mid-run (`make deploy`, `rm -rf build`)
never runs again by surprise. The save message marks these as "typed".

Each save is a directory in `~/.local/share/rextty/sessions` (readable only by you: commands
can hold secrets). `:sessionsave` with the name of another session's save asks before it
replaces it (`:sessionsave!` doesn't); `:sessiondelete {name}` (or `ctrl-x` in the list) deletes one. Restoring a session that's open makes a second copy.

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

rextty switches between the two at once when the desktop does (the app window) or the terminal it
runs in does (rextty, which asks it). `:themes` lists them all and shows each as you move to it;
enter keeps it, escape goes back. `:theme {name}` changes it at once. Either is for now: to keep it,
set `rextty.opt.theme` in init.lua.

Themes come from three places, the first that has the name:
- `rextty.theme.set("mine", { foreground = "#c0caf5", background = "#1a1b26", ... })` in init.lua;
- a file `~/.config/rextty/themes/{name}.lua` that returns such a table;
- the ones rextty ships with: `catppuccin_latte`, `catppuccin_mocha`, `dracula`, `gruvbox_dark`,
  `gruvbox_light`, `kanagawa_lotus`, `kanagawa_wave`, `nord`, `nord_light`, `nvim_dark`,
  `nvim_light`, `one_half_dark`, `one_half_light`, `rose_pine`, `rose_pine_dawn`,
  `solarized_dark`, `solarized_light`, `tokyonight_day`, `tokyonight_night` (from
  iTerm2-Color-Schemes, MIT, and Neovim's own).

rextty's own colours (the bar, borders, the minibuffer) are made from the theme's. With no
theme, the app window uses `nvim_dark` and `nvim_light`.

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
`session`, `tab`, `window`, `buffer`, `float`, `font`, `theme`, `server`, `mode`, and verbs such as `new`, `close`,
`only`, `next`, `previous`, `rename`, `move`, `split`, `focus`, `resize`, `swap`, `zoom`,
`save`, `restore`. A command is its object and its verb fused, as in Neovim (`:tabnew`,
`:tabclose`); a command that lists things to choose from is the plural (`:keys`).
`:commands` (leader space) lists them all, with their keys and arguments.
A command runs from any beginning of its name no other has (`:tabc`, `:floatc`), and the ones
Neovim has take Neovim's short forms (`:tabn`, `:se`, `:h`, `:u`); an ambiguous one (`:tab`) runs nothing.

| | |
|---|---|
| rextty | `:detach`, `:server [server]`, `:serverstop[!]`, `:redraw`, `:reload`, `:lua {code}`, `:echo [text]`, `:messages [clear]`, `:open {url}`, `:help [topic]`, `:tutor [lesson]`, `:action {name} {args}`, `:undo`, `:historyback`, `:historyforward`, `:mode normal\|terminal`, `:normal [keys]`, `:search [backward\|next\|previous]` |
| lists | `:keys`, `:commands`, `:sessions`, `:servers`, `:clients`, `:normalcommands`, `:activity`, `:resumes`, `:themes`, `:floats`, `:buffers`, `:allbuffers`, `:ports` |
| sessions | `:session {name}`, `:sessionnew`, `:sessionnext`, `:sessionprevious`, `:sessionrename`, `:sessionclose[!]`, `:sessionsave`, `:sessionrestore`, `:sessiondelete[!]` |
| tabs | `:tabs`, `:tabnew`, `:tabnext [N\|+N\|-N\|$\|#]`, `:tabprevious [N]`, `:tabfirst`, `:tablast`, `:tabrename`, `:tabmove [N\|+N\|-N\|$]`, `:tabtosession [next\|previous\|{name}]`, `:tabclose [N]`, `:tabonly [N]`, `:tabmute`, `:tabunread`; a count before the name as in Neovim (`:3tabnext`, `:0tabnew`) |
| windows | `:split`, `:vsplit`, `:new`, `:vnew` (each `[right\|left\|down\|up\|auto] [program]`), `:close` (`:quit`), `:only`, `:resize {dir} [N]`, `:resize [+\|-]N`, `:vertical resize [+\|-]N`, `:windowfocus {dir}\|next\|previous\|#`, `:windownavigate {dir}`, `:windowmove {dir}`, `:windowswap [dir]`, `:tab split`, `:windowtotab [new]`, `:windowzoom`, `:windowbalance`, `:windowfloat`, `:windowscroll N\|pageup\|pagedown\|top\|bottom\|prompt next\|prompt previous` |
| buffers | `:buffer N\|{name}\|#`, `:terminal [program]`, `:edit [{file}[:{line}]]`, `:sfind [{file}[:{line}]]`, `:bnext`, `:bprevious`, `:sbuffer [dir] [buffer]`, `:bdelete[!] [buffer]`, `:bufferrename [name]`, `:buffertosession [next\|previous\|{name}]`, `:buffersend [text]` (`make<CR>`, `<C-c>`, `<leader>`; none: the next key as it is), `:bufferclear [buffer]`, `:bufferreset [buffer]` |
| floats | `:floatnew [program]`, `:floatmove {dir} [N]`, `:floatresize {dir} [N]`, `:floatraise`, `:floatlower`, `:floatclose`, `:floatminimize [all]`, `:floats` |
| the theme | `:theme [name]` (none: which is shown) |
| the font | `:fontincrease`, `:fontdecrease`, `:fontreset` (the app window) |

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
r.opt.leader = ","                 -- normal mode's leader (default: space)
r.opt.start_mode = "terminal"      -- (default: "normal")
r.opt.timeout_ms = 600             -- a mapping that begins a longer one runs after this; false: never (default: 1000)
r.opt.clue_delay_ms = 1000         -- before the clue box shows; false: never (default: 500)
r.opt.hidden = true                -- a buffer without a window keeps running; false: it ends
r.opt.window_dim_unfocused = 0.25  -- fade the windows without the focus, text and background; 0: off (default: 0.4)
r.opt.window_cursor_unfocused = "line" -- in a window without the focus, underline the line where the cursor will be; "cursor": a hollow cursor there (the default); false: no mark
r.opt.minimum_contrast = 4.5       -- text too faint for its background made readable (default: 1, as the program set it)
r.opt.notify_command_seconds = 30  -- notify when a command that ran 30 s ends out of sight (default: false)
r.opt.bar = "bottom"               -- or "top"; false: no bar (the default)
r.opt.activity_marks = false       -- no agents' marks on tabs, sessions and outlines (default: shown)
r.opt.activity_agents = "myagent"  -- more programs to watch as agents (default "")
r.opt.shell = "/usr/bin/fish"      -- for new shells (default: your login shell)
r.opt.scroll_enters_normal = false -- the wheel just scrolls (default: it goes to normal mode)
r.opt.yank_highlight_ms = false    -- a yank's text not lit (default: lit for 150 ms, as vim.hl.on_yank)
r.opt.shell_integration = false    -- bash without rextty's prompt marks (default: with them)
r.opt.theme = { dark = "tokyonight_night", light = "tokyonight_day" } -- or one name for both
r.opt.tab_base_index = 0            -- the first tab's number (default: 1)
r.opt.tab_title = function(tab) return tab.name end -- the text of a tab in the bar (default: rextty's)
r.opt.window_borders = "heavy"      -- (default: "thin")
r.opt.window_resize_step = 10       -- cells a resize moves a border (default: 5)
r.opt.minibuffer_lines = 20         -- rows of a list (default: 10)
r.opt.yank_enters_terminal = true   -- a yank goes back to terminal mode (default: it stays)
r.opt.undo_seconds = false          -- a closed session ends at once (default: 300, for :undo)
r.opt.confirm_kill = false          -- end programs without asking (default: it asks)
r.opt.mouse_hide_while_typing = false -- the app window's pointer stays (default: hidden while typing)
r.opt.resize_overlay = false        -- no size shown while the app window is resized (default: shown)
r.opt.font_family = "Iosevka Term"  -- the app window (default: "JetBrainsMono Nerd Font", 13)

-- modes: "n" normal, "t" terminal, "" every mode, "v" selecting, "o" after y, or a list.
-- Keys in Neovim notation. The right side, as Neovim's: the keys to type, or a function.
-- Options: desc, remap, expr, nowait, unique, buffer.
r.keymap.set("n", "<leader>aa", ":split<CR>", { desc = "split down" })
r.keymap.set("", "<M-n>", function() r.cmd.windowfocus("left") end)
r.keymap.set("t", "<C-[>", "<C-\\><C-n>")                     -- another way back (kitty protocol)
r.keymap.set("n", "<C-d>", "<C-d>zz", { desc = "half page down, centered" })
r.keymap.set("n", "Q", "<Plug>(next-word)")                 -- a normal command by name (:normalcommands)
r.keymap.set("n", "j", function() return r.v.count == 0 and "3j" or "j" end, { expr = true })
r.keymap.group("n", "<leader>a", "apps")                    -- the clue box shows +apps
r.keymap.del("n", "<leader>wo")

-- a buffer's own keys, as Neovim's ftplugins: ~/.config/rextty/bufferplugin/<buffertype>.lua runs when
-- the focused buffer's buffertype (help, tutor, or its program: nvim, lazygit...) changes, e.g. lazygit.lua:
--   r.keymap.set("n", "q", ":close<CR>", { buffer = true })

-- commands and events of your own; every registry has set, del and list
r.command.set("work", function(c) r.cmd.session("work") end, { desc = "go to work" }) -- c: name, args, fargs, bang
r.autocmd.set("session_changed", function() r.notify(r.session.current().name) end)
r.autocmd.set("agent_changed", function(args) r.notify(args.agent .. " " .. args.status) end,
  { pattern = { "blocked", "done" } })
r.autocmd.set("buffer_closing", function() error("keep it (:bdelete! ends it)", 0) end, { pattern = "server" })

-- run any command: r.cmd("tabnew logs"), or r.cmd.tabnew("logs")
```

| Lua | |
|---|---|
| `rextty.cmd(line)`, `rextty.cmd.{name}(...)` | run a command |
| `rextty.feedkeys(keys)` | keys as if typed (`"<leader>ff"`), as `nvim_feedkeys`; `:normal {keys}` runs them in normal mode (`feedkeys(keys, "n")`, `:normal!`: whatever is mapped) |
| `rextty.keymap.set/del/get/list/group`, `rextty.v.count` | mappings, as `vim.keymap.set` (`:help mapping`); also `:nmap`, `:nnoremap` and the rest |
| `rextty.command.set/del/list` | your own commands |
| `rextty.autocmd.set/del/list/group/run` | functions run on events, as `nvim_create_autocmd` (`pattern`, `buffer`, `once`, `group`; `run`: your own events): `attached`, `session_changed`, `session_closing`, `leaving`, `tab_changed`, `tab_closing`, `window_changed`, `window_closing`, `buffertype`, `buffer_opened`, `buffer_closing`, `buffer_closed`, `buffer_hidden`, `buffer_shown`, `command_finished`, `buffer_exited`, `bell`, `agent_changed`, `theme_changed`, `mode_changed`, `client_attached`, `client_detached`, `user`; the callback gets a table (`args.buffer`, `args.exit_code`...), and an error in a `..._closing` one stops the closing (`:help lua-autocmd`) |
| `rextty.action.run(name, args)`, `rextty.action.list()` | Rex's actions (`:action`) |
| `rextty.server.list/current` | this machine's Rex server and those of `rex hosts`; the one attached to |
| `rextty.client.list({session})` | the server's clients (other rextty, `rex`, apps, phones), as `:clients` |
| `rextty.session.list/current`, `rextty.tab.list`, `rextty.buffer.list/get/current`, `rextty.window.list/current` | what is open: the session's tabs and buffers (`{ session = "work" }`: another's; `{ tab = 0 }`: this tab's) |
| `rextty.buffer.send(text, { buffer, keys, submit })`, `rextty.buffer.text(buffer, { scrollback, lines })` | type into a buffer (`"make<CR>"`), read its lines: any buffer, in any session |
| `rextty.timer.set/del/list`, `rextty.system(argv, opts, on_exit)` | timers, and programs run without waiting for them (as `vim.system`) |
| `rextty.notify(msg, level)`, `rextty.ui.select`, `rextty.ui.input` | messages and questions |
| `rextty.theme.set/del/list/get` | themes of your own, and any theme's colours |
| `rextty.color.set/get/list` | one colour of what is shown |
| `rextty.opt.{name}` | options (a wrong value is an error that says what is allowed); `:set` the same from the command line |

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
