# Library Functions Reference - ft_shield

This document catalogs all standard library and system calls used in the ft_shield project, organized by header file.

---

## `<unistd.h>` — POSIX Operating System API

| Function | Purpose | Used In |
|----------|---------|---------|
| `fork()` | Create child process (returns PID in parent, 0 in child) | `daemon.c`, `shell.c`, `daemonize()` |
| `forkpty()` | Fork + allocate pseudo-terminal pair (master/slave) | `shell.c:spawn_shell()` |
| `exec*()` / `execl()` | Replace process image with new program (`/bin/bash -i`) | `shell.c:spawn_shell()` |
| `_exit()` | Terminate child process immediately (no cleanup) | `shell.c:spawn_shell()` |
| `setsid()` | Create new session, become session leader (daemonize) | `daemon.c:daemonize()` |
| `chdir()` | Change working directory (to `/` for daemon) | `daemon.c:daemonize()`, `shell.c` |
| `getpid()` | Get current process ID | `main.c`, `single_instance.c` |
| `getuid()` / `geteuid()` | Get real/effective user ID (root check) | `main.c:check_root()`, `print_login()` |
| `setuid()` / `setgid()` | Set user/group ID (drop/assume root in shell) | `shell.c:spawn_shell()`, `utils.c:drop_privileges()` |
| `initgroups()` | Initialize supplementary group access list | `shell.c:spawn_shell()` |
| `umask()` | Set file creation mask (0 for daemon) | `daemon.c:daemonize()` |
| `close()` | Close file descriptor | Everywhere (cleanup, daemonize) |
| `read()` / `write()` | Raw I/O on file descriptors | Network, PTY, lock files |
| `open()` | Open file with flags (O_CREAT, O_EXCL, O_RDWR...) | Lock files, PID files, binary copy |
| `unlink()` | Remove file (lock/PID cleanup) | `main.c`, `single_instance.c` |
| `sysconf(_SC_OPEN_MAX)` | Get max open file descriptors | `daemon.c:daemonize()` |
| `isatty()` | Check if FD is a terminal | Not directly used (via forkpty) |
| `getlogin()` | Get login name of user controlling process | `main.c:print_login()` |
| `alarm()` / `pause()` | Not used | — |

---

## `<stdio.h>` — Standard I/O (FILE* streams)

| Function | Purpose | Used In |
|----------|---------|---------|
| `fopen()` / `fclose()` | Open/close file streams (binary copy, init script) | `persistence.c:install_binary()`, `install_init_script()` |
| `fread()` / `fwrite()` | Binary read/write for copying executable | `persistence.c:install_binary()` |
| `snprintf()` | Safe formatted string to buffer | Lock files, PID files, buffer handling |
| `printf` family | Not used (daemon silences stdout) | — |

---

## `<stdlib.h>` — Standard Library

| Function | Purpose | Used In |
|----------|---------|---------|
| `malloc()` / `free()` | Not used (fixed-size buffers) | — |
| `exit()` | Terminate process (parent after fork) | `daemon.c:daemonize()`, error paths |
| `atoi()` | String to integer (PID from lock file) | `main.c:is_already_running()` |
| `clearenv()` / `setenv()` | Clear/set environment for clean shell | `utils.c:setup_environment()`, `shell.c` |
| `strtol()` / `strtoul()` | Not used | — |

---

## `<string.h>` — String Manipulation

| Function | Purpose | Used In |
|----------|---------|---------|
| `memset()` | Zero-initialize structs (sockaddr, clients, flock) | Everywhere (init) |
| `strcpy()` / `strncpy()` | Copy strings (hash buffer) | `auth.c:hash_password()` |
| `strlen()` | String length (write exact bytes) | Network sends, `print_login()` |
| `strcmp()` / `strncmp()` | Compare strings (commands, passwords) | `network.c`, `auth.c` |
| `strerror()` | Not used directly (errno checked manually) | — |

---

## `<fcntl.h>` — File Control Operations

| Function | Purpose | Used In |
|----------|---------|---------|
| `fcntl(fd, F_GETFL/F_SETFL)` | Get/set file status flags (O_NONBLOCK) | `network.c:set_nonblocking()` |
| `fcntl(fd, F_SETLK/F_GETLK)` | File locking (single instance) | `single_instance.c` |
| `open()` flags: `O_RDONLY`, `O_WRONLY`, `O_RDWR`, `O_CREAT`, `O_EXCL`, `O_TRUNC`, `O_NONBLOCK` | File open modes | Lock files, binary copy, sockets |

