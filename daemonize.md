# Deep Explanation: `daemonize()` in ft_shield

## The Code

```c
void daemonize(void)
{
    pid_t pid = fork();
    if (pid < 0) {
        exit(1);
    }
    if (pid > 0) {
        exit(0);          // Parent exits immediately
    }

    if (setsid() < 0) {   // Child becomes session leader
        exit(1);
    }

    signal(SIGHUP, SIG_IGN);  // Ignore hangup signal

    pid = fork();         // Second fork
    if (pid < 0) {
        exit(1);
    }
    if (pid > 0) {
        exit(0);          // First child exits
    }

    umask(0);             // Reset file creation mask
    chdir("/");           // Change to root directory

    // Close all inherited file descriptors
    for (int fd = sysconf(_SC_OPEN_MAX); fd >= 0; fd--) {
        close(fd);
    }

    // Reopen stdin, stdout, stderr to /dev/null
    open("/dev/null", O_RDONLY);   // FD 0
    open("/dev/null", O_WRONLY);   // FD 1
    open("/dev/null", O_WRONLY);   // FD 2
}
```

---

## Why Daemonize? The Requirements

| Requirement | How `daemonize()` Satisfies It |
|-------------|--------------------------------|
| **Background process** | Double-fork detaches from controlling terminal |
| **Survives logout** | `setsid()` + `SIGHUP` ignore = no controlling TTY |
| **No filesystem locks** | `chdir("/")` prevents locking mount points |
| **Clean environment** | `umask(0)` + close all FDs + `/dev/null` stdio |
| **Single instance** | Parent exits → shell prompt returns immediately |

---

## Step-by-Step Breakdown

### 1. First Fork — `fork()`

```c
pid_t pid = fork();
if (pid > 0) exit(0);  // Parent exits
```

**Purpose:** Create a child process that is **not a process group leader**.

- Parent exits → shell gets prompt back immediately
- Child continues, but **inherits parent's process group and session**
- Child **cannot call `setsid()`** if it were a process group leader (POSIX rule)

**Why not just `setsid()` directly?**  
Only a **non-process-group-leader** can call `setsid()`. The first fork guarantees this.

---

### 2. `setsid()` — Create New Session

```c
if (setsid() < 0) exit(1);
```

**What it does:**
- Creates a **new session** → process becomes **session leader**
- Creates a **new process group** → process becomes **group leader**
- **Detaches from controlling terminal** (CTTY) — critical!
- Process has **no controlling terminal** after this

**Result:** The daemon can never accidentally receive terminal signals (SIGINT, SIGTSTP) or be affected by terminal closure.

---

### 3. `signal(SIGHUP, SIG_IGN)` — Ignore Hangup

```c
signal(SIGHUP, SIG_IGN);
```

**Why?** When the session leader (our first child) terminates, the kernel sends `SIGHUP` to all processes in the session (the "orphaned process group" rule). We ignore it so the **second child survives**.

> **Note:** This is technically redundant after the second fork (the second child is in a different session), but it's defensive and handles edge cases.

---

### 4. Second Fork — `fork()` Again

```c
pid = fork();
if (pid > 0) exit(0);  // First child exits
```

**Purpose:** Ensure the daemon **cannot reacquire a controlling terminal**.

- The **second child** is **not a session leader** (the first child was)
- Only a **session leader** can acquire a CTTY (by opening a terminal device)
- Since second child ≠ session leader → **can never get a CTTY again**

**This is the "double-fork" guarantee** — the gold standard for daemonization.

---

### 5. `umask(0)` — Reset File Mode Mask

```c
umask(0);
```

**Why?** The daemon inherits the parent's umask (typically `022`). If the daemon creates files (logs, PID files), you want **predictable permissions**. `umask(0)` means files get exactly the mode you specify in `open()`/`mkdir()`.

---

### 6. `chdir("/")` — Change to Root Directory

```c
chdir("/");
```

**Why?** The daemon inherits the parent's working directory. If that directory is on a mounted filesystem (e.g., `/home/user`), the filesystem **cannot be unmounted** while the daemon holds it open. Changing to `/` (always available) avoids this.

---

### 7. Close All File Descriptors

```c
for (int fd = sysconf(_SC_OPEN_MAX); fd >= 0; fd--) {
    close(fd);
}
```

**Why?** The daemon inherits **all open FDs** from the parent (network sockets, files, pipes). Leaking them:
- Wastes resources
- Prevents parent from closing/reopening files
- Can cause security issues (e.g., inherited socket)

`sysconf(_SC_OPEN_MAX)` gets the system limit (typically 1024 or 4096).

> **Optimization note:** On Linux, `close_range(0, ~0U, 0)` is faster (single syscall), but `sysconf` + loop is portable.

---

### 8. Reopen Stdio to `/dev/null`

```c
open("/dev/null", O_RDONLY);   // FD 0 = stdin
open("/dev/null", O_WRONLY);   // FD 1 = stdout
open("/dev/null", O_WRONLY);   // FD 2 = stderr
```

