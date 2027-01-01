#!/usr/bin/env python3
# ==================================================================================================
# @file   initcheck.py
#
# @author Daniel Zorychta
#
# @brief  Check of the start configuration of service manager initsys on PC.
#
#         Two parts are checked:
#           - arguments of the first program (__OS_INIT_PROG__ of kernel configuration): program
#             initsys in the appset, options of the early stage (--driver, --gpio, --console,
#             --romfs) and of the service manager (-d/--units, -q/--quiet), drivers known by the kernel
#             and enabled in the configuration, nodes of the console and of files in driver
#             configurations (e.g. input_file of TTY) created by earlier drivers,
#           - unit files: modules of driver units known and enabled in the configuration, units
#             checked by "initsys --check" executed in the POSIX simulator (the same
#             code as on the board), the directory is mounted by hostfs. Requires the simulator
#             (make build-sim), skipped by option --no-sim. Units directory of the board in /etc
#             (option --units of initsys, default /etc/init) is found in the ROMFS directory
#             (--romfs-dir), other directory has to be selected by option --units of this script.
#             The directory cannot be excluded from the image (__ROMFS_EXCLUDE_LIST__ of configuration
#             app-romfs when kernel configuration is app-kernel).
#
#         The project is selected by option --project (directory projects/<name>, default
#         example, PROJECT of environment): kernel configuration config/app-kernel, appset
#         appset/app and ROMFS romfs/app of the project, simulator build/<name>/dnx-sim. Other
#         configuration is selected by options --config (kernel configuration), --appset and
#         --romfs-dir, e.g.:
#             tools/initcheck.py --project controller --config f7-app-kernel
#         Paths are relative to the current directory or to the workspace, --config can be a
#         name of directory in config/ of the project. A BSP file is checked without import by
#         option --bsp (configuration of the file selected by --config, default app-kernel), e.g.
#         the tests on a real board:
#             tools/initcheck.py --project hil --bsp projects/hil/bsp/stm32h747i-disc1.bsp
#
#         Exit status: 0 - no errors (warnings are allowed), 1 - errors.
#
# Usage:  tools/initcheck.py [--project example] [--config app-kernel] [--appset <dir>]
#                            [--romfs-dir <dir>] [--units <directory>] [--init "<command line>"]
#                            [--sim build/<project>/dnx-sim] [--rom build/<project>/sim-romfs.bin]
#                            [--no-sim]
# ==================================================================================================
import argparse
import importlib.util
import os
import re
import shlex
import sys
import tempfile

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
WORKSPACE = os.path.dirname(TOOLS_DIR)

GPIO_PORTS_MAX = 32  # the same as in packages/dnx/apps/initsys/initsys.c
DRIVER_SPEC_LEN = 128
DEFAULT_ROMFS = "memory_address=0x08080000,block_size=0x80000,access=rdonly"
SIM_TIMEOUT = 30


class Report:
    def __init__(self):
        self.errors = 0
        self.warnings = 0
        self.not_initsys = False

    def error(self, text):
        self.errors += 1
        print("ERROR:   " + text)

    def warning(self, text):
        self.warnings += 1
        print("WARNING: " + text)

    def info(self, text):
        print("         " + text)


# --------------------------------------------------------------------------------------------------
# kernel configuration
# --------------------------------------------------------------------------------------------------
def read_flags(path):
    flags = {}
    try:
        with open(path) as f:
            for line in f:
                m = re.match(r'\s*#define\s+(__\w+__)\s+(.*?)\s*$', line)
                if m:
                    flags[m.group(1)] = m.group(2)
    except OSError:
        pass
    return flags


def read_bsp_flags(path, config, rel):
    # flags of file config/<config>/<rel> in BSP file (e.g. ["__OS_INIT_PROG__"]="\"initd\"";)
    flags = {}
    section = None
    key = "config/%s/%s" % (config, rel)
    try:
        with open(path) as f:
            for line in f:
                m = re.match(r'\s*\["([^"]+)"\]=\{', line)
                if m:
                    section = m.group(1)
                    continue
                m = re.match(r'\s*\["(__\w+__)"\]="((?:[^"\\]|\\.)*)";', line)
                if m and section == key:
                    flags[m.group(1)] = re.sub(r'\\(.)', r'\1', m.group(2))
    except OSError:
        pass
    return flags