---

## `<sys/socket.h>` — Socket API

| Function | Purpose | Used In |
|----------|---------|---------|
| `socket(AF_INET, SOCK_STREAM, 0)` | Create TCP socket | `daemon.c:setup_server_socket()` |
| `bind()` | Bind socket to address:port | `daemon.c:setup_server_socket()` |
| `listen()` | Mark socket as passive listener (backlog=3) | `daemon.c:setup_server_socket()` |
| `accept()` | Accept incoming connection | `network.c:accept_client()` |
| `setsockopt(SO_REUSEADDR, SO_REUSEPORT)` | Allow address/port reuse | `daemon.c:setup_server_socket()` |
| `send()` / `recv()` | Not used (using read/write on socket FD) | — |

---

## `<netinet/in.h>` & `<arpa/inet.h>` — Internet Addresses

| Function/Struct | Purpose | Used In |
|-----------------|---------|---------|
| `struct sockaddr_in` | IPv4 socket address (sin_family, sin_port, sin_addr) | `daemon.c`, `network.c` |
| `htons()` | Host-to-network short (port 4242) | `daemon.c:setup_server_socket()` |
| `INADDR_ANY` | Bind to all interfaces (0.0.0.0) | `daemon.c` |
| `inet_ntoa()` / `inet_ntop()` | Not used (logging client IP omitted) | — |

---

## `<sys/select.h>` — I/O Multiplexing

| Function/Macro | Purpose | Used In |
|----------------|---------|---------|
| `select()` | Monitor multiple FDs (server, clients, PTYs) | `daemon.c:run_daemon()` |
| `FD_ZERO()` / `FD_SET()` / `FD_ISSET()` | Manipulate fd_set | `daemon.c:run_daemon()` |
| `struct timeval` | Timeout (1 sec granularity) | `daemon.c:run_daemon()` |

---

## `<sys/wait.h>` — Process Wait

| Function | Purpose | Used In |
|----------|---------|---------|
| `waitpid(pid, &status, WNOHANG)` | Reap zombie children non-blocking | `daemon.c:reap_children()` |
| `WIFEXITED()` / `WEXITSTATUS()` | Not used (only checking PID match) | — |

---

## `<signal.h>` — Signal Handling

| Function | Purpose | Used In |
|----------|---------|---------|
| `signal(SIGTERM, handler)` | Graceful shutdown | `main.c` |
| `signal(SIGINT, handler)` | Ctrl+C handling | `main.c` |
| `signal(SIGCHLD, handler)` | Child termination notification | `main.c` |
| `signal(SIGHUP, SIG_IGN)` | Ignore hangup (daemon) | `daemon.c:daemonize()`, `main.c` |
| `signal(SIGPIPE, SIG_IGN)` | Ignore broken pipe | `main.c` |
| `kill(pid, sig)` | Send signal (check process exists, terminate) | `main.c:is_already_running()`, `cleanup_shell()`, `reap_children()` |

---

## `<sys/stat.h>` — File Status

| Function/Macro | Purpose | Used In |
|----------------|---------|---------|
| `stat()` / `fstat()` | Check file existence (binary, lock) | `main.c:is_already_running()`, `persistence.c` |
| `S_ISDIR()` | Check if directory exists | `utils.c:create_directory()` |
| `mkdir()` | Create directories (/var/run) | `main.c:create_lock_files()`, `utils.c` |
| `chmod()` | Set permissions (0755 for binary/init) | `persistence.c`, `main.c` |
| Mode constants: `S_IRUSR`, `S_IWUSR`, etc. | Permission bits | — |

---

## `<sys/types.h>` — System Data Types

| Type | Purpose |
|------|---------|
| `pid_t` | Process ID |
| `uid_t` / `gid_t` | User/Group ID |
| `mode_t` | File mode |
| `size_t` / `ssize_t` | Sizes |
| `off_t` | File offset |
| `time_t` | Time (last_activity) |

---

## `<sys/time.h>` & `<time.h>` — Time

| Function/Struct | Purpose | Used In |
|-----------------|---------|---------|
| `gettimeofday()` | Microsecond timestamp | `utils.c:get_time_ms()` |
| `time()` | Second-resolution timestamp (client activity) | `network.c:handle_client()` |
| `struct timeval` | Select timeout | `daemon.c:run_daemon()` |

