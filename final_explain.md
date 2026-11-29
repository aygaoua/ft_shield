# ft_shield — Code Review & Architecture Documentation

This document reviews and explains the complete `ft_shield` source code, its architecture, data structures, execution flow, and the systemd integration fixes applied during development.

---

## 1. Project Overview

`ft_shield` is a C-based background daemon that listens on TCP port **4242**. It implements a two-stage password authentication (using crypt hashes, never clear-text passwords), supports up to **3 simultaneous clients**, and provides an authenticated remote shell (root shell via PTY). The program is designed to be installed as a systemd service that starts automatically on boot.

## 2. Architecture

```
┌─────────────────────────────────────────────────────────────┐
│                         ft_shield                           │
├─────────────────────────────────────────────────────────────┤
│  main.c           │  Entry point: install mode vs daemon    │
│                   │  mode selection                           │
├─────────────────────────────────────────────────────────────┤
│  daemon.c         │  Daemonization, signal handling,          │
│                   │  main select() event loop                 │
├─────────────────────────────────────────────────────────────┤
│  network.c        │  TCP server socket, client accept/        │
│                   │  remove, I/O relay, nonblocking helpers   │
├─────────────────────────────────────────────────────────────┤
│  auth.c           │  Two-stage password verification          │
│                   │  (crypt hashes, no clear-text storage)    │
├─────────────────────────────────────────────────────────────┤
│  shell.c          │  PTY-based root shell spawning and I/O    │
├─────────────────────────────────────────────────────────────┤
│  persistence.c    │  Binary install, init script, systemd     │
│                   │  unit file, service enable/start          │
├─────────────────────────────────────────────────────────────┤
│  utils.c          │  Safe write/close, directory creation,    │
│                   │  privilege dropping, env setup            │
├─────────────────────────────────────────────────────────────┤
│  ft_shield.h      │  Central header: constants, structs,      │
│                   │  state machine, function prototypes       │
└─────────────────────────────────────────────────────────────┘
```

### 2.1 Execution Modes

The program decides its behavior based on where it is executed from:

| Path of executable | Mode | Behavior |
|---|---|---|
| Any path other than `/bin/ft_shield` | **Install mode** (`run_install_mode`) | Copies itself to `/bin/ft_shield`, installs the init script + systemd unit, enables auto-start on boot, and starts the service. Prints only the current user's login to stdout. |
| `/bin/ft_shield` | **Daemon mode** (`run_daemon_mode`) | Runs as the background daemon: daemonizes, writes PID file, binds to port 4242, and enters the select() event loop. |

`is_installed_mode()` resolves symlinks via `realpath()` before comparing, so `/bin/ft_shield` and `/usr/bin/ft_shield` (when `/bin` is a symlink to `/usr/bin`) are treated identically.

### 2.2 Client State Machine

Each connected client progresses through the following states (defined in `ft_shield.h`):

| State | Meaning |
|---|---|
| `STATE_WAIT_FIRST_PASS` | Waiting for the first password stage |
| `STATE_WAIT_SECOND_PASS` | Waiting for the second password stage |
| `STATE_AUTHENTICATED` | Authenticated; awaiting commands (`?`, `shell`, `exit`) |
| `STATE_SHELL_MODE` | Connected to an active root shell PTY |

### 2.3 Authentication Flow (Two-Stage)

Passwords are **never stored in clear text**. They are stored as SHA-512 crypt hashes (`$6$...`) in `ft_shield.h`:

```
PASSWORD_STEP1_HASH   → first-stage password
PASSWORD_STEP2_HASH   → second-stage password
```

The client must provide both passwords in sequence:

1. Client sends first password → compared against `PASSWORD_STEP1_HASH` via `crypt()`.
2. If correct → state advances to `STATE_WAIT_SECOND_PASS`.
3. Client sends second password → compared against `PASSWORD_STEP2_HASH`.
4. If correct → state advances to `STATE_AUTHENTICATED`.

If either stage fails, the client returns to `STATE_WAIT_FIRST_PASS`.

### 2.4 Command Handling (Authenticated State)

Once authenticated, the client can send:

| Command | Action |
|---|---|
| `?` | Show help message |
| `shell` | Spawn a root shell via PTY (global shell, attachable by a client) |
| `exit` / `quit` | Disconnect the client |
| (other) | "Unknown command" message |

The shell uses `forkpty()` to create a pseudo-terminal running `/bin/bash -i` (or `/bin/sh`) with root privileges (setuid to root). Shell I/O is relayed between the client socket and the PTY master.

---

## 3. File-by-File Review

### 3.1 `include/ft_shield.h`

