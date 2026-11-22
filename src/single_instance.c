#include "ft_shield.h"

static int g_lock_fd = -1;

int acquire_single_instance_lock(void)
{
    g_lock_fd = open(LOCK_FILE, O_CREAT | O_RDWR, 0644);
    if (g_lock_fd < 0) {
        return (0);
    }

    struct flock fl;
    memset(&fl, 0, sizeof(fl));
    fl.l_type = F_WRLCK;
    fl.l_whence = SEEK_SET;
    fl.l_start = 0;
    fl.l_len = 0;

    if (fcntl(g_lock_fd, F_SETLK, &fl) < 0) {
        close(g_lock_fd);
        g_lock_fd = -1;
        return (0);
    }

    ftruncate(g_lock_fd, 0);
    char pid_str[32];
    int len = snprintf(pid_str, sizeof(pid_str), "%d", getpid());
    write(g_lock_fd, pid_str, len);

    return (1);
}

void release_single_instance_lock(void)
{
    if (g_lock_fd >= 0) {
        struct flock fl;
        memset(&fl, 0, sizeof(fl));
        fl.l_type = F_UNLCK;
        fl.l_whence = SEEK_SET;
        fl.l_start = 0;
        fl.l_len = 0;
        fcntl(g_lock_fd, F_SETLK, &fl);
        close(g_lock_fd);
        g_lock_fd = -1;
    }
    unlink(LOCK_FILE);
    unlink(PID_FILE);
}

int check_single_instance(void)
{
    int fd = open(LOCK_FILE, O_RDONLY);
    if (fd < 0) {
        return (0);
    }

    struct flock fl;
    memset(&fl, 0, sizeof(fl));
    fl.l_type = F_WRLCK;
    fl.l_whence = SEEK_SET;
    fl.l_start = 0;
    fl.l_len = 0;

    int result = fcntl(fd, F_GETLK, &fl);
    close(fd);

    if (result < 0) {
        return (0);
    }

    if (fl.l_type != F_UNLCK) {
        if (fl.l_pid > 0 && kill(fl.l_pid, 0) == 0) {
            return (1);
        }
    }

    return (0);
}