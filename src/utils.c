#include "ft_shield.h"

void safe_write(int fd, const void *buf, size_t count)
{
    const char *ptr = (const char *)buf;
    size_t remaining = count;

    while (remaining > 0) {
        ssize_t n = write(fd, ptr, remaining);
        if (n <= 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        ptr += n;
        remaining -= n;
    }
}

void safe_close(int fd)
{
    if (fd >= 0) {
        close(fd);
    }
}

int create_directory(const char *path, mode_t mode)
{
    struct stat st;
    if (stat(path, &st) == 0) {
        if (S_ISDIR(st.st_mode)) {
            return (0);
        }
        return (-1);
    }

    return (mkdir(path, mode));
}

void drop_privileges(uid_t uid, gid_t gid)
{
    if (setgid(gid) != 0 || setuid(uid) != 0) {
        exit(1);
    }
}

char *get_current_binary_path(void)
{
    static char path[4096];
    ssize_t len = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (len > 0) {
        path[len] = '\0';
        return (path);
    }
    return (NULL);
}

int is_process_running(pid_t pid)
{
    return (kill(pid, 0) == 0);
}

void setup_environment(void)
{
    clearenv();
    setenv("PATH", "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin", 1);
    setenv("TERM", "xterm-256color", 1);
}

long get_time_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (tv.tv_sec * 1000 + tv.tv_usec / 1000);
}