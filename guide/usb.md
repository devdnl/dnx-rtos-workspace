# USB: host and device

The system works on USB in two roles, each role has its own driver:

| Role | Driver | Example |
|---|---|---|
| host | `USBH` | a pendrive, USB-serial adapter, keyboard, mouse or gamepad is connected to the board |
| device | `USBD` | the board is connected to a PC as a serial port, disk, keyboard or mouse |

Programs use ordinary device files. Both drivers can work at the same time on
different ports, one port can be used by one driver.

This guide shows how to start. All configuration keys, supported
microcontrollers, pins and structures are described in the headers
`kernel/src/drivers/usbh/usbh_ioctl.h` and `kernel/src/drivers/usbd/usbd_ioctl.h`.

## Before start

1. Enable the driver: `__ENABLE_USBH__` or `__ENABLE_USBD__` (`make config-app-kernel`,
   menu Microcontroller). In the menu of the driver set the number of functions,
   code of not used functions is not added:

   | Flag | Meaning |
   |---|---|
   | `__USBH_HUBS__` | USB hubs, 0 by default; a hub with more than 4 ports has usually 2 hubs inside |
   | `__USBH_DEVICES__` | devices connected to hubs at the same time |
   | `__USBH_MSC_DISKS__` | disks of all devices: pendrive 1, card reader 1 for each slot |
   | `__USBH_DISK_ID__` | disk reserved for one pendrive (key `id`), disabled by default |
   | `__USBH_SERIAL_PORTS__` | serial ports, 0 by default |
   | `__USBH_HID_INTERFACES__` | keyboards, mice, gamepads, 0 by default, recommended 4 (a wireless keyboard and mouse can use 3) |
   | `__USBH_HIGH_SPEED__`, `__USBD_HIGH_SPEED__` | port `hs` with a high speed PHY (ULPI); disabled: full speed PHY of the microcontroller |
   | `__USBD_CDC_PORTS__`, `__USBD_HID_INTERFACES__`, `__USBD_MSC_LUNS__` | functions of the device |

2. Configure USB pins (GPIO driver) and the 48 MHz clock (full speed).
3. Host: the board supplies the connected device (5 V, VBUS). A switch
   controlled by the ULPI PHY needs no settings, a switch controlled by GPIO is
   given by keys `vbus_port`, `vbus_pin` and `vbus_low`.

Port `fs` or `hs` is the peripheral of the microcontroller (OTG FS, OTG HS), not
the speed. On STM32H747I-DISC1 the connector CN1 is port `hs`.

## Host

Device 0 (the port) is always initialized first. Other devices can be
initialized before anything is connected, only the needed ones:

```
modprobe -i USBH 0 0  /dev/usbh -c port=hs
modprobe -i USBH 0 33 /dev/usbdisk0
modprobe -i USBH 0 1  /dev/ttyUSB0 -c baud=115200
modprobe -i USBH 0 17 /dev/usbkbd
modprobe -i USBH 0 18 /dev/usbmouse
modprobe -i USBH 0 19 /dev/usbpad0
```

The same in a program:

```c
driver_init("USBH", 0, USBH_MINOR__HOST, "/dev/usbh", "port=hs");
driver_init("USBH", 0, USBH_MINOR__MSC(0), "/dev/usbdisk0", NULL);
driver_init("PART", 1, 1, "/dev/usb1", "path=/dev/usbdisk0,part=1");
```

| Minor | Function |
|---|---|
| 0 | port |
| 1.. | serial ports |
| 17 | keyboard (all connected keyboards) |
| 18 | mouse |
| 19..22 | gamepads |
| 33.. | disks |

The kernel log (`dmesg`) shows the name, speed and functions of each connected
device.

### Pendrive

```
modprobe -i PART 1 1 /dev/usb1 -c path=/dev/usbdisk0,part=1
mount /dev/usb1 fatfs /mnt          # or ext4fs
umount /mnt
```

The node `/dev/usb1` can be created at start, without the pendrive. It is
partition 1, or the whole pendrive when there is no partition table. After change
of the pendrive `umount` and `mount` are enough. When the pendrive is removed
without `umount`, reads and writes finish with an error (ENOMEDIUM) until the file
system is unmounted.

A program finds the pendrive by the state of the disk:

```c
#include <sys/ioctl.h>

static bool is_disk_connected(void)
{
        USBH_status_t status;
        bool connected = false;

        int fd = open("/dev/usbdisk0", O_RDONLY);
        if (fd >= 0) {
                connected = (ioctl(fd, IOCTL_USBH__GET_STATUS, &status) == 0) and status.connected;
                close(fd);
        }

        return connected;
}
```

### Hub and many devices

Hubs need `__USBH_HUBS__` greater than 0 and enough disks, serial ports and HID
interfaces for all devices. The hub itself needs no initialization.

Each disk, serial port and gamepad gets the first free number in order of
connection. When devices are connected at start of the system, the order can be
different each time. With `__USBH_DISK_ID__` enabled a disk can be reserved for one
pendrive, in any port (also without hubs):

