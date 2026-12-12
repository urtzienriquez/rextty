// A small JSON parser (a tree of nodes in an arena) and helpers to write JSON.

typedef struct
{
    const char *p, *end;
    s32 depth;
    Arena *arena;     // the tree's
    Buffer unescaped; // a string's bytes while it is read (one buffer for all of them)
} Parser;

static void json_skip_space(Parser *ps)
{
    while (ps->p < ps->end && (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\n' || *ps->p == '\r'))
    {
        ps->p++;
    }
}

static Json *json_node(Parser *ps, JsonType t)
{
    Json *j = arena_push_struct(ps->arena, Json);
    j->type = t;
    j->arena = ps->arena;
    return j;
}

static s32 json_hex4(const char *p, const char *end, u32 *out)
{
    if (end - p < 4)
    {
        return -1;
    }
    u32 v = 0;
    for (s32 i = 0; i < 4; i++)
    {
        char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9')
        {
            v |= (u32)(c - '0');
        }
        else if (c >= 'a' && c <= 'f')
        {
            v |= (u32)(c - 'a' + 10);
        }
        else if (c >= 'A' && c <= 'F')
        {
            v |= (u32)(c - 'A' + 10);
        }
        else
        {
            return -1;
        }
    }
    *out = v;
    return 0;
}

// a string at ps->p (on the opening quote): its bytes in *out (in the tree's arena)
static s32 json_parse_string(Parser *ps, char **out, u64 *outlen)
{
    ps->p++; // "
    Buffer *b = &ps->unescaped;
    b->len = 0;
    while (ps->p < ps->end && *ps->p != '"')
    {
        u8 c = (u8)*ps->p;
        if (c < 0x20)
        {
            goto fail;
        }
        if (c != '\\')
        {
            const char *s = ps->p;
            while (ps->p < ps->end && *ps->p != '"' && *ps->p != '\\' && (u8)*ps->p >= 0x20)
            {
                ps->p++;
            }
            buffer_append(b, s, (u64)(ps->p - s));
            continue;
        }
        if (++ps->p >= ps->end)
        {
            goto fail;
        }
        switch (*ps->p)
        {
            case '"':
                buffer_append_byte(b, '"');
                break;
            case '\\':
                buffer_append_byte(b, '\\');
                break;
            case '/':
                buffer_append_byte(b, '/');
                break;
            case 'b':
                buffer_append_byte(b, '\b');
                break;
            case 'f':
                buffer_append_byte(b, '\f');
                break;
            case 'n':
                buffer_append_byte(b, '\n');
                break;
            case 'r':
                buffer_append_byte(b, '\r');
                break;
            case 't':
                buffer_append_byte(b, '\t');
                break;
            case 'u': {
                u32 cp;
                if (json_hex4(ps->p + 1, ps->end, &cp))
                {
                    goto fail;
                }
                ps->p += 4;
                if (cp >= 0xD800 && cp < 0xDC00)
                { // a surrogate pair
                    u32 lo;
                    if (ps->end - ps->p >= 7 && ps->p[1] == '\\' && ps->p[2] == 'u' &&
                        !json_hex4(ps->p + 3, ps->end, &lo) && lo >= 0xDC00 && lo < 0xE000)
                    {
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        ps->p += 6;
                    }
                    else
                    {
                        cp = 0xFFFD;
                    }
                }
                else if ((cp >= 0xDC00 && cp < 0xE000) || cp == 0)
                { // (a NUL would end the text for everything that reads it as a C string)
                    cp = 0xFFFD;
                }
                char encoded[4];
                buffer_append(b, encoded, (u64)utf8_encode(cp, encoded));
                break;
            }
            default:
                goto fail;
        }
        ps->p++;
    }
    if (ps->p >= ps->end)
    {
        goto fail;
    }
    ps->p++; // "
    *outlen = b->len;
    *out = arena_push_text(ps->arena, (const char *)b->p, b->len);
    return 0;
fail:
    return -1;
}

static Json *json_parse_value(Parser *ps);

static Json *json_parse_container(Parser *ps, bool obj)
{
    if (++ps->depth > 128)
    {
        return NULL;
    }
    Json *j = json_node(ps, obj ? J_OBJ : J_ARR);
    Json **tail = &j->child;
    ps->p++; // [ or {
    json_skip_space(ps);
    if (ps->p < ps->end && *ps->p == (obj ? '}' : ']'))
    {
        ps->p++;
        ps->depth--;
        return j;
    }
    for (;;)
    {
        json_skip_space(ps);
        char *key = NULL;
        if (obj)
        {
            u64 kl;
            if (ps->p >= ps->end || *ps->p != '"' || json_parse_string(ps, &key, &kl))
            {
                goto fail;
            }
            json_skip_space(ps);
            if (ps->p >= ps->end || *ps->p != ':')
            {
                return NULL;
            }
            ps->p++;
        }
        Json *v = json_parse_value(ps);
        if (!v)
        {
            return NULL;
        }
        v->key = key;
        *tail = v;
        tail = &v->next;
        json_skip_space(ps);
        if (ps->p >= ps->end)
        {
            goto fail;
        }
        if (*ps->p == ',')
        {
            ps->p++;
            continue;
        }
        if (*ps->p == (obj ? '}' : ']'))
        {
            ps->p++;
            break;
        }
        goto fail;
    }
    ps->depth--;
    return j;
fail: // (what was made stays in the arena, given back with it)
    return NULL;
}

static Json *json_parse_value(Parser *ps)
{
    json_skip_space(ps);
    if (ps->p >= ps->end)
    {
        return NULL;
    }
    char c = *ps->p;
    if (c == '{')
    {
        return json_parse_container(ps, true);
    }
    if (c == '[')
    {
        return json_parse_container(ps, false);
    }
    if (c == '"')
    {
        Json *j = json_node(ps, J_STR);
        if (json_parse_string(ps, &j->s, &j->slen))
        {
            return NULL;
        }
        return j;
    }
    u64 left = (u64)(ps->end - ps->p);
    if (left >= 4 && !memcmp(ps->p, "true", 4))
    {
        ps->p += 4;
        Json *j = json_node(ps, J_BOOL);
        j->b = true;
        return j;
    }
    if (left >= 5 && !memcmp(ps->p, "false", 5))
    {
        ps->p += 5;
        return json_node(ps, J_BOOL);
    }
    if (left >= 4 && !memcmp(ps->p, "null", 4))
    {
        ps->p += 4;
        return json_node(ps, J_NULL);
    }
    if (c == '-' || (c >= '0' && c <= '9'))
    {
        u64 n = 0;
        while (ps->p + n < ps->end && ps->p[n] && strchr("+-0123456789.eE", ps->p[n]))
        {
            n++;
        }
        ArenaTemp scratch = scratch_begin(ps->arena); // (strtod wants it NUL-ended)
        char *text = arena_push_text(scratch.arena, ps->p, n);
        char *e;
        f64 v = strtod(text, &e);
        u64 used = (u64)(e - text);
        scratch_end(scratch);
        if (!used)
        {
            return NULL;
        }
        ps->p += used;
        Json *j = json_node(ps, J_NUM);
        j->n = v;
        return j;
    }
    return NULL;
}

static Json *json_parse(const char *text, u64 len)
{
    // (a tree takes about twice its text; one block holds most messages)
    Parser ps = {text, text + len, 0, arena_create(MAX(4096, 2 * (u64)len)), {0}};
    Json *j = json_parse_value(&ps);
    json_skip_space(&ps);
    buffer_free(&ps.unescaped);
    if (!j || ps.p != ps.end)
    {
        arena_release(ps.arena);
        return NULL;
    }
    return j;
}

static void json_free(Json *j)
{
    if (j)
    {
        arena_release(j->arena);
    }
}

static Json *json_clone_value(Arena *arena, const Json *from)
{
    Json *j = arena_push_struct(arena, Json);
    *j = *from;
    j->arena = arena;
    j->next = j->child = NULL;
    j->key = from->key ? arena_push_text(arena, from->key, strlen(from->key)) : NULL;
    j->s = from->s ? arena_push_text(arena, from->s, from->slen) : NULL;
    Json **tail = &j->child;
    for (const Json *c = from->child; c; c = c->next)
    {
        *tail = json_clone_value(arena, c);
        tail = &(*tail)->next;
    }
    return j;
}

static Json *json_clone(const Json *j)
{
    if (!j)
    {
        return NULL;
    }
    Json *copy = json_clone_value(arena_create(4096), j);
    copy->key = NULL; // (a tree of its own: no longer a member)
    return copy;
}

static const Json *json_get(const Json *obj, const char *key)
{
    if (!obj || obj->type != J_OBJ)
    {
        return NULL;
    }
    for (const Json *c = obj->child; c; c = c->next)
    {
        if (c->key && !strcmp(c->key, key))
        {
            return c;
        }
    }
    return NULL;
}

static const char *json_get_str(const Json *obj, const char *key, const char *def)
{
    const Json *v = json_get(obj, key);
    return v && v->type == J_STR ? v->s : def;
}

static f64 json_get_num(const Json *obj, const char *key, f64 def)
{
    const Json *v = json_get(obj, key);
    return v && v->type == J_NUM ? v->n : def;
}

// a whole number from min to max (a JSON number is a double: one out of range, or not whole, is the default, as
// converting it would be undefined)
static s64 json_get_int(const Json *obj, const char *key, s64 def, s64 min, s64 max)
{
    f64 number = json_get_num(obj, key, (f64)def);
    // ((f64)INT64_MAX rounds up to 2^63, which doesn't fit: the second bound keeps it out)
    return number >= (f64)min && number <= (f64)max && number < 9223372036854775808.0 && number == floor(number)
               ? (s64)number
               : def;
}

static bool json_get_bool(const Json *obj, const char *key, bool def)
{
    const Json *v = json_get(obj, key);
    return v && v->type == J_BOOL ? v->b : def;
}

static s32 json_len(const Json *arr)
{
    s32 n = 0;
    if (arr && (arr->type == J_ARR || arr->type == J_OBJ))
    {
        for (const Json *c = arr->child; c; c = c->next)
        {
            n++;
        }
    }
    return n;
}

// the text is one JSON number, whole (strtod also takes inf, nan, 0x10, +5, .5 and 1.)
static bool json_is_number(const char *s)
{
    if (*s == '-')
    {
        s++;
    }
    if (*s == '0')
    {
        s++;
    }
    else if (*s >= '1' && *s <= '9')
    {
        while (*s >= '0' && *s <= '9')
        {
            s++;
        }
    }
    else
    {
        return false;
    }
    if (*s == '.')
    {
        s++;
        if (!(*s >= '0' && *s <= '9'))
        {
            return false;
        }
        while (*s >= '0' && *s <= '9')
        {
            s++;
        }
    }
    if (*s == 'e' || *s == 'E')
    {
        s++;
        if (*s == '+' || *s == '-')
        {
            s++;
        }
        if (!(*s >= '0' && *s <= '9'))
        {
            return false;
        }
        while (*s >= '0' && *s <= '9')
        {
            s++;
        }
    }
    return *s == 0;
}

static void json_quote(Buffer *b, const char *s, u64 len)
{
    buffer_append_byte(b, '"');
    u64 run = 0;
    for (u64 i = 0; i < len; i++)
    {
        u8 c = (u8)s[i];
        if (c >= 0x20 && c != '"' && c != '\\')
        {
            run++;
            continue;
        }
        buffer_append(b, s + i - run, run);
        run = 0;
        switch (c)
        {
            case '"':
                buffer_append_text(b, "\\\"");
                break;
            case '\\':
                buffer_append_text(b, "\\\\");
                break;
            case '\n':
                buffer_append_text(b, "\\n");
                break;
            case '\r':
                buffer_append_text(b, "\\r");
                break;
            case '\t':
                buffer_append_text(b, "\\t");
                break;
            default:
                buffer_printf(b, "\\u%04x", c);
                break;
        }
    }
    buffer_append(b, s + len - run, run);
    buffer_append_byte(b, '"');
}

static void json_quote_str(Buffer *b, const char *s)
{
    json_quote(b, s, strlen(s));
}

static void json_write(Buffer *b, const Json *j)
{
    switch (j->type)
    {
        case J_NULL:
            buffer_append_text(b, "null");
            break;
        case J_BOOL:
            buffer_append_text(b, j->b ? "true" : "false");
            break;
        case J_NUM:
            if (!isfinite(j->n))
            {
                buffer_append_text(b, "null"); // (JSON has no inf or nan)
            }
            else if (j->n < 1e15 && j->n > -1e15 && j->n == (f64)(s64)j->n)
            {
                buffer_printf(b, "%" PRId64, (s64)j->n);
            }
            else
            {
                buffer_printf(b, "%.17g", j->n);
            }
            break;
        case J_STR:
            json_quote(b, j->s, j->slen);
            break;
        case J_ARR:
        case J_OBJ:
            buffer_append_byte(b, j->type == J_ARR ? '[' : '{');
            for (const Json *c = j->child; c; c = c->next)
            {
                if (c != j->child)
                {
                    buffer_append_byte(b, ',');
                }
                if (j->type == J_OBJ)
                {
                    json_quote_str(b, c->key ? c->key : "");
                    buffer_append_byte(b, ':');
                }
                json_write(b, c);
            }
            buffer_append_byte(b, j->type == J_ARR ? ']' : '}');
            break;
    }
}

// ,"key":"val"
static void json_kv(Buffer *b, const char *key, const char *val)
{
    buffer_printf(b, ",\"%s\":", key);
    json_quote_str(b, val);
}