def config_flags(args, rel):
    if args.bsp:
        return read_bsp_flags(args.bsp, os.path.basename(args.config), rel)
    return read_flags(os.path.join(args.config, rel))


def c_string(value):
    m = re.fullmatch(r'"((?:[^"\\]|\\.)*)"', value)
    if not m:
        return None
    return re.sub(r'\\(.)', r'\1', m.group(1))


# --------------------------------------------------------------------------------------------------
# --driver <module>[:<major>[:<minor>[:<node>[:<config>]]]] (the same rules as parse_driver())
# --------------------------------------------------------------------------------------------------
def number(text, maximum):
    try:
        n = int(text, 0)
    except ValueError:
        return None
    return n if 0 <= n <= maximum else None


def parse_driver(spec):
    if len(spec) >= DRIVER_SPEC_LEN:
        return None

    fields = spec.split(":", 4)
    fields += [""] * (5 - len(fields))
    module, major, minor, node, config = fields

    if not module:
        return None

    major = number(major, 255) if major else 0
    minor = number(minor, 255) if minor else 0
    if major is None or minor is None:
        return None

    return {"module": module, "major": major, "minor": minor, "node": node or None, "config": config or None}


def config_files(config):
    # values of configuration which are files of devices (e.g. input_file=/dev/ttyS0)
    files = []
    for item in (config or "").split(","):
        key, _, value = item.partition("=")
        if value.startswith("/dev/"):
            files.append((key.strip(), value.strip()))
    return files


