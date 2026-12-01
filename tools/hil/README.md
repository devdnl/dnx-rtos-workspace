# Tests on a real board (hardware in the loop)

`tools/hiltest.py` builds the project, flashes the board by the debug probe, executes tests in `dsh` of the serial
console and checks their `SUMMARY:` lines. Runs on Linux; requires Python 3 and OpenOCD.

## STM32H747I-DISC1

1. Configure the project by `bsp/stm32h747i-disc1.bsp`. The runner builds it by the command
   `build` of the configuration (empty: no build), so it must run where the toolchain is.
2. Connect the ST-LINK USB (programmer and virtual COM port). Close other users of the port.
3. Check `tools/hil/stm32h747i-disc1.ini` (serial port, features).
4. Run on the host:

        tools/hiltest.py tools/hil/stm32h747i-disc1.ini            # build, flash and all tests
        tools/hiltest.py tools/hil/stm32h747i-disc1.ini udstest    # selected tests
        tools/hiltest.py --no-build tools/hil/stm32h747i-disc1.ini  # flash existing file
        tools/hiltest.py --no-flash -v tools/hil/stm32h747i-disc1.ini

Logs: `hil-logs/`. `fstest` works in the `hil` directory of the tested file system.

## Docker (Linux host)

The image of the workspace contains OpenOCD, the container is privileged and has `/dev` of the
host. Run the runner in the container (created before by `./run_container.py`):

    ./run_container.py tools/hiltest.py tools/hil/stm32h747i-disc1.ini

The container works with the user of the host without its groups, so the ST-LINK and the serial
port must be accessible by this user, e.g. host file `/etc/udev/rules.d/99-dnx-hil.rules`:

    SUBSYSTEM=="usb", ATTR{idVendor}=="0483", MODE="0666"
    SUBSYSTEM=="tty", ATTRS{idVendor}=="0483", MODE="0666"

Then `sudo udevadm control --reload` and reconnect the board (the rules give access to all users).

## Network tests

Enabled by `ethernet_ip`: `net: ping` (fragmented packets too), `net: tcp` and `net: udp` (data
are sent to the board and back by program `nc`, ports 5000..5002). UDP datagrams have 1024 bytes
(buffer of `nc`), so UDP fragmentation is not tested. The firewall of the PC must pass UDP port
5002 from the board when the UDP test receives nothing.

## Optional circuits (STMod+ connector, 3.3 V logic, common ground)

Pin numbers follow pin names of the BSP (`PMODn_*`); verify them with the board schematic.
Supply the circuits from 3.3 V.

DS2482-100 (`ds18b20 = yes`), AD0 and AD1 to GND:

| Signal | MCU pin | STMod+ |
|--------|---------|--------|
| SCL    | PB8     | 20     |
| SDA    | PB9     | 19     |

I2C needs pull-up resistors (e.g. 4.7 kOhm to 3.3 V). One DS18B20 with external supply on the
1-Wire line of DS2482.

MCP23S17 (`mcp23s17 = yes`), A0..A2 to GND, RESET to 3.3 V:

| Signal | MCU pin | STMod+ |
|--------|---------|--------|
| CS     | PC2     | 3      |
| SCK    | PA12    | 4      |
| SO     | PB14    | 8      |
| SI     | PB15    | 9      |

## Not tested yet

QSPI flash, UDP fragmentation.
