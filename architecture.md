# ft_shield — Global Architecture Diagram & Explanation

---

## High-Level Overview

```mermaid
flowchart TB
    subgraph "HOST MACHINE"
        direction TB
        
        subgraph "BOOT TIME"
            INIT[("/etc/init.d/ft_shield\nSysV Init Script")]
        end
        
        subgraph "RUNTIME"
            DAEMON[["ft_shield DAEMON\n/bin/ft_shield\n(PID: /var/run/ft_shield.pid)"]]
            
            subgraph "DAEMON INTERNALS"
                direction LR
                LISTENER[("TCP Listener\nPort 4242")]
                SELECT[["select() Loop\nMultiplexer"]]
                CLIENT_MGR[["Client Manager\nMax 3 Clients"]]
                AUTH[["Auth Engine\n2-Step SHA-512"]]
                SHELL_SPAWN[["Shell Spawner\nforkpty + bash -i"]]
            end
            
            PTY[["Pseudo-Terminal\n(PTY Master/Slave)"]]
            SHELL_PROC[("bash Process\nUID=0 (root)")]
        end
        
        LOCK[(".lock file\n/var/lock/ft_shield.lock")]
        PIDFILE[(".pid file\n/var/run/ft_shield.pid")]
        BINARY[("/bin/ft_shield\nInstalled Binary")]
    end
    
    subgraph "ATTACKER MACHINE"
        NETCAT[("nc localhost 4242\nNetcat Client")]
    end
    
    INIT -->|start| DAEMON
    DAEMON -->|creates| LOCK
    DAEMON -->|writes| PIDFILE
    DAEMON -->|installs| BINARY
    
    NETCAT -->|TCP Connect| LISTENER
    LISTENER --> SELECT
    SELECT --> CLIENT_MGR
    CLIENT_MGR --> AUTH
    AUTH -->|Success| SHELL_SPAWN
    SHELL_SPAWN --> PTY
    PTY <--> SHELL_PROC
    CLIENT_MGR <-->|PTY I/O| PTY
```

---

## Component Breakdown

### 1. Installation Phase (First Run)

```mermaid
sequenceDiagram
    participant User as Root User
    participant Binary as ./ft_shield
    participant FS as Filesystem
    participant Init as /etc/init.d
    participant Daemon as Daemon Process
    
    User->>Binary: ./ft_shield
    Binary->>Binary: check_root() ✓
    Binary->>User: print_login() → "azgaoua"
    Binary->>Binary: is_already_running() → false
    Binary->>FS: install_binary() → copy to /bin/ft_shield
    Binary->>Init: install_init_script() → create /etc/init.d/ft_shield
    Binary->>FS: create_lock_files() → /var/lock + /var/run
    Binary->>Binary: daemonize() → double fork, setsid, /dev/null
    Binary->>FS: write_pid_file() → /var/run/ft_shield.pid
    Binary->>Daemon: run_daemon() ← enters main loop
```

### 2. Daemon Runtime Architecture

```mermaid
flowchart LR
    subgraph "SELECT LOOP (run_daemon)"
        direction TB
        FD_SET[["FD_SET:\n- server_fd\n- client[0].fd\n- client[1].fd\n- client[2].fd\n- client[].pty_master"]]
        SELECT[["select(max_fd+1, &read_fds, NULL, NULL, 1s)"]]
        DISPATCH[["Dispatch Events"]]
    end
    
    subgraph "Event Handlers"
        ACCEPT["accept_client()\n→ New connection\n→ Send WELCOME + Keycode:"]
        READ_CLIENT["handle_client()\n→ Read input\n→ Auth or Command or Shell I/O"]
        READ_PTY["handle_shell_io()\n→ Read shell output\n→ Write to client"]
        REAP["reap_children()\n→ SIGCHLD handler\n→ Cleanup dead shells"]
    end
    
    FD_SET --> SELECT
    SELECT --> DISPATCH
    DISPATCH -->|server_fd ready| ACCEPT
    DISPATCH -->|client_fd ready| READ_CLIENT
    DISPATCH -->|pty_master ready| READ_PTY
    DISPATCH -->|SIGCHLD flag| REAP
```

### 3. Client State Machine

