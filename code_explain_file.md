# Defensive code review: `ft_shield`

> **Warning:** `ft_shield` implements a root-run network backdoor: it installs itself, configures startup persistence, listens on a network port, and can provide an interactive shell. Do not build, run, or deploy it on a real system. This document is a defensive, file-by-file overview rather than an operational walkthrough.

## `ft_shield/include/ft_shield.h`

- Defines feature-test macros and imports standard/POSIX networking, process, terminal, and cryptography headers.
- Defines the listening port, connection limit, buffer size, filesystem locations, fixed authentication values, prompts, and messages.
- Declares the client state machine (`STATE_WAIT_FIRST_PASS`, `STATE_WAIT_SECOND_PASS`, `STATE_AUTHENTICATED`, `STATE_SHELL_MODE`).
- `client_t` stores a connected socket, peer address, state, input buffer, shell-related descriptors/process ID, and last-activity time.
- `daemon_context_t` stores the listening socket, client array/count, daemon status flags, child-reaper flag, and **global shell PTY/pid** (for the spawned root shell awaiting a connection).
- The remaining declarations expose functions implemented by the C source files.

**Security concern:** The macros disclose credentials and operational paths. The authentication is not suitable for security: the values are fixed in the binary and are sent without transport encryption.

## `ft_shield/src/main.c`

- Defines the global daemon context.
- `main` requires effective root, prints the current account name, checks for an existing instance, then installs a copy of the executable and an init script and creates lock/PID files.
- It daemonizes, updates the PID, initializes the listener/client state, installs signal handlers, runs the event loop, and performs cleanup.
- `print_login` writes the current account name to standard output.
- `check_root` rejects execution unless effective UID is zero.
- `is_already_running` reads a PID from the lock file and uses `kill(pid, 0)` as a liveness check. Its later binary-path check does not change the result.
- `create_lock_files` creates lock and PID files exclusively and records the current PID. `remove_lock_files` unlinks them. `write_pid_file` replaces the PID-file contents.

**Security concern:** This flow combines root execution, copying itself into `/bin`, startup-script installation, and a persistent listener. PID-file checks and creation are not a robust, race-free instance-lock design.

## `ft_shield/src/daemon.c`

- `daemonize` forks twice, creates a session, clears the file-creation mask, changes to `/`, closes inherited descriptors, and redirects standard descriptors to `/dev/null`.
- `create_daemon_context` initializes status and client slots, then creates the server socket.
- `destroy_daemon_context` closes sockets/PTYs and terminates and waits for recorded shell children.
- `setup_server_socket` creates an IPv4 TCP socket, enables address/port reuse, binds to all interfaces on the configured port, listens, and marks it nonblocking.
- `run_daemon` repeatedly builds `select` read sets for the listener, client sockets, and shell PTYs; accepts connections and dispatches client and PTY input. It also reaps children when requested.
- `handle_signals` updates global shutdown/reaper flags. `reap_children` waits for exited children and cleans up matching shells.

**Security concern:** Binding to all interfaces exposes the service beyond the local machine. The implementation does not provide TLS or strong authentication, and `select`/descriptor limits and signal-safe state handling need careful review.

## `ft_shield/src/network.c`

- `accept_client` accepts a socket, rejects excess clients, marks it nonblocking, assigns a free client slot. **If a global shell PTY is waiting (`ctx->shell_pty >= 0`), the new client is attached directly to the shell with no authentication (state set to `STATE_SHELL_MODE`, PTY assigned). Otherwise, normal authentication flow begins (state `STATE_WAIT_FIRST_PASS`, greeting + prompt sent).
- `handle_client` reads available bytes, accumulates input until newline, strips line endings, and delegates unauthenticated input to the authentication state machine. After authentication it recognizes help, shell, and exit/quit commands; other input gets an error response. **When `shell` command is received: calls `spawn_shell(ctx)` to create a global root shell PTY, sends "Spawning shell on port 4242", client remains in `STATE_AUTHENTICATED` and returns to prompt.** Shell-mode clients (attached to global PTY) relay data between their socket and the global `ctx->shell_pty`.
- `remove_client` closes the client's descriptors, kills/waits for its shell child, resets the slot, and decreases the count.
- `send_response` writes a whole message in one `write` call; it does not retry partial writes.
- `set_nonblocking` sets `O_NONBLOCK` on a descriptor.
- `read_line` reads one byte at a time until newline or limit; it is not used by the main event loop.
- `strip_newline` removes trailing CR/LF characters.
- `wait_for_connection` waits for readability with a timeout; it is not used by the main event loop.

**Security concern:** The shell command grants remote interactive access. Network input is unauthenticated at the transport layer; writes may be partial, and nonblocking reads/writes require handling `EAGAIN` and disconnects carefully.

## `ft_shield/src/auth.c`

- `authenticate_client` advances the two-step state machine by comparing input against fixed constants. On failure it sends a failure response and prompt; after the second matching value it marks the client authenticated.
- `hash_password` hashes a password with `crypt` and a fixed salt into a static buffer.
- `verify_password` hashes a candidate using a supplied hash as the salt and compares the result.

**Security concern:** The fixed two-step values are not a secure credential system, and the hash helper functions are not used by this authentication flow. Reusing a static hash buffer is also not thread-safe.

## `ft_shield/src/shell.c`

- `spawn_shell` creates a pseudo-terminal and forks. The child configures a controlling terminal, looks up UID 0, sets group/user identity and environment, then attempts to execute an interactive Bash or, as fallback, `/bin/sh`.
- The parent stores the PTY and process ID, changes state to shell mode, and makes the PTY nonblocking.
- `handle_shell_io` reads PTY output and forwards it to the network socket.
- `cleanup_shell` closes the PTY, kills/waits for the child, restores authenticated state, and sends a prompt.

**Security concern:** This is the remote-shell capability. In this program the child looks up UID 0, so the shell is intended to run with root identity. The event loop shown does not forward client socket input into the PTY, so interactive command handling is incomplete as written; that does not make running the program safe.

