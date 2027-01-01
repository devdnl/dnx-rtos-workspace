#!/usr/bin/env python3
# ==================================================================================================
# @file   simtest.py
#
# @author Daniel Zorychta
#
# @brief  Automatic tests of dnx RTOS started in the POSIX simulator (no hardware needed).
#
#         The simulator is started in the pseudo terminal, test programs are executed in the dsh
#         shell and their SUMMARY lines are checked. Tests:
#           - boot (shell available, simulator platform),
#           - users and file permissions (sim-env/tests/perm.lua: su, ramfs, flatfs, FAT mount options),
#           - partitions (sim-env/tests/part.lua: GPT nodes of PART driver, fdisk on disk 5),
#           - driver configuration strings (sim-env/tests/devcfg.lua, modprobe -c), UART:1 is
#             connected to the host pseudo terminal and its configuration is checked by termios,
#           - board model (sim-env/boards/test.lua): GPIO, I2C, SOFTI2C, SOFTSPI, I2CEE/eefs, DS2482/DS18B20 (1-Wire),
#             PN532 NFC (I2C, simulated MIFARE Classic card), SPI, SPIEE/eefs, MCP23S17 (dnx.spi),
#             DAC5571, ADS8332, MCP960x, AS5048B, A1335, DS28EC20, ADS1100, ADS1110, ADS112C04
#             and DRV8711 models, PWM and IRQ drivers,
#             UART (echo, NMEA GPS), Ethernet (netdev models: ping, UDP, TCP by nc program),
#             mDNS (mdnsd, multicast), hardware tools (i2cdetect/i2cget/i2cset, gpioget/gpioset,
#             spitool, flashtool, owscan, memtest), services (syslogd, logger, logread, crond,
#             crontab, mqtt_pub/mqtt_sub),
#             authentication (/dev/urandom, passwd, logins of telnetd, ftpd,
#             mqtt_broker) and SDSPI/ext2 tests (sim-env/tests/*.lua) executed by dnx Lua
#             interpreter, fstest on ext2
#             on SD card model (SDSPI driver), board panel protocol (socket of tools/simpanel.py,
#             also controls of udp_sensor.panel()),
#           - fstest on ramfs (/tmp) and hostfs (/host, temporary host directory),
#           - two host directories (--hostfs host=... aux=..., sim-env/tests/hostfs.lua),
#           - fstest on FAT and ext4 partitions of temporary disk image (/mnt/sda1, /mnt/sda2),
#             image is checked by fsck.fat and e2fsck after test (requires dosfstools and
#             e2fsprogs, otherwise tests are skipped),
#           - fstest on flatfs, eefs, ext2 and ext3 (journal) partitions of the second disk
#             (formatted by mkflatfs, mkeefs and mkext programs), ext2 and ext3 are checked by
#             e2fsck after test (requires e2fsprogs, otherwise check is skipped),
#           - mkext on areas of disk 6 not aligned to block group size (ext2/3/4, journal, block
#             sizes, sim-env/tests/mkext.lua: mount and modification by ext4fs), fstest on ext4
#             area, areas are checked by e2fsck,
#           - fstest and fsbench on flatfs mounted with options async (deferred file descriptor)
#             and cache=8 (write-through block cache),
#           - fsbench on flatfs (smoke test, results are printed with option --perf),
#           - licenses of the build: file printed by program licenses, SBOM build/<project>/sim.spdx,
#           - other appset linked with simulator (sim-env/testappset mounted by siminit in
#             /opt/testappset by appsetfs, program appsettest: libc, threads, child process,
#             search order of programs, start by path and program search path, files of
#             appsetfs, umount of used appset), mount/umount of the appset from shell,
#           - drvset partition (drivers built separately from the kernel, option --drvset of
#             simulator, image of tools/drvset/test/sim built by make build-sim-drvset): module
#             registration, driver initialization by modprobe, read, release, fstest on file
#             system dsramfs of the partition, partition with incorrect header (started in
#             separate simulator), skipped without image,
#           - SDMMC driver (sim-env/tests/sdmmc.lua): common part of the driver with simulator low level
#             driver (card is host disk 7, key host_disk), configuration strings, reinitialization of the card by
#             modprobe -c, transfers, ext4 on the card,
#           - block layer (sim-env/tests/blkdev.lua): unaligned requests and bounce buffers on host disk
#             with emulated constraints (block size, buffer alignment), fstest on ext2 on that disk,
#             image is checked by e2fsck,
#           - encrypted volumes LUKS1 (CRYPT driver, cryptsetup program, sim-env/tests/crypt.lua): format,
#             key slots, key file of configuration string, unaligned I/O on host disk 8 with emulated
#             constraints of SD card, fstest on ext2 in the volume; volumes formatted by libcryptsetup of
#             Linux cryptsetup (aes-xts-plain64 with ext2, aes-cbc-essiv:sha256 with sha1) opened by
#             dnx, fstest; volumes are checked on the host by libcryptsetup, data decrypted by libcrypto
#             (tools/luks1.py) and checked by e2fsck (tests of host volumes require cryptsetup and
#             OpenSSL libraries, otherwise they are skipped),
#           - power loss during write (sim-env/tests/powerfail.lua: HOSTDISK keys fail_after and torn,
#             disk 5): flatfs and ext3/ext4 with the journal are interrupted at many points, then
#             mounted again and checked (untouched files, readable tree, new data), the last image is
#             checked by e2fsck,
#           - fstest -r (read tests and read-only checks) on romfs images with reference data
#             created by fstest_ref.py and mkfpkg.py (GPT disk 3, images in bigger partitions filled by
#             0xFF): image without compression, compressed with identical files stored once (mkfpkg.py
#             -c -l), the same encrypted with 32 KiB blocks (-c -l -e -b 32768), compressed images mounted
#             with full check (validate); MD5 of compressible text file and its copy (link) of each image;
#             links: links present in images created with -l (checked in image), own mode, UID and GID
#             of link (ls); damaged link (partition 4, address of link changed to the link itself,
#             CRCs corrected): link not readable without validate, other files readable, mount with
#             validate fails,
#           - udstest (UNIX domain sockets),
#           - hex editor hexed (keys sent to the terminal): edit in hex and ASCII columns, go to,
#             undo, fill of marked range, search with any byte, save; read-only mode,
#           - service manager initsys (started by siminit when /host/initsys contains units): dependencies,
#             additional units of mounted file system, start conditions,
#             restart policy, initctl, unit check, reboot and shutdown with unmount, emergency shell,
#           - window size of TTY (answer of terminal sent by the test) used by program top, scroll of top
#             (Arrow and Page keys in line mode), full command lines (top, procfs),
#           - tar archiver (sim-env tree in /host/tar): archives created by dnx (gzip and plain, long
#             names in ustar prefix and pax headers, archive not stored in itself) checked by Python
#             tarfile, archives of Python tarfile (GNU and pax formats, two gzip members) extracted by
#             dnx, list, selected members, pipe between two tar programs, unsafe paths ('..', '/'),
#           - file tools (directory /host/tools, results compared with Python): find (tests, operators,
#             -exec, -delete), sha256sum (and -c), head, tail (stdin, +N, -f with data appended by the
#             host and CTRL+C), wc, mv (rename, overwrite, -n, other file system), ps and kill (TERM, KILL),
#           - encrypted and signed firmware files of tools/fwcrypt.py (directory /host/fwcrypt) verified and
#             decrypted by fwcrypt program (library fwcrypt, /dev/crypto), damaged files and other keys rejected,
#           - pipeline of shell (EOF of pipe), stdiotest of sim-env/testappset (libc streams: buffering,
#             setvbuf(), ungetc(), fseek()/ftell(), flush at exit, pipe EOF, flockfile()),
#           - CPU load (sim-env/tests/cpuload.lua): idle system, one process, processes shorter than
#             1 second, averages,
#           - stacktest of sim-env/testappset (stack depth of all threads of program changed by
#             __PROGRAMS_STACK_LIST__ of the appset configuration),
#           - desctest of sim-env/testappset (descriptors: object type, descriptor of other process,
#             shared descriptor of closed object), sockopttest (setsockopt()/getsockopt() of INET and UDS:
#             timeouts, TCP options, SO_RCVBUF, multicast groups), rwmodetest (read modes of FIFO, write
#             modes of UART),
#           - perf stress tests (threads, heap with invalid arguments and boundary sizes,
#             synchronization objects, processes), with --perf option also performance
#             measurements of perf program, system calls with invalid arguments and random misuse
#             (heavy test of perf, started by name),
#           - inettest (TCP/IP, only with --tap option, TAP interface must be prepared),
#           - WireGuard (only with --tap option): interface configured by netmgr, client tools/wgpeer.py,
#             incorrect, repeated and random packets, load, reload of configuration,
#           - USB device (USBD driver): enumeration, serial ports, HID, reconnection, keyboard (usbdevkbd) and mass storage
#             (disks: SCSI commands, write and read of host disk 9, read-only disk, eject, medium
#             change), the test is the USB host connected by USB/IP protocol (tools/usbip_host.py),
#           - USB host (USBH driver): disk of the simulated USB device (tools/usbip_device.py, option
#             --usbip-attach): enumeration, read and write, fstest on ext2 checked by e2fsck, errors (medium
#             error, write protection, failed transfers, no response), disconnection during write, exchange
#             of mounted disk, partitions, card reader (disk without medium, blocks of 4096 bytes), hubs (many
#             devices, numbers of disks, disk selected by identifier, errors of one device), disk of the USBD
#             driver of the same simulator,
#           - watchdog of the system (WDG driver, separate simulator): reset time out of range is
#             not accepted, the watchdog which is not reset restarts the simulator,
#           - uptime wrap (separate simulator started by option --uptime before 32-bit millisecond
#             counters wrap, e.g. lwIP time): network of board, udstest and perf stress tests
#             executed after the wrap,
#           - no application crash and kernel panic.
#
#         Option --iostat prints block device statistics (iostat) of file system tests.
#
#         Tests which only run a program printing the SUMMARY line (testlib.lua) are listed in
#         sim-env/simtest.toml (e.g. tests of board models: a new model test is a program in
#         sim-env/tests and an entry of the list), other tests are in this file.
#
#         Tests of a project (e.g. models and boards of a company which develops a product on the
#         workspace) are kept in the project and are not part of the tests of dnx RTOS: option
#         --suite <directory> (e.g. projects/dryer/sim-env, repeated for more projects) executes
#         tests described by <directory>/simtest.toml, option --no-dnx skips the tests of dnx RTOS:
#
#             name = "dryer"                   # prefix of test names (default: name of the project)
#             sim = "build/dryer/dnx-sim"      # simulator and ROMFS image, relative to the workspace
#             rom = "build/dryer/dryer-hmi-sim-romfs.bin"     (default: options --sim and --rom)
#             board = "boards/dryer.lua"       # board script, relative to the directory (optional)
#             tests = "tests"                  # copied to /host/tests (default: tests), with
#                                              # testlib.lua of the workspace (if not in the directory)
#             hostfs = ["data=storage/data"]   # other host directories of the simulator (optional)
#             options = ["--ram", "8192"]      # other options of the simulator (optional)
#
#             [[test]]
#             name = "heater"                  # test "dryer: heater"
#             cmd = "lua heater.lua"           # executed in /host/tests (cwd), prints SUMMARY line
#             timeout = 60                     # seconds or name: default, fstest, ... (optional)
#             setup = ["modprobe ..."]         # commands executed before (optional)
#             requires = ["tap"]               # board, tap, drvset: skipped if missing (optional)
#
#         Board scripts of the project use models of the workspace (require("models.24cxx")): the
#         simulator searches modules in DNX_SIM_PATH (sim-env of the workspace, set by simtest.py
#         and by make). Each suite is executed in own simulator, log: <log>-<name>.log.
#
#         Filter selects tests whose name contains the text, alternatives are separated by '|'
#         (e.g. "board: max310x|board: net"). Test which does not finish (timeout) restarts the
#         simulator, next tests are executed in new instance (hanging program does not receive
#         their commands).
#
#         Usage:
#           tools/simtest.py [--sim build/example/dnx-sim] [--rom build/example/sim-romfs.bin]
#                            [--tap tap0] [--drvset build/example/sim-drvset.bin|none]
#                            [--board sim-env/boards/test.lua|none] [--perf] [--iostat]
#                            [--log build/example/simtest.log] [--suite <dir>]... [--no-dnx]
#                            [-v] [filter]
#           (default paths: build/<PROJECT>/..., PROJECT of environment, default example)
#
#         Exit status: 0 if all executed tests passed, otherwise 1.
#
#         MIT License
#
#         Copyright (C) 2026 Daniel Zorychta <daniel.zorychta@gmail.com>
#
#         Permission is hereby granted, free of charge, to any person obtaining
#         a copy of this software and associated documentation files (the
#         "Software"), to deal in the Software without restriction, including
#         without limitation the rights to use, copy, modify, merge, publish,
#         distribute, sublicense, and/or sell copies of the Software, and to
#         permit persons to whom the Software is furnished to do so, subject to
#         the following conditions:
#
#         The above copyright notice and this permission notice shall be included
#         in all copies or substantial portions of the Software.
#
#         THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
#         OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
#         FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
#         THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR
#         OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
#         ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
#         OTHER DEALINGS IN THE SOFTWARE.
#
# ==================================================================================================

import argparse
import base64
import hashlib
import io
import json
import os
import pty
import random
import re
import select
import shutil
import signal
import socket
import struct
import tarfile
import subprocess
import sys
import tempfile
import termios
import threading
import time
import tty
import uuid
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import luks1  # noqa: E402
import wgpeer  # noqa: E402

# --------------------------------------------------------------------------------------------------
# constants
# --------------------------------------------------------------------------------------------------
BOOT_TIMEOUT = 30           # seconds
NETWORK_TIMEOUT = 20        # seconds
DEFAULT_TIMEOUT = 60        # seconds
FSTEST_TIMEOUT = 300        # seconds
SDSPI_FSTEST_TIMEOUT = 600  # seconds (SD card model over SPI, about 2.5 minutes)
POWERFAIL_TIMEOUT = 900     # seconds (many format/mount/recovery cycles of three file systems)
NETTEST_TIMEOUT = 600       # seconds
PERF_TIMEOUT = 300          # seconds

# timeouts selected by name in lists of tests (simtest.toml)
TIMEOUTS = {"default": DEFAULT_TIMEOUT, "fstest": FSTEST_TIMEOUT, "sdspi_fstest": SDSPI_FSTEST_TIMEOUT,
            "powerfail": POWERFAIL_TIMEOUT, "network": NETWORK_TIMEOUT, "nettest": NETTEST_TIMEOUT,
            "perf": PERF_TIMEOUT}

# reasons of skipped tests (requires of simtest.toml)
REQUIRES = {"board": "board model not selected (--board none)", "tap": "network not selected (--tap)",
            "drvset": "drvset partition not selected (--drvset)"}


# list of tests (simtest.toml), errors raise ValueError
def load_tests(path):
    import tomllib

    try:
        with open(path, "rb") as f:
            spec = tomllib.load(f)
    except (OSError, tomllib.TOMLDecodeError) as e:
        raise ValueError("%s: %s" % (path, e))

    for t in spec.get("test", []):
        if not t.get("name") or not t.get("cmd"):
            raise ValueError("%s: test without name or cmd" % path)
        timeout = t.get("timeout", "default")
        if isinstance(timeout, str) and timeout not in TIMEOUTS:
            raise ValueError("%s: %s: unknown timeout '%s'" % (path, t["name"], timeout))
        for req in t.get("requires", []):
            if req not in REQUIRES:
                raise ValueError("%s: %s: unknown requirement '%s'" % (path, t["name"], req))
    return spec
PERF_SIM_TOLERANCE = 100    # ms, allowed delay of wake-up in perf stress tests (perf -j)
WRAP_BEFORE = 20000         # ms, uptime wrap tests: simulator starts this time before 2^32 ms
WDG_RESET_TIME = 2          # s, reset time of the watchdog in the watchdog test (WDG driver)
QUIET_TIME = 0.3            # seconds without output after prompt

SECTOR_SIZE = 512
DISK_SIZE = 64 * 1024 * 1024
PART1_START = 2048          # sectors
PART1_SIZE = 32 * 1024 * 1024 // SECTOR_SIZE
PART2_START = PART1_START + PART1_SIZE
PART2_SIZE = DISK_SIZE // SECTOR_SIZE - PART2_START

# second disk (GPT, formatted by simulator): partition 1 flatfs, partition 2 eefs, partition 3 ext2,
# partition 4 ext3 (mkext program)
RAW_DISK_SIZE = 50 * 1024 * 1024
FLATFS_START = 2048         # sectors
FLATFS_SIZE = 16 * 1024 * 1024 // SECTOR_SIZE
FLATFS_MAX_FILE_KIB = 64    # flatfs file slot size
EEFS_START = FLATFS_START + FLATFS_SIZE
EEFS_SIZE = 1024 * 1024 // SECTOR_SIZE
EXT2_START = EEFS_START + EEFS_SIZE
EXT2_SIZE = 16 * 1024 * 1024 // SECTOR_SIZE
EXT3_START = EXT2_START + EXT2_SIZE
EXT3_SIZE = RAW_DISK_SIZE // SECTOR_SIZE - EXT3_START - 33  # backup GPT, last block group not full

# GPT partition types
GPT_TYPE_LINUX = "0FC63DAF-8483-4772-8E79-3D69D8477DE4"
GPT_TYPE_DNX = "EDD0027B-CCD9-46D3-A941-BA3FB88153E2"
GPT_ENTRIES = 128

# partition test disk (empty, partitioned by fdisk)
PART_DISK = 5
PART_DISK_SIZE = 8 * 1024 * 1024

# mkext test disk: areas (first sector, sectors, options) formatted by mkext, sizes not aligned
# to block group size; the last area is used by fstest
MKEXT_DISK = 6
MKEXT_AREAS = ((2048, 6000, "-e 2"),
               (8192, 24000, "-e 2"),
               (34816, 32734, "-e 3 -j"),
               (69632, 16600, "-e 3"),
               (88064, 18000, "-e 4 -b 2048"),
               (108544, 40000, "-e 4 -j"),
               (149504, 80002, "-e 4 -j -b 4096"))
MKEXT_DISK_SIZE = 120 * 1024 * 1024

# block layer test disk (HOSTDISK with emulated constraints, ext2 created by mkext)
BLK_DISK = 4
BLK_DISK_SIZE = 16 * 1024 * 1024

# card of SDMMC driver 0 (host disk selected by key host_disk, sim-env/tests/sdmmc.lua)
SDMMC_DISK = 7
SDMMC_DISK_SIZE = 16 * 1024 * 1024

# romfs images (disk 3, GPT, /dev/sdc1..): (test name, mount point, mkfpkg.py options, mount options)
ROMFS_PART_START = 2048
ROMFS_PART_SIZE = 1024  # sectors
ROMFS_IMAGES = (("fstest: romfs", "/mnt/romfs", [], ""),
                ("fstest: romfs compressed", "/mnt/romfsc", ["-c", "-l"], "validate"),
                ("fstest: romfs compr. encr.", "/mnt/romfsce", ["-c", "-l", "-e", "-b", "32768"], "validate"))
ROMFS_DISK_SIZE = (ROMFS_PART_START + (len(ROMFS_IMAGES) + 1) * ROMFS_PART_SIZE + 64) * SECTOR_SIZE
ROMFS_TEXT_FILE = "text.txt"
ROMFS_TEXT_COPY = "zcopy/text.txt"  # the same content, after ROMFS_TEXT_FILE in name order: link with -l
ROMFS_TEXT_COPY_PERMS = ("0640", 12, 34)  # mode, UID, GID of the copy (link has own permissions)
ROMFS_BAD = ("romfs: damaged link", "/mnt/romfsbad")  # image with damaged link (next partition)
ROMFS_LINKS = {}  # number of links in images, by index of ROMFS_IMAGES
# encrypted volume (CRYPT driver, sim-env/tests/crypt.lua): host disk with emulated constraints, key files
# of key slots in /tmp of the simulator (key slot 0 destroyed by the test)
CRYPT_DISK = 8
CRYPT_DISK_SIZE = 16 * 1024 * 1024

# disk of mass storage of USBD driver (HOSTDISK, random content)
MSC_DISK = 9
MSC_DISK_SIZE = 4 * 1024 * 1024
USBH_DISK_SIZE = 8 * 1024 * 1024  # disk of USB host test (usbip_device.py)
CRYPT_KEY1 = b"dnx-first-key"
CRYPT_KEY2 = b"dnx second key\n"

# volumes formatted by libcryptsetup (host directory /host/crypt): XTS with ext2 (key from standard input,
# one line), CBC-ESSIV with SHA-1 and random data (key file)
CRYPT_XTS_SIZE = 16 * 1024 * 1024
CRYPT_XTS_KEY = b"dnx-linux"
CRYPT_XTS_TEXT = "LUKS1 volume of Linux cryptsetup\n"
CRYPT_CBC_SIZE = 3 * 1024 * 1024
CRYPT_CBC_KEY = b"\x00binary key\xff\n"

# asynchronous messages: board engine (models) and netmgr daemon (network configuration)
ASYNC_MESSAGE = re.compile(r"(\[board\] |NM: )[^\n]*\n+")
ANSI_ESCAPE = re.compile(rb"\x1b\[[0-9;?]*[a-zA-Z]|\x1b[78]")
ANSI_INCOMPLETE = re.compile(rb"\x1b(\[[0-9;?]*)?$")
SUMMARY = re.compile(r"SUMMARY:\s*executed:\s*(\d+),\s*passed:\s*(\d+),\s*failed:\s*(\d+),\s*skipped:\s*(\d+)")
CRASH = re.compile(r"APP CRASH|KERNEL PANIC")
PROMPT_LINE = re.compile(r"^\S+@\S+:\S*$")  # first line of shell prompt (user@host:path)

PASS = "PASS"
FAIL = "FAIL"
SKIP = "SKIP"


# --------------------------------------------------------------------------------------------------
# simulator connected to the pseudo terminal
# --------------------------------------------------------------------------------------------------
class Simulator:
    def __init__(self, argv, log, verbose):
        self.argv = argv
        self.log = log
        self.verbose = verbose
        self.out = ""
        self.on_data = None  # function called with raw output (e.g. answer of terminal)
        self.start()

    def start(self):
        self.pending = b""
        self.pid, self.fd = pty.fork()
        if self.pid == 0:
            try:
                os.execv(self.argv[0], self.argv)
            finally:
                os._exit(127)

    # simulator started again after a test which did not finish (hanging program would receive the
    # commands of next tests), output (crash check) is continued
    def restart(self):
        self.stop()
        text = "\n$ [simtest] simulator restarted\n"
        self.out += text
        self.log.write(text)
        start = len(self.out)
        self.start()
        if not self.read(BOOT_TIMEOUT, lambda: "\n$ " in self.out[start:]):
            return False
        self.read(1)
        return self.run("")[0]

    # read output by selected time or until condition is met
    def read(self, timeout, until=None):
        end = time.time() + timeout
        while time.time() < end:
            r, _, _ = select.select([self.fd], [], [], 0.05)
            if r:
                try:
                    data = os.read(self.fd, 65536)
                except OSError:
                    return False

                if self.on_data:
                    self.on_data(data)

                # escape sequence can be split between reads
                data = self.pending + data
                m = ANSI_INCOMPLETE.search(data)
                self.pending = data[m.start():] if m else b""
                data = data[:m.start()] if m else data

                text = ANSI_ESCAPE.sub(b"", data).replace(b"\r", b"").decode(errors="replace")
                self.out += text
                self.log.write(text)
                self.log.flush()
                if self.verbose:
                    sys.stdout.write(text)
                    sys.stdout.flush()

            elif until and until():
                return True

        return bool(until and until())

    def is_alive(self):
        try:
            pid, _ = os.waitpid(self.pid, os.WNOHANG)
            return pid == 0
        except ChildProcessError:
            return False

    def _prompt_ready(self, start):
        # asynchronous messages of board engine (models) and netmgr can follow the prompt
        # (the terminal shows the prompt again before message of other process)
        out = re.sub(r"(\$ )+$", "$ ", ASYNC_MESSAGE.sub("", self.out[start:]))
        return out.endswith("\n$ ")

    # wait for shell prompt (prompt is the last output)
    def wait_prompt(self, timeout, start=0):
        end = time.time() + timeout
        while time.time() < end:
            if not self.read(min(1.0, max(0.0, end - time.time())), lambda: self._prompt_ready(start)):
                if not self.is_alive():
                    return False
                continue

            # prompt must be the last output (no asynchronous messages)
            n = len(self.out)
            self.read(QUIET_TIME)
            if (n == len(self.out)) or self._prompt_ready(start):
                return True

        return False

    # execute command and return its output
    def run(self, cmd, timeout=DEFAULT_TIMEOUT):
        start = len(self.out)
        os.write(self.fd, cmd.encode() + b"\r")
        ok = self.wait_prompt(timeout, start)
        return ok, self.out[start:]

    def stop(self):
        if self.is_alive():
            try:
                os.write(self.fd, b"\x1c")  # Ctrl+\ terminates simulator
            except OSError:
                pass
            self.read(2, lambda: not self.is_alive())

        if self.is_alive():
            os.kill(self.pid, signal.SIGKILL)

        try:
            os.waitpid(self.pid, 0)
        except ChildProcessError:
            pass

        try:
            os.close(self.fd)
        except OSError:
            pass


# --------------------------------------------------------------------------------------------------
# disk image with MBR: partition 1 FAT (32 MiB), partition 2 ext4 (rest of disk)
# --------------------------------------------------------------------------------------------------
# files of tools tests (find, sha256sum, head, tail, wc, mv)
def tools_tree(base):
    import random
    rnd = random.Random(4321)
    f = os.path.join(base, "f")
    for d in ("a/b", "empty"):
        os.makedirs(os.path.join(f, d))
    text = "".join("line %d\n" % i for i in range(1, 101))
    files = {"f/x.log": text, "f/zero": "", "f/a/y.TXT": "hello world\nfoo bar baz\n",
             "f/a/b/big.log": "z" * 3000, "f/old.log": "o" * 5000, "f/a/1.tmp": "t", "f/a/b/2.tmp": "t",
             "noeol.txt": "alpha beta\ngamma\n\n  delta  epsilon \nlast line without eol",
             "m/a.txt": "a", "m/c.txt": "c", "m/d.txt": "d", "m/e.txt": "e", "m/dir/.keep": ""}
    for path, data in files.items():
        path = os.path.join(base, path)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as fp:
            fp.write(data)
    os.remove(os.path.join(base, "m/dir/.keep"))
    old = time.time() - 3 * 86400
    os.utime(os.path.join(f, "old.log"), (old, old))
    os.makedirs(os.path.join(base, "sha"))
    for size in (0, 1, 55, 56, 64, 1000, 100000):
        with open(os.path.join(base, "sha", "s%06u.bin" % size), "wb") as fp:
            fp.write(rnd.randbytes(size))
    with open(os.path.join(base, "sha", "big.bin"), "wb") as fp:
        fp.write(rnd.randbytes(20000))
    # moved directory contains a subdirectory with binary file (copy between file systems)
    os.makedirs(os.path.join(base, "m", "dir", "sub"))
    shutil.copy(os.path.join(base, "sha", "big.bin"), os.path.join(base, "m", "dir", "sub", "big.bin"))
    shutil.copy(os.path.join(base, "sha", "big.bin"), os.path.join(base, "big.ref"))


# relative paths of files and directories in directory
def tools_paths(top):
    paths = []
    for d, dirs, files in os.walk(top):
        rel = os.path.relpath(d, top)
        for n in dirs + files:
            paths.append(os.path.normpath(os.path.join(rel, n)))
    return paths


# tree of files for tar tests: sizes around block size, compressible and random data, empty file
# and directory, path longer than ustar name field (prefix) and name longer than name field (pax);
# path length is limited by dnx (paths in /host/tar/x<n>/src)
def tar_tree(src):
    import random
    rnd = random.Random(1234)
    long_dir = os.path.join(src, "d" * 60, "e" * 60)
    for d in ("sub/deeper", "empty_dir", long_dir):
        os.makedirs(os.path.join(src, d), exist_ok=True)
    files = {"a.txt": b"hello tar\n" * 3000, "zero": b"", "one": b"1", "sub/b511": rnd.randbytes(511),
             "sub/b512": rnd.randbytes(512), "sub/b513": rnd.randbytes(513),
             "sub/deeper/random.bin": rnd.randbytes(70000), os.path.join(long_dir, "f.txt"): b"deep",
             "n" * 120: b"long name"}
    for path, data in files.items():
        path = os.path.join(src, path)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(data)
    os.chmod(os.path.join(src, "one"), 0o600)


# entries of the tree under directory name prefix: {name: data or None (directory)}
def tar_tree_entries(src, prefix):
    entries = {prefix: None}
    for d, dirs, files in os.walk(src):
        rel = os.path.relpath(d, src)
        for n in dirs:
            entries[os.path.normpath(os.path.join(prefix, rel, n))] = None
        for n in files:
            with open(os.path.join(d, n), "rb") as f:
                entries[os.path.normpath(os.path.join(prefix, rel, n))] = f.read()
    return entries


# archive of dnx compared with the tree, returns error text or None
def tar_compare_archive(path, src, prefix):
    try:
        with tarfile.open(path, "r:*") as t:
            got = {}
            for m in t.getmembers():
                got[os.path.normpath(m.name)] = t.extractfile(m).read() if m.isfile() else None
                if not (m.isfile() or m.isdir()):
                    return "%s: unexpected type" % m.name
    except (tarfile.TarError, OSError, EOFError, zlib.error) as e:
        return "not readable: %s" % e
    expected = tar_tree_entries(src, prefix)
    if set(got) != set(expected):
        return "entries differ: %s" % sorted(set(got) ^ set(expected))[:3]
    bad = [n for n in got if got[n] != expected[n]]
    return ("content differs: %s" % bad[:3]) if bad else None


# trees compared, returns error text or None
def tar_compare_dirs(a, b):
    if not os.path.isdir(b):
        return "%s not created" % b
    ea = tar_tree_entries(a, ".")
    eb = tar_tree_entries(b, ".")
    if set(ea) != set(eb):
        return "entries differ: %s" % sorted(set(ea) ^ set(eb))[:3]
    bad = [n for n in ea if ea[n] != eb[n]]
    return ("content differs: %s" % bad[:3]) if bad else None


# names of archive entries as listed by tar -t
def tar_names(path):
    with tarfile.open(path, "r:*") as t:
        return [m.name + ("/" if m.isdir() else "") for m in t.getmembers()]