```mermaid
stateDiagram-v2
    [*] --> WAIT_FIRST_PASS : New Connection
    WAIT_FIRST_PASS --> WAIT_FIRST_PASS : Wrong Password
    WAIT_FIRST_PASS --> WAIT_SECOND_PASS : "42" ✓
    WAIT_SECOND_PASS --> WAIT_FIRST_PASS : Wrong Password
    WAIT_SECOND_PASS --> AUTHENTICATED : "4242" ✓
    AUTHENTICATED --> AUTHENTICATED : ? help / unknown
    AUTHENTICATED --> SHELL_MODE : "shell" command
    SHELL_MODE --> AUTHENTICATED : Shell exits (EOF)
    AUTHENTICATED --> [*] : "exit" / "quit"
    SHELL_MODE --> [*] : Client disconnect
    
    note right of WAIT_FIRST_PASS
        Prompt: "Keycode: "
        Compares: crypt(input, hash1)
    end note
    
    note right of WAIT_SECOND_PASS
        Prompt: "Keycode: "
        Compares: crypt(input, hash2)
    end note
    
    note right of AUTHENTICATED
        Prompt: "$> "
        Commands: ?, shell, exit, quit
    end note
    
    note right of SHELL_MODE
        Prompt: (shell's own PS1)
        All I/O → PTY
    end note
```

### 4. Shell Spawning & I/O Flow

```mermaid
sequenceDiagram
    participant Client
    participant Daemon as Daemon (select loop)
    participant PTY as PTY Master
    participant Shell as bash (child)
    
    Client->>Daemon: "shell\n"
    Daemon->>Daemon: spawn_shell()
    Daemon->>PTY: forkpty() → master FD
    Daemon->>Shell: Child: setsid, setuid(0), execl(bash -i)
    Daemon->>Client: "Spawning shell on port 4242\n"
    Daemon->>Daemon: client.state = SHELL_MODE
    
    loop Shell Session
        Client->>Daemon: Command (e.g., "id\n")
        Daemon->>PTY: write(pty_master, "id\n")
        PTY->>Shell: stdin: "id\n"
        Shell->>PTY: stdout: "uid=0(root)...\n"
        Daemon->>Daemon: select() sees pty_master readable
        Daemon->>PTY: read(pty_master, buf)
        Daemon->>Client: write(client_fd, buf)
    end
    
    Shell->>Shell: User types "exit"
    Shell->>PTY: EOF on master
    Daemon->>Daemon: read() returns 0
    Daemon->>Daemon: cleanup_shell()
    Daemon->>Client: "Shell closed.\n$> "
    Daemon->>Daemon: client.state = AUTHENTICATED
```

### 5. Persistence & Boot Flow

```mermaid
flowchart TB
    BOOT[("System Boot\nRunlevel 2/3/4/5")]
    INIT_D[["/etc/init.d/ft_shield\n(start)"]]
    DAEMON_BIN[["/bin/ft_shield"]]
    DAEMON_PROC[["Daemon Process\n(PID written to /var/run/ft_shield.pid)")]
    PORT[("Port 4242\nLISTEN")]
    
    BOOT --> INIT_D
    INIT_D -->|Executes| DAEMON_BIN
    DAEMON_BIN -->|Daemonizes| DAEMON_PROC
    DAEMON_PROC -->|Binds| PORT
    
    style BOOT fill:#f9f,stroke:#333
    style INIT_D fill:#bbf,stroke:#333
    style DAEMON_BIN fill:#bfb,stroke:#333
    style DAEMON_PROC fill:#bfb,stroke:#333
    style PORT fill:#fbf,stroke:#333
```

---

## Data Flow Summary

| Phase | Input | Processing | Output |
|-------|-------|------------|--------|
| **Install** | `./ft_shield` (running as root) | Copy self to `/bin/ft_shield`, write init script, create lock dirs | Persistent binary + service |
| **Boot** | Init system | Execute `/bin/ft_shield` → daemonize | Background daemon on :4242 |
| **Connect** | `nc localhost 4242` | `accept()` → new client struct | "Welcome + Keycode:" |
| **Auth 1** | "42\n" | `crypt("42", hash1) == hash1` | "Keycode:" (step 2) |
| **Auth 2** | "4242\n" | `crypt("4242", hash2) == hash2` | "$> " (authenticated) |
| **Command** | "shell\n" | `forkpty()` + `execl(bash -i)` | "Spawning shell..." |
| **Shell I/O** | Client keystrokes | `write(pty)` → shell → `read(pty)` → `write(client)` | Interactive root shell |
| **Exit Shell** | "exit\n" (in shell) | Shell exits → PTY EOF → `cleanup_shell()` | Back to "$> " |
| **Disconnect** | "exit\n" (at $>) | `remove_client()` → close FD | Connection closed |

---

## File System Footprint

```
/bin/ft_shield              ← Installed binary (755, root:root)
/etc/init.d/ft_shield       ← SysV init script (755, root:root)
/var/run/ft_shield.pid      ← PID file (created at runtime)
/var/lock/ft_shield.lock    ← Lock file (created at runtime, contains PID)
/proc/<pid>/fd/0,1,2        ← All → /dev/null (after daemonize)
/proc/<pid>/fd/<n>          ← Socket (port 4242) + Client FDs + PTY Masters
```