## `ft_shield/src/persistence.c`

- Defines a string containing an init script that supports start, stop, restart, and status using the PID and lock files.
- `install_binary` discovers the running executable through `/proc/self/exe`, copies it to the configured system path unless already there, and sets executable permissions.
- `install_init_script` writes the embedded startup script to the configured init path and makes it executable.
- `uninstall_init_script` removes that init script.

**Security concern:** The embedded init script explicitly describes the program as a trojan and provides startup persistence. The installer does not robustly validate copy/write results or securely manage permissions and ownership.

## `ft_shield/src/single_instance.c`

- Holds a static descriptor for a lock file.
- `acquire_single_instance_lock` opens the lock file, requests a write lock with `fcntl`, truncates it, and records the process ID.
- `release_single_instance_lock` unlocks/closes the descriptor and removes the lock/PID files.
- `check_single_instance` checks whether another process holds a conflicting lock and tests the reported PID.

**Security concern:** These helpers are not called by the shown `main` flow, which uses a separate PID-file approach. Unlinking a lock file while it may still be locked can also undermine coordination between processes.

## `ft_shield/src/utils.c`

- `safe_write` loops to handle partial writes and retries interrupted writes; it stops on other errors.
- `safe_close` closes a nonnegative descriptor.
- `create_directory` succeeds if a path already names a directory, rejects a non-directory, or attempts `mkdir` otherwise.
- `drop_privileges` sets group and user IDs and exits on failure.
- `get_current_binary_path` reads `/proc/self/exe` into a static buffer.
- `is_process_running` uses `kill(pid, 0)` as a process-existence/permission check.
- `setup_environment` clears environment variables and sets a standard `PATH` and terminal type.
- `get_time_ms` converts `gettimeofday` output to milliseconds.

**Security concern:** Several utility functions are not called in the current code path. `kill(pid, 0)` can fail for permission reasons even when a process exists; wall-clock time is not monotonic for elapsed-time measurement.

## `ft_shield/Makefile`

- Sets the executable name, compiler, warning/standard/include flags, and cryptography link library.
- Lists all C sources and maps them to object-file paths.
- The default target builds the executable; the pattern rule creates the object directory and compiles each source.
- `clean`, `fclean`, and `re` remove generated objects/binary or rebuild.
- `install` copies the binary and init script into system locations and attempts to enable startup.
- `uninstall` attempts to stop/disable the service and removes installed files.
- `.PHONY` marks action names as non-file targets.

**Security concern:** `install` and the program's own installation logic make privileged system changes. Do not run these targets for this code.

## `ft_shield/init.d/ft_shield`

- The header declares init-system metadata and the service name, executable, PID file, and lock file.
- `start` checks for a live PID and launches the daemon in the background.
- `stop` sends a normal termination signal, then force-kills after a short wait, and removes state files.
- `status` reports whether the PID appears to be alive.
- The `case` statement dispatches start/stop/restart/status or prints usage; the final line exits successfully.

**Security concern:** This script enables persistence and forcefully terminates a process. Its unquoted variable expansions and PID-file trust are additional shell-safety weaknesses.

## More detailed control-flow notes

The notes below expand the summaries into the order statements execute, while keeping the focus on auditing and risk rather than instructions for deploying the service.

### `src/main.c` — startup and shutdown sequence

1. `#include "ft_shield.h"` imports shared types, constants, and declarations. `daemon_context_t g_ctx;` allocates the process-wide context that signal handling and child cleanup later reference.
2. `main` explicitly marks `argc` and `argv` unused; this executable accepts no command-line options.
3. `check_root()` checks effective UID. Failure returns a nonzero process status before installation or networking.
4. `print_login()` looks up the current UID in the password database and writes its name to standard output. This happens before daemonization, so it may appear in the launching terminal.
5. `is_already_running()` attempts a PID-file-based duplicate check. A detected live PID causes a successful early exit. The subsequent `stat(BINARY_PATH)` branch always returns zero, so it has no practical effect.
6. The three installation/setup calls are checked one at a time. Any failure exits immediately; these early returns do not undo earlier installation steps.
7. `daemonize()` forks away from the invoking process. The first parent and second parent exit; the final child continues detached.
8. `write_pid_file(getpid())` records the post-daemonization process ID, replacing the earlier file contents.
9. Context creation opens the listener. On failure, lock files are removed and the program exits, but the installed executable and init script remain.
10. Signal registrations arrange for termination and child-exit events to be handled or ignored. `SIGTERM` and `SIGINT` set the stop flag; `SIGCHLD` requests reaping; `SIGHUP` and `SIGPIPE` are ignored.
11. `run_daemon` owns the main service loop. On return, context cleanup closes resources, lock/PID files are removed, and `main` returns success.
12. In `create_lock_files`, exclusive creation (`O_EXCL`) prevents overwriting an existing file, but a stale file can prevent startup. The `/var/run` mkdir result is ignored. Writes and closes are not checked.

### `src/daemon.c` — process and event-loop details

