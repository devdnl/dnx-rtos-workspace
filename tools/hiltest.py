#!/usr/bin/env python3
# ==================================================================================================
# @file   hiltest.py
#
# @author Daniel Zorychta
#
# @brief  Automatic tests of dnx RTOS on a real board (hardware in the loop). The project is built, the board is flashed
#         and restarted by the debug probe, commands are executed in the dsh shell of the serial
#         console and SUMMARY lines of test programs are checked. Boards started by initsys: units
#         without errors and reboot by the service manager. See projects/hil/README.md.
#
#         The build command is executed in a copy of the workspace (build/hil-run/<board>/), so the
#         configuration of tests does not change files of the user (config/ of projects, build/).
#
#         Usage: tools/hiltest.py [options] <board.ini> [filter]
#
#         Exit status: 0 if all executed tests passed, 1 if a test failed, 2 on setup error.
#
#         SPDX-License-Identifier: MIT
#
#         MIT License
#
#         Copyright (C) 2026 Daniel Zorychta <daniel.zorychta@gmail.com>
#
# ==================================================================================================

import argparse
import configparser
import fcntl
import ftplib
import glob
import io
import os
import re
import select
import shutil
import socket
import subprocess
import sys
import termios
import threading
import time
import tty

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TESTS = os.path.join(ROOT, "projects", "hil", "tests")
# copies of the workspace (in build/ of the workspace, not copied to the copy; build/hil is the
# output of the project hil built in the workspace itself)
BUILD_ROOT = os.path.join(ROOT, "build", "hil-run")
# logs of tests
LOG_DIR = os.path.join(ROOT, "build", "hil-logs")
# directories of the workspace not copied: results of builds and tests
NOT_COPIED = ("build", ".git", os.path.join("kernel", "build"))

BOOT_TIMEOUT = 60
DEFAULT_TIMEOUT = 60
FSTEST_TIMEOUT = 900
PERF_TIMEOUT = 900
QUIET_TIME = 0.5

TCP_RX_PORT, TCP_TX_PORT, UDP_PORT = 5000, 5001, 5002
USB_TIMEOUT = 15        # seconds, enumeration and transfer
USB_SERIAL = "DNX-HIL-USB"
NET_TIMEOUT = 20        # seconds, socket of PC
UDP_COUNT = 20          # datagrams
UDP_SIZE = 1024         # buffer size of the nc program
FTP_PORT, FTP_PASV_PORT = 5021, 5100
LOAD_FILE_KIB = 2048    # size of file of the load test
LOAD_PING_SIZE = 4000   # fragmented packets
LOAD_PING_MAX_LOSS = 2  # percent

ANSI_ESCAPE = re.compile(rb"\x1b\[[0-9;?]*[a-zA-Z]|\x1b[78]")
ANSI_INCOMPLETE = re.compile(rb"\x1b(\[[0-9;?]*)?$")
SUMMARY = re.compile(r"SUMMARY:\s*executed:\s*(\d+),\s*passed:\s*(\d+),\s*failed:\s*(\d+),\s*skipped:\s*(\d+)")
CRASH = re.compile(r"APP CRASH|KERNEL PANIC")
# line of dmesg, assertion of the system does not stop the board so it is not visible on the console
ASSERT = re.compile(r"^\[ *\d+\.\d+\] (System assert.*|SDMMC:\d+-\d+: (?:read|write) error.*)$", re.MULTILINE)

PASS, FAIL, SKIP = "PASS", "FAIL", "SKIP"


class Console:
    """Serial console of the board (no external Python packages)."""

    def __init__(self, port, baud, log, verbose):
        self.log = log
        self.verbose = verbose
        self.out = ""
        self.pending = b""
        speed = getattr(termios, "B%d" % baud, None)
        if speed is None:
            raise OSError("unsupported baud rate: %d" % baud)

        self.fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        attr = termios.tcgetattr(self.fd)
        attr[0] = 0                                             # iflag
        attr[1] = 0                                             # oflag
        attr[2] = termios.CS8 | termios.CREAD | termios.CLOCAL  # cflag
        attr[3] = 0                                             # lflag
        attr[4] = attr[5] = speed
        termios.tcsetattr(self.fd, termios.TCSANOW, attr)

    def flush_input(self):
        self.read(0.2)
        termios.tcflush(self.fd, termios.TCIFLUSH)
        self.pending = b""

    def read(self, timeout, until=None):
        end = time.time() + timeout
        while time.time() < end:
            if until and until():
                return True
            if not select.select([self.fd], [], [], 0.05)[0]:
                continue

            data = self.pending + os.read(self.fd, 4096)
            m = ANSI_INCOMPLETE.search(data)
            self.pending = data[m.start():] if m else b""
            data = data[:m.start()] if m else data

            text = ANSI_ESCAPE.sub(b"", data).replace(b"\r", b"").replace(b"\0", b"").decode(errors="replace")
            self.out += text
            self.log.write(text)
            self.log.flush()
            if self.verbose:
                sys.stdout.write(text)
                sys.stdout.flush()

        return bool(until and until())

    def write(self, data):
        end = time.time() + 5
        while data:
            if time.time() > end:
                raise OSError("serial port write timeout")
            if select.select([], [self.fd], [], 0.1)[1]:
                data = data[os.write(self.fd, data):]

    def wait_prompt(self, timeout, start):
        end = time.time() + timeout
        while time.time() < end:
            if self.read(end - time.time(), lambda: self.out[start:].endswith("\n$ ")):
                # prompt must be the last output (no asynchronous messages)
                n = len(self.out)
                self.read(QUIET_TIME)
                if len(self.out) == n:
                    return True

        return False

    def run(self, cmd, timeout=DEFAULT_TIMEOUT):
        start = len(self.out)
        self.write(cmd.encode() + b"\r")
        ok = self.wait_prompt(timeout, start)
        return ok, self.out[start:]

    def upload(self, src, dst):
        """Copy a text file to the board through the console (Lua reads lines from the terminal)."""
        reader = ("lua -e \"local f=io.open('%s','w') while true do local l=io.read() "
                  "if not l or l=='#EOF' then break end f:write(l,string.char(10)) end f:close()\"" % dst)
        self.write(reader.encode() + b"\r")
        self.read(2)

        with open(src) as f:
            # tabs are used by the line editor, indentation is not needed
            lines = [line.strip() for line in f]

        for line in filter(None, lines):
            if len(line) > 200 or not line.isascii():
                raise ValueError("%s: line too long or not ASCII: %s" % (src, line))
            start = len(self.out)
            self.write(line.encode() + b"\r")
            if not self.read(5, lambda: "\n" in self.out[start:]):
                return False

        start = len(self.out)
        self.write(b"#EOF\r")
        return self.wait_prompt(DEFAULT_TIMEOUT, start)