# --------------------------------------------------------------------------------------------------
# check of __OS_INIT_PROG__
# --------------------------------------------------------------------------------------------------
def check_arguments(args, rep):
    print("== arguments of the first program")

    if args.init is not None:
        cmdline = args.init
    else:
        flags = config_flags(args, "os/os_flags.h")
        value = flags.get("__OS_INIT_PROG__")
        if value is None:
            rep.error("%s: __OS_INIT_PROG__ not found (not a kernel configuration?)"
                      % (args.bsp or os.path.join(args.config, "os", "os_flags.h")))
            return None
        cmdline = c_string(value)
        if cmdline is None:
            rep.error("__OS_INIT_PROG__ is not a string: %s" % value)
            return None

    rep.info("__OS_INIT_PROG__ = \"%s\"" % cmdline)

    try:
        argv = shlex.split(cmdline)
    except ValueError as e:
        rep.error("command line: %s" % e)
        return None

    if not argv:
        rep.error("empty command line")
        return None

    if os.path.basename(argv[0]) != "initsys":
        rep.warning("first program is '%s', not initsys: arguments and units are not checked" % argv[0])
        rep.not_initsys = True
        return None

    program = os.path.join(args.appset, "programs", "initsys")
    if not os.path.exists(program) and not os.path.exists(program + ".mk"):
        rep.error("program initsys is not in the appset %s" % args.appset)

    arch = config_flags(args, "arch/arch_flags.h")
    drivers_dir = os.path.join(WORKSPACE, "kernel", "src", "drivers")

    def check_module(module, option):
        if not os.path.isdir(os.path.join(drivers_dir, module.lower())):
            rep.error("%s: unknown driver %s" % (option, module))
        elif arch.get("__ENABLE_%s__" % module.upper()) != "_YES_":
            rep.error("%s: driver %s is disabled in %s (__ENABLE_%s__)"
                      % (option, module, args.bsp or args.config, module.upper()))

    nodes = {}       # node -> option which created it
    instances = set()
    console = None
    romfs = None
    units_dir = "/etc/init"

    i = 1
    while i < len(argv):
        arg = argv[i]
        value = argv[i + 1] if i + 1 < len(argv) else None

        if arg in ("--driver", "--gpio", "--console", "--romfs", "-d", "--units") and value is None:
            rep.error("%s: missing value (argument is ignored by initsys)" % arg)
            break

        if arg == "--driver":
            option = "--driver %s" % value
            drv = parse_driver(value)
            if drv is None:
                rep.error("%s: invalid value (format <module>[:<major>[:<minor>[:<node>[:<config>]]]], "
                          "numbers 0..255)" % option)
            else:
                check_module(drv["module"], option)

                terminals = tty_terminals(args) if drv["module"].upper() == "TTY" else None
                if terminals is not None and drv["minor"] >= terminals:
                    rep.error("%s: TTY minor %d, configuration has %d terminals (__TTY_NUMBER_OF_TERM__)"
                              % (option, drv["minor"], terminals))

                key = (drv["module"], drv["major"], drv["minor"])
                if key in instances:
                    rep.error("%s: driver %s:%d:%d initialized again" % ((option,) + key))
                instances.add(key)

                for name, path in config_files(drv["config"]):
                    if path not in nodes:
                        rep.warning("%s: %s=%s is not a node of earlier --driver" % (option, name, path))

                if drv["node"]:
                    if drv["node"] in nodes:
                        rep.error("%s: node %s created also by %s" % (option, drv["node"], nodes[drv["node"]]))
                    nodes[drv["node"]] = option
            i += 2

        elif arg == "--gpio":
            ports = number(value, GPIO_PORTS_MAX)
            if ports is None:
                rep.error("--gpio %s: invalid value (0..%d)" % (value, GPIO_PORTS_MAX))
            elif ports > 0:
                check_module("GPIO", "--gpio")
                for port in range(ports):
                    key = ("GPIO", port, 0)
                    if key in instances:
                        rep.error("--gpio: driver GPIO:%d:0 initialized again" % port)
                    instances.add(key)
                if "/dev/gpio" in nodes:
                    rep.error("--gpio: node /dev/gpio created also by %s" % nodes["/dev/gpio"])
                nodes["/dev/gpio"] = "--gpio"
            i += 2

        elif arg == "--console":
            console = value
            i += 2

        elif arg == "--romfs":
            romfs = value
            i += 2

        elif arg in ("-d", "--units"):
            units_dir = value
            i += 2

        elif arg in ("-q", "--quiet"):
            i += 1

        elif arg == "--check":
            rep.error("--check: initsys only checks units and finishes, system is not started")
            i += 1

        else:
            rep.error("%s: unknown option (initsys prints usage and finishes)" % arg)
            i += 1

    # console is opened after all drivers
    if console is None:
        rep.warning("no --console: messages are not printed, no emergency shell")
    elif console not in nodes:
        rep.warning("--console %s: not a node of --driver" % console)
    else:
        rep.info("console: %s (%s)" % (console, nodes[console]))

    # ROMFS of /etc
    check_module("MEMBLOCK", "--romfs")
    if romfs is None:
        rep.info("ROMFS: default %s" % DEFAULT_ROMFS)
        romfs = DEFAULT_ROMFS
    keys = dict(item.partition("=")[::2] for item in romfs.split(","))
    for key in ("memory_address", "block_size"):
        if number(keys.get(key, ""), 0xFFFFFFFF) is None:
            rep.error("--romfs: missing or invalid %s" % key)
    if keys.get("access") != "rdonly":
        rep.warning("--romfs: access=rdonly expected")

    rep.info("units directory: %s" % units_dir)
    return units_dir


# --------------------------------------------------------------------------------------------------
# check of unit files in the simulator
# --------------------------------------------------------------------------------------------------
def tty_terminals(args):
    # number of terminals of TTY driver (minor numbers 0..n-1)
    value = config_flags(args, "arch/noarch/tty_flags.h").get("__TTY_NUMBER_OF_TERM__")
    return number(value, 255) if value else None


