// Errors as values (errors.h): one waiting message, the first one recorded. rextty runs on one
// thread, so one is enough.

static struct
{
    bool waiting;
    char message[512];
} error_state;

static void fail(const char *format, ...)
{
    if (error_state.waiting)
    {
        return;
    }
    va_list args;
    va_start(args, format);
    vsnprintf(error_state.message, sizeof error_state.message, format, args);
    va_end(args);
    error_state.waiting = true;
}

static void prefix_error(const char *format, ...)
{
    if (!error_state.waiting)
    {
        return;
    }
    char prefix[128];
    va_list args;
    va_start(args, format);
    s32 length = vsnprintf(prefix, sizeof prefix, format, args);
    va_end(args);
    u64 prefix_length = length < 0 ? 0 : MIN((u64)length, sizeof prefix - 1);
    u64 kept = MIN(strlen(error_state.message), sizeof error_state.message - 1 - prefix_length);
    memmove(error_state.message + prefix_length, error_state.message, kept);
    memcpy(error_state.message, prefix, prefix_length);
    error_state.message[prefix_length + kept] = 0;
}

static bool error_names_in(const char *text, const char *name)
{
    u64 length = strlen(name);
    return !strncmp(text, name, length) && text[length] == ':' && text[length + 1] == ' ';
}

static bool error_names(const char *name)
{
    return error_state.waiting && error_names_in(error_state.message, name);
}

static const char *error_message(void)
{
    return error_state.waiting ? error_state.message : "";
}

static bool take_error(char *text, u64 size)
{
    if (!error_state.waiting)
    {
        if (size)
        {
            text[0] = 0;
        }
        return false;
    }
    copy_text(text, size, error_state.message);
    error_state.waiting = false;
    return true;
}

static void clear_error(void)
{
    error_state.waiting = false;
}
