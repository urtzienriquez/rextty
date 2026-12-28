-- ~/.config/rextty/init.lua: an example configuration.
--
-- Everything here is optional: without a config, rextty uses these defaults.
-- Reload with <leader>r (or :reload). Modules in ~/.config/rextty/lua/ can be
-- require()d, like in Neovim. print() shows a message.
-- :help lua.txt has the whole API, :help options.txt every option, and :tutor
-- teaches rextty by doing.

local r = rextty

-- Options ---------------------------------------------------------------------
-- Named object first, with their unit. A wrong value is an error that says what
-- is allowed; false turns off what can be off.

r.opt.leader = "<Space>"            -- normal mode's leader; Neovim key notation (<C-a>, ,) or Rex's (ctrl+a)
r.opt.start_mode = "normal"         -- the mode rextty starts in: "normal" or "terminal"
r.opt.timeout_ms = 1000             -- keys you mapped that begin a longer sequence too run after this (false: never)
r.opt.clue_delay_ms = 500           -- before the clue box lists the next keys of a sequence (false: never)
r.opt.mouse = true                  -- click to focus, wheel to scroll, drag borders
r.opt.mouse_hide_while_typing = true -- the app window hides the pointer while you type
r.opt.scrollbar = true              -- the app window shows a window's scrollbar while it is scrolled back
r.opt.paste_protection = true       -- ask before pasting lines into a program that would run each as it comes
r.opt.resize_overlay = true         -- each window's size in its middle while resizing
r.opt.minimum_contrast = 1          -- the least contrast of text (WCAG: 1 any, 4.5 easy to read; needs a theme)
r.opt.bar = false                   -- false (all space for windows), "top" or "bottom" (in the app window: "top")
r.opt.activity_marks = true         -- agents on tabs, sessions and outlines: ✻ working, ? waiting, ✓ done until focused
r.opt.activity_agents = ""          -- more programs to watch as agents, by name (opencode, codex, gemini... are known)
r.opt.shell = nil                   -- what new shells run, e.g. "/usr/bin/fish" (nil: your login shell)
r.opt.shell_integration = true      -- new bash shells get rextty's prompt marks (clean resizes)
r.opt.minibuffer_lines = 10         -- choices the minibuffer shows at once (1-50)
r.opt.window_borders = "thin"       -- split borders: "thin" (the focused window's corners rounded) or "heavy"
r.opt.window_dim_unfocused = 0.4    -- how much the windows without the focus fade, text and background (0 to 1; false: not at all)
r.opt.window_cursor_unfocused = "dashed" -- how the line where the cursor will be is underlined in a window without the focus: "dashed", "dotted", "underline" or false
r.opt.window_resize_step = 5          -- cells per :resize without a count
r.opt.tab_base_index = 1            -- the first tab's number
r.opt.scroll_enters_normal = true   -- scrolling back with the wheel in terminal mode goes to normal mode (and back at the bottom)
r.opt.yank_enters_terminal = false  -- y goes back to terminal mode
r.opt.yank_highlight_ms = 150       -- how long a yank's text stays lit; false: not lit
r.opt.hidden = true                 -- a buffer without a window keeps running (:ls, :b, :bd); false: it ends
r.opt.undo_seconds = 300            -- how long what ended can be undone (<leader>u, :undo), at most 600
r.opt.title = true                  -- set the terminal's title: "● 2 · session · tab"
r.opt.notify_desktop = true         -- desktop notifications too, of agents and programs out of sight (false: only rextty's own notes)
r.opt.notify_command_seconds = false -- notify when a command that ran this long ends out of sight (false: never)
r.opt.remote_control = "view"       -- what other clients may do (rex -C rextty do …): "view", "all", or false
r.opt.confirm_kill = true           -- ask before :sessionclose and :serverstop

-- Themes: one name for both, or one for a dark desktop (or terminal) and one for a light one; switched at once
-- when it changes. :themes shows them. A theme of your own: r.theme.set(NAME, colours), or a file
-- ~/.config/rextty/themes/NAME.lua that returns the colours (README, Themes).
r.opt.theme = false                 -- false: none (--tui: the terminal's colours; a window: nvim_dark, nvim_light)
-- r.opt.theme = { dark = "tokyonight_night", light = "tokyonight_day" }
-- r.theme.set("mine", { foreground = "#c0caf5", background = "#1a1b26", cursor = "#c0caf5",
--   palette = { [0] = "#15161e", "#f7768e", "#9ece6a", "#e0af68", "#7aa2f7", "#bb9af7", "#7dcfff", "#a9b1d6" } })

-- the app window's font
r.opt.font_family = "JetBrainsMono Nerd Font"
r.opt.font_size = 13                -- points (4-96); + and - in normal mode change it for now
r.opt.font_features = ""            -- HarfBuzz's, e.g. "-calt" (no contextual ligatures), "ss01"

-- One colour of what is shown, as Neovim's nvim_set_hl: the theme's by name (palette colours by number) and
-- rextty's own (bar_bg, bar_fg, tab_bg, tab_fg, session, border, border_active, message, error, select, match,
-- search, search_current, mode_text, mode_terminal, mode_visual). It lasts until the next theme; in a
-- theme_changed autocmd (Neovim's ColorScheme) it goes with every theme.
-- r.color.set("background", "#000000")
-- r.color.set(1, "#ff5555")
-- r.autocmd.set("theme_changed", function(args) r.color.set("border_active", "#ff8800") end)
-- A theme from another: local t = r.theme.get("nord"); t.background = "#000000"; r.theme.set("my_nord", t)

-- With a bar (mode, session and tabs at the left; keys so far and normal mode's line at the right): text of your own
-- at its right end, and a tab's title.
-- r.opt.bar_right = function() return " " .. os.date("%H:%M") .. " " end
-- r.opt.tab_title = function(tab) return tab.name end

-- Keys ------------------------------------------------------------------------
-- As Neovim's mappings, over rextty's defaults and ~/.config/rex/init.lua's keys.
-- <leader>fk (:keys) lists what every key does; <leader><space> (:commands) finds any command.
--
-- rextty is modal, like Neovim: normal mode (keys move through the text and run
-- rextty's keys; space is the leader) and terminal mode (i; every key goes to the
-- program but ctrl+\ ctrl+n, back to normal mode, and the keys of mode "").
--
-- rextty.keymap.set(mode, lhs, rhs, opts)
--   mode: "n" (normal), "t" (terminal), "" (every mode), "v" (selecting),
--         "o" (after y), a Rex mode's name, or a list of them
--   lhs:  Neovim notation: "<leader>aa", "gx", "<C-w>v", "<M-h>"; or a list
--   rhs:  the keys typed in its place ("<C-d>zz", ":split<CR>", "<Cmd>split<CR>",
--         "<Plug>(next-word)": see :normalcommands; "<Nop>"), or a Lua function
--   opts: desc (shows in :keys and the clue box), remap, expr, nowait, unique, buffer
-- rextty.keymap.group(mode, lhs, name): the clue box shows "+name" for lhs

local map = r.keymap.set

map("n", "<leader>g", ":split<CR>", { desc = "split down" })
map("n", "<leader>ee", ":windowbalance<CR>", { desc = "balance the windows" })
r.keymap.group("n", "<leader>e", "layout")
map("", "<C-M-j>", "<Cmd>tabnext<CR>")
map("", "<C-M-k>", "<Cmd>tabprevious<CR>")

-- alt+h/j/k/l move between windows by default, and go to vim/nvim first (in either
-- mode) (nvim hands back at its edges with an escape sequence: `:help nvim-navigate`).
-- To have plain window moves instead: map("", "<M-h>", "<Cmd>windowfocus left<CR>"), and so on.

-- A function: pick a project in the minibuffer and open a session for it.
map("n", "<leader>P", function()
  local dirs = { "~/Documents/GitHub/rextty", "~/Documents/GitHub/ghostty" }
  r.ui.select(dirs, { prompt = "project " }, function(dir)
    if dir then r.cmd.sessionnew(dir:match("[^/]+$")) end
  end)
end, { desc = "open a project session" })

-- <C-w>n opens a shell in a window on the right; below, as Neovim's does:
-- map("n", { "<C-w>n", "<C-w><C-n>" }, ":new<CR>")

-- r.keymap.del("n", "<leader>wo")  -- remove a binding, a default or one from Rex

-- normal mode's text keys (hjkl, w, gg, v, y, /, ...) are Neovim's. Change them in
-- "n", "v" or "o"; :normalcommands lists what they can do.
-- map("n", "<C-d>", "<C-d>zz")     -- half a page, with the cursor in the middle
-- map("n", "<C-u>", "<C-u>zz")
-- map("n", "Y", "y$")
-- map("n", "<C-k>", "[[")
-- map("n", "<C-j>", "]]")
-- A function sees the count typed before the key; with expr it returns the keys to type:
-- map("n", "j", function() return r.v.count == 0 and "3j" or "j" end, { expr = true })
-- map("t", "<C-[>", "<C-\\><C-n>")  -- another key back to normal mode (kitty protocol)

-- A buffer's own keys, as Neovim's ftplugins: when the focused buffer's buffertype changes (help,
-- tutor, or the program in it: nvim, lazygit, claude, bash), rextty runs
-- ~/.config/rextty/bufferplugin/<buffertype>.lua, where { buffer = true } binds a key of that buffer:
--   rextty.keymap.set("n", "q", ":close<CR>", { buffer = true })  -- in bufferplugin/lazygit.lua

-- Commands --------------------------------------------------------------------
-- Your own, like nvim_create_user_command: run them with : or bind them. The function
-- gets { name, args, fargs, bang } (bang: run as :NAME!).

r.command.set("scratch", function(c)
  r.cmd.sessionnew("scratch" .. (c.args ~= "" and ("-" .. c.args) or ""))
end, { desc = "[NAME] a throwaway session" })

-- Events ----------------------------------------------------------------------
-- attached, session_changed, session_closing, leaving, tab_changed, tab_closing, window_changed, window_closing,
-- buffertype, buffer_opened, buffer_closing, buffer_closed, buffer_hidden, buffer_shown, command_finished,
-- buffer_exited, bell, agent_changed, theme_changed, mode_changed, client_attached, client_detached, and user (yours).
-- The callback gets one table, as Neovim's: { id, event, match, group, data, session, and what it is about: tab,
-- buffer, buffertype, theme, mode, client, agent, status, exit_code }.
-- Options, as nvim_create_autocmd's: desc, pattern, buffer, once, group.

r.autocmd.set("session_changed", function()
  r.notify("session " .. r.session.current().name)
end, { desc = "say which session" })

-- :test: run the tests in the buffer named "tests" (:bufferrename tests), in any tab or session, and say when
-- they fail (command_finished: a buffer on screen, its shell with rextty's shell integration).
r.command.set("test", function()
  r.buffer.send("make test", { buffer = "tests", submit = true })
end, { desc = "run the tests in the buffer named tests" })
r.autocmd.set("command_finished", function(args)
  if (args.exit_code or 0) ~= 0 then
    r.notify("tests failed: " .. (r.buffer.text(args.buffer, { lines = 2 })[1] or ""), "error")
  end
end, { pattern = "tests", desc = "say when the tests fail" })

-- An error in a ..._closing autocmd stops the closing (:bdelete! ends the buffer all the same).
-- r.autocmd.set("buffer_closing", function(args)
--   if r.buffer.get(args.buffer).status == "working" then error("claude is still working", 0) end
-- end, { pattern = "claude", desc = "keep a busy agent" })

-- The API ---------------------------------------------------------------------
-- r.cmd("split down")                 run any command line (nil, err on failure)
-- r.cmd.split("down")                 the same, as vim.cmd does
-- r.feedkeys("<leader>ff")                keys as if typed, in the mode rextty is in (:normal {keys}: in normal mode); r.feedkeys(keys, "n"): not mapped
-- r.keymap.set/del/get/list/group         mappings ({ lhs, mode, rhs or callback, desc, expr, remap, nowait, buffer, source, active })
-- r.v.count, r.v.count1                   the count typed before a mapping's keys (none: 0, 1)
-- r.command.set/del/list                  your commands ({ name, desc })
-- r.autocmd.set(event, fn, opts) -> id, r.autocmd.del(id or filter), r.autocmd.list(filter)
-- r.autocmd.group(name) -> name           a group, emptied: for opts.group
-- r.autocmd.run("user", { pattern = "Mine", data = ... })  an event of your own
-- r.action.run("dev"), r.action.list()   Rex's actions (:action), from Rex's init.lua
-- r.session.list() / current()            { id, name, current }
-- r.tab.list({ session = "work" })        the session's tabs (or another's): { id, name, index, active, session }
-- r.buffer.list({ session, tab }) / get(target) / current()
--                                         the session's buffers (or another's, one tab's: tab = 0 is this one):
--                                         { id, short_id, number, name, session, tab, program, buffertype, cwd, title,
--                                           focused, shown, floating, hidden, exited, exit_code, at_prompt, status }
--                                         a buffer target: 0 (the focused one), its name, its id or the end of it
-- r.buffer.send(text, { buffer, keys, submit })  type into a buffer; keys: "<CR>", "<C-c>"; submit: paste, then Enter
-- r.buffer.text(target, { scrollback, lines = N })  its lines, as nvim_buf_get_lines
-- r.timer.set(ms, fn, { every = ms }) -> id, r.timer.del(id), r.timer.list()
-- r.system({ "make" }, { cwd, stdin, timeout_ms }, function(r) end)  r: { code, signal, stdout, stderr }
-- r.ui.select(items, { prompt, format_item }, function(item, index, query) end)
-- r.ui.input({ prompt, default }, function(text) end)
-- r.notify(msg, "info" | "warn" | "error")
