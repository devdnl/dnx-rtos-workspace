# initsys - service manager

Starts drivers, mounts and services described by unit files, supervises
services and stops the system before reboot or power off.

## Program

The program `initsys` (appset file `programs/initsys.mk`) has two parts:

- `initsys.c`: early stage, prepares what is needed to read unit files (root
  file system, console, `/etc`) and calls `initsys_run()`; drivers are
  selected by arguments, so the program is the same for all boards,
- `initsys_core.c`: service manager.

Used as the first program (kernel configuration `__OS_INIT_PROG__ "initsys"`) it
replaces `initd`. The early initialization is skipped when `/proc` exists.

The early stage initializes only what is needed to read unit files, selected
by its options (removed from the
arguments of the service manager). Without options only the ROMFS partition is
initialized and there is no console: a default UART would not be the console
of every board.

| option | default | meaning |
|--------|---------|---------|
| `--driver <module>[:<major>[:<minor>[:<node>[:<config>]]]]` | - | driver, repeated, in order of arguments |
| `--gpio <n>` | 0 | GPIO ports 0..n-1 (`/dev/gpio` is port 0), at its position among `--driver` |
| `--console <file>` | none | file of stdin, stdout and stderr of initsys (e.g. `/dev/tty0`), opened after the drivers |
| `--romfs <config>` | `memory_address=0x08080000,block_size=0x80000,access=rdonly` | MEMBLOCK configuration of ROMFS mounted in `/etc` (after the console) |

Empty fields of `--driver` have default values (major 0, minor 0, no node, no
configuration), the configuration is the rest of the text and can contain `:`.
Only drivers needed by the console and `/etc` belong here, other drivers can be
units. An invalid value is reported on the console and the argument is ignored.

The configuration can be checked on PC by `tools/initcheck.py`: arguments of
`__OS_INIT_PROG__` (drivers enabled in the kernel configuration, console, ROMFS)
and unit files (`initsys --check` executed in the simulator). Other
configuration of the project is selected by options:

    tools/initcheck.py --config my-kernel --appset my-appset --romfs-dir my-romfs

Target `make initcheck-app` checks the application configuration, own targets
of the project use the macro `initcheck` of `tools/workspace.mk`:

```make
initcheck-my :
	@$(call initcheck, my-kernel, my-appset, my-romfs)
```

The early stage creates only the root file system with directories `/dev`,
`/tmp`, `/run`, `/mnt`, `/proc`, `/etc` and `/bin`: directories of users
(`/home`) are created by units, e.g. `home.service` of `projects/example/romfs/app/init`.

Without console nothing is printed, services without `tty` have no standard
streams, the emergency shell is not started and the kernel panic information
is not read (it stays for other programs).

Examples of kernel configuration (`__OS_INIT_PROG__` is one line):

    # drivers of initd (e.g. STM32H747), console on UART 0
    "initsys --gpio 12 --driver AFM --driver CLK:0:0:/dev/clk --driver DMA:0:0:/dev/DMA --driver EMI
     --driver UART:0:0:/dev/ttyS0 --driver TTY:0:0:/dev/tty0:input_file=/dev/ttyS0,output_file=/dev/ttyS0
     --console /dev/tty0"

    # console on UART 2 without TTY, other ROMFS geometry
    "initsys --gpio 12 --driver AFM --driver UART:2:0:/dev/ttyS2 --console /dev/ttyS2
     --romfs memory_address=0x080E0000,block_size=0x20000,access=rdonly"

    initsys [-d|--units <units directory>] [-q|--quiet] [--check]

The units directory is `/etc/init` by default, e.g. units in other ROMFS
directory or on other file system mounted by the early stage:

    "initsys ... --console /dev/tty0 --units /etc/units"

At start the welcome line (`Welcome to dnx RTOS <version>!`) is printed, then
a kernel panic or application crash of the previous run of the system
is printed (as `initd` does, 3 s pause). Then the result of each unit started at
boot is printed on the console of initsys, errors are printed before it. Option
`--quiet` (`-q`) disables the welcome line and results, errors and the kernel
panic information are printed also then:

    Welcome to dnx RTOS 3.21.0!

    [  OK  ] SD card controller
    [  OK  ] SD card partitions
    [  OK  ] SD card FAT partition (/mnt)
    initsys: ftpd.service: condition not met, skipped
    [ SKIP ] FTP server
    initsys: logger.service: lua: No such file or directory
    [FAILED] logger.service

The key `description` is printed instead of the unit name, error messages
contain unit names.

