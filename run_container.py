#!/usr/bin/env python3
#
# Creates the container of the workspace (first call) and starts a shell or a command in it:
#
#   ./run_container.py [-p PORT | -p HOST_PORT:PORT]... [command [arguments]]
#
# PORT and HOST_PORT are single ports or ranges FIRST-LAST of the same length, e.g. -p 8080-8090
# (ports 8080..8090), -p 9080-9090:8080-8090, -p 8080:8090 (one port: 8080 of the host, 8090 of
# the container).
#
# Ports of the container are published to the host only on systems without host network of the
# container (Windows, macOS), when the container is created. Published ports, later ones replace
# earlier ones with the same port of the container or of the host:
#   1. DEFAULT_PORTS (default ports of the workspace),
#   2. ports of the project: file utils/run_container.toml (example: tools/run_container.toml),
#   3. options -p.
# This file is updated with the workspace (tools/workspace_sync.py): do not add ports of the
# project here.

import argparse
import json
import subprocess
import os
import sys
import platform
import hashlib
from pathlib import Path

image_name = "dnx-rtos-workspace"
cwd = Path.cwd()
short_hash =  hashlib.sha1(str(cwd).encode()).hexdigest()[:8]
container_name = Path.cwd().name + '-' + short_hash
cont_platform = "docker"
pwd = os.path.abspath(os.getcwd())

# default ports of the workspace: gdbserver attached to the simulator (make attach-sim,
# SIM_GDB_PORT) and board panel of the simulator (tools/simpanel.py, SIM_PANEL_PORT)
DEFAULT_PORTS = [2345, 8080]

# settings of the container of the project
CONTAINER_CONFIG = os.path.join("utils", "run_container.toml")

# definition of the workspace synchronization of the project (tools/workspace_sync.py)
WORKSPACE_SYNC_CONFIG = os.path.join("utils", "workspace_sync.toml")

def run(cmd):
    subprocess.run(cmd, check=False)

def get_output(cmd):
    return subprocess.check_output(cmd, text=True).strip()

def parse_range(text):
    """Port "PORT" or range "FIRST-LAST": list of ports, None: invalid."""
    limits = text.split("-")
    if len(limits) > 2 or not all(p.isascii() and p.isdigit() and 1 <= int(p) <= 65535 for p in limits):
        return None
    return list(range(int(limits[0]), int(limits[-1]) + 1)) or None

def parse_ports(value):
    """Published ports "PORT" or "HOST_PORT:PORT" (or number), ports can be ranges "FIRST-LAST":
    list of (port of host, port of container)."""
    if isinstance(value, bool) or not isinstance(value, (int, str)):
        raise ValueError(f"invalid port {value!r}")
    parts = [parse_range(p) for p in str(value).split(":")]
    if len(parts) > 2 or None in parts:
        raise ValueError(f"invalid port {str(value)!r} (expected PORT or HOST_PORT:PORT, 1..65535, "
                         "range: FIRST-LAST)")
    if len(parts[0]) != len(parts[-1]):
        raise ValueError(f"invalid port {str(value)!r} (ranges of the host and of the container have different length)")
    return list(zip(parts[0], parts[-1]))

def port_argument(value):
    try:
        return parse_ports(value)
    except ValueError as err:
        raise argparse.ArgumentTypeError(str(err))

def config_ports():
    """Ports of the project (key "ports" of utils/run_container.toml)."""
    if not os.path.exists(CONTAINER_CONFIG):
        return []
    try:
        import tomllib
        with open(CONTAINER_CONFIG, "rb") as f:
            ports = tomllib.load(f).get("ports", [])
        if not isinstance(ports, list):
            raise ValueError("ports: list expected")
        return [parse_ports(p) for p in ports]
    except ImportError:
        sys.exit(f"[error] {CONTAINER_CONFIG}: Python 3.11 or newer is needed (or remove the file and use -p)")
    except (OSError, ValueError) as err:
        sys.exit(f"[error] {CONTAINER_CONFIG}: {err}")

def published_ports(args_ports):
    """Ports to publish: dictionary {port of container: port of host}."""
    ports = {}
    for host, cont in sum([parse_ports(p) for p in DEFAULT_PORTS] + config_ports() + args_ports, []):
        # port of the host can be used only once
        ports = {c: h for c, h in ports.items() if h != host}
        ports[cont] = host
    return ports

def container_ports():
    """TCP ports published by the existing container: {port of container: port of host}, None: unknown."""
    try:
        out = get_output([cont_platform, "inspect", "-f", "{{json .HostConfig.PortBindings}}", container_name])
        return {int(cont.split("/")[0]): int(b[0]["HostPort"])
                for cont, b in (json.loads(out) or {}).items() if cont.endswith("/tcp") and b}
    except (subprocess.CalledProcessError, OSError, ValueError, KeyError, TypeError):
        return None

