#include "ft_shield.h"

daemon_context_t g_ctx;

int is_installed_mode(void)
{
    char current_path[4096];
    ssize_t len = readlink("/proc/self/exe", current_path, sizeof(current_path) - 1);
    if (len <= 0) {
        return (1);
    }
    current_path[len] = '\0';
    if (strcmp(current_path, BINARY_PATH) == 0) {
        return (0);
    }
    /* Resolve symlinks (e.g. /bin -> /usr/bin) before comparing paths */
    {
        char real_current[4096];
        char real_binary[4096];
        if (realpath(current_path, real_current) && realpath(BINARY_PATH, real_binary)) {
            if (strcmp(real_current, real_binary) == 0) {
                return (0);
            }
        }
    }
    return (1);
}

static int start_service(void)
{
    int ret = -1;
    int i;

    if (access("/bin/systemctl", X_OK) == 0 || access("/usr/bin/systemctl", X_OK) == 0) {
        for (i = 0; i < 3; i++) {
            ret = system("systemctl start ft_shield >/dev/null 2>&1");
            if (ret == 0) {
                return (0);
            }
            usleep(500000); /* wait 0.5s for systemd to converge */
        }
    }
    if (access("/usr/sbin/service", X_OK) == 0) {
        ret = system("service ft_shield start >/dev/null 2>&1");
        if (ret == 0) {
            return (0);
        }
    }
    return (-1);
}

int run_daemon_mode(void)
{
    if (!check_root()) {
        return (1);
    }

    if (is_already_running()) {
        return (0);
    }

    if (create_lock_files() != 0) {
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

int run_install_mode(void)
{
    if (!check_root()) {
        return (1);
    }

    print_login();

    if (is_already_running()) {
        write(STDOUT_FILENO, "ft_shield is already running.\n", 30);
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

    /* Ensure the service starts automatically on boot */
    ensure_service_auto_start();

    write(STDOUT_FILENO, "Starting ft_shield service...\n", 30);
    if (start_service() != 0) {
        write(STDERR_FILENO, "Warning: Could not start service automatically.\n", 47);
        write(STDOUT_FILENO, "Run 'service ft_shield start' manually.\n", 39);
    } else {
        write(STDOUT_FILENO, "Service started successfully.\n", 30);
    }

    return (0);
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    if (is_installed_mode()) {
        return (run_install_mode());
    }
    return (run_daemon_mode());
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
    int fd = open(PID_FILE, O_RDONLY);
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
        unlink(PID_FILE);
        unlink(LOCK_FILE);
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

    /* PID_FILE is intentionally not written here: it must hold the daemon's
     * (child) PID, which is written after the fork in daemonize() so that
     * systemd (Type=forking) sees a live process when the parent exits. */
    (void)mkdir("/var/run", 0755);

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
    fd = open(LOCK_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        char pid_str[32];
        int len = snprintf(pid_str, sizeof(pid_str), "%d", pid);
        write(fd, pid_str, len);
        close(fd);
    }
}