def check_unit_drivers(args, rep):
    # modules of driver units known by the kernel and enabled in the configuration (the simulator
    # has other configuration)
    arch = config_flags(args, "arch/arch_flags.h")
    drivers_dir = os.path.join(WORKSPACE, "kernel", "src", "drivers")

    for name in sorted(os.listdir(args.units)):
        if not name.endswith(".driver"):
            continue
        keys = {}
        with open(os.path.join(args.units, name)) as f:
            for line in f:
                key, _, value = line.partition("=")
                keys[key.strip()] = value.strip()
        module = keys.get("module")
        if not module:
            continue
        terminals = tty_terminals(args) if module.upper() == "TTY" else None
        minor = number(keys.get("minor", "0"), 255)
        if terminals is not None and minor is not None and minor >= terminals:
            rep.error("%s: TTY minor %d, configuration has %d terminals (__TTY_NUMBER_OF_TERM__)"
                      % (name, minor, terminals))
        if not os.path.isdir(os.path.join(drivers_dir, module.lower())):
            rep.error("%s: unknown driver %s" % (name, module))
        elif arch.get("__ENABLE_%s__" % module.upper()) != "_YES_":
            rep.error("%s: driver %s is disabled in %s (__ENABLE_%s__)"
                      % (name, module, args.bsp or args.config, module.upper()))


def check_excluded_units(args, rep):
    # files of units directory excluded from the image (__ROMFS_EXCLUDE_LIST__, mkfpkg.py -x): configuration
    # of ROMFS has the name of kernel configuration: app-kernel -> app-romfs
    rel = os.path.relpath(args.units, args.romfs_dir)
    if rel.split(os.sep)[0] == os.pardir or not args.config.endswith("kernel"):
        return

    config = args.config[:-len("kernel")] + "romfs"
    if args.bsp:
        flags = read_bsp_flags(args.bsp, os.path.basename(config), "config.h")
    else:
        flags = read_flags(os.path.join(config, "config.h"))

    spec = c_string(flags.get("__ROMFS_EXCLUDE_LIST__", '""'))
    if not spec:
        return

    tool = os.path.join(WORKSPACE, "kernel", "tools", "mkfpkg.py")
    loader = importlib.util.spec_from_file_location("mkfpkg", tool)
    mkfpkg = importlib.util.module_from_spec(loader)
    loader.loader.exec_module(mkfpkg)

    patterns = mkfpkg.parse_exclude_list(spec)
    files = sorted(name for name in os.listdir(args.units) if os.path.isfile(os.path.join(args.units, name)))
    excluded = [name for name in files
                if mkfpkg.is_excluded(os.path.join(rel, name).replace(os.sep, "/"), patterns)]

    if files and len(excluded) == len(files):
        rep.error("units directory %s is not in the ROMFS image: __ROMFS_EXCLUDE_LIST__ \"%s\"" % (rel, spec))
    elif excluded:
        rep.warning("files of units directory %s are not in the ROMFS image (__ROMFS_EXCLUDE_LIST__ \"%s\"): %s"
                    % (rel, spec, ", ".join(excluded)))


def check_units(args, units_dir, rep):
    # directory of the board in /etc is a directory of app-romfs
    if args.units is None:
        if units_dir is None:
            units_dir = "/etc/init"
        if units_dir == "/etc" or units_dir.startswith("/etc/"):
            args.units = os.path.join(args.romfs_dir, units_dir[len("/etc/"):])
        else:
            rep.warning("units directory %s is not in ROMFS (/etc): select it by option --units" % units_dir)
            return

    print("== unit files (%s)" % args.units)

    if not os.path.isdir(args.units):
        rep.error("%s: directory not found" % args.units)
        return

    check_excluded_units(args, rep)
    check_unit_drivers(args, rep)
    if args.no_sim:
        return

    for path in (args.sim, args.rom):
        if not os.path.isfile(path):
            rep.error("%s not found (make build-sim, or option --no-sim)" % path)
            return

    sys.path.insert(0, TOOLS_DIR)
    import simtest

    with tempfile.NamedTemporaryFile("w", prefix="initcheck-", suffix=".log", delete=False) as log:
        argv = [args.sim, "--disk", "0=%s:ro" % args.rom, "--hostfs", "host=" + os.path.abspath(args.units)]
        sim = simtest.Simulator(argv, log, False)
        try:
            if not sim.read(SIM_TIMEOUT, lambda: "\n$ " in sim.out):
                rep.error("simulator does not start (log: %s)" % log.name)
                return
            sim.read(1)
            sim.run("")
            ok, out = sim.run("initsys --check -d /host", SIM_TIMEOUT)
        finally:
            sim.stop()

    lines = [line for line in out.splitlines() if line.startswith("initsys:")]
    for line in lines:
        rep.info(line)

    if not ok or "check passed" not in out:
        rep.error("unit check failed (log: %s)" % log.name)
    else:
        os.remove(log.name)