---

## Network View

```mermaid
flowchart LR
    subgraph "Server (Victim Machine)"
        PORT4242[(":4242\nLISTEN")]
        CLIENT1[("Client 1\nESTABLISHED")]
        CLIENT2[("Client 2\nESTABLISHED")]
        CLIENT3[("Client 3\nESTABLISHED")]
        QUEUE[("Backlog\nMax 3")]
    end
    
    PORT4242 --> QUEUE
    QUEUE --> CLIENT1
    QUEUE --> CLIENT2
    QUEUE --> CLIENT3
    
    style PORT4242 fill:#f96,stroke:#333
    style CLIENT1 fill:#9f9,stroke:#333
    style CLIENT2 fill:#9f9,stroke:#333
    style CLIENT3 fill:#9f9,stroke:#333
```

- **Max 3 simultaneous clients** (`MAX_CLIENTS = 3`)
- **Backlog = 3** (`listen(fd, MAX_CLIENTS)`)
- **Non-blocking I/O** via `fcntl(fd, F_SETFL, O_NONBLOCK)`
- **1-second select timeout** for periodic reaping

---

## Security Boundaries

```
┌─────────────────────────────────────────────────────────────┐
│                    ROOT PRIVILEGES                          │
│  ┌─────────────────────────────────────────────────────┐   │
│  │ DAEMON PROCESS (UID=0)                              │   │
│  │  • Binds privileged port 4242                       │   │
│  │  • Installs to /bin, /etc/init.d                    │   │
│  │  • Creates /var/run, /var/lock                      │   │
│  │  • Spawns shell as root                             │   │
│  └─────────────────────────────────────────────────────┘   │
│                           │                                 │
│         forkpty() + setuid(0) + execl()                     │
│                           ▼                                 │
│  ┌─────────────────────────────────────────────────────┐   │
│  │ SHELL PROCESS (UID=0)                               │   │
│  │  • Full root access                                 │   │
│  │  • Interactive bash via PTY                         │   │
│  │  • Inherits daemon's environment                    │   │
│  └─────────────────────────────────────────────────────┘   │
└─────────────────────────────────────────────────────────────┘
```

---

## Mandatory Requirements Mapping

| Subject Requirement | Implementation |
|---------------------|----------------|
| Binary only runs as root | `check_root()` → `geteuid() == 0` |
| Shows login on stdout | `print_login()` → `getlogin()`/`SUDO_USER` |
| Creates `/bin/ft_shield` | `install_binary()` via `readlink(/proc/self/exe)` |
| Executes on boot | `install_init_script()` → `/etc/init.d/ft_shield` |
| Runs as daemon | `daemonize()` → double-fork + `setsid()` |
| Single instance | Lock file + PID check (`is_already_running()`) |
| Port 4242 | `#define FT_SHIELD_PORT 4242` |
| 3 simultaneous clients | `MAX_CLIENTS 3` + `select()` multiplexing |
| Secured password | SHA-512 crypt hashes (`$6$`), no clear text |
| Root shell on demand | `spawn_shell()` → `forkpty()` + `execl(bash -i)` |
| No error messages | Stdio → `/dev/null`, silent failures |

---

## Build & Deploy

```mermaid
flowchart LR
    SRC[("Source\nsrc/*.c\ninclude/*.h")] 
    MAKE[["Makefile"]]
    BIN[("ft_shield\nBinary")]
    INSTALL[["make install\n(or run as root)"]]
    TARGET[("/bin/ft_shield\n/etc/init.d/ft_shield")]
    
    SRC --> MAKE
    MAKE --> BIN
    BIN --> INSTALL
    INSTALL --> TARGET
    
    style SRC fill:#bbf,stroke:#333
    style BIN fill:#bfb,stroke:#333
    style TARGET fill:#fbf,stroke:#333
```

```bash
# Build
make clean && make

# Install (requires root)
sudo make install
# OR just run (self-installs)
sudo ./ft_shield

# Manage service
service ft_shield start|stop|restart|status

# Test
nc localhost 4242
# Keycode: 42
# Keycode: 4242
# $> shell
# Spawning shell on port 4242
# id
# uid=0(root) gid=0(root) groups=0(root)
```

---

## Summary

ft_shield is a **self-installing, persistent, multi-client daemon** that:
1. **Installs itself** to system directories on first run
2. **Daemonizes properly** using double-fork pattern
3. **Listens on port 4242** for up to 3 clients
4. **Authenticates via 2-step hashed passwords** (no clear text)
5. **Spawns interactive root shells** via PTY on demand
6. **Survives reboots** via SysV init script
7. **Leaves no trace** on stdout/stderr (silent operation)

All implemented in **standard C99 + POSIX** with only `-lcrypt` dependency.