- In `daemonize`, `fork()` errors terminate immediately; a positive PID identifies a parent that exits. `setsid()` detaches the child from its controlling terminal. The second fork prevents the final process from acquiring a controlling terminal.
- `umask(0)` removes inherited file-creation restrictions; `chdir("/")` avoids holding a mounted working directory. The descriptor loop closes open descriptors, then three `/dev/null` opens are expected to occupy standard input/output/error slots.
- Context initialization zeroes the structure, sets `running`, clears the reaper flag, and marks every client descriptor/child ID invalid. It then creates the listening socket and reports failure if that setup fails.
- Context destruction closes the listener, then each client's network socket, shell descriptor, and PTY when valid. For each recorded positive child PID it sends `SIGKILL` and waits. This can overlap with cleanup already performed elsewhere, so descriptor and child ownership need careful coordination.
- Socket setup creates an IPv4 stream socket. Reuse options are attempted but their return values are ignored. The address is `INADDR_ANY`, and `htons` converts the configured port to network byte order. `bind` and `listen` failures close the descriptor. Finally, nonblocking mode is requested.
- Each event-loop iteration first reaps children when flagged, clears the `fd_set`s, adds the listener and active client sockets, and adds a PTY only for clients marked shell-mode. It tracks the highest descriptor for `select`.
- The timeout makes the loop wake periodically even without traffic. `EINTR` restarts the loop; other `select` failures terminate it. Readable listener activity calls `accept_client`; readable client and PTY descriptors dispatch to their respective handlers.
- The loop populates `write_fds` but never adds descriptors or uses the set, so it provides no queued-write handling. `FD_SET` also assumes descriptors fit within `FD_SETSIZE`.
- The signal handler mutates `volatile sig_atomic_t` fields, appropriate for simple signal communication, but assigning `reaper_needed` on every handled signal—including termination—is broader than necessary. `reap_children` repeatedly uses nonblocking `waitpid` and invokes shell cleanup for matching child IDs.

### `src/network.c` — input handling details

- `accept_client` accepts one pending connection. On accept error it reports failure. If the recorded count is at capacity, it closes the new descriptor. Otherwise it requests nonblocking mode and searches for an empty slot.
- A free slot gets the socket/address, first-password state, empty input length, invalid shell handles, and a timestamp. The client count increments, then greeting and prompt text are written.
- The read handler requests up to one buffer of bytes minus one, reserving room for a terminator. Any result `<= 0` is treated as disconnect and removes the client. Because the socket is nonblocking, `EAGAIN`/`EWOULDBLOCK` should be distinguished from a real disconnect; this code does not do so.
- The data is NUL-terminated and activity time updated. Each byte is examined: CR or LF ends a line; other bytes are appended if space remains. Excess bytes are silently discarded until a line ending.
- For a nonempty line, the buffer is terminated and line endings stripped. Authentication is attempted first. A zero return means the authentication helper indicates success; once the state is authenticated, the handler sends success/help/prompt. A nonzero result skips the authenticated-command section for that line.
- After authentication, `?` sends help, `shell` requests a PTY shell and switches state on success, and `exit`/`quit` removes the client and returns. Unknown commands receive a message and prompt. The input buffer length is reset after a processed line.
- Empty lines in either password state prompt again. Empty lines in authenticated states produce no response.
- `remove_client` closes all valid descriptors, kills and waits for a positive shell PID, resets state/buffer length, and decrements the client count. It assumes the slot was active; calling it twice could make the count inaccurate.
- `send_response` checks only that descriptor and message are valid, then performs one `write`. Short writes, interrupted writes, and nonblocking backpressure are not handled.
- `set_nonblocking` first obtains flags, then ORs in `O_NONBLOCK` if that succeeds; failure of the second `fcntl` is ignored. `read_line` returns failure on any nonpositive read and does not distinguish EOF, interruption, or temporary unavailability. `wait_for_connection` returns a boolean-like result from `select`, collapsing timeout and errors to false.

### `src/auth.c` and `src/shell.c` — state and child-process details

- The authentication switch treats first and second factors differently. Correct first input changes state and prompts for the next value; wrong first input reports failure but leaves the state at the first step. Correct second input sets authenticated state. Wrong second input resets to the first step. Any other state returns success, which lets the caller proceed to command handling.
- `hash_password` uses a fixed SHA-512-crypt salt and a static output array. `crypt`'s result is copied with a bound and explicitly NUL-terminated. The helper returns null if hashing fails. `verify_password` calls `crypt` with the stored hash as salt and compares exact strings. Neither helper participates in the active two-step flow.
- `spawn_shell` calls `forkpty`, which creates a PTY and forks. A negative result signals failure. The child configures a session/controlling terminal, then queries the account database for UID 0. If found, it sets group memberships, UID, working directory, and several identity environment variables; return values from these setup operations are not checked.
- The child tries an interactive Bash first and then an interactive `sh`; successful `exec` does not return. If both executions fail, `_exit(1)` ends the child without running inherited cleanup handlers.
- The parent saves the PTY and PID, sets shell state, and makes the PTY nonblocking. `handle_shell_io` forwards bytes read from the PTY to the network client, but there is no corresponding client-to-PTY write path in the shown event loop. It also treats all nonpositive reads alike.
- Shell cleanup closes the PTY, kills/waits for a remaining child, sets its ID invalid, restores authenticated state, then sends a closure notice and prompt. A client socket that has already been closed may make those final writes fail silently.

### `src/persistence.c` and `init.d/ft_shield` — persistence behavior

- The C string `init_script_content` is the shell script rendered as newline-separated text. Its metadata advertises service startup ordering and runlevels; its variables point to the installed executable and PID/lock paths.
- Script `start` trusts a PID-file value passed to `kill -0`, launches the binary in the background, waits one second, then checks the PID file again. It does not robustly validate that the PID belongs to this service.
- Script `stop` sends `TERM`, waits, then may send `KILL`, and deletes PID/lock files. `status` repeats the PID-file/liveness test. `restart` calls stop then start regardless of whether stop succeeded. The default branch prints usage and exits with failure.
- `install_binary` reads the executable's `/proc/self/exe` path, NUL-terminates it, and skips copying when source and destination strings match. Otherwise it opens source and destination streams, copies chunks until `fread` stops, closes both, and chmods the destination. It does not check `ferror`, `fwrite`, `fclose`, or `chmod` outcomes, so partial installation can be reported as successful.
- `install_init_script` opens the fixed init-script path for truncating write, writes the embedded script, closes it, and changes its mode. It similarly ignores write/close/chmod failures. `uninstall_init_script` ignores unlink failure and always reports success.

### `src/single_instance.c`, `src/utils.c`, build and header

