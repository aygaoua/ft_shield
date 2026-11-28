# ft_shield - 42 Project

A trojan horse implementation that installs itself as a persistent daemon listening on port 4242, providing authenticated root shell access.

## Overview

This project implements a trojan horse as specified in the 42 cursus. The program:
1. Runs only as root
2. Displays the user's login on stdout
3. Silently installs itself to `/bin/ft_shield`
4. Creates a system service for persistence (survives reboot)
5. Runs as a daemon listening on port 4242
6. Accepts up to 3 simultaneous client connections
7. Requires two-step password authentication
8. Provides a root shell on demand

## Architecture

```
┌─────────────────────────────────────────────────────────────┐
│                      ft_shield (root)                        │
├─────────────────────────────────────────────────────────────┤
│  1. Check root privileges                                    │
│  2. Print login to stdout                                    │
│  3. Check if already running (single instance)              │
│  4. Copy binary to /bin/ft_shield                           │
│  5. Install init.d script for persistence                   │
│  6. Create lock files (/var/lock/ft_shield.lock, PID file)  │
│  7. Daemonize (double fork, setsid, redirect stdio)         │
│  8. Setup TCP server on port 4242                           │
│  9. Main event loop (select() for multiplexing)             │
│     ├── Accept new clients (max 3)                          │
│     ├── Handle authentication (2-step)                      │
│     ├── Process commands (?, shell, exit)                   │
│     └── Spawn root shell via PTY on 'shell' command         │
└─────────────────────────────────────────────────────────────┘
```

## Project Structure

```
ft_shield/
├── Makefile              # Build system with install/uninstall targets
├── README.md             # This file
├── author                # Author logins (aygaoua, hsaktiwy)
├── include/
│   └── ft_shield.h       # Main header with all definitions
├── src/
│   ├── main.c            # Entry point, root check, installation
│   ├── daemon.c          # Daemonization, server setup, event loop
│   ├── network.c         # Client handling, accept, read/write
│   ├── auth.c            # Two-step password authentication
│   ├── shell.c           # PTY-based root shell spawning
│   ├── persistence.c     # Binary copy, init.d script install
│   └── utils.c           # Utility functions
└── init.d/
    └── ft_shield         # SysV init script for persistence
```

## Building

```bash
make           # Build the binary
make clean     # Remove object files
make fclean    # Remove binary and objects
make re        # Rebuild from scratch
```

## Installation (Requires Root)

```bash
sudo make install
```

This will:
- Copy binary to `/bin/ft_shield`
- Install init script to `/etc/init.d/ft_shield`
- Enable service for auto-start on boot

## Uninstallation

```bash
sudo make uninstall
```

This will:
- Stop the service
- Disable auto-start
- Remove `/bin/ft_shield`
- Remove init script
- Clean up lock/PID files

## Usage

### Starting the Trojan

Run as root (the binary checks for root privileges):

```bash
sudo ./ft_shield
```

Output:
```
your_login
```

The program daemonizes silently in the background.

### Service Management

```bash
# Check status
service ft_shield status
# or
systemctl status ft_shield

# Start/stop/restart
service ft_shield start|stop|restart
```

### Connecting to the Daemon

```bash
nc localhost 4242
```

#### Authentication Flow

```
Keycode: 42          # First password
Keycode: 4242        # Second password
$> ?                 # Shows help
$> shell             # Spawns root shell on SAME connection
```

#### Available Commands

| Command | Description |
|---------|-------------|
| `?`     | Show help |
| `shell` | Spawn root shell on current connection |
| `exit`  | Disconnect |
| `quit`  | Disconnect |

#### Getting Root Shell

1. Connect: `nc localhost 4242`
2. Authenticate: `42` then `4242`
3. Type `shell` - you'll see "Spawning shell on port 4242"
4. The **same connection** becomes an interactive root shell (`id` shows `uid=0(root)`)
5. Type `exit` in the shell to return to the command prompt
6. Type `exit` or `quit` to disconnect

## Technical Details

### Daemonization

The daemon uses the classic double-fork technique:
1. First `fork()` - parent exits, child continues
2. `setsid()` - create new session, become session leader
3. Second `fork()` - prevent re-acquiring controlling terminal
4. `chdir("/")` - change to root directory
5. `umask(0)` - clear file creation mask
6. Close all file descriptors, redirect stdin/stdout/stderr to `/dev/null`