```
modprobe -i USBH 0 33 /dev/usbdisk0
modprobe -i USBH 0 34 /dev/backup -c id=0951:1666:E0D55EA5
```

`/dev/backup` is used only by this pendrive, `/dev/usbdisk0` by the first of other
ones. The identifier is `vid:pid:serial`, the values are in the kernel log after
connection:

```
USBH: Kingston DataTraveler 3.0 (0951:1666), high speed, hub port 2
USBH: disks: 1
USBH: disk 0: serial number E0D55EA5
```

Without `:serial` each pendrive of this model is accepted. Cheap pendrives have no
serial number or all of them have the same one, they cannot be distinguished.

`/dev` nodes are not created automatically. A program reads the list of devices by
`IOCTL_USBH__GET_DEVICE_STATUS`.

Pendrives need a lot of current: use a hub with own power supply.

### Serial port

CDC-ACM devices and FTDI, CP210x, CH340/CH341 and PL2303 adapters. The port is
used in the same way as UART:

```
modprobe -c /dev/ttyUSB0 baud=9600,parity=even
echo text > /dev/ttyUSB0
cat /dev/ttyUSB0
```

Settings are kept by the driver and sent to each connected adapter. Without the
adapter written data is lost and the read waits.

### Keyboard, mouse, gamepad

The program `usbinput` shows events, Ctrl+C finishes it:

```
usbinput -k /dev/usbkbd             # pressed and released keys
usbinput -t /dev/usbkbd             # characters
usbinput -m /dev/usbmouse
usbinput -g /dev/usbpad0
```

Source `packages/dnx/apps/usbinput/usbinput.c` is an example of a program.

- Keyboard: characters (`mode=text`, default) or events (`mode=event`), Polish
  letters: `keymap=pl`. The keyboard as input of a terminal:

  ```
  modprobe -i TTY 1 0 /dev/tty10 -c input_file=/dev/usbkbd,output_file=/dev/ttyS0
  ```

- Mouse: `USBH_mouse_event_t`, movement from the previous event (not position)
  and pressed buttons.
- Gamepad: `USBH_gamepad_state_t`, HID and Xbox 360 (XInput) gamepads. A game can
  read the current state once for each frame by `IOCTL_USBH__GET_GAMEPAD_STATE`.

A read waits until all requested bytes are received. A program that has to
do other work, or to be finished by Ctrl+C, uses `IOCTL_VFS__NON_BLOCKING_RD_MODE`.

### Not supported

Ethernet and audio adapters, wireless gamepads of Microsoft and Xbox One.

## Device

Functions are selected by configuration of device 0, all of them are one
composite device:

```
modprobe -i USBD 0 0  /dev/usbd -c port=hs,cdc=1,hid0=mouse,msc=1
modprobe -i USBD 0 1  /dev/ttyACM0
modprobe -i USBD 0 17 /dev/usbhid0
modprobe -i USBD 0 33 /dev/usbmsc0 -c file=/dev/sd0p1
```

- Serial port: `/dev/ttyACM<n>` on Linux, COM port on Windows 10 and newer (no
  driver needed). Terminal of the system on this port:

  ```
  modprobe -i TTY 1 0 /dev/tty10 -c input_file=/dev/ttyACM0,output_file=/dev/ttyACM0
  ```

- Disk: any block device is given to the PC, `ro=1` makes it read-only. **Unmount
  its file system in the system first**, otherwise the file system is destroyed.
- HID: `mouse`, `keyboard` or `raw`, examples: programs `usbdevmouse` and
  `usbdevkbd`.

STM32F105/F107 requires `vbus_sense=1` and VBUS on PA9. Default `vid` and `pid`
are test numbers, products need own numbers.

## Problems

| Symptom | Check |
|---|---|
| nothing in `dmesg` after connection | port (`fs` or `hs`), VBUS on the connector (5 V), pins and clock, OTG adapter |
| initialization finishes with an error | `dmesg`; `__USBH_*__` flags (functions with 0 do not exist); ENODEV: PHY does not respond; EADDRINUSE: the port is used by the other driver |
| the mouse of a keyboard and mouse set does not work | warning in `dmesg`, bigger `__USBH_HID_INTERFACES__` |
| `detected`, `disconnected` repeated | supply of the device, cable; a gamepad does it a few times when it looks for the console |
| device of the hub is not detected | `__USBH_HUBS__` (0: hubs do not work), `__USBH_DEVICES__`, supply of the hub |
| `modprobe` with `id=`: Invalid argument | `__USBH_DISK_ID__`, format of the identifier |
| `disk(s) not used` | bigger `__USBH_MSC_DISKS__`, `id` of disks |
| `device does not respond, disabled` | the device connected to the hub is not used until it is replaced, other ones work |
| `no response, restart of the port` | the driver restarts the device after errors, the same causes |
| `modprobe -i`: File exists | the node remains after `modprobe -r`, remove it by `rm` |

USB in the simulator (`--usbip`, `--usbip-attach`): main `README.md`. Tests on a
board: `projects/hil/README.md`.
