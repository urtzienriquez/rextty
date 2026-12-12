// A key press in the window -> the bytes the pane's program gets, with libghostty-vt's encoder.

static s32 keyenc_init(KeyEncoder *k)
{
    memset(k, 0, sizeof *k);
    if (ghostty_key_encoder_new(NULL, &k->enc) != GHOSTTY_SUCCESS)
    {
        return -1;
    }
    if (ghostty_key_event_new(NULL, &k->ev) != GHOSTTY_SUCCESS)
    {
        ghostty_key_encoder_free(k->enc);
        k->enc = NULL;
        return -1;
    }
    return 0;
}

static void keyenc_free(KeyEncoder *k)
{
    if (k->ev)
    {
        ghostty_key_event_free(k->ev);
    }
    if (k->enc)
    {
        ghostty_key_encoder_free(k->enc);
    }
    memset(k, 0, sizeof *k);
}

static GhosttyKey keyenc_key(u32 keycode)
{
    u64 lo = 0, hi = sizeof xkb_keys / sizeof xkb_keys[0];
    while (lo < hi)
    { // (sorted by keycode)
        u64 mid = (lo + hi) / 2;
        if (xkb_keys[mid].xkb == keycode)
        {
            return xkb_keys[mid].key;
        }
        if (xkb_keys[mid].xkb < keycode)
        {
            lo = mid + 1;
        }
        else
        {
            hi = mid;
        }
    }
    return GHOSTTY_KEY_UNIDENTIFIED;
}

static u64 keyenc_encode(KeyEncoder *k, GhosttyTerminal t, const KeyInput *in, u8 *out, u64 cap)
{
    if (t)
    {
        ghostty_key_encoder_set_from_terminal(k->enc, t);
    }
    const char *utf8 = in->utf8 ? in->utf8 : "";
    ghostty_key_event_set_action(k->ev, in->action);
    ghostty_key_event_set_key(k->ev, keyenc_key(in->keycode));
    ghostty_key_event_set_mods(k->ev, in->mods);
    ghostty_key_event_set_consumed_mods(k->ev, in->consumed);
    ghostty_key_event_set_composing(k->ev, false);
    ghostty_key_event_set_utf8(k->ev, (GhosttyString){(const u8 *)utf8, strlen(utf8)});
    ghostty_key_event_set_unshifted_codepoint(k->ev, in->unshifted);
    u64 n = 0;
    if (ghostty_key_encoder_encode(k->enc, k->ev, out, cap, &n) != GHOSTTY_SUCCESS)
    {
        return 0;
    }
    return n;
}