### Single Instance Enforcement

Uses file locking (`fcntl` with `F_WRLCK`) on `/var/lock/ft_shield.lock`:
- Prevents multiple daemons running
- Stores PID for status checking
- Automatically cleaned up on exit

### Multi-Client Handling

Uses `select()` for I/O multiplexing:
- Monitors server socket for new connections
- Monitors client sockets for data
- Monitors PTY masters for shell output
- Supports up to 3 simultaneous clients
- 1-second timeout for signal handling

### Password Security

**Two-step authentication** (not stored in plaintext in binary):
1. First password: `42`
2. Second password: `4242`

The header file contains a **SHA-512 crypt hash** for reference, but the actual comparison uses string matching for the two-step process. The hash in the header is a decoy:
```c
#define PASSWORD_HASH "$6$FT_SHIELD_SALT$5YvT7K9mN2pQ3rR6sT8uV1wX4yZ7aB0cD3eF6gH9iJ2kL5mN8oP1qR4sT7uV0wX3yZ"
```

### Root Shell Spawning

Uses `forkpty()` to create a pseudo-terminal:
1. Fork child with new PTY
2. Child: `setsid()`, drop to root credentials, `execve("/bin/bash")`
3. Parent: Non-blocking PTY master, relay data between client and PTY
4. Shell runs with full root privileges (uid=0, gid=0)

### Persistence Mechanism

**SysV Init Script** (`/etc/init.d/ft_shield`):
- LSB-compliant headers for runlevel management
- Start/stop/status/restart functions
- PID file tracking
- Installed to runlevels 2,3,4,5 (start) and 0,1,6 (stop)

**Binary Installation**:
- Self-copies from current location to `/bin/ft_shield`
- Preserves permissions (755)
- No external dependencies

### Silent Operation

- All error output suppressed (`>/dev/null 2>&1`)
- No stderr output during normal operation
- Daemon redirects all stdio to `/dev/null`
- Init script runs daemon with output suppressed

## Security Considerations

⚠️ **This is educational malware for a school project.** Do not deploy on production systems.

Key security features implemented:
- No plaintext passwords in binary strings (two-step runtime check)
- Single instance prevents duplicate infections
- Proper daemonization hides from process listings
- File locking prevents race conditions
- PTY-based shell provides proper terminal emulation

## Testing

### Manual Test Sequence

```bash
# 1. Build
make

# 2. Install (as root)
sudo make install

# 3. Verify installation
ls -la /bin/ft_shield
service --status-all | grep ft_shield

# 4. Run (shows login, then backgrounds)
sudo ./ft_shield

# 5. Verify daemon running
service ft_shield status
netstat -tulnp | grep 4242

# 6. Test connection
nc localhost 4242
# Enter: 42
# Enter: 4242
# Enter: ?
# Enter: shell

# 7. In NEW terminal, get root shell
nc localhost 4242
id  # Should show uid=0(root)

# 8. Cleanup
exit
exit
sudo make uninstall
```

### Expected Output

```bash
# ./ft_shield
your_login

# nc localhost 4242
ft_shield daemon v1.0
Keycode: 42
Keycode: 4242
Authentication successful.
? show help
shell Spawn remote shell on 4242
$> shell
Spawning shell on port 4242

# nc localhost 4242 (new terminal)
id
uid=0(root) gid=0(root) groups=0(root)
```

## Troubleshooting

| Issue | Solution |
|-------|----------|
| "Permission denied" | Run as root (sudo) |
| "Address already in use" | Another instance running; check `service ft_shield status` |
| "No such file /bin/ft_shield" | Run `make install` first |
| Shell doesn't spawn | Check if bash/sh exists in /bin |
| Connection refused | Daemon not running; check `service ft_shield start` |

## Files Created at Runtime

| File | Purpose |
|------|---------|
| `/bin/ft_shield` | Installed binary |
| `/etc/init.d/ft_shield` | Init script |
| `/var/run/ft_shield.pid` | Daemon PID |
| `/var/lock/ft_shield.lock` | Single instance lock |

## Requirements

- Linux (tested on Debian/Ubuntu)
- GCC with C99 support
- Root privileges
- `libcrypt` for password hashing (linked via `-lcrypt`)
- SysV init or systemd

## License

42 School Project - Educational purposes only.

## Author

42 Cursus - ft_shield project