#include "ft_shield.h"
#include <grp.h>

int spawn_shell(daemon_context_t *ctx)
{
    int pty_master;
    pid_t pid = forkpty(&pty_master, NULL, NULL, NULL);

    if (pid < 0) {
        return (-1);
    }

    if (pid == 0) {
        setsid();
        ioctl(STDIN_FILENO, TIOCSCTTY, 0);

        struct passwd *pw = getpwuid(0);
        if (pw) {
            setgid(pw->pw_gid);
            initgroups(pw->pw_name, pw->pw_gid);
            setuid(pw->pw_uid);
            chdir(pw->pw_dir);
            setenv("HOME", pw->pw_dir, 1);
            setenv("SHELL", pw->pw_shell, 1);
            setenv("USER", pw->pw_name, 1);
            setenv("LOGNAME", pw->pw_name, 1);
        }

        execl("/bin/bash", "bash", "-i", NULL);
        execl("/bin/sh", "sh", "-i", NULL);
        _exit(1);
    }

    ctx->shell_pty = pty_master;
    ctx->shell_pid = pid;

    set_nonblocking(pty_master);

    return (0);
}

void handle_shell_io(client_t *client, int shell_pty)
{
    char buf[BUFFER_SIZE];
    ssize_t n = read(shell_pty, buf, sizeof(buf));

    if (n <= 0) {
        // Shell closed, notify client and return to authenticated state
        send_response(client->fd, "\nShell closed.\n");
        send_response(client->fd, PROMPT_SHELL);
        client->state = STATE_AUTHENTICATED;
        client->pty_master = -1;
        return;
    }

    write(client->fd, buf, n);
}

void cleanup_shell(daemon_context_t *ctx)
{
    if (ctx->shell_pty >= 0) {
        close(ctx->shell_pty);
        ctx->shell_pty = -1;
    }
    if (ctx->shell_pid > 0) {
        kill(ctx->shell_pid, SIGKILL);
        waitpid(ctx->shell_pid, NULL, 0);
        ctx->shell_pid = -1;
    }
}