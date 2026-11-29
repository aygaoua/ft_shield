#ifndef FT_SHIELD_H
#define FT_SHIELD_H

#define _GNU_SOURCE
#define _DEFAULT_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <sys/select.h>
#include <sys/time.h>
#include <sys/resource.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <pwd.h>
#include <errno.h>
#include <ctype.h>
#include <termios.h>
#include <pty.h>
#include <crypt.h>
#include <dirent.h>
#include <time.h>

#define FT_SHIELD_PORT 4242
#define MAX_CLIENTS 3
#define BUFFER_SIZE 4096
#define PID_FILE "/var/run/ft_shield.pid"
#define LOCK_FILE "/var/lock/ft_shield.lock"
#define BINARY_PATH "/bin/ft_shield"
#define INIT_SCRIPT_PATH "/etc/init.d/ft_shield"
#define SERVICE_NAME "ft_shield"

#define PASSWORD_HASH "$6$FT_SHIELD_SALT$5YvT7K9mN2pQ3rR6sT8uV1wX4yZ7aB0cD3eF6gH9iJ2kL5mN8oP1qR4sT7uV0wX3yZ"
#define PASSWORD_STEP1_HASH "$6$FT_SHIELD_SALT$rIpCfDPhV25aIS3EzVxbIlywmyG3n1L7xYJhf6FeAd6dZRtjHNFdz0.tFTdETTCaaOYexGrqn/Vhb0FoKBPqf1"
#define PASSWORD_STEP2_HASH "$6$FT_SHIELD_SALT$b2pttssfmmGhPXeO74/6dE8DX1AbZKI9CEOk/jOdjhCM.KK.iddWhQu1nbnycsQxH7UhW774wpzX7HYdFOEu4/"

#define CMD_HELP "?"
#define CMD_SHELL "shell"
#define CMD_EXIT "exit"
#define CMD_QUIT "quit"

#define PROMPT_KEYCODE "Keycode: "
#define PROMPT_SHELL "$> "
#define MSG_WELCOME "ft_shield daemon v1.0\n"
#define MSG_AUTH_SUCCESS "Authentication successful.\n"
#define MSG_AUTH_FAILED "Authentication failed.\n"
#define MSG_SPAWNING_SHELL "Spawning shell on port 4242\n"
#define MSG_HELP "? show help\nshell Spawn remote shell on 4242\n"
#define MSG_ONLY_ROOT "This program must be run as root.\n"
#define MSG_ALREADY_RUNNING "ft_shield is already running.\n"
#define MSG_INSTALLING "Installing ft_shield...\n"
#define MSG_DAEMON_STARTED "ft_shield daemon started.\n"

typedef enum {
    STATE_WAIT_FIRST_PASS = 0,
    STATE_WAIT_SECOND_PASS = 1,
    STATE_AUTHENTICATED = 2,
    STATE_SHELL_MODE = 3
} client_state_t;

typedef struct {
    int fd;
    struct sockaddr_in addr;
    client_state_t state;
    char buffer[BUFFER_SIZE];
    int buffer_len;
    int shell_fd;
    pid_t shell_pid;
    int pty_master;
    time_t last_activity;
} client_t;

typedef struct {
    int server_fd;
    client_t clients[MAX_CLIENTS];
    int client_count;
    pid_t daemon_pid;
    volatile sig_atomic_t running;
    volatile sig_atomic_t reaper_needed;
    int shell_pty;
    pid_t shell_pid;
} daemon_context_t;

void daemonize(void);
int create_daemon_context(daemon_context_t *ctx);
void destroy_daemon_context(daemon_context_t *ctx);
int setup_server_socket(void);
void run_daemon(daemon_context_t *ctx);
void handle_signals(int sig);
void reap_children(void);
int accept_client(daemon_context_t *ctx);
void handle_client(daemon_context_t *ctx, int client_index);
void remove_client(daemon_context_t *ctx, int client_index);
int authenticate_client(client_t *client, const char *input);
void send_response(int fd, const char *msg);
int check_root(void);
int is_already_running(void);
int create_lock_files(void);
void remove_lock_files(void);
void write_pid_file(pid_t pid);
int install_binary(void);
int install_init_script(void);
int uninstall_init_script(void);
int ensure_service_auto_start(void);
void print_login(void);
char *hash_password(const char *password);
int verify_password(const char *password, const char *hash);
int spawn_shell(daemon_context_t *ctx);
void handle_shell_io(client_t *client, int shell_pty);
void cleanup_shell(daemon_context_t *ctx);
void set_nonblocking(int fd);
int read_line(int fd, char *buf, size_t maxlen);
void strip_newline(char *str);
int wait_for_connection(int fd, int timeout_sec);
int run_install_mode(void);
int run_daemon_mode(void);
int is_installed_mode(void);

extern daemon_context_t g_ctx;

#endif