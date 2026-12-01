#!/usr/bin/env python3
# ==================================================================================================
# @file   hiltest.py
#
# @author Daniel Zorychta
#
# @brief  Automatic tests of dnx RTOS on a real board (hardware in the loop). The project is built, the board is flashed
#         and restarted by the debug probe, commands are executed in the dsh shell of the serial
#         console and SUMMARY lines of test programs are checked. See tools/hil/README.md.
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
import os
import re
import select
import shutil
import socket
import subprocess
import sys
import termios
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TESTS = os.path.join(ROOT, "tools", "hil", "tests")

BOOT_TIMEOUT = 60
DEFAULT_TIMEOUT = 60
FSTEST_TIMEOUT = 900
PERF_TIMEOUT = 900
QUIET_TIME = 0.5

TCP_RX_PORT, TCP_TX_PORT, UDP_PORT = 5000, 5001, 5002
NET_TIMEOUT = 20        # seconds, socket of PC
UDP_COUNT = 20          # datagrams
UDP_SIZE = 1024         # buffer size of the nc program

ANSI_ESCAPE = re.compile(rb"\x1b\[[0-9;?]*[a-zA-Z]|\x1b[78]")
ANSI_INCOMPLETE = re.compile(rb"\x1b(\[[0-9;?]*)?$")
SUMMARY = re.compile(r"SUMMARY:\s*executed:\s*(\d+),\s*passed:\s*(\d+),\s*failed:\s*(\d+),\s*skipped:\s*(\d+)")
CRASH = re.compile(r"APP CRASH|KERNEL PANIC")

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

    def result(self, name, status, info=""):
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

    def command(self, key):
        """Run a host command of the board configuration."""
        # absolute path: openocd of the Docker image changes its working directory
        cmd = self.cfg.get("board", key).format(hex=os.path.join(ROOT, self.cfg.get("board", "hex")))
        print("$ %s" % cmd, flush=True)
        r = subprocess.run(cmd, shell=True, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                           errors="replace")
        self.log.write("\n[hiltest] $ %s\n%s" % (cmd, r.stdout))
        self.log.flush()
        if r.returncode != 0:
            print("\n".join(r.stdout.splitlines()[-20:]))
        return r.returncode == 0

    def boot(self, key):
        """Flash or reset the board and wait for the shell."""
        self.console.flush_input()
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
            self.result(name, PASS, fn(ip))
        except (OSError, AssertionError) as e:
            self.result(name, FAIL, str(e) or type(e).__name__)

        out = self.console.out[start:]
        # nc of the board finishes by own timeout
        if CRASH.search(out) or not self.console.wait_prompt(NET_TIMEOUT, start):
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
        return "%.0f KiB, board rx %.0f KiB/s, tx %.0f KiB/s" % (kib, kib / rx_time, kib / tx_time)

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

    def tests(self):
        self.test("udstest", "udstest", 300)
        self.test("perf: stress", "perf" if self.args.perf else "perf -s", PERF_TIMEOUT)
        self.fstest("fstest: ramfs", "/")
        self.fstest("fstest: sd fatfs", "/mnt/", "sdcard")
        self.fstest("fstest: sd flatfs", "/tmp/", "sd_flatfs")
        self.network_test()
        self.socket_test("net: tcp", self.tcp_transfer)
        self.socket_test("net: udp", self.udp_transfer)
        self.lua_test("i2c: ds2482+ds18b20", "ds18b20", "ds2482.lua")
        self.lua_test("spi: mcp23s17", "mcp23s17", "mcp23s17.lua")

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
        # not in build/: it is removed by "make clean" of the build command
        log_dir = os.path.join(ROOT, "hil-logs")
        os.makedirs(log_dir, exist_ok=True)
        log_path = os.path.join(log_dir, time.strftime("%Y%m%d-%H%M%S.log"))

        with open(log_path, "w") as log:
            self.log = log
            try:
                if not (self.args.no_build or self.args.no_flash) and self.cfg.get("board", "build", fallback=""):
                    if not self.command("build"):
                        raise OSError("build failed")

                if not self.args.no_flash and not os.path.isfile(os.path.join(ROOT, self.cfg.get("board", "hex"))):
                    raise OSError("%s not found" % self.cfg.get("board", "hex"))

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
    p.add_argument("config", help="board configuration, e.g. tools/hil/stm32h747i-disc1.ini")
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