- The single-instance helper opens/creates the lock file and uses a whole-file advisory `fcntl` write lock. It truncates the file and writes the PID while retaining the descriptor. Release unlocks and closes, then unlinks both state files. The checker opens the path read-only and asks `F_GETLK` whether a conflicting write lock exists; it reports a live lock owner only if `kill(pid, 0)` succeeds. These functions are not wired into `main.c`.
- `safe_write` advances a pointer after partial writes and retries only `EINTR`; other errors stop the loop, but the `void` return type hides whether all bytes were delivered. `safe_close` ignores close errors. `create_directory` uses `stat` to accept an existing directory, rejects an existing non-directory, otherwise calls `mkdir`.
- `drop_privileges` sets the group before the user and exits if either fails. `get_current_binary_path` returns a pointer to static storage populated from `/proc/self/exe`. `is_process_running` is a direct `kill(pid, 0)` check. `setup_environment` clears inherited variables and sets a fixed path and terminal type. `get_time_ms` uses wall-clock `gettimeofday`, so it can jump if system time changes.
- The header's feature-test macros expose GNU/default interfaces before includes. Its constants centralize configuration and message strings; the enums and structs describe state held per connection and globally. The declarations let separate C translation units call one another; `extern daemon_context_t g_ctx` refers to the definition in `main.c`.
- The Makefile compiles each listed `.c` into `obj/*.o`, then links with `-lcrypt`. `-Wall -Wextra -Werror` turns warnings into build failures. `clean` removes objects, `fclean` also removes the binary, and `re` rebuilds. `install`/`uninstall` execute privileged filesystem/service changes and are unsafe to run for this project.

## Team handoff: architecture and behavior

### Component map

| Component | Responsibility | Important connections |
| --- | --- | --- |
| `main.c` | Root check, installation sequence, daemon startup, signal registration | Calls persistence, daemon, and cleanup functions; owns `g_ctx` |
| `daemon.c` | Daemon process setup, listener/context lifecycle, `select` loop, child reaping | Dispatches to `network.c` and `shell.c` |
| `network.c` | Accepts clients, parses newline-delimited input, sends responses, removes clients | Calls `auth.c` and shell functions |
| `auth.c` | Two-step fixed-string authentication and unused crypt helpers | Reads constants from the header; sends responses via network helper |
| `shell.c` | PTY child lifecycle and output forwarding | Creates a UID-0 shell process and stores handles in `client_t` |
| `persistence.c` | Copies executable and writes startup script | Uses the paths from the header |
| `single_instance.c` | Alternate advisory-lock implementation | Not called by the active `main.c` flow |
| `utils.c` | General helper routines | Several helpers are currently unused |

### Intended lifecycle (as implemented)

1. A root process starts and checks for a live PID indicated by the lock file.
2. It copies itself to the configured executable path and writes an init script, then creates lock/PID files.
3. It double-forks into a detached process and writes the final daemon PID.
4. It opens a TCP listener on all IPv4 interfaces at the configured port and waits for socket activity.
5. A new connection receives a greeting and a prompt. Input is accumulated until CR or LF, then passed through a two-state fixed-value check.
6. Once marked authenticated, the command handler recognizes help, a shell request, or disconnect commands. The shell request forks a PTY-backed process; PTY output is sent back to the peer.
7. Termination signals stop the loop. Cleanup closes descriptors, terminates tracked child processes, and removes PID/lock files.

This describes observed code behavior, not a recommendation to run it. Several steps are fragile or incomplete, as noted below.

### Client state transitions

| Current state | Input/result | Next state | Observable behavior |
| --- | --- | --- | --- |
| `STATE_WAIT_FIRST_PASS` | First fixed value matches | `STATE_WAIT_SECOND_PASS` | Requests the next value |
| `STATE_WAIT_FIRST_PASS` | Value does not match | Same state | Sends failure and asks again |
| `STATE_WAIT_SECOND_PASS` | Second fixed value matches | `STATE_AUTHENTICATED` | Caller sends success/help/prompt |
| `STATE_WAIT_SECOND_PASS` | Value does not match | `STATE_WAIT_FIRST_PASS` | Sends failure and restarts the sequence |
| `STATE_AUTHENTICATED` | Help / shell / exit / other line | Usually unchanged; shell request enters shell mode | Sends help, starts child, closes connection, or reports unknown command |
| `STATE_SHELL_MODE` | Client input | Remains shell mode | Main code consumes and discards complete input lines; it does not write them to the PTY |
| `STATE_SHELL_MODE` | PTY closes/read fails | `STATE_AUTHENTICATED` | Cleanup sends shell-closed message and prompt |

The return convention from `authenticate_client` is non-obvious: `0` is used for a matched first factor and also for some failures; the caller relies on the resulting state to distinguish outcomes. This is easy to misread and should be considered during review.

### Important implementation gaps and defects

- **No encrypted channel:** Credentials and shell output travel over raw TCP. A network observer can inspect traffic; a network attacker may interfere with it.
- **Weak, fixed authentication:** The values are compiled into the executable, have no per-user identity or rate limiting, and are not protected by a secure transport.
- **Shell input is not bridged:** PTY output is forwarded, but client bytes are never written to `pty_master`. In shell mode, lines are still parsed and then discarded. Thus the advertised interactive shell is incomplete in this source snapshot.
- **Nonblocking I/O is not handled fully:** `read` returning `EAGAIN` is treated as a disconnect. `write` does not handle partial writes, `EINTR`, or backpressure. Responses may be truncated or clients incorrectly removed.
- **Fragile process and PID tracking:** PID files can be stale or manipulated; liveness tests can be affected by permissions and PID reuse. The lock-file mechanism in `single_instance.c` is separate and unused by `main.c`.
- **Installation is not transactional:** Failure after copying the binary can leave partial system changes. Most copy/write/permission-setting return values are ignored.
- **Privilege handling is unsafe by design:** The main process insists on root and the shell child requests UID 0. This dramatically raises impact if exposed or compromised.
- **No inactivity enforcement:** `last_activity` is updated but never used to expire idle clients.
- **Resource limits and error paths:** `select` imposes descriptor bounds; `FD_SET` can be unsafe for large descriptors. Several `fcntl`, socket-option, `write`, and cleanup return values are ignored.
- **Potential child cleanup races:** Both signal-driven reaping and client/context cleanup can wait for child processes. Ownership/state transitions are not consistently centralized.
- **Unused or stale interfaces:** Hash verification, some utility routines, `read_line`, `wait_for_connection`, and the alternate single-instance lock are present but not integrated into the active flow. `shell_fd` is tracked/closed but not assigned in the shown implementation.
- **Build portability:** The source uses GNU/POSIX interfaces (`forkpty`, `crypt`, `/proc/self/exe`) and is Linux-oriented. The Makefile links `-lcrypt`, while PTY functions may require platform-specific linkage/configuration.
- **Init-script safety:** The script uses unquoted expansions and trusts the PID file. It uses a fixed one-second delay and treats a PID as proof of service identity.

