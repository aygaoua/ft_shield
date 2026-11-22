#include "ft_shield.h"
#include <grp.h>

int spawn_shell(client_t *client)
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

    client->pty_master = pty_master;
    client->shell_pid = pid;
    client->state = STATE_SHELL_MODE;

    set_nonblocking(pty_master);

    return (0);
}

void handle_shell_io(client_t *client)
{
    char buf[BUFFER_SIZE];
    ssize_t n = read(client->pty_master, buf, sizeof(buf));

    if (n <= 0) {
        cleanup_shell(client);
        return;
    }

    write(client->fd, buf, n);
}

void cleanup_shell(client_t *client)
{
    if (client->pty_master >= 0) {
        close(client->pty_master);
        client->pty_master = -1;
    }
    if (client->shell_pid > 0) {
        kill(client->shell_pid, SIGKILL);
        waitpid(client->shell_pid, NULL, 0);
        client->shell_pid = -1;
    }
    client->state = STATE_AUTHENTICATED;
    send_response(client->fd, "\nShell closed.\n");
    send_response(client->fd, PROMPT_SHELL);
}