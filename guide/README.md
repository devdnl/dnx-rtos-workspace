# User guides

Guides of features that span several parts of the workspace (kernel
driver, programs, PC tools). Documentation of a single directory stays next to
it (e.g. `tools/appset/README.md`), documentation of a driver is in its
`*_ioctl.h` header in the kernel.

| Document | Content |
|---|---|
| [crypt.md](crypt.md) | Encrypted volumes LUKS1 (CRYPT driver, `cryptsetup`): preparing a volume on Linux or on the device, keys, opening at start, header backup |
| [fwcrypt.md](fwcrypt.md) | Encrypted and signed firmware files (`tools/fwcrypt.py`, library and program `fwcrypt`): keys, usage on PC and device, file format |
| [usb.md](usb.md) | USB host (`USBH`: pendrives, serial adapters, keyboards, mice, gamepads) and device (`USBD`: serial port, HID, disks): configuration, examples, problems |
| [wireguard.md](wireguard.md) | Remote access by WireGuard: kernel and `netmgr` configuration, keys (`wg`), router, phone |

Other documentation of the workspace:

| Document | Content |
|---|---|
| `README.md` | Overview, projects, build environment, simulator, tests, flash layout |
| `tools/README.md` | Workspace tools |
| `tools/appset/README.md` | Build base of appsets |
| `tools/drvset/README.md` | Build base of the drvset partition |
| `sim-env/README.md` | Simulation environment (board model, panel) |
| `projects/hil/README.md` | Tests on a real board |
| `packages/dnx/apps/initsys/README.md` | Service manager `initsys`, unit files |