class Runner:
    def __init__(self, args, cfg):
        self.args = args
        self.cfg = cfg
        self.results = []
        self.console = None
        self.log = None
        name = os.path.splitext(os.path.basename(args.config))[0]
        # without build command the files of the workspace are used
        self.build_dir = os.path.join(BUILD_ROOT, name) if cfg.get("board", "build", fallback="") else ROOT
        self.asserts = set()    # lines of dmesg already reported

    # assertions of the system since the previous call; board must wait for a command
    def new_asserts(self):
        if not self.console or not self.console.out.endswith("\n$ "):
            return []

        _, out = self.console.run("dmesg")
        found = [m for m in ASSERT.finditer(out) if m.group(0) not in self.asserts]
        self.asserts.update(m.group(0) for m in found)
        return [m.group(1) for m in found]

    # each executed test fails if the system asserted during it
    def result(self, name, status, info=""):
        asserts = self.new_asserts() if status != SKIP and name != "setup" else []
        if asserts:
            status = FAIL
            count = {a: asserts.count(a) for a in asserts}
            text = ", ".join("%s (x%d)" % (a, n) for a, n in count.items())
            info = "%s; %s" % (info, text) if info else text

        self.results.append((name, status, info))
        line = "%-26s %s %s" % (name, status, info)
        print(line, flush=True)
        self.note("result: " + line)

    # message of the PC in the log file (between output of the board)
    def note(self, text):
        if self.log:
            self.log.write("\n[hiltest] %s\n" % text)
            self.log.flush()

    def selected(self, name):
        return not self.args.filter or self.args.filter.lower() in name.lower()

    def feature(self, name):
        return self.cfg.getboolean("features", name, fallback=False)

    def hex_path(self):
        # absolute path: openocd of the Docker image changes its working directory
        return os.path.join(self.build_dir, self.cfg.get("board", "hex"))

    # current files of the workspace (also not committed changes) copied to the build directory
    def copy_workspace(self):
        print("copying workspace to %s" % os.path.relpath(self.build_dir, ROOT), flush=True)

        def ignore(path, names):
            rel = os.path.relpath(path, ROOT)
            return [n for n in names if n == "__pycache__" or os.path.normpath(os.path.join(rel, n)) in NOT_COPIED]

        shutil.rmtree(self.build_dir, ignore_errors=True)
        shutil.copytree(ROOT, self.build_dir, ignore=ignore)

        # commit hashes of the system ("uname -a") are read from the repository
        git = os.path.join(ROOT, ".git")
        if os.path.isdir(git):
            os.symlink(os.path.relpath(git, self.build_dir), os.path.join(self.build_dir, ".git"))

    def command(self, key):
        """Run a host command of the board configuration."""
        cmd = self.cfg.get("board", key).format(hex=self.hex_path())
        print("$ %s" % cmd, flush=True)
        cwd = self.build_dir if key == "build" else ROOT
        r = subprocess.run(cmd, shell=True, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                           errors="replace")
        self.log.write("\n[hiltest] $ %s\n%s" % (cmd, r.stdout))
        self.log.flush()
        if r.returncode != 0:
            print("\n".join(r.stdout.splitlines()[-20:]))
        return r.returncode == 0

    def boot(self, key):
        """Flash or reset the board and wait for the shell."""
        self.console.flush_input()
        self.asserts.clear()    # log of the board is cleared by restart
        start = len(self.console.out)
        if not self.command(key):
            return False, "'%s' command failed" % key

        if not self.console.wait_prompt(BOOT_TIMEOUT, start):
            return False, "shell prompt not found"

        self.console.read(float(self.cfg.get("board", "settle", fallback="3")))
        ok, out = self.console.run("uname -a")
        if not ok:
            return False, "shell does not respond"

        expected = self.cfg.get("board", "uname", fallback="")
        if expected not in out:
            return False, "unexpected system: %s" % out.strip()

        if CRASH.search(self.console.out[start:]):
            return False, "crash reported during boot"

        return True, ""

    # test which did not finish or crashed: board is restarted, so next tests are not affected
    def recover(self):
        ok, info = self.boot("reset")
        if not ok:
            raise OSError("board restart failed: " + info)

    def shell(self, commands):
        for cmd in commands:
            ok, out = self.console.run(cmd)
            if not ok or re.search(r"rror|No such|Usage|unknown command|ermission denied", out):
                lines = out.strip().splitlines()
                return "'%s' failed: %s" % (cmd, lines[-2] if len(lines) > 1 else "no response")
        return ""

    def test(self, name, cmd, timeout=DEFAULT_TIMEOUT, setup=()):
        if not self.selected(name):
            return

        error = self.shell(setup)
        if error:
            self.result(name, FAIL, error)
            self.recover()
            return

        start = time.time()
        ok, out = self.console.run(cmd, timeout)
        m = SUMMARY.search(out)

        if CRASH.search(out):
            self.result(name, FAIL, "crash")
        elif not ok:
            self.result(name, FAIL, "timeout")
        elif not m:
            self.result(name, FAIL, "no SUMMARY line")
        else:
            executed, passed, failed, skipped = (int(x) for x in m.groups())
            info = "executed: %d, passed: %d, failed: %d, skipped: %d (%.0f s)" % (
                executed, passed, failed, skipped, time.time() - start)
            self.result(name, PASS if failed == 0 and executed > 0 else FAIL, info)

        if not ok or CRASH.search(out):
            self.recover()
        else:
            self.console.run("cd /")

    # programs with overflowed stack must be terminated by the stack guard of the kernel (MPU,
    # __OS_STACK_GUARD_SIZE__), the system must work without restart
    def stack_guard_test(self):
        name = "kernel: stack guard"
        if not self.selected(name):
            return

        crash = re.compile(r"APP CRASH: 'stacktest' \[[^\]]*,STACKOVF,USR,")
        errors = []
        commands = ["stacktest %s%s" % (test, thread) for thread in ("", " thread")
                    for test in ("call", "fpu", "irq", "write")]

        for cmd in commands:
            before = len(crash.findall(self.console.run("dmesg")[1]))
            ok, _ = self.console.run(cmd)
            if not ok:
                errors.append("%s: no response" % cmd)
                break
            if len(crash.findall(self.console.run("dmesg")[1])) != before + 1:
                errors.append("%s: not detected or system restarted" % cmd)

        # assertions of the kernel reported by the exception handler (critical section in interrupt)
        self.new_asserts()
        self.result(name, FAIL if errors else PASS, ", ".join(errors) or "%d programs" % len(commands))

        if errors:
            self.recover()

    def mounted(self, path):
        _, out = self.console.run("df -d")
        return re.search(r"^%s$" % re.escape(path), out, re.MULTILINE) is not None

    def fstest(self, name, mount_point, feature=None):
        if not self.selected(name):
            return

        if feature and not self.feature(feature):
            self.result(name, SKIP, "feature '%s' disabled" % feature)
            return

        # without this check fstest would silently test the root file system
        if mount_point != "/" and not self.mounted(mount_point):
            self.result(name, FAIL, "%s is not mounted" % mount_point)
            return

        dir = mount_point.rstrip("/") + "/hil"
        self.console.run("mkdir " + dir)    # can exist after previous run
        self.test(name, "fstest", FSTEST_TIMEOUT, setup=("cd " + dir,))

    # counters of interrupts (__OS_MONITOR_IRQ__ of the kernel): system tick must be counted
    def irqstat_test(self):
        name = "kernel: irq statistics"
        if not self.selected(name):
            return

        ok, out = self.console.run("irqstat 2")
        m = re.search(r"^ *-1 +(?:[A-Za-z]\w* +)?(\d+) +(\d+)", out, re.MULTILINE)
        irqs = re.findall(r"^ *\d+ .* \d+ +\d+\s*$", out, re.MULTILINE)

        if not ok:
            self.result(name, FAIL, "timeout")
            self.recover()
        elif not m or int(m.group(2)) == 0 or not irqs:
            self.result(name, FAIL, "interrupts are not counted")
        else:
            self.result(name, PASS, "SysTick: %s/s, other active interrupts: %d" % (m.group(2), len(irqs)))

    def lua_test(self, name, feature, script):
        if not self.selected(name):
            return

        if not self.feature(feature):
            self.result(name, SKIP, "feature '%s' disabled" % feature)
            return

        dst = "/run/" + script
        if not self.console.upload(os.path.join(TESTS, script), dst):
            self.result(name, FAIL, "upload failed")
            self.recover()
            return

        self.test(name, "lua " + dst)

    # USB device (USBD driver): virtual serial port of the board connected to this PC
    def usb_test(self):
        name = "usb: serial port"
        if not self.selected(name):
            return

        if not self.feature("usb_device"):
            self.result(name, SKIP, "feature 'usb_device' disabled")
            return

        if not self.console.upload(os.path.join(ROOT, "sim-env", "tests", "usbd.lua"), "/run/usbd.lua"):
            self.result(name, FAIL, "upload failed")
            self.recover()
            return

        port = self.cfg.get("features", "usb_port", fallback="fs")
        setup = ("modprobe -i USBD 0 0 /dev/usbd -c port=%s,speed=%s,cdc=1,product=HIL,serial=%s" % (
                     port, "full" if self.cfg.get("features", "usb_speed", fallback="") == "12" else "high",
                     USB_SERIAL),
                 "modprobe -i USBD 0 1 /dev/ttyACM0")
        for cmd in setup:
            ok, out = self.console.run(cmd)
            if not ok or "initialized" not in out:
                self.result(name, FAIL, "driver not initialized (see dmesg in the log)")
                self.board_log("dmesg")
                return

        try:
            self.result(name, PASS, self.usb_transfer())
        except (AssertionError, OSError) as e:
            self.result(name, FAIL, str(e))
            self.board_log("dmesg")
            self.recover()
            return

        for minor in (1, 0):
            self.console.run("modprobe -r USBD 0 %d" % minor)

    # USB device: disks of mass storage read by this PC, disk 0 is ROMFS image of the board (compared
    # with the built image), disk 1 is SD card (feature sdcard, read only); then disk 0 is detached
    def usb_msc_test(self):
        name = "usb: mass storage"
        if not self.selected(name):
            return

        if not self.feature("usb_device"):
            self.result(name, SKIP, "feature 'usb_device' disabled")
            return

        disks = ["/dev/romfs"] + (["/dev/sd0"] if self.feature("sdcard") else [])
        port = self.cfg.get("features", "usb_port", fallback="fs")
        speed = "full" if self.cfg.get("features", "usb_speed", fallback="") == "12" else "high"
        # device 0 without node: /dev/usbd can exist (created by the serial port test)
        setup = ["modprobe -i USBD 0 0 -c port=%s,speed=%s,msc=%d,product=HIL,serial=%s" % (
                     port, speed, len(disks), USB_SERIAL)]
        setup += ["modprobe -i USBD 0 %d /dev/usbmsc%d -c file=%s,ro=1" % (33 + i, i, d) for i, d in enumerate(disks)]
        done = 0
        for cmd in setup:
            ok, out = self.console.run(cmd)
            if not ok or "initialized" not in out:
                self.result(name, FAIL, "driver not initialized (see dmesg in the log)")
                self.board_log("dmesg")
                break
            done += 1
        else:
            try:
                self.result(name, PASS, self.usb_msc_read(len(disks)))
            except (AssertionError, OSError) as e:
                self.result(name, FAIL, str(e))
                self.board_log("dmesg")

        for minor in reversed([0] + [33 + i for i in range(done - 1)]):
            self.console.run("modprobe -r USBD 0 %d" % minor)

    # USB host (USBH driver): pendrive connected to the board, data is read twice and compared,
    # optional write test (data of the pendrive is restored)
    def usb_host_test(self):
        name = "usb: host disk"
        if not self.selected(name):
            return

        if not self.feature("usb_host"):
            self.result(name, SKIP, "feature 'usb_host' disabled")
            return

        if not self.console.upload(os.path.join(ROOT, "sim-env", "tests", "usbh.lua"), "/run/usbh.lua"):
            self.result(name, FAIL, "upload failed")
            self.recover()
            return

        config = "port=" + self.cfg.get("features", "usb_host_port", fallback="hs")
        extra = self.cfg.get("features", "usb_host_config", fallback="").strip()
        if extra:
            config += "," + extra
        tests = [("read", self.cfg.getint("features", "usb_host_kib", fallback=8192))]
        write = self.cfg.getint("features", "usb_host_write_kib", fallback=0)
        if write:
            tests.append(("write", write))

        done = []
        try:
            for minor, args in ((0, "/dev/usbh -c " + config), (33, "/dev/usbdisk0")):
                ok, out = self.console.run("modprobe -i USBH 0 %d %s" % (minor, args))
                assert ok and "initialized" in out, "driver not initialized (see dmesg in the log)"
                done.insert(0, minor)

            end = time.time() + USB_TIMEOUT
            while True:
                ok, out = self.console.run("dmesg")
                m = re.findall(r"USBH: (.* \([0-9A-F]{4}:[0-9A-F]{4}\), (\w+) speed)", out)
                if m and re.search(r"USBH: disks: [1-9]", out):
                    break
                assert time.time() < end, "pendrive not found" + (
                    ": detected, but not configured" if "USBH: device detected" in out else "")

            info = [m[-1][0]]
            for cmd, kib in tests:
                ok, out = self.console.run("lua /run/usbh.lua %s /dev/usbdisk0 %d" % (cmd, kib), 60 + kib // 64)
                r = re.search(r"USBH %s: OK, (.*)" % cmd, out)
                assert ok and r, "%s: %s" % (cmd, out.strip()[-160:])
                info.append("%s %s" % (cmd, r.group(1).strip()))
            ok, out = self.console.run("dmesg")
            assert "restart of the port" not in out, "port restarted (see dmesg in the log)"
            self.result(name, PASS, "; ".join(info))
        except AssertionError as e:
            self.result(name, FAIL, str(e))
            self.board_log("dmesg")

        for minor in done:
            self.console.run("modprobe -r USBH 0 %d" % minor)

    # disks of the board found by the PC: {LUN: (block device, speed [Mbps])}
    @staticmethod
    def usb_disks():
        disks = {}
        for node in glob.glob("/sys/block/sd*"):
            scsi = os.path.realpath(os.path.join(node, "device"))
            # directory of USB device: SCSI device of new Linux kernels also has file "serial"
            dev = scsi
            while dev != "/" and not os.path.exists(os.path.join(dev, "idVendor")):
                dev = os.path.dirname(dev)
            try:
                with open(os.path.join(dev, "serial")) as f:
                    if f.read().strip() != USB_SERIAL:
                        continue
                with open(os.path.join(dev, "speed")) as f:
                    disks[int(os.path.basename(scsi).split(":")[-1])] = ("/dev/" + os.path.basename(node),
                                                                         f.read().strip())
            except (OSError, ValueError):
                pass
        return disks

    # size of disk of the PC in bytes (0: no medium or disk removed)
    @staticmethod
    def disk_size(dev):
        try:
            with open("/sys/block/%s/size" % os.path.basename(dev)) as f:
                return int(f.read()) * 512
        except (OSError, ValueError):
            return 0

    def usb_msc_read(self, count):
        end = time.time() + USB_TIMEOUT
        while True:
            disks = self.usb_disks()
            if len(disks) >= count and all(self.disk_size(d) for d, _ in disks.values()):
                break
            assert time.time() < end, "disks not found by the PC (%d of %d)" % (len(disks), count)
            self.console.read(0.2)

        self.note("PC: %s, %s Mbps" % (", ".join(disks[i][0] for i in sorted(disks)), disks[0][1]))
        for dev, _ in disks.values():
            assert os.access(dev, os.R_OK), "no permission to %s (udev rule, see projects/hil/README.md)" % dev

        # ROMFS image: the same as the built one
        images = glob.glob(os.path.join(self.build_dir, os.path.dirname(self.cfg.get("board", "hex")), "*-romfs",
                                        "romfs.bin"))
        with open(disks[0][0], "rb", buffering=0) as f:
            data = f.read(self.disk_size(disks[0][0]))
        info = ["romfs %.0f KiB" % (len(data) / 1024)]
        if len(images) == 1:
            image = images[0]
            with open(image, "rb") as f:
                ref = f.read()
            assert data[:len(ref)] == ref, "data of disk 0 differ from %s" % os.path.relpath(image, ROOT)
            info[0] += " (image the same)"

        # SD card: speed of read
        if count > 1:
            size = min(self.disk_size(disks[1][0]), self.cfg.getint("features", "usb_msc_kib", fallback=8192) * 1024)
            fd = os.open(disks[1][0], os.O_RDONLY)
            try:
                os.posix_fadvise(fd, 0, 0, os.POSIX_FADV_DONTNEED)  # data of the previous test is not cached
                t, n = time.time(), 0
                while n < size:
                    part = os.read(fd, min(1024 * 1024, size - n))
                    assert part, "end of disk 1 at %d bytes" % n
                    n += len(part)
                info.append("SD card %.0f KiB/s" % (n / 1024 / max(time.time() - t, 0.001)))
            finally:
                os.close(fd)

        # disk 0 detached: the PC sees removed medium
        ok, out = self.console.run("modprobe -c /dev/usbmsc0 file=")
        assert ok and "configured" in out, "disk 0 not detached"
        end = time.time() + USB_TIMEOUT
        while self.disk_size(disks[0][0]):
            assert time.time() < end, "the PC does not see removed medium of disk 0"
            self.console.read(0.2)

        return ", ".join(info) + ", medium removed"

    # serial port of the PC created for the board: (device, speed [Mbps])
    @staticmethod
    def usb_find():
        for node in glob.glob("/sys/class/tty/ttyACM*"):
            dev = os.path.dirname(os.path.realpath(os.path.join(node, "device")))
            try:
                with open(os.path.join(dev, "serial")) as f:
                    if f.read().strip() != USB_SERIAL:
                        continue
                with open(os.path.join(dev, "speed")) as f:
                    return "/dev/" + os.path.basename(node), f.read().strip()
            except OSError:
                pass
        return None

    def usb_transfer(self):
        end = time.time() + USB_TIMEOUT
        while not self.usb_find():
            assert time.time() < end, "device not found by the PC (cable, connector of the port)"
            self.console.read(0.1)

        dev, speed = self.usb_find()
        self.note("PC: %s, %s Mbps" % (dev, speed))
        expected = self.cfg.get("features", "usb_speed", fallback="")
        assert expected in ("", speed), "speed %s Mbps, expected %s Mbps" % (speed, expected)

        while not os.access(dev, os.R_OK | os.W_OK):
            assert time.time() < end, "no permission to %s" % dev
            time.sleep(0.1)

        fd = os.open(dev, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        try:
            fcntl.ioctl(fd, termios.TIOCEXCL)       # other programs (ModemManager) cannot use the port
            tty.setraw(fd)
            time.sleep(1)
            termios.tcflush(fd, termios.TCIOFLUSH)

            data = os.urandom(self.cfg.getint("features", "usb_size_kib", fallback=512) * 1024)
            start = len(self.console.out)
            self.console.write(("lua /run/usbd.lua echo /dev/ttyACM0 %d 4096\r" % len(data)).encode())
            self.console.read(1)

            sent, received = 0, bytearray()
            t = last = time.time()
            while len(received) < len(data):
                r, w, _ = select.select([fd], [fd] if sent < len(data) else [], [], 1)
                if r:
                    received += os.read(fd, 65536)
                    last = time.time()
                if w:
                    sent += os.write(fd, data[sent:sent + 4096])
                self.console.read(0)
                assert time.time() - last < USB_TIMEOUT, "sent %d, received %d of %d bytes" % (
                    sent, len(received), len(data))
            seconds = max(time.time() - t, 0.001)
            assert self.console.wait_prompt(USB_TIMEOUT, start), "program of the board does not finish"
            assert received == data, "data differ"
        finally:
            os.close(fd)

        return "%s Mbps, echo %.0f KiB, %.0f KiB/s in both directions" % (
            speed, len(data) / 1024, len(data) / 1024 / seconds)

    # output of board command in the log only (diagnostics)
    def board_log(self, cmd):
        self.console.log.write("\n[hiltest] board $ %s\n" % cmd)
        self.console.run(cmd)

    def network_test(self):
        name = "net: ping"
        if not self.selected(name):
            return

        ip = self.cfg.get("features", "ethernet_ip", fallback="").strip()
        if not ip:
            self.result(name, SKIP, "ethernet_ip not set")
            return

        if not shutil.which("ping"):
            self.result(name, SKIP, "ping program not found on host")
            return

        # PC -> board: small, the biggest not fragmented (1472), 2 and 3 fragments; all sizes are
        # executed and outputs of PC and board are logged, to localize the problem
        self.board_log("ifconfig")
        failed = []
        for size in (56, 1472, 1473, 4000):
            cmd = ["ping", "-c", "5", "-i", "0.2", "-W", "1", "-s", str(size), ip]
            r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
            self.console.log.write("\n[hiltest] PC $ %s\n%s" % (" ".join(cmd), r.stdout))
            if r.returncode != 0 or " 0% packet loss" not in r.stdout:
                loss = re.search(r"([\d.]+)% packet loss", r.stdout)
                failed.append("%d B: %s" % (size, loss.group(0) if loss else "ping error"))
        self.board_log("ifconfig")

        if failed:
            self.result(name, FAIL, ", ".join(failed))
            return

        self.result(name, PASS, ip)

    # TCP or UDP test, nc program of the board is the other side
    def socket_test(self, name, fn):
        if not self.selected(name):
            return

        ip = self.cfg.get("features", "ethernet_ip", fallback="").strip()
        if not ip:
            self.result(name, SKIP, "ethernet_ip not set")
            return

        start = len(self.console.out)
        try:
            status, info = PASS, fn(ip)
        except (OSError, AssertionError) as e:
            status, info = FAIL, str(e) or type(e).__name__

        # nc of the board finishes by own timeout
        idle = self.console.wait_prompt(NET_TIMEOUT, start)
        crash = CRASH.search(self.console.out[start:])
        self.result(name, status, info)

        if crash or not idle:
            self.recover()

    # start nc in background of this script (console is busy until nc finishes)
    def nc_start(self, args, ready=None):
        start = len(self.console.out)
        self.console.write(("nc %s\r" % args).encode())
        if ready:
            ok = self.console.read(NET_TIMEOUT, lambda: ready in self.console.out[start:])
            assert ok, "nc of the board not ready (see log)"
        else:
            self.console.read(1)
        return start

    def nc_wait(self, start):
        assert self.console.wait_prompt(NET_TIMEOUT, start), "nc of the board does not finish"

    # PC -> board (file) -> PC, both directions are verified by comparison of data
    def tcp_transfer(self, ip):
        data = os.urandom(self.cfg.getint("features", "net_size_kib", fallback=1024) * 1024)

        start = self.nc_start("-v -l -w 10 -o /run/hil.bin %d" % TCP_RX_PORT, "listening on")
        self.note("PC: TCP connect %s:%d, send %d bytes" % (ip, TCP_RX_PORT, len(data)))
        t = time.time()
        with socket.create_connection((ip, TCP_RX_PORT), NET_TIMEOUT) as s:
            s.sendall(data)
            s.shutdown(socket.SHUT_WR)
            while s.recv(65536):    # the board closes connection after all data
                pass
        rx_time = max(time.time() - t, 0.001)
        self.nc_wait(start)

        start = self.nc_start("-v -l -h -w 10 -f /run/hil.bin %d" % TCP_TX_PORT, "listening on")
        self.note("PC: TCP connect %s:%d, receive" % (ip, TCP_TX_PORT))
        t = time.time()
        received = bytearray()
        with socket.create_connection((ip, TCP_TX_PORT), NET_TIMEOUT) as s:
            while True:
                chunk = s.recv(65536)
                if not chunk:
                    break
                received += chunk
        tx_time = max(time.time() - t, 0.001)
        self.note("PC: TCP received %d bytes" % len(received))
        self.nc_wait(start)
        self.console.run("rm /run/hil.bin")

        assert len(received) == len(data), "received %d of %d bytes" % (len(received), len(data))
        assert received == data, "data differ"
        kib = len(data) / 1024
        info = "%.0f KiB, board rx %.0f KiB/s, tx %.0f KiB/s" % (kib, kib / rx_time, kib / tx_time)
        # lost frames are repeated by TCP, so they are visible only as low speed
        for key, speed in (("net_min_rx_kib", kib / rx_time), ("net_min_tx_kib", kib / tx_time)):
            limit = self.cfg.getint("features", key, fallback=0)
            assert speed >= limit, "%s; slower than %s = %d" % (info, key, limit)
        return info

    # PC -> board (file) -> PC, UDP: the board stores datagrams separated by new line
    def udp_transfer(self, ip):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect((ip, UDP_PORT))
            pc_ip = s.getsockname()[0]

        datagrams = [os.urandom(UDP_SIZE) for _ in range(UDP_COUNT)]
        expected = b"".join(d + b"\n" for d in datagrams)

        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.bind((pc_ip, UDP_PORT))
            s.settimeout(NET_TIMEOUT / 2)

            start = self.nc_start("-u -l -w 5 -c %d -o /run/hil.bin %d" % (UDP_COUNT, UDP_PORT))
            self.note("PC: UDP send %d datagrams from %s to %s:%d" % (UDP_COUNT, pc_ip, ip, UDP_PORT))
            for d in datagrams:
                s.sendto(d, (ip, UDP_PORT))
                time.sleep(0.02)
            self.nc_wait(start)

            # the same ports in both directions: firewall of PC passes the answer
            start = self.nc_start("-u -l -w 0 -f /run/hil.bin %s %d" % (pc_ip, UDP_PORT))
            received = bytearray()
            try:
                while len(received) < len(expected):
                    received += s.recvfrom(65536)[0]
            except socket.timeout:
                pass
            self.note("PC: UDP received %d of %d bytes" % (len(received), len(expected)))
            self.nc_wait(start)

        self.console.run("rm /run/hil.bin")
        assert len(received) == len(expected), "received %d of %d bytes" % (len(received), len(expected))
        assert received == expected, "data differ"
        return "%d datagrams of %d bytes in both directions" % (UDP_COUNT, UDP_SIZE)

    # counters of the Ethernet driver
    def eth_dropped(self):
        ok, out = self.console.run("ethstat /dev/eth")
        m = re.search(r"RX packets: \d+, (\d+) dropped", out)
        return int(m.group(1)) if ok and m else None

    def dmesg(self):
        ok, out = self.console.run("dmesg")
        assert ok, "board does not respond"
        return out

    # simultaneous download, upload (FTP) and ping of fragmented packets
    def ftp_load(self):
        name = "net: ftp load"
        if not self.selected(name):
            return

        ip = self.cfg.get("features", "ethernet_ip", fallback="").strip()
        user = self.cfg.get("features", "ftp_user", fallback="").strip()
        password = os.environ.get("HIL_FTP_PASSWORD") or self.cfg.get("features", "ftp_password", fallback="").strip()
        if not (ip and user and password):
            self.result(name, SKIP, "ethernet_ip, ftp_user or ftp_password not set")
            return

        try:
            self.result(name, PASS, self.ftp_transfers(ip, user, password))
        except (OSError, AssertionError, ftplib.Error, EOFError) as e:
            self.result(name, FAIL, str(e) or type(e).__name__)

        self.recover()  # stops ftpd

    def ftp_transfers(self, ip, user, password):
        duration = self.cfg.getint("features", "net_load_time", fallback=30)

        os.makedirs(LOG_DIR, exist_ok=True)
        conf = os.path.join(LOG_DIR, "ftpd.conf")
        with open(conf, "w") as f:
            f.write('root-dir = "/run"\nport = %d\npasv-port = %d\n' % (FTP_PORT, FTP_PASV_PORT))
        assert self.console.upload(conf, "/run/hil-ftpd.conf"), "upload of ftpd configuration failed"
        assert self.console.run("ftpd --config=/run/hil-ftpd.conf &")[0], "ftpd not started"
        time.sleep(1)

        dropped = self.eth_dropped()

        def session():
            ftp = ftplib.FTP()
            ftp.connect(ip, FTP_PORT, NET_TIMEOUT)
            ftp.login(user, password)
            return ftp

        def download(ftp, path):
            received = io.BytesIO()
            ftp.retrbinary("RETR " + path, received.write)
            return received.getvalue()

        down_data = os.urandom(LOAD_FILE_KIB * 1024)
        up_data = os.urandom(LOAD_FILE_KIB * 1024)
        count = {"down": 0, "up": 0}
        used = {"down": 0.001, "up": 0.001}
        errors = []

        def worker(direction, ftp, transfer):
            end = time.time() + duration
            try:
                while time.time() < end and not errors:
                    t = time.time()
                    transfer(ftp)
                    used[direction] += time.time() - t
                    count[direction] += 1
            except (OSError, AssertionError, ftplib.Error, EOFError) as e:
                errors.append("%s: %s" % (direction, str(e) or type(e).__name__))

        def get(ftp):
            data = download(ftp, "/hil-down.bin")
            assert data == down_data, "data differ (%d bytes)" % len(data)

        def put(ftp):
            ftp.storbinary("STOR /hil-up.bin", io.BytesIO(up_data))

        down, up = session(), session()
        down.storbinary("STOR /hil-down.bin", io.BytesIO(down_data))

        ping = None
        if shutil.which("ping"):
            ping = subprocess.Popen(["ping", "-i", "0.2", "-s", str(LOAD_PING_SIZE), "-w", str(duration), ip],
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")

        self.note("PC: FTP download and upload of %d KiB files for %d s" % (LOAD_FILE_KIB, duration))
        threads = [threading.Thread(target=worker, args=("down", down, get)),
                   threading.Thread(target=worker, args=("up", up, put))]
        for t in threads:
            t.start()
        for t in threads:
            t.join()

        ping_out = ping.communicate(timeout=duration + NET_TIMEOUT)[0] if ping else ""
        self.note("PC: %d downloads, %d uploads\n%s" % (count["down"], count["up"], ping_out))
        assert not errors, "; ".join(errors)

        assert download(up, "/hil-up.bin") == up_data, "uploaded data differ"
        for ftp, path in ((down, "/hil-down.bin"), (up, "/hil-up.bin")):
            ftp.delete(path)
            ftp.quit()

        info = "%d s, board tx %.0f KiB/s, rx %.0f KiB/s" % (duration, count["down"] * LOAD_FILE_KIB / used["down"],
                                                           count["up"] * LOAD_FILE_KIB / used["up"])

        after = self.eth_dropped()
        if dropped is not None and after is not None:
            info += ", %d frames dropped" % (after - dropped)

        if ping:
            m = re.search(r"(\d+) packets transmitted, (\d+) received", ping_out)
            assert m, "no ping statistics"
            sent, received = int(m.group(1)), int(m.group(2))
            info += ", ping %d/%d" % (received, sent)
            assert sent and (sent - received) * 100 <= sent * LOAD_PING_MAX_LOSS, "ping lost: " + info

        assert "TX error" not in self.dmesg(), "TX error of the driver (see dmesg)"
        return info

    # removed interface is added again by netmgr, which stops and starts the Ethernet driver
    def restart_transfer(self, ip):
        starts = self.dmesg().count("start success")

        ok, out = self.console.run("ifconfig inet rm")
        assert ok and "busy" not in out.lower(), "interface not removed"

        end = time.time() + 2 * NET_TIMEOUT
        while True:
            time.sleep(2)
            ok, out = self.console.run("ifconfig inet")
            if ok and re.search(r"Status\s*:\s*(STATIC IP|DHCP(?! CONFIGURING))", out):
                break
            assert time.time() < end, "network not restored"

        assert self.dmesg().count("start success") > starts, "driver was not restarted"
        info = self.tcp_transfer(ip)
        assert "TX error" not in self.dmesg(), "TX error of the driver (see dmesg)"
        return info

    # service manager initsys (boards started by initsys): no failed unit after boot, reboot by the
    # service manager stops services, unmounts file systems (data written before reboot on the SD
    # card is read after it) and the system starts again
    def initsys_test(self):
        units, reboot = "initsys: units", "initsys: reboot"
        if not (self.selected(units) or self.selected(reboot)):
            return

        ok, out = self.console.run("initctl status")
        if not ok or "not running" in out or not re.search(r"\b(active|failed|skipped)\b", out):
            for name in (units, reboot):
                if self.selected(name):
                    self.result(name, SKIP, "board does not use initsys")
            return

        if self.selected(units):
            states = re.findall(r"^(\S+\.(?:driver|mount|service))\s+(\w+)", out, re.MULTILINE)
            failed = [unit for unit, state in states if state == "failed"]
            count = {s: sum(1 for _, st in states if st == s) for s in ("active", "skipped", "inactive")}
            info = "%d active, %d skipped, %d inactive" % (count["active"], count["skipped"], count["inactive"])
            if failed:
                self.result(units, FAIL, "failed: %s" % ", ".join(failed))
            else:
                self.result(units, PASS if states else FAIL, info if states else "no units")

        if self.selected(reboot):
            stamp = "hil-%d" % int(time.time())
            if self.feature("sdcard"):
                self.console.run("echo %s > /mnt/hil-reboot.txt" % stamp)

            self.console.flush_input()
            self.asserts.clear()    # log of the board is cleared by restart
            start = len(self.console.out)
            self.console.write(b"reboot\r")
            # prompt can be printed while services are stopped: welcome line of the next start first
            ok = self.console.read(BOOT_TIMEOUT, lambda: "Welcome to " in self.console.out[start:])
            ok = ok and self.console.wait_prompt(BOOT_TIMEOUT, self.console.out.rindex("Welcome to "))
            out = self.console.out[start:]
            errors = []
            if not ok:
                errors.append("shell prompt not found after reboot")
            else:
                self.console.read(float(self.cfg.get("board", "settle", fallback="3")))
                if "going to reboot" not in out:
                    errors.append("reboot not handled by initsys")
                if "not unmounted" in out:
                    errors.append("file system not unmounted")
                if "cannot stop" in out:
                    errors.append("service not stopped")
                if CRASH.search(out):
                    errors.append("crash reported")
                if self.feature("sdcard"):
                    _, data = self.console.run("cat /mnt/hil-reboot.txt")
                    self.console.run("rm /mnt/hil-reboot.txt")
                    if stamp not in data:
                        errors.append("data written to SD card before reboot lost")

            self.result(reboot, FAIL if errors else PASS, ", ".join(errors))
            if not ok:
                self.recover()

    def tests(self):
        self.test("udstest", "udstest", 300)
        self.test("perf: stress", "perf" if self.args.perf else "perf -s", PERF_TIMEOUT)
        self.stack_guard_test()
        self.fstest("fstest: ramfs", "/")
        self.fstest("fstest: sd fatfs", "/mnt/", "sdcard")
        self.fstest("fstest: sd flatfs", "/tmp/", "sd_flatfs")
        self.network_test()
        self.socket_test("net: tcp", self.tcp_transfer)
        self.socket_test("net: udp", self.udp_transfer)
        self.ftp_load()
        self.socket_test("net: restart", self.restart_transfer)
        self.usb_test()
        self.usb_msc_test()
        self.usb_host_test()
        self.irqstat_test()
        self.lua_test("i2c: ds2482+ds18b20", "ds18b20", "ds2482.lua")
        self.lua_test("spi: mcp23s17", "mcp23s17", "mcp23s17.lua")
        self.initsys_test()     # last: board is restarted

    # table of all tests, on the terminal and at the end of the log file
    def summary(self):
        count = {s: sum(1 for r in self.results if r[1] == s) for s in (PASS, FAIL, SKIP)}
        lines = ["", "=" * 78, "SUMMARY", "=" * 78]
        lines += [("%-6s %-26s %s" % (status, name, info)).rstrip() for name, status, info in self.results]
        lines += ["-" * 78, "%d passed, %d failed, %d skipped" % (count[PASS], count[FAIL], count[SKIP])]
        failed = [name for name, status, _ in self.results if status == FAIL]
        if failed:
            lines.append("FAILED: %s" % ", ".join(failed))
        text = "\n".join(lines)
        print(text, flush=True)
        self.log.write("\n%s\n" % text)
        return count[FAIL]

    def execute(self):
        log_dir = LOG_DIR
        os.makedirs(log_dir, exist_ok=True)
        log_path = os.path.join(log_dir, time.strftime("%Y%m%d-%H%M%S.log"))

        with open(log_path, "w") as log:
            self.log = log
            try:
                if not (self.args.no_build or self.args.no_flash) and self.cfg.get("board", "build", fallback=""):
                    self.copy_workspace()
                    if not self.command("build"):
                        raise OSError("build failed")

                if not self.args.no_flash and not os.path.isfile(self.hex_path()):
                    raise OSError("%s not found" % os.path.relpath(self.hex_path(), ROOT))

                port = self.args.port or self.cfg.get("board", "serial")
                self.console = Console(port, self.cfg.getint("board", "baud"), log, self.args.verbose)

                ok, info = self.boot("reset" if self.args.no_flash else "flash")
                self.result("boot", PASS if ok else FAIL, info)
                if ok:
                    self.tests()
            except (OSError, ValueError, termios.error) as e:
                self.result("setup", FAIL, str(e))
                self.summary()
                print("log: %s" % log_path)
                return 2

            failed = self.summary()

        print("log: %s" % log_path)
        return 1 if failed else 0


def main():
    p = argparse.ArgumentParser(description="dnx RTOS tests on a real board.")
    p.add_argument("config", help="board configuration, e.g. projects/hil/stm32h747i-disc1.ini")
    p.add_argument("filter", nargs="?", help="run only tests whose name contains this text")
    p.add_argument("--port", help="serial port (overrides the configuration)")
    p.add_argument("--no-build", action="store_true", help="flash the existing file without building")
    p.add_argument("--no-flash", action="store_true", help="only restart the board (without building)")
    p.add_argument("--perf", action="store_true", help="also performance measurements")
    p.add_argument("-v", "--verbose", action="store_true", help="show console output")
    args = p.parse_args()

    cfg = configparser.ConfigParser(inline_comment_prefixes=("#",), interpolation=None)
    if not cfg.read(args.config):
        p.error("cannot read " + args.config)

    sys.exit(Runner(args, cfg).execute())


if __name__ == "__main__":
    main()
