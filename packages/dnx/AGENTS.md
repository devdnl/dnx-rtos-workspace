# AGENTS.md — programs and libraries of dnx RTOS

Details of the programs (`apps/`) and libraries (`libs/`) of dnx RTOS. Rules for all
programs and libraries (structure, `PROGRAM_PARAMS`, no global variables) are in
the main `AGENTS.md`. Paths are relative to the workspace.

## libc

- libc streams (`packages/dnx/libs/libc/source/stream.c`): regular files are fully
  buffered (`BUFSIZ`, buffer allocated at the first read/write), other files
  (terminals, pipes, devices) and `stderr` are unbuffered, so programs that
  read keys from the terminal, share a descriptor with a child process or mix
  `printf()` with `write()` on a terminal work as without buffering.
  `setvbuf()`/`setbuf()` (all modes, own buffer), `ungetc()` (one character),
  `fflush(NULL)` and `flockfile()`/`getc_unlocked()`/`putc_unlocked()` are
  supported; `FILE` has a recursive lock. Output streams are flushed by
  `exit()`, at return from `main()` (kernel calls `at_exit` of the process
  attributes, set by libc) and by `process_create()`/`system()` before the
  child is started; a killed process loses its buffered data. When a program
  writes a regular file with `write()` on `fileno(f)` too, call `fflush(f)`
  before. On an unbuffered stream a short read sets the EOF indicator and
  `getc()` does not check it before reading (keyboard polling, CTRL+C).
  `struct _libc_file` and `_libc_app_ctx_t` are shared between the libc of
  the parent and of the child process (stdin/stdout/stderr are created by
  the parent's libc), so all appsets must be built with the same libc.
  Speed: `perf -b stdio [-f dir]` (buffered and unbuffered streams);
  tests: `stdiotest` in `sim-env/testappset`.
- Temporary files: `tmpfile()`, `mkstemp()` (`stdlib.h`) and `tmpnam(buf)`
  create unique names (`O_CREAT | O_EXCL`) in `P_tmpdir` (libc flag
  `__LIBC_TMP_DIR__`, default `/tmp`); `tmpfile()` removes the name just after
  creation (ramfs keeps data of removed open file until the last close, as
  POSIX `unlink()`), other file systems remove it at `fclose()`.
- newlib of the toolchain supplies only `libm`, string functions and `qsort()`.
  `memcpy()`, `memmove()`, `memset()` are in `libc/source/memcpy.c` (the same
  code as `kernel/src/lib/memcpy.c`, change both files). `__errno()` called by
  `libm` is in `concurrent.c`: newlib must not add static data to the appset
  (`.data` of the appset is not initialized when RAM address is 0). Check with
  `arm-none-eabi-size` that `data` and `bss` of `<appset>.elf` are 0.
- Atomic test and set of libc (futex, heap lock: `libc/source/atomic.h`):
  C11 `atomic_flag` (ldrex/strex) on CPUs with `__ARM_FEATURE_LDREX`, kernel
  `SYSCALL_ATOMICTAS` on Cortex-M0+ (compiler generates not atomic code). A
  multicore port whose ldrex/strex do not work between cores sets
  `-D__DNX_ATOMIC_KERNEL__` in `CPUCONFIG_CFLAGS` of both the kernel config
  (`cpu_flags.h`) and the appset projects (`project_flags.h`); libc checks
  the kernel at heap creation (mismatch: `malloc()` fails, `ENOTSUP`).
- Socket options: `setsockopt()`/`getsockopt()` (POSIX, descriptor) and
  `socket_setopt()`/`socket_getopt()` (`SOCKET *`) of `dnx/net.h` (also
  `sys/socket.h`), levels and names with values of Linux: `SOL_SOCKET`
  (`SO_RCVTIMEO`/`SO_SNDTIMEO` struct timeval: 0 no limit, shorter than 1 ms
  no waiting; `SO_TYPE`, `SO_ERROR`, `SO_RCVBUF`, `SO_KEEPALIVE`),
  `IPPROTO_IP` (`IP_ADD_MEMBERSHIP`/`IP_DROP_MEMBERSHIP` with `struct ip_mreq`
  in dnx address format, max 4 groups of socket, left at close),
  `IPPROTO_TCP` (`TCP_NODELAY`, `TCP_KEEPIDLE`, `TCP_KEEPINTVL`/`TCP_KEEPCNT`
  with `__NETWORK_LWIP_TCP_KEEPALIVE__`). `socket_set_recv_timeout()` and
  `socket_set_send_timeout()` (milliseconds, 0: no waiting) are inline
  wrappers of the timeouts. Kernel: syscalls `NETSETOPT`/`NETGETOPT`,
  `_net_socket_setopt()`/`_net_socket_getopt()` of `netm.c` (timeouts and
  `SO_TYPE` for all families, other options by family: INET), not supported
  option: `ENOPROTOOPT`. Test: `sockopttest` of `sim-env/testappset`
  (`kernel: socket options`).

## libc size flags

Flags of `config/<appset>/libc/libc_flags.h` reduce flash usage of libc
(default: everything enabled; missing flag in older configuration means
enabled): `__LIBC_ERRNO_STRING_LEN__` (`strerror()`/`perror()`: 0 empty,
1 number, 2 errno name, 3 description), `__LIBC_PRINTF_FLOAT__` (0 none,
1 `%f %e %g`, 2 also `%a`; disabled conversion prints `?`, Lua needs it),
`__LIBC_PRINTF_WIDE__` (`%lc`, `%ls`), `__LIBC_SCANF_FLOAT__` (disabled:
scanning stops), `__LIBC_STREAM_BUFFERING__` (off: all streams unbuffered).
Only functions linked by programs cost flash (`--gc-sections`), so the flags
are for features inside commonly linked functions.

## Users and file permissions

Kernel flag `__OS_ENABLE_PERMISSIONS__` (see `kernel/AGENTS.md`) and libc flag
`__LIBC_PERMISSIONS_ENABLE__` (off: `getuid()`/`getgid()` return 0,
`setuid()`, `setgid()`, `thread_setuid()`, `thread_setgid()`,
`process_create_as()` fail with `ENOSYS`, `umask()` returns 0) enable users:
`uid`/`gid` of threads (`setuid()`/`setgid()` change all threads of the
process as POSIX, `thread_setuid()`/`thread_setgid()` of `dnx/thread.h`
only the calling thread), per-process umask (022),
owner and mode checks of files, root-only syscalls (mount, chown, modprobe,
network configuration, reboot, …) and kill of own processes only. Programs:
`su [-c cmd] [user]` (privileged program: users give password of the
account, service `shell`; root without password), `sudo [-u user] <command>` (privileged program
declared by `PROGRAM_PARAMS_FLAGS(sudo, …, PROGRAM_FLAG_PRIVILEGED)`: runs as
root, asks for password of the calling user, user needs password line with
service `sudo`, e.g. `passwd -s shell,sudo bob`; waits for the command and
returns its status), `id`, `whoami`, `chown <user|uid>[:<gid>]
<files>`, `chmod <octal mode>`, `ls` (uid, gid columns), `top` (UID column),
`passwd` (privileged program: root manages accounts, `-u <uid> -G <gid>
-H <home> -S <shell>` change account of existing user without password;
users change own existing passwords after the current password is checked).
Process statistics (`process_stat_t`, Lua
`dnx.proc.stat()`) contain effective `uid`/`gid` of the main thread.
`getuid()`/`getgid()` return real IDs (user that started the process),
`geteuid()`/`getegid()` effective IDs: check privileges by `geteuid()`.
`login [-l] [prog]` (started by root, e.g. initd) and `telnetd` start the
shell of the account (default: prog, dsh / program of telnetd) in its home
directory by `process_create_as()`; `login` waits for the end of the session
(the terminal is not shared with the parent) and ends, with `-l` it shows the
login prompt again (terminal of initd). `su [-] [-c cmd] [user]` starts the
shell of the account (`-`: in its home directory), `cd` of `dsh` without
argument (or `~`) changes to the home directory, `ftpd` calls `thread_setgid()`/`thread_setuid()` in the
session thread (fallback without permissions: `ENOSYS`). `initd`/`siminit`
make `/tmp`, `/run` 0777 and `/dev/null`, `/dev/zero` 0666,
`/dev/urandom` 0444 (other devices: root only). The `passwd` file is created
with mode 0644 (user names for all: `dsh` prompt `user@host:path`, `id`,
`whoami`), the `shadow` file with mode 0600. Paths: libc flags
`__LIBC_PASSWD_FILE__`, `__LIBC_SHADOW_FILE__` (default accounts, ROMFS),
`__LIBC_PASSWD_RW_FILE__`, `__LIBC_SHADOW_RW_FILE__` (changes; the writable
files are used when the writable passwd file exists); keep writable files on
a file system with modes (not FAT). `tools/mkpasswd.py` creates lines of both
files. With
`__LIBC_PERMISSIONS_ENABLE__` `dsh` needs the `auth` library in the appset.
Test: `sim-env/tests/perm.lua`.
Programs must not depend on the kernel flag; use the libc flag or the
`ENOSYS` result.

## Libraries

- Full-screen terminal programs (`nano`, `mc`, `dialog`, `tuidemo`) use
  `packages/dnx/libs/libtui` (`tui.h`): tty raw mode (`IOCTL_TTY__RAW_MODE_ON/OFF`),
  screen buffers with differential refresh (slow serial links), key decoder
  (xterm/VT100/minicom sequences, Esc+digit as F key), modal boxes
  (`tui_msgbox`, `tui_question`, `tui_inputbox`, …) and `tui_suspend`/
  `tui_resume` for starting other programs, `tui_scroll` (full-width scroll
  hint: terminal scrolls rows instead of sending them). Blank areas are
  sent as screen clear / erase to end of line with background color (BCE
  terminals; `tui_set_bce(tui, false)` limits it to default background).
  `keytest` shows raw key codes.
  `mc` packs marked or current entries to `.tar.gz` (F2) by the `tar` program;
  the key label is shown only when `tar` is found (`/bin`, `confstr(_CS_PATH)`).
  Alt+I shows information about the file or directory (content counted).
  libtui and its programs can be built and tested on Linux with
  `-DTUI_PORT_POSIX` (termios port); dnx program macros need a small shim.
- Lua (third-party, keep changes minimal): `packages/dnx/libs/lua/ldnxlib.c` adds
  `io.popen()` (program started without shell; output/input through a
  temporary file in `/run`, so it is not streamed). configtool runs on the
  target with `lua configtool-cli.lua <config.h>` and the `dialog` program.
- `packages/dnx/libs/luadnx` (MIT) contains Lua bindings to dnx services, preloaded
  by the `lua` program with `luadnx_openlibs()`: `lfs` (LuaFileSystem 1.8
  compatible), `dnx.sys` (system info, memory, CPU load, syslog, reboot,
  sleep), `dnx.proc` (spawn/run/wait/kill, process and thread statistics) and
  `dnx.spi` (`transceive(path, frame, ...)`: full duplex SPI transfer by
  `IOCTL_SPI__TRANSCEIVE`, all frames in one CS activation; `ENOTSUP` when
  the kernel is built without the SPI driver). Functions return
  `nil, message, errno` on error. Do not duplicate Lua standard library
  functionality there. Test script:
  `packages/dnx/libs/luadnx/test/luadnx_test.lua` (run on target).
- `packages/dnx/libs/fwcrypt` verifies and decrypts firmware files of
  `tools/fwcrypt.py` (format in `fwcrypt.h`: 64-byte header, AES-256-CTR
  payload, Ed25519 signature of SHA-256 of header and cipher text). SHA-256
  and AES use `/dev/crypto` (CRYPTO driver, hardware when present), Ed25519
  verification is software (`ed25519.c`, from TweetNaCl, heap work area,
  ~2 KiB stack). `fwcrypt_decrypt()` verifies the whole file before the first
  output and hashes it again while decrypting; output may be used only when
  it returns 0. Program `fwcrypt` (info/verify/decrypt, raw 32-byte key
  files); simtest `fwcrypt: *`. Documentation: `guide/fwcrypt.md`.

## Programs

- Program `tar` (`packages/dnx/apps/tar`): ustar archives with pax headers for long
  names, gzip by zlib (`-z`; reading detects gzip). Compression uses a 4 KiB
  deflate window and memory level 4 (~30 KiB RAM, `COMPRESS_*` in `tar.c`),
  decompression needs ~45 KiB (32 KiB window). Regular files and directories
  only (no links, devices; mtime not restored: no `utime()` in libc).
  `-f -` is stdin/stdout (`tar -czf - /etc | nc ...`).
- File tools in `packages/dnx/apps`: `find` (tests `-name/-iname/-path/-type/-size/
  -mtime/-mmin/-newer/-empty`, actions `-print/-delete/-exec CMD {} ';'`,
  operators `! -a -o ( )`, `-maxdepth/-mindepth/-depth`; `-exec` starts the
  command by `process_create()` with arguments in single quotes),
  `sha256sum` (`-c`), `head`, `tail` (`-f` polls the file, finishes on CTRL+C
  or `process_terminate()`), `wc`, `mv` (`rename()`, between file systems
  copy and remove on `EXDEV`), `ps` (`process_stat_seek()`,
  user names by `auth`) and `kill` (TERM = `process_terminate()`, the program
  must check `process_is_terminate_requested()`; KILL = `process_kill()`).
  Simulator tests `tools: *` (`tools/simtest.py`).
- Program `hexed` (`packages/dnx/apps/hexed`, libtui): hexadecimal editor in
  overwrite mode (file size never changes, so block/character devices can be
  edited). The file is not loaded: the visible part is read to a window buffer
  (aligned to 512 B), changed bytes are kept in a sorted list (offset, value)
  and only they are written on save; undo records are limited (`UNDO_MAX`),
  bigger fills are written directly after confirmation. `mc` opens it by
  Shift+F4 / Alt+H. Simulator tests `hexed: *`.
- System services in `packages/dnx/apps`: `syslogd` (datagrams of `syslog()`
  of libc, `syslog.h`, to UDS socket `_PATH_LOG` `/run/syslog.sock`; file
  `-O` (default `/var/log/messages`) rotated at `-s` KiB to FILE.0..N-1 `-b`,
  remote server `-R host[:port]` (UDP 514), kernel log `-K`), `logger`,
  `logread` (`-a` rotated files, `-n`, `-f`), `crond` (system table
  `/etc/crontab` with user field, tables of users `/var/spool/cron/<user>`,
  read again when changed, commands by `__LIBC_SYSTEM_PROG__` as the user in
  its home, output to syslog; time parser `crond/cronparse.h` shared with
  `crontab`, privileged program), `mdnsd` (mDNS HOST.local, DNS-SD services
  `-s 'Instance,_http._tcp,80,txt'`, resolver `-r name.local`; socket bound
  to port 5353, group joined by `IP_ADD_MEMBERSHIP`). The interface driver
  passes multicast frames after `IOCTL_ETHIF__SET_MULTICAST` (first joined
  group, `igmp_mac_filter` of `inet.c`). `/dev/null` is ZERO driver major 1
  (read: end of file).
- Transfer and hardware tools in `packages/dnx/apps`: `sb`/`rb` (YMODEM batch,
  XMODEM `-x`, through the terminal of the program in tty raw mode or serial
  device `-d`; protocol part `sb/ymodem.h`; compatible with lrzsz `lsb`/`lrb`
  and minicom), `mqtt_pub`/`mqtt_sub` (libmqtt, options of mosquitto tools,
  common part `mqtt_pub/mqttcli.h`), `i2cdetect`/`i2cget`/`i2cset` (bus number:
  temporary device file in `/run` by `driver_init()`, root; or device file of
  the bus; `i2cdetect/i2cbus.h`), `i2ctest` (master and slave mode, two buses
  connected by wires), `spitool` (full duplex transfer of SPI device),
  `gpioget`/`gpioset` (pins PA5, port.pin; `gpioget/gpiopin.h`),
  `owscan` (1-Wire SEARCH ROM, thermometers `-t`), `memtest` (heap buffer or
  address `-a` with `-f`, bandwidth `-b`), `flashtool` (NORFLASH info, read,
  write with verify, erase, blank, CRC32, dump), `cansend`/`candump` (frames
  in can-utils format). Simulator tests: `board: hwtools`, `board: services`
  (syslog, cron, MQTT), `board: mdns` (mDNS client of the board:
  `net mdns <name> <type>`, multicast of `models/netdev.lua`), `tools: sb/rb`
  (YMODEM peer of `simtest.py` on UART:1).
- `mkext` writes ext2/3/4 layout itself (no lwext4): every group starts with
  its metadata, root, lost+found and journal in group 0; ext4 has extents and
  metadata_csum, groups 1.. not initialized (lazy init by driver); ext2/3
  write all bitmaps and inode tables.
- WireGuard: `netmgr` creates the interface by `ifadd(<name>, NET_FAMILY__INET,
  "wireguard")` and configures it by `ifup()` with `NET_INET_wg_config_t`
  (sections `[interface:<name>]` with `type = wireguard`, `[IP:<name>]`,
  `[peer:<name>:<peer>]`), program `wg` creates keys and shows status
  (`NET_INET_wg_status_t`). Simtest `wireguard` (`--tap`) uses the Python
  client `tools/wgpeer.py`. Documentation: `guide/wireguard.md`.
- `netmgr --conf-reload` does not interrupt networks with unchanged
  configuration (hash of sections).
