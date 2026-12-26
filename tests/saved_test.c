// Saved sessions' helpers: a process's environment (proc_environment_value) and the names a saved session can take.

#include "../src/rextty.c"
#include "frontend_none.c"

// a shell block's options, as Rex gets them (the caller frees the tree)
static Json *block_options(const char *program)
{
    Buffer b = {0};
    shell_block(&b, "/usr", program);
    Json *block = json_parse((char *)b.p, b.len);
    buffer_free(&b);
    return block;
}

// What Rex keeps of a shell, to start it again after a restart, is its shell and its environment, not its command
// (it drops "shell" too where that is "none", or beside "args").
static void expect_shells_rex_brings_back(void)
{
    char data[] = "/tmp/rextty-saved-XXXXXX", path[300];
    if (!mkdtemp(data))
    {
        die("no folder");
    }
    setenv("XDG_DATA_HOME", data, 1);
    options_default();
    static const char *const shells[] = {"/usr/bin/zsh", "/bin/bash", "/usr/bin/fish"};
    for (u64 i = 0; i < array_count(shells); i++)
    {
        for (s32 program = 0; program < 2; program++)
        {
            copy_text(app.opt.shell, sizeof app.opt.shell, shells[i]);
            setenv("ZDOTDIR", "/home/me/z", 1);
            Json *block = block_options(program ? "make" : NULL);
            const Json *sent = json_get(block, "options"), *env = json_get(sent, "env");
            CHECK("the shell is named", !strcmp(json_get_str(sent, "shell", ""), shells[i]));
            CHECK("its folder", !strcmp(json_get_str(sent, "cwd", ""), "/usr"));
            CHECK("zsh's integration is in its environment", (env != NULL) == (i == 0));
            CHECK("the user's ZDOTDIR", i || !strcmp(json_get_str(env, "REXTTY_ZSH_ZDOTDIR", ""), "/home/me/z"));
            CHECK("a command only for a program, and bash's startup file",
                  (json_get(sent, "command") != NULL) == (program || i == 1));
            json_free(block);
        }
    }
    unsetenv("ZDOTDIR");
    copy_text(app.opt.shell, sizeof app.opt.shell, shells[0]);
    Json *block = block_options(NULL);
    const Json *own = json_get(json_get(json_get(block, "options"), "env"), "REXTTY_ZSH_ZDOTDIR");
    CHECK("no ZDOTDIR: null", own && own->type == J_NULL);
    json_free(block);
    app.opt.shell[0] = 0;
    static const char *const files[] = {"zsh/.zshenv", "zsh", "bash-startup.bash", ""};
    for (u64 i = 0; i < array_count(files); i++)
    {
        snprintf(path, sizeof path, "%s/rextty/%s", data, files[i]);
        remove(path);
    }
    remove(data);
}

s32 main(void)
{
    expect_shells_rex_brings_back();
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
