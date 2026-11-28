#include "ft_shield.h"

int accept_client(daemon_context_t *ctx)
{
    struct sockaddr_in addr;
    socklen_t addrlen = sizeof(addr);
    int client_fd = accept(ctx->server_fd, (struct sockaddr *)&addr, &addrlen);
    if (client_fd < 0) {
        return (-1);
    }

    if (ctx->client_count >= MAX_CLIENTS) {
        send_response(client_fd, "Error: Maximum connections (3) reached.\n");
        close(client_fd);
        return (-1);
    }

    set_nonblocking(client_fd);

    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (ctx->clients[i].fd < 0) {
            ctx->clients[i].fd = client_fd;
            ctx->clients[i].addr = addr;
            ctx->clients[i].buffer_len = 0;
            ctx->clients[i].shell_fd = -1;
            ctx->clients[i].shell_pid = -1;
            ctx->clients[i].pty_master = -1;
            ctx->clients[i].last_activity = time(NULL);
            ctx->client_count++;

            // Check if there's a spawned shell waiting for a connection
            if (ctx->shell_pty >= 0 && ctx->shell_pid > 0) {
                // This client gets the shell directly - no authentication needed
                ctx->clients[i].state = STATE_SHELL_MODE;
                ctx->clients[i].pty_master = ctx->shell_pty;
                
                // Clear the global shell since it's now claimed
                ctx->shell_pty = -1;
                ctx->shell_pid = -1;
            } else {
                // Normal authentication flow
                ctx->clients[i].state = STATE_WAIT_FIRST_PASS;
                send_response(client_fd, MSG_WELCOME);
                send_response(client_fd, PROMPT_KEYCODE);
            }
            break;
        }
    }

    return (0);
}

void handle_client(daemon_context_t *ctx, int client_index)
{
    client_t *client = &ctx->clients[client_index];
    char buf[BUFFER_SIZE];
    ssize_t n = read(client->fd, buf, sizeof(buf) - 1);

    if (n <= 0) {
        // Client disconnected
        if (client->state == STATE_SHELL_MODE) {
            // Shell client disconnected - clean up global shell
            cleanup_shell(ctx);
        }
        remove_client(ctx, client_index);
        return;
    }

    buf[n] = '\0';
    client->last_activity = time(NULL);

    if (client->state == STATE_SHELL_MODE) {
        // Relay data between client and global shell PTY
        if (ctx->shell_pty >= 0) {
            write(ctx->shell_pty, buf, n);
        } else if (client->pty_master >= 0) {
            // Fallback for any client that might have its own PTY (shouldn't happen with new design)
            write(client->pty_master, buf, n);
        }
        return;
    }

    for (ssize_t i = 0; i < n; i++) {
        char c = buf[i];
        if (c == '\n' || c == '\r') {
            if (client->buffer_len > 0) {
                client->buffer[client->buffer_len] = '\0';
                strip_newline(client->buffer);

                client_state_t prev_state = client->state;
                int auth_result = authenticate_client(client, client->buffer);

                if (prev_state == STATE_WAIT_SECOND_PASS && client->state == STATE_AUTHENTICATED) {
                    send_response(client->fd, MSG_AUTH_SUCCESS);
                    send_response(client->fd, MSG_HELP);
                    send_response(client->fd, PROMPT_SHELL);
                } else if (client->state == STATE_AUTHENTICATED && auth_result) {
                    if (strcmp(client->buffer, CMD_HELP) == 0) {
                        send_response(client->fd, MSG_HELP);
                        send_response(client->fd, PROMPT_SHELL);
                    } else if (strcmp(client->buffer, CMD_SHELL) == 0) {
                        // Spawn shell globally - don't attach to this client
                        send_response(client->fd, MSG_SPAWNING_SHELL);
                        if (spawn_shell(ctx) == 0) {
                            // Client stays in STATE_AUTHENTICATED, returns to prompt
                            send_response(client->fd, PROMPT_SHELL);
                        } else {
                            send_response(client->fd, "Failed to spawn shell.\n");
                            send_response(client->fd, PROMPT_SHELL);
                        }
                    } else if (strcmp(client->buffer, CMD_EXIT) == 0 ||
                               strcmp(client->buffer, CMD_QUIT) == 0) {
                        remove_client(ctx, client_index);
                        return;
                    } else {
                        send_response(client->fd, "Unknown command. Type ? for help.\n");
                        send_response(client->fd, PROMPT_SHELL);
                    }
                }

                client->buffer_len = 0;
            } else if (client->state == STATE_WAIT_FIRST_PASS ||
                       client->state == STATE_WAIT_SECOND_PASS) {
                send_response(client->fd, PROMPT_KEYCODE);
            }
        } else if (client->buffer_len < BUFFER_SIZE - 1) {
            client->buffer[client->buffer_len++] = c;
        }
    }
}

void remove_client(daemon_context_t *ctx, int client_index)
{
    client_t *client = &ctx->clients[client_index];

    if (client->fd >= 0) {
        close(client->fd);
        client->fd = -1;
    }
    if (client->shell_fd >= 0) {
        close(client->shell_fd);
        client->shell_fd = -1;
    }
    if (client->pty_master >= 0) {
        close(client->pty_master);
        client->pty_master = -1;
    }
    if (client->shell_pid > 0) {
        kill(client->shell_pid, SIGKILL);
        waitpid(client->shell_pid, NULL, 0);
        client->shell_pid = -1;
    }

    client->state = STATE_WAIT_FIRST_PASS;
    client->buffer_len = 0;
    ctx->client_count--;
}

void send_response(int fd, const char *msg)
{
    if (fd >= 0 && msg) {
        write(fd, msg, strlen(msg));
    }
}

void set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
}

int read_line(int fd, char *buf, size_t maxlen)
{
    size_t i = 0;
    char c;
    while (i < maxlen - 1) {
        ssize_t n = read(fd, &c, 1);
        if (n <= 0) {
            return (-1);
        }
        if (c == '\n') {
            break;
        }
        buf[i++] = c;
    }
    buf[i] = '\0';
    return (i);
}

void strip_newline(char *str)
{
    size_t len = strlen(str);
    while (len > 0 && (str[len - 1] == '\n' || str[len - 1] == '\r')) {
        str[--len] = '\0';
    }
}

int wait_for_connection(int fd, int timeout_sec)
{
    fd_set fds;
    struct timeval tv;

    FD_ZERO(&fds);
    FD_SET(fd, &fds);
    tv.tv_sec = timeout_sec;
    tv.tv_usec = 0;

    return (select(fd + 1, &fds, NULL, NULL, &tv) > 0);
}