**Why?** After closing all FDs, the next `open()` calls get **FD 0, 1, 2** (stdin, stdout, stderr). Redirecting them to `/dev/null` ensures:
- No output appears on terminal (requirement: "No error message must appear")
- Reads from stdin return EOF immediately
- Writes to stdout/stderr are discarded silently
- Libraries that assume valid stdio FDs don't crash

---

## Visual: Process Tree Evolution

```
Shell (session leader, has CTTY)
    │
    ├─ fork() #1
    │   Parent (shell) ──exit(0)──► returns to prompt
    │
    └─ Child #1 (same session, same PG)
        │
        ├─ setsid() ──► NEW SESSION, NEW PG, NO CTTY
        │
        ├─ signal(SIGHUP, SIG_IGN)
        │
        ├─ fork() #2
        │   Child #1 ──exit(0)──► terminates, kernel would send SIGHUP
        │                              (ignored by Child #2)
        │
        └─ Child #2 (DAEMON)
            │  • Not session leader → CANNOT acquire CTTY
            │  • No controlling terminal
            │  • umask(0), cwd=/ 
            │  • All FDs closed, stdio → /dev/null
            ▼
        Runs forever in background
```

---

## Signals & Daemon Lifecycle

| Signal | Default Action | Our Handling | Why |
|--------|----------------|--------------|-----|
| `SIGHUP` | Terminate | `SIG_IGN` (in `daemonize`) + `SIG_IGN` (in `main`) | Survive parent logout |
| `SIGTERM` | Terminate | Custom handler → `g_ctx.running = 0` | Graceful shutdown |
| `SIGINT` | Terminate | Same as SIGTERM | Ctrl+C from service stop |
| `SIGCHLD` | Ignore | Custom handler → `reap_children()` | Clean up shell children |
| `SIGPIPE` | Terminate | `SIG_IGN` | Handle broken client connections |

---

## Why This Matters for ft_shield

| Requirement | Daemonize Role |
|-------------|----------------|
| **"Launched as a background process just like a daemon"** | Double-fork + `setsid()` = true daemon |
| **"No error message must appear"** | Stdio → `/dev/null` |
| **"Executed when machine is turned on"** | Init script starts `/bin/ft_shield` which daemonizes itself |
| **"Only one daemon instance"** | Parent exits cleanly → lock file created by daemon |
| **Persistence across reboots** | `/etc/init.d/ft_shield` calls the binary, which daemonizes |

---

## Common Pitfalls Avoided

| Pitfall | How We Avoid It |
|---------|-----------------|
| Single fork only → can reacquire CTTY | **Double fork** |
| Forget `setsid()` → stays in parent's session | `setsid()` after first fork |
| Forget `SIGHUP` ignore → dies on logout | `signal(SIGHUP, SIG_IGN)` |
| Inherit parent's cwd → blocks unmount | `chdir("/")` |
| Inherit open FDs → leaks, security | Close all + reopen stdio |
| Umask restricts created files | `umask(0)` |

---

## Modern Alternatives (Not Used Here)

| Method | Pros | Cons |
|--------|------|------|
| `daemon(3)` (libc) | One-liner | Not portable (BSD vs GNU differ), less control |
| `systemd` service `Type=notify` | Modern, supervised | Requires systemd, not SysV init |
| `fork()` + `setsid()` + `exec()` | Cleaner | More complex for self-daemonizing binary |

**We use manual double-fork** because:
- Required by subject ("You will decide of the launching method. Be creative.")
- Works on **any POSIX system** (Debian 7.0 per subject)
- No external dependencies
- Full control over every step

---

## Testing the Daemon

```bash
# 1. Run as root
./ft_shield
# Should print login and return to prompt IMMEDIATELY

# 2. Verify it's daemonized
ps aux | grep ft_shield
# Should show: /bin/ft_shield (not ./ft_shield)

# 3. Verify no controlling terminal
ps -o pid,ppid,sid,tty,comm -C ft_shield
# TTY should be ?

# 4. Verify stdio redirected
ls -l /proc/$(pidof ft_shield)/fd/
# 0,1,2 all point to /dev/null

# 5. Verify it survives logout
# (Open new SSH session, kill parent shell, daemon persists)
```

---

## Summary

The `daemonize()` function implements the **classic POSIX double-fork daemon pattern**:

1. **Fork** → parent exits (return control to shell)
2. **`setsid()`** → new session, no controlling terminal
3. **Ignore `SIGHUP`** → survive session leader death
4. **Fork again** → guarantee can never reacquire terminal
5. **`umask(0)`** → predictable file permissions
6. **`chdir("/")`** → don't block filesystem unmounts
7. **Close all FDs** → clean slate, no leaks
8. **Reopen stdio to `/dev/null`** → silent operation

This is the **correct, portable, battle-tested** way to daemonize on Unix/Linux. It satisfies every requirement in the subject and produces a robust background service.