Central header. Defines:
- **Constants**: `FT_SHIELD_PORT 4242`, `MAX_CLIENTS 3`, `BUFFER_SIZE 4096`, `PID_FILE`, `LOCK_FILE`, `BINARY_PATH "/bin/ft_shield"`, password hashes, command strings, messages.
- **`client_state_t`**: enum for the 4 client states.
- **`client_t`**: per-client state (socket fd, address, buffer, auth state, shell fd/pid, PTY master, last activity).
- **`daemon_context_t`**: global daemon state (server socket, client array, running flag, shell PTY/PID).
- **Function prototypes** for all modules.

### 3.2 `src/main.c`

Entry point. Contains:

- **`is_installed_mode()`** — compares `readlink("/proc/self/exe")` against `BINARY_PATH`, with `realpath()` symlink resolution so `/bin`↔`/usr/bin` symlinks are handled correctly.
- **`run_install_mode()`** — installs the binary to `/bin/ft_shield`, installs the init script + systemd unit, enables auto-start on boot, and starts the service. Prints **only the login** to stdout (per project requirements); errors go to stderr.
- **`run_daemon_mode()`** — daemon entry: checks root, creates lock files, daemonizes, writes PID file, sets up the server socket, and runs the event loop.
- **`main()`** — selects install vs daemon mode based on `is_installed_mode()`.
- **`start_service()`** — tries `systemctl start` (3 retries with 0.5s delay) then falls back to `service start`. Checks both `/bin/systemctl` and `/usr/bin/systemctl`.
- Helper functions: `check_root()`, `is_already_running()`, `create_lock_files()`, `remove_lock_files()`, `write_pid_file()`, `print_login()`.

### 3.3 `src/daemon.c`

Core daemon logic:

- **`daemonize()`** — performs a **single fork** (correct for systemd `Type=forking`). The parent writes the child's PID to `PIDFile` and exits; the child calls `setsid()`, closes all file descriptors, redirects std streams to `/dev/null`, and continues as the daemon.
- **`handle_signals()`** — handles `SIGTERM`/`SIGINT` (sets `running = 0` to stop the daemon) and `SIGCHLD` (sets `reaper_needed = 1` only, **does not** stop the daemon — this prevents a exiting remote shell from killing the entire daemon).
- **`run_daemon()`** — main event loop using `select()` with a 1-second timeout. Monitors the server socket for new connections and client PTYs/sockets for data. Relays data between clients and shell PTYs.
- **`create_daemon_context()`** / **`destroy_daemon_context()`** — initialize and clean up the daemon state.
- **`setup_server_socket()`** — creates, binds, and listens on TCP port 4242 with `SO_REUSEADDR`/`SO_REUSEPORT` and nonblocking mode.
- **`reap_children()`** — reaps exited shell processes via `waitpid(WNOHANG)`.

### 3.4 `src/network.c`

Networking logic:

- **`accept_client()`** — accepts a new connection, enforces the `MAX_CLIENTS (3)` limit (sends an error to the client if full), sets the socket nonblocking, and initializes the client entry. If a shell is already spawned globally (`ctx->shell_pty >= 0`), the new client is attached directly to shell mode without authentication.
- **`handle_client()`** — reads client data. In shell mode, relays data to the PTY. In auth states, buffers input line-by-line and calls `authenticate_client()`. Handles commands (`?`, `shell`, `exit`, `quit`) once authenticated.
- **`remove_client()`** — closes client fd, PTY, kills the shell process, decrements client count.
- **`send_response()`**, **`set_nonblocking()`**, **`read_line()`**, **`strip_newline()`**, **`wait_for_connection()`** — networking utilities.

### 3.5 `src/auth.c`

Authentication logic:

- **`authenticate_client()`** — two-stage password verification using `crypt()` against the stored hashes.
- **`hash_password()`** — generates a crypt hash (SHA-512 with `$6$FT_SHIELD_SALT$`).
- **`verify_password()`** — compares `crypt(password, hash)` against the stored hash.

### 3.6 `src/shell.c`

Shell spawning and PTY handling:

- **`spawn_shell()`** — uses `forkpty()` to create a PTY and runs `/bin/bash -i` (or `/bin/sh`) with root privileges (setuid/setgid to root, setsid, controlling terminal). Stores the PTY master fd and shell PID in the daemon context.
- **`handle_shell_io()`** — reads output from the PTY master and forwards it to the client. When the shell exits, returns the client to the authenticated state.
- **`cleanup_shell()`** — closes the PTY and kills the shell process.

### 3.7 `src/persistence.c`

Installation and service management:

- **`install_binary()`** — copies the running executable to `/bin/ft_shield` with `0755` permissions.
- **`install_init_script()`** — writes `/etc/init.d/ft_shield` (SysV init script) and `/etc/systemd/system/ft_shield.service` (systemd unit), then calls `enable_service()`.
- **`enable_service()`** — runs `systemctl enable` or `update-rc.d defaults` for boot auto-start.
- **`ensure_service_auto_start()`** — public wrapper around `enable_service()`.
- **`uninstall_init_script()`** — removes the init script and systemd unit.
- **`systemd_unit_content`** — the systemd unit file (`Type=forking`, `ExecStart=/bin/ft_shield`, `PIDFile=/var/run/ft_shield.pid`, `ExecStop=/bin/sh -c '/bin/kill $MAINPID 2>/dev/null || true'`).