---

## `<sys/resource.h>` — Resource Limits

| Function | Purpose | Used In |
|----------|---------|---------|
| `getrlimit()` / `setrlimit()` | Not directly used | — |
| `sysconf(_SC_OPEN_MAX)` | Max open files (via unistd.h) | `daemon.c:daemonize()` |

---

## `<pwd.h>` — Password Database

| Function | Purpose | Used In |
|----------|---------|---------|
| `getpwuid(uid)` | Get passwd struct by UID (root's home, shell) | `main.c:print_login()`, `shell.c:spawn_shell()` |
| `struct passwd` | pw_name, pw_uid, pw_gid, pw_dir, pw_shell | `shell.c:spawn_shell()` |

---

## `<grp.h>` — Group Database

| Function | Purpose | Used In |
|----------|---------|---------|
| `initgroups(user, gid)` | Initialize supplementary groups | `shell.c:spawn_shell()` |

---

## `<crypt.h>` — Cryptography (Password Hashing)

| Function | Purpose | Used In |
|----------|---------|---------|
| `crypt(key, salt)` | Hash password with salt (SHA-512 `$6$`) | `auth.c:hash_password()`, `verify_password()` |
| Salt format: `$6$rounds=N$salt$` | Algorithm ID, optional rounds, salt | `ft_shield.h` defines |

---

## `<pty.h>` — Pseudo-Terminal

| Function | Purpose | Used In |
|----------|---------|---------|
| `forkpty(&master, NULL, NULL, NULL)` | Fork + allocate PTY pair | `shell.c:spawn_shell()` |
| Master FD | Used for shell I/O (read output, write input) | `shell.c`, `network.c` |

---

## `<termios.h>` — Terminal I/O Control

| Function | Purpose | Used In |
|----------|---------|---------|
| `ioctl(fd, TIOCSCTTY, 0)` | Make PTY controlling terminal | `shell.c:spawn_shell()` |
| `tcgetattr()` / `tcsetattr()` | Not used (raw PTY mode) | — |

---

## `<netdb.h>` — Network Database

| Function | Purpose | Used In |
|----------|---------|---------|
| `getaddrinfo()` / `getnameinfo()` | Not used (hardcoded sockaddr_in) | — |

---

## `<dirent.h>` — Directory Entries

| Function | Purpose | Used In |
|----------|---------|---------|
| `opendir()` / `readdir()` / `closedir()` | Not used | — |

---

## `<errno.h>` — Error Numbers

| Variable | Purpose | Used In |
|----------|---------|---------|
| `errno` | Check error after syscalls (EINTR, EAGAIN, EEXIST...) | `utils.c:safe_write()`, `network.c:set_nonblocking()`, `main.c:create_lock_files()` |

---

## `<ctype.h>` — Character Classification

| Function | Purpose | Used In |
|----------|---------|---------|
| `isdigit()` / `isalpha()` / etc. | Not directly used | — |

---

## Summary: Critical Paths

| Feature | Key Library Functions |
|---------|----------------------|
| **Daemonization** | `fork()`, `setsid()`, `chdir()`, `close()`, `umask()`, `signal()` |
| **Single Instance** | `open(O_EXCL)`, `fcntl(F_SETLK)`, `kill(pid, 0)` |
| **Persistence** | `readlink(/proc/self/exe)`, `fopen/fread/fwrite`, `chmod`, `stat` |
| **Network Server** | `socket()`, `bind()`, `listen()`, `accept()`, `select()`, `FD_*` |
| **Authentication** | `crypt()`, `strcmp()` (on hash) |
| **Root Shell** | `forkpty()`, `execl(/bin/bash)`, `setuid(0)`, `initgroups()`, `ioctl(TIOCSCTTY)` |
| **Shell I/O** | `select()` (pty_master + client_fd), `read()/write()` |
| **Cleanup** | `waitpid(WNOHANG)`, `kill(SIGKILL)`, `close()`, `unlink()` |

---

## Compilation Requirements

```makefile
CC = gcc
CFLAGS = -Wall -Wextra -Werror -std=c99 -Iinclude
LDFLAGS = -lcrypt        # Required for crypt()
```

**Libraries linked:**
- `libc` (implicit) — all POSIX functions
- `lcrypt` — `crypt()` for password hashing

No external dependencies beyond standard Linux/POSIX C library.