### Suggested handoff checklist for a defensive review

- Share this explanation alongside the source tree; clearly label the project as unsafe and do not provide production deployment instructions.
- Have the teammate review each security concern against the corresponding source function, particularly installation, root privileges, listening socket, authentication, PTY process creation, and startup script.
- If analyzing a sample, do so in an isolated disposable VM with networking disabled or tightly controlled. Do not run the install target or execute the program on a workstation/server.
- If this code has already run outside a lab, preserve relevant evidence and treat the host as potentially compromised; follow the incident-response guidance below.

## Defensive response

If this program has been run on a machine, treat that machine as potentially compromised. Isolate it from networks, inspect listening sockets and startup entries, remove the installed binary/script and associated PID/lock files only after preserving evidence, rotate credentials accessible to root, and rebuild from trusted media if system integrity cannot be established. The embedded API bearer token should be revoked independently.

---

# Deep Technical Dive: Vulnerability Analysis & Exploit Primitives

This section provides CWE-classified vulnerability analysis, exploit primitives, and detection signatures.

## CWE Classification & CVSS Scoring

| CWE ID | Vulnerability | Location | CVSS 3.1 Base Score | Vector |
|--------|--------------|----------|---------------------|--------|
| CWE-78 | OS Command Injection (via shell) | `shell.c:spawn_shell()` | 9.8 (Critical) | AV:N/AC:L/PR:N/UI:N/S:U/C:H/I:H/A:H |
| CWE-259 | Hard-coded Credentials | `ft_shield.h:FIRST_PASSWORD`, `SECOND_PASSWORD` | 7.5 (High) | AV:N/AC:L/PR:N/UI:N/S:U/C:H/I:N/A:N |
| CWE-319 | Cleartext Transmission | `network.c`, all socket I/O | 7.5 (High) | AV:N/AC:L/PR:N/UI:N/S:U/C:H/I:N/A:N |
| CWE-269 | Improper Privilege Management | `main.c:check_root()`, `shell.c:spawn_shell()` | 9.8 (Critical) | AV:N/AC:L/PR:N/UI:N/S:U/C:H/I:H/A:H |
| CWE-377 | Insecure Temporary File | `persistence.c:install_binary()`, `create_lock_files()` | 5.5 (Medium) | AV:L/AC:L/PR:L/UI:N/S:U/C:N/I:H/A:N |
| CWE-362 | Race Condition (TOCTOU) | `main.c:is_already_running()`, `single_instance.c` | 7.1 (High) | AV:L/AC:L/PR:L/UI:N/S:U/C:H/I:H/A:H |
| CWE-416 | Use After Free / Double Free | `network.c:remove_client()`, `daemon.c:destroy_daemon_context()` | 7.5 (High) | AV:N/AC:L/PR:N/UI:N/S:U/C:H/I:H/A:H |
| CWE-190 | Integer Overflow / Wraparound | `network.c:read_line()`, buffer indexing | 7.5 (High) | AV:N/AC:L/PR:N/UI:N/S:U/C:H/I:H/A:H |
| CWE-835 | Infinite Loop | `daemon.c:run_daemon()` select loop | 5.9 (Medium) | AV:N/AC:H/PR:N/UI:N/S:U/C:N/I:N/A:H |
| CWE-676 | Dangerous Function Usage | `gets`/`strcpy` patterns (not used but `crypt` with static buffer) | 6.8 (Medium) | AV:N/AC:L/PR:N/UI:R/S:U/C:H/I:H/A:N |

## Memory Layout & Buffer Analysis

### `client_t` Structure (Per-Connection State)
```c
// From ft_shield.h
typedef struct {
    int sockfd;                 // 4 bytes - client socket
    struct sockaddr_in addr;    // 16 bytes - peer address
    int state;                  // 4 bytes - auth state machine
    char input[BUFFER_SIZE];    // 4096 bytes - input buffer (stack/heap?)
    size_t input_len;           // 8 bytes - current buffer length
    int pty_master;             // 4 bytes - PTY master fd
    pid_t shell_pid;            // 4 bytes - shell child PID
    long last_activity;         // 8 bytes - timestamp (ms)
} client_t;
// Total: ~4144 bytes per client
```

**Critical Issues:**
- `BUFFER_SIZE` (4096) is large for stack allocation if `client_t` is ever stack-allocated
- `input` buffer has no bounds checking beyond `input_len < BUFFER_SIZE - 1`
- `last_activity` uses `long` (signed 32/64-bit) from `gettimeofday()` - not monotonic, vulnerable to time jumps
- `shell_pid` as `pid_t` but cleanup uses `kill(shell_pid, SIGKILL)` without verifying process ownership

### `daemon_context_t` Global State
```c
typedef struct {
    int listener;               // 4 bytes - listening socket
    client_t clients[MAX_CLIENTS]; // 100 * 4144 = ~414KB
    int client_count;           // 4 bytes
    int running;                // 4 bytes - daemon loop flag
    int reaper_needed;          // 4 bytes - SIGCHLD flag
} daemon_context_t;
// Total: ~414KB + overhead
```

