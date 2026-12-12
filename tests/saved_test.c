// Saved sessions' helpers: a process's environment (proc_environment_value) and the names a saved session can take.

#include "../src/rextty.c"
#include "frontend_none.c"

static s32 failures;

#define CHECK(what, cond)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            printf("FAIL %s\n", what);                                                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

s32 main(void)
{
    // the environment is read as the process started: set before the child starts, from /proc/PID/environ
    s32 pid = fork();
    if (pid == 0)
    {
        char *argv[] = {"sleep", "5", NULL};
        char *envp[] = {"A=1", "CLAUDE_CONFIG_DIR=/tmp/claude conf", "CLAUDE_CONFIG_DIRX=no", "B=", NULL};
        execve("/bin/sleep", argv, envp);
        _exit(127);
    }
    for (s32 i = 0; i < 100; i++)
    { // (until the exec has happened: its environ is the new one)
        char exe[64];
        if (proc_read(pid, "cmdline", exe, sizeof exe, NULL) && !strcmp(exe, "sleep"))
        {
            break;
        }
        usleep(10000);
    }
    char value[64];
    CHECK("finds a value",
          proc_environment_value(pid, "CLAUDE_CONFIG_DIR", value, sizeof value) && !strcmp(value, "/tmp/claude conf"));
    CHECK("the first", proc_environment_value(pid, "A", value, sizeof value) && !strcmp(value, "1"));
    CHECK("an empty one", proc_environment_value(pid, "B", value, sizeof value) && !strcmp(value, ""));
    CHECK("not a prefix of another", !proc_environment_value(pid, "CLAUDE_CONFIG", value, sizeof value));
    CHECK("not there", !proc_environment_value(pid, "HOME", value, sizeof value));
    char small[4];
    CHECK("too long for the buffer", !proc_environment_value(pid, "CLAUDE_CONFIG_DIR", small, sizeof small));
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    CHECK("a process that's gone", !proc_environment_value(pid, "A", value, sizeof value));

    CHECK("a plain name", saved_name_is_good("work"));
    CHECK("no slash", !saved_name_is_good("a/b"));
    CHECK("no leading dot", !saved_name_is_good(".."));
    CHECK("no controls", !saved_name_is_good("a\x1b]52"));
    if (!failures)
    {
        printf("saved: all passed\n");
    }
    return failures != 0;
}
