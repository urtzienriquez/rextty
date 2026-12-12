// Keys as Rex spells them ("ctrl+b", "alt+shift+h", "shift+5", "pageup") and
// as its client.key events describe them (a physical key on a US keyboard,
// modifiers, text). Keys are normalized to their unshifted US character with
// shift as a modifier, so "%" and shift+5 are the same key.
#ifndef REXTTY_KEY_SPELLING_H
#define REXTTY_KEY_SPELLING_H

// % -> shift+5, H -> shift+h
static Key key_spelling_normalize(Key k);
// shift+5 -> %, shift+h -> H (to show it)
static Key key_spelling_denormalize(Key k);
// one key ("ctrl+b"); false if unreadable
static bool key_spelling_parse(const char *s, Key *out);
// a normalized key -> "ctrl+b"
static void key_spelling_name(Key k, char *buf, u64 n);
// Neovim notation ("<C-b>", "x", "<M-H>") or Rex spelling ("ctrl+b") -> Rex spelling
static bool key_spelling_from_any(const char *s, char *buf, u64 n);
// the key event that client.key and block.event take, as a JSON object
static void key_spelling_event_json(Buffer *b, Key k, const char *action);

#endif