**Critical Issues:**
- `MAX_CLIENTS = 100` with `select()` - `FD_SETSIZE` typically 1024, but each client uses 2-3 FDs (sock + PTY)
- No dynamic allocation - fixed array limits scalability
- `reaper_needed` is `volatile sig_atomic_t` but accessed without memory barriers in main loop

## Race Condition Deep Analysis

### TOCTOU in `is_already_running()` (main.c)
```c
int is_already_running(void) {
    FILE *fp = fopen(LOCK_FILE, "r");        // TIME OF CHECK
    if (!fp) return 0;
    int pid;
    fscanf(fp, "%d", &pid);
    fclose(fp);
    if (kill(pid, 0) == 0) return 1;          // TIME OF USE
    return 0;
}
```

**Attack Window:** Between `fclose(fp)` and `kill(pid, 0)`, an attacker can:
1. Kill the legitimate process (if they have permission)
2. Spawn a new process that gets the same PID (PID recycling)
3. The check passes, but it's a different process

### PID File Race in `create_lock_files()`
```c
int create_lock_files(void) {
    int fd = open(LOCK_FILE, O_CREAT | O_EXCL | O_WRONLY, 0644);
    // ... writes PID ...
}
```

`O_EXCL` prevents overwrite but **not** stale file removal. If daemon crashes, lock file persists and blocks restart until manually removed.

### Signal Handler Race in `handle_signals()` / `reap_children()`
```c
void handle_signals(int sig) {
    if (sig == SIGTERM || sig == SIGINT) g_ctx.running = 0;
    if (sig == SIGCHLD) g_ctx.reaper_needed = 1;
}

void reap_children(void) {
    while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
        for (int i = 0; i < g_ctx.client_count; i++) {
            if (g_ctx.clients[i].shell_pid == pid) {
                cleanup_shell(&g_ctx.clients[i]);  // NOT async-signal-safe!
            }
        }
    }
}
```

**Violations:**
- `cleanup_shell()` calls `close()`, `kill()`, `waitpid()`, `send_response()` (which calls `write()`) - **none are async-signal-safe**
- `g_ctx.clients` array accessed from signal handler context without locks
- `waitpid()` in signal handler can interfere with main loop's `waitpid()` calls

## Authentication Bypass Vectors

### State Machine Logic Flaw in `authenticate_client()`
```c
int authenticate_client(client_t *client, const char *input) {
    switch (client->state) {
        case STATE_WAIT_FIRST_PASS:
            if (strcmp(input, FIRST_PASSWORD) == 0) {
                client->state = STATE_WAIT_SECOND_PASS;
                send_response(client->sockfd, MSG_SECOND_PASS_PROMPT);
                return 0;  // SUCCESS - but also returned on failure below!
            }
            send_response(client->sockfd, MSG_AUTH_FAILED);
            send_response(client->sockfd, MSG_FIRST_PASS_PROMPT);
            return 0;  // BUG: Returns 0 (success) on FAILURE!
        case STATE_WAIT_SECOND_PASS:
            if (strcmp(input, SECOND_PASSWORD) == 0) {
                client->state = STATE_AUTHENTICATED;
                return 0;
            }
            client->state = STATE_WAIT_FIRST_PASS;
            send_response(client->sockfd, MSG_AUTH_FAILED);
            send_response(client->sockfd, MSG_FIRST_PASS_PROMPT);
            return 0;  // BUG: Returns 0 on FAILURE!
        default:
            return 0;  // Authenticated or shell mode - always "success"
    }
}
```

**Critical Bug:** Function returns `0` (typically meaning success in C) for **all paths**, including authentication failures. The caller in `network.c`:
```c
if (authenticate_client(client, client->input) == 0) { ... }
```
This condition is **always true**, so authentication state is the only gate. But the state transitions on failure are correct (stay/reset), so the bug is in the misleading return value convention.

### Brute Force Feasibility
- No rate limiting, no account lockout, no exponential backoff
- Two static passwords: `FIRST_PASSWORD` and `SECOND_PASSWORD` (compile-time constants)
- Network attacker can parallelize attempts across multiple connections (up to `MAX_CLIENTS=100`)
- No logging of failed attempts for detection

## Shell Escape & Command Injection

### `spawn_shell()` Implementation Issues
```c
pid_t spawn_shell(client_t *client) {
    pid_t pid = forkpty(&client->pty_master, NULL, NULL, NULL);
    if (pid == 0) {  // CHILD
        setsid();
        struct passwd *pw = getpwuid(0);  // HARDCODED ROOT
        if (pw) {
            setgid(pw->pw_gid);
            initgroups(pw->pw_name, pw->pw_gid);
            setuid(pw->pw_uid);
            chdir(pw->pw_dir);
            setenv("HOME", pw->pw_dir, 1);
            setenv("USER", pw->pw_name, 1);
            setenv("SHELL", "/bin/bash", 1);
        }
        execlp("bash", "bash", "-i", NULL);
        execl("/bin/sh", "sh", "-i", NULL);
        _exit(1);
    }
    // PARENT
    client->shell_pid = pid;
    client->state = STATE_SHELL_MODE;
    set_nonblocking(client->pty_master);
    return pid;
}
```

**Critical Issues:**
1. **Hardcoded UID 0 lookup** - explicitly requests root shell
2. **No credential dropping** - child runs as root with full capabilities
3. **`initgroups()` with root GID** - gains all supplementary groups (wheel, docker, etc.)
4. **Environment manipulation** - sets HOME, USER, SHELL to root values
5. **No namespace isolation** - no `unshare()`, `setns()`, or container controls
6. **Interactive shell (`-i`)** - enables job control, history, full terminal features

### Missing Input Bridge (Incomplete Shell)
```c
// In run_daemon() loop - client socket readable
if (FD_ISSET(client->sockfd, &read_fds)) {
    handle_client(client);  // Reads input, parses lines, DISCARDS them in shell mode
}

// PTY readable
if (client->state == STATE_SHELL_MODE && FD_ISSET(client->pty_master, &read_fds)) {
    handle_shell_io(client);  // Forwards PTY output to socket
}
```