# archives of Python tarfile (directories of extraction are created), returns names
def tar_host_archives(base, src):
    names = []
    for arch, fmt, mode in (("gnu.tar.gz", tarfile.GNU_FORMAT, "w:gz"), ("pax.tgz", tarfile.PAX_FORMAT, "w:gz"),
                            ("pax.tar", tarfile.PAX_FORMAT, "w")):
        with tarfile.open(os.path.join(base, arch), mode, format=fmt) as t:
            t.add(src, "src")
        names.append(arch)

    # two gzip members (archive split in two parts)
    raw = open(os.path.join(base, "pax.tar"), "rb").read()
    import gzip
    with open(os.path.join(base, "multi.tar.gz"), "wb") as f:
        f.write(gzip.compress(raw[:len(raw) // 2]) + gzip.compress(raw[len(raw) // 2:]))
    names.append("multi.tar.gz")

    for i in range(len(names)):
        os.makedirs(os.path.join(base, "x%u" % i))
    for d in ("members", "pipe", "unsafe/dst"):
        os.makedirs(os.path.join(base, d))

    # unsafe names: '..' is skipped, leading '/' is removed
    with tarfile.open(os.path.join(base, "unsafe.tar"), "w", format=tarfile.USTAR_FORMAT) as t:
        for n, data in (("../evil.txt", b"evil"), ("/abs.txt", b"abs")):
            info = tarfile.TarInfo(n)
            info.size = len(data)
            t.addfile(info, io.BytesIO(data))
    return names


def find_tool(*names):
    for name in names:
        path = shutil.which(name) or shutil.which(name, path="/usr/sbin:/sbin")
        if path:
            return path
    return None


def mbr_entry(ptype, start, size):
    # CHS fields are not used (LBA addressing)
    return struct.pack("<B3sB3sII", 0x00, b"\xfe\xff\xff", ptype, b"\xfe\xff\xff", start, size)


def create_disk_image(path, mkfs_fat, mkfs_ext4):
    with open(path, "wb") as f:
        f.truncate(DISK_SIZE)
        mbr = bytearray(SECTOR_SIZE)
        mbr[446:462] = mbr_entry(0x06, PART1_START, PART1_SIZE)  # FAT16
        mbr[462:478] = mbr_entry(0x83, PART2_START, PART2_SIZE)  # Linux
        mbr[510:512] = b"\x55\xaa"
        f.write(mbr)

    run = lambda args: subprocess.run(args, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, check=True)
    run([mkfs_fat, "-F", "16", "-n", "DNXTEST", "--offset", str(PART1_START), path, str(PART1_SIZE // 2)])
    # metadata_csum_seed feature is tested if it is known by e2fsprogs (old versions)
    ext4 = [mkfs_ext4, "-q", "-F", "-L", "dnxtest", "-E", "offset=%u" % (PART2_START * SECTOR_SIZE)]
    size = [path, "%uk" % (PART2_SIZE // 2)]
    try:
        run(ext4 + ["-O", "metadata_csum_seed"] + size)
    except subprocess.CalledProcessError:
        run(ext4 + size)


def write_gpt(f, disk_size, parts):
    """Write protective MBR, primary and backup GPT, parts: (type, first LBA, sectors, name)."""
    sectors = disk_size // SECTOR_SIZE
    entries = bytearray(GPT_ENTRIES * 128)
    for i, (ptype, start, size, name) in enumerate(parts):
        entries[i * 128:(i + 1) * 128] = struct.pack("<16s16sQQQ72s", uuid.UUID(ptype).bytes_le, uuid.uuid4().bytes_le,
                                                     start, start + size - 1, 0, name.encode("utf-16-le"))
    entry_sectors = len(entries) // SECTOR_SIZE
    disk_guid = uuid.uuid4().bytes_le

    def header(lba, alt, entries_lba):
        h = bytearray(struct.pack("<8sIIIIQQQQ16sQIII", b"EFI PART", 0x10000, 92, 0, 0, lba, alt, 2 + entry_sectors,
                                  sectors - 2 - entry_sectors, disk_guid, entries_lba, GPT_ENTRIES, 128,
                                  zlib.crc32(entries)))
        h[16:20] = struct.pack("<I", zlib.crc32(h))
        return h + bytes(SECTOR_SIZE - len(h))

    mbr = bytearray(SECTOR_SIZE)
    mbr[446:462] = mbr_entry(0xee, 1, min(sectors - 1, 0xFFFFFFFF))
    mbr[510:512] = b"\x55\xaa"
    for lba, data in ((0, mbr), (1, header(1, sectors - 1, 2)), (2, entries),
                      (sectors - 1 - entry_sectors, entries),
                      (sectors - 1, header(sectors - 1, 1, sectors - 1 - entry_sectors))):
        f.seek(lba * SECTOR_SIZE)
        f.write(data)


def create_raw_disk_image(path):
    with open(path, "wb") as f:
        f.truncate(RAW_DISK_SIZE)
        write_gpt(f, RAW_DISK_SIZE, ((GPT_TYPE_DNX, FLATFS_START, FLATFS_SIZE, "flatfs"),
                                     (GPT_TYPE_DNX, EEFS_START, EEFS_SIZE, "eefs"),
                                     (GPT_TYPE_LINUX, EXT2_START, EXT2_SIZE, "ext2"),
                                     (GPT_TYPE_LINUX, EXT3_START, EXT3_SIZE, "ext3")))


def romfs_text():
    """Compressible text file of romfs images: repeated lines, also more than 8 KiB apart (FastLZ
    matches of 16-bit distance in 32 KiB blocks)."""
    words = ("alpha", "beta", "gamma", "delta", "epsilon", "zeta", "eta", "theta", "iota", "kappa", "lambda")
    lines = ["%05u %s %s %s\n" % (i, words[i % 11], words[(i * 7) % 11], words[(i * 13 // 5) % 11])
             for i in range(2500)]
    return "".join(lines[i % 700] if (i // 700) % 2 else lines[i] for i in range(2500)).encode()


def output_line(out):
    """Last line of command output (without prompt and terminal sequences)."""
    lines = [l.strip() for l in re.sub(r"\x1b\[[0-9;]*[A-Za-z]", " ", out).splitlines()]
    lines = [l for l in lines if l and not l.startswith("$") and not PROMPT_LINE.match(l)]
    return lines[-1] if lines else ""


def load_mkfpkg(root):
    """mkfpkg.py of the kernel as module (format constants, CRC, decryption)."""
    import importlib.util
    spec = importlib.util.spec_from_file_location("mkfpkg", os.path.join(root, "kernel", "tools", "mkfpkg.py"))
    mk = importlib.util.module_from_spec(spec)
    dont_write = sys.dont_write_bytecode
    sys.dont_write_bytecode = True  # no __pycache__ in the kernel tree
    try:
        spec.loader.exec_module(mk)
    finally:
        sys.dont_write_bytecode = dont_write
    return mk


def romfs_descriptors(mk, img):
    """Descriptors of FPKG image: list of (name, descriptor address, descriptor fields), decrypted."""
    total = struct.unpack_from("<I", img, 64)[0]
    _, _, seed, count, _ = struct.unpack_from("<IIIII", img, total - 24)
    if seed:
        count ^= mk.prng((seed + 1) & mk.U32_MASK)
    entries = total - 24 - 16 * count
    result = []
    for i in range(count):
        entry = img[entries + 16 * i:entries + 16 * i + 16]
        if seed:
            entry = mk.xcrypt(entry, (seed + i) & mk.U32_MASK)
        addr = struct.unpack_from("<I", entry, 8)[0]
        desc = img[addr:addr + 32]
        if seed:
            desc = mk.xcrypt(desc, seed)
        fields = struct.unpack("<8I", desc)  # magic, crc, name len, name CRC, size, CRC, seed, flags
        name = img[addr + 32:addr + 32 + fields[2]]
        if seed:
            name = mk.xcrypt(name, fields[6])
        result.append((bytes(name), addr, fields))
    return result


def damage_romfs_link(mk, img, name):
    """Link of unencrypted image points to itself; CRCs are corrected, so only the link check finds it."""
    img = bytearray(img)
    for n, addr, fields in romfs_descriptors(mk, img):
        if n == name:
            if not fields[7] & mk.FLAG_FILE_LINK:
                raise OSError("file %s is not a link" % name.decode())
            content = addr + 32 + fields[2]
            struct.pack_into("<I", img, content, addr)
            struct.pack_into("<I", img, addr + 20, mk.crc32(img[content:content + 4]))
            struct.pack_into("<I", img, addr + 4, mk.crc32(img[addr + 8:addr + 32]))
            total = struct.unpack_from("<I", img, 64)[0]
            struct.pack_into("<I", img, total - 4, mk.crc32(img[:total - 4]))
            return bytes(img)
    raise OSError("file %s not found in image" % name.decode())


def create_romfs_image(path, root, tmpdir):
    content = os.path.join(tmpdir, "romfs")
    os.mkdir(content)

    def run(args):
        r = subprocess.run(args, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
        if r.returncode:
            raise OSError("%s: %s" % (os.path.basename(args[1]), r.stderr.strip() or "exit status %d" % r.returncode))

    run([sys.executable, os.path.join(root, "packages", "dnx", "apps", "fstest", "fstest_ref.py"), content])
    for name in (ROMFS_TEXT_FILE, ROMFS_TEXT_COPY):
        os.makedirs(os.path.dirname(os.path.join(content, name)), exist_ok=True)
        with open(os.path.join(content, name), "wb") as f:
            f.write(romfs_text())

    mk = load_mkfpkg(root)
    perms = ["-p", "/%s:%s:%u:%u" % ((ROMFS_TEXT_COPY,) + ROMFS_TEXT_COPY_PERMS)]

    # images in GPT partitions bigger than images (erased flash): romfs finds the image by size of header
    part_size = ROMFS_PART_SIZE * SECTOR_SIZE
    image = os.path.join(tmpdir, "romfs.part")
    with open(path, "wb") as f:
        f.truncate(ROMFS_DISK_SIZE)
        parts = []
        for i, opts in enumerate([img[2] for img in ROMFS_IMAGES] + [["-l"]]):
            start = ROMFS_PART_START + i * ROMFS_PART_SIZE
            run([sys.executable, os.path.join(root, "kernel", "tools", "mkfpkg.py"), "-s", str(part_size)] + opts +
                perms + [content, image])
            with open(image, "rb") as img:
                data = img.read()
            if i < len(ROMFS_IMAGES):
                ROMFS_LINKS[i] = sum(1 for d in romfs_descriptors(mk, data) if d[2][7] & mk.FLAG_FILE_LINK)
            else:
                data = damage_romfs_link(mk, data, b"/" + ROMFS_TEXT_COPY.encode())
            f.seek(start * SECTOR_SIZE)
            f.write(data + b"\xff" * (part_size - len(data)))
            parts.append((GPT_TYPE_DNX, start, ROMFS_PART_SIZE, "romfs%u" % i))
        write_gpt(f, ROMFS_DISK_SIZE, parts)
    os.remove(image)


def extract_partition(image, start, size, path):
    with open(image, "rb") as src, open(path, "wb") as dst:
        src.seek(start * SECTOR_SIZE)
        dst.write(src.read(size * SECTOR_SIZE))


def check_partition(image, start, size, tmpdir, cmd):
    part = os.path.join(tmpdir, "check_part.img")  # not the name of any disk image (e.g. part.img)
    extract_partition(image, start, size, part)
    r = subprocess.run(cmd + [part], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    os.remove(part)
    return r.returncode == 0, r.stdout


# --------------------------------------------------------------------------------------------------
# tests
# --------------------------------------------------------------------------------------------------
# --------------------------------------------------------------------------------------------------
# host side of XMODEM/YMODEM (programs sb and rb, UART:1 connected to host pseudo terminal)
# --------------------------------------------------------------------------------------------------
YM_SOH, YM_STX, YM_EOT, YM_ACK, YM_NAK, YM_CAN = 1, 2, 4, 6, 0x15, 0x18


def ym_crc16(data):
    crc = 0
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) if crc & 0x8000 else (crc << 1)
            crc &= 0xFFFF
    return crc


class YmPort:
    def __init__(self, fd):
        self.fd = fd
        self.buf = b""

    def getc(self, timeout):
        if not self.buf:
            end = time.time() + timeout
            while time.time() < end:
                if select.select([self.fd], [], [], 0.05)[0]:
                    self.buf += os.read(self.fd, 4096)
                    break
            if not self.buf:
                return None
        c = self.buf[0]
        self.buf = self.buf[1:]
        return c

    def read(self, n, timeout):
        out = b""
        while len(out) < n:
            c = self.getc(timeout)
            if c is None:
                return None
            out += bytes([c])
        return out

    def write(self, data):
        os.write(self.fd, data)

    def purge(self):
        self.buf = b""
        while select.select([self.fd], [], [], 0.2)[0]:
            os.read(self.fd, 4096)

    def wait_char(self, chars, timeout=30):
        end = time.time() + timeout
        while time.time() < end:
            c = self.getc(1)
            if c in chars:
                return c
        return None


def ym_block(seq, data, size, pad=b"\x1a"):
    data = data + pad * (size - len(data))
    return bytes([YM_SOH if size == 128 else YM_STX, seq & 0xFF, 0xFF - (seq & 0xFF)]) + data + \
        ym_crc16(data).to_bytes(2, "big")


def ym_send_block(p, blk, corrupt=False):
    for _ in range(10):
        if corrupt:
            bad = bytearray(blk)
            bad[5] ^= 0xFF
            p.write(bytes(bad))
            corrupt = False
        else:
            p.write(blk)
        c = p.wait_char((YM_ACK, YM_NAK, YM_CAN), 10)
        if c == YM_ACK:
            return True
        if c == YM_CAN:
            return False
    return False


# YMODEM sender: files = [(name, data)], corrupt: index of damaged data block (retransmission);
# returns error or None
def ym_send(p, files, corrupt=None):
    n = 0
    for name, data in files:
        if p.wait_char((ord("C"),)) is None:
            return "no C"
        hdr = name.encode() + b"\0" + str(len(data)).encode() + b" 0 100644"
        if not ym_send_block(p, ym_block(0, hdr, 128, b"\0")) or p.wait_char((ord("C"),)) is None:
            return "header of %s" % name
        for seq, off in enumerate(range(0, len(data), 1024), 1):
            chunk = data[off:off + 1024]
            if not ym_send_block(p, ym_block(seq, chunk, 1024 if len(chunk) > 128 else 128), corrupt == n):
                return "block %d of %s" % (seq, name)
            n += 1
        p.write(bytes([YM_EOT]))
        c = p.wait_char((YM_ACK, YM_NAK), 10)
        if c == YM_NAK:
            p.write(bytes([YM_EOT]))
            c = p.wait_char((YM_ACK,), 10)
        if c != YM_ACK:
            return "EOT of %s" % name
    if p.wait_char((ord("C"),)) is None or not ym_send_block(p, ym_block(0, b"", 128, b"\0")):
        return "end of batch"
    return None


# YMODEM receiver: drop_ack: index of data block without ACK (sender repeats it); returns files, error
def ym_receive(p, drop_ack=None):
    files = []
    n = 0
    while True:
        p.write(b"C")
        c = p.getc(30)
        if c not in (YM_SOH, YM_STX):
            return files, "no header"
        size = 128 if c == YM_SOH else 1024
        rest = p.read(2 + size + 2, 2)
        if rest is None or rest[0] != 0 or ym_crc16(rest[2:2 + size]) != int.from_bytes(rest[2 + size:], "big"):
            return files, "bad header"
        info = rest[2:2 + size]
        p.write(bytes([YM_ACK]))
        if info[0] == 0:
            return files, None
        name, _, meta = info.partition(b"\0")
        length = int(meta.split(b"\0")[0].split()[0])
        p.write(b"C")
        data, expected = b"", 1
        while True:
            c = p.getc(10)
            if c == YM_EOT:
                p.write(bytes([YM_NAK]))
                if p.getc(10) != YM_EOT:
                    return files, "second EOT"
                p.write(bytes([YM_ACK]))
                break
            if c not in (YM_SOH, YM_STX):
                return files, "unexpected byte %r" % c
            size = 128 if c == YM_SOH else 1024
            rest = p.read(2 + size + 2, 2)
            if rest is None or ym_crc16(rest[2:2 + size]) != int.from_bytes(rest[2 + size:], "big"):
                p.purge()
                p.write(bytes([YM_NAK]))
                continue
            if rest[0] == expected:
                data += rest[2:2 + size]
                expected = (expected + 1) & 0xFF
            n += 1
            if drop_ack == n:
                continue
            p.write(bytes([YM_ACK]))
        files.append((name.decode(), data[:length]))


# connections of local TCP port forwarded to other port (USB host connected with USB device)
class TcpProxy:
    def __init__(self, port, target):
        self.target = target
        self.socks = []
        self.listener = socket.socket()
        self.listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.listener.bind(("127.0.0.1", port))
        self.listener.listen(1)
        threading.Thread(target=self._accept, daemon=True).start()

    def _accept(self):
        while True:
            try:
                a, _ = self.listener.accept()
                b = socket.create_connection(("127.0.0.1", self.target))
            except OSError:
                return
            self.socks += [a, b]
            for src, dst in ((a, b), (b, a)):
                src.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                threading.Thread(target=self._copy, args=(src, dst), daemon=True).start()

    @staticmethod
    def _copy(src, dst):
        try:
            while data := src.recv(65536):
                dst.sendall(data)
        except OSError:
            pass
        for s in (src, dst):
            try:
                s.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass

    def stop(self):
        for s in [self.listener] + self.socks:
            try:
                s.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            s.close()


class TestRunner:
    def __init__(self, args):
        self.args = args
        self.results = []

    def result(self, name, status, info=""):
        self.results.append((name, status, info))
        color = {PASS: "\x1b[32m", FAIL: "\x1b[31m", SKIP: "\x1b[33m"}[status] if sys.stdout.isatty() else ""
        reset = "\x1b[0m" if color else ""
        print("%-28s %s%s%s %s" % (name, color, status, reset, info))
        sys.stdout.flush()

    # test did not finish: simulator is restarted, so next tests are not affected (hanging program
    # does not receive their commands)
    def recover(self, sim, name):
        if not sim.restart():
            print("%-28s simulator restart failed (see log: %s)" % (name, self.args.log))
            sys.stdout.flush()

    def selected(self, name):
        if not self.args.filter:
            return True
        return any(f and (f in name.lower()) for f in self.args.filter.lower().split("|"))

    # tests of a list (simtest.toml) in its order: tests of the group (None: all tests), names with
    # prefix, available: requirements met by this run (board, tap, drvset)
    def list_tests(self, sim, spec, group=None, prefix="", available=()):
        for t in spec.get("test", []):
            if group is not None and t.get("group") != group:
                continue

            name = prefix + t["name"]
            if not self.selected(name):
                continue

            missing = [req for req in t.get("requires", []) if req not in available]
            if missing:
                self.result(name, SKIP, ", ".join(REQUIRES[req] for req in missing))
                continue

            timeout = t.get("timeout", "default")
            self.summary_test(sim, name, t.get("cwd", spec.get("cwd", "/host/tests")), t["cmd"],
                              TIMEOUTS[timeout] if isinstance(timeout, str) else timeout, t.get("setup", ()))

    # requirements of tests met by this run
    def available(self, board):
        return ([] if not board else ["board"]) + ([] if not self.args.tap else ["tap"]) + \
               ([] if not self.args.drvset else ["drvset"])

    # run program which prints SUMMARY line, setup commands are executed before (e.g. format, mount)
    # licenses of the build (sim-licenses.txt.gz copied to /host) printed by program licenses, SBOM
    # of build (sim.spdx)
    def licenses_test(self, sim):
        name = "licenses: file and SBOM"
        if not self.selected(name):
            return

        build = os.path.dirname(os.path.abspath(self.args.rom))
        gz = os.path.join(build, "sim-licenses.txt.gz")
        if not os.path.isfile(gz):
            self.result(name, SKIP, "sim-licenses.txt.gz not found")
            return
        shutil.copy(gz, self.args.hostfs_dir)

        ok, out = sim.run("licenses /host/sim-licenses.txt.gz", DEFAULT_TIMEOUT)
        expected = ("dnx RTOS kernel", "FreeRTOS Kernel", "lwIP", "License: LicenseRef-dnx-RTOS",
                    "License: MIT", "GNU GENERAL PUBLIC LICENSE")
        missing = [e for e in expected if e not in out]
        if not ok or missing:
            self.result(name, FAIL, "licenses: missing %s" % ", ".join(missing))
            return

        spdx = os.path.join(build, "sim.spdx")
        if not os.path.isfile(spdx):
            self.result(name, SKIP, "sim.spdx not found")
            return

        text = open(spdx).read()
        packages = text.count("PackageName:")
        fields = ("SPDXID: SPDXRef-Package-", "PackageDownloadLocation:", "PackageLicenseDeclared:",
                  "PackageCopyrightText:", "Relationship: SPDXRef-DOCUMENT DESCRIBES")
        bad = [f for f in fields if text.count(f) != packages]
        refs = set(re.findall(r"LicenseRef-[\w.\-]+", text))
        undefined = [r for r in refs if "LicenseID: " + r not in text]
        if not text.startswith("SPDXVersion: SPDX-2.3") or bad or undefined or packages < 5:
            self.result(name, FAIL, "sim.spdx: %s" % (bad or undefined or "invalid document"))
            return

        self.result(name, PASS, "%u packages" % packages)

    def stack_depth_test(self, sim):
        # stacktest: main thread 2 KiB, other thread 4 KiB + space for context and kernel (the same
        # for both threads); make test-sim builds appsets with stacktest=-50%
        name = "appsets: stack depth"
        if not self.selected(name):
            return

        ok, out = sim.run("stacktest", DEFAULT_TIMEOUT)
        m = re.search(r"STACK: main (\d+) thread (\d+)", out)
        if not ok or not m:
            self.result(name, FAIL, "no stack sizes")
            return

        main, thread = int(m.group(1)), int(m.group(2))
        info = "main: %u B, thread: %u B" % (main, thread)
        if thread - main == 2048:
            self.result(name, SKIP, info + ", stacktest=-50% is not set in __PROGRAMS_STACK_LIST__ (make test-sim)")
        else:
            self.result(name, PASS if thread - main == 1024 else FAIL, info)

    def appset_test(self, sim):
        name = "appsets: testappset"
        if not any(self.selected(n) for n in (name, "libc: stdio", "kernel: descriptors", "kernel: socket options",
                                              "vfs: read/write modes", "appsetfs: mount/umount",
                                              "appsets: stack depth")):
            return

        ok, out = sim.run("appsettest", DEFAULT_TIMEOUT)
        if ok and ("is unknown command" in out):
            self.result(name, SKIP, "simulator built without sim-env/testappset (make test-sim or SIM_APPSETS)")
            return

        if self.selected(name):
            self.summary_test(sim, name, None, "appsettest", DEFAULT_TIMEOUT)
        self.summary_test(sim, "libc: stdio", "/tmp", "stdiotest", DEFAULT_TIMEOUT)
        self.summary_test(sim, "kernel: descriptors", None, "desctest", DEFAULT_TIMEOUT)
        self.summary_test(sim, "kernel: socket options", None, "sockopttest", DEFAULT_TIMEOUT)
        self.summary_test(sim, "vfs: read/write modes", "/tmp", "rwmodetest", DEFAULT_TIMEOUT)
        self.stack_depth_test(sim)
        self.appsetfs_mount_test(sim)

    # shell pipeline: reader gets EOF when writer finishes (grep was blocked on closed pipe)
    def pipeline_test(self, sim):
        name = "dsh: pipeline"
        if not self.selected(name):
            return

        ok, out = sim.run("ls /bin | grep un | grep ame", 10)
        if not ok:
            self.result(name, FAIL, "pipeline does not finish")
        elif "uname" not in out:
            self.result(name, FAIL, "no output")
        else:
            self.result(name, PASS)

    # tar archiver: tree of files in /host/tar/src, archives of dnx checked by Python tarfile and
    # archives of Python tarfile extracted by dnx (contents compared on the host)
    def tar_tests(self, sim):
        names = ("tar: create", "tar: extract", "tar: list and members", "tar: pipe", "tar: unsafe paths")
        if not any(self.selected(n) for n in names):
            return

        base = os.path.join(self.args.hostfs_dir, "tar")
        shutil.rmtree(base, ignore_errors=True)
        src = os.path.join(base, "src")
        tar_tree(src)

        def run(cmd, timeout=FSTEST_TIMEOUT):
            ok, out = sim.run(cmd, timeout)
            if not ok:
                self.recover(sim, "tar")
                return None, out
            ok, status = sim.run("echo status=$?")
            m = re.search(r"status=(\d+)", status)
            return (int(m.group(1)) if m else -1), out

        def fail(name, info):
            self.result(name, FAIL, info)

        # lines of output without command and prompt
        def lines(out):
            return [ln.strip() for ln in out.replace("\r", "").splitlines()[1:]
                    if ln.strip() and not ln.startswith("root@") and ln.strip() != "$"]

        # archives created by dnx
        name = "tar: create"
        if self.selected(name):
            err = None
            for arch, opts in (("out.tar.gz", "-czf"), ("out.tar", "-cf")):
                status, out = run("tar %s /host/tar/%s -C /host/tar src" % (opts, arch))
                if status != 0:
                    err = "%s: status %s: %s" % (arch, status, output_line(out))
                    break
                err = tar_compare_archive(os.path.join(base, arch), src, "src")
                if err:
                    err = "%s: %s" % (arch, err)
                    break
            if not err:
                # archive in the archived tree is not stored in itself
                status, out = run("tar -czf /host/tar/src/self.tgz -C /host/tar src")
                os.remove(os.path.join(src, "self.tgz")) if os.path.exists(os.path.join(src, "self.tgz")) else None
                if status != 0 or "file is the archive" not in out:
                    err = "archive in archived tree: status %s: %s" % (status, output_line(out))
            if err:
                fail(name, err)
            else:
                gz = os.path.getsize(os.path.join(base, "out.tar.gz"))
                raw = os.path.getsize(os.path.join(base, "out.tar"))
                self.result(name, PASS, "gzip %u%% of %u B" % (100 * gz // raw, raw))

        # archives of Python tarfile extracted by dnx
        archives = tar_host_archives(base, src)
        name = "tar: extract"
        if self.selected(name):
            err = None
            for i, arch in enumerate(archives):
                dst = "x%u" % i
                status, out = run("tar -xf /host/tar/%s -C /host/tar/%s" % (arch, dst))
                if status != 0:
                    err = "%s: status %s: %s" % (arch, status, output_line(out))
                    break
                err = tar_compare_dirs(src, os.path.join(base, dst, "src"))
                if err:
                    err = "%s: %s" % (arch, err)
                    break
            if err:
                fail(name, err)
            else:
                self.result(name, PASS, ", ".join(archives))

        name = "tar: list and members"
        if self.selected(name):
            status, out = run("tar -tf /host/tar/%s" % archives[0])
            listed = lines(out)
            expected = tar_names(os.path.join(base, archives[0]))
            missing = [n for n in expected if n not in listed] + ([] if len(listed) == len(expected) else ["count"])
            status2, out2 = run("tar -xzf /host/tar/%s -C /host/tar/members src/sub ./src/a.txt" % archives[1])
            got = sorted(os.path.relpath(os.path.join(d, f), os.path.join(base, "members"))
                         for d, _, files in os.walk(os.path.join(base, "members")) for f in files)
            want = sorted(os.path.relpath(os.path.join(d, f), base)
                          for d, _, files in os.walk(os.path.join(src, "sub")) for f in files) + ["src/a.txt"]
            if status != 0 or missing:
                fail(name, "list: status %s, missing %s" % (status, missing[:3]))
            elif status2 != 0 or sorted(got) != sorted(want):
                fail(name, "members: status %s, extracted %s" % (status2, got[:5]))
            else:
                self.result(name, PASS, "%u entries" % len(expected))

        name = "tar: pipe"
        if self.selected(name):
            status, out = run("tar -czf - -C /host/tar src | tar -xf - -C /host/tar/pipe")
            err = tar_compare_dirs(src, os.path.join(base, "pipe", "src"))
            status2, out2 = run("tar -cf - -C /host/tar src | tar -tf -")
            n = len(tar_names(os.path.join(base, archives[0])))
            listed = len(lines(out2))
            if status != 0 or err:
                fail(name, "gzip: status %s: %s" % (status, err or output_line(out)))
            elif status2 != 0 or listed != n:
                fail(name, "list: status %s, %u of %u entries" % (status2, listed, n))
            else:
                self.result(name, PASS)

        name = "tar: unsafe paths"
        if self.selected(name):
            status, out = run("tar -xf /host/tar/unsafe.tar -C /host/tar/unsafe/dst")
            outside = os.path.exists(os.path.join(base, "unsafe", "evil.txt"))
            inside = os.path.join(base, "unsafe", "dst", "abs.txt")
            if outside:
                fail(name, "file with '..' created outside of directory")
            elif status == 0 or "'..'" not in out:
                fail(name, "status %s: %s" % (status, output_line(out)))
            elif not os.path.isfile(inside) or open(inside, "rb").read() != b"abs":
                fail(name, "absolute path not extracted in directory")
            else:
                self.result(name, PASS)

    # file tools (find, sha256sum, head, tail, wc, mv, ps, kill): results compared with Python
    def tools_tests(self, sim):
        names = ("tools: find", "tools: sha256sum", "tools: head/tail/wc", "tools: tail -f", "tools: mv",
                 "tools: ps/kill")
        if not any(self.selected(n) for n in names):
            return

        base = os.path.join(self.args.hostfs_dir, "tools")
        shutil.rmtree(base, ignore_errors=True)
        tools_tree(base)

        # command executed in /host/tools: exit status and lines of output (without command and prompt)
        def run(cmd, timeout=DEFAULT_TIMEOUT):
            ok, out = sim.run(cmd, timeout)
            if not ok:
                self.recover(sim, "tools")
                sim.run("cd /host/tools")
                return None, []
            _, status = sim.run("echo status=$?")
            m = re.search(r"status=(\d+)", status)
            lines = [ln.rstrip() for ln in out.replace("\r", "").splitlines()[1:]
                     if not ln.startswith("root@") and ln.strip() != "$"]
            return (int(m.group(1)) if m else -1), lines

        sim.run("cd /host/tools")

        name = "tools: find"
        if self.selected(name):
            files = tools_paths(os.path.join(base, "f"))
            checks = [
                ("find f", ["f"] + ["f/" + p for p in files]),
                ("find f -name '*.log'", ["f/" + p for p in files if p.endswith(".log")]),
                ("find f -iname '*.txt' -o -type d -empty",
                 ["f/" + p for p in files if p.lower().endswith(".txt") or p == "empty"]),
                ("find f -type f -size +2k", ["f/a/b/big.log", "f/old.log"]),
                ("find f -type f -size -1", ["f/zero"]),
                ("find f -maxdepth 1 -type f ! -name zero", ["f/old.log", "f/x.log"]),
                ("find f -mindepth 2 -type d", ["f/a/b"]),
                ("find f -path 'f/a/*' -name '*.TXT'", ["f/a/y.TXT"]),
                ("find f ( -name '*.log' -o -name '*.TXT' ) -a ! -path '*/b/*'",
                 ["f/a/y.TXT", "f/old.log", "f/x.log"]),
                ("find f -type f -mtime +1", ["f/old.log"]),
                ("find f -name 'x.log' -exec wc -l {} ';'", ["    100 f/x.log"]),
                ("find f -name '*.tmp' -delete", []),
            ]
            err = None
            for cmd, expected in checks:
                status, lines = run(cmd)
                if status != 0 or sorted(lines) != sorted(expected):
                    err = "%s: status %s, output %s" % (cmd, status, lines[:4])
                    break
            if not err and any(p.endswith(".tmp") for p in tools_paths(os.path.join(base, "f"))):
                err = "-delete: files not removed"
            if not err:
                status, lines = run("find f -badopt")
                if status == 0:
                    err = "unknown predicate accepted"
            if err:
                self.result(name, FAIL, err)
            else:
                self.result(name, PASS, "%u expressions" % len(checks))

        name = "tools: sha256sum"
        if self.selected(name):
            sums = os.path.join(base, "sha")
            names_ = sorted(os.listdir(sums))
            status, lines = run("sha256sum " + " ".join("sha/" + n for n in names_) + " > /host/tools/sums.txt")
            expected = ["%s  sha/%s" % (hashlib.sha256(open(os.path.join(sums, n), "rb").read()).hexdigest(), n)
                        for n in names_]
            got = open(os.path.join(base, "sums.txt")).read().splitlines() if status == 0 else []
            status2, lines2 = run("sha256sum -c sums.txt")
            with open(os.path.join(sums, names_[0]), "ab") as f:
                f.write(b"x")
            status3, lines3 = run("sha256sum -c sums.txt")
            if got != expected:
                self.result(name, FAIL, "hashes differ: %s" % [g for g in got if g not in expected][:2])
            elif status2 != 0 or lines2 != ["sha/%s: OK" % n for n in names_]:
                self.result(name, FAIL, "-c: status %s, output %s" % (status2, lines2[:2]))
            elif status3 == 0 or "sha/%s: FAILED" % names_[0] not in lines3:
                self.result(name, FAIL, "-c of changed file: status %s, output %s" % (status3, lines3[:2]))
            else:
                self.result(name, PASS, "%u files" % len(names_))

        name = "tools: head/tail/wc"
        if self.selected(name):
            text = open(os.path.join(base, "f", "x.log")).read()
            noeol = open(os.path.join(base, "noeol.txt")).read()

            def lines(data, n):
                return "".join(data.splitlines(True)[:n] if n >= 0 else data.splitlines(True)[n:])

            def wc(data, name, fields="lwc"):
                vals = {"l": data.count("\n"), "w": len(data.split()), "c": len(data)}
                return " ".join("%7u" % vals[f] for f in fields) + " %s\n" % name

            # output is redirected to file and compared exactly
            checks = [
                ("head f/x.log", lines(text, 10)),
                ("head -n 3 f/x.log", lines(text, 3)),
                ("head -5 noeol.txt", noeol),
                ("head -c 13 f/x.log", text[:13]),
                ("cat f/x.log | head -n 2", lines(text, 2)),
                ("tail f/x.log", lines(text, -10)),
                ("tail -n 2 noeol.txt", lines(noeol, -2)),
                ("tail -n +98 f/x.log", text[text.index("line 98"):]),
                ("tail -c 9 f/x.log", text[-9:]),
                ("tail -c +785 f/x.log", text[784:]),
                ("cat f/x.log | tail -n 4", lines(text, -4)),
                ("cat noeol.txt | tail -n 2", lines(noeol, -2)),
                ("cat f/x.log | tail -c 9", text[-9:]),
                ("tail -n 0 f/x.log", ""),
                ("head -n 1 f/x.log noeol.txt", "==> f/x.log <==\n" + lines(text, 1) + "\n==> noeol.txt <==\n" +
                 lines(noeol, 1)),
                ("wc f/x.log noeol.txt", wc(text, "f/x.log") + wc(noeol, "noeol.txt") + wc(text + noeol, "total")),
                ("cat noeol.txt | wc -w", "%u\n" % len(noeol.split())),
                ("wc -l -c noeol.txt", wc(noeol, "noeol.txt", "lc")),
            ]
            out = os.path.join(base, "out.txt")
            err = None
            for cmd, expected in checks:
                status, _ = run(cmd + " > /host/tools/out.txt")
                got = open(out).read() if os.path.exists(out) else None
                if status != 0 or got != expected:
                    err = "%s: status %s, output %r, expected %r" % (cmd, status, (got or "")[:40], expected[:40])
                    break
            if err:
                self.result(name, FAIL, err)
            else:
                self.result(name, PASS, "%u commands" % len(checks))

        # data appended by the host are printed, CTRL+C finishes the program
        name = "tools: tail -f"
        if self.selected(name):
            path = os.path.join(base, "follow.log")
            with open(path, "w") as f:
                f.write("first\nsecond\n")
            start = len(sim.out)
            os.write(sim.fd, b"tail -n 1 -f follow.log\r")
            sim.read(2, lambda: "second" in sim.out[start:])
            with open(path, "a") as f:
                f.write("appended 1\nappended 2\n")
            sim.read(5, lambda: "appended 2" in sim.out[start:])
            os.write(sim.fd, b"\x03")
            ok = sim.wait_prompt(5, start)
            out = sim.out[start:].replace("\r", "")
            if not ok:
                self.recover(sim, name)
                sim.run("cd /host/tools")
                self.result(name, FAIL, "CTRL+C does not finish the program")
            elif "first" in out or "second\nappended 1\nappended 2\n" not in out:
                self.result(name, FAIL, "output: %r" % out[:120])
            else:
                self.result(name, PASS)

        name = "tools: mv"
        if self.selected(name):
            m = os.path.join(base, "m")
            steps = [
                ("mv m/a.txt m/b.txt", lambda: not os.path.exists(m + "/a.txt") and
                 open(m + "/b.txt").read() == "a"),
                ("mv m/b.txt m/dir", lambda: open(m + "/dir/b.txt").read() == "a"),
                ("mv m/c.txt m/dir/b.txt", lambda: open(m + "/dir/b.txt").read() == "c" and
                 not os.path.exists(m + "/c.txt")),
                ("mv -n m/d.txt m/dir/b.txt", lambda: open(m + "/dir/b.txt").read() == "c" and
                 os.path.exists(m + "/d.txt")),
                ("mv m/dir m/dir2", lambda: open(m + "/dir2/b.txt").read() == "c" and not os.path.exists(m + "/dir")),
                ("mv m/dir2 /tmp/mvtest", lambda: not os.path.exists(m + "/dir2")),
                ("mv /tmp/mvtest m/back", lambda: open(m + "/back/b.txt").read() == "c" and
                 open(m + "/back/sub/big.bin", "rb").read() == open(base + "/big.ref", "rb").read()),
                ("mv m/d.txt m/e.txt m/back", lambda: os.path.exists(m + "/back/d.txt") and
                 os.path.exists(m + "/back/e.txt")),
            ]
            err = None
            for cmd, check in steps:
                status, lines = run(cmd)
                if status != 0 or not check():
                    err = "%s: status %s, output %s" % (cmd, status, lines[:2])
                    break
            if not err:
                status, lines = run("mv m/back m/back/sub")
                if status == 0 or not os.path.isdir(m + "/back"):
                    err = "directory moved into itself"
            if err:
                self.result(name, FAIL, err)
            else:
                self.result(name, PASS)

        # tail -f in background is finished by TERM (request) and KILL
        name = "tools: ps/kill"
        if self.selected(name):
            err = None
            for sig in ("", "-9 "):
                run("tail -f f/x.log > /tmp/tail.out &")
                sim.read(1)
                status, lines = run("ps")
                pids = [ln.split()[0] for ln in lines if ln.endswith("tail -f f/x.log")]
                if status != 0 or len(pids) != 1 or not lines or not lines[0].split()[:2] == ["PID", "USER"]:
                    err = "ps: status %s, output %s" % (status, lines[:3])
                    break
                status, lines = run("kill %s%s" % (sig, pids[0]))
                sim.read(1.5)
                _, after = run("ps")
                if status != 0 or any(ln.endswith("tail -f f/x.log") for ln in after):
                    err = "kill %s%s: status %s, process %s" % (sig, pids[0], status,
                                                                 "running" if status == 0 else lines[:1])
                    run("kill -9 %s" % pids[0])
                    break
            if not err:
                status, lines = run("kill 30000")
                if status == 0 or "No such process" not in " ".join(lines):
                    err = "kill of not existing process: status %s" % status
            if err:
                self.result(name, FAIL, err)
            else:
                self.result(name, PASS)

        sim.run("cd /")

    # hex editor hexed: edit in hex and ASCII columns, go to, undo, fill of marked range, search with
    # any byte, save (only changed bytes written, size kept); read-only mode does not change file
    # encrypted and signed firmware files (tools/fwcrypt.py) verified and decrypted by fwcrypt program
    # (fwcrypt library, /dev/crypto): sizes around I/O chunk, carry of 128-bit CTR counter, rejected files
    def fwcrypt_tests(self, sim):
        names = ("fwcrypt: verify and decrypt", "fwcrypt: rejected files")
        if not any(self.selected(n) for n in names):
            return

        try:
            import fwcrypt
        except ImportError as e:
            for n in names:
                self.result(n, SKIP, "tools/fwcrypt.py: %s" % e)
            return

        ok, out = sim.run("fwcrypt", DEFAULT_TIMEOUT)
        if ok and ("is unknown command" in out):
            for n in names:
                self.result(n, SKIP, "fwcrypt program is not in the appset")
            return

        base = os.path.join(self.args.hostfs_dir, "fwcrypt")
        shutil.rmtree(base, ignore_errors=True)
        os.makedirs(base)

        try:
            be = fwcrypt.backend(argparse.Namespace(backend="auto", passin=None))
            keys = {}
            for k in ("a", "b"):
                aes, sign = os.path.join(base, k + ".aes"), os.path.join(base, k + ".pem")
                fwcrypt.write_file(aes, os.urandom(fwcrypt.AES_KEY_SIZE))
                fwcrypt.write_file(sign, be.generate_sign_key())
                fwcrypt.write_file(os.path.join(base, k + ".pub"), be.public_from_private(sign))
                keys[k] = (fwcrypt.load_aes_key(aes), sign)
        except fwcrypt.FwError as e:
            for n in names:
                self.result(n, SKIP, str(e))
            return

        def pack(name, data, key="a", iv=None, fw_version=0):
            img = fwcrypt.pack(be, data, keys[key][0], keys[key][1], fw_version, 0, iv)
            fwcrypt.write_file(os.path.join(base, name), img)
            return img

        def run(cmd, timeout=FSTEST_TIMEOUT):
            ok, out = sim.run(cmd, timeout)
            if not ok:
                self.recover(sim, "fwcrypt")
                return -1, ""
            _, status = sim.run("echo status=$?")
            m = re.search(r"status=(\d+)", status)
            return (int(m.group(1)) if m else -1), out

        name = "fwcrypt: verify and decrypt"
        if self.selected(name):
            cases = [("empty", 0, None), ("one", 1, None), ("chunk", 2048, None), ("chunk1", 2049, None),
                     ("big", 100003, None), ("wrap128", 5000, bytes.fromhex("ff" * 15 + "f0")),
                     ("wrap64", 5000, bytes.fromhex("00" * 7 + "01" + "ff" * 7 + "fa"))]
            err = None
            for case, size, iv in cases:
                data = os.urandom(size)
                pack(case + ".dfw", data, iv=iv, fw_version=0x030C0001)
                out_path = os.path.join(base, case + ".out")
                status, out = run("fwcrypt decrypt -p /host/fwcrypt/a.pub -k /host/fwcrypt/a.aes "
                                  "/host/fwcrypt/%s.dfw /host/fwcrypt/%s.out" % (case, case))
                if status != 0 or "OK (%u bytes, fw version 0x030c0001)" % size not in out:
                    err = "%s: status %s" % (case, status)
                elif not os.path.isfile(out_path) or open(out_path, "rb").read() != data:
                    err = "%s: decrypted data differ" % case
                if err:
                    break
            if not err:
                status, out = run("fwcrypt verify -p /host/fwcrypt/a.pub /host/fwcrypt/big.dfw")
                if status != 0 or "OK (100003 bytes" not in out:
                    err = "verify: status %s" % status
            if not err:
                status, out = run("fwcrypt info /host/fwcrypt/big.dfw")
                if status != 0 or "0x030c0001" not in out or "AES-256-CTR" not in out:
                    err = "info: status %s" % status
            if err:
                self.result(name, FAIL, err)
            else:
                self.result(name, PASS, "%u files" % len(cases))

        name = "fwcrypt: rejected files"
        if self.selected(name):
            img = pack("good.dfw", os.urandom(10000))
            payload_end = fwcrypt.HEADER_SIZE + 10000

            def damaged(fname, offset):
                b = bytearray(img)
                b[offset] ^= 0x01
                fwcrypt.write_file(os.path.join(base, fname), bytes(b))

            damaged("payload.dfw", 5000)
            damaged("header.dfw", 24)
            damaged("sig.dfw", payload_end + 3)
            fwcrypt.write_file(os.path.join(base, "short.dfw"), img[:-1])
            fwcrypt.write_file(os.path.join(base, "plain.dfw"), b"not a firmware file" * 10)

            # file, keys, expected message
            checks = [("payload.dfw", "a", "a", "signature not valid"),
                      ("header.dfw", "a", "a", "signature not valid"),
                      ("sig.dfw", "a", "a", "signature not valid"),
                      ("good.dfw", "b", "a", "signature not valid"),
                      ("good.dfw", "a", "b", "other AES key"),
                      ("short.dfw", "a", "a", "not a firmware file"),
                      ("plain.dfw", "a", "a", "not a firmware file")]
            err = None
            for fname, pub, aes, msg in checks:
                out_path = os.path.join(base, "rejected.out")
                status, out = run("fwcrypt decrypt -p /host/fwcrypt/%s.pub -k /host/fwcrypt/%s.aes "
                                  "/host/fwcrypt/%s /host/fwcrypt/rejected.out" % (pub, aes, fname))
                if status != 1 or msg not in out:
                    err = "%s (keys %s/%s): status %s, expected '%s'" % (fname, pub, aes, status, msg)
                elif os.path.exists(out_path):
                    err = "%s: output file not removed" % fname
                if err:
                    break
            if not err:
                status, out = run("fwcrypt verify -p /host/fwcrypt/a.pub /host/fwcrypt/payload.dfw")
                if status != 1 or "signature not valid" not in out:
                    err = "verify of damaged file: status %s" % status
            if err:
                self.result(name, FAIL, err)
            else:
                self.result(name, PASS, "%u files" % (len(checks) + 1))

    def hexed_test(self, sim):
        names = ("hexed: edit and save", "hexed: read-only")
        if not any(self.selected(n) for n in names):
            return

        base = os.path.join(self.args.hostfs_dir, "hexed")
        shutil.rmtree(base, ignore_errors=True)
        os.makedirs(base)
        path = os.path.join(base, "data.bin")
        data = bytes(range(256)) + bytes(range(44))

        def key(seq, wait=0.5):
            os.write(sim.fd, seq)
            sim.read(wait)

        name = "hexed: edit and save"
        if self.selected(name):
            with open(path, "wb") as f:
                f.write(data)

            expected = bytearray(data)
            expected[0] = 0x41                    # hex column
            expected[1:3] = b"BC"                 # ASCII column
            expected[0x10:0x14] = b"\xaa\x55\xaa\x55"  # fill of range 0x10..0x13
            expected[0x20] = 0x00                 # found by pattern "20 21 ?? 23"

            os.write(sim.fd, b"hexed /host/hexed/data.bin\r")
            sim.read(2)
            key(b"41")
            key(b"\tBC\t")
            key(b"\x07")                          # ^G go to
            key(b"100\r")
            key(b"FF")
            key(b"\x1a")                          # ^Z undo
            key(b"\x07")
            key(b"10\r")
            key(b"\x02")                          # ^B mark
            key(b"\x07")
            key(b"13\r")
            key(b"\x1bf", 1)                      # Alt+F fill
            key(b"AA 55\r")
            key(b"\x07")
            key(b"0\r")
            key(b"\x17", 1)                       # ^W search
            key(b"20 21 ?? 23\r", 1)
            key(b"00")
            key(b"\x13", 1)                       # ^S save
            key(b"\x18", 1)                       # ^X quit
            ok, _ = sim.run("")

            with open(path, "rb") as f:
                result = f.read()

            errors = []
            if not ok:
                errors.append("hexed does not finish")
                self.recover(sim, name)
            if len(result) != len(data):
                errors.append("size changed: %d" % len(result))
            diff = [i for i in range(min(len(result), len(expected))) if result[i] != expected[i]]
            if diff:
                errors.append("bytes differ at " + ", ".join("0x%X" % i for i in diff[:8]))
            self.result(name, FAIL if errors else PASS, ", ".join(errors))

        name = "hexed: read-only"
        if self.selected(name):
            with open(path, "wb") as f:
                f.write(data)

            start = len(sim.out)
            os.write(sim.fd, b"hexed -r /host/hexed/data.bin\r")
            sim.read(2)
            key(b"00")
            key(b"\x13")
            key(b"\x18", 1)
            ok, _ = sim.run("")
            out = sim.out[start:]

            with open(path, "rb") as f:
                result = f.read()

            errors = []
            if not ok:
                errors.append("hexed does not finish")
                self.recover(sim, name)
            if result != data:
                errors.append("file changed")
            if "[RO]" not in out or "read-only" not in out:
                errors.append("read-only mode not shown")
            self.result(name, FAIL if errors else PASS, ", ".join(errors))

        shutil.rmtree(base, ignore_errors=True)

    # sb/rb: YMODEM transfers through UART:1 (host pseudo terminal) with the host side of the protocol:
    # files sent by dnx (lost ACK repeated), files received by dnx (damaged block repeated)
    def ymodem_test(self, sim):
        name = "tools: sb/rb"
        if not self.selected(name):
            return

        import random
        base = os.path.join(self.args.hostfs_dir, "ymodem")
        shutil.rmtree(base, ignore_errors=True)
        os.makedirs(base)
        rnd = random.Random(99)
        files = [("a.bin", bytes(rnd.getrandbits(8) for _ in range(5000))), ("b.txt", b"hello\n"), ("e.bin", b"")]
        for n, d in files:
            with open(os.path.join(base, n), "wb") as f:
                f.write(d)
        os.makedirs(os.path.join(base, "in"))

        tty.setraw(self.uart_master)
        port = YmPort(self.uart_master)
        port.purge()
        err = None

        start = len(sim.out)
        os.write(sim.fd, ("sb -d /dev/ttyS1 " + " ".join("/host/ymodem/" + n for n, _ in files) + "\r").encode())
        got, rerr = ym_receive(port, drop_ack=2)
        ok = sim.wait_prompt(30, start)
        if rerr or got != files:
            err = "sb: %s, files %s" % (rerr, [(n, len(d)) for n, d in got])
        elif not ok or "3 file(s), 5006 bytes sent" not in sim.out[start:]:
            err = "sb: output %r" % sim.out[start:][-80:]

        if not err:
            start = len(sim.out)
            os.write(sim.fd, b"rb -y -d /dev/ttyS1 -C /host/ymodem/in\r")
            serr = ym_send(port, [("r1.bin", files[0][1]), ("r2.txt", files[1][1])], corrupt=1)
            ok = sim.wait_prompt(30, start)
            out = sim.out[start:]
            rdir = os.path.join(base, "in")
            if serr:
                err = "rb: %s, output %r" % (serr, out[-80:])
            elif not ok or "2 file(s), 5006 bytes received" not in out:
                err = "rb: output %r" % out[-80:]
            elif open(os.path.join(rdir, "r1.bin"), "rb").read() != files[0][1] or \
                    open(os.path.join(rdir, "r2.txt"), "rb").read() != files[1][1]:
                err = "rb: received files differ"

        if not err:
            # existing file without -y: transfer canceled
            start = len(sim.out)
            os.write(sim.fd, b"rb -d /dev/ttyS1 -C /host/ymodem/in\r")
            serr = ym_send(port, [("r2.txt", b"other")])
            ok = sim.wait_prompt(30, start)
            if not serr or "file exists" not in sim.out[start:]:
                err = "rb without -y: %s, output %r" % (serr, sim.out[start:][-80:])

        port.purge()
        if err:
            if not sim.wait_prompt(1):
                self.recover(sim, name)
            self.result(name, FAIL, err)
        else:
            self.result(name, PASS, "YMODEM send and receive")

    # window size of TTY (IOCTL_TTY__GET_WINDOW_SIZE): answer of terminal to cursor position request is
    # sent by the test, program top fits its output to the reported size (command truncated, number of
    # not shown processes); without answer the default size 80x24 is used
    def tty_winsize_test(self, sim):
        name = "tty: window size"
        if not self.selected(name):
            return

        def answer(data):
            if b"\033[6n" in data:
                os.write(sim.fd, b"\033[12;60R")

        sim.on_data = answer
        try:
            ok1, out1 = sim.run("top -n 1", 10)
        finally:
            sim.on_data = None
        sim.read(2.5)  # answer of terminal is valid for 2 s
        ok2, out2 = sim.run("top -n 1", 10)

        def table(out):
            lines = out.split("\n")
            for i, line in enumerate(lines):
                if line.startswith("PID "):
                    return lines[i:]
            return []

        rows1 = table(out1)
        widest = max((len(line.rstrip()) for line in rows1), default=0)
        errors = []
        if not ok1 or not ok2:
            errors.append("top does not finish")
        if not rows1 or widest > 59:
            errors.append("lines wider than 59 columns: %d" % widest)
        if not any(re.match(r"\u2026 \d+ more", line) for line in rows1):
            errors.append("no line of not shown processes")
        if not any(line.rstrip().endswith("\u2026") for line in rows1):
            errors.append("command not truncated")
        if len([l for l in rows1 if re.match(r"\s*\d+ ", l)]) > 12 - 8:
            errors.append("too many processes for 12 rows")
        rows2 = table(out2)
        if any("more" in line for line in rows2) or not any(re.match(r"\s*1 ", l) for l in rows2):
            errors.append("default size not used without answer of terminal")
        self.result(name, FAIL if errors else PASS, ", ".join(errors))

        # scroll of top (keys of TTY in line mode, no raw mode), full command lines, whole command
        # line in procfs, key Page Up ignored by shell
        name = "tty: top scroll"
        if not self.selected(name):
            return

        def key(data, wait=1.5):
            start = len(sim.out)
            os.write(sim.fd, data)
            sim.read(wait)
            return sim.out[start:]

        args = " -w 60" * 15  # long command line of top
        screen0 = key(b"top -r 12" + args.encode() + b"\r", 2.5)
        screen1 = key(b"\033[6~")        # Page Down
        screen2 = key(b"\033[A" * 6, 2)  # Arrow Up
        screen3 = key(b"c")              # full command lines
        key(b"q", 1)
        ok, _ = sim.run("")
        errors = []
        if not ok:
            errors.append("top does not finish by q")
        if "more" not in screen0 or "above" in screen0:
            errors.append("first page")
        if not re.search(r"\u2026 \d+ above", screen1):
            errors.append("Page Down does not scroll")
        if "above" in screen2.split("PID ")[-1]:
            errors.append("Arrow Up does not scroll back")
        tail = re.findall(r"^ {50,}(-w 60.*)$", screen3, re.M)
        if not tail:
            errors.append("command line not wrapped in full command mode")

        out = sim.run("ls /proc/pid", 10)[1]
        pids = [int(x) for x in re.findall(r":\d\d(\d+)\s*$", out, re.M)]
        own = "/proc/pid/%d" % (max(pids) + 1 if pids else 0)
        cmd = "cat " + " ".join([own] * 12)
        _, out = sim.run(cmd, 10)
        if ("Command: " + cmd) not in out:
            errors.append("command line in procfs truncated")

        start = len(sim.out)
        os.write(sim.fd, b"\033[5~")  # Page Up in shell
        sim.read(1)
        if "not found" in sim.out[start:] or "Unknown" in sim.out[start:]:
            errors.append("Page Up executed as command by shell")
        sim.run("")
        self.result(name, FAIL if errors else PASS, ", ".join(errors))

    # appsetfs: unmount of appset that is not used, start of its program fails, mount again,
    # second mount of the same appset is refused (EBUSY)
    def appsetfs_mount_test(self, sim):
        name = "appsetfs: mount/umount"
        if not self.selected(name):
            return

        steps = (
            ("umount /opt/testappset", lambda out: ("rror" not in out) and ("No such" not in out)),
            ("/opt/testappset/echo", lambda out: "is unknown command" in out),
            ("mount /dev/appset0 appsetfs /opt/testappset", lambda out: "rror" not in out),
            ("mkdir /tmp/appset2", lambda out: True),
            ("mount /dev/appset0 appsetfs /tmp/appset2", lambda out: "busy" in out),
            ("/opt/testappset/echo", lambda out: "testappset" in out.replace("/opt/testappset/echo", "")),
        )

        for cmd, check in steps:
            ok, out = sim.run(cmd, DEFAULT_TIMEOUT)
            if not ok or not check(out):
                lines = [l for l in out.strip().splitlines() if l.strip()]
                self.result(name, FAIL, "'%s': %s" % (cmd, lines[-2] if len(lines) > 1 else "no output"))
                return

        self.result(name, PASS, "")

    # drvset partition (example driver): registration at boot, initialization, read and release
    def drvset_test(self, sim):
        name = "drvset: example driver"
        if not self.selected(name):
            return

        if not self.args.drvset:
            self.result(name, SKIP, "drvset image not found (make build-sim-drvset, --drvset)")
            return

        if "drvset: 1 modules, 1 file systems registered" not in sim.out:
            self.result(name, FAIL, "partition not registered at boot (see log: %s)" % self.args.log)
            return

        steps = (("modprobe -i EXAMPLE 0 0 /dev/example", "initialized"),
                 ("cat /dev/example", "irq: 0"),
                 ("modprobe -R /dev/example", "released"))
        for cmd, expected in steps:
            ok, out = sim.run(cmd)
            if not ok or expected not in out:
                self.result(name, FAIL, "'%s': '%s' expected" % (cmd, expected))
                return

        self.result(name, PASS, "registered, initialized, read, released")

    # file system of drvset partition (ramfs of the kernel built into the partition as dsramfs)
    def drvset_fs_test(self, sim):
        name = "fstest: dsramfs (drvset)"
        if not self.selected(name):
            return

        if not self.args.drvset:
            self.result(name, SKIP, "drvset image not found (make build-sim-drvset, --drvset)")
            return

        self.summary_test(sim, name, "/mnt/dsfs", "fstest", FSTEST_TIMEOUT,
                          ("mkdir /mnt/dsfs", "mount - dsramfs /mnt/dsfs"))

    # partition with incorrect header is rejected and system starts (separate simulator)
    def drvset_bad_image_test(self, log, tmpdir):
        name = "drvset: incorrect image"
        if not self.selected(name):
            return

        if not self.args.drvset:
            self.result(name, SKIP, "drvset image not found (make build-sim-drvset, --drvset)")
            return

        with open(self.args.drvset, "rb") as f:
            image = bytearray(f.read())
        struct.pack_into("<H", image, 4, 0xBAD)  # header version
        bad = os.path.join(tmpdir, "drvset-bad.bin")
        with open(bad, "wb") as f:
            f.write(image)

        argv = [self.args.sim, "--disk", "0=%s:ro" % self.args.rom, "--drvset", bad]
        log.write("\n$ %s\n" % " ".join(argv))
        sim = Simulator(argv, log, self.args.verbose)
        try:
            booted = sim.read(BOOT_TIMEOUT, lambda: "\n$ " in sim.out)
            sim.read(1)
            ok, out = sim.run("modprobe -i EXAMPLE 0 0 /dev/example") if booted else (False, "")
            if not booted:
                self.result(name, FAIL, "system does not start (see log: %s)" % self.args.log)
            elif "drvset: unsupported header version" not in sim.out:
                self.result(name, FAIL, "partition error not reported")
            elif not ok or "initialized" in out:
                self.result(name, FAIL, "module of rejected partition initialized")
            else:
                self.result(name, PASS, "partition rejected, system started")

            if CRASH.search(sim.out):
                self.result(name + " (crash)", FAIL, "see log: %s" % self.args.log)
        finally:
            sim.stop()

    # simulator started by option --uptime before 2^32 ms (49.7 days): 32-bit millisecond counters
    # (lwIP time, timeouts of programs) wrap, tests are executed after the wrap
    # watchdog of the simulator (WDG driver): the simulator is restarted when the system does not
    # reset the watchdog on time, so the test uses its own simulator
    def wdg_test(self, log, tmpdir):
        name = "wdg: system reset"
        if not self.selected(name):
            return

        argv = [self.args.sim, "--disk", "0=%s:ro" % self.args.rom]
        log.write("\n$ %s\n" % " ".join(argv))
        sim = Simulator(argv, log, self.args.verbose)
        try:
            if not sim.read(BOOT_TIMEOUT, lambda: "\n$ " in sim.out):
                self.result(name, FAIL, "system does not start (see log: %s)" % self.args.log)
                return
            sim.read(1)
            sim.run("")

            # reset time out of range (1..60 s) is not accepted
            _, out61 = sim.run("modprobe -i WDG 0 0 /dev/wdg -c reset_time=61")
            _, out0 = sim.run("modprobe -i WDG 0 0 /dev/wdg -c reset_time=0")

            # watchdog is started and is not reset by the system: the simulator is restarted
            start = len(sim.out)
            _, armed = sim.run("modprobe -i WDG 0 0 /dev/wdg -c reset_time=%u" % WDG_RESET_TIME)
            sim.read(WDG_RESET_TIME - 1)
            early = "WDG: watchdog not reset" in sim.out[start:]
            reset = sim.read(WDG_RESET_TIME + 2, lambda: "WDG: watchdog not reset" in sim.out[start:])
            booted = sim.read(BOOT_TIMEOUT, lambda: "\n$ " in sim.out[sim.out.index("WDG: watchdog not reset"):]) \
                if reset else False

            problems = []
            if "error" not in out61 or "error" not in out0:
                problems.append("invalid reset time accepted")
            if "error" in armed:
                problems.append("watchdog not started")
            if early:
                problems.append("reset before the reset time")
            if not reset:
                problems.append("no reset of the system")
            elif not booted:
                problems.append("system does not start after the reset")

            self.result(name, PASS if not problems else FAIL, ", ".join(problems))
        finally:
            sim.stop()

    def uptime_wrap_test(self, log, tmpdir):
        names = ["uptime wrap: time", "uptime wrap: udstest", "uptime wrap: perf: stress"]
        if self.args.board:
            names.insert(1, "uptime wrap: board: net")
        if not any(self.selected(n) for n in names):
            return

        hostfs_dir = os.path.join(tmpdir, "wrap-hostfs")
        shutil.copytree(os.path.join(self.args.root, "sim-env", "tests"), os.path.join(hostfs_dir, "sim-env"))

        start_ms = (1 << 32) - WRAP_BEFORE
        argv = [self.args.sim, "--disk", "0=%s:ro" % self.args.rom, "--hostfs", "host=" + hostfs_dir,
                "--uptime", str(start_ms)]
        if self.args.board:
            argv += ["--board", self.args.board]

        log.write("\n$ %s\n" % " ".join(argv))
        t0 = time.time()
        sim = Simulator(argv, log, self.args.verbose)
        try:
            if not sim.read(BOOT_TIMEOUT, lambda: "\n$ " in sim.out):
                self.result(names[0], FAIL, "system does not start (see log: %s)" % self.args.log)
                return

            # network of board configured by netmgr, then wait for the wrap
            if self.args.board:
                end = time.time() + NETWORK_TIMEOUT
                while time.time() < end:
                    ok, out = sim.run("ifconfig")
                    if (not ok) or ("STATIC IP" in out) or ("DHCP CONFIGURED" in out):
                        break
                    sim.read(1)

            wait = WRAP_BEFORE / 1000 + 2 - (time.time() - t0)
            if wait > 0:
                sim.read(wait)
            sim.read(0.5)
            sim.run("")

            # uptime after the wrap (2^32 ms = 49 days 17:02:47.296), less than 1 minute later
            if self.selected(names[0]):
                ok, out = sim.run("lua -e \"print('uptime_ms=' .. require('dnx').sys.uptime())\"")
                m = re.search(r"uptime_ms=(\d+)", out)
                ms = int(m.group(1)) if m else 0
                after = (1 << 32) <= ms < (1 << 32) + 60000
                self.result(names[0], PASS if ok and after else FAIL,
                            ("uptime %u ms (2^32 + %d ms)" % (ms, ms - (1 << 32))) if m else "uptime not found")

            if self.args.board:
                self.summary_test(sim, "uptime wrap: board: net", "/host/sim-env", "lua net.lua", DEFAULT_TIMEOUT)
            self.summary_test(sim, "uptime wrap: udstest", None, "udstest -t", NETTEST_TIMEOUT)
            self.summary_test(sim, "uptime wrap: perf: stress", None, "perf -s -j %u" % PERF_SIM_TOLERANCE,
                              PERF_TIMEOUT)

            if CRASH.search(sim.out):
                self.result("uptime wrap (crash)", FAIL, "see log: %s" % self.args.log)
        finally:
            sim.stop()

    def romfs_text_test(self, sim, name, mnt):
        """MD5 of compressible text file and its copy (link) of romfs image (reading of compressed blocks)."""
        name = name.replace("fstest: ", "") + ": text"
        md5 = hashlib.md5(romfs_text()).hexdigest()
        for path in (ROMFS_TEXT_FILE, ROMFS_TEXT_COPY):
            ok, out = sim.run("md5sum %s/%s" % (mnt, path), FSTEST_TIMEOUT)
            if not ok:
                self.recover(sim, name)
                self.result(name, FAIL, "timeout or simulator terminated")
                return
            if md5 not in out:
                self.result(name, FAIL, "%s: MD5 %s expected, got: %s" % (path, md5, output_line(out)))
                return
        self.result(name, PASS)

    def romfs_links_test(self, sim, name, mnt, index):
        """Image created with -l contains links; link has own mode, UID and GID (ls)."""
        name = name.replace("fstest: ", "") + ": links"
        links = ROMFS_LINKS.get(index, 0)
        if not links:
            self.result(name, FAIL, "no link in image created with -l")
            return

        mode = int(ROMFS_TEXT_COPY_PERMS[0], 8)
        expected = "-" + "".join(c if mode & (1 << (8 - i)) else "-" for i, c in enumerate("rwxrwxrwx"))
        line = re.compile(r"%s\s+%u\s+%u\s+%u\s.*%s" % (re.escape(expected), ROMFS_TEXT_COPY_PERMS[1],
                                                       ROMFS_TEXT_COPY_PERMS[2], len(romfs_text()),
                                                       re.escape(os.path.basename(ROMFS_TEXT_COPY))))
        ok, out = sim.run("ls %s/%s" % (mnt, os.path.dirname(ROMFS_TEXT_COPY)), FSTEST_TIMEOUT)  # long format
        if not ok:
            self.recover(sim, name)
            self.result(name, FAIL, "timeout or simulator terminated")
        elif not line.search(re.sub(r"\x1b\[[0-9;]*[A-Za-z]", " ", out)):
            self.result(name, FAIL, "mode %s, UID %u, GID %u, size %u of %s expected" % (
                expected, ROMFS_TEXT_COPY_PERMS[1], ROMFS_TEXT_COPY_PERMS[2], len(romfs_text()), ROMFS_TEXT_COPY))
        else:
            self.result(name, PASS, "%u links" % links)

    def romfs_damaged_link_test(self, sim, dev):
        """Link to itself (CRCs correct): mounted without check the link cannot be read and other files
        can, mount with full check (validate) fails."""
        name, mnt = ROMFS_BAD
        md5 = hashlib.md5(romfs_text()).hexdigest()
        steps = (("mkdir " + mnt, lambda out: "rror" not in out),
                 ("mount %s romfs %s" % (dev, mnt), lambda out: "rror" not in out),
                 ("md5sum %s/%s" % (mnt, ROMFS_TEXT_FILE), lambda out: md5 in out),
                 ("md5sum %s/%s" % (mnt, ROMFS_TEXT_COPY), lambda out: md5 not in out),
                 ("umount " + mnt, lambda out: "rror" not in out),
                 ("mount %s romfs %s validate" % (dev, mnt), lambda out: "Mount error" in out))
        for cmd, check in steps:
            ok, out = sim.run(cmd, FSTEST_TIMEOUT)
            if not ok:
                self.recover(sim, name)
                self.result(name, FAIL, "'%s': timeout or simulator terminated" % cmd)
                return
            if CRASH.search(out) or not check(out):
                self.result(name, FAIL, "'%s': unexpected result: %s" % (cmd, output_line(out) or "no error"))
                return
        self.result(name, PASS)

    def summary_test(self, sim, name, cwd, cmd, timeout, setup=(), device=None):
        if not self.selected(name):
            return

        for c in setup:
            ok, out = sim.run(c, timeout)
            if not ok or ("rror" in out) or ("Usage" in out) or ("No such" in out):
                lines = out.strip().splitlines()
                self.result(name, FAIL, "'%s' failed: %s" % (c, lines[-2] if len(lines) > 1 else ""))
                return

        if cwd:
            ok, out = sim.run("cd " + cwd)
            if not ok or ("No such" in out) or ("rror" in out):
                self.result(name, FAIL, "cannot enter %s" % cwd)
                return

        # block device statistics of the test only (after setup)
        iostat = self.args.iostat and device
        if iostat:
            sim.run("iostat -e " + device)

        t = time.time()
        ok, out = sim.run(cmd, timeout)
        dt = time.time() - t

        if not ok:
            self.recover(sim, name)
        elif cwd:
            sim.run("cd /")

        m = SUMMARY.search(out)
        if not ok:
            self.result(name, FAIL, "timeout or simulator terminated")
        elif CRASH.search(out):
            self.result(name, FAIL, "program crashed")
        elif not m:
            self.result(name, FAIL, "no SUMMARY line")
        else:
            executed, passed, failed, skipped = (int(x) for x in m.groups())
            info = "executed: %u, passed: %u, failed: %u, skipped: %u (%.1f s)" % (
                executed, passed, failed, skipped, dt)
            self.result(name, PASS if (failed == 0 and executed > 0) else FAIL, info)

        if iostat:
            _, stat = sim.run("iostat " + device)
            sim.run("iostat -d " + device)
            for line in stat.splitlines()[1:]:
                if line.startswith(device) or line.startswith("  "):
                    print("    " + line.rstrip())

        # performance measurements (results of the PERFORMANCE section)
        if self.args.perf and ok:
            for line in out.splitlines():
                if line.startswith("  ") and ((" KiB/s" in line) or (" us " in line) or ("/s" in line)):
                    print("    " + line.strip())

    # fsbench smoke test: all measurements finished, statistics of device read, files removed;
    # results are printed with option --perf
    def fsbench_test(self, sim, name, cmd, dir):
        if not self.selected(name):
            return

        t = time.time()
        ok, out = sim.run(cmd, FSTEST_TIMEOUT)
        dt = time.time() - t
        if not ok:
            self.recover(sim, name)
        _, ls = sim.run("ls " + dir)

        lines = [l.rstrip() for l in out.splitlines()]
        done = any(l.startswith("meta remove") for l in lines)
        if not ok:
            self.result(name, FAIL, "timeout or simulator terminated")
        elif CRASH.search(out):
            self.result(name, FAIL, "program crashed")
        elif not done:
            self.result(name, FAIL, "not finished: %s" % (lines[-2] if len(lines) > 1 else ""))
        elif ("-D" in cmd) and not any(" W " in l for l in lines):
            self.result(name, FAIL, "no device statistics")
        elif "fsbench" in ls:
            self.result(name, FAIL, "files not removed")
        else:
            self.result(name, PASS, "(%.1f s)" % dt)

        if self.args.perf and ok:
            for l in lines:
                if (" ms " in l) or l.startswith("test "):
                    print("    " + l)

    # USB host (USBH driver): disks are simulated by the USB/IP server (usbip_device.py)
    def usbh_test(self, sim):
        names = ("usbh: enumeration", "usbh: read and write", "usbh: ext2", "usbh: errors", "usbh: disconnection",
                 "usbh: partitions", "usbh: card reader", "usbh: serial adapters", "usbh: keyboard and mouse",
                 "usbh: gamepad", "usbh: hub", "usbh: hub: errors", "usbh: hub: other devices",
                 "usbh: usbd disk", "usbh: usbd serial and hid")
        if not any(self.selected(n) for n in names):
            return

        import usbip_device as usb

        class UsbError(Exception):
            pass

        hostfs = self.args.hostfs_dir
        size = USBH_DISK_SIZE

        def shell(cmd, expected="", timeout=DEFAULT_TIMEOUT):
            ok, out = sim.run(cmd, timeout)
            if not ok or expected not in out or (not expected and re.search(r"No such|Usage|rror|failed", out)):
                raise UsbError("%s: %r" % (cmd, out[-200:]))
            return out

        def check(value, expected, what):
            if value != expected:
                raise UsbError("%s: %r, expected %r" % (what, value, expected))

        def connect(luns, **args):
            dev = usb.UsbipDevice(luns, **args)
            dev.start(self.usbh_port)
            return dev

        # wait for message in the kernel log written after the last call of mark()
        def mark():
            shell("dmesg -C")

        def wait_log(text, timeout=10):
            end = time.time() + timeout
            log = ""
            while text not in log:
                if time.time() > end:
                    raise UsbError("no message %r: %r" % (text, log[-200:]))
                time.sleep(0.2)
                log = sim.run("dmesg")[1]
            return log

        # file written by the host, copied to the disk; disk copied to the file of the host
        def dd_write(data, seek=0, disk="/dev/usbdisk0", bs=SECTOR_SIZE * 64, expected=None):
            with open(os.path.join(hostfs, "usbh.bin"), "wb") as f:
                f.write(data)
            return shell("dd if=/host/usbh.bin of=%s bs=%u count=%u seek=%u" % (
                disk, bs, (len(data) + bs - 1) // bs, seek), expected or "%u bytes copied" % len(data), 90)

        def dd_read(count, skip=0, disk="/dev/usbdisk0", bs=SECTOR_SIZE * 64):
            path = os.path.join(hostfs, "usbh.bin")
            if os.path.exists(path):
                os.remove(path)
            shell("dd if=%s of=/host/usbh.bin bs=%u count=%u skip=%u" % (disk, bs, count, skip),
                  "%u bytes copied" % (count * bs), 90)
            with open(path, "rb") as f:
                return f.read()

        # tool of the host used by part of the test: this part is reported as skipped without the tool
        def optional_tool(part, package, *tools):
            path = find_tool(*tools)
            if not path:
                self.result("usbh: " + part, SKIP, "%s not found (%s)" % (tools[0], package))
            return path

        self.usbh_device = None

        def enumeration():
            # the port and the disk are initialized without device
            shell('modprobe -i USBH 0 0 /dev/usbh -c "port=hs"', "initialized")
            shell("modprobe -i USBH 0 33 /dev/usbdisk0", "initialized")
            shell("modprobe -i USBH 0 1 /dev/ttyUSB0 -c baud=57600", "initialized")
            shell("modprobe -i USBH 0 2 /dev/ttyUSB1", "initialized")
            shell("modprobe -i USBH 0 17 /dev/usbkbd", "initialized")
            shell("modprobe -i USBH 0 18 /dev/usbmouse", "initialized")
            path = os.path.join(hostfs, "usbh.log")
            shell("ls /dev > /host/usbh.log")
            with open(path) as f:
                nodes = re.sub(r"\x1b\[[0-9;]*[A-Za-z]", " ", f.read())
            for node, kind in (("usbh", "c"), ("ttyUSB0", "c"), ("usbkbd", "c"), ("usbmouse", "c"), ("usbdisk0", "b")):
                if re.findall(r"^\s*([bc])[rwx-]{9}.* %s\s*$" % node, nodes, re.M) != [kind]:
                    raise UsbError("type of %s: %r" % (node, nodes))
            shell("dd if=/dev/usbdisk0 of=/dev/null bs=512 count=1", "No medium found")
            mark()
            dev = self.usbh_device = connect([usb.Lun(bytearray(os.urandom(size)))])
            wait_log("USBH: Kingston DataTraveler 3.0 (0951:1666), high speed")
            wait_log("disks: 1")
            shell("storinit /dev/usbdisk0")
            check(dev.errors, [], "errors of the host")

        def read_write():
            dev = self.usbh_device
            data = os.urandom(3 * 1024 * 1024)
            t = time.time()
            dd_write(data)
            wr_time = time.time() - t
            check(bytes(dev.luns[0].data[:len(data)]) == data, True, "written data")
            t = time.time()
            check(dd_read(len(data) // 32768) == data, True, "read data")
            rd_time = time.time() - t

            # requests bigger than one command and not aligned to blocks
            check(dd_read(4, bs=200000) == bytes(dev.luns[0].data[:800000]), True, "read of big blocks")
            dev.luns[0].data[0:4096] = bytes(4096)
            dd_write(b"x" * 1000, bs=1000)
            check(bytes(dev.luns[0].data[:1200]), b"x" * 1000 + bytes(200), "write of part of block")

            # test of hiltest.py
            data = bytes(dev.luns[0].data)
            for cmd, kib in (("read", 2048), ("write", 256)):
                shell("lua /host/sim-env/usbh.lua %s /dev/usbdisk0 %u" % (cmd, kib), "USBH %s: OK" % cmd, 60)
            check(bytes(dev.luns[0].data) == data, True, "data after write test")

            # end of the disk
            shell("dd if=/dev/usbdisk0 of=/dev/null bs=512 count=10 skip=%u" % (size - 1024), "1024 bytes copied")
            check(dev.errors, [], "errors of the host")
            return "write %.1f MiB/s, read %.1f MiB/s" % (3 / wr_time, 3 / rd_time)

        def ext2():
            dev = self.usbh_device
            shell("mkext -i /dev/usbdisk0", timeout=60)
            sim.run("mkdir /mnt")
            shell("mkdir /mnt/usb")
            shell("mount /dev/usbdisk0 ext4fs /mnt/usb")
            ok, out = sim.run("cd /mnt/usb; fstest; cd /", FSTEST_TIMEOUT)
            m = SUMMARY.search(out)
            if not ok or not m or int(m.group(3)) or not int(m.group(2)):
                raise UsbError("fstest: %r" % out[-200:])
            shell("umount /mnt/usb")
            check(dev.errors, [], "errors of the host")

            e2fsck = optional_tool("ext2: e2fsck", "e2fsprogs", "e2fsck")
            if e2fsck:
                path = os.path.join(hostfs, "usbh.img")
                with open(path, "wb") as f:
                    f.write(dev.luns[0].data)
                r = subprocess.run([e2fsck, "-fn", path], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                os.remove(path)
                check(r.returncode, 0, "e2fsck: " + r.stdout[-200:])
            return "fstest passed: " + m.group(2)

        def errors():
            dev = self.usbh_device
            lun = dev.luns[0]
            lun.data[:] = os.urandom(size)

            def read_ok(what):
                check(dd_read(8) == bytes(lun.data[:8 * 32768]), True, what)

            # failed transfers are repeated
            for kind in ("phase", "tag"):
                resets = dev.resets
                dev.fault(0x28, kind)
                read_ok("read after fault " + kind)
                check(dev.resets, resets + 1, "resets after fault " + kind)
                data = os.urandom(65536)
                dev.fault(0x2A, kind)
                dd_write(data)
                check(bytes(lun.data[:len(data)]) == data, True, "write after fault " + kind)

            # temporary errors reported by the disk
            dev.fault(0x28, "sense", 2, usb.NOT_READY)
            read_ok("read of disk not ready")
            dev.fault(0x28, "sense", 1, (6, 0x29, 0))
            read_ok("read after unit attention")

            # permanent errors: without repetition, the disk still works
            for sense, text in ((usb.MEDIUM_ERROR, "I/O error"), (usb.OUT_OF_RANGE, "I/O error")):
                dev.fault(0x28, "stall", 1, sense)
                shell("dd if=/dev/usbdisk0 of=/dev/null bs=512 count=1", text)
            read_ok("read after medium error")

            lun.read_only = True
            data = bytes(lun.data)
            dd_write(bytes(512), expected="ead-only")
            check(bytes(lun.data) == data, True, "data of protected disk")
            lun.read_only = False

            # no response: the port is restarted, the same disk is used
            connections = dev.connections
            mark()
            dev.fault(0x28, "hang")
            read_ok("read after restart of the port")
            check(dev.connections, connections + 1, "restart of the port")
            wait_log("restart of the port")
            data = os.urandom(65536)
            dev.fault(0x2A, "hang")
            dd_write(data)
            check(bytes(lun.data[:len(data)]) == data, True, "write after restart of the port")

            # medium changed: files opened before cannot be used
            shell("dd if=/dev/usbdisk0 of=/dev/null bs=512 count=1", "512 bytes copied")
            dev.fault(0x28, "sense", 1, usb.MEDIUM_CHANGED)
            shell("dd if=/dev/usbdisk0 of=/dev/null bs=512 count=1", "No medium found")
            read_ok("read of changed medium")
            check(dev.errors, [], "errors of the host")

        def disconnection():
            dev = self.usbh_device
            shell("mkext -i /dev/usbdisk0", timeout=60)
            shell("mount /dev/usbdisk0 ext4fs /mnt/usb")
            shell("cp /etc/passwd /mnt/usb/file1; sync")

            # during write
            mark()
            dev.fault(0x2A, "disconnect")
            sim.run("dd if=/dev/zero of=/mnt/usb/file2 bs=4096 count=100; sync", 60)
            wait_log("USBH: device disconnected")

            # other disk (and the same model): not touched by mounted file system
            data = os.urandom(size)
            dev = self.usbh_device = connect([usb.Lun(bytearray(data))], strings=("Kingston", "DataTraveler 3.0", "2"))
            wait_log("disks: 1")
            sim.run("dd if=/dev/zero of=/mnt/usb/file3 bs=4096 count=10; sync", 60)
            shell("dd if=/dev/usbdisk0 of=/dev/null bs=512 count=1", "No medium found")
            shell("umount /mnt/usb", timeout=60)
            check(bytes(dev.luns[0].data) == data, True, "data of the next disk")
            check(0x2A in dev.log, False, "write to the next disk")
            check(dd_read(4) == data[:4 * 32768], True, "read of the next disk")

            # FAT file system: disk disconnected with open data
            mkfs = optional_tool("disconnection: fat", "dosfstools", "mkfs.fat", "mkfs.vfat")
            if mkfs:
                path = os.path.join(hostfs, "usbh.img")
                with open(path, "wb") as f:
                    f.truncate(size)
                subprocess.run([mkfs, path], check=True, stdout=subprocess.DEVNULL)
                with open(path, "rb") as f:
                    dev.luns[0].data[:] = f.read()
                os.remove(path)
                data = bytes(dev.luns[0].data)
                shell("mount /dev/usbdisk0 fatfs /mnt/usb")
                shell("cp /etc/passwd /mnt/usb/file1; sync")
                check(b"FILE1" in dev.luns[0].data, True, "file in FAT")
                data = bytes(dev.luns[0].data)
                mark()
                dev.stop()
                wait_log("USBH: device disconnected")
                dev.start()
                wait_log("disks: 1")
                sim.run("cp /etc/passwd /mnt/usb/file2; sync", 60)
                shell("umount /mnt/usb", timeout=60)
                check(bytes(dev.luns[0].data) == data, True, "data of disk connected again")
                shell("mount /dev/usbdisk0 fatfs /mnt/usb")
                shell("cat /mnt/usb/file1", "root")
                shell("umount /mnt/usb", timeout=60)

            # disconnection without use
            mark()
            dev.stop()
            wait_log("USBH: device disconnected")
            shell("dd if=/dev/usbdisk0 of=/dev/null bs=512 count=1", "No medium found")
            dev.start()
            wait_log("disks: 1")
            check(dd_read(4) == data[:4 * 32768], True, "read after connection")
            check(dev.errors, [], "errors of the host")

        def partitions():
            def disk(parts, seed):
                data = bytearray(bytes((seed,)) * size)
                data[0:SECTOR_SIZE] = bytes(SECTOR_SIZE)
                for i, (start, count) in enumerate(parts):
                    data[446 + 16 * i:462 + 16 * i] = mbr_entry(0x83, start, count)
                    data[start * SECTOR_SIZE:start * SECTOR_SIZE + 4] = b"P%u-%c" % (i + 1, seed)
                data[510:512] = b"\x55\xaa"
                return data

            self.usbh_device.stop()
            dev = self.usbh_device = connect([usb.Lun(disk(((64, 2048), (4096, 4096)), 0x41))])
            mark()
            shell('modprobe -i PART 20 0 /dev/usb -c "path=/dev/usbdisk0,nodes=/dev/usb"', "initialized")
            shell("storinit /dev/usb")
            check(dd_read(1, disk="/dev/usb2", bs=512)[:4], b"P2-A", "partition 2")

            def disconnect():
                mark()
                self.usbh_device.stop()
                wait_log("USBH: device disconnected")

            def exchange(data):
                if self.usbh_device.listener:  # not connected when steps are skipped (no mkfs tools)
                    disconnect()
                mark()
                self.usbh_device = connect([usb.Lun(data)])
                wait_log("disks: 1")
                return self.usbh_device

            # exchange of not used disk: other geometry is read by the first open
            dev = exchange(disk(((128, 1024), (8192, 1024)), 0x42))
            for i in (1, 2):
                check(dd_read(1, disk="/dev/usb%u" % i, bs=512)[:4], b"P%u-B" % i, "partition %u of new disk" % i)

            # the second partition is missing, the third one is new: nodes are updated by storinit
            dev = exchange(disk(((256, 1024),), 0x43))
            check(dd_read(1, disk="/dev/usb1", bs=512)[:4], b"P1-C", "partition 1 of the third disk")
            shell("dd if=/dev/usb2 of=/dev/null bs=512 count=1", "No such device or address")
            dev = exchange(disk(((64, 64), (128, 64), (192, 64)), 0x44))
            shell("storinit /dev/usb")
            check(dd_read(1, disk="/dev/usb3", bs=512)[:4], b"P3-D", "partition 3 of the fourth disk")
            disconnect()
            shell("dd if=/dev/usb1 of=/dev/null bs=512 count=1", "No medium found")
            shell("modprobe -r PART 20 0", "released")
            shell("rm /dev/usb")

            # partition selected by number, initialized without disk
            shell("modprobe -i PART 20 1 /dev/usb1 -c path=/dev/usbdisk0,part=1", "initialized")
            shell("dd if=/dev/usb1 of=/dev/null bs=512 count=1", "No medium found")
            mkfs_fat = optional_tool("partitions: fat", "dosfstools", "mkfs.fat", "mkfs.vfat")
            mkfs_ext4 = optional_tool("partitions: ext4", "e2fsprogs", "mkfs.ext4")
            if mkfs_fat:
                def fat_disk(start, seed):
                    path = os.path.join(hostfs, "usbh.img")
                    with open(path, "wb") as f:
                        f.truncate(size - start * SECTOR_SIZE)
                    subprocess.run([mkfs_fat, path], check=True, stdout=subprocess.DEVNULL)
                    data = disk(((start, size // SECTOR_SIZE - start),), seed)
                    with open(path, "rb") as f:
                        data[start * SECTOR_SIZE:] = f.read()
                    os.remove(path)
                    return data

                # disk connected after initialization, removed when it is mounted, the same disk connected again
                mark()
                dev = self.usbh_device = connect([usb.Lun(fat_disk(64, 0x45))])
                wait_log("disks: 1")
                shell("mount /dev/usb1 fatfs /mnt/usb")
                shell("cp /etc/passwd /mnt/usb/file1; sync")
                disconnect()
                mark()
                dev.start()
                wait_log("disks: 1")
                sim.run("ls /mnt/usb", 60)
                shell("umount /mnt/usb", timeout=60)
                shell("mount /dev/usb1 fatfs /mnt/usb")
                shell("cat /mnt/usb/file1", "root")

                # other disk connected when the file system is mounted: nothing is written to it
                other = bytes(fat_disk(2048, 0x46))
                dev = exchange(bytearray(other))
                sim.run("cp /etc/passwd /mnt/usb/file2; sync", 60)
                shell("umount /mnt/usb", timeout=60)
                check(bytes(dev.luns[0].data) == other, True, "data of other disk")
                shell("mount /dev/usb1 fatfs /mnt/usb")
                shell("cp /etc/passwd /mnt/usb/file3; sync")
                shell("cat /mnt/usb/file3", "root")
                shell("umount /mnt/usb", timeout=60)
                check(b"FILE3" in dev.luns[0].data, True, "file of other disk")

            # disks without partition table: partition 1 is the whole disk
            for fs, mkfs in (("fatfs", mkfs_fat), ("ext4fs", mkfs_ext4)):
                if mkfs:
                    path = os.path.join(hostfs, "usbh.img")
                    with open(path, "wb") as f:
                        f.truncate(size)
                    subprocess.run([mkfs, path], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                    with open(path, "rb") as f:
                        exchange(bytearray(f.read()))
                    os.remove(path)
                    shell("mount /dev/usb1 %s /mnt/usb" % fs)
                    shell("cp /etc/passwd /mnt/usb/whole; sync")
                    shell("cat /mnt/usb/whole", "root")
                    shell("umount /mnt/usb", timeout=60)

            if not self.usbh_device.listener:
                exchange(disk(((64, size // SECTOR_SIZE - 64),), 0x47))

            # partition is opened and closed when it is read by other process
            shell("modprobe -i PART 20 2 /dev/usb2 -c path=/dev/usbdisk0,part=1", "initialized")
            shell("dd if=/dev/usb1 of=/dev/null bs=512 count=10000 > /run/dd.log &")
            t = time.time()
            for _ in range(10):
                shell("dd if=/dev/usb1 of=/dev/null bs=512 count=1", "512 bytes copied")
            check(time.time() - t < 20, True, "time of concurrent access")
            for _ in range(60):
                if "bytes copied" in sim.run("cat /run/dd.log")[1]:
                    break
                time.sleep(0.5)
            check("5120000 bytes copied" in sim.run("cat /run/dd.log")[1], True, "read in background")
            for minor in (1, 2):
                shell("modprobe -r PART 20 %u" % minor, "released")
                shell("rm /dev/usb%u" % minor)
            check(dev.errors, [], "errors of the host")

        # slot 0 is empty, medium in slot 1 has blocks of 4096 bytes
        def card_reader():
            shell("modprobe -i USBH 0 34 /dev/usbdisk1", "initialized")
            self.usbh_device.stop()
            mark()
            data = os.urandom(size)
            dev = self.usbh_device = connect([usb.Lun(None), usb.Lun(bytearray(data), 4096)], pid=0x0002,
                                             strings=("", "Card reader", ""), speed="full")
            wait_log("USBH:  Card reader (0951:0002), full speed")
            wait_log("disks: 2")
            shell("dd if=/dev/usbdisk0 of=/dev/null bs=512 count=1", "No medium found")
            check(dd_read(5, disk="/dev/usbdisk1", bs=1000) == data[:5000], True, "read of disk 1")
            text = os.urandom(5000)
            dd_write(text, disk="/dev/usbdisk1", bs=1000)
            check(bytes(dev.luns[1].data[:8192]) == text + data[5000:8192], True, "write of disk 1")

            # medium inserted to slot 0
            dev.luns[0].data = bytearray(data)
            dev.luns[0].attention = usb.MEDIUM_CHANGED
            check(dd_read(4) == data[:4 * 32768], True, "read of inserted medium")
            check(dev.errors, [], "errors of the host")
            dev.stop()

        def connect_functions(functions, ids=(0x1209, 0x0001, 0x0100), log=None):
            self.usbh_device.stop()
            mark()
            dev = self.usbh_device = usb.UsbipFunctions(functions, vid=ids[0], pid=ids[1], release=ids[2], speed="full")
            dev.start(self.usbh_port)
            wait_log(log)
            return dev

        def wait_for(func, expected, what, timeout=5):
            end = time.time() + timeout
            while func() != expected and time.time() < end:
                time.sleep(0.05)
            check(func(), expected, what)

        # program executed in the background, the function returns its output
        def background(cmd):
            path = os.path.join(hostfs, "usbh.log")
            if os.path.exists(path):
                os.remove(path)
            shell(cmd + (" of=/host/usbh.log > /run/dd.log &" if cmd.startswith("dd ") else " > /host/usbh.log &"))
            time.sleep(0.5)

            def output(size, timeout=10):
                end = time.time() + timeout
                while time.time() < end:
                    if os.path.exists(path) and os.path.getsize(path) >= size:
                        break
                    time.sleep(0.05)
                time.sleep(0.1)
                with open(path, "rb") as f:
                    return f.read()
            return output

        # settings are sent to the adapter after connection and after change, data is sent back by the adapter
        def serial_adapters():
            self.usbh_device.stop()
            shell("echo text > /dev/ttyUSB0")  # data is lost without the adapter
            shell("modprobe -c /dev/ttyUSB0 baud=115200")

            for kind in ("acm", "ftdi", "cp210x", "ch34x", "pl2303"):
                port = usb.SerialPort(kind)

                def settings():
                    s = dict(port.settings)
                    if s.get("baud"):  # accuracy of the divisor
                        s["baud"] = min((9600, 115200), key=lambda b: abs(b - s["baud"]) / b)
                    return s

                dev = connect_functions([port], port.IDS[kind], "USBH: serial ports: 1")
                wait_for(settings, {"baud": 115200, "format": (8, 0, 0), "lines": 3}, kind + " settings")
                shell("lua /host/sim-env/usbh.lua serial /dev/ttyUSB0 20", "USBH serial: OK", 60)
                shell("modprobe -c /dev/ttyUSB0 baud=9600,data_bits=7,parity=even,stop_bits=2,dtr=0")
                check(settings(), {"baud": 9600, "format": (7, 2, 2), "lines": 2}, kind + " new settings")
                # not changed settings
                shell("modprobe -c /dev/ttyUSB0 baud=9600")
                check(settings(), {"baud": 9600, "format": (7, 2, 2), "lines": 2}, kind + " the same settings")
                shell("lua /host/sim-env/usbh.lua serial /dev/ttyUSB0 5", "USBH serial: OK", 60)
                if kind == "ch34x":
                    ok, out = sim.run("modprobe -c /dev/ttyUSB0 stop_bits=1.5")
                    check(not ok or "Not supported" in out, True, "refused settings: " + out)

                # connected again: settings are restored, data is received by the program started before
                shell("modprobe -c /dev/ttyUSB0 stop_bits=1,dtr=1")
                dev.stop()
                output = background("dd if=/dev/ttyUSB0 bs=1 count=6")
                port.settings = {}
                dev.start()
                wait_for(settings, {"baud": 9600, "format": (7, 2, 0), "lines": 3}, kind + " restored settings")
                dev.send(port, b"abc")
                dev.send(port, b"def")
                check(output(6), b"abcdef", kind + " data received by waiting program")
                shell("modprobe -c /dev/ttyUSB0 baud=115200,data_bits=8,parity=off")
                check(dev.errors, [], kind + " errors of the host")

            # two ports of one device, data for the port which is not read does not stop the other one
            ports = [usb.SerialPort("acm"), usb.SerialPort("acm")]
            dev = connect_functions(ports, ports[0].IDS["acm"], "serial ports: 2")
            shell("modprobe -c /dev/ttyUSB1 baud=9600")
            check([p.settings["baud"] for p in ports], [115200, 9600], "baud rates")
            dev.send(ports[0], bytes(5000))
            shell("lua /host/sim-env/usbh.lua serial /dev/ttyUSB1 20", "USBH serial: OK", 60)
            shell("dd if=/dev/ttyUSB0 of=/dev/null bs=100 count=50", "5000 bytes copied")

            # port which does not receive data is disconnected: write is finished
            ports[0].data_out = lambda data: time.sleep(0.2)
            dev.stop()
            shell("dd if=/dev/zero of=/dev/ttyUSB0 bs=1000 count=20", "20000 bytes copied")

        def keyboard_and_mouse():
            keys = bytes.fromhex("05010906a101050719e029e71500250175019508810295017508810195057501050819012905"
                                 "9102950175039101950675081500256505071900296581" "00c0")
            nkro = bytes.fromhex("05010906a1018501050719e029e71500250175019508810219002977957881020508"
                                 "19012905950575019102950175039101c0")
            mouse = bytes.fromhex("05010902a10185020901a100050919012905150025019505750181029501750381010501"
                                  "0930093116018026ff7f751095028106093815812" "57f750895018106050c0a380295018106c0c0"
                                  "050c0901a101850315002" "6ff0319002aff037510950181" "00c0")
            kbd = usb.HidInterface(keys, 1)
            kbd2 = usb.HidInterface(nkro, 0, 32)
            pointer = usb.HidInterface(mouse, 2, 16)
            dev = connect_functions([kbd, pointer, kbd2], log="USBH: keyboard, mouse")

            def key(code, mod=0):
                return bytes((mod, 0, code, 0, 0, 0, 0, 0)), bytes(8)

            wait_for(lambda: (kbd.leds, kbd2.leds), (b"\x01", b"\x01\x01"), "Num Lock")

            # text: a A 1 ! Enter Ctrl+C Alt+x arrow Ctrl+arrow F5 Backspace Shift+Tab
            text = (b"aA1!\r\x03\x1bx\x1b[A\x1b[1;5C\x1b[15~\x7f\x1b[Z", key(4), key(4, 2), key(0x1E), key(0x1E, 0x20),
                    key(0x28), key(6, 1), key(0x1B, 4), key(0x52), key(0x4F, 1), key(0x3E), key(0x2A), key(0x2B, 2))
            # keypad with Num Lock and without it, Caps Lock
            locks = (b"4aB\x1b[Db5", key(0x5C), key(4), key(0x39), key(5), key(0x53), key(0x5C), key(0x39), key(5), key(0x53),
                     key(0x5D))
            for expected, *codes in (text, locks):
                output = background("dd if=/dev/usbkbd bs=1 count=%u" % len(expected))
                dev.send(kbd, *(report for c in codes for report in c))
                check(output(len(expected)), expected, "characters")
            wait_for(lambda: kbd.leds, b"\x01", "LEDs")

            # Polish letters, keys of the second interface (one bit for each key), rollover of keys
            shell("modprobe -c /dev/usbkbd keymap=pl")
            expected = "ąŻxyz".encode()
            output = background("dd if=/dev/usbkbd bs=1 count=%u" % len(expected))
            dev.send(kbd, *key(4, 0x40), *key(0x1D, 0x42))

            def bits(*codes):
                val = 0
                for c in codes:
                    val |= 1 << c
                return b"\x01\x00" + val.to_bytes(15, "little")

            time.sleep(0.3)  # modifier keys are common for all keyboards
            dev.send(kbd2, bits(0x1B), bits(0x1B, 0x1C), bits(0x1B, 0x1C, 0x1D), bits())
            check(output(len(expected)), expected, "Polish letters and the second keyboard")
            dev.send(kbd, bytes((0, 0, 1, 1, 1, 1, 1, 1)), bytes(8))

            # repeated key
            shell("modprobe -c /dev/usbkbd keymap=us,repeat_delay=300,repeat_ms=50")
            output = background("dd if=/dev/usbkbd bs=1 count=10")
            t = time.time()
            dev.send(kbd, key(0x1B)[0])
            check(output(10), b"xxxxxxxxxx", "repeated key")
            check(0.5 < time.time() - t < 1.5, True, "time of repeated key: %.2f s" % (time.time() - t))
            dev.send(kbd, bytes(8))

            # keyboard as input of terminal
            shell("modprobe -c /dev/usbkbd repeat_delay=0,mode=event")
            output = background("usbinput -k /dev/usbkbd 5")
            dev.send(kbd, key(4, 2)[0], bytes(8), key(0x39)[0])
            out = output(5 * 37).decode().split("\n")[:5]
            check(out, ["key E1 modifiers 02 locks 01 pressed", "key 04 modifiers 02 locks 01 pressed",
                        "key 04 modifiers 02 locks 01 released", "key E1 modifiers 00 locks 01 released",
                        "key 39 modifiers 00 locks 03 pressed"], "events")

            # usbinput sets own mode of the keyboard and restores it, Ctrl+C ends the program, cat shows data at once
            def interactive(cmd, reports, expected):
                start = len(sim.out)
                os.write(sim.fd, cmd.encode() + b"\r")
                sim.read(1, lambda: False)
                dev.send(kbd, *reports)
                if not sim.read(2, lambda: expected in sim.out[start:]):
                    raise UsbError("%s: %r" % (cmd, sim.out[start:]))
                return start

            dev.send(kbd, bytes(8))
            shell("modprobe -c /dev/usbkbd mode=text")
            for cmd, expected in (("usbinput -k /dev/usbkbd", "key 04 modifiers 00 locks 03 pressed"),
                                  ("usbinput -t /dev/usbkbd", "\nA")):
                start = interactive(cmd, key(4), expected)
                os.write(sim.fd, b"\x03")
                check(sim.wait_prompt(3, start), True, "Ctrl+C: " + cmd)
            start = interactive("cat /dev/usbkbd &", (), "$ ")
            dev.send(kbd, *key(5))
            check(sim.read(2, lambda: "B" in sim.out[start:]), True, "cat")

            # kill of the program that waits for data
            shell("usbinput -t /dev/usbkbd &")
            for name, sig in (("cat", "-9 "), ("usbinput", "")):
                shell("kill " + sig + re.search(r"^\s*(\d+)\b.* %s .*usbkbd" % name, shell("ps"), re.M).group(1))
                wait_for(lambda: " %s " % name in shell("ps"), False, "kill " + name)
            shell("modprobe -c /dev/usbkbd mode=event")
            # LEDs confirm that the keys are handled: events before the start of usbinput are not stored
            dev.send(kbd, *key(0x39))
            wait_for(lambda: kbd.leds, b"\x01", "Caps Lock off")
            dev.send(kbd, key(0x39)[0])
            wait_for(lambda: kbd.leds, b"\x03", "Caps Lock on")

            # disconnected keyboard: keys are released
            output = background("usbinput -k /dev/usbkbd 1")
            dev.stop()
            check(output(37), b"key 39 modifiers 00 locks 03 released\n", "event after disconnection")
            mark()
            dev.start()
            wait_log("USBH: keyboard, mouse")
            wait_for(lambda: (kbd.leds, kbd2.leds), (b"\x03", b"\x01\x03"), "LEDs after connection")
            dev.send(kbd, *key(0x39))

            # mouse: movement is summed until it is read
            output = background("usbinput -m /dev/usbmouse 4")
            dev.send(pointer, struct.pack("<BBhhbb", 2, 0, 300, -5, 0, 0))
            time.sleep(0.2)
            dev.send(pointer, struct.pack("<BBhhbb", 2, 1, 0, 0, 0, 0))
            time.sleep(0.2)
            dev.send(pointer, struct.pack("<BBhhbb", 2, 1, 0, 0, -1, 2), struct.pack("<BH", 3, 0xE9))
            time.sleep(0.2)
            dev.send(pointer, struct.pack("<BBhhbb", 2, 0x10, 1, 2, 0, 0))
            out = output(4 * 27).decode().split("\n")[:4]
            check(out, ["move 300 -5 wheel 0 0 buttons 00", "move 0 0 wheel 0 0 buttons 01",
                        "move 0 0 wheel -1 2 buttons 01", "move 1 2 wheel 0 0 buttons 10"], "events of mouse")
            check([kbd.boot, pointer.boot], [False, False], "protocol")
            check(dev.errors, [], "errors of the host")

            # keyboard and mouse without report descriptor: boot protocol
            kbd = usb.HidInterface(keys, 1, descriptor_available=False)
            pointer = usb.HidInterface(mouse, 2, descriptor_available=False)
            dev = connect_functions([kbd, pointer], log="USBH: keyboard, mouse")
            wait_for(lambda: (kbd.boot, pointer.boot), (True, True), "boot protocol")
            output = background("usbinput -m /dev/usbmouse 1")
            dev.send(pointer, struct.pack("<Bbb", 2, -3, 4))
            check(output(30), b"move -3 4 wheel 0 0 buttons 02\n", "boot mouse")
            shell("modprobe -c /dev/usbkbd mode=text")
            output = background("dd if=/dev/usbkbd bs=1 count=2")
            dev.send(kbd, *key(4), *key(5))
            check(output(2), b"ab", "boot keyboard")

            # more interfaces than in the configuration (4)
            dev = connect_functions([usb.HidInterface(keys, 1) for _ in range(5)], log="USBH: keyboard")
            wait_log("USBH: 5 HID interfaces, configured: 4 (__USBH_HID_INTERFACES__)")
            dev = connect_functions([usb.SerialPort("acm") for _ in range(3)], log="serial ports: 2")
            wait_log("USBH: 3 serial ports, configured: 2 (__USBH_SERIAL_PORTS__)")
            dev = connect_functions([kbd, pointer], log="USBH: keyboard, mouse")
            time.sleep(0.5)
            check("configured:" in sim.run("dmesg")[1], False, "warning")

            # terminal with USB keyboard
            shell("modprobe -i TTY 20 0 /dev/tty200 -c input_file=/dev/usbkbd,output_file=/dev/ttyUSB1", "initialized")
            output = background("head -n 1 /dev/tty200")
            dev.send(kbd, *key(0x0B), *key(0x0C), *key(0x2A), *key(0x08), *key(0x28))
            check(output(3), b"he\n", "line of terminal")
            shell("modprobe -r TTY 20 0", "released")
            dev.stop()

        def gamepad():
            # 13 buttons, D-pad, 4 axes of 8 bits (the second pair described as X and Y again)
            simple = bytes.fromhex(
                "05010905a101 15002501350045017501950d05091901290d8102 950381010501 2507463b0175049501651409398142"
                "6500950181 01 26ff0046ff00 0930093109300931 750895048102 c0")
            # reports with ID: 16-bit signed axes, 10-bit triggers, 8 buttons, 8 bits without description, report of sensors
            full = bytes.fromhex(
                "05010904a1018501a100 0930093109330934160180 26ff7f751095048102c0 150026ff037510950209320935 8102"
                "05091901290815002501750195088102 8102 8502050109307508950181 02c0")
            pad = usb.HidInterface(simple, packet=64)
            shell("modprobe -i USBH 0 19 /dev/usbpad0", "initialized")
            self.usbh_device.stop()

            def lines(output, count):
                end = time.time() + 5
                while output(0).count(b"\n") < count and time.time() < end:
                    time.sleep(0.05)
                return [" ".join(line.split()) for line in output(0).decode().split("\n")[:-1]]

            def report(buttons=0, hat=8, axes=(128, 128, 128, 128)):
                return struct.pack("<HB4B", buttons, hat | 0xF0, *axes)

            output = background("usbinput -g /dev/usbpad0 9")
            check(lines(output, 1), ["not connected"], "state without gamepad")
            dev = connect_functions([pad], log="USBH: gamepad")
            for data in (report(), report(1 << 12 | 1), report(1 << 12 | 1, 1), report(0, 6), report(0, 8, (0, 255, 64, 192)),
                         report(0, 8, (0, 255, 64, 192)), report()):
                dev.send(pad, data)
                time.sleep(0.2)
            dev.stop()
            zero = "axes 128 128 128 128 0 0 0 0 "
            check(lines(output, 9), ["not connected", "axes 0 0 0 0 0 0 0 0 hat - buttons", zero + "hat - buttons",
                                     zero + "hat - buttons 1 13", zero + "hat UR buttons 1 13", zero + "hat L buttons",
                                     "axes -32767 32767 -16320 16576 0 0 0 0 hat - buttons", zero + "hat - buttons",
                                     "not connected"], "states")

            pad = usb.HidInterface(full, packet=64)
            dev = connect_functions([pad], log="USBH: gamepad")
            output = background("usbinput -g /dev/usbpad0 2")
            dev.send(pad, bytes((2, 55)), struct.pack("<B4h2HBB", 1, 32767, -32767, 0, 100, 0, 1023, 0x81, 0))
            check(lines(output, 2), ["axes 0 0 0 0 0 0 0 0 hat - buttons",
                                     "axes 32767 -32767 -32767 0 100 32767 0 0 hat - buttons 1 8"], "states of the second gamepad")
            check(dev.errors, [], "errors of the host")

            # receiver for many consoles (Speedlink RAIT): modes Switch, PS3 and at the end Xbox 360
            for ids, wait in (((0x057E, 0x2009, 0x0200), 1), ((0x2F24, 0x0144, 0x0100), 0.06)):
                connect_functions([usb.HidInterface(simple, packet=64)], ids, "USBH: gamepad")
                time.sleep(wait)
            pad = usb.XboxPad()
            dev = connect_functions([pad], (0x2F24, 0x0143, 0x0110), "USBH: gamepad")

            def xbox(bits=0, triggers=(0, 0), sticks=(0, 0, 0, 0)):
                return struct.pack("<BBHBB4h6x", 0, 20, bits, *triggers, *sticks)

            output = background("usbinput -g /dev/usbpad0 5")
            for data in (bytes((1, 3, 6)), xbox(), xbox(0x1000, (255, 0)), xbox(0x8011, (0, 128), (32767, 32767, -32768, -32768)),
                         xbox(0x0408)):
                dev.send(pad, data)
                time.sleep(0.2)
            check(lines(output, 5), ["axes 0 0 0 0 0 0 0 0 hat - buttons",
                                     "axes 0 0 -32767 0 0 -32767 0 0 hat - buttons",
                                     "axes 0 0 32767 0 0 -32767 0 0 hat - buttons 1",
                                     "axes 32767 -32767 -32767 -32767 32767 128 0 0 hat U buttons 4 8",
                                     "axes 0 0 -32767 0 0 -32767 0 0 hat R buttons 9"], "states of Xbox 360 gamepad")
            check(pad.commands, [b"\x01\x03\x06"], "LED")
            check(dev.errors, [], "errors of the host")
            output = background("usbinput -g /dev/usbpad0 2")
            dev.stop()
            check(lines(output, 2)[1], "not connected", "state after disconnection")
            shell("modprobe -r USBH 0 19", "released")

        # pendrive with own serial number and data
        def pendrive(serial, **args):
            return usb.UsbipDevice([usb.Lun(bytearray(os.urandom(size)))], strings=("Kingston", "DataTraveler 3.0", serial),
                                   **args)

        # the device is connected to the port of hub
        def plug(hub, port, dev, log="disks: 1", location=None):
            mark()
            hub.plug(port, dev)
            log = wait_log(log)
            check(", hub port %s" % (location or port) in log, True, "location of device: " + log[-200:])
            return log

        def unplug(hub, port, location=None):
            mark()
            hub.unplug(port)
            wait_log("USBH: device disconnected, hub port %s" % (location or port))

        # disk n (/dev/usbdisk<n>) is the given pendrive, None: no medium
        def check_disks(*devices):
            for i, dev in enumerate(devices):
                if dev:
                    skip = random.randrange(size // 32768) * 32768  # bytes
                    check(dd_read(1, skip, "/dev/usbdisk%u" % i) == bytes(dev.luns[0].data[skip:skip + 32768]), True,
                          "data of disk %u" % i)
                else:
                    shell("dd if=/dev/usbdisk%u of=/dev/null bs=512 count=1" % i, "No medium found")

        def devices():
            return sorted(re.findall(r"^device: (.*?)\s*$", shell("usbhtest /dev/usbh", "limit: 6"), re.M))

        def connect_hub(ports=4):
            self.usbh_device.stop()
            mark()
            hub = self.usbh_device = usb.UsbipHub(ports)
            hub.start(self.usbh_port)
            wait_log("USBH: device detected")
            return hub

        # numbers of disks: order of connection, the first free number, identifier
        def hub():
            for i in (2, 3):
                shell("modprobe -i USBH 0 %u /dev/usbdisk%u" % (33 + i, i), "initialized")
            root = connect_hub()
            check(devices(), [], "devices of empty hub")
            a, b, c = pendrive("AAA"), pendrive("BBB", speed="full"), pendrive("CCC")
            plug(root, 3, a)
            plug(root, 1, b)
            check_disks(a, b, None, None)
            check(devices(), ["0951:1666 AAA port 3 disks 0001 serial 0000 pads 0",
                              "0951:1666 BBB port 1 disks 0002 serial 0000 pads 0"], "devices")
            check("BBB port 1" in shell("usbhtest -s /dev/usbdisk1"), True, "device of disk 1")
            check("not connected" in shell("usbhtest -s /dev/usbdisk2"), True, "device of disk 2")

            data = [os.urandom(100000), os.urandom(100000)]
            for i, dev in enumerate((a, b)):
                dd_write(data[i], disk="/dev/usbdisk%u" % i, bs=100000)
                check(bytes(dev.luns[0].data[:100000]) == data[i], True, "data written to disk %u" % i)

            unplug(root, 3)
            check_disks(None, b, None, None)
            plug(root, 2, c)
            plug(root, 4, a)
            check_disks(c, b, a, None)

            # identifier: connected disk is moved, other devices do not use it, the number does not depend on the port
            shell("modprobe -c /dev/usbdisk3 id=0951:1666:CCC")
            check_disks(None, b, a, c)
            check("id: 0951:1666:CCC" in shell("usbhtest -s /dev/usbdisk3"), True, "identifier")
            shell("modprobe -c /dev/usbdisk3 id=951:1666:XYZ")
            check_disks(c, b, a, None)
            for port in (4, 1, 2):
                unplug(root, port)
            for i, serial in ((0, "BBB"), (2, "AAA")):
                shell("modprobe -c /dev/usbdisk%u id=0951:1666:%s" % (i, serial))
            plug(root, 1, a)
            plug(root, 2, b)
            plug(root, 3, c)
            check_disks(b, c, a, None)
            unplug(root, 1)
            plug(root, 4, a)
            check_disks(b, c, a, None)

            # the disk in use is not moved
            sim.run("mkdir /mnt/usb2")
            shell("mkext -i /dev/usbdisk1", timeout=60)
            shell("mount /dev/usbdisk1 ext4fs /mnt/usb2")
            shell("modprobe -c /dev/usbdisk3 id=0951:1666:CCC")
            shell("cp /etc/passwd /mnt/usb2/file; sync")
            shell("cat /mnt/usb2/file", "root")
            shell("umount /mnt/usb2", timeout=60)
            check_disks(b, c, a, None)
            unplug(root, 3)
            plug(root, 3, c)
            check_disks(b, None, a, c)

            # incorrect identifiers, model without serial number, any device
            for text in ("0951", "0951:", "0951:16666:A", "x951:1666", "0951:1666-A", ":1666"):
                shell("modprobe -c /dev/usbdisk1 id=" + text, "nvalid argument")
            check("id: any" in shell("usbhtest -s /dev/usbdisk1"), True, "identifier after errors")
            for i in range(4):
                shell("modprobe -c /dev/usbdisk%u id=" % i)
            d = pendrive("")
            d.pid = 0x7777
            shell("modprobe -c /dev/usbdisk1 id=0951:7777")
            plug(root, 1, d, "serial number not available")
            check_disks(b, d, a, c)

            # more disks than numbers
            mark()
            unplug(root, 2)
            e = pendrive("EEE")
            shell("modprobe -c /dev/usbdisk0 id=1234:5678")
            plug(root, 2, e, "USBH: 1 disk(s) not used")
            shell("modprobe -c /dev/usbdisk0 id=")
            check_disks(e, d, a, c)
            shell("modprobe -c /dev/usbdisk1 id=")

            # the hub is disconnected with all devices
            mark()
            root.stop()
            wait_log("USBH: device disconnected")
            check_disks(None, None, None, None)
            check(devices(), [], "devices after disconnection of hub")
            mark()
            root.start()
            wait_log("hub port 4")
            time.sleep(1)
            check_disks(d, e, c, a)
            for dev in (root, a, b, c, d, e):
                check(dev.errors, [], "errors of the host")

        # error of one device: other ones are not disturbed or are used further after restart of the port
        def hub_errors():
            root = connect_hub()
            a, b, c = pendrive("AAA"), pendrive("BBB"), pendrive("CCC")
            for port, dev in ((4, a), (1, b), (2, c)):
                plug(root, port, dev)
            check_disks(a, b, c, None)
            shell("mkext -i /dev/usbdisk1", timeout=60)
            shell("mount /dev/usbdisk1 ext4fs /mnt/usb2")
            shell("cp /etc/passwd /mnt/usb2/file1; sync")

            # the port is restarted: order of enumeration is other than order of connection
            for command in (0x28, 0x2A):
                mark()
                connections = root.connections
                a.fault(command, "hang")
                if command == 0x28:
                    check_disks(a)
                else:
                    data = os.urandom(32768)
                    dd_write(data)
                    check(bytes(a.luns[0].data[:32768]) == data, True, "write after restart of the port")
                wait_log("restart of the port")
                check(root.connections, connections + 1, "restart of the port")
                shell("cp /etc/passwd /mnt/usb2/file%02x; sync" % command, timeout=60)
                shell("cat /mnt/usb2/file%02x" % command, "root")
                time.sleep(2)
                check_disks(a, None if command == 0 else b, c, None)

            # one of disks is removed when other one is read
            shell("dd if=/dev/usbdisk0 of=/dev/null bs=4096 count=2000 > /run/dd.log &")
            for i, kind in enumerate(("disconnect", "remove")):
                if i:
                    plug(root, 2, c)
                c.fault(0x28, kind)
                mark()
                shell("dd if=/dev/usbdisk2 of=/dev/null bs=4096 count=100", "No medium found", 60)
                wait_log("USBH: device disconnected, hub port 2")
                check("restart of the port" in sim.run("dmesg")[1], False, "restart of the port (%s)" % kind)
            for _ in range(60):
                if "bytes copied" in sim.run("cat /run/dd.log")[1]:
                    break
                time.sleep(0.5)
            check("8192000 bytes copied" in sim.run("cat /run/dd.log")[1], True, "read of other disk")
            check("restart of the port" in sim.run("dmesg")[1], False, "restart of the port")

            # mounted disk is replaced: the new one is not used until umount
            unplug(root, 1)
            data = bytes(c.luns[0].data)
            plug(root, 1, c)
            sim.run("cp /etc/passwd /mnt/usb2/file3; sync", 60)
            shell("umount /mnt/usb2", timeout=60)
            check(bytes(c.luns[0].data) == data, True, "data of other disk")
            check_disks(a, c, None, None)

            # device without response during configuration is disabled, other devices work, also connected after it
            bad = pendrive("BAD")
            bad.fault(None, "hang", 100)
            unplug(root, 1)
            mark()
            root.plug(1, bad)
            time.sleep(1)
            root.plug(3, b)
            check_disks(a)
            wait_log("USBH: device does not respond, disabled, hub port 1", 40)
            wait_log("serial number BBB")
            check_disks(a, b, None, None)
            check("restart of the port" in sim.run("dmesg")[1], False, "restart of the port")
            root.unplug(1)
            plug(root, 1, c)
            check_disks(a, b, c, None)

            # incorrect answers to the first requests of device descriptor (correct one without and after reset)
            for count in (1, 4):
                unplug(root, 1)
                c.bad_descriptors = count
                plug(root, 1, c)
                check(c.bad_answers, 0, "incorrect answers")
            c.bad_descriptors = 0
            check_disks(a, b, c, None)

            # device with long start after connection of supply, then device without response
            unplug(root, 1)
            c.start_time = 1.8
            plug(root, 1, c)
            check_disks(a, b, c, None)
            unplug(root, 1)
            c.start_time = 60
            mark()
            root.plug(1, c)
            wait_log("USBH: device not configured (no response or too many devices), hub port 1", 30)
            check_disks(a, b, None, None)
            root.unplug(1)
            c.start_time = 0
            plug(root, 1, c)
            check_disks(a, b, c, None)
            check("restart of the port" in sim.run("dmesg")[1], False, "restart of the port")
            for dev in (root, a, b, c):
                check(dev.errors, [], "errors of the host")

        # hub connected to hub, keyboard, mouse, serial adapters and gamepads connected at the same time
        def hub_devices():
            keys = bytes.fromhex("05010906a101050719e029e71500250175019508810295017508810195057501050819012905"
                                 "9102950175039101950675081500256505071900296581" "00c0")
            mouse = bytes.fromhex("05010902a1010901a1000509190129031500250195037501810295017505810105010930093109381581257f"
                                  "750895038106c0c0")

            def functions(name, *f, ids=(0x1209, 1, 0x100)):
                return usb.UsbipFunctions(list(f), vid=ids[0], pid=ids[1], release=ids[2], speed="full",
                                          strings=("dnx RTOS", name, name))

            root, second = connect_hub(4), usb.UsbipHub(4)
            kbd, kbd2, pointer = usb.HidInterface(keys, 1), usb.HidInterface(keys, 1), usb.HidInterface(mouse, 2)
            ports = usb.SerialPort("acm"), usb.SerialPort("ftdi")
            disk = pendrive("AAA")
            k, m, s1 = functions("K", kbd), functions("M", pointer, kbd2), functions("S1", ports[0])
            s2 = functions("S2", ports[1], ids=usb.SerialPort.IDS["ftdi"])
            root.plug(2, second)
            plug(root, 1, k, "USBH: keyboard")
            plug(second, 1, m, "USBH: keyboard, mouse", "2.1")
            plug(second, 4, s1, "serial ports: 1", "2.4")
            plug(root, 4, s2, "serial ports: 1")
            plug(second, 3, disk, location="2.3")
            check(devices(), ["%04X:%04X S2 port 4 disks 0000 serial 0002 pads 0" % usb.SerialPort.IDS["ftdi"][:2],
                              "0951:1666 AAA port 3 disks 0001 serial 0000 pads 0",
                              "1209:0001 K port 1 disks 0000 serial 0000 keyboard pads 0",
                              "1209:0001 M port 1 disks 0000 serial 0000 keyboard mouse pads 0",
                              "1209:0001 S1 port 4 disks 0000 serial 0001 pads 0"], "devices")
            for node, name in (("ttyUSB1", "S2"), ("usbkbd", "K"), ("usbmouse", "M")):
                check(" %s port" % name in shell("usbhtest -s /dev/" + node), True, "device of " + node)

            # all at the same time
            shell("modprobe -c /dev/usbkbd mode=text,repeat_delay=0")
            shell("dd if=/dev/usbdisk0 of=/dev/null bs=4096 count=2000 > /run/dd.log &")
            for i in range(2):
                shell("lua /host/sim-env/usbh.lua serial /dev/ttyUSB%u 20" % i, "USBH serial: OK", 60)
            output = background("dd if=/dev/usbkbd bs=1 count=4")
            for dev, itf, code in ((k, kbd, 4), (m, kbd2, 5), (k, kbd, 6), (m, kbd2, 7)):
                dev.send(itf, bytes((0, 0, code, 0, 0, 0, 0, 0)), bytes(8))
                time.sleep(0.2)
            check(output(4), b"abcd", "characters of two keyboards")
            output = background("usbinput -m /dev/usbmouse 1")
            m.send(pointer, struct.pack("<Bbbb", 1, 5, -6, 0))
            check(output(20), b"move 5 -6 wheel 0 0 buttons 01\n", "mouse")
            check_disks(disk)

            # Caps Lock: LEDs of both keyboards
            k.send(kbd, bytes((0, 0, 0x39, 0, 0, 0, 0, 0)), bytes(8))
            leds = kbd.leds
            wait_for(lambda: kbd2.leds == kbd.leds, True, "LEDs %r" % leds)
            k.send(kbd, bytes((0, 0, 0x39, 0, 0, 0, 0, 0)), bytes(8))

            # one serial adapter is disconnected, the other one works, the same number after connection
            baud, ports[0].settings = ports[0].settings["baud"], {}
            unplug(second, 4, "2.4")
            shell("lua /host/sim-env/usbh.lua serial /dev/ttyUSB1 5", "USBH serial: OK", 60)
            check("not connected" in shell("usbhtest -s /dev/ttyUSB0"), True, "disconnected adapter")
            plug(second, 4, s1, "serial ports: 1", "2.4")
            wait_for(lambda: ports[0].settings.get("baud"), baud, "restored settings")
            shell("lua /host/sim-env/usbh.lua serial /dev/ttyUSB0 5", "USBH serial: OK", 60)

            # the second hub is disconnected with its devices
            mark()
            root.unplug(2)
            wait_log("USBH: device disconnected, hub port 2.4")
            check([d.split()[1] for d in devices()], ["S2", "K"], "devices of the first hub")
            root.plug(2, second)
            wait_log("AAA")
            check_disks(disk)
            for dev in (root, second, k, m, s1, s2, disk):
                check(dev.errors, [], "errors of the host")

            # two gamepads with Xbox 360 protocol
            for i in (0, 1):
                shell("modprobe -i USBH 0 %u /dev/usbhubpad%u" % (19 + i, i), "initialized")
            root = connect_hub(2)
            pads = usb.XboxPad(), usb.XboxPad()
            devs = [functions("P%u" % i, p, ids=(0x045E, 0x028E, 0x0114)) for i, p in enumerate(pads)]
            for i in (0, 1):
                plug(root, i + 1, devs[i], "USBH: gamepad")
            for i in (1, 0):
                output = background("usbinput -g /dev/usbhubpad%u 2" % i)
                devs[i].send(pads[i], struct.pack("<BBHBB4h6x", 0, 20, 0x1000 << i, 0, 0, 0, 0, 0, 0))
                check(re.search(r"buttons %u\s*$" % (i + 1), output(60).decode()) is not None, True, "gamepad %u" % i)
            check("P1 port 2" in shell("usbhtest -s /dev/usbhubpad1"), True, "device of gamepad")
            root.stop()
            for i in (0, 1):
                shell("modprobe -r USBH 0 %u" % (19 + i), "released")
                shell("rm /dev/usbhubpad%u" % i)

        # USB host and USB device of the same simulator, connected by proxy
        def usbd_disk():
            mark()
            shell("modprobe -i HOSTDISK %u 0 /dev/loopdisk" % MSC_DISK, "initialized")
            shell('modprobe -i USBD 0 0 -c "port=hs,msc=1,product=Loop"', "initialized")
            shell("modprobe -i USBD 0 33 -c file=/dev/loopdisk", "initialized")
            proxy = TcpProxy(self.usbh_port, self.usbip_port)
            try:
                wait_log("USBH: dnx RTOS Loop (1209:0001), high speed")
                wait_log("disks: 1")
                data = os.urandom(1024 * 1024)
                dd_write(data)
                check(dd_read(32) == data, True, "data")
                with open(self.args.msc_disk, "rb") as f:
                    check(f.read(len(data)) == data, True, "data in disk file")
            finally:
                proxy.stop()
            for cmd in ("USBD 0 33", "USBD 0 0", "HOSTDISK %u 0" % MSC_DISK):
                shell("modprobe -r " + cmd, "released")

        # serial port, mouse and keyboard of USBD driver
        def usbd_serial_hid():
            mark()
            shell('modprobe -i USBD 0 0 -c "port=hs,cdc=1,hid0=mouse,hid1=keyboard,product=Loop"', "initialized")
            for minor, node in ((1, "ttyACM0"), (17, "usbhid0"), (18, "usbhid1")):
                shell("modprobe -i USBD 0 %u /dev/loop_%s" % (minor, node), "initialized")
            proxy = TcpProxy(self.usbh_port, self.usbip_port)
            try:
                wait_log("USBH: dnx RTOS Loop (1209:0001), high speed")
                wait_log("USBH: serial ports: 1, keyboard, mouse")

                data = bytes(random.choices(b"0123456789abcdef", k=200000))
                for src, dst in (("ttyUSB0", "loop_ttyACM0"), ("loop_ttyACM0", "ttyUSB0")):
                    with open(os.path.join(hostfs, "usbh.bin"), "wb") as f:
                        f.write(data)
                    output = background("dd if=/dev/%s bs=1000 count=200" % dst)
                    shell("dd if=/host/usbh.bin of=/dev/%s bs=1000 count=200" % src, "200000 bytes copied", 60)
                    check(output(len(data), 30) == data, True, "data from %s" % src)

                output = background("dd if=/dev/usbkbd bs=1 count=6")
                shell("usbdevkbd -s 'dnX 1!' /dev/loop_usbhid1")
                check(output(6), b"dnX 1!", "characters")
            finally:
                proxy.stop()
            for cmd in ("USBD 0 18", "USBD 0 17", "USBD 0 1", "USBD 0 0", "USBH 0 36", "USBH 0 35", "USBH 0 34", "USBH 0 33", "USBH 0 18",
                        "USBH 0 17", "USBH 0 2", "USBH 0 1", "USBH 0 0"):
                shell("modprobe -r " + cmd, "released")
            for node in ("loop_ttyACM0", "loop_usbhid0", "loop_usbhid1"):
                shell("rm /dev/" + node)

        name = names[0]
        try:
            for name, step in zip(names, (enumeration, read_write, ext2, errors, disconnection, partitions, card_reader,
                                          serial_adapters, keyboard_and_mouse, gamepad, hub, hub_errors, hub_devices,
                                          usbd_disk, usbd_serial_hid)):
                t = time.time()
                info = step()
                self.result(name, PASS, "(%.1f s)%s" % (time.time() - t, ", " + info if info else ""))
        except (UsbError, OSError) as e:
            self.result(name, FAIL, str(e))
            self.recover(sim, name)
        finally:
            if self.usbh_device:
                self.usbh_device.stop()

    # USB device (USBD driver): the test is the USB host connected by USB/IP protocol (usbip_host.py)
    def usbd_test(self, sim):
        names = ("usbd: enumeration", "usbd: serial port", "usbd: hid", "usbd: reconnection", "usbd: keyboard",
                 "usbd: mass storage")
        if not any(self.selected(n) for n in names):
            return

        import usbip_host
        UsbError = usbip_host.UsbError

        host = usbip_host.UsbipHost(self.usbip_port)
        shutil.copy(os.path.join(self.args.root, "sim-env", "tests", "usbd.lua"), self.args.hostfs_dir)

        def shell(cmd, expected=""):
            ok, out = sim.run(cmd, DEFAULT_TIMEOUT)
            if not ok or expected not in out or "rror" in out:
                raise UsbError("%s: %r" % (cmd, out[-120:]))

        # command executed at the same time as transfers of the host
        def start(cmd):
            pos = len(sim.out)
            os.write(sim.fd, cmd.encode() + b"\r")
            sim.read(1.0)
            return pos

        def finish(pos, expected, timeout=DEFAULT_TIMEOUT):
            if not sim.wait_prompt(timeout, pos):
                raise UsbError("program not finished")
            if expected not in sim.out[pos:]:
                raise UsbError("output %r" % sim.out[pos:][-120:])

        def check(value, expected, what):
            if value != expected:
                raise UsbError("%s: %r, expected %r" % (what, value, expected))

        def configure(config):
            sim.run('modprobe -c /dev/usbd "%s"' % config)

        def init():
            shell('modprobe -i USBD 0 0 /dev/usbd -c "port=hs,cdc=2,hid0=mouse,hid1=raw,product=Test device,'
                  'serial=SIM-1,power_ma=200"', "initialized")
            for minor, node in ((1, "ttyACM0"), (2, "ttyACM1"), (17, "usbhid0"), (18, "usbhid1")):
                shell("modprobe -i USBD 0 %u /dev/%s" % (minor, node), "initialized")

        def enumeration():
            check(host.devices(), [("1-1", "high", 0x1209, 0x0001, [2, 10, 2, 10, 3, 3])], "list of devices")
            check(host.attach()["speed"], "high", "speed")
            dev = host.descriptor(1, length=18)
            check(dev, bytes.fromhex("12010002ef0201400912010000010102 0301".replace(" ", "")), "device descriptor")
            check([host.string(i) for i in (1, 2, 3)], ["dnx RTOS", "Test device", "SIM-1"], "strings")

            for dtype, bulk in ((2, 512), (7, 64)):
                size = int.from_bytes(host.descriptor(dtype, length=9)[2:4], "little")
                cfg = host.descriptor(dtype, length=size)
                check(len(cfg), size, "length of configuration descriptor")
                check((cfg[1], cfg[4], cfg[8]), (dtype, 6, 100), "configuration descriptor")
                eps = [(d[2], d[3], int.from_bytes(d[4:6], "little"))
                       for t, d in usbip_host.split_descriptors(cfg) if t == 5]
                check(eps, [(0x81, 3, 8), (0x02, 2, bulk), (0x82, 2, bulk), (0x83, 3, 8), (0x04, 2, bulk),
                            (0x84, 2, bulk), (0x85, 3, 64), (0x06, 3, 64), (0x86, 3, 64)], "endpoints")

            check(len(host.descriptor(6, length=10)), 10, "device qualifier")

            # string that does not exist: STALL, next request is correct
            try:
                host.string(77)
                raise UsbError("not existing string is available")
            except UsbError as e:
                if e.status != usbip_host.EPIPE:
                    raise
            check(host.string(3), "SIM-1", "string after STALL")
            host.set_configuration()
            check(host.control(0x80, 8, length=1), b"\x01", "configuration")

        # port is closed by the host: written data is lost, the program does not wait
        def serial():
            data = os.urandom(1000)
            shell("cat /etc/passwd > /dev/ttyACM0")

            line = (115200).to_bytes(4, "little") + bytes((0, 0, 8))
            for itf in (0, 2):
                host.control(0x21, 0x20, 0, itf, data=line)
                check(host.control(0xA1, 0x21, 0, itf, 7), line, "line coding")
                host.control(0x21, 0x22, 1, itf)  # DTR

            # data written before the port was opened (last ones are kept in the buffer)
            try:
                while True:
                    host.read(2, 4096, 0.5)
            except UsbError:
                pass

            # two directions at the same time, on port 1
            total = 200 * 1024
            pos = start("lua /host/usbd.lua echo /dev/ttyACM1 %u" % total)
            sent = received = b""
            outs = []
            while len(received) < total:
                if len(sent) < total and (len(sent) - len(received)) < 16384:
                    part = os.urandom(min(3000, total - len(sent)))
                    sent += part
                    outs.append((host.submit(4, False, len(part), part), len(part)))
                received += host.read(4, 4096)
            for seq, size in outs:
                check(host.wait(seq), (0, size), "bulk OUT")
            check(received == sent, True, "echo of data")
            finish(pos, "USBD echo: %u bytes" % total)

            # blocks equal to packet size: the last packet is sent without waiting for more data
            sizes = (1, 511, 512, 513, 1024, 4096)
            pos = start("lua /host/usbd.lua send /dev/ttyACM0 " + " ".join(map(str, sizes)))
            received = b""
            while len(received) < sum(sizes):
                received += host.read(2, 16384)
            check(received, b"".join(bytes((67 + i,)) * n for i, n in enumerate(sizes)), "blocks")
            finish(pos, "USBD send: %u bytes" % sum(sizes))

            # flow control: the program does not read, then data is not lost
            seq = [host.submit(2, False, len(data), data) for _ in range(5)]
            try:
                host.wait(seq[-1], 0.5)
                raise UsbError("device accepts data that is not read")
            except socket.timeout:
                pass
            pos = start("lua /host/usbd.lua echo /dev/ttyACM0 5000")
            received = b""
            while len(received) < 5000:
                received += host.read(2, 4096)
            check(received == data * 5, True, "data after flow control")
            for s in seq:
                check(host.wait(s), (0, len(data)), "bulk OUT")
            finish(pos, "USBD echo: 5000 bytes")

        def hid():
            desc = host.control(0x81, 6, 0x2200, 4, 255)
            check((desc[:4], desc[-1:]), (bytes.fromhex("05010902"), b"\xc0"), "report descriptor of mouse")
            seq = host.submit(5, True, 64)
            pos = start("usbdevmouse /dev/usbhid0")
            os.write(sim.fd, b"6\r")
            check(host.wait(seq), (0, bytes((0, 10, 0, 0, 0))), "movement")
            os.write(sim.fd, b"7\r")
            check([host.read(5, 64) for _ in range(2)], [b"\x01" + bytes(4), bytes(5)], "button")
            os.write(sim.fd, b"q\r")
            finish(pos, "")

            pos = start("lua /host/usbd.lua report /dev/usbhid1 3")
            for _ in range(3):
                report = os.urandom(64)
                host.write(6, report)
                check(host.read(6, 64), report[::-1], "report")
            finish(pos, "USBD report: 192 bytes")

        def reconnection():
            # cable disconnected when the host does not read: waiting program is finished
            pos = start("lua /host/usbd.lua send /dev/ttyACM0 50000")
            if sim._prompt_ready(pos):
                raise UsbError("program does not wait for the host")
            host.close()
            finish(pos, "USBD send: 50000 bytes")

            # new configuration, device files are the same
            configure("cdc=1,vid=0x1234,pid=0x5678")
            info = host.attach()
            check((info["vid"], info["pid"], info["speed"]), (0x1234, 0x5678, "full"), "new configuration")
            size = int.from_bytes(host.descriptor(2, length=9)[2:4], "little")
            check(size, 75, "size of configuration")
            host.set_configuration()
            host.control(0x21, 0x22, 1, 0)
            pos = start("lua /host/usbd.lua echo /dev/ttyACM0 100")
            host.write(2, b"x" * 100)
            received = b""
            while len(received) < 100:
                received += host.read(2, 512)
            check(received, b"x" * 100, "echo")
            finish(pos, "USBD echo: 100 bytes")

            # functions not enabled in the kernel configuration are skipped, other functions work
            host.close()
            configure("cdc=3,hid0=mouse,msc=5")
            host.attach()
            size = int.from_bytes(host.descriptor(2, length=9)[2:4], "little")
            classes = [d[5] for t, d in usbip_host.split_descriptors(host.descriptor(2, length=size)) if t == 4]
            check(classes, [2, 10, 2, 10, 3, 8], "interfaces of limited configuration")
            ok, out = sim.run("dmesg", DEFAULT_TIMEOUT)
            for text in ("USBD: cdc=3 requested, 2 serial ports", "USBD: msc=5 requested, 2 disks"):
                check(ok and text in out, True, "warning " + text)

            # port HS limited to full speed: no descriptors of high speed device
            host.close()
            configure("port=hs,speed=full,cdc=1")
            check(host.attach()["speed"], "full", "limited speed")
            size = int.from_bytes(host.descriptor(2, length=9)[2:4], "little")
            eps = [d[4] for t, d in usbip_host.split_descriptors(host.descriptor(2, length=size)) if t == 5]
            check(eps, [8, 64, 64], "packet sizes at full speed")
            try:
                host.descriptor(6, length=10)
                raise UsbError("device qualifier at limited speed")
            except UsbError as e:
                if e.status != usbip_host.EPIPE:
                    raise
            host.set_configuration()
            host.control(0x21, 0x22, 1, 0)

            # terminal of the system on the serial port
            shell("modprobe -i TTY 9 0 /dev/tty90 -c input_file=/dev/ttyACM0,output_file=/dev/ttyACM0", "initialized")
            shell("echo terminal > /dev/tty90")
            received = b""
            while b"terminal" not in received:
                received += host.read(2, 512)
            shell("modprobe -r TTY 9 0", "released")

            # release in use of the host, correct order of functions
            _, out = sim.run("modprobe -r USBD 0 0")
            if "released" in out:
                raise UsbError("device 0 released before functions")
            for minor in (1, 2, 17, 18, 0):
                shell("modprobe -r USBD 0 %u" % minor, "released")
            try:
                host.descriptor(1)
                raise UsbError("device exists after release")
            except (UsbError, OSError) as e:
                if "exists" in str(e):
                    raise
            host.close()

        # keyboard: text typed by usbdevkbd (Caps Lock of the host is corrected), keys of the terminal
        def keyboard():
            us = {0x2C: " ", 0x28: "\n", 0x2B: "\t"}
            for i in range(26):
                us[0x04 + i] = chr(ord("a") + i)
            for i, c in enumerate("1234567890"):
                us[0x1E + i] = c
            for k, c in zip(range(0x2D, 0x39), "-=[]\\#;'`,./"):
                us[k] = c
            shifted = dict(zip("1234567890-=[]\\;'`,./", '!@#$%^&*()_+{}|:"~<>?'))

            # text of the host from reports (pressed keys), caps: Caps Lock of the host
            def decode(reports, caps):
                text = ""
                for r in reports[::2]:
                    c = us[r[2]]
                    shift = bool(r[0] & 0x22)
                    if c.isalpha():
                        c = c.upper() if shift != caps else c
                    elif shift:
                        c = shifted[c]
                    text += c
                return text

            shell('modprobe -i USBD 0 0 -c "port=hs,hid0=keyboard,product=Keyboard"', "initialized")
            shell("modprobe -i USBD 0 17", "initialized")  # node /dev/usbhid0 exists
            host.attach()
            itf = [d for t, d in usbip_host.split_descriptors(host.descriptor(2, length=64)) if t == 4][0]
            check((itf[5], itf[6], itf[7]), (3, 1, 1), "boot keyboard")
            host.set_configuration()
            check(host.control(0x81, 6, 0x2200, 0, 255)[:4], bytes.fromhex("05010906"), "report descriptor")

            for caps in (False, True):
                host.control(0x21, 0x09, 0x0200, 0, data=bytes((0x02 if caps else 0,)))  # LEDs
                text = "Hello, dnx RTOS! [x=1; y=\"$~\"]"
                pos = start("usbdevkbd -s '%s'" % text)
                reports = [host.read(1, 8) for _ in range(2 * len(text))]
                finish(pos, "")
                check(reports[1::2], [bytes(8)] * len(text), "released keys")
                check(decode(reports, caps), text, "typed text (Caps Lock %s)" % caps)
            check(reports[:2], [bytes((0, 0, 0x0B)) + bytes(5), bytes(8)], "letter H with Caps Lock")

            # keys of the terminal: letter, Up, Ctrl+C, Alt+F; LED shown
            pos = start("usbdevkbd")
            for key, report in ((b"z", (0x02, 0x1D)), (b"\x1b[A", (0, 0x52)), (b"\x03", (0x01, 0x06)),
                                (b"\x1bf", (0x04 | 0x02, 0x09))):
                os.write(sim.fd, key)
                check([host.read(1, 8) for _ in range(2)], [bytes((report[0], 0, report[1])) + bytes(5), bytes(8)],
                      "key %r" % key)
            host.control(0x21, 0x09, 0x0200, 0, data=b"\x01")
            sim.read(0.5)
            os.write(sim.fd, b"\x18")
            finish(pos, "LEDs: Num Lock")
            if "LEDs: Caps Lock" not in sim.out[pos:]:
                raise UsbError("LEDs not shown: %r" % sim.out[pos:][-120:])

            for minor in (17, 0):
                shell("modprobe -r USBD 0 %u" % minor, "released")
            host.close()

        # disks: disk 0 read and written by the host, disk 1 without medium, then the same file read-only
        def mass_storage():
            shell("modprobe -i HOSTDISK %u 0 /dev/mscdisk" % MSC_DISK, "initialized")
            # node /dev/usbd exists (created by the first initialization)
            shell('modprobe -i USBD 0 0 -c "port=hs,msc=2,product=Disk test"', "initialized")
            shell("modprobe -i USBD 0 33 /dev/usbmsc0 -c file=/dev/mscdisk", "initialized")
            shell("modprobe -i USBD 0 34 /dev/usbmsc1", "initialized")

            host.attach()
            size = int.from_bytes(host.descriptor(2, length=9)[2:4], "little")
            descs = usbip_host.split_descriptors(host.descriptor(2, length=size))
            itf = [d for t, d in descs if t == 4][0]
            check((itf[5], itf[6], itf[7]), (8, 6, 0x50), "interface of mass storage")
            eps = [(d[2], d[3], int.from_bytes(d[4:6], "little")) for t, d in descs if t == 5]
            check(eps, [(0x01, 2, 512), (0x81, 2, 512)], "endpoints")
            host.set_configuration()

            msc = usbip_host.MscHost(host, 1, 1)
            check(msc.max_lun(), 1, "max LUN")
            inq = msc.inquiry(0)
            check((inq[1] & 0x80, inq[8:16], inq[16:32]), (0x80, b"dnx RTOS", b"Disk test".ljust(16)), "inquiry")

            # new medium is reported once
            check(msc.test_unit_ready(0), False, "unit attention")
            check(msc.sense(0), (6, 0x28, 0), "sense of medium change")
            check(msc.test_unit_ready(0), True, "disk ready")
            blocks = MSC_DISK_SIZE // SECTOR_SIZE
            check(msc.capacity(0), (blocks, SECTOR_SIZE), "capacity")
            check(msc.test_unit_ready(1), False, "disk without medium")
            check(msc.sense(1), (2, 0x3A, 0), "sense of disk without medium")
            check(msc.capacity(1), None, "capacity without medium")
            msc.sense(1)  # sense of the last error (the host reads it after each error)

            # write and read (blocks of 64 KiB)
            data = os.urandom(1024 * 1024)
            lba, chunk = 100, 128
            t = time.time()
            for i in range(0, len(data), chunk * SECTOR_SIZE):
                check(msc.write10(0, lba + i // SECTOR_SIZE, data[i:i + chunk * SECTOR_SIZE]), 0, "write")
            wr_time = time.time() - t
            t = time.time()
            received = b"".join(msc.read10(0, lba + n, chunk)[1] for n in range(0, len(data) // SECTOR_SIZE, chunk))
            rd_time = time.time() - t
            check(received == data, True, "read data")
            check(msc.command(0, bytes((0x35,)) + bytes(9))[0], 0, "synchronize cache")

            # errors: blocks out of disk, unknown command; the disk is still ready
            check(msc.read10(0, blocks - 2, 4)[0], 1, "read out of disk")
            check(msc.sense(0)[0] != 0, True, "sense of read out of disk")
            check(msc.command(0, bytes((0xF0,)) + bytes(5))[0], 1, "unknown command")
            check(msc.sense(0), (5, 0x20, 0), "sense of unknown command")
            check(msc.test_unit_ready(0), True, "disk ready after errors")

            # the same file read-only on disk 1
            shell("modprobe -c /dev/usbmsc1 file=/dev/mscdisk,ro=1", "configured")
            check(msc.test_unit_ready(1), False, "unit attention of disk 1")
            check(msc.test_unit_ready(1), True, "disk 1 ready")
            check(msc.read10(1, lba, 256)[1], data[:256 * SECTOR_SIZE], "read of disk 1")
            check(msc.command(1, bytes((0x1A, 0, 0x3F, 0, 4, 0)), 4)[1][2] & 0x80, 0x80, "write protection")
            check(msc.write10(1, lba, bytes(SECTOR_SIZE)), 1, "write of read-only disk")
            check(msc.sense(1), (7, 0x27, 0), "sense of read-only disk")
            check(msc.read10(1, lba, 1)[1], data[:SECTOR_SIZE], "data of read-only disk")

            # eject by the host closes the file (data is in the host file)
            check(msc.eject(0), 0, "eject")
            check(msc.test_unit_ready(0), False, "ejected disk")
            check(msc.sense(0), (2, 0x3A, 0), "sense of ejected disk")
            with open(self.args.msc_disk, "rb") as f:
                f.seek(lba * SECTOR_SIZE)
                check(f.read(len(data)) == data, True, "data in disk file")

            # attach again, detach by empty file
            shell("modprobe -c /dev/usbmsc0 file=/dev/mscdisk", "configured")
            check([msc.test_unit_ready(0) for _ in range(2)], [False, True], "disk attached again")
            shell("modprobe -c /dev/usbmsc1 file=", "configured")
            check(msc.test_unit_ready(1), False, "detached disk")
            check(msc.sense(1), (2, 0x3A, 0), "sense of detached disk")

            _, out = sim.run("modprobe -r USBD 0 0")
            if "released" in out:
                raise UsbError("device 0 released before disks")
            for cmd in ("USBD 0 34", "USBD 0 33", "USBD 0 0", "HOSTDISK %u 0" % MSC_DISK):
                shell("modprobe -r " + cmd, "released")
            host.close()
            return "write %.1f MiB/s, read %.1f MiB/s" % (1 / wr_time, 1 / rd_time)

        name = names[0]
        try:
            init()
            for name, step in zip(names, (enumeration, serial, hid, reconnection, keyboard, mass_storage)):
                t = time.time()
                info = step()
                self.result(name, PASS, "(%.1f s)%s" % (time.time() - t, ", " + info if info else ""))
        except (UsbError, OSError) as e:
            self.result(name, FAIL, str(e))
            host.close()
            self.recover(sim, name)

    # board panel: the test connects to the panel socket like tools/simpanel.py, signals of board
    # boards/test.lua: P_OUT shows PA18, P_IN drives PA19, P_CTL sets P_VAL = 2 * P_CTL; LCD of LTDC
    # driver (frame sent to the panel) and touch of LCD read from FT5336 model by I2C driver; LCD "tft"
    # of ST7789 model (SPI:3) and its touch (P_TOUCH)
    def panel_test(self, sim):
        name = "board: panel"
        if not self.selected(name):
            return

        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            s.settimeout(5)
            s.connect(self.args.panel_socket)
        except OSError as e:
            self.result(name, FAIL, "cannot connect to panel socket: %s" % e)
            return

        state, signals, lcds = {}, [], {}
        lock = threading.Lock()

        # messages are read all the time (the simulator closes connection of panel that does not read)
        def reader():
            buf = bytearray()
            s.settimeout(None)
            while True:
                try:
                    data = s.recv(262144)
                except OSError:
                    return
                if not data:
                    return
                buf += data
                while b"\n" in buf:
                    end = buf.index(b"\n")
                    msg = json.loads(bytes(buf[:end]))
                    del buf[:end + 1]
                    with lock:
                        if msg.get("t") == "lcd":
                            lcd_update(msg)
                        else:
                            if msg.get("t") == "init":
                                signals[:] = [x["id"] for x in msg.get("signals", [])]
                                state.clear()
                            state.update(msg.get("state", {}))

        def wait(cond, timeout=3):
            end = time.time() + timeout
            while time.time() < end:
                with lock:
                    if cond():
                        return True
                time.sleep(0.02)
            with lock:
                return cond()

        threading.Thread(target=reader, daemon=True).start()

        # whole LCD frames (id -> {geometry, frame}) assembled from changed lines
        def lcd_update(msg):
            lcd_id = msg.get("id")
            if not msg.get("w"):
                lcds.pop(lcd_id, None)
                return
            lcd = lcds.setdefault(lcd_id, {})
            line = msg["w"] * 2 if msg.get("fmt") == "rgb565" else 0
            if lcd.get("geometry") != (msg["w"], msg["h"], msg.get("fmt")):
                lcd["geometry"] = (msg["w"], msg["h"], msg.get("fmt"))
                lcd["frame"] = bytearray(line * msg["h"])
            data = base64.b64decode(msg.get("data", ""))
            lcd["frame"][msg["y"] * line:msg["y"] * line + len(data)] = data

        def lcd_pixel(x, y, lcd_id="ltdc"):
            lcd = lcds.get(lcd_id, {})
            frame = lcd.get("frame")
            w = lcd["geometry"][0] if frame else 0
            return frame[(y * w + x) * 2] | (frame[(y * w + x) * 2 + 1] << 8) if frame else None

        def lcd_geometry(lcd_id="ltdc"):
            return lcds.get(lcd_id, {}).get("geometry")

        def touch_state():
            ok, out = sim.run("lua lcd.lua touch")
            m = re.search(r"TOUCH n=(\d+) x=(\d+) y=(\d+) ev=(\d) int=(\d) id=0x51", out)
            return tuple(int(v) for v in m.groups()) if (ok and m) else None

        def dnx(level):
            ok, out = sim.run("lua panel.lua %s" % level)
            m = re.search(r"PA19=(\d)", out)
            return m.group(1) if (ok and m) else None

        errors = []
        try:
            if not wait(lambda: {"P_OUT", "P_IN", "P_VAL", "P_CTL"} <= set(signals)):
                errors.append("init message without signals of test board")
            else:
                sim.run("cd /host/sim-env")

                if dnx(1) != "0" or not wait(lambda: state.get("P_OUT") is True):
                    errors.append("P_OUT does not show PA18 = 1")

                s.sendall(b"set P_IN b1\n")
                if not wait(lambda: state.get("P_IN") is True) or dnx(0) != "1":
                    errors.append("P_IN does not drive PA19")
                if not wait(lambda: state.get("P_OUT") is False):
                    errors.append("P_OUT does not show PA18 = 0")

                s.sendall(b"set P_CTL n21\n")
                if not wait(lambda: state.get("P_VAL") == 42):
                    errors.append("P_CTL handler not called (P_VAL = %r)" % state.get("P_VAL"))

                s.sendall(b"set P_IN b0\n")
                if not wait(lambda: state.get("P_IN") is False) or dnx("") != "0":
                    errors.append("P_IN does not release PA19")

                # controls of UDP sensor (udp_sensor.panel()): value from the panel is sent
                # after change, "send now" button, number of datagrams and the last datagram
                if not {"P_ETH", "P_ETH_EN", "P_ETH_SEND", "P_ETH_TX", "P_ETH_TEXT"} <= set(signals):
                    errors.append("signals of udp_sensor.panel() missing")
                else:
                    with lock:
                        tx0 = state.get("P_ETH_TX") or 0
                    s.sendall(b"set P_ETH n30.5\n")
                    if not wait(lambda: state.get("P_ETH_TX") == tx0 + 1
                                and state.get("P_ETH_TEXT") == "S52 30.50 #%d" % (tx0 + 1)):
                        errors.append("P_ETH: datagram not sent (TX %r, text %r)"
                                      % (state.get("P_ETH_TX"), state.get("P_ETH_TEXT")))
                    s.sendall(b"set P_ETH_SEND b1\n")
                    s.sendall(b"set P_ETH_SEND b0\n")
                    if not wait(lambda: state.get("P_ETH_TX") == tx0 + 2):
                        errors.append("P_ETH_SEND: datagram not sent (TX %r)" % state.get("P_ETH_TX"))
                    s.sendall(b"set P_ETH_EN b0\n")
                    s.sendall(b"set P_ETH_SEND b1\n")
                    s.sendall(b"set P_ETH_SEND b0\n")
                    time.sleep(0.5)
                    if state.get("P_ETH_TX") != tx0 + 2:
                        errors.append("P_ETH_EN: disabled sensor sends datagrams")
                    s.sendall(b"set P_ETH_EN b1\n")

                # LCD (LTDC driver): line 10 is red, touch is read from FT5336 by I2C driver
                ok, out = sim.run("lua lcd.lua init")
                if "LCD=261120" not in out:
                    errors.append("LTDC device not created")
                elif not wait(lambda: lcd_pixel(5, 10) == 0xF800 and lcd_pixel(5, 11) == 0, 5):
                    errors.append("LCD frame not received (geometry %r)" % (lcd_geometry(),))
                elif lcd_geometry() != (480, 272, "rgb565"):
                    errors.append("LCD geometry %r" % (lcd_geometry(),))
                else:
                    s.sendall(b"touch 123 45 1 ltdc\n")
                    time.sleep(0.1)
                    st = touch_state()
                    if not st or st[:3] != (1, 123, 45) or st[4] != 0:
                        errors.append("touch not reported by FT5336: %r" % (st,))
                    s.sendall(b"touch 123 45 0 ltdc\n")
                    time.sleep(0.1)
                    st = touch_state()
                    if not st or st[0] != 0 or st[3] != 1 or st[4] != 1:
                        errors.append("release not reported by FT5336: %r" % (st,))

                # framebuffer memory is needed by next tests
                ok, out = sim.run("lua lcd.lua release")
                if "RELEASED" not in out:
                    errors.append("LTDC device not released")
                elif not wait(lambda: "ltdc" not in lcds, 3):
                    errors.append("LCD not detached from panel after release")

                # LCD "tft" of ST7789 model (SPI:3), shown after SLPOUT and DISPON
                if "tft" in lcds:
                    errors.append("LCD tft shown before initialization")
                ok, out = sim.run("lua spilcd.lua init")
                if "ID=858552 PM=0x9C" not in out:
                    errors.append("ST7789 init: %r" % out.strip())
                elif not wait(lambda: lcd_geometry("tft") == (240, 320, "rgb565"), 5):
                    errors.append("LCD tft not shown (geometry %r)" % (lcd_geometry("tft"),))
                else:
                    ok, out = sim.run("lua spilcd.lua draw")
                    px = lambda: (lcd_pixel(5, 10, "tft"), lcd_pixel(5, 11, "tft"), lcd_pixel(5, 20, "tft"),
                                  lcd_pixel(6, 21, "tft"), lcd_pixel(7, 20, "tft"), lcd_pixel(7, 30, "tft"))
                    if "DRAWN" not in out:
                        errors.append("ST7789 draw: %r" % out.strip())
                    elif not wait(lambda: px() == (0xF800, 0, 0x001F, 0x001F, 0, 0x07E0), 5):
                        errors.append("LCD tft pixels %r" % (px(),))

                    # touch of LCD tft is not passed to FT5336 (handler of LCD "ltdc")
                    s.sendall(b"touch 12 300 1 tft\n")
                    if not wait(lambda: state.get("P_TOUCH") == "12 300 1 tft"):
                        errors.append("touch of LCD tft: %r" % state.get("P_TOUCH"))
                    st = touch_state()
                    if not st or st[0] != 0:
                        errors.append("touch of LCD tft reported by FT5336: %r" % (st,))
                    s.sendall(b"touch 12 300 0 tft\n")
                    if not wait(lambda: state.get("P_TOUCH") == "12 300 0 tft"):
                        errors.append("release of LCD tft: %r" % state.get("P_TOUCH"))

                    ok, out = sim.run("lua spilcd.lua off")
                    if "OFF" not in out or not wait(lambda: "tft" not in lcds, 3):
                        errors.append("LCD tft shown after DISPOFF")

                sim.run("cd /")
        except (OSError, ValueError) as e:
            errors.append(str(e))
        finally:
            s.close()

        self.result(name, FAIL if errors else PASS, ", ".join(errors))

    # UART:1 configured by devcfg.lua: baud=9600,parity=even,stop_bits=2 (parity is not checked:
    # Linux pseudo terminal does not keep the PARENB flag)
    def check_uart_config(self):
        attr = termios.tcgetattr(self.uart_slave)
        cflag, ispeed = attr[2], attr[4]
        errors = []
        if ispeed != termios.B9600:
            errors.append("baud rate is not 9600")
        if not (cflag & termios.CSTOPB):
            errors.append("stop bits are not 2")
        self.result("devcfg: uart termios", FAIL if errors else PASS, ", ".join(errors))

    def execute(self):
        if not self.args.no_dnx:
            self.execute_dnx()

        for suite in self.args.suite:
            self.execute_suite(suite)

    # tests of a project: <directory>/simtest.toml (see the header of this file)
    def execute_suite(self, suite_dir):
        args = self.args
        suite_dir = os.path.abspath(suite_dir)
        base = os.path.basename(suite_dir)
        name = os.path.basename(os.path.dirname(suite_dir)) if base == "sim-env" else base

        try:
            spec = load_tests(os.path.join(suite_dir, "simtest.toml"))
        except ValueError as e:
            self.result("%s: suite" % name, FAIL, str(e))
            return

        name = spec.get("name", name)
        tests = [t for t in spec.get("test", []) if self.selected("%s: %s" % (name, t.get("name", "")))]
        if not tests:
            return

        def ws_path(p):
            return p if os.path.isabs(p) else os.path.join(args.root, p)

        def suite_path(p):
            return p if os.path.isabs(p) else os.path.join(suite_dir, p)

        sim_path = ws_path(spec["sim"]) if "sim" in spec else args.sim
        rom = ws_path(spec["rom"]) if "rom" in spec else args.rom
        board = suite_path(spec["board"]) if "board" in spec else None
        for path in [sim_path, rom] + ([board] if board else []):
            if not os.path.isfile(path):
                self.result("%s: boot" % name, FAIL, "file not found: %s" % path)
                return

        tmpdir = tempfile.mkdtemp(prefix="dnx-simtest-%s-" % name)
        hostfs_dir = os.path.join(tmpdir, "hostfs")
        os.mkdir(hostfs_dir)
        tests_dir = suite_path(spec.get("tests", "tests"))
        if os.path.isdir(tests_dir):
            shutil.copytree(tests_dir, os.path.join(hostfs_dir, "tests"))
        else:
            os.mkdir(os.path.join(hostfs_dir, "tests"))
        # functions of tests of the workspace (require("testlib")), if the project has no own
        testlib = os.path.join(hostfs_dir, "tests", "testlib.lua")
        if not os.path.exists(testlib):
            shutil.copy(os.path.join(args.root, "sim-env", "tests", "testlib.lua"), testlib)

        argv = [sim_path, "--disk", "0=%s:ro" % rom, "--hostfs", "host=" + hostfs_dir]
        for h in spec.get("hostfs", []):
            hname, _, hdir = h.partition("=")
            argv += ["--hostfs", "%s=%s" % (hname, suite_path(hdir))]
        if board:
            argv += ["--board", board, "--panel", os.path.join(tmpdir, "panel.sock")]
        argv += [str(o) for o in spec.get("options", [])]

        log_base, log_ext = os.path.splitext(args.log)
        log_path = "%s-%s%s" % (log_base, name, log_ext or ".log")
        os.makedirs(os.path.dirname(os.path.abspath(log_path)), exist_ok=True)
        with open(log_path, "w", buffering=1) as log:
            log.write("$ %s\n" % " ".join(argv))
            sim = Simulator(argv, log, args.verbose)
            try:
                booted = sim.read(BOOT_TIMEOUT, lambda: "\n$ " in sim.out)
                if booted:
                    sim.read(1)
                    booted = sim.run("")[0]
                if not booted:
                    self.result("%s: boot" % name, FAIL, "shell prompt not found (see log: %s)" % log_path)
                    return

                self.list_tests(sim, spec, prefix=name + ": ", available=self.available(board))
            finally:
                sim.stop()
                if args.keep:
                    print("Temporary files: %s" % tmpdir)
                else:
                    shutil.rmtree(tmpdir, ignore_errors=True)

    # tests of dnx RTOS
    def execute_dnx(self):
        args = self.args

        try:
            self.dnx_tests = load_tests(os.path.join(args.root, "sim-env", "simtest.toml"))
        except ValueError as e:
            self.result("simtest.toml", FAIL, str(e))
            return

        mkfs_fat = find_tool("mkfs.fat", "mkfs.vfat")
        mkfs_ext4 = find_tool("mkfs.ext4")
        fsck_fat = find_tool("fsck.fat", "fsck.vfat")
        e2fsck = find_tool("e2fsck")

        tmpdir = tempfile.mkdtemp(prefix="dnx-simtest-")
        hostfs_dir = os.path.join(tmpdir, "hostfs")
        os.mkdir(hostfs_dir)
        args.hostfs_dir = hostfs_dir

        disk = None
        if mkfs_fat and mkfs_ext4:
            disk = os.path.join(tmpdir, "sd.img")
            try:
                create_disk_image(disk, mkfs_fat, mkfs_ext4)
            except subprocess.CalledProcessError as e:
                print("Disk image error: %s" % e.stderr.decode(errors="replace").strip())
                disk = None

        raw_disk = os.path.join(tmpdir, "raw.img")
        create_raw_disk_image(raw_disk)

        blk_disk = os.path.join(tmpdir, "blk.img")
        with open(blk_disk, "wb") as f:
            f.truncate(BLK_DISK_SIZE)

        mkext_disk = os.path.join(tmpdir, "mkext.img")
        with open(mkext_disk, "wb") as f:
            f.truncate(MKEXT_DISK_SIZE)

        part_disk = os.path.join(tmpdir, "part.img")
        with open(part_disk, "wb") as f:
            f.truncate(PART_DISK_SIZE)

        sdmmc_disk = os.path.join(tmpdir, "sdmmc.img")
        with open(sdmmc_disk, "wb") as f:
            f.truncate(SDMMC_DISK_SIZE)

        msc_disk = os.path.join(tmpdir, "msc.img")
        with open(msc_disk, "wb") as f:
            f.write(os.urandom(MSC_DISK_SIZE))
        args.msc_disk = msc_disk

        crypt_disk = os.path.join(tmpdir, "crypt.img")
        with open(crypt_disk, "wb") as f:
            f.truncate(CRYPT_DISK_SIZE)

        # volumes of Linux cryptsetup in /host/crypt (moved to temporary directory after tests)
        self.tmpdir = tmpdir
        self.crypt_skip = luks1.available() or (None if mkfs_ext4 else "mkfs.ext4 not found (e2fsprogs)")
        if not self.crypt_skip:
            try:
                self.create_crypt_volumes(os.path.join(hostfs_dir, "crypt"), mkfs_ext4)
            except (OSError, subprocess.CalledProcessError) as e:
                self.crypt_skip = "volume of libcryptsetup not created: %s" % e

        romfs = os.path.join(tmpdir, "romfs.img")
        try:
            create_romfs_image(romfs, args.root, tmpdir)
        except (subprocess.CalledProcessError, OSError) as e:
            print("ROMFS image error: %s" % e)
            romfs = None

        # second host directory (hostfs: directories)
        aux_dir = os.path.join(tmpdir, "aux")
        args.aux_dir = aux_dir
        os.makedirs(os.path.join(aux_dir, "sub"))
        with open(os.path.join(aux_dir, "aux.txt"), "w") as f:
            f.write("aux")
        with open(os.path.join(aux_dir, "sub", "sub.txt"), "w") as f:
            f.write("sub")

        argv = [args.sim, "--disk", "0=%s:ro" % args.rom, "--hostfs", "host=" + hostfs_dir, "--hostfs", "aux=" + aux_dir]
        if args.drvset:
            argv += ["--drvset", args.drvset]
        if disk:
            argv += ["--disk", "1=%s" % disk]
        argv += ["--disk", "2=%s" % raw_disk]
        argv += ["--disk", "%u=%s" % (BLK_DISK, blk_disk)]
        argv += ["--disk", "%u=%s" % (PART_DISK, part_disk)]
        argv += ["--disk", "%u=%s" % (MKEXT_DISK, mkext_disk)]
        argv += ["--disk", "%u=%s" % (SDMMC_DISK, sdmmc_disk)]
        argv += ["--disk", "%u=%s" % (CRYPT_DISK, crypt_disk)]
        argv += ["--disk", "%u=%s" % (MSC_DISK, msc_disk)]
        if romfs:
            argv += ["--disk", "3=%s:ro" % romfs]
        if args.tap:
            argv += ["--tap", args.tap]
        # test programs (Lua) are available in the /host/sim-env directory
        shutil.copytree(os.path.join(args.root, "sim-env", "tests"), os.path.join(hostfs_dir, "sim-env"))
        if args.board:
            args.panel_socket = os.path.join(tmpdir, "panel.sock")
            argv += ["--board", args.board, "--panel", args.panel_socket]

        # UART:1 is connected to the host pseudo terminal as serial device (configuration test)
        self.uart_master, self.uart_slave = os.openpty()
        argv += ["--uart", "1=%s" % os.ttyname(self.uart_slave)]

        # USB device: free TCP port of USB/IP server
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            self.usbip_port = probe.getsockname()[1]
        argv += ["--usbip", str(self.usbip_port)]

        # USB host: free TCP port, server is started by the test
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            self.usbh_port = probe.getsockname()[1]
        argv += ["--usbip-attach", str(self.usbh_port)]

        os.makedirs(os.path.dirname(os.path.abspath(args.log)), exist_ok=True)
        with open(args.log, "w", buffering=1) as log:
            log.write("$ %s\n" % " ".join(argv))

            sim = Simulator(argv, log, args.verbose)
            try:
                self.tests(sim, disk, romfs)
            finally:
                if sim.is_alive():
                    sim.run("cd /", 5)
                    if disk:
                        sim.run("umount /mnt/sda1", 10)
                        sim.run("umount /mnt/sda2", 10)
                    for mnt in (("/mnt/i2cee", "/mnt/spiee", "/mnt/sdcard", "/mnt/flatfs", "/mnt/eefs", "/mnt/ext2",
                                 "/mnt/ext3", "/mnt/blk", "/mnt/dsfs", "/mnt/crypt", "/mnt/lx") +
                                tuple(r[1] for r in ROMFS_IMAGES) + (ROMFS_BAD[1],)):
                        sim.run("umount " + mnt, 10)
                    sim.run("sync", 10)
                sim.stop()

            # partition with incorrect header: system starts without partition
            self.drvset_bad_image_test(log, tmpdir)

            # watchdog reset of the system (separate simulator)
            self.wdg_test(log, tmpdir)

            # 32-bit millisecond counters wrap (separate simulator)
            self.uptime_wrap_test(log, tmpdir)

            if self.selected("crash") or not args.filter:
                if CRASH.search(sim.out):
                    self.result("no crash/panic", FAIL, "see log: %s" % args.log)
                else:
                    self.result("no crash/panic", PASS)

        # file system consistency checked by the host tools
        if disk and self.selected("fatfs"):
            if fsck_fat:
                ok, out = check_partition(disk, PART1_START, PART1_SIZE, tmpdir, [fsck_fat, "-n"])
                self.result("fatfs: fsck.fat", PASS if ok else FAIL, "" if ok else out.strip().splitlines()[-1])
            else:
                self.result("fatfs: fsck.fat", SKIP, "fsck.fat not found (dosfstools)")

        if disk and self.selected("ext4fs"):
            if e2fsck:
                ok, out = check_partition(disk, PART2_START, PART2_SIZE, tmpdir, [e2fsck, "-f", "-n"])
                self.result("ext4fs: e2fsck", PASS if ok else FAIL, "" if ok else out.strip().splitlines()[-1])
            else:
                self.result("ext4fs: e2fsck", SKIP, "e2fsck not found (e2fsprogs)")

        # ext2/ext3 created by mkext and modified by fstest
        for name, start, size in (("ext2", EXT2_START, EXT2_SIZE), ("ext3", EXT3_START, EXT3_SIZE)):
            if self.selected("fstest: %s (mkext)" % name):
                if e2fsck:
                    ok, out = check_partition(raw_disk, start, size, tmpdir, [e2fsck, "-f", "-n"])
                    self.result("%s: e2fsck" % name, PASS if ok else FAIL,
                                "" if ok else out.strip().splitlines()[-1])
                else:
                    self.result("%s: e2fsck" % name, SKIP, "e2fsck not found (e2fsprogs)")

        # areas formatted by mkext (the last one modified by fstest)
        if self.selected("mkext: sizes and options"):
            for i, (start, size, opts) in enumerate(MKEXT_AREAS):
                name = "mkext: e2fsck %s (%u sectors)" % (opts, size)
                if e2fsck:
                    ok, out = check_partition(mkext_disk, start, size, tmpdir, [e2fsck, "-f", "-n"])
                    self.result(name, PASS if ok else FAIL, "" if ok else out.strip().splitlines()[-1])
                else:
                    self.result(name, SKIP, "e2fsck not found (e2fsprogs)")

        # the last file system of the power loss test (disk 5, ext4 with the journal)
        if self.selected("powerfail: power loss"):
            if e2fsck:
                ok, out = check_partition(part_disk, 0, PART_DISK_SIZE // SECTOR_SIZE, tmpdir, [e2fsck, "-f", "-n"])
                self.result("powerfail: e2fsck", PASS if ok else FAIL, "" if ok else out.strip().splitlines()[-1])
            else:
                self.result("powerfail: e2fsck", SKIP, "e2fsck not found (e2fsprogs)")

        self.crypt_host_checks(crypt_disk, e2fsck)

        if self.selected("fstest: ext2 on blkdev"):
            if e2fsck:
                ok, out = check_partition(blk_disk, 0, BLK_DISK_SIZE // SECTOR_SIZE, tmpdir, [e2fsck, "-f", "-n"])
                self.result("blkdev: e2fsck", PASS if ok else FAIL, "" if ok else out.strip().splitlines()[-1])
            else:
                self.result("blkdev: e2fsck", SKIP, "e2fsck not found (e2fsprogs)")

        os.close(self.uart_master)
        os.close(self.uart_slave)

        if args.keep:
            print("Temporary files: %s" % tmpdir)
        else:
            shutil.rmtree(tmpdir, ignore_errors=True)

    # volumes formatted by libcryptsetup of Linux cryptsetup (tools/luks1.py): XTS volume with ext2 (file of
    # known content) and CBC-ESSIV volume (SHA-1) with random data (MD5 of data area kept)
    def create_crypt_volumes(self, directory, mkfs_ext4):
        os.makedirs(directory)
        xts = os.path.join(directory, "xts.img")
        with open(xts, "wb") as f:
            f.truncate(CRYPT_XTS_SIZE)
        luks1.fmt(xts, CRYPT_XTS_KEY, "aes", "xts-plain64", 64, "sha256", 1000)

        data_size = CRYPT_XTS_SIZE - luks1.info(xts)["offset"] * SECTOR_SIZE
        content = os.path.join(self.tmpdir, "crypt-fs")
        os.makedirs(content)
        with open(os.path.join(content, "hello.txt"), "w") as f:
            f.write(CRYPT_XTS_TEXT)
        fs = os.path.join(self.tmpdir, "crypt-fs.img")
        with open(fs, "wb") as f:
            f.truncate(data_size)
        subprocess.run([mkfs_ext4, "-q", "-F", "-t", "ext2", "-L", "luks", "-d", content, fs], check=True,
                       capture_output=True)
        with open(fs, "rb") as f:
            luks1.write_data(xts, CRYPT_XTS_KEY, f.read())

        cbc = os.path.join(directory, "cbc.img")
        with open(cbc, "wb") as f:
            f.truncate(CRYPT_CBC_SIZE)
        luks1.fmt(cbc, CRYPT_CBC_KEY, "aes", "cbc-essiv:sha256", 32, "sha1", 1000)
        data = os.urandom(CRYPT_CBC_SIZE - luks1.info(cbc)["offset"] * SECTOR_SIZE)
        luks1.write_data(cbc, CRYPT_CBC_KEY, data)
        self.crypt_cbc_md5 = hashlib.md5(data).hexdigest()
        with open(os.path.join(directory, "cbc.key"), "wb") as f:
            f.write(CRYPT_CBC_KEY)

    # fstest on the volume of crypt.lua (host disk 8), volumes of Linux cryptsetup opened by dnx
    def crypt_tests(self, sim):
        if self.selected("crypt: luks1"):
            self.summary_test(sim, "fstest: ext2 on crypt", "/mnt/crypt", "fstest", FSTEST_TIMEOUT,
                              ("cryptsetup -d /tmp/crypt-key2 open /dev/cdisk cdisk",
                               "mount /dev/mapper/cdisk ext4fs /mnt/crypt"), "/dev/mapper/cdisk")
            sim.run("umount /mnt/crypt")
            sim.run("cryptsetup close cdisk")
        elif self.selected("fstest: ext2 on crypt"):
            self.result("fstest: ext2 on crypt", SKIP, "requires 'crypt: luks1' test")

        names = ("crypt: volume of cryptsetup", "fstest: ext2 on crypt (cryptsetup)",
                 "crypt: cbc-essiv volume of cryptsetup")
        if self.crypt_skip:
            for name in names:
                if self.selected(name):
                    self.result(name, SKIP, self.crypt_skip)
            return

        # XTS volume: passphrase of standard input (one line), file system of Linux
        name = "crypt: volume of cryptsetup"
        if self.selected(name) or self.selected(names[1]):
            ok1, out1 = sim.run("echo %s | cryptsetup open /host/crypt/xts.img lx; echo rc=$?" % CRYPT_XTS_KEY.decode())
            sim.run("mkdir /mnt/lx")
            ok2, out2 = sim.run("mount /dev/mapper/lx ext4fs /mnt/lx")
            ok3, out3 = sim.run("cat /mnt/lx/hello.txt")
            failed = [text for ok, text in (
                (ok1 and "rc=0" in out1, "open: " + out1.strip().replace("\n", " ")),
                (ok2 and "rror" not in out2, "mount failed"),
                (ok3 and CRYPT_XTS_TEXT.strip() in out3, "file content: " + out3.strip().replace("\n", " ")))
                if not ok]
            if self.selected(name):
                self.result(name, FAIL if failed else PASS, ", ".join(failed))

            if failed:
                if self.selected(names[1]):
                    self.result(names[1], SKIP, "volume not mounted")
            else:
                self.summary_test(sim, names[1], "/mnt/lx", "fstest", FSTEST_TIMEOUT, device="/dev/mapper/lx")
            sim.run("umount /mnt/lx")
            sim.run("cryptsetup close lx")

        # CBC-ESSIV volume (SHA-1): key file with binary data, data area read by md5sum
        name = names[2]
        if self.selected(name):
            ok1, out1 = sim.run("cryptsetup -d /host/crypt/cbc.key open /host/crypt/cbc.img lc; echo rc=$?")
            ok2, out2 = sim.run("md5sum /dev/mapper/lc", FSTEST_TIMEOUT)
            ok3, out3 = sim.run("cryptsetup close lc")
            failed = [text for ok, text in (
                (ok1 and "rc=0" in out1, "open: " + out1.strip().replace("\n", " ")),
                (ok2 and self.crypt_cbc_md5 in out2, "MD5 of data: " + out2.strip().replace("\n", " ")),
                (ok3, "close failed"))
                if not ok]
            self.result(name, FAIL if failed else PASS, ", ".join(failed))

        # volumes are checked on the host after the simulator (directory /host is used by fstest)
        shutil.move(os.path.join(self.args.hostfs_dir, "crypt"), os.path.join(self.tmpdir, "crypt"))

    # volumes checked by libcryptsetup and e2fsck (decrypted data area)
    def crypt_host_checks(self, crypt_disk, e2fsck):
        def check_fs(name, image, key):
            plain = os.path.join(self.tmpdir, "crypt-plain.img")
            with open(plain, "wb") as f:
                f.write(luks1.read_data(image, key))
            if not e2fsck:
                return False, "e2fsck not found (e2fsprogs)"
            ok, out = check_partition(plain, 0, os.path.getsize(plain) // SECTOR_SIZE, self.tmpdir,
                                      [e2fsck, "-f", "-n"])
            os.remove(plain)
            return ok, "" if ok else "e2fsck: " + out.strip().splitlines()[-1]

        name = "crypt: dnx volume in cryptsetup"
        if self.selected("crypt: luks1"):
            if luks1.available():
                self.result(name, SKIP, luks1.available())
            else:
                try:
                    i = luks1.info(crypt_disk)
                    failed = [text for ok, text in (
                        (luks1.check_key(crypt_disk, CRYPT_KEY2) == 1, "key slot 1 not opened"),
                        (luks1.check_key(crypt_disk, CRYPT_KEY1) is None, "destroyed key slot 0 opened"),
                        (i["mode"] == "xts-plain64" and i["key_bytes"] == 64, "cipher: %s" % i))
                        if not ok]
                    if not failed:
                        ok, text = check_fs(name, crypt_disk, CRYPT_KEY2)
                        if not ok:
                            failed.append(text)
                    self.result(name, FAIL if failed else PASS, ", ".join(failed))
                except OSError as e:
                    self.result(name, FAIL, str(e))

        name = "crypt: e2fsck (cryptsetup)"
        xts = os.path.join(self.tmpdir, "crypt", "xts.img")
        if (self.selected("fstest: ext2 on crypt (cryptsetup)") or self.selected("crypt: volume of cryptsetup")) \
                and not self.crypt_skip and os.path.exists(xts):
            try:
                ok, text = check_fs(name, xts, CRYPT_XTS_KEY)
                self.result(name, PASS if ok else FAIL, text)
            except OSError as e:
                self.result(name, FAIL, str(e))


    # WireGuard interface configured by netmgr, client: tools/wgpeer.py (independent implementation,
    # UDP datagrams are sent by TAP interface)
    def wireguard_test(self, sim):
        name = "wireguard"
        if not self.selected(name):
            return

        if not self.args.tap:
            self.result(name, SKIP, REQUIRES["tap"])
            return

        host_dir = os.path.join(self.args.hostfs_dir, "wireguard")
        os.makedirs(host_dir, exist_ok=True)
        dnx_dir = "/host/wireguard"
        base_conf = "/etc/sim/netmgr.conf"

        def netmgr_restart(conf):
            for pid in re.findall(r"^ *(\d+) .*netmgr", sim.run("ps")[1], re.M):
                sim.run("kill " + pid)
            end = time.time() + NETWORK_TIMEOUT
            while "netmgr" in sim.run("ps")[1] and time.time() < end:
                sim.read(0.5)
            sim.run("netmgr --daemon %s &" % conf)

        errors = []
        checks = 0

        def check(ok, text):
            nonlocal checks
            checks += 1
            if not ok:
                errors.append(text)
            return ok

        try:
            self.wireguard_checks(sim, host_dir, dnx_dir, netmgr_restart, check)
        except (OSError, ValueError) as e:
            errors.append(str(e))
        finally:
            netmgr_restart(base_conf)
            sim.read(3)
            sim.run("")

        self.result(name, FAIL if errors else PASS, "; ".join(errors) if errors else "%u checks" % checks)

    def wireguard_checks(self, sim, host_dir, dnx_dir, netmgr_restart, check):
        server, port, inner = "192.168.77.2", 51820, "10.8.0.1"

        # keys created on dnx
        sim.run("wg genkey > %s/wg0.key" % dnx_dir)
        sim.run("wg genpsk > %s/phone.psk" % dnx_dir)
        with open(os.path.join(host_dir, "wg0.key")) as f:
            private = base64.b64decode(f.read())
        with open(os.path.join(host_dir, "phone.psk")) as f:
            psk = base64.b64decode(f.read())

        public = wgpeer.public_key(private)
        _, out = sim.run("wg pubkey < %s/wg0.key" % dnx_dir)
        if not check(len(private) == 32 and wgpeer.b64(public) in out, "wg genkey, pubkey"):
            return

        phone = wgpeer.Client(server, port, public, psk=psk)
        laptop = wgpeer.Client(server, port, public)

        def write_config(peers):
            conf = (
                "[interface]\npath = /dev/eth\nhwaddr = 02:00:00:D7:00:02\nautonegotiation = enable\n"
                "speed = 100M\nduplex = full\n\n[IP]\nmode = static\naddress = %s\nnetmask = 255.255.255.0\n"
                "gateway = 192.168.77.1\n\n[interface:wg0]\ntype = wireguard\nprivate_key_file = %s/wg0.key\n"
                "listen_port = %u\n\n[IP:wg0]\nmode = static\naddress = %s\nnetmask = 255.255.255.0\n"
                % (server, dnx_dir, port, inner)
            )
            for peer, client, address, psk_file in peers:
                conf += "\n[peer:wg0:%s]\npublic_key = %s\naddress = %s\n" % (peer, wgpeer.b64(client.public), address)
                if psk_file:
                    conf += "psk_file = %s/%s\n" % (dnx_dir, psk_file)
            with open(os.path.join(host_dir, "netmgr.conf"), "w") as f:
                f.write(conf)

        def reload_config():
            sim.run("netmgr --conf-reload")
            sim.read(3)

        def ping(client, address, seq=1, size=56, session=None, timeout=1.0):
            client.send(client.create_data(wgpeer.ping(address, inner, seq, size), session))
            return wgpeer.is_pong(client.receive_data(timeout, session), address, inner, seq, size)

        write_config([("phone", phone, "10.8.0.2", "phone.psk")])
        netmgr_restart(dnx_dir + "/netmgr.conf")
        end = time.time() + NETWORK_TIMEOUT
        while time.time() < end and "listening port: %u" % port not in sim.run("wg")[1]:
            sim.read(1)

        if not check(phone.handshake(), "handshake"):
            return
        check(ping(phone, "10.8.0.2"), "ping")
        check(ping(phone, "10.8.0.2", 2, 1392), "ping: MTU 1420")
        check(all(ping(phone, "10.8.0.2", i, i) for i in range(1, 40)), "ping: sizes")

        # incorrect packets are ignored
        check(not laptop.handshake(1), "handshake of unknown key")
        phone.drain()
        bad_psk = wgpeer.Client(server, port, public, phone.private, os.urandom(32))
        check(not bad_psk.handshake(1), "handshake with other preshared key")
        time.sleep(0.6)
        msg = bytearray(phone.create_initiation())
        msg[120] ^= 1
        phone.send(msg)
        check(phone.receive(0.5) is None, "answer to initiation with incorrect MAC")

        check(phone.handshake(), "handshake after incorrect ones")
        msg = phone.create_data(wgpeer.ping("10.8.0.2", inner, 5))
        phone.send(msg)
        check(wgpeer.is_pong(phone.receive_data(), "10.8.0.2", inner, 5), "ping after handshake")
        phone.send(msg)
        check(phone.receive_data(0.5) is None, "answer to repeated packet")
        msg = bytearray(phone.create_data(wgpeer.ping("10.8.0.2", inner)))
        msg[40] ^= 1
        phone.send(msg)
        check(phone.receive_data(0.5) is None, "answer to damaged packet")
        check(not ping(phone, "10.8.0.3", timeout=0.5), "answer to packet with address of other peer")

        # packets to other addresses are not accepted (no access to other networks by this system)
        def accepted():
            m = re.search(r"RX packets: (\d+)", sim.run("ifconfig wg0")[1])
            return int(m.group(1)) if m else -1

        for dst in ("192.168.77.1", "10.8.0.9", server):
            count = accepted()
            phone.send(phone.create_data(wgpeer.ping("10.8.0.2", dst)))
            check(phone.receive_data(0.5) is None and accepted() == count >= 0, "packet to %s is not rejected" % dst)

        # order of packets can be changed by network
        first = phone.create_data(wgpeer.ping("10.8.0.2", inner, 11))
        check(ping(phone, "10.8.0.2", 12), "ping: order (new)")
        phone.send(first)
        check(wgpeer.is_pong(phone.receive_data(), "10.8.0.2", inner, 11), "ping: order (old)")

        # IP packets with incorrect length
        for length in (0, 19, 85, 1420, 65535):
            packet = bytearray(wgpeer.ping("10.8.0.2", inner))
            packet[2:4] = length.to_bytes(2, "big")
            phone.send(phone.create_data(bytes(packet)))
        phone.send(phone.create_data(b"\x45"))
        phone.drain()

        # random data: types of messages, lengths, change of single bytes
        rnd = random.Random(1)
        valid = [phone.create_initiation(), phone.create_data(wgpeer.ping("10.8.0.2", inner))]
        for i in range(3000):
            if i % 2:
                msg = bytes([rnd.randrange(6), 0, 0, 0]) + rnd.randbytes(rnd.randrange(300))
            else:
                msg = bytearray(rnd.choice(valid))
                msg[rnd.randrange(len(msg))] ^= 1 << rnd.randrange(8)
                msg = msg[: rnd.randrange(len(msg) + 1)]
            phone.send(msg)
            if i % 50 == 0:
                time.sleep(0.01)
        phone.drain()
        check(ping(phone, "10.8.0.2", 20) or ping(phone, "10.8.0.2", 21), "ping after random data")

        # new address of client, new keys, data encrypted by previous keys
        old = phone.session
        phone.new_socket()
        check(ping(phone, "10.8.0.2", 30), "ping: new address of client")
        check(phone.handshake(), "new keys")
        check(ping(phone, "10.8.0.2", 31, session=old), "ping: previous keys")
        check(ping(phone, "10.8.0.2", 32), "ping: new keys")

        # initiation repeated by attacker
        time.sleep(0.6)
        msg = phone.create_initiation()
        phone.send(msg)
        check(phone.process_response(phone.receive()) is not None, "handshake before repetition")
        time.sleep(0.6)
        phone.send(msg)
        check(phone.receive(0.5) is None, "answer to repeated initiation")

        # many handshakes: cookie is required
        flood = [phone.create_initiation(timestamp=1000 + i) for i in range(60)]
        cookies = 0
        for _ in range(5):
            for msg in flood:
                phone.send(msg)
            while True:
                msg = phone.receive(0.2)
                if not msg:
                    break
                cookies += msg[0] == wgpeer.MSG_COOKIE
        check(cookies > 0, "cookie reply under load")
        check(phone.handshake(), "handshake after load")

        # data without answer (ICMP echo reply is ignored): keepalive after 10 s
        icmp = struct.pack(">BBHI", 0, 0, 0xFFFF, 0)
        phone.drain()
        phone.send(phone.create_data(wgpeer.ip_packet("10.8.0.2", inner, 1, icmp)))
        start = time.time()
        check(phone.receive_data(13) == b"" and time.time() - start > 8, "keepalive")

        # reload: new peer, connection of the first one is kept
        write_config([("phone", phone, "10.8.0.2", "phone.psk"), ("laptop", laptop, "10.8.0.3", None)])
        reload_config()
        check(ping(phone, "10.8.0.2", 50), "session kept after reload")
        check(laptop.handshake() and ping(laptop, "10.8.0.3"), "peer added by reload")
        _, out = sim.run("wg show wg0")
        check(wgpeer.b64(phone.public) in out and wgpeer.b64(laptop.public) in out and "latest handshake" in out, "wg show")
        check(wgpeer.b64(private) not in out and wgpeer.b64(psk) not in out, "secret keys in status")

        write_config([("laptop", laptop, "10.8.0.3", None)])
        reload_config()
        check(not ping(phone, "10.8.0.2", 51, timeout=0.5) and not phone.handshake(1), "peer removed by reload")
        check(ping(laptop, "10.8.0.3", 52), "session of other peer kept")

        # interface removed under traffic, memory is released
        def network_memory():
            m = re.search(r"Network: (\d+)", sim.run("free -d")[1])
            return int(m.group(1)) if m else -1

        used = []
        for _ in range(3):
            netmgr_restart(dnx_dir + "/netmgr.conf")
            sim.read(4)
            check(laptop.handshake() and ping(laptop, "10.8.0.3"), "restart of netmgr")
            for pid in re.findall(r"^ *(\d+) .*netmgr", sim.run("ps")[1], re.M):
                sim.run("kill " + pid)
            sim.read(3)
            packets = [laptop.create_data(wgpeer.ping("10.8.0.3", inner, size=1000)) for _ in range(20)]
            for msg in packets:
                laptop.send(msg)
            sim.run("ifconfig wg0 down")
            laptop.drain()
            check(not laptop.handshake(0.5), "answer of disabled interface")
            used.append(network_memory())
        check(max(used) - min(used) < 256, "memory after ifconfig down: %s" % used)
        _, out = sim.run("ifconfig wg0 rm")
        check("wg0" not in sim.run("ifconfig")[1], "ifconfig wg0 rm: " + out)

    # service manager: siminit starts initsys instead of shells when /host/initsys contains unit files
    def initsys_test(self, sim):
        names = ("initsys: start", "initsys: units of mount", "initsys: conditions", "initsys: restart", "initsys: check",
                 "initsys: reboot", "initsys: shutdown", "initsys: emergency shell")
        if not any(self.selected(n) for n in names):
            return

        units = os.path.join(self.args.hostfs_dir, "initsys")
        bad = os.path.join(self.args.hostfs_dir, "initbad")
        card = os.path.join(self.args.aux_dir, "init")  # units of mounted file system (e.g. SD card)

        def write(directory, name, *lines):
            with open(os.path.join(directory, name), "w") as f:
                f.write("\n".join(lines) + "\n")

        def boot(text):
            start = len(sim.out)
            os.write(sim.fd, text.encode() + b"\r")
            ready = lambda: ("Welcome to dnx" in sim.out[start:]) and ("initsys: " not in sim.out[-20:]) and \
                sim.out[start:].rfind("$ ") > sim.out[start:].rfind("Welcome to dnx")
            ok = sim.read(BOOT_TIMEOUT, ready)
            sim.read(3)
            return ok and sim.run("")[0], sim.out[start:]

        def status(unit):
            ok, out = sim.run("initctl status " + unit)
            m = re.search(r"%s\S*\s+(\w+)\s+pid (\S+)\s+restarts (\d+)" % unit, out)
            return m.groups() if ok and m else ("?", "?", "?")

        def check(name, *conditions):
            if self.selected(name):
                failed = [text for ok, text in conditions if not ok]
                self.result(name, FAIL if failed else PASS, ", ".join(failed))

        try:
            os.mkdir(units)
            os.mkdir(bad)
            os.mkdir(card)
            write(units, "card.mount", "type = hostfs", "source = host://aux", "target = /mnt/card", "units = init")
            # short name "card" must not become ambiguous by card.service of the card
            write(units, "cardref.service", "exec = dsh -e 'sleep 1000'", "after = card", "stop_timeout = 100")
            write(card, "sdapp.service", "exec = dsh -e 'sleep 1000'", "after = data", "stop_timeout = 100")
            write(card, "card.service", "exec = dsh -e 'sleep 1000'", "stop_timeout = 100")
            write(card, "netmgr.service", "exec = dsh -e 'sleep 1000'")
            write(card, "sdreq.service", "exec = storinit /no/such/file", "required = yes")
            write(card, "sdbad.service", "exec = dsh -e 'sleep 1000'", "after = missing")
            # condition is executed after dependencies (zero2 creates /dev/zero2)
            # timeout 0: no limit (not immediate timeout)
            write(units, "nolimit.service", "exec = dsh -e 'sleep 1'", "type = oneshot", "timeout = 0")
            # first in name order, started as the last unit
            write(units, "aaa_last.service", "exec = dsh -e 'sleep 1000'", "late = yes", "stop_timeout = 100")
            write(units, "condon.service", "exec = dsh -e 'sleep 1000'", "after = zero2", "stop_timeout = 100",
                  "condition_exec = dsh -e \"test -e /dev/zero2\"")
            write(units, "condoff.service", "exec = dsh -e 'sleep 1000'", "required = yes", "stop_timeout = 100",
                  "condition_exec = dsh -e \"test -e /run/flag\"")
            write(units, "condreq.service", "exec = dsh -e 'sleep 1000'", "after = condoff", "stop_timeout = 100")
            write(units, "condwant.service", "exec = dsh -e 'sleep 1000'", "wants = condoff", "stop_timeout = 100")
            write(units, "zero2.driver", "description = Second zero device", "module = ZERO", "major = 2", "node = /dev/zero2", "mode = 666")
            write(units, "data.mount", "type = ramfs", "target = /mnt/data")
            write(units, "console.service", "exec = dsh", "tty = /dev/tty0", "restart = always",
                  "restart_delay = 100", "restart_limit = 0")
            write(units, "prep.service", "exec = dsh -e 'echo prepared > /mnt/data/once'", "type = oneshot",
                  "after = data zero2")
            write(units, "netmgr.service", "exec = netmgr --daemon /etc/sim/netmgr.conf", "tty = /dev/tty1",
                  "restart = on-failure")
            # does not check finish request: killed after stop timeout, working directory in mount
            write(units, "holder.service", "exec = dsh -e 'sleep 1000'", "cwd = /mnt/data", "after = data.mount",
                  "stop_timeout = 200")
            write(units, "failing.service", "exec = storinit /no/such/file", "restart = on-failure",
                  "restart_delay = 50", "restart_limit = 3")
            write(units, "disabled.service", "exec = dsh -e 'sleep 1000'", "enabled = no")
            write(units, "ready.sh", "sleep 0.5", "echo ok > /run/data", "echo ready > /run/ready", "sleep 1000")
            write(units, "ready.service", "exec = dsh /host/initsys/ready.sh", "ready = /run/ready", "stop_timeout = 100")
            write(units, "client.service", "exec = dsh -e 'cat /run/data > /run/seen'", "type = oneshot",
                  "after = ready")
            write(units, "late.service", "exec = dsh -e 'sleep 1000'", "ready = /run/never", "ready_timeout = 300",
                  "stop_timeout = 100")
            write(units, "user.service", "exec = initctl stop holder", "uid = 1000", "gid = 1000",
                  "after = holder")

            boot_start = len(sim.out)
            sim.restart()
            sim.read(3)  # restarts of failing service
            boot_log = sim.out[boot_start:]

            _, boot_out = sim.run("cat /mnt/data/once")
            _, seen = sim.run("cat /run/seen")
            check("initsys: start",
                  ("prepared" in boot_out, "oneshot not executed"),
                  (seen.count("ok") == 1, "dependent unit started before service was ready"),
                  (status("late")[:2] == ("failed", "-"), "service which is not ready: %s" % str(status("late"))),
                  (status("zero2")[0] == "active", "driver not active"),
                  (status("netmgr")[0] == "active", "netmgr not active"),
                  (status("holder")[0] == "active", "holder not active"),
                  (status("disabled")[0] == "inactive", "disabled unit started"),
                  (status("user")[0] == "failed", "stop by user not refused"),
                  ("permission denied" in sim.out, "no permission message"),
                  (status("failing")[::2] == ("failed", "3"), "restart limit: %s" % str(status("failing"))))

            sdapp = status("sdapp")
            booted = (status("card.service")[0], status("cardref")[0])
            ok1, _ = sim.run("initctl restart card", 20)
            sdapp2 = status("sdapp")
            ok2, _ = sim.run("initctl stop card", 20)
            stopped = (status("sdapp")[0], status("card.service")[0], status("cardref")[0])
            ok3, _ = sim.run("initctl start card", 20)
            check("initsys: units of mount",
                  (sdapp[0] == "active", "unit of card not started: %s" % str(sdapp)),
                  (booted[0] == "active", "card.service not started"),
                  (booted[1] == "active", "dependency by short name broken by unit of card"),
                  ("netmgr.service already exists" in boot_log, "unit of main directory replaced"),
                  ("key required is ignored" in boot_log, "required unit of card accepted"),
                  (status("sdbad")[0] == "failed", "unit with missing dependency: %s" % str(status("sdbad"))),
                  ("emergency shell" not in boot_log, "emergency shell started by units of card"),
                  (ok1 and sdapp2[0] == "active" and sdapp2[1] != sdapp[1], "unit not restarted with mount"),
                  (ok2 and stopped == ("inactive",) * 3, "units not stopped with mount: %s" % str(stopped)),
                  (ok3 and status("card")[0] == "active", "mount not started again"))

            booted = [status(n)[0] for n in ("condon", "condoff", "condreq", "condwant")]
            _, out1 = sim.run("initctl start condreq", 20)
            refused = status("condreq")[0]
            sim.run("echo on > /run/flag")
            ok2, _ = sim.run("initctl start condreq", 20)
            plain = re.sub(r"\x1b\[[0-9;]*m", "", boot_log)
            results = [("[%s] %s" % (r, n)) in plain for r, n in (("  OK  ", "Second zero device"),
                       ("  OK  ", "condon.service"), (" SKIP ", "condoff.service"), ("FAILED", "late.service"))]
            welcome = plain.find("\nWelcome to dnx RTOS")  # line of initsys, not of the kernel log
            started = re.findall(r"\[(?:  OK  | SKIP |FAILED)\] (\S+)", plain)
            check("initsys: conditions",
                  (0 <= welcome < plain.find("[  OK  ]"), "no welcome line before units"),
                  (all(results), "results of units not printed: %s" % str(results)),
                  (status("nolimit")[0] == "active", "oneshot with timeout 0: %s" % str(status("nolimit"))),
                  (started[-1:] == ["aaa_last.service"], "late unit not started last: %s" % str(started[-3:])),
                  ("restarts 0   Second zero device" in sim.run("initctl status zero2")[1],
                   "description not shown by status"),
                  (booted == ["active", "skipped", "skipped", "active"], "states after boot: %s" % str(booted)),
                  ("condoff.service: condition not met" in boot_log, "no message of skipped unit"),
                  ("emergency shell" not in boot_log, "skipped required unit started emergency shell"),
                  ("condreq.service is skipped (condition not met)" in out1 and refused == "skipped",
                   "start without met condition: %s" % refused),
                  (ok2 and status("condoff")[0] == "active" and status("condreq")[0] == "active",
                   "condition not checked again by start"))

            pid = status("netmgr")[1]
            ok1, out1 = sim.run("initctl restart netmgr", 20)
            netmgr = status("netmgr")
            holder = status("holder")[1]
            ok2, _ = sim.run("initctl restart data", 20)
            holder2 = status("holder")
            ok3, _ = sim.run("initctl stop holder", 20)
            stopped = status("holder")[0]
            ok4, _ = sim.run("initctl start holder", 20)
            console = status("console")[1]
            sim.run("exit")
            sim.read(1.5)
            sim.run("")
            check("initsys: restart",
                  (ok1 and netmgr[0] == "active" and netmgr[1] != pid, "netmgr not restarted"),
                  ("already running" not in out1, "netmgr resources not released"),
                  (ok2 and holder2[0] == "active" and holder2[1] != holder, "dependent unit not restarted"),
                  (ok3 and stopped == "inactive", "stop failed"),
                  (ok4 and status("holder")[0] == "active", "start failed"),
                  (status("console")[1] not in (console, "-", "?"), "finished shell not restarted"))

            write(bad, "a.service", "exec = sleep 1", "after = b")
            write(bad, "b.service", "exec = sleep 1", "after = a")
            write(bad, "c.service", "exec = sleep 1", "after = missing")
            _, card_out = sim.run("initctl check /host/initsys")
            os.remove(os.path.join(card, "sdbad.service"))
            _, good_out = sim.run("initctl check /host/initsys")
            _, bad_out = sim.run("initctl check /host/initbad")
            # option of early stage is not passed to the service manager
            _, romfs_out = sim.run("initsys --gpio 12 --driver AFM --driver CLK:0:0:/dev/clk --driver UART:1::: "
                                   "--driver MEMBLOCK:0:0:/dev/x:a=1:b --console /dev/tty0 --romfs memory_address=0 "
                                   "--quiet --check --units /host/initsys", 20)
            _, badopt_out = sim.run("initsys --gpio abc --driver GPIO:x --check -d /host/initsys", 20)
            check("initsys: check",
                  ("check passed" in good_out, "correct units rejected"),
                  ("start sdapp.service" in good_out, "units of card not checked"),
                  ("start condoff.service (condition: dsh -e" in good_out, "condition not shown"),
                  ("check passed" in romfs_out, "options of early stage not accepted"),
                  ("invalid value of --" in badopt_out and "check passed" in badopt_out,
                   "invalid option value not reported"),
                  ("check failed" in card_out and "sdbad.service: unknown" in card_out,
                   "incorrect unit of card accepted"),
                  ("dependency cycle" in bad_out, "cycle not found"),
                  ("unknown or ambiguous unit 'missing'" in bad_out, "missing unit not found"),
                  ("check failed" in bad_out, "check passed on incorrect units"))

            sim.run("echo before > /tmp/before_reboot")
            ok, out = boot("reboot")
            _, after = sim.run("cat /tmp/before_reboot")
            stops = [out.find("initsys: stop %s.service" % n) for n in ("user", "holder", "netmgr")]
            check("initsys: reboot",
                  (ok, "system not started again"),
                  (stops[1] >= 0 and stops[2] >= 0, "services not stopped"),
                  ("not unmounted" not in out, "file system not unmounted"),
                  ("No such file" in after, "system not restarted"))

            start = len(sim.out)
            os.write(sim.fd, b"shutdown\r")
            sim.read(BOOT_TIMEOUT, lambda: not sim.is_alive())
            out = sim.out[start:]
            check("initsys: shutdown",
                  ("initsys: power off" in out, "no power off"),
                  ("not unmounted" not in out, "file system not unmounted"),
                  (not sim.is_alive(), "simulator not terminated"))

            write(units, "broken.service", "exec = sleep 1", "after = missing")
            start = len(sim.out)
            sim.restart()
            sim.read(2)
            check("initsys: emergency shell",
                  ("starting emergency shell" in sim.out[start:], "emergency shell not started"))

        finally:
            shutil.rmtree(units, ignore_errors=True)
            shutil.rmtree(bad, ignore_errors=True)
            shutil.rmtree(card, ignore_errors=True)
            sim.restart()

    def tests(self, sim, disk, romfs):
        args = self.args

        # boot: the first prompt can be followed by messages of daemons (netmgr), so empty command is
        # used to synchronize with shell
        if not sim.read(BOOT_TIMEOUT, lambda: "\n$ " in sim.out):
            self.result("boot", FAIL, "shell prompt not found (see log: %s)" % args.log)
            return

        if args.tap:
            sim.read(NETWORK_TIMEOUT, lambda: "NM: Gateway" in sim.out)

        sim.read(1)
        ok, _ = sim.run("")
        if not ok:
            self.result("boot", FAIL, "shell does not respond (see log: %s)" % args.log)
            return

        ok, out = sim.run("uname -a")
        if ok and "POSIX simulator" in out:
            self.result("boot", PASS, out.strip().splitlines()[1] if len(out.strip().splitlines()) > 1 else "")
        else:
            self.result("boot", FAIL, "unexpected uname output")
            return

        # driver configuration strings (modprobe -c), UART configuration is checked on host side
        self.summary_test(sim, "devcfg: config strings", "/host/sim-env", "lua devcfg.lua", DEFAULT_TIMEOUT)
        self.summary_test(sim, "kernel: CPU load", "/host/sim-env", "lua cpuload.lua", DEFAULT_TIMEOUT)
        if self.selected("devcfg: config strings"):
            self.check_uart_config()

        # board model (before fstest on hostfs, test files are removed after test)
        # tests of the board model: list sim-env/simtest.toml (group board) and tests of this file
        board_tests = [t["name"] for t in self.dnx_tests.get("test", []) if t.get("group") == "board"] + \
                      ["fstest: ext2 on sdspi", "board: panel"]
        if args.board:
            # Ethernet models of the board: netmgr configures the network in background, its
            # messages are printed to the terminal (wait, so they do not interrupt tests)
            if any(self.selected(n) for n in board_tests):
                end = time.time() + NETWORK_TIMEOUT
                while time.time() < end:
                    ok, out = sim.run("ifconfig")
                    if (not ok) or ("name: inet" not in out) or ("STATIC IP" in out) or ("DHCP CONFIGURED" in out):
                        break
                    sim.read(1)
                sim.read(0.5)

            self.list_tests(sim, self.dnx_tests, "board", available=self.available(True))

            # SD card (SDSPI driver) formatted by sdcard.lua
            if self.selected("board: sdcard"):
                self.summary_test(sim, "fstest: ext2 on sdspi", "/mnt/sdcard", "fstest", SDSPI_FSTEST_TIMEOUT,
                                  ("mount /dev/sdcard ext4fs /mnt/sdcard",), "/dev/sdcard")
            elif self.selected("fstest: ext2 on sdspi"):
                self.result("fstest: ext2 on sdspi", SKIP, "requires 'board: sdcard' test")

            self.panel_test(sim)
        else:
            self.list_tests(sim, self.dnx_tests, "board", available=self.available(False))
            for name in ("fstest: ext2 on sdspi", "board: panel"):
                if self.selected(name):
                    self.result(name, SKIP, REQUIRES["board"])

        # shell pipeline
        self.pipeline_test(sim)
        self.tar_tests(sim)
        self.tools_tests(sim)
        self.fwcrypt_tests(sim)
        self.hexed_test(sim)
        self.ymodem_test(sim)
        self.usbd_test(sim)
        self.usbh_test(sim)
        self.tty_winsize_test(sim)

        # other appset linked with simulator (make test-sim links sim-env/testappset)
        self.licenses_test(sim)
        self.appset_test(sim)

        # drvset partition (option --drvset)
        self.drvset_test(sim)
        self.drvset_fs_test(sim)

        # block layer: HOSTDISK with emulated constraints (block size, buffer alignment), formatted by blkdev.lua
        self.summary_test(sim, "blkdev: constraints", "/host/sim-env", "lua blkdev.lua", FSTEST_TIMEOUT)
        if self.selected("blkdev: constraints"):
            self.summary_test(sim, "fstest: ext2 on blkdev", "/mnt/blk", "fstest", FSTEST_TIMEOUT,
                              ("mount /dev/blk ext4fs /mnt/blk",), "/dev/blk")
        elif self.selected("fstest: ext2 on blkdev"):
            self.result("fstest: ext2 on blkdev", SKIP, "requires 'blkdev: constraints' test")

        # host directories, users, partitions, power loss, SDMMC, encrypted volume: list
        # sim-env/simtest.toml (group system)
        self.list_tests(sim, self.dnx_tests, "system", available=self.available(args.board))

        # encrypted volumes: volume of crypt.lua, volumes of Linux cryptsetup
        self.crypt_tests(sim)

        # mkext on areas of disk 6, fstest on the last one (ext4 with journal, 4 KiB blocks)
        self.summary_test(sim, "mkext: sizes and options", "/host/sim-env",
                          "lua mkext.lua " + " ".join("%u:%u:%s" % (a, n, o.replace(" ", ","))
                                                      for a, n, o in MKEXT_AREAS), FSTEST_TIMEOUT)
        if self.selected("mkext: sizes and options"):
            self.summary_test(sim, "fstest: ext4 (mkext)", "/mnt/mkext", "fstest", FSTEST_TIMEOUT)
            sim.run("umount /mnt/mkext")  # journal is clean for e2fsck

        shutil.rmtree(os.path.join(args.hostfs_dir, "sim-env"), ignore_errors=True)

        # file systems
        self.summary_test(sim, "fstest: ramfs", "/tmp", "fstest", FSTEST_TIMEOUT)
        self.summary_test(sim, "fstest: hostfs", "/host", "fstest", FSTEST_TIMEOUT)

        if disk:
            self.summary_test(sim, "fstest: fatfs", "/mnt/sda1", "fstest", FSTEST_TIMEOUT, device="/dev/sda1")
            self.summary_test(sim, "fstest: ext4fs", "/mnt/sda2", "fstest", FSTEST_TIMEOUT, device="/dev/sda2")
        else:
            for name in ("fstest: fatfs", "fstest: ext4fs"):
                if self.selected(name):
                    self.result(name, SKIP, "mkfs.fat or mkfs.ext4 not found (dosfstools, e2fsprogs)")

        self.summary_test(sim, "fstest: flatfs", "/mnt/flatfs", "fstest", FSTEST_TIMEOUT,
                          ("mkflatfs /dev/sdb1 %u" % FLATFS_MAX_FILE_KIB, "mkdir /mnt/flatfs",
                           "mount /dev/sdb1 flatfs /mnt/flatfs"), "/dev/sdb1")
        self.fsbench_test(sim, "fsbench: flatfs", "fsbench -s 64 -D /dev/sdb1 /mnt/flatfs", "/mnt/flatfs")
        self.summary_test(sim, "fstest: flatfs (async,cache)", "/mnt/flatfs", "fstest", FSTEST_TIMEOUT,
                          ("umount /mnt/flatfs", "mount /dev/sdb1 flatfs /mnt/flatfs async,cache=8"), "/dev/sdb1")
        self.fsbench_test(sim, "fsbench: flatfs (async,cache)", "fsbench -s 64 -D /dev/sdb1 /mnt/flatfs",
                          "/mnt/flatfs")
        self.summary_test(sim, "fstest: eefs", "/mnt/eefs", "fstest", FSTEST_TIMEOUT,
                          ("mkeefs /dev/sdb2", "mkdir /mnt/eefs", "mount /dev/sdb2 eefs /mnt/eefs"),
                          "/dev/sdb2")
        self.summary_test(sim, "fstest: ext2 (mkext)", "/mnt/ext2", "fstest", FSTEST_TIMEOUT,
                          ("mkext -e 2 -l dnxext2 -i /dev/sdb3", "mkdir /mnt/ext2",
                           "mount /dev/sdb3 ext4fs /mnt/ext2"), "/dev/sdb3")
        self.summary_test(sim, "fstest: ext3 (mkext)", "/mnt/ext3", "fstest", FSTEST_TIMEOUT,
                          ("mkext -e 3 -j -l dnxext3 -i /dev/sdb4", "mkdir /mnt/ext3",
                           "mount /dev/sdb4 ext4fs /mnt/ext3"), "/dev/sdb4")

        for i, (name, mnt, _, opts) in enumerate(ROMFS_IMAGES):
            dev = "/dev/sdc%u" % (i + 1)
            if not romfs:
                if self.selected(name):
                    self.result(name, SKIP, "ROMFS image not created")
                continue
            self.summary_test(sim, name, mnt, "fstest -r", FSTEST_TIMEOUT,
                              ("mkdir " + mnt, ("mount %s romfs %s %s" % (dev, mnt, opts)).strip()), dev)
            if self.selected(name):
                self.romfs_text_test(sim, name, mnt)
                if "-l" in ROMFS_IMAGES[i][2]:
                    self.romfs_links_test(sim, name, mnt, i)

        if self.selected(ROMFS_BAD[0]):
            if romfs:
                self.romfs_damaged_link_test(sim, "/dev/sdc%u" % (len(ROMFS_IMAGES) + 1))
            else:
                self.result(ROMFS_BAD[0], SKIP, "ROMFS image not created")

        # network
        opt = "" if args.perf else "-t"
        self.summary_test(sim, "udstest", None, ("udstest " + opt).strip(), NETTEST_TIMEOUT)

        # system stress tests (threads, heap, synchronization objects, processes)
        # threads of the simulator are threads of the host: wake-up can be delayed by the host load
        self.summary_test(sim, "perf: stress", None, ("perf" if args.perf else "perf -s") + " -j %u" % PERF_SIM_TOLERANCE,
                          PERF_TIMEOUT)

        # system calls with invalid arguments and random misuse (heavy test of perf, so it is selected by name:
        # a kernel that does not check an argument can crash)
        self.summary_test(sim, "perf: syscall misuse", None, "perf -s -x -j %u Syscall" % PERF_SIM_TOLERANCE,
                          PERF_TIMEOUT)

        self.initsys_test(sim)
        self.wireguard_test(sim)

        if not self.selected("inettest"):
            return

        if not args.tap:
            self.result("inettest", SKIP, "TAP interface not selected (--tap <name>)")
            return

        # network is configured by netmgr in background
        end = time.time() + NETWORK_TIMEOUT
        configured = False
        while (time.time() < end) and not configured:
            ok, out = sim.run("ifconfig")
            configured = ok and ("STATIC IP" in out or "DHCP CONFIGURED" in out)
            if not configured:
                sim.read(1)

        if configured:
            self.summary_test(sim, "inettest", None, ("inettest " + opt).strip(), NETTEST_TIMEOUT)
        elif "LINK DISCONNECTED" in out:
            self.result("inettest", FAIL, "no link: host TAP interface '%s' is down or not available" % args.tap)
        else:
            self.result("inettest", FAIL, "network interface not configured")


# --------------------------------------------------------------------------------------------------
# main
# --------------------------------------------------------------------------------------------------
def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    # build directory of the project (make PROJECT=<name> build-sim): build/<PROJECT>, default example
    build = os.path.join(root, "build", os.environ.get("PROJECT") or "example")

    parser = argparse.ArgumentParser(description="dnx RTOS POSIX simulator tests")
    parser.add_argument("--sim", default=os.path.join(build, "dnx-sim"), help="simulator program")
    parser.add_argument("--rom", default=os.path.join(build, "sim-romfs.bin"), help="ROMFS image")
    parser.add_argument("--tap", default=None, help="TAP interface (enables inettest)")
    parser.add_argument("--drvset", default=os.path.join(build, "sim-drvset.bin"),
                        help="drvset partition image (tools/drvset/test/sim), 'none' disables drvset tests")
    parser.add_argument("--board", default=os.path.join(root, "sim-env", "boards", "test.lua"),
                        help="board model script, 'none' disables board tests")
    parser.add_argument("--perf", action="store_true", help="also performance measurements of network tests and perf")
    parser.add_argument("--iostat", action="store_true", help="print block device statistics of file system tests")
    parser.add_argument("--log", default=os.path.join(build, "simtest.log"), help="log file")
    parser.add_argument("--keep", action="store_true", help="keep temporary files (disk image, hostfs)")
    parser.add_argument("--suite", action="append", default=[], metavar="DIR",
                        help="tests of a project: DIR/simtest.toml (e.g. projects/dryer/sim-env), can be repeated")
    parser.add_argument("--no-dnx", action="store_true", help="skip tests of dnx RTOS (only tests of --suite)")
    parser.add_argument("-v", "--verbose", action="store_true", help="show simulator output")
    parser.add_argument("filter", nargs="?", default=None, help="run only tests which name contains text (alternatives separated by |)")
    args = parser.parse_args()
    args.root = root
    if args.board == "none":
        args.board = None
    if args.drvset == "none" or not os.path.isfile(args.drvset):
        args.drvset = None

    if args.no_dnx and not args.suite:
        print("Option --no-dnx needs option --suite")
        return 1

    # modules of board scripts of projects: models of the workspace (sim-env)
    os.environ.setdefault("DNX_SIM_PATH", os.path.join(root, "sim-env"))

    for path in ([] if args.no_dnx else [args.sim, args.rom] + ([args.board] if args.board else [])):
        if not os.path.isfile(path):
            print("File not found: %s (run: make build-sim)" % path)
            return 1

    runner = TestRunner(args)
    runner.execute()

    failed = sum(1 for r in runner.results if r[1] == FAIL)
    passed = sum(1 for r in runner.results if r[1] == PASS)
    skipped = sum(1 for r in runner.results if r[1] == SKIP)

    print("\nSIMTEST: passed: %u, failed: %u, skipped: %u (log: %s)" % (passed, failed, skipped, args.log))

    return 1 if (failed or not passed) else 0


if __name__ == "__main__":
    sys.exit(main())