def sync_mounts():
    """Directories of the workspace synchronization outside the project (workspace
    and kernel given by path): list of (host directory, container directory).
    A directory outside the project is mounted at the path seen by the script
    in the container (target of a link mounted at the place of the link), a
    link in the project is resolved in the container by mounting its target at
    the same path."""
    try:
        import tomllib
        with open(WORKSPACE_SYNC_CONFIG, "rb") as f:
            cfg = tomllib.load(f)
    except (ImportError, OSError, ValueError):
        return []

    paths = [cfg.get("workspace", {}).get("path")]
    kernel = cfg.get("kernel", {})
    if kernel.get("source") == "path":
        paths.append(kernel.get("path"))

    base = os.path.dirname(os.path.realpath(WORKSPACE_SYNC_CONFIG))
    project = os.path.realpath(pwd)
    mounts = []
    for path in paths:
        if not isinstance(path, str):
            continue
        path = os.path.expanduser(path)
        dst = os.path.normpath(os.path.join(base, path))
        src = os.path.realpath(dst)
        if not os.path.isdir(src) or (src + os.sep).startswith(project + os.sep):
            continue
        if (dst + os.sep).startswith(project + os.sep):
            dst = src
        covered = any(src == s or (src.startswith(s + os.sep) and dst == d + src[len(s):])
                      for s, d in mounts)
        if not covered:
            mounts.append((src, dst))
    return mounts

def mounted_dirs():
    try:
        out = get_output([cont_platform, "inspect", "-f",
                          "{{range .Mounts}}{{.Destination}}\n{{end}}", container_name])
    except (subprocess.CalledProcessError, OSError):
        return None
    return set(out.split())

def containers_list():
    result = subprocess.run(
        [cont_platform, "ps", "-a", "--format", "{{.Names}}"],
        capture_output=True,
        text=True
    )
    return result.stdout.splitlines()

parser = argparse.ArgumentParser(
    description="Creates the container of the workspace (first call: command is ignored, shell is started), "
                "then starts a shell or the command in it.",
    epilog=f"Ports of the project which are always needed belong to {CONTAINER_CONFIG} "
           "(example: tools/run_container.toml).")
parser.add_argument("-p", "--publish", metavar="[HOST_PORT:]PORT", type=port_argument, action="append", default=[],
                    help="publish port or range of ports (8080-8090) of the container to the host when the container "
                         "is created (can be repeated; "
                         "Windows and macOS only, on Linux the container uses the network of the host)")
parser.add_argument("command", nargs=argparse.REMAINDER, help="command and its arguments (default: interactive shell)")
args = parser.parse_args()
command = args.command[1:] if args.command[:1] == ["--"] else args.command

host_network = platform.system() == "Linux"
ports = {} if host_network else published_ports(args.publish)
if host_network and args.publish:
    print("[warning] option -p is ignored: the container uses the network of the host, all its ports are available")

exists = container_name in containers_list()

if exists:
    current = container_ports() if ports else None
    if current is not None:
        missing = [f"{host}:{cont}" for cont, host in ports.items() if current.get(cont) != host]
        if missing:
            print(f"[warning] ports {', '.join(missing)} are not published by container {container_name}: "
                  f"remove the container ({cont_platform} rm {container_name}) to create it again")

    mounted = mounted_dirs()
    if mounted is not None:
        for src, dst in sync_mounts():
            if dst not in mounted:
                print(f"[warning] {dst} is not mounted in container {container_name}: "
                      f"remove the container ({cont_platform} rm {container_name}) to create it again")

if not exists:
    print("Creating container...")

    system = platform.system()
    display_env = os.environ.get("DISPLAY", "")

    cmd = [cont_platform, "run", "-it", "--privileged"]

    # directory of the project in the container (the daemon accepts only a Linux absolute path as
    # the working directory and as the target of the mount, so the Windows path is mounted in /workspace)
    container_dir = pwd

    if system == "Linux":
        run(["xhost", "+"])
        uid = get_output(["id", "-u"])
        gid = get_output(["id", "-g"])

        cmd += [
            "--net=host",
            "--user", f"{uid}:{gid}",
            "-v", "/dev:/dev",
            "-v", "/tmp/.X11-unix:/tmp/.X11-unix",
            "-v", "/etc/localtime:/etc/localtime:ro",
        ]

    elif system == "Darwin":
        display_env = "host.docker.internal:0"
        cmd += [
            "-v", "/dev:/dev",
            "-v", "/etc/localtime:/etc/localtime:ro",
        ]

    elif system == "Windows":
        pwd = pwd.replace("\\", "/")
        display_env = os.environ.get("DISPLAY", "host.docker.internal:0")
        container_dir = "/workspace"

    if ports:
        print("Published ports (host:container): " + ", ".join(f"{host}:{cont}" for cont, host in ports.items()))
    for cont, host in ports.items():
        cmd += ["-p", f"{host}:{cont}"]

    cmd += [
        "-w", container_dir,
        "-v", f"{pwd}:{container_dir}",
        "--name", container_name,
    ]

    for src, dst in sync_mounts():
        print(f"Mount {src} at {dst} (workspace synchronization)")
        cmd += ["-v", f"{src}:{dst}"]

    if display_env:
        cmd += ["-e", f"DISPLAY={display_env}"]

    cmd += [image_name]

    run(cmd)

elif command:
    # container already running (e.g. interactive shell in another terminal): only run the command
    running = get_output([cont_platform, "inspect", "-f", "{{.State.Running}}", container_name]) == "true"
    if not running:
        run([cont_platform, "start", container_name])
    run([cont_platform, "exec", container_name] + command)
    if not running:
        run([cont_platform, "exec", container_name, "sync"])
        run([cont_platform, "kill", container_name])

else:
    run([cont_platform, "start", "-ai", container_name])