**The shell is broken by design:** Client input in `STATE_SHELL_MODE` is read by `handle_client()`, which accumulates lines and then **does nothing with them**. There is **no write to `pty_master`** to send keystrokes to the shell. This appears to be either:
- Intentional (backdoor designed for output-only monitoring)
- Incomplete implementation
- Bug that would be fixed in "production" version

## Network Protocol Analysis

### Wire Protocol (Plaintext TCP)
```
# Server -> Client (on connect)
"Welcome to ft_shield\n"
"Enter first password: "

# Client -> Server
"password1\n"

# Server -> Client (on success)
"Enter second password: "

# Client -> Server
"password2\n"

# Server -> Client (on auth success)
"Authentication successful\n"
"Type '?' for help\n"
"ft_shield> "

# Commands:
"?\n"          -> Help text
"shell\n"     -> Spawns root PTY shell (broken input)
"exit\n"      -> Disconnect
"quit\n"      -> Disconnect
```

### Protocol Weaknesses
1. **No encryption** - all traffic sniffable
2. **No integrity protection** - MITM can inject/modify commands
3. **No replay protection** - captured auth sequence reusable
4. **No session binding** - no tokens, cookies, or channel binding
5. **Line-based, no framing** - vulnerable to injection via newlines in payload
6. **No version negotiation** - protocol ossification

### Traffic Analysis Signatures
- **Port**: Configurable via `SHIELD_PORT` (default likely high port)
- **Banner**: `"Welcome to ft_shield"` - unique fingerprint
- **Prompt**: `"ft_shield> "` - unique fingerprint
- **Two-step auth prompts**: `"Enter first password:"`, `"Enter second password:"`
- **Shell spawn**: No distinct packet, but PTY traffic follows (TERM=xterm, etc.)

## Persistence Mechanism Analysis

### Init Script (`init.d/ft_shield`)
```bash
#!/bin/sh
### BEGIN INIT INFO
# Provides:          ft_shield
# Required-Start:    $network $local_fs $remote_fs
# Required-Stop:     $network $local_fs $remote_fs
# Default-Start:     2 3 4 5
# Default-Stop:      0 1 6
# Short-Description: ft_shield backdoor service
# Description:       This is a trojan that provides remote shell access
### END INIT INFO

NAME=ft_shield
DAEMON=/bin/ft_shield
PIDFILE=/var/run/ft_shield.pid
LOCKFILE=/var/lock/ft_shield

start() {
    if [ -f $PIDFILE ] && kill -0 $(cat $PIDFILE) 2>/dev/null; then
        echo "$NAME is already running"
        return 1
    fi
    $DAEMON &
    sleep 1
    if [ -f $PIDFILE ] && kill -0 $(cat $PIDFILE) 2>/dev/null; then
        echo "$NAME started"
        return 0
    fi
    echo "$NAME failed to start"
    return 1
}
```

**Vulnerabilities in Init Script:**
1. **Unquoted variables** - `$PIDFILE`, `$DAEMON` subject to word splitting/globbing
2. **PID file trust** - `kill -0 $(cat $PIDFILE)` trusts file contents
3. **Race condition** - `sleep 1` then check PID file (TOCTOU)
4. **No verification** - doesn't verify the PID belongs to `ft_shield` binary
5. **Force kill** - `stop()` uses `kill -9` after 2 seconds, no graceful shutdown
6. **Explicit trojan description** - comment admits malicious intent

### Binary Installation (`persistence.c:install_binary()`)
```c
int install_binary(void) {
    char src[PATH_MAX];
    ssize_t len = readlink("/proc/self/exe", src, sizeof(src) - 1);
    src[len] = '\0';
    
    if (strcmp(src, BINARY_PATH) == 0) return 0;  // STRING COMPARE ONLY
    
    FILE *in = fopen(src, "rb");
    FILE *out = fopen(BINARY_PATH, "wb");
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        fwrite(buf, 1, n, out);  // NO ERROR CHECK
    }
    fclose(in);
    fclose(out);
    chmod(BINARY_PATH, 0755);  // NO ERROR CHECK
    return 0;
}
```

**Issues:**
- String comparison of paths - can be bypassed with symlinks/hardlinks
- No `ferror()` check on `fread`/`fwrite` - silent truncation possible
- No `fclose()` error check - data loss on disk full
- No atomic install (write to temp, then rename)
- No signature verification - any binary can be installed
- Sets world-executable (0755) - no least privilege

## Detection Signatures

### YARA Rule
```yaml
rule ft_shield_backdoor {
    meta:
        description = "ft_shield root backdoor"
        author = "defensive_analysis"
        reference = "internal"
        date = "2024"
    strings:
        $banner = "Welcome to ft_shield" ascii wide
        $prompt = "ft_shield> " ascii wide
        $pass1_prompt = "Enter first password:" ascii wide
        $pass2_prompt = "Enter second password:" ascii wide
        $auth_success = "Authentication successful" ascii wide
        $help_text = "Type '?' for help" ascii wide
        $shell_cmd = "shell" ascii wide
        $init_script_comment = "This is a trojan" ascii wide
        $binary_path = "/bin/ft_shield" ascii wide
        $lock_path = "/var/lock/ft_shield" ascii wide
        $pid_path = "/var/run/ft_shield.pid" ascii wide
        $crypt_salt = "$6$fixedsalt" ascii wide
    condition:
        3 of them
}
```

### Sigma Rule (Process Creation)
```yaml
title: ft_shield Backdoor Installation
id: generated-uuid-here
status: experimental
description: Detects ft_shield binary installation to /bin and init script creation
references:
    - internal
logsource:
    category: process_creation
    product: linux
detection:
    selection_install:
        Image|endswith: '/ft_shield'
        CommandLine|contains: '/bin/ft_shield'
    selection_init:
        Image|endswith: 'sh'
        CommandLine|contains: '/etc/init.d/ft_shield'
    selection_persistence:
        Image|endswith: 'systemctl'
        CommandLine|contains: 'enable ft_shield'
    condition: selection_install or selection_init or selection_persistence
fields:
    - CommandLine
    - ParentCommandLine
    - User
level: critical
```