## Unit files

Directory `/etc/init`, files `<name>.driver`, `<name>.mount`, `<name>.service`,
lines `key = value`, comments start with `#` (whole line only).

| Key | Units | Meaning (default) |
|---|---|---|
| `description` | all | text printed at boot and by `initctl status` (unit name) |
| `after` | all | required units, started first |
| `wants` | all | optional units, started first |
| `enabled` | all | started at boot (`yes`) |
| `required` | all | failure at boot starts emergency shell (`no`) |
| `late` | all | started after all other units, also units of SD card (`no`): only for the shell of the initsys console, so its prompt is the last line of boot messages; shells on other terminals do not need it. Late units start in name order, so with several of them the console shell must be the last one |
| `condition_exec` | all | command, unit is started only when it finishes with status 0 |
| `module`, `major`, `minor`, `node`, `config` | driver | arguments of `driver_init()` |
| `mode` | driver | octal mode of node |
| `type`, `source`, `target`, `options` | mount | arguments of `mount()` |
| `units` | mount | directory of additional units, relative to `target` |
| `exec` | service | command line |
| `type` | service | `simple` (default) or `oneshot` (waits for end) |
| `timeout` | service | oneshot: maximal time [ms] (30000), 0: no limit |
| `tty` | service | stdin, stdout and stderr (without: output of initsys) |
| `cwd`, `uid`, `gid` | service | working directory (`/`), user |
| `restart` | service | `no` (default), `on-failure`, `always` |
| `restart_delay` | service | first delay [ms], doubled to 30 s (1000) |
| `restart_limit` | service | restarts in 60 s (5), 0: not limited |
| `stop_timeout` | service | time between finish request and kill [ms] (3000) |
| `ready` | service | path which appears when service is ready |
| `ready_timeout` | service | [ms] (5000) |

The service is ready when the `ready` path exists, so the program should
create it as its last initialization step (e.g. a socket or an empty flag
file, not a file which is written later).

Unit names in `after` and `wants` can be written without suffix when the name
is not ambiguous.

## Examples

Units of `projects/example/romfs/app/init` and other typical cases.

### Driver

    # sdmmc0.driver: SD card controller, configuration of the driver
    description = SD card controller
    module = SDMMC
    node = /dev/sdmmc0
    config = bus_wide=4,speed_mode=high,hw_flow_ctrl=yes

    # sd0.driver: partitions of the card, requires the controller
    description = SD card partitions
    module = PART
    node = /dev/sd0
    config = path=/dev/sdmmc0,nodes=/dev/sd0
    after = sdmmc0

    # tty1.driver: second instance of TTY (minor 1)
    description = Virtual terminal 1 (F2)
    module = TTY
    minor = 1
    node = /dev/tty1

    # urandom.driver: node readable by all users
    description = Random number generator
    module = URANDOM
    node = /dev/urandom
    mode = 444

### Mount

    # mnt.mount: FAT partition of the card, units of the card in /mnt/init
    description = SD card FAT partition (/mnt)
    type = fatfs
    source = /dev/sd0-fat32
    target = /mnt
    after = sd0
    units = init

    # tmp.mount: file system with mount options
    description = Temporary files on SD card (/tmp)
    type = flatfs
    source = /dev/sd0p2
    target = /tmp
    options = check
    after = sd0

    # data.mount with required = yes: emergency shell when the partition
    # cannot be mounted at boot
    description = Data partition
    type = ext4fs
    source = /dev/sd0p3
    target = /mnt/data
    after = sd0
    required = yes

    # run.mount: file system without device
    description = Runtime files (/run)
    type = ramfs
    target = /run

