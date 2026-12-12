// Fuzzy matching for the minibuffer, in the spirit of fzf's first algorithm.
// No dependencies beyond libc, so it can be tested on its own.

enum
{
    SCORE_MATCH = 16,
    BONUS_BOUNDARY = 10,
    BONUS_CAMEL = 8,
    BONUS_CONSECUTIVE = 6,
    PENALTY_GAP_START = 3,
    PENALTY_GAP = 1
};

static bool fuzzy_is_word_char(u8 c)
{
    return isalnum(c) || c >= 0x80;
}

static s32 fuzzy_bonus_at(const char *t, u64 i)
{
    if (i == 0)
    {
        return BONUS_BOUNDARY;
    }
    u8 prev = (u8)t[i - 1], c = (u8)t[i];
    if (!fuzzy_is_word_char(prev) && fuzzy_is_word_char(c))
    {
        return BONUS_BOUNDARY;
    }
    if (islower(prev) && isupper(c))
    {
        return BONUS_CAMEL;
    }
    if (!isdigit(prev) && isdigit(c))
    {
        return BONUS_CAMEL;
    }
    return 0;
}

static bool fuzzy_equal(u8 a, u8 b, bool fold)
{
    return fold ? tolower(a) == tolower(b) : a == b;
}

// letters at these places: bonuses for word starts and runs, penalties for gaps
static s32 fuzzy_score_placement(const char *t, const u64 *at, u64 n)
{
    s32 score = 0, run = 0;
    for (u64 k = 0; k < n; k++)
    {
        if (k && at[k] != at[k - 1] + 1)
        {
            u64 gap = at[k] - at[k - 1] - 1;
            score -= PENALTY_GAP_START + (s32)(gap - 1) * PENALTY_GAP;
            run = 0;
        }
        s32 b = fuzzy_bonus_at(t, at[k]);
        score += SCORE_MATCH + b + (run ? BONUS_CONSECUTIVE : 0);
        if (k == 0)
        {
            score += b; // (a match that starts a word counts double)
        }
        run++;
    }
    return score;
}

// one term (no spaces): its score (0 or more), or -1 if it doesn't match
static s32 fuzzy_score_term(const char *t, u64 tn, const char *q, u64 qn, bool fold, s32 *pos, s32 *npos, s32 maxpos)
{
    if (!qn)
    {
        return 0;
    }
    // the first place it matches, going forward ...
    u64 qi = 0, end = 0;
    for (u64 i = 0; i < tn && qi < qn; i++)
    {
        if (fuzzy_equal((u8)t[i], (u8)q[qi], fold) && ++qi == qn)
        {
            end = i + 1;
        }
    }
    if (qi < qn)
    {
        return -1;
    }
    // ... then back from its end, for the shortest stretch
    u64 start = end;
    qi = qn;
    while (qi > 0)
    {
        start--;
        if (fuzzy_equal((u8)t[start], (u8)q[qi - 1], fold))
        {
            qi--;
        }
    }
    // where each letter goes inside that stretch: as early as it can, or as late
    // (that finds word starts the early way misses: "spr" in "Split Pane Right")
    enum
    {
        MAXQ = 64
    };
    u64 fwd[MAXQ] = {0}, bwd[MAXQ]; // (fwd always fills: the stretch holds a match)
    u64 m = qn < MAXQ ? qn : MAXQ;
    qi = 0;
    for (u64 i = start; i < end && qi < m; i++)
    {
        if (fuzzy_equal((u8)t[i], (u8)q[qi], fold))
        {
            fwd[qi++] = i;
        }
    }
    qi = m;
    for (u64 i = end; i > start && qi > 0; i--)
    {
        if (fuzzy_equal((u8)t[i - 1], (u8)q[qi - 1], fold))
        {
            bwd[--qi] = i - 1;
        }
    }
    s32 sf = fuzzy_score_placement(t, fwd, m), sb = qi == 0 ? fuzzy_score_placement(t, bwd, m) : sf - 1;
    const u64 *best = sb > sf ? bwd : fwd;
    for (u64 k = 0; k < m && *npos < maxpos; k++)
    {
        pos[(*npos)++] = (s32)best[k];
    }
    return MAX(sb > sf ? sb : sf, 0); // (a match far apart scores below 0: it still matches, last; -1 is no match)
}

static s32 fuzzy_score(const char *text, const char *query, s32 *pos, s32 maxpos)
{
    bool fold = true; // smart case: a capital in the query makes it exact
    for (const char *c = query; *c; c++)
    {
        if (isupper((u8)*c))
        {
            fold = false;
        }
    }
    u64 tn = strlen(text);
    s32 total = 0, npos = 0;
    const char *q = query;
    for (;;)
    { // every space-separated term must match
        while (*q == ' ')
        {
            q++;
        }
        if (!*q)
        {
            break;
        }
        u64 qn = strcspn(q, " ");
        s32 s = fuzzy_score_term(text, tn, q, qn, fold, pos, &npos, maxpos - 1); // (room for the -1)
        if (s < 0)
        {
            return -1;
        }
        total += s;
        q += qn;
    }
    if (pos && maxpos > 0)
    {
        // in order, once each (terms match in any order; highlighting walks them left to right)
        for (s32 i = 1; i < npos; i++)
        {
            for (s32 j = i; j > 0 && pos[j - 1] > pos[j]; j--)
            {
                s32 t = pos[j];
                pos[j] = pos[j - 1];
                pos[j - 1] = t;
            }
        }
        s32 w = 0;
        for (s32 i = 0; i < npos; i++)
        {
            if (!w || pos[w - 1] != pos[i])
            {
                pos[w++] = pos[i];
            }
        }
        pos[w] = -1;
    }
    return total;
}