def find_dir(path, *bases):
    # path relative to the current directory, to the workspace or to other base directories
    for base in ("",) + bases:
        candidate = os.path.join(base, path) if base else path
        if os.path.isdir(candidate):
            return os.path.abspath(candidate)
    return path


def main():
    parser = argparse.ArgumentParser(description="Check of the start configuration of initsys.")
    parser.add_argument("--project", default=os.environ.get("PROJECT") or "example",
                        help="project: projects/<name> (default: example, PROJECT of environment)")
    parser.add_argument("--config", default="app-kernel",
                        help="kernel configuration: directory or name in config/ of the project (default: app-kernel)")
    parser.add_argument("--bsp", help="BSP file instead of config/ (configuration --config of the file, "
                        "e.g. projects/hil/bsp/stm32h747i-disc1.bsp)")
    parser.add_argument("--appset", help="appset with program initsys (default: appset/app of the project)")
    parser.add_argument("--romfs-dir",
                        help="content of ROMFS mounted in /etc on the board (default: romfs/app of the project)")
    parser.add_argument("--init", help="command line instead of __OS_INIT_PROG__ of configuration")
    parser.add_argument("--units", help="directory of unit files on PC (default: directory of initsys "
                        "option --units in --romfs-dir, e.g. romfs/app/init)")
    parser.add_argument("--sim", help="simulator (default: build/<project>/dnx-sim)")
    parser.add_argument("--rom", help="ROMFS image of simulator (default: build/<project>/sim-romfs.bin)")
    parser.add_argument("--no-sim", action="store_true", help="unit files are not checked in the simulator "
                        "(only modules of driver units)")
    args = parser.parse_args()

    project = os.path.join(WORKSPACE, "projects", args.project)
    build = os.path.join(WORKSPACE, "build", args.project)
    args.appset = args.appset or os.path.join(project, "appset", "app")
    args.romfs_dir = args.romfs_dir or os.path.join(project, "romfs", "app")
    args.sim = args.sim or os.path.join(build, "dnx-sim")
    args.rom = args.rom or os.path.join(build, "sim-romfs.bin")

    if args.bsp:
        args.bsp = os.path.abspath(args.bsp if os.path.isfile(args.bsp) else os.path.join(WORKSPACE, args.bsp))
        if not os.path.isfile(args.bsp):
            print("ERROR:   --bsp %s: file not found" % args.bsp)
            return 1
        args.config = os.path.basename(os.path.normpath(args.config))
    else:
        args.config = find_dir(args.config, WORKSPACE, os.path.join(project, "config"))
    args.appset = find_dir(args.appset, WORKSPACE)
    args.romfs_dir = find_dir(args.romfs_dir, WORKSPACE)
    if args.units:
        args.units = find_dir(args.units, WORKSPACE)

    print("configuration: %s%s, appset: %s, ROMFS: %s"
          % (args.config, " of " + args.bsp if args.bsp else "", args.appset, args.romfs_dir))
    for path, name in (() if args.bsp else ((args.config, "--config"),)) + ((args.appset, "--appset"),):
        if not os.path.isdir(path):
            print("ERROR:   %s %s: directory not found" % (name, path))
            return 1

    rep = Report()
    units_dir = check_arguments(args, rep)
    if not rep.not_initsys:
        check_units(args, units_dir, rep)

    print("== %s: %d errors, %d warnings" % ("FAILED" if rep.errors else "OK", rep.errors, rep.warnings))
    return 1 if rep.errors else 0


if __name__ == "__main__":
    sys.exit(main())