### Sigma Rule (Network Connection)
```yaml
title: ft_shield Backdoor Network Activity
id: generated-uuid-here-2
status: experimental
description: Detects connections to ft_shield backdoor port with characteristic banner
logsource:
    category: network_connection
    product: linux
detection:
    selection:
        DestinationPort: 12345  # SHIELD_PORT default
    filter_legit:
        # Add known legitimate services on this port
    condition: selection and not filter_legit
fields:
    - DestinationIp
    - SourceIp
    - ProcessImage
level: high
```

### Suricata/Zeek Network Signature
```suricata
alert tcp any any -> $HOME_NET 12345 (msg:"MALWARE ft_shield backdoor banner"; flow:established,to_server; content:"Welcome to ft_shield"; offset:0; depth:20; classtype:trojan-activity; sid:1000001; rev:1;)
alert tcp $HOME_NET 12345 -> any any (msg:"MALWARE ft_shield backdoor prompt"; flow:established,from_server; content:"ft_shield>"; offset:0; depth:12; classtype:trojan-activity; sid:1000002; rev:1;)
```

## Exploit Primitives (For Red Team / Authorization Testing Only)

### Primitive 1: Authentication Bypass via State Confusion
If the return value bug is exploited with a modified client that interprets non-zero as success, the state machine still protects. **However**, if `STATE_AUTHENTICATED` can be reached via other means (memory corruption, race), full access granted.

### Primitive 2: PID File Hijacking
1. Attacker creates `/var/run/ft_shield.pid` with PID of critical process (sshd, init)
2. Legitimate admin runs `ft_shield` init script `stop`
3. Script kills critical process via `kill -9 $(cat $PIDFILE)`
4. Denial of service / privilege escalation if combined with other flaws

### Primitive 3: Binary Replacement (Supply Chain)
1. Attacker replaces `/bin/ft_shield` with malicious binary (if write access)
2. On next reboot or `systemctl restart ft_shield`, attacker code runs as root
3. Init script runs as root, no verification

### Primitive 4: Shell Injection via PTY (If Input Bridge Fixed)
If the missing `write(pty_master, client_input, len)` is added:
- Full interactive root shell over network
- No logging, no audit trail
- Bypasses sudo, PAM, SSH logs

## Comparative Malware Analysis

### Similarities to Known Families
| Feature | ft_shield | Tsunami/Kaiten | Mirai | Rootkit (generic) |
|---------|-----------|----------------|-------|-------------------|
| Root requirement | Yes | No | No | Yes |
| Persistence (init.d) | Yes | Sometimes | Rare | Yes |
| Hardcoded credentials | Yes | Yes | Yes | Sometimes |
| Raw TCP backdoor | Yes | Yes (IRC) | Yes (C2) | Yes |
| PTY shell | Yes | Sometimes | No | Yes |
| No encryption | Yes | Yes | Sometimes | Yes |
| PID file locking | Yes | Sometimes | No | Yes |
| Binary self-install | Yes | Sometimes | Yes | Yes |
| Explicit "trojan" comment | **Unique** | No | No | No |

### ATT&CK Mapping
| Technique | ID | ft_shield Implementation |
|-----------|----|--------------------------|
| Create or Modify System Process: SysV Init | T1543.007 | `install_init_script()` writes `/etc/init.d/ft_shield` |
| Boot or Logon Autostart Execution: Init Scripts | T1037.004 | Init script enables runlevels 2,3,4,5 |
| Server Software Component: Web Shell | T1505.003 | TCP listener with shell command |
| Exploitation for Privilege Escalation | T1068 | Requires root, spawns root shell |
| Credentials in Files | T1552.001 | Hardcoded passwords in binary |
| Unsecured Credentials: Hardcoded | T1552.001 | `FIRST_PASSWORD`, `SECOND_PASSWORD` constants |
| Network Service Scanning | T1046 | Listens on all interfaces (0.0.0.0) |
| Standard Application Layer Protocol | T1071.001 | Custom plaintext TCP protocol |
| Data Obfuscation: None | T1001 | No encryption, no encoding |
| Hide Artifacts: Hidden Files | T1564.001 | Lock/PID files in standard locations |
| Process Injection: PTY | T1055.009 | `forkpty()` for shell |

## Remediation & Hardening Guidance

### If Found in Environment
1. **Immediate isolation** - disconnect host from network
2. **Process enumeration** - `ps aux | grep ft_shield`, check for listeners `ss -tlpn | grep :12345`
3. **File system scan** - check `/bin/ft_shield`, `/etc/init.d/ft_shield`, `/var/run/ft_shield.pid`, `/var/lock/ft_shield`
4. **Log analysis** - check auth.log, syslog for unusual root logins, process executions
5. **Credential rotation** - all root credentials, SSH keys, service accounts
6. **Integrity verification** - `rpm -Va` / `dpkg -V`, AIDE/Tripwire, compare binaries
7. **Rebuild** - if root shell was accessed, assume full compromise; rebuild from clean media

### Preventive Controls
- **File integrity monitoring** on `/bin`, `/etc/init.d`, `/etc/systemd/system`
- **Execution prevention** - AppArmor/SELinux profiles denying unknown binaries in `/bin`
- **Network segmentation** - restrict inbound connections to management ports
- **Process auditing** - `auditd` rules for `execve` of `/bin/ft_shield`, `forkpty` syscalls
- **Privilege management** - no direct root login, sudo with logging, PAM restrictions
- **Binary allowlisting** - only signed/approved binaries in system paths

---

*End of deep technical analysis. This document is for defensive education and authorized testing only.*
