#include "ft_shield.h"

void daemonize(void)
{
    pid_t pid = fork();
    if (pid < 0) {
        exit(1);
    }
    if (pid > 0) {
        /* Parent: report the child's PID to systemd (Type=forking) then exit */
        write_pid_file(pid);
        exit(0);
    }

    if (setsid() < 0) {
        exit(1);
    }

    signal(SIGHUP, SIG_IGN);

    umask(0);
    chdir("/");

    for (int fd = sysconf(_SC_OPEN_MAX); fd >= 0; fd--) {
        close(fd);
    }

    open("/dev/null", O_RDONLY);
    open("/dev/null", O_WRONLY);
    open("/dev/null", O_WRONLY);
}

int create_daemon_context(daemon_context_t *ctx)
{
    memset(ctx, 0, sizeof(daemon_context_t));
    ctx->running = 1;
    ctx->reaper_needed = 0;
    ctx->shell_pty = -1;
    ctx->shell_pid = -1;

    for (int i = 0; i < MAX_CLIENTS; i++) {
        ctx->clients[i].fd = -1;
        ctx->clients[i].shell_fd = -1;
        ctx->clients[i].shell_pid = -1;
        ctx->clients[i].pty_master = -1;
        ctx->clients[i].state = STATE_WAIT_FIRST_PASS;
    }

    ctx->server_fd = setup_server_socket();
    if (ctx->server_fd < 0) {
        return (-1);
    }

    return (0);
}

void destroy_daemon_context(daemon_context_t *ctx)
{
    if (ctx->server_fd >= 0) {
        close(ctx->server_fd);
    }

    if (ctx->shell_pty >= 0) {
        close(ctx->shell_pty);
    }
    if (ctx->shell_pid > 0) {
        kill(ctx->shell_pid, SIGKILL);
        waitpid(ctx->shell_pid, NULL, 0);
    }

    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (ctx->clients[i].fd >= 0) {
            close(ctx->clients[i].fd);
        }
        if (ctx->clients[i].shell_fd >= 0) {
            close(ctx->clients[i].shell_fd);
        }
        if (ctx->clients[i].pty_master >= 0) {
            close(ctx->clients[i].pty_master);
        }
        if (ctx->clients[i].shell_pid > 0) {
            kill(ctx->clients[i].shell_pid, SIGKILL);
            waitpid(ctx->clients[i].shell_pid, NULL, 0);
        }
    }
}

int setup_server_socket(void)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return (-1);
    }

    int opt = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(FT_SHIELD_PORT);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return (-1);
    }

    if (listen(fd, MAX_CLIENTS) < 0) {
        close(fd);
        return (-1);
    }

    set_nonblocking(fd);

    return (fd);
}

void run_daemon(daemon_context_t *ctx)
{
    fd_set read_fds;
    fd_set write_fds;
    struct timeval tv;

    while (ctx->running) {
        if (ctx->reaper_needed) {
            reap_children();
            ctx->reaper_needed = 0;
        }

        FD_ZERO(&read_fds);
        FD_ZERO(&write_fds);

        FD_SET(ctx->server_fd, &read_fds);
        int max_fd = ctx->server_fd;

        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (ctx->clients[i].fd >= 0) {
                FD_SET(ctx->clients[i].fd, &read_fds);
                if (ctx->clients[i].fd > max_fd) {
                    max_fd = ctx->clients[i].fd;
                }
                // Monitor client's PTY if in shell mode (either claimed or global)
                if (ctx->clients[i].state == STATE_SHELL_MODE) {
                    int pty_to_monitor = -1;
                    if (ctx->clients[i].pty_master >= 0) {
                        pty_to_monitor = ctx->clients[i].pty_master;
                    } else if (ctx->shell_pty >= 0) {
                        pty_to_monitor = ctx->shell_pty;
                    }
                    if (pty_to_monitor >= 0) {
                        FD_SET(pty_to_monitor, &read_fds);
                        if (pty_to_monitor > max_fd) {
                            max_fd = pty_to_monitor;
                        }
                    }
                }
            }
        }

        tv.tv_sec = 1;
        tv.tv_usec = 0;

        int activity = select(max_fd + 1, &read_fds, &write_fds, NULL, &tv);
        if (activity < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }

        if (FD_ISSET(ctx->server_fd, &read_fds)) {
            accept_client(ctx);
        }

        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (ctx->clients[i].fd >= 0 && FD_ISSET(ctx->clients[i].fd, &read_fds)) {
                handle_client(ctx, i);
            }
            if (ctx->clients[i].state == STATE_SHELL_MODE) {
                int pty_to_check = -1;
                if (ctx->clients[i].pty_master >= 0) {
                    pty_to_check = ctx->clients[i].pty_master;
                } else if (ctx->shell_pty >= 0) {
                    pty_to_check = ctx->shell_pty;
                }
                if (pty_to_check >= 0 && FD_ISSET(pty_to_check, &read_fds)) {
                    handle_shell_io(&ctx->clients[i], pty_to_check);
                }
            }
        }
    }
}

void handle_signals(int sig)
{
    if (sig == SIGCHLD) {
        g_ctx.reaper_needed = 1;
        return; /* do not stop the daemon when a child (shell) exits */
    }
    g_ctx.running = 0;
    g_ctx.reaper_needed = 1;
}

void reap_children(void)
{
    int status;
    pid_t pid;

    while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
        // Check global shell_pid
        if (g_ctx.shell_pid == pid) {
            cleanup_shell(&g_ctx);
            continue;
        }
        // Check client shell_pids
        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (g_ctx.clients[i].shell_pid == pid) {
                // This shouldn't happen with new design, but keep for safety
                cleanup_shell(&g_ctx);
                break;
            }
        }
    }
}