### Service

    # netmgr.service: daemon with output on a terminal, started again after error
    description = Network manager
    exec = netmgr --daemon /etc/netmgr.conf
    tty = /dev/tty2
    restart = on-failure
    after = tty2 eth

    # console.service: shell started after other units and again after exit
    description = Root shell on console (F1)
    exec = dsh
    tty = /dev/tty0
    restart = always
    restart_limit = 0
    late = yes

    # home.service: home directories of users, commands in script
    # /etc/init/home.sh (mkdir, chmod, chown; "exit" at the end of the
    # script: no message "Exit" of dsh)
    description = Home directories of users
    exec = dsh /etc/init/home.sh
    type = oneshot

    # user.service: shell of other user in own directory
    description = User shell (F2)
    exec = dsh
    tty = /dev/tty1
    cwd = /home/user
    uid = 1000
    gid = 1000
    restart = always
    restart_limit = 0
    after = tty1 home

    # dmesg.service: oneshot program, units after it wait for its end
    description = Kernel log
    exec = dmesg
    type = oneshot
    timeout = 5000
    after = mnt tmp eth

    # ftpd.service (on the card): started only when the network interface
    # exists, time for clean finish before kill
    description = FTP server
    exec = ftpd /mnt/ftpd.conf
    after = netmgr
    wants = rtc
    condition_exec = dsh -e "test -e /dev/eth"
    restart = on-failure
    restart_delay = 2000
    restart_limit = 3
    stop_timeout = 5000

    # broker.service: units after it are started when the service is ready
    # (the program creates the socket as its last initialization step)
    description = Message broker
    exec = broker --socket /run/broker.sock
    ready = /run/broker.sock
    ready_timeout = 10000
    after = run

    # logger.service: requires ready broker
    description = Logger
    exec = lua /mnt/scripts/logger.lua
    after = broker mnt

    # test.service: not started at boot, only by initctl start test
    description = Hardware test
    exec = hwtest
    tty = /dev/tty3
    enabled = no

Programs `broker`, `hwtest` and file `/mnt/scripts/logger.lua` are examples
only.

## Oneshot without time limit

`timeout = 0` is intended for a oneshot unit waiting for the user, e.g. a
password prompt on the console before a mount:

    # unlock.service
    description = Password of encrypted partition
    exec = unlock /dev/sd0p3
    type = oneshot
    timeout = 0
    tty = /dev/tty0

    # data.mount: after = unlock
    # console.service: after = unlock (no other reader of the console)

initsys is single-threaded: until the unit finishes it does not handle
requests (`initctl`, reboot) and does not restart services.

## Conditions

The command of `condition_exec` is executed after the units of `after` and
`wants` are started, just before the unit (timeout 10 s, output of initsys).
Status 0: the unit is started, other status: the unit is `skipped`.

    condition_exec = dsh -e "test -e /dev/eth0"
    condition_exec = dsh /etc/init/ftpd.cond
    condition_exec = lua /etc/init/mode.lua

- `skipped` is not an error: no emergency shell, also with `required = yes`.
- A unit with a skipped unit in `after` is skipped too, `wants` ignores it.
- The condition is checked again by `initctl start` (also conditions of
  skipped units of `after`) and before each restart of a service.
- `initctl check` does not execute conditions, it only shows them.

## Additional units (e.g. SD card)

A mount unit with the key `units` adds units of a directory of the mounted file
system. The directory is read once, after the first successful mount, and its
enabled units are started then.

    /etc/init/                      (ROMFS, main directory)
        sdmmc0.driver
        sd0.driver                  after = sdmmc0
        mnt.mount                   after = sd0, units = init
        netmgr.service
    /mnt/init/                      (SD card)
        ftpd.service                after = netmgr
        logger.service

- Each additional unit requires its mount unit (implicit `after`): stopping the
  mount stops these units first, restart of the mount starts them again.
- Additional units can depend on units of the main directory, units of the
  main directory cannot depend on additional units.
- A unit with the name of an already loaded unit is ignored: the card cannot
  replace units of `/etc/init`.
- A name without suffix (in `after`, `wants` and `initctl`) is searched first
  in the main directory, e.g. `card` is `card.mount` of `/etc/init` even when
  the card contains `card.service`.
- Errors of additional units are reported but do not start the emergency shell,
  the key `required` is ignored there. A missing directory is not an error.
- Additional units are stopped as other units before reboot and power off,
  before file systems are unmounted.
- `initctl check` checks the additional directories of mounted file systems.

## Control

    initctl status [unit] | start <unit> | stop <unit> | restart <unit>
    initctl check [dir] | reboot | poweroff

`status` is available for all users, other commands only for root. Drivers
cannot be stopped. Stopping a unit stops units which require it (`after`),
restart starts them again.

Requests are served after boot: a `oneshot` unit must not call `initctl`,
`reboot` or `shutdown` (the request waits for the end of the unit).

## Stop of services

The service is asked to finish (`process_terminate()`), the program checks
`process_is_terminate_requested()`. A program which does not check it is killed
after `stop_timeout`.

## Reboot and power off

`reboot` and `shutdown` send the request to initsys: services are stopped in
reverse start order, then all other processes, file systems are synchronized and
unmounted, and the system is restarted or powered off. Without initsys (e.g.
`initd`) these programs only synchronize file systems, as before.

Example units: `projects/example/romfs/app/init` (configuration of `initd` for the application
board).