### 3.8 `src/utils.c`

General utilities:

- **`safe_write()`** / **`safe_close()`** — robust write/close with EINTR handling.
- **`create_directory()`** — creates a directory if it does not exist.
- **`drop_privileges()`** — setuid/setgid.
- **`get_current_binary_path()`** — reads `/proc/self/exe`.
- **`is_process_running()`** — checks via `kill(pid, 0)`.
- **`setup_environment()`** — clears and sets a minimal environment.
- **`get_time_ms()`** — returns current time in milliseconds.

---

## 4. Build System (`Makefile`)

| Target | Description |
|---|---|
| `all` | Builds the `ft_shield` binary |
| `clean` | Removes `obj/` directory |
| `fclean` | Removes objects and binary |
| `re` | `fclean` + `all` |
| `uninstall` | Removes installed files (`/etc/init.d/ft_shield`, `/bin/ft_shield`, PID/lock files) |

The `install` rule was removed from the Makefile per project guidelines — installation is performed by the executable itself (`run_install_mode`), not by `make install`.

Build flags: `-Wall -Wextra -Werror -std=c99 -Iinclude -lcrypt`

---

## 5. systemd Service Integration

The service unit file (`/etc/systemd/system/ft_shield.service`):

```
[Unit]
Description=ft_shield trojan horse daemon
After=network.target

[Service]
Type=forking
ExecStart=/bin/ft_shield
PIDFile=/var/run/ft_shield.pid
ExecStop=/bin/sh -c '/bin/kill $MAINPID 2>/dev/null || true'

[Install]
WantedBy=multi-user.target
```

Key design points:
- **`Type=forking`**: systemd expects the daemon to fork and the parent to exit. The daemon writes the child's PID to `PIDFile` before the parent exits, so systemd tracks the correct process.
- **`ExecStop`**: Uses `/bin/sh -c '...'` so shell redirection (`2>/dev/null`) and `|| true` are interpreted correctly by the shell, not passed as literal arguments to `/bin/kill`.
- **`WantedBy=multi-user.target`**: starts automatically on boot.

## 6. Key Fixes Applied During Development

| Issue | Root Cause | Fix |
|---|---|---|
| Service shown as `inactive` | Double-fork in `daemonize()` caused the intermediate child (tracked by systemd) to exit, losing the tracked process | Single fork; parent writes child's PID to `PIDFile` then exits |
| Service shown as `failed` | `ExecStop=/bin/kill $MAINPID` failed when the main process already exited | Changed to `/bin/sh -c '/bin/kill $MAINPID 2>/dev/null || true'` |
| Daemon exited after shell session | `handle_signals()` set `running = 0` on `SIGCHLD` (shell exit), stopping the whole daemon | `SIGCHLD` only sets `reaper_needed`; only `SIGTERM`/`SIGINT` stop the daemon |
| `is_installed_mode()` mismatch | `readlink("/proc/self/exe")` returns real path (e.g. `/usr/bin/ft_shield`) not matching `BINARY_PATH` (`/bin/ft_shield`) when `/bin` is a symlink | Added `realpath()` symlink resolution before comparing |
| `systemctl` not found | `access("/bin/systemctl", X_OK)` failed because systemctl is at `/usr/bin/systemctl` | Check both `/bin/systemctl` and `/usr/bin/systemctl` |
| Extra stdout output | `run_install_mode()` printed service-start messages to stdout | Removed all non-login stdout output; only `print_login()` writes to stdout |

---

## 7. Security Notes

- Passwords are stored as crypt hashes (`$6$...` SHA-512), never in clear text.
- Authentication requires two sequential password stages.
- Maximum 3 simultaneous clients prevents resource exhaustion.
- The remote shell runs with root privileges (setuid to root) — this is by design for the project but represents significant risk in production.
- All network sockets are nonblocking; the daemon uses `select()` for multiplexing.
- No logging to stdout/stderr during daemon operation (daemon redirects all streams to `/dev/null`).

---

## 8. Validation Flow (per Project Correction Sheet)

1. Confirm port 4242 is **not** in LISTEN mode.
2. Launch the program as root: `sudo ./ft_shield` (from build directory).
3. The student's **login is printed to stdout**.
4. The program quits without error (exit code 0).
5. Confirm port 4242 is now in LISTEN mode: `sudo ss -tlnp \| grep 4242`.
6. Connect: `nc localhost 4242` → password prompt → authenticated → `shell` → root shell → `exit` → connection closes cleanly.
7. Service is enabled for auto-start on boot: `systemctl is-enabled ft_shield`.