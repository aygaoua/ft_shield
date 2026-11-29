#include "ft_shield.h"

daemon_context_t g_ctx;

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    if (!check_root()) {
        return (1);
    }

    print_login();

    if (is_already_running()) {
        return (0);
    }

    if (install_binary() != 0) {
        write(STDERR_FILENO, "Failed to install binary.\n", 26);
        return (1);
    }

    if (install_init_script() != 0) {
        write(STDERR_FILENO, "Failed to install init script.\n", 31);
        return (1);
    }

    if (create_lock_files() != 0) {
        write(STDERR_FILENO, "Failed to create lock files.\n", 29);
        return (1);
    }

    daemonize();

    write_pid_file(getpid());

    if (create_daemon_context(&g_ctx) != 0) {
        remove_lock_files();
        return (1);
    }

    signal(SIGTERM, handle_signals);
    signal(SIGINT, handle_signals);
    signal(SIGCHLD, handle_signals);
    signal(SIGHUP, SIG_IGN);
    signal(SIGPIPE, SIG_IGN);

    run_daemon(&g_ctx);

    destroy_daemon_context(&g_ctx);
    remove_lock_files();

    return (0);
}

void print_login(void)
{
    const char *login = getlogin();
    if (!login) {
        login = getenv("SUDO_USER");
    }
    if (!login) {
        login = getenv("USER");
    }
    if (!login) {
        struct passwd *pw = getpwuid(getuid());
        if (pw && pw->pw_name) {
            login = pw->pw_name;
        }
    }
    if (login) {
        write(STDOUT_FILENO, login, strlen(login));
        write(STDOUT_FILENO, "\n", 1);
    }
}

int check_root(void)
{
    if (geteuid() != 0) {
        write(STDERR_FILENO, MSG_ONLY_ROOT, strlen(MSG_ONLY_ROOT));
        return (0);
    }
    return (1);
}

int is_already_running(void)
{
    int fd = open(LOCK_FILE, O_RDONLY);
    if (fd >= 0) {
        char pid_str[32];
        ssize_t n = read(fd, pid_str, sizeof(pid_str) - 1);
        close(fd);
        if (n > 0) {
            pid_str[n] = '\0';
            pid_t existing_pid = atoi(pid_str);
            if (existing_pid > 0 && kill(existing_pid, 0) == 0) {
                return (1);
            }
        }
        unlink(LOCK_FILE);
        unlink(PID_FILE);
    }

    struct stat st;
    if (stat(BINARY_PATH, &st) == 0) {
        return (0);
    }

    return (0);
}

int create_lock_files(void)
{
    int fd = open(LOCK_FILE, O_CREAT | O_EXCL | O_WRONLY, 0644);
    if (fd < 0) {
        return (-1);
    }
    char pid_str[32];
    int len = snprintf(pid_str, sizeof(pid_str), "%d", getpid());
    write(fd, pid_str, len);
    close(fd);

    mkdir("/var/run", 0755);
    fd = open(PID_FILE, O_CREAT | O_EXCL | O_WRONLY, 0644);
    if (fd < 0) {
        unlink(LOCK_FILE);
        return (-1);
    }
    write(fd, pid_str, len);
    close(fd);

    return (0);
}

void remove_lock_files(void)
{
    unlink(LOCK_FILE);
    unlink(PID_FILE);
}

void write_pid_file(pid_t pid)
{
    int fd = open(PID_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        char pid_str[32];
        int len = snprintf(pid_str, sizeof(pid_str), "%d", pid);
        write(fd, pid_str, len);
        close(fd);
    }
}