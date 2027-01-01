# Simulation environment (sim-env)

The simulation environment describes the hardware connected to the
microcontroller when dnx RTOS is started in the POSIX simulator. The whole
board (devices and connections between them) is described by a single Lua
script selected by the simulator option `--board`:
```
make run-sim SIM_OPTS="--board sim-env/boards/example.lua"
build/example/dnx-sim --disk 0=build/example/sim-romfs.bin:ro --board sim-env/boards/example.lua
```

Directories:
- `boards/` – board descriptions (`example.lua`, `test.lua` used by
  `tools/simtest.py`),
- `models/` – library of device models used by boards (`require("models.<name>")`):
  `24cxx` (I2C EEPROM), `pcf8574` (I2C I/O expander), `lm75` (I2C temperature
  sensor), `25xx` (SPI EEPROM), `sdcard` (SD card in SPI mode, host image
  file), `74hc595` (SPI shift register), `ft5336` (I2C touch panel
  controller), `st7789` (SPI TFT LCD controller, ST7789/ILI9341 compatible,
  shown by the board panel), `bt817` (Bridgetek EVE3 display controller:
  registers, command FIFO, display list rendered to the board panel, touch,
  see [EVE display](#eve-display)), `ds2482` (I2C to 1-Wire bridge DS2482-100),
  `ds18b20` (1-Wire thermometer), `onewire` (1-Wire bus used by them, see
  [1-Wire](#1-wire)), `mcp23s17` (SPI 16-bit I/O expander, see
  [MCP23S17](#mcp23s17)), `nmea_gps` (NMEA GPS receiver on UART, see
  [uart](#uart)), `netdev` (IPv4 stack of Ethernet devices: ARP, ICMP, UDP,
  TCP) and `udp_sensor` (sensor sending UDP datagrams), see [eth](#eth),
  `pn532` (I2C NFC controller) and `nfctag` (MIFARE Classic/Ultralight card in
  its field), see [NFC](#nfc),
  `ov2640` and `ov5640` (OmniVision cameras: SCCB registers of the chip and
  frames sent to the `DCI` driver) with the helper module `camframe` (test
  frames and their JPEG compression), see [Cameras](#cameras),
  `ads8332` (SPI 16-bit 8-channel ADC ADS8332/ADS8331), `dac5571` (I2C 8-bit
  DAC), `mcp960x` (I2C thermocouple converter MCP9600/9601), `as5048b` (I2C
  14-bit magnetic rotary encoder), `a1335` (I2C/SPI Hall angle sensor), see
  [Sensors and converters](#sensors-and-converters), `ads1100`, `ads1110`
  and `ads112c04` (I2C 16-bit delta-sigma ADCs) with the helper module `i2c_general_call`
  (general call address 0x00 shared by models of a bus), `drv8711` (SPI stepper motor driver with indexer, see
  [DRV8711](#drv8711)), `ds28ec20` (1-Wire 20 Kb EEPROM, see
  [1-Wire](#1-wire)),
  the description of options and methods is in
  the model file, see [Writing device models](#writing-device-models),
- Service manager: when the host directory (`--hostfs host=<dir>`) contains
  `initsys` with unit files, `siminit` starts `initsys -d /host/initsys` instead of
  shells and netmgr (see `packages/dnx/apps/initsys/README.md`).
- `tests/` – test programs executed in dnx RTOS (e.g. `lua /host/gpio.lua`),
- `testappset/` – test appset linked with the simulator by `make test-sim`
  (`SIM_APPSETS`, mounted by `siminit` in `/opt/testappset`, program
  `appsettest`),
- `demos/` – demo programs executed in dnx RTOS, e.g. `lcdpaint.lua` (drawing
  on the LCD of the board panel, see [LCD and touch](#lcd-and-touch)),
  `tftdemo.lua` (drawing on the SPI TFT display, ST7789 model),
  `evedemo.lua` (animation on the EVE display, BT817 model),
  `camdemo.lua` (frames of the OV2640 camera model shown on the LCD, see
  [Cameras](#cameras)),
- `panel/` – pages of the board panel shown in a web browser (`default/` –
  generic page, `example/` – page of `boards/example.lua`), see
  [Board panel](#board-panel).

The board engine is a part of the simulator in the kernel
(`kernel/src/cpu/posix/host/board.c`, Lua 5.5 in
`kernel/src/cpu/posix/host/lua`).

## How it works
The script is executed in a separate host thread that
owns the Lua state. Events of the system (e.g. GPIO output changes) are queued
and handled in this thread one by one, so the behavior of the board is
repeatable. The script is loaded before the system start; an error in the
script stops the simulator, an error in a callback is printed and the board
works further.

Messages of the board (`print()`) are printed to the standard error output of
the simulator with the `[board]` prefix. Modules are searched in the script
directory and in its parent directory (`sim-env`).

## API

### host
| Function | Description |
|----------|-------------|
| `host.time_ms()` | time from board start in milliseconds |
| `host.timer(ms, fn [, periodic])` | call `fn(timer)` after `ms` (every `ms` if `periodic`), returns timer, `timer:stop()` stops it |
| `host.log(...)`, `print(...)` | print message |
| `host.on_exit(fn)` | call `fn()` at simulator exit or restart (e.g. save model state) |
| `host.script`, `host.dir` | path of board script and its directory (absolute), e.g. for files of models: relative paths are relative to the current directory of the simulator |

### gpio
Pins are named in STM32 style: `PA0` (port A, pin 0) .. `PZ31`. The port index
is the major number of the `GPIO` driver (`/dev/gpio` is port A). Levels are
booleans (`true` – high); numbers `0`/`1` are accepted too.

| Function | Description |
|----------|-------------|
| `gpio.set(pin, level)` | drive input of the system (the system reads this level) |
| `gpio.release(pin)` | stop driving, the system reads its own output state |
| `gpio.get(pin)` | level seen by the system |
| `gpio.on_change(pin, fn)` | call `fn(level, pin)` when the system changes output state of pin |
| `gpio.connect(out, in [, invert])` | connect output of the system to its input (wire or inverter) |

Read of GPIO port by the system waits until models handle output changes made before,
so the system reads reaction of models also when it changes and reads pins fast
(e.g. buses generated by software, see `i2c.connect()` and `spi.connect()`).

Example:
```lua
gpio.connect("PA2", "PA3", true)                  -- inverter PA2 -> PA3
gpio.on_change("PA0", function(level)             -- LED
    print("LED", level and "off" or "on")
end)
host.timer(500, function() gpio.set("PA4", not gpio.get("PA4")) end, true)
```

### i2c
Buses are named as in `driver_init()`: `"I2C:<major>"`, e.g. `I2C:0` (major
0 of the `I2C` driver) .. `I2C:15`. The I2C driver of the simulator supports master mode only. Device
addresses are 7-bit (as in datasheets), the same in the board model and in
the driver configuration (e.g. `0x50`).

| Function | Description |
|----------|-------------|
| `i2c.attach(bus, address, dev [, ten_bit])` | connect device model (7-bit address, 10-bit if `ten_bit`), returns `dev` |
| `i2c.detach(bus, address [, ten_bit])` | disconnect device |
| `i2c.device(bus, address [, ten_bit])` | device connected to address |
| `i2c.connect(bus, scl, sda)` | connect open drain GPIO pins of the system to the bus: levels of pins are decoded bit by bit (`SOFTI2C` driver), devices are attached as to other buses. Returns table: `b.stretch` (ms, SCL held low after address: clock stretching), `b.hang(pulses)` (SDA held low until the number of SCL pulses), `b.errors` (number of START and STOP conditions inside a byte) |

Device model is a table with optional methods (called with the device as
`self`). An error in a method is printed and the transfer is not acknowledged.

| Method | Description |
|--------|-------------|
| `dev:select(read)` | address acknowledged (START + address), `read`: read transfer; `false` result: NACK (e.g. busy device) |
| `dev:write(byte)` | byte received from the system; `false` result: NACK (transfer is stopped) |
| `dev:read(last)` | byte sent to the system (integer, `nil`: 0xFF); `last`: last byte of transfer |
| `dev:stop()` | STOP condition (called once for each device selected in transaction) |

Repeated START is not passed to the device: the next `select()` is called.
Without the board model buses are empty (devices do not acknowledge address).

Example – register based device:
```lua
local dev = {regs = {[0] = 0x12, [1] = 0x34}, ptr = 0}

function dev:select(read) self.first = not read; return true end
function dev:write(byte)
    if self.first then self.ptr = byte; self.first = false
    else self.regs[self.ptr] = byte; self.ptr = self.ptr + 1 end
end
function dev:read() local v = self.regs[self.ptr]; self.ptr = self.ptr + 1; return v end

i2c.attach("I2C:0", 0x3C, dev)
```

Example – models:
```lua
local eeprom = require("models.24cxx")
local pcf8574 = require("models.pcf8574")
local lm75 = require("models.lm75")

eeprom.new{type = "24c256", file = "eeprom.bin"}:attach("I2C:0", 0x50)
local leds = pcf8574.new{int = "PA5"}:attach("I2C:0", 0x20)
local sensor = lm75.new{temperature = 21.5, os = "PA6"}:attach("I2C:0", 0x48)
host.timer(1000, function() sensor:set_temperature(20 + math.random() * 5) end, true)
```

Devices are created in dnx RTOS by the `I2C` driver, e.g. by `modprobe` with
configuration string (driver `ioctl()` `IOCTL_DEVICE__CONFIGURE_STR`):
```
modprobe -i I2C 0 0 /dev/i2c-ee -c address=0x50,sub_addr_mode=2
modprobe -i I2CEE 0 0 /dev/ee0 -c i2c_path=/dev/i2c-ee,memory_size=32768,page_size=64,page_prog_time_ms=5
mkeefs /dev/ee0
mkdir /mnt/ee && mount /dev/ee0 eefs /mnt/ee
```
File position of I2C device file is the sub-address (register or memory
address) when `sub_addr_mode` is set (1..4 bytes).

### spi
Buses are named as in `driver_init()`: `"SPI:<major>"`, e.g. `SPI:0` (major
0 of the `SPI` driver) .. `SPI:15`. Device is selected by its CS pin: the SPI driver of dnx RTOS
controls CS by the GPIO driver (configuration `CS_port_idx`, `CS_pin_idx`),
the board receives CS changes as GPIO events before the transfer, so CS
timing is the same as on the hardware. Not configured CS pin is low (output
state of GPIO port), so all SPI devices of the board should be configured in
dnx before the first transfer (or CS should be active high).

| Function | Description |
|----------|-------------|
| `spi.attach(bus, cs, dev [, opts])` | connect device model selected by `cs` pin (active low, `opts.cs_active_high`: active high, `nil`: always selected), returns `dev` |
| `spi.connect(bus, {sck = , mosi = , miso = })` | connect GPIO pins of the system to the bus (`mosi`, `miso` are optional): levels of pins are decoded bit by bit in the SPI mode of the device (`SOFTSPI` driver) |

Device model is a table with optional fields and methods:

| Field / method | Description |
|----------------|-------------|
| `dev.mode` | supported SPI mode (0..3) or set of modes (`{[0] = true, [3] = true}`), other mode: device does not respond (warning is printed) |
| `dev.lsb_first` | device bit order is LSB first (data are bit reversed when the transfer uses other order) |
| `dev:select()` | CS activated |
| `dev:transfer(byte)` | byte received from the system, returns byte sent to the system (`nil`: 0xFF) |
| `dev:transfer_block(data)` | optional: whole transfer at once – string received from the system, returns string sent to the system (missing bytes: 0xFF) or `nil` (this transfer is done by `transfer()` byte by byte); used instead of `transfer()` for every transfer when defined (bit order and more selected devices are handled by the engine) |
| `dev:peek()` | bus on GPIO pins (`spi.connect()`) only: byte that will be returned by the next `transfer()` (the first bit is sent before the byte is received), without the method the system receives 0xFF; implemented by `models/25xx.lua` and `sdcard.lua` |
| `dev:deselect()` | CS deactivated |

When more devices are selected, received bytes are combined by AND (bus
conflict). Without devices the system receives 0xFF. Every transfer of the
system (`write()`, `read()`, one segment of `IOCTL_SPI__TRANSCEIVE`) is one
block: models of devices with large data (memories, displays) should handle
the data phase in `transfer_block()` (e.g. `models/25xx.lua`, `sdcard.lua`,
`st7789.lua`, `bt817.lua`), bytes of commands can be passed to `transfer()`.

Example – shift register:
```lua
local sr = {state = 0}
function sr:transfer(byte) self.next = byte end
function sr:deselect() if self.next then self.state = self.next; print("outputs", self.state) end end
spi.attach("SPI:1", "PA16", sr)
```

Devices are created in dnx RTOS by the `SPI` driver, e.g. by `modprobe` with
configuration string (`clk_divider`, `mode`, `msb_first`, `cs_port`,
`cs_pin`, `cs_reverse`):
```
modprobe -i SPI 0 0 /dev/spi-sd -c cs_port=0,cs_pin=15
modprobe -i SDSPI 0 0 /dev/sdcard -c spi_path=/dev/spi-sd
storinit /dev/sdcard
modprobe -i SPI 0 1 /dev/spi-ee -c cs_port=0,cs_pin=7,mode=0
modprobe -i SPIEE 0 0 /dev/ee1 -c spi_path=/dev/spi-ee,memory_size=32768,page_size=64,address_size=2
```

### uart
UARTs of the system not connected by the simulator option `--uart` (and not
the UART of the simulator terminal, `UART:0` by default) can be connected to
board models. UARTs are named as in `driver_init()`: `"UART:<major>"`, `UART:0`
is `/dev/ttyS0` (option `--uart 0`), `UART:1` is `/dev/ttyS1` and so on up to
`UART:15` (`siminit` initializes `/dev/ttyS1..15`). `--uart <n>=board` connects
UART explicitly (a warning is printed when the board script does not attach a
model). `--uart <n>=stdio` connects the simulator terminal to other UART (one
UART only), `UART:0` is then not connected (available to board models); the
console of the system (e.g. `tty0` of `siminit`) has to use this UART.
```lua
local dev = {}
function dev:receive(data)                    -- data sent by the system (string)
    uart.send("UART:1", data:upper())         -- data sent to the system
end
function dev:configure(cfg)                   -- configuration set by the system
    print(cfg.baud, cfg.parity, cfg.stop_bits) -- 9600 none 1 (parity: none, odd, even)
end
if uart.available("UART:1") then              -- not connected by option --uart
    uart.attach("UART:1", dev)                -- opts.timing = false: no transmission time
end
print(uart.config("UART:1").baud, uart.pending("UART:1"))
```
Data is transferred with transmission time of characters (start bit, 8 data
bits, parity, stop bits at the baud rate configured by the system): the model
gets bytes sent by the system when they are transmitted, bytes sent by the
model are available to the system at the time of their reception, so the
system sees the real throughput of the line (option `timing = false`: data is
transferred immediately). Bytes received by the system and not read in 200 ms
are lost (receiver overrun, reported once); data sent by model faster than the
baud rate allows is lost when the buffer (4096 bytes) is full. The model
should check the configuration (`dev:configure()`, `uart.config()`): a model of
a device with fixed baud rate sends unreadable data when the system uses
another baud rate or parity (as `nmea_gps`).

`models/nmea_gps.lua` is a GPS receiver (MediaTek MT3339 style): sentences
GGA, GSA, GSV, RMC, VTG (GLL, ZDA) of each fix, position, fix, speed and
course set by the board, PMTK commands (fix interval, sentence output, baud
rate, restart, firmware query):
```lua
local nmea_gps = require("models.nmea_gps")

local gps = nmea_gps.new{lat = 52.2297, lon = 21.0122, alt = 110, baud = 9600}
gps:attach("UART:1")
gps:set_motion(12.5, 90)                      -- knots, course
gps:set_fix(false)
```
In dnx RTOS:
```
modprobe -c /dev/ttyS1 baud=9600
cat /dev/ttyS1
```
`tests/uart.lua` tests UARTs of `boards/test.lua` (echo with configuration
query on `UART:2`, GPS on `UART:3`).

### adc
Voltages of ADC channels read by the system (`ADC` driver of the simulator:
`ADC:0`..`ADC:3`, channels 0..15, 12 bits, reference 3.3 V; internal channels
`"temp"` (temperature sensor: 0.76 V at 25 °C, 2.5 mV/°C) and `"vref"` (1.21
V)). A voltage is read at each conversion, so models can change it at any
time (e.g. by a timer or GPIO event):
```lua
adc.set("ADC:0", 3, 1.65)                    -- channel 3: 1.65 V
adc.set_temperature("ADC:0", 40)             -- temperature of the chip
print(adc.get("ADC:0", "vref"))
```
In dnx RTOS (position of the device file / 2 is a channel, 16-bit samples;
luadnx `dnx.adc.read()`, `dnx.adc.temperature()`, `dnx.adc.info()`):
```
modprobe -i ADC 0 0 /dev/adc0 -c resolution=12,oversampling=4
```
`tests/adc.lua` tests the driver with `boards/test.lua`.

### pwm
PWM outputs of the system (`PWM` driver of the simulator: `PWM:0`..`PWM:13`,
channels 0..3, timer clock 72 MHz). The signal is not generated: models get the
settings of the channel (frequency and duty), levels of GPIO pins are not changed
and `gpio.on_change()` is not called.

| Function | Description |
|----------|-------------|
| `pwm.get(name, channel)` | current settings of channel |
| `pwm.on_change(name, channel, fn)` | call `fn(state, name, channel)` when the system changes settings of channel |

| Field of settings | Description |
|-------------------|-------------|
| `enabled` | channel is initialized in the system (`driver_init()`, `modprobe -i`) |
| `frequency` | frequency in Hz (0: channel is not enabled or `reload` is 0 – the timer does not count) |
| `duty` | duty 0..1 (0: channel is not enabled) |
| `value`, `reload`, `prescaler` | numbers set by the system: `duty` = `value` / (`reload` + 1) (maximum 1), `frequency` = 72 MHz / `prescaler` / (`reload` + 1) |

`reload` and `prescaler` are common for channels of the timer, so a change is
reported for each enabled channel of the timer. `on_change()` functions get each
change in order (writing the same value is not a change), `pwm.get()` returns the
newest settings. Example – servo and brightness of the backlight shown by the
[panel](#board-panel):
```lua
pwm.on_change("PWM:0", 0, function(s)
    if s.frequency > 0 and s.duty > 0 then
        local pulse = s.duty / s.frequency * 1000                -- ms
        print(string.format("servo: %.0f degrees", (pulse - 1) * 180))
    end
end)
panel.value("BACKLIGHT", function() return pwm.get("PWM:0", 1).duty * 100 end, {unit = "%"})
```
In dnx RTOS (the value is written to the device file as a 16-bit little endian
number, 1500 of 20000 is a pulse of 1.5 ms):
```
modprobe -i PWM 0 0 /dev/pwm-servo -c prescaler=72,reload=19999
lua -e 'io.open("/dev/pwm-servo", "w"):write(string.pack("<I2", 1500))'
```
The driver refuses (`EINVAL`) a configuration which needs `prescaler` greater than
65536 (`IOCTL_PWM__AUTO_ADJUST` with too low frequency) and frequency 0.
`tests/pwm.lua` tests the driver with `boards/test.lua`.

### irq
External interrupt lines of the system (`IRQ` driver of the simulator:
`IRQ:0`, lines 0..15 = EXTI lines 0..15). A GPIO pin is connected to the line by
the board script, as by the configuration of EXTI in the microcontroller: a line
has one pin and its number is the number of the pin (line 3: `PA3`, `PB3`, ...).

| Function | Description |
|----------|-------------|
| `irq.connect(name, line, pin)` | connect pin to the line (instead of the previous one), `nil`: disconnect |
| `irq.counter(name, line)` | number of pulses counted on the line |
| `irq.set_counter(name, line, count)` | set the counter (0..4294967295) of the line |

`line` is the minor number of the `IRQ` driver. Edges of the level seen by the
system are counted, driven by the board (`gpio.set()`, device models) or by an
output of the system; the trigger set by the system (`IOCTL_IRQ__CONFIGURE`,
`IOCTL_IRQ__CONFIGURE_STR`) selects falling, rising or both edges, a `disabled`
line does not count. Example - button of the panel on PA3 (active low):
```lua
irq.connect("IRQ:0", 3, "PA3")
panel.input("BUTTON", "PA3", {active_low = true})
```
In dnx RTOS:
```
modprobe -i IRQ 0 3 /dev/button -c trigger=falling
```
`IOCTL_IRQ__CATCH` waits for a pulse or times out (`ETIME`). As in the hardware
drivers, a pulse counted before the call is pending (many pulses are reported
once), pulses of a `disabled` line are ignored, level triggers are not supported
(`ENOTSUP`) and `IOCTL_IRQ__TRIGGER` triggers the line by software.

Drivers which use the line themselves (`_IRQ_DDI_attach()` of `irq_ddi.h`, e.g.
`MAX310X`, `W5500`) select the pin in their configuration (`irq_port`, `irq_pin`), so
`irq.connect()` is not needed. Their callbacks are called by a thread in the
critical section, up to about 1 ms after the edge.

Fast signals, e.g. the tachometer of a fan, need no pin: the board sets the
counter (pulses per second = rpm / 60 * pulses per revolution), an increase is a
pulse for each enabled trigger, a lower value (cleared counter) is not:
```lua
local n = 0
host.timer(10, function()
    n = n + 2                                  -- 200 pulses/s = 6000 rpm, 2 pulses/rev
    irq.set_counter("IRQ:0", 7, n)
end, true)
```
`tests/irq.lua` tests the driver with `boards/test.lua` (program `irqtest` of
`sim-env/testappset` reads the counter and waits for a pulse).

### dci
Frames of camera models read by the system (`DCI` driver of the simulator,
digital camera interface: `DCI:0`..`DCI:3`, major of the driver). A frame is
read from the model at each `read()` of the device file, so the model builds the
frame of its current configuration (resolution, pixel format, compression).
Models of cameras are configured by the system through their own bus (SCCB on
I2C, see [Cameras](#cameras)).

| Function | Description |
|----------|-------------|
| `dci.attach(bus, dev)` | connect camera model to camera interface, returns `dev` |
| `dci.detach(bus)` | disconnect camera model |
| `dci.device(bus)` | model connected to camera interface |

The model needs one method only:

| Method | Description |
|--------|-------------|
| `dev:capture(max_size)` | frame of the camera: string of bytes (`nil`: no frame, the system reports a timeout), `max_size`: size of the buffer of the system (longer frame is truncated) |

```lua
local ov2640 = require("models.ov2640")
local cam = ov2640.new({ pwdn = "PB6" }):attach("I2C:0", 0x30)
dci.attach("DCI:0", cam)
```
In dnx RTOS frames are read from the device file of the `DCI` driver (the size
of the frame is set by the configuration of the kernel:
`__DCI_CAM_RES_X__`, `__DCI_CAM_RES_Y__`, `__DCI_BYTES_PER_PIXEL__` of
`config/<kernel>/arch/posix/dci_flags.h`):
```
modprobe -i DCI 0 0 /dev/video0
cat /dev/video0 > /tmp/frame.raw
```
A camera interface without a model returns the test image of the driver (color
bars, gray scale ramp or grid: configuration flag `__DCI_PATTERN__` or the
configuration string `pattern=bars|gray|grid`), so an application which reads
frames can be tested without a camera model.

### eth
Ethernet models of the board script are connected to the Ethernet interface
of the system (`ETH` driver, `/dev/eth`, configured by `netmgr`, see
`projects/example/romfs/app/netmgr.conf`: network 192.168.77.0/24, the system is
192.168.77.2). The network is a hub: frames of the system go to models and
to the host TAP interface (option `--tap`), frames of models to the system,
TAP and other models, frames received by TAP to the system and models. So
devices of the board are visible from the host when `--tap` is used (ping,
Wireshark, UDP/TCP clients and servers on the host); without `--tap` the
network contains only the system and the models (no host configuration
needed). The system sees the interface when the script attached a model
(attach it when the script is loaded). Frames are passed when the system
receives (the interface is started by `netmgr`).
```lua
local dev = {}
function dev:receive(frame)                   -- Ethernet frame (without FCS)
    -- frames of all devices: filter by destination MAC address
end
eth.attach(dev)
eth.send(frame, dev)                          -- frame of model (14..1514 bytes),
                                              -- not delivered back to dev
eth.detach(dev)
```
Models can be attached to separate segments (hubs): `eth.attach(dev,
"lan2")`. Only the default segment `"lan"` is connected to the system interface
`/dev/eth` and the TAP interface, other segments connect models only, e.g. the
W5500 model (an Ethernet interface of the system) with device models of other
network (`netdev.new{ip = ..., segment = "lan2"}`).
Device models usually use `models/netdev.lua`, a minimal IPv4 stack in Lua:
ARP, ICMP echo (ping), UDP (unicast and broadcast) and TCP (client and
server, retransmissions, window of receiver, no fragmentation and congestion
control):
```lua
local netdev = require("models.netdev")
local dev = netdev.new{ip = "192.168.77.50"}:attach()   -- MAC 02:00 + IP

local sock = dev:udp(7)                                 -- UDP echo
sock:on_receive(function(data, ip, port) sock:send(ip, port, data) end)
sock:send("255.255.255.255", 5000, "broadcast")

dev:tcp_listen(80, function(conn)                       -- TCP server
    conn:on_data(function(data) conn:send(data) end)
    conn:on_end(function() conn:close() end)            -- remote side closed
end)
dev:tcp_connect("192.168.77.2", 1883, function(conn, err)   -- TCP client
    if conn then conn:send("hello") conn:close() end
end)
dev:ping("192.168.77.2", function(ok, ms) print(ok, ms) end)
```
API is described in the header of the module (also `trace = true`: packets
are printed). `models/udp_sensor.lua` is an example of device model: sensor
sending its value as text in UDP datagrams (broadcast by default, value,
transmissions and the last datagram in the panel by `udp_sensor.panel()`):
```lua
local udp_sensor = require("models.udp_sensor")
local s = udp_sensor.new{ip = "192.168.77.51", port = 5000, value = 21.5, format = "T=%.1f"}:attach()
s:set_value(22.0)
```
In dnx RTOS (program `nc`):
```
ping 192.168.77.51
nc -v -u -l -w 30 5000                        # datagrams of the sensor
nc -w 5 -h -s hello 192.168.77.50 7           # TCP echo of test board
```
Host with `--tap tap0` (TAP interface 192.168.77.1/24, see `projects/example/romfs/app/netmgr.conf`):
`ping 192.168.77.51`, `nc -u -l 5000`. `tests/net.lua` tests the network with
`boards/test.lua` (ping, UDP, TCP in both directions).

### MAX310x
`models/max310x.lua` is the UART with 128-word FIFOs connected by SPI (mode 0
or 3) or I2C: MAX3107, MAX3108 (1 UART) and MAX3109 (2 UARTs, UART 1 at I2C
address lower by 0x10, extended registers with revision ID). FIFOs with
transmission time of characters, baud rate generator (DIV, fraction, 2x and
4x modes) with clock option of the model, line format (LCR), loopback,
disabled transmitter and receiver, soft reset, RST pin, automatic RTS/CTS flow
control. Serial lines of UARTs are connected to UARTs of the system (data of
other format are unreadable) or handled by the board:
```lua
local max310x = require("models.max310x")

local chip = max310x.new{type = "max3109", clock = 3686400, reset = "PA30", irq = "PB12"}:attach("SPI:1", "PA29")
chip:uart(0):connect_uart("UART:4")           -- /dev/ttyS4 of the system
chip:uart(1):on_transmit(function(data) print("TX", data) end)
chip:uart(1):receive("hello")                 -- data received by UART 1
print(chip:uart(0):format().baud)             -- baud rate set by the driver
```
In dnx RTOS (driver `MAX310X`, minor number is UART of the chip):
```
modprobe -i SPI 1 11 /dev/spi-max3109 -c cs_port=0,cs_pin=29
modprobe -i MAX310X 0 0 /dev/ttyM0 -c path=/dev/spi-max3109,chip=max3109,clock=3686400,baud=115200
modprobe -i MAX310X 0 1 /dev/ttyM1 -c baud=9600
```
The driver reads the chip periodically or uses the IRQ pin of the chip (option
`irq` of the model, configuration `irq_port=1,irq_pin=12`): interrupts of RX FIFO
level, RX timeout, TX FIFO empty and others are modeled. `tests/max310x.lua` tests the
driver with `boards/test.lua` (MAX3107, MAX3108 and MAX3109 on SPI and I2C).

### NOR flash
`models/norflash.lua` is a serial NOR flash memory (SPI mode 0 or 3): JEDEC
ID, SFDP table (JEDEC basic flash parameters: size, 4 KiB erase), READ and
FAST READ (3- and 4-byte address), page program (only clears bits, roll-over
in page, program time), 4 KiB and 64 KiB erase, chip erase, status register
with WIP and WEL, block protection set at power-up (whole memory protected,
cleared by WRSR or global unlock 0x98), deep power-down. Memory is stored
sparsely (only programmed sectors), so big memories can be simulated, and
the number of erases and programs is counted:
```lua
local norflash = require("models.norflash")

local flash = norflash.new{type = "w25q16"}:attach("SPI:0", "PB3")
norflash.new{type = "mx25l8005", power_down = true}:attach("SPI:0", "PB4")
print(flash:stats())                          -- sector erases, page programs
```
In dnx RTOS (driver `NORFLASH`, block device, block size 4 KiB):
```
modprobe -i SPI 0 17 /dev/spi-nor-a -c cs_port=1,cs_pin=3
modprobe -i NORFLASH 0 0 /dev/flash0 -c path=/dev/spi-nor-a
mkflatfs /dev/flash0 64
```
`tests/norflash.lua` tests the driver with `boards/test.lua`.

### W5500
`models/w5500.lua` is the WIZnet W5500 Ethernet controller (SPI mode 0 or 3,
variable data length): common and socket registers, socket 0 in MACRAW mode
(OPEN, CLOSE, SEND, RECV commands, TX/RX memory with pointers and wrap, 2-byte
length header of received frames, MAC filter), PHY configuration with link
state, software reset and RSTn pin. The hardware TCP/IP stack is modeled by the
stack of netdev: TCP and UDP modes of all 8 sockets (OPEN, LISTEN, CONNECT,
DISCON, CLOSE, SEND, RECV, interrupt flags `Sn_IR` and `SIR`, TCP window and
datagrams limited by RX memory of the socket), ARP and ping reply, multicast of
UDP mode (group selected by `Sn_DIPR`, IGMP report and leave) and IPRAW mode (ping
reply of the chip is disabled when ICMP socket is opened), INTn pin (option `int`,
driver configuration `irq_port`, `irq_pin` in the socket mode). Keep alive is not
modeled.
The chip is connected to the Ethernet of the simulator (`eth.attach()`,
option `segment`), so it talks to other device models (netdev):
```lua
local w5500 = require("models.w5500")

local chip = w5500.new{reset = "PB10", segment = "lan2"}:attach("SPI:0", "PB9")
chip:set_link(false)
```
In dnx RTOS (driver `W5500`, Ethernet interface as `ETH` and `ENC28J60`):
```
modprobe -i SPI 0 22 /dev/spi-w5500 -c cs_port=1,cs_pin=9
modprobe -i W5500 0 0 /dev/eth1 -c spi_path=/dev/spi-w5500,reset_port=1,reset_pin=10
```
The interface can be used by the TCP/IP stack (`path = /dev/eth1` in
`netmgr.conf`, or as a second network next to `inet`), or by luadnx `dnx.eth`
(raw frames, `tests/w5500.lua`). Second network of the TCP/IP stack is defined
in `netmgr.conf` by sections `[interface:<name>]` and `[IP:<name>]` (keys as
in `[interface]` and `[IP]`; `projects/example/romfs/app/netmgr.conf` defines `inet1` on
`/dev/eth-w5500`, configured by netmgr when `tests/inet2.lua` creates the
device), or manually:
```
ifconfig inet1 add=inet:/dev/eth1
ifconfig inet1 up=192.168.78.2,255.255.255.0,0.0.0.0
```
Both networks work at the same time, the interface is selected by the
destination address (routing of lwIP), not by the network of the socket.

The same chip works in the socket mode when the simulator is built with the
TCP/IP stack based on hardware sockets instead of lwIP (`make test-sim-inethw`,
tests `sim-env/inethw`). A socket of this stack always uses the interface of its
network.

### MCP23S17
`models/mcp23s17.lua` is the 16-bit I/O expander with SPI (mode 0 or 3): all
registers in both address maps (IOCON.BANK), sequential and byte mode
(SEQOP), hardware addresses (HAEN: up to 8 devices on one CS pin, attach all
of them to the same pin), input polarity, pull-ups, interrupt-on-change
(INTCON/DEFVAL, INTF, INTCAP cleared by read of GPIO or INTCAP) and INT pins
(MIRROR, ODR, INTPOL; INT lines of more devices on one system pin are
wired-AND, so open drain outputs can share an interrupt line), RESET pin.
Pins are connected to the system GPIO or driven by the board:
```lua
local mcp23s17 = require("models.mcp23s17")

local exp = mcp23s17.new{address = 0, int_a = "PB3", int_b = "PB4", reset = "PB5"}
exp:attach("SPI:2", "PB2")
for i = 0, 7 do exp:connect_output("A" .. i, "PC" .. i) end   -- GPA0..7 -> PC0..7
exp:connect_input("B0", "PC8")                                 -- system output -> GPB0
exp:set_input("B7", false)                                     -- button pressed (low)
exp:release("B7")                                              -- released (pull-up GPPU)
exp:on_change(function(state, changed) print(string.format("pins 0x%04X", state)) end)
```
A register is read in one transfer while CS is active (opcode, address, data),
so the SPI device file in dnx RTOS is used by full duplex transfers: in Lua by
`dnx.spi.transceive(path, frame [, frame ...])` (`luadnx`, all frames in one
CS activation, returns received frames), in C by `IOCTL_SPI__TRANSCEIVE`.
`tests/mcp23s17.lua` contains register access functions and tests of two
expanders on one CS (`boards/test.lua`):
```lua
local spi = require("dnx.spi")
local DEV = "/dev/spi-mcp"   -- modprobe -i SPI 2 11 /dev/spi-mcp -c cs_port=1,cs_pin=2

local function wr(hw, reg, ...) spi.transceive(DEV, string.char(0x40 | (hw << 1), reg, ...)) end
local function rd(hw, reg)
    local r = spi.transceive(DEV, string.char(0x41 | (hw << 1), reg, 0))
    return r:byte(3)
end

wr(0, 0x00, 0x00)            -- IODIRA: port A outputs
wr(0, 0x14, 0xA5)            -- OLATA
print(rd(0, 0x13))           -- GPIOB
```

### Sensors and converters
Models of measurement chips compute the register values as the chips do, so
the drivers see the resolution and quirks of the hardware:
- `models/ads8332.lua`: ADS8332/ADS8331 SAR ADC (SPI mode 1 or 2): 4-bit
  commands, CFR (default FFFh: auto channel select, manual trigger), result of
  `floor(V / VREF * 65536)` shifted out in every frame, TAG bits, CONVST and
  RESET pins, EOC/INT output (polarity), auto trigger (a conversion at each
  frame), nap and deep power-down, daisy chain (`adc:chain(dev)`), inputs as
  numbers or functions (e.g. output of a DAC model).
- `models/dac5571.lua`: DAC5571 (I2C 0x4C/0x4D, broadcast 0x48): pairs of
  bytes with power-down bits, fast update, `on_change()` and
  `connect_adc(bus, ch)` to feed an ADC of the system.
- `models/mcp960x.lua`: MCP9600/9601/96L0x/96RL0x thermocouple converters (I2C
  0x60..0x67): NIST ITS-90 reference functions of types K, J, T, N, S, E, B,
  R (`mcp960x.emf()`, `mcp960x.temperature()`), ADC resolution 18..12 bits
  with the conversion time of the chip, cold junction resolution, digital
  filter, shutdown and burst mode, four alerts (comparator or interrupt,
  hysteresis, polarity, pins), MCP9601 open/short circuit detection.
- `models/as5048b.lua`: AS5048B (I2C 0x40..0x43): 14-bit angle and magnitude,
  AGC and diagnostics from the field strength, zero position, rotation speed,
  I2C address register applied after STOP, OTP burn (once) and verify.
- `models/a1335.lua`: A1335 (I2C 0x0C..0x0F or SPI mode 3): ANG with parity
  and flags, STA, ERR/XERR (latched, masks), TSEN, FIELD, CTRL commands with
  keycodes (idle/run, clear flags, soft and hard reset), extended access to
  SRAM and EEPROM (customer access code), error flags forced by the board.
- `models/ads1100.lua`: ADS1100 (I2C 0x48..0x4F, reference VDD): output and
  configuration registers, data rates 128..8 SPS with their resolution (12..16
  bits) and conversion time, PGA, continuous and single conversion mode
  (ST/BSY), clipping, general call reset (address 0x00, 06h).
- `models/ads1110.lua`: ADS1110 (I2C 0x48..0x4F, internal reference 2.048 V):
  output and configuration registers, data rates 240..15 SPS with their
  resolution (12..16 bits) and conversion time, PGA, continuous and single
  conversion mode, ST/DRDY (new data flag, set by a read of the configuration
  register), clipping, general call reset.
- `models/ads112c04.lua`: ADS112C04 (I2C 0x40..0x4F): configuration registers,
  commands, input multiplexer, gain, references, data rates with the conversion
  time, single-shot and continuous mode, DRDY, conversion counter, temperature
  sensor; data integrity bytes (CRC) are not modeled.
- `models/i2c_general_call.lua`: general call address 0x00 of a bus shared by
  the models (ADS1100, ADS1110, ADS112C04): each data byte goes to all of them (method
  `on_general_call(byte)`), acknowledged when any of them acknowledges it. Devices detached
  from the bus do not answer.
```lua
local dac = dac5571.new{vdd = 3.3}:attach("I2C:2", 0x4C)
local adc = ads8332.new{vref = 4.096, convst = "PE1", eoc = "PE2", reset = "PE3"}:attach("SPI:4", "PE0")
adc:set_input(0, 1.25)
adc:set_input(6, function() return dac:voltage() or 0 end)    -- VOUT -> IN6
local tc = mcp960x.new{type = "mcp9601", hot = 250, cold = 25, alerts = {"PE5"}}:attach("I2C:2", 0x67)
tc:set_fault("open")
local enc = as5048b.new{angle = 30}:attach("I2C:2", 0x40)
enc:set_speed(60)                                              -- rpm
local hall = a1335.new{angle = 45}:attach("SPI:4", "PE9")
hall:set_field(150)                                            -- weak magnet: ML flag
local adc16 = ads1100.new{vdd = 3.3}:attach("I2C:2", 0x49)     -- ADS1100A1
adc16:set_input(function() return dac:voltage() or 0 end)
local adc2v = ads1110.new{input = 1.25}:attach("I2C:2", 0x4A)  -- ADS1110A2
print(adc2v:output(), adc2v:data_ready())                      -- 20000 true (after 67 ms)
```
In dnx RTOS the I2C chips are used by I2C device files with 1-byte sub-address
(`sub_addr_mode=1`; DAC5571, ADS1100 and ADS1110 without sub-address), the
SPI chips by `dnx.spi.transceive` (one frame per CS activation).
`boards/test.lua` connects them to I2C:2, SPI:4 and port E, tests: `tests/ads8332.lua`,
`tests/dac5571.lua`, `tests/mcp960x.lua`, `tests/as5048b.lua`,
`tests/a1335.lua`, `tests/ads1100.lua`, `tests/ads1110.lua`.

### DRV8711
`models/drv8711.lua` is the stepper motor pre-driver with SPI (mode 0, SCS
active high: `cs_reverse=1` in the configuration of the SPI device): registers
CTRL..STATUS with power-up values, microstepping indexer (1024 states per
electrical cycle, home 45 degrees, full step 71% .. 1/256 step, next valid
state after a change of MODE) driven by STEP/DIR pins or the RSTEP bit,
winding currents `ITRIP * sin/cos` (ITRIP = 2.75 V * TORQUE / (256 * ISGAIN *
RSENSE)), mechanical position of the motor, RESET and SLEEPn pins, stall
detection (back EMF set by the board, sampled at zero-current steps, VDIV,
SDTHR, SDCNT, STD/STDLAT, STALLn, BEMF pin to an ADC channel, internal and
external mode), faults (OCP, PDF, overtemperature, UVLO) with FAULTn:
```lua
local drv = drv8711.new{step = "PF1", dir = "PF2", reset = "PF3", sleep = "PF4",
                        fault = "PF5", stall = "PF6", rsense = 0.1}:attach("SPI:5", "PF0")
drv:connect_bemf("ADC:1", 4)
drv:set_bemf(0.2 * 32)               -- motor slowed down: stall at the next samples
drv:on_step(function(pos) print(drv:angle(), drv:currents()) end)
```
The model has no scale of SDTHR in the datasheet (it is determined
experimentally): `BEMF / VDIV` is compared with `SDTHR * sdthr_lsb` (option,
default 1.8 V / 256). `tests/drv8711.lua` uses the driver by
`dnx.spi.transceive` (16-bit frames) and GPIO port F.

### 1-Wire
1-Wire devices are connected to the 1-Wire bus (`models/onewire.lua`) of the
master model, the DS2482-100 I2C bridge (`models/ds2482.lua`, addresses
0x18..0x1B). The bus is modeled by time slots, not by bytes: in each slot the
master writes one bit (bit 1 is the read slot), every device can pull the line
low and all of them sample the resulting level (wired-AND). The master does
not know commands of devices, so SEARCH ROM and ALARM SEARCH work as on the
real line for any number of devices and any ROM codes, also when the search
is done by single bits (DS2482 `1WSB`) instead of triplets (`1WT`), and READ
ROM with more devices returns the wired-AND of their codes.
```lua
local ds2482 = require("models.ds2482")
local ds18b20 = require("models.ds18b20")

local ow = ds2482.new{}:attach("I2C:0", 0x18)
local s1 = ds18b20.new{serial = 0x00000A1B2C01, temperature = 21.5}:attach(ow)
local s2 = ds18b20.new{serial = 0x00000A1B2C02, parasite = true}:attach(ow)
s1:set_temperature(-10.125)
s2:detach()                       -- hot-plug: disconnected device
ow.ow:set_short(true)             -- 1-Wire line shorted to ground
s1:set_fault("crc", true)         -- wrong CRC of scratchpad
```
The DS2482 model sets the busy bit (`1WB`) for the time of the 1-Wire
operation (reset about 1.15 ms, time slot 72.5 µs) and its results (PPD, SBR,
TSB, DIR, read data) are visible after the operation is finished, so the
driver has to poll the status register as on the hardware (option `timing =
false`: operations are finished immediately). Commands sent while the line is
busy are ignored (a warning is printed). The DS18B20 model supports all ROM
and function commands of the device: conversion time depends on resolution
(read slots return 0 during conversion), the temperature register is 85 °C
after power on, EEPROM (TH, TL, configuration) can be kept in the host file.
Devices with parasite power need the strong pull-up of the master (DS2482
`SPU` bit set before CONVERT T or COPY SCRATCHPAD), otherwise the operation
fails (temperature register is not changed, a warning is printed). Faults:
`set_fault("crc" | "rom_crc" | "mute", on)` of the sensor, short of the line.
Other 1-Wire devices or masters (e.g. DS2482-800, bit-banged GPIO master) can
be written for the same bus interface (described in `models/onewire.lua`).

`models/ds28ec20.lua` is the DS28EC20 20 Kb EEPROM (family 43h) with all
commands and flags of the datasheet: WRITE/READ SCRATCHPAD with E/S register
and inverted CRC16, COPY SCRATCHPAD (authorization by TA and E/S, tPROG 10
ms, AA flag, then alternating 0 and 1), READ MEMORY (sets BS) and EXTENDED
READ MEMORY (CRC16 of each page), PF flag (incomplete address or byte, power
cycle), register page (block protection: write or EPROM mode, block and
register page locks, user EEPROM, manufacturer ID), RESUME and overdrive ROM
commands, optional host file (`file = "ds28ec20.bin"`). `models/ow_eeprom.lua`
is the model of DS2431 and DS2433 memories.
```lua
local m = ds28ec20.new{serial = 0x0000000E0001}:attach(ow)
m:protect(2, "write")              -- block 2 (pages 16..23)
m:set_manufacturer_id(0x1234)
```
`tests/ds28ec20.lua` uses it by `dnx.onewire` transactions and owfs.

In dnx RTOS the DS2482 is used by the I2C device without sub-address, the
1-Wire protocol is implemented by the program or driver (`tests/ds2482.lua`
contains a Lua implementation: reset, byte and bit transfers, triplets,
search by Maxim AN187, MATCH ROM, conversion, scratchpad with CRC):
```
modprobe -i I2C 0 1 /dev/i2c-ow -c address=0x18
```

`models/onewire_uart.lua` is a 1-Wire master on UART (TX and RX connected to
the line by an open drain buffer, or UART in single wire mode): every
character sent by the system is received back with the state of the line, a
character at baud rate below 38400 is the reset pulse (0xF0 is changed by the
presence pulse), at higher baud rate a time slot (0xFF: write 1 / read slot,
0x00: write 0 slot). Optional GPIO pin enables strong pull-up (power of
parasite devices):
```lua
local onewire_uart = require("models.onewire_uart")

local owu = onewire_uart.new{spu = "PB8"}:attach("UART:6")
ds18b20.new{serial = 0x0000000A0003, parasite = true}:attach(owu)
```
In dnx RTOS the bus is handled by the `ONEWIRE` driver (reset, search,
transactions by ioctl, luadnx `dnx.onewire`; `tests/onewire.lua`):
```
modprobe -i ONEWIRE 0 0 /dev/ow0 -c path=/dev/ttyS6,spu_port=1,spu_pin=8
```
```lua
local ow = require("dnx.onewire")
for _, rom in ipairs(ow.search("/dev/ow0")) do print(rom) end
ow.transfer("/dev/ow0", nil, "\x44", 0, 750)            -- CONVERT T, strong pull-up
local sp = ow.transfer("/dev/ow0", rom, "\xBE", 9)      -- READ SCRATCHPAD
```

### NFC
Cards (`models/nfctag.lua`) are put in the RF field of the reader, the PN532
NFC controller (`models/pn532.lua`, I2C address 0x24), as the 1-Wire devices
on the bus of the DS2482. The reader implements the host protocol of UM0701
(status byte and frame in every read transaction, ACK, syntax error frame,
P70_IRQ, waiting InListPassiveTarget, PowerDown and its wake-up sources), the
card implements its memory and commands: MIFARE Classic 1K/4K (access
conditions of the sector trailers, value blocks, the UID in the
authentication) and MIFARE Ultralight (lock bits, OTP). After a NACK or a
failed authentication the card answers nothing until it is selected again,
as the real card.
```lua
local pn532 = require("models.pn532")
local nfctag = require("models.nfctag")

local nfc = pn532.new{card = false, irq = "PD2"}:attach("I2C:0", 0x24)
local card = nfctag.new{type = "mifare1k", uid = {0x04, 0x1D, 0x84, 0x4A},
                        file = "card.bin"}:attach(nfc)
card:set_present(false)           -- card out of the field
card:set_fault("crc", true)       -- answers of the card with a bad CRC
nfctag.new{type = "ultralight"}:attach(nfc)   -- replaces the card
```
In dnx RTOS the PN532 is used by the I2C device without sub-address
(`tests/pn532.lua` is a host controller written in Lua):
```
modprobe -i I2C 0 40 /dev/i2c-nfc -c address=0x24,sub_addr_mode=0
```

### Cameras
`models/ov2640.lua` (OmniVision 2 Mpx) and `models/ov5640.lua` (5 Mpx) are
models of cameras with a parallel interface (DVP) read by the `DCI` driver (see
[dci](#dci)). The model describes the SCCB (I2C) interface of the chip: register
banks of the OV2640 and 16-bit register addresses of the OV5640, chip
identification, software reset and power down, `RESETB` and `PWDN` pins, output
size of the DVP interface, pixel format and JPEG compression. Registers which
the model does not interpret are stored, so the driver of the chip can read them
back; the image processing of the chip (windowing, zoom, scaling, effects,
light modes) is not modeled.

The frame of the camera is a test image of `models/camframe.lua` (color bars
with a gradient, gray scale ramp or grid) built in the pixel format of the
chip: RGB565 (little endian as the framebuffer of the LTDC driver, option
`byte_order = "be"` for the order of the sensor), RGB888, YUV422 (YUYV) and Y8.
In JPEG mode the frame is a baseline JPEG image of the pattern: every 8x8 block
has one color (only the DC coefficient is coded), so the stream is decoded by
every decoder and its length depends on the content and on the quantization
register of the chip, as the stream of the camera (thin lines of the pattern
`grid` are not visible in the compressed image). Frames are built once for the
configuration of the chip and cached, so a capture costs nothing.

```lua
local ov5640 = require("models.ov5640")
local cam = ov5640.new({ pattern = "bars", reset = "PB5", pwdn = "PB6" })
cam:attach("I2C:0", 0x3C)                     -- SCCB (address of the datasheet)
dci.attach("DCI:0", cam)                      -- frames read by the DCI driver

print(cam:resolution())                       -- output size of the DVP interface
print(cam:format())                           -- rgb565, rgb888, yuv422, y8, jpeg
print(cam:register(0x300A))                   -- register of the chip
cam:set_pattern("grid")
cam:on_capture(function(size, w, h, format) end)
```
In dnx RTOS the chip is configured by the I2C driver (sub-address of 1 byte for
the OV2640, 2 bytes for the OV5640: the register address is the file position)
and frames are read from the `DCI` driver:
```
modprobe -i I2C 0 10 /dev/i2c-cam -c address=0x3C,sub_addr_mode=2
modprobe -i DCI 0 0 /dev/video0
```
`tests/camera.lua` (board `boards/test.lua`) tests the models and the driver:
identification of the chips, output size and pixel format set by registers,
frames of the cameras, power down, software reset and the test image of the
driver.

## Board panel
The board can be visualized in a web browser: LEDs, buttons, switches, values
of device models, etc. The board script defines *signals* of the panel (what
is shown and controlled), the look of the panel is defined by HTML pages in
`panel/<page>/` (fully defined by the user: images, CSS, JavaScript). Pages of a
project are in `projects/<name>/sim-env/panel/<page>/`: they are searched before
the pages of the workspace (option `--dir` of `simpanel.py`, passed by
`make run-sim` of the project, `SIM_PANEL_DIR`), a page of the project with the
name of a page of the workspace is used instead of it.
```
make run-sim PANEL=1 SIM_OPTS="--board sim-env/boards/example.lua"
```
then open `http://localhost:8080` (the Docker container uses the host
network on Linux). `PANEL=1` starts `tools/simpanel.py` in background (log:
`build/<project>/simpanel.log`) and the simulator with option `--panel
build/<project>/dnx-panel.sock`. Options: `SIM_PANEL_PORT=<port>` (default 8080),
`PANEL_OPTS="..."` (options of `simpanel.py`, e.g. `--bind 0.0.0.0` to open
the panel from other computers, `--page <name>`).

The panel can be also started manually (e.g. in other terminal):
```
build/example/dnx-sim --disk 0=build/example/sim-romfs.bin:ro --board sim-env/boards/example.lua --panel /tmp/dnx-panel.sock
tools/simpanel.py --socket /tmp/dnx-panel.sock [--port 8080] [--bind 127.0.0.1] [--page <name>] [-v]
```
The panel reconnects automatically after simulator restart (`reboot`); more
browsers can show the panel at the same time.

```
dnx-sim (board script) --Unix socket, JSON lines--> simpanel.py --HTTP, SSE--> browser
                       <------- control changes ---             <--- POST ---
```

### panel (board script)
Signal identifiers contain letters, digits, `_`, `.` and `-`. Values are
booleans, numbers or strings. Options (`opts` table) are sent to the page
(e.g. `label`, `color`, `unit`, `format`, `min`, `max`, `step`), so the page
can use them; options used by the board are described below.

| Function | Description |
|----------|-------------|
| `panel.output(id, pin [, opts])` | shows level of pin seen by the system (e.g. LED), `opts.active_low`: inverted |
| `panel.input(id, pin [, opts])` | control of the panel drives input pin of the system (button, switch), `opts.active_low`: inverted, `opts.value`: initial state |
| `panel.value(id, v [, opts])` | value shown by the panel: initial value or function polled every `opts.period` ms (default 500) |
| `panel.control(id, fn [, opts])` | control of the panel (slider, field, checkbox): `fn(value, id)` is called when the value is changed by the panel, `opts.value`: initial value |
| `panel.set(id, v)` | set value of signal (e.g. in model callback) |
| `panel.get(id)` | current value of signal |
| `panel.page(name)` | page of the panel: directory `panel/<name>/` (default: name of board script, e.g. `example` for `boards/example.lua`) |
| `panel.connected()` | `true` when the panel is connected |
| `panel.on_touch(fn [, lcd_id])` | call `fn(x, y, pressed, lcd_id)` when an LCD of the panel is touched (`pressed`: `false` – released), `lcd_id`: only touch of this LCD (default: all LCDs), see [LCD and touch](#lcd-and-touch) |
| `panel.lcd(id, width, height [, opts])` | LCD of board model (e.g. model of LCD controller) shown by the panel, returns LCD object, see [LCDs of board models](#lcds-of-board-models) |

Changes are sent to the panel at most every 20 ms (the last value of signal
is sent), so very short pulses are not visible.

Example:
```lua
panel.output("LED", "PA0", {active_low = true, color = "#22c55e"})
panel.input("BUTTON", "PA1", {active_low = true})
panel.value("TEMP", function() return sensor:temperature() end, {period = 200, unit = "°C"})
panel.control("TEMP_SET", function(v) sensor:set_temperature(v) end, {min = -20, max = 100, value = 25})
leds:on_change(function(latch) panel.set("LEDS", latch) end)     -- value from model
```

### Pages
The page `panel/<page>/index.html` is served with its files (images, CSS,
scripts) at `/p/<page>/`. Board without its own page is shown by the generic
page `panel/default/` (all signals, open `/p/default/?all` to see it also for
a board with its own page). The page includes the panel client script:
```html
<script src="/panel.js"></script>
```
Elements are connected to signals by attributes (dynamically created elements
are connected by `panel.bind(element)`):

| Attribute | Description |
|-----------|-------------|
| `data-signal="<id>"` | shows value: class `on` (value is true, not zero, not empty), attribute `data-value`; `<img>` with `data-on`/`data-off` changes image; `data-format` sets text (printf-like format, e.g. `%.1f °C`, `0x%02X`, empty: value) |
| `data-lcd="<lcd id>"` | `<canvas>` shows LCD (`ltdc`: LTDC driver, other: LCDs of board models), pointer (mouse, touch screen) is the touch of LCD |
| `data-input="<id>"` | control: button or other element (`data-mode="push"`: `true` while pressed (default), `"toggle"`: changed by click), checkbox (boolean), slider and number field (number), text field and select (string, `data-type="number"`: number); shows current value too |

Classes of `<html>`: `panel-connected`, `panel-disconnected`; elements with
`data-panel-status` show connection state.

JavaScript API (object `panel`):

| Function | Description |
|----------|-------------|
| `panel.on(id, fn)` | call `fn(value, id)` when signal is changed (and immediately with current value), `"*"`: all signals |
| `panel.set(id, value)` | send value of control to the board (`panel.input()`, `panel.control()`) |
| `panel.get(id)` | current value |
| `panel.onInit(fn)` | call `fn(signals)` when board definition is received (also after restart), `signals`: `[{id, kind, ui}]` (`kind`: `output`, `input`, `value`, `control`; `ui`: options) |
| `panel.onStatus(fn)` | call `fn(connected)` when connection with simulator is changed |
| `panel.format(fmt, value)` | printf-like formatting |
| `panel.bind(root)` | connect `data-signal`/`data-input`/`data-lcd` elements of `root` |
| `panel.onLcd(fn)` | call `fn(lcd, id)` when LCD `id` is changed (and immediately for all active LCDs), `lcd`: `{id, w, h, fmt, bg}` or `null` (not active: LTDC driver not initialized, display of model is off) |
| `panel.lcds` | active LCDs: `{[id] = {id, w, h, fmt, bg}}` |
| `panel.touch(lcd_id, x, y, pressed)` | touch of LCD (pixels of LCD), as touch of `<canvas data-lcd="<lcd id>">` |

Example (`panel/example/`):
```html
<img src="img/led-off.svg" data-signal="LED" data-on="img/led-on.svg" data-off="img/led-off.svg">
<button data-input="BUTTON">Button</button>
<span data-signal="TEMP" data-format="%.1f °C"></span>
<input type="range" min="-20" max="100" data-input="TEMP_SET">
<script>
    panel.on("LEDS", function (v) { /* draw 8 LEDs from bits of v */ });
</script>
```

The HTTP interface of `simpanel.py`: `/api/state` (GET, JSON: signals,
values and active LCDs), `/api/set` (POST, JSON `{"id": "...", "value": ...}`),
`/api/touch` (POST, JSON `{"lcd": "tft", "x": ..., "y": ..., "pressed": true}`),
`/events` (server-sent events), e.g.
`curl -d '{"id":"BUTTON","value":true}' localhost:8080/api/set`.

### LCD and touch
The `LTDC` driver of the simulator (enabled in `config/sim-kernel` of the project, size of
the display: `__LTDC_WIDTH__`, `__LTDC_HEIGHT__` in
`config/sim-kernel/arch/posix/ltdc_flags.h`, default 480×272) allocates the
framebuffer in the system memory, the simulator sends changed lines of the
framebuffer to the panel every 50 ms. The API is the same as on STM32F7/H7:
the framebuffer is written by `write()` (file position is offset in the
framebuffer) or directly by its address (`IOCTL_LTDC__GET_FEATURES`), all pixel
formats are shown (`l8` without CLUT: gray scale, alpha is blended with the
background color):
```
modprobe -i LTDC 0 0 /dev/lcd -c pixel_format=rgb565
```
The panel can show more LCDs, all of them are handled the same way and are
identified by id: the LCD of the LTDC driver has id `ltdc`, other LCDs are
defined by the board script (models of displays connected by SPI, I2C,
parallel bus, etc.), see [LCDs of board models](#lcds-of-board-models). The
LCD is shown by `<canvas data-lcd="<id>">` (e.g. `<canvas data-lcd="ltdc">`),
more canvases can show the same LCD (the generic page shows all active LCDs
automatically). Touch of the canvas (mouse or touch screen) is
sent to the board script (`panel.on_touch()`), usually to the model of touch
panel controller which is read by the system, e.g. FT5336 (as on
STM32F746G-DISCO):
```lua
local ft5336 = require("models.ft5336")
local ts = ft5336.new{int = "PA9"}:attach("I2C:0", 0x38)
panel.on_touch(function(x, y, pressed) ts:touch(x, y, pressed) end, "ltdc")
```
The controller is read in dnx RTOS by the `I2C` driver, registers 0x02..0x06:
number of points, X and Y (12 bits), e.g. in the demo:
```
make run-sim PANEL=1 SIM_OPTS="--board sim-env/boards/example.lua --hostfs host=sim-env"
lua /host/demos/lcdpaint.lua
```

### LCDs of board models
`panel.lcd(id, width, height [, opts])` creates a framebuffer in the
simulator and shows it in the panel as LCD `id` (letters, digits, `_`, `.`,
`-`, `ltdc` is used by the LTDC driver, at most 7 LCDs). The framebuffer has
the same layout as the framebuffer of the LTDC driver (lines from the top,
pixels little endian), changed lines are sent to the panel every 50 ms by the
simulator (not by Lua), so the model only writes pixels. The LCD exists until
the board is stopped.

| Option | Description |
|--------|-------------|
| `format` | pixel format: `rgb565` (default), `argb8888`, `rgb888`, `argb1555`, `argb4444`, `l8` (gray scale), `al44`, `al88` |
| `bg` | `{r, g, b}` background color blended with alpha of pixels (default black) |
| `enabled` | `false`: LCD is not shown (e.g. display is off after reset) |

Methods and fields of LCD object (colors are pixel values in the LCD format,
pixels out of LCD are not written):

| Method / field | Description |
|----------------|-------------|
| `lcd:pixel(x, y [, value])` | write pixel (if `value` is given), returns pixel value (`nil`: out of LCD) |
| `lcd:fill(value [, x, y, w, h])` | fill whole LCD or rectangle |
| `lcd:color(r, g, b [, a])` | pixel value of color (components 0..255, alpha default 255) |
| `lcd:write(offset, data)` | write raw bytes (string) at byte offset of framebuffer, returns number of written bytes |
| `lcd:read(offset, len)` | read raw bytes of framebuffer |
| `lcd:enable(on)` | show (`true`) or hide LCD in the panel (display off, sleep), content is kept |
| `lcd:on_touch(fn)` | call `fn(x, y, pressed, id)` when the LCD is touched in the panel |
| `lcd.id`, `lcd.width`, `lcd.height`, `lcd.format`, `lcd.pixel_size`, `lcd.enabled` | properties |

Example (`boards/example.lua`, page `panel/example/`, demo
`demos/tftdemo.lua`) – ST7789 TFT display on SPI:2:
```lua
local st7789 = require("models.st7789")
local tft = st7789.new{id = "tft", width = 240, height = 320, dc = "PB0"}:attach("SPI:2", "PB1")
tft:on_touch(function(x, y, pressed) panel.set("TFT_TOUCH", pressed and x .. ", " .. y or "") end)
```
```html
<canvas data-lcd="tft"></canvas>
<script>
    panel.onLcd(function (lcd, id) { if (id === "tft") { /* lcd === null: display off */ } });
</script>
```
In dnx RTOS the display is used by the SPI device and the D/C pin of GPIO port
B (`/dev/gpiob`, the file is the 32-bit port state):
```
modprobe -i GPIO 1 0 /dev/gpiob
modprobe -i SPI 2 0 /dev/spi-tft -c cs_port=1,cs_pin=1
lua /host/demos/tftdemo.lua
```

### Graphics helpers (gfx)
Models of display controllers that render frames (e.g. EVE: display list,
bitmaps in memory of the controller) use the global table `gfx` of the board
script: pixel loops run in C, the model interprets commands in Lua.
`gfx.memory(size)` is a byte buffer (memory of the controller, bytes 0),
`gfx.canvas(width, height)` is a frame of `0xRRGGBB` pixels with a tag buffer
(touch tags), a scissor rectangle and the current tag, copied to an LCD of the
panel by `canvas:push(lcd)`.

| Memory method | Description |
|---------------|-------------|
| `mem:get(addr)`, `mem:set(addr, byte)` | byte (out of memory: 0, not written) |
| `mem:read(addr, n)`, `mem:write(addr, data)` | string of bytes (`write` returns number of written bytes) |
| `mem:fill(addr, n [, byte])`, `mem:copy(dst, src, n)` | fill (default 0), copy (ranges can overlap) |
| `mem:crc32(addr, n)` | standard CRC-32 |
| `#mem` | size |

| Canvas method / field | Description |
|-----------------------|-------------|
| `cv:scissor(x, y, w, h)` | drawing area (default 2048x2048 at 0, 0, clipped by the canvas) |
| `cv:tag(tag, mask)` | tag written by drawing when `mask` is `true` (default 255, `true`) |
| `cv:clear(color, tag)` | clear scissor area: color and/or tag (`nil`: not cleared) |
| `cv:rect(x0, y0, x1, y1, color [, alpha])` | filled rectangle, corners in pixels (rounded, inclusive) |
| `cv:rrect(x0, y0, x1, y1, radius, color [, alpha])` | rectangle with rounded corners, anti-aliased (radius <= 1: `cv:rect`, larger radius extends the rectangle by `radius - 1`, as `RECTS` with `LINE_WIDTH` of EVE) |
| `cv:disc(x, y, radius, color [, alpha])` | filled circle, anti-aliased (edge at radius: half coverage) |
| `cv:line(x0, y0, x1, y1, half, color [, alpha])` | line of width `2 * half` pixels with round ends, anti-aliased |
| `cv:bitmap(mem, source, format, stride, width, height, x, y, color, alpha [, palette])` | bitmap in EVE format (`BITMAP_LAYOUT`: ARGB1555, L1, L2, L4, L8, RGB332, ARGB2, ARGB4, RGB565, PALETTED565/4444/8) from memory: L formats are the alpha of `color`, other formats are multiplied by `color`; returns `false` for not supported formats |
| `cv:tag_at(x, y)`, `cv:pixel(x, y)` | tag, pixel `0xRRGGBB` |
| `cv:reset()` | black, tags 0, default scissor and tag |
| `cv:push(lcd)` | copy to LCD (converted to its format, only changed rows), returns number of written rows |
| `cv.width`, `cv.height` | size |

Colors are `0xRRGGBB` with alpha 0..255 (default 255), drawing blends
`src * a + dst * (255 - a)` (anti-aliased edges: `a` scaled by coverage of the
pixel, tag written from half coverage) and writes the tag also for transparent pixels
(alpha test of EVE is not modeled).

`gfx.inflater(addr)` is a zlib stream decoder (RFC 1950/1951, e.g. CMD_INFLATE
of EVE) writing to address `addr` of a memory: `z:feed(mem, data)` appends
data of the stream and decodes as far as possible, returns `"more", n, out`
(all `n` bytes belong to the stream, more data are needed), `"done", used,
out, adler_ok` (`used` bytes of data belong to the stream, the rest follows
the stream) or `"error", message, out` (`out`: number of output bytes). The
decoder continues from the beginning of the interrupted deflate block, back
references read the output in memory (no window).

### EVE display
`models/bt817.lua` is a model of the BT817/BT818 EVE display controller: the
SPI host interface (memory reads/writes, host commands), registers, the
command FIFO (`REG_CMD_WRITE` or `REG_CMDB_WRITE` bursts) with memory
commands of the coprocessor (`CMD_MEMWRITE`, `CMD_INFLATE` zlib,
`CMD_APPEND`, `CMD_MEMCRC`, `CMD_GETPTR`, ...) and the display list rendered
at swap to the LCD of the panel (clear, points, lines, rectangles, bitmaps in
RGB/ARGB/luminance/paletted formats, alpha blending, scissor, call/jump/macro).
Widgets of the coprocessor (`CMD_BUTTON`, `CMD_KEYS`, `CMD_SLIDER`, `CMD_DIAL`,
...) are drawn as simple shapes without text; fonts (`CMD_TEXT`,
`CMD_NUMBER`), edge strips, stencil and bitmap transforms are not drawn
(warning once in the simulator output). The LCD is shown when the display is
started (`REG_PCLK` not 0). Touch of the LCD in the panel goes to the touch
registers of the chip (`REG_TOUCH_SCREEN_XY`, extended mode
`REG_CTOUCH_TOUCH*`) and sets the TOUCH interrupt flag. Touch tags work as in
the chip: the display list writes the tag buffer (`TAG`, `TAG_MASK`,
`CLEAR_TAG`, tags of widgets, keys of `CMD_KEYS` have tags of their
characters), `REG_TOUCH_TAG` (and `REG_TOUCH_TAG1..4` in extended mode) is the
tag at the touch point, `CMD_TRACK` reports the value of sliders/dials in
`REG_TRACKER`. Errors of the coprocessor (invalid `CMD_INFLATE` stream, unsupported command)
cause a fault as in BT81x: `REG_CMD_READ` reads `FFFh`, the message is in
`RAM_ERR_REPORT`, the host recovers by `REG_CPURESET`. A burst to
`REG_CMDB_WRITE` longer than the free space is processed during the transfer
(as by the chip). `RAM_CMD` is a ring: a write to `RAM_CMD + REG_CMD_WRITE`
(EVE host libraries, e.g. FT81x HAL) wraps from `308FFFh` to `308000h`.
`COLOR_MASK` without color channels draws only tags (alpha masks are not
visible), `CMD_LOADIMAGE` skips the JPEG/PNG image (not decoded). Options and
methods are described in the model file.

Example (`boards/example.lua`, page `panel/example/`, demo
`demos/evedemo.lua`) – BT817 on SPI:3, CS PD0, INT_N PD1:
```lua
local bt817 = require("models.bt817")
local eve = bt817.new{id = "eve", width = 480, height = 272, int = "PD1"}:attach("SPI:3", "PD0")
panel.on_touch(function(x, y, pressed) eve:touch(x, y, pressed) end, "eve")
```
In dnx RTOS registers and memory are accessed by full duplex transfers
(`dnx.spi.transceive()`, read: 3 address bytes, dummy byte and data):
```
modprobe -i SPI 3 0 /dev/spi-eve -c cs_port=3,cs_pin=0,mode=0
lua /host/demos/evedemo.lua
```
The demo uses touch tags: button (tag 1), keys and a tracked slider. Frames are
rendered in C by `gfx` (RAM_G and the command FIFO are `gfx.memory` buffers,
the frame is a `gfx.canvas`): 480x272 frame about 1-2 ms, 800x1280 frame with
a full screen L4 bitmap about 11 ms; a swap of the same display list without
RAM_G changes is not rendered again (`tests/bt817.lua` prints the times). `tests/bt817.lua` (board
`boards/test.lua`) tests the model as an EVE host driver.

## Writing device models
A device model is a Lua module in `models/` loaded by the board script by
`require("models.<name>")`. The board engine calls methods of the device
(I2C: `select`, `write`, `read`, `stop`; SPI: `select`, `transfer`,
`deselect`, see [i2c](#i2c) and [spi](#spi)), GPIO lines of the device (INT,
D/C, RESET, chip enable, ...) are handled by the [gpio](#gpio) API, timing
(write cycle, conversion time) by `host.time_ms()` and `host.timer()`, and
the device can be shown or controlled by the [board panel](#board-panel).

### Structure of model
The convention of existing models:
- the file starts with a comment: usage, options of `new()`, supported
  commands/registers, methods and fields (this is the documentation of the
  model),
- the module returns table `M` with `M.new(opts)`: creates the device object
  (table with metatable), options are checked (`error()`/`assert()` with the
  model name in the message),
- `dev:attach(bus, address_or_cs)` connects the device to the bus and returns
  the device (`local d = model.new{...}:attach("SPI:0", "PA7")`),
- protocol methods are called by the engine, host side methods are used by
  the board script and tests (e.g. `set_temperature()`, `touch()`,
  `read_byte()`), callbacks of changes are registered by `dev:on_change(fn)`,
- state kept in host files: loaded in `new()`, saved after changes (delayed
  by `host.timer()`, not after every byte) and at exit (`host.on_exit()`),
  paths relative to the board script are built from `host.dir`,
- no global variables: the board can contain more instances of the model.

Skeleton of SPI device with INT output (open drain, active low):
```lua
local M = {}
local DEV = {}
DEV.__index = DEV

function M.new(opts)
    opts = opts or {}
    local d = setmetatable({}, DEV)
    d.mode = {[0] = true, [3] = true}   -- supported SPI modes
    d.int = opts.int                    -- INT pin (input of the system), optional
    d.regs = {}
    if d.int then gpio.set(d.int, true) end
    return d
end

function DEV:select() self.state = "cmd" end      -- CS activated: new command

function DEV:transfer(byte)
    if self.state == "cmd" then
        self.cmd, self.state = byte, "data"
        return 0xFF                     -- byte sent to the system
    end
    -- data of command ...
    return self.regs[self.cmd] or 0
end

function DEV:deselect() self.state = nil end      -- CS deactivated: execute command

function DEV:interrupt(active)
    if self.int then gpio.set(self.int, not active) end
end

function DEV:attach(bus, cs)
    spi.attach(bus, cs, self)
    return self
end

return M
```

Rules of the engine that the model can rely on:
- all callbacks (bus methods, GPIO changes, timers, panel controls) are
  called one by one in the board thread, so the model does not need locks,
- GPIO changes of the system are handled before a bus transfer that the
  system started later (e.g. D/C or CS pin set before the SPI transfer), so
  the model can keep pin levels from `gpio.on_change()` (initial level:
  `gpio.get()`),
- a bus transfer of the system waits for the model, so a model method should
  be fast (no loops waiting for time): timing is simulated by time stamps
  (e.g. busy until `host.time_ms() + write_time`) or timers,
- the system can release CS between a command and its data (e.g. `write()`
  of the command and `read()` of the result are two transfers of the SPI
  driver), so models of devices that keep the command state across CS (LCD
  controllers) do not reset it in `select()`,
- an error in a method is printed with traceback and the board works
  further (I2C: transfer is not acknowledged).

### Model of display
A display model joins the bus protocol of the controller with an LCD of the
panel (`models/st7789.lua`):
- `new()` creates the LCD by `panel.lcd(opts.id, width, height, {enabled =
  false})`, so the panel shows the display only after initialization by the
  system (e.g. SLPOUT and DISPON), commands that switch the display off call
  `lcd:enable(false)`,
- the D/C pin is followed by `gpio.on_change()`: in `transfer()` low level
  means command, high level data (parameters, pixels),
- the address window (CASET/RASET or similar commands) and the write pointer
  are kept by the model, pixels of RAMWR are converted to the LCD format
  (`lcd:color()`, or directly when the formats are the same) and written by
  `lcd:pixel()`; the orientation (MADCTL) is applied to coordinates, the LCD
  in the panel has the physical orientation of the display,
- reads of the controller (ID, status) return data from `transfer()`,
- touch of the LCD in the panel is passed to the model of the touch
  controller (`lcd:on_touch()` or `panel.on_touch(fn, id)`), the system reads
  it by its bus (e.g. FT5336 by I2C, see [LCD and touch](#lcd-and-touch)).

A display with own memory layout (monochrome OLED with pages, e.g. SSD1306)
keeps its memory in Lua and writes changed pixels to the LCD
(`lcd:pixel(x, y, on and white or black)`), a display with the framebuffer in
the LCD format can write whole lines by `lcd:write(offset, data)`. A
controller that renders frames from commands and its memory (graphics
controllers, e.g. EVE) keeps the memory in `gfx.memory`, draws to
`gfx.canvas` and copies the frame by `canvas:push(lcd)` (see
[Graphics helpers](#graphics-helpers-gfx), `models/bt817.lua`).

### Testing models
Behavior of the model can be checked in the board script (calls of the
methods, `print()`), by the generic panel page (`/p/default/?all`) and by test
programs executed in dnx RTOS. Automatic tests (`make test-sim`,
`tools/simtest.py`) use the board `boards/test.lua`: a new model is attached
there, a test program in `tests/` uses the device by the driver of dnx RTOS
(e.g. `tests/spilcd.lua` for the ST7789 model) and prints the SUMMARY line
(`testlib.lua`), the test is added to the list `simtest.toml` (fields are
described in the file). Tests which need more than a program (e.g. data
received by the panel socket: pixels of the LCD) are in `tools/simtest.py`.

### Models and tests of a project
This directory contains models, boards and tests of the workspace (dnx RTOS).
Models, boards and tests of a project (e.g. of a company which develops a
product on the workspace) are kept in the project, so they are not mixed with
the tests of dnx RTOS:
```
projects/<name>/sim-env/
  boards/<board>.lua    board of the project
  models/<model>.lua    models of the project
  tests/<test>.lua      test programs (executed in dnx RTOS)
  panel/<page>/         pages of the board panel (simpanel.py --dir)
  simtest.toml          list of tests (tools/simtest.py --suite)
```
A board of the project uses its own models and models of the workspace by the
same `require("models.<name>")`: modules are searched in the directory of the
board script, in its parent (`projects/<name>/sim-env`) and in the directories
of the environment variable `DNX_SIM_PATH` (`sim-env` of the workspace, set by
make and `tools/simtest.py`). A model of the project with the name of a model
of the workspace is used instead of it.

`simtest.toml` lists the tests (see the header of `tools/simtest.py`):
```toml
name = "dryer"                                  # prefix of test names (default: name of the project)
sim = "build/dryer/dnx-sim"                     # simulator and ROMFS image of the project
rom = "build/dryer/dryer-hmi-sim-romfs.bin"     # (default: of the example project)
board = "boards/dryer.lua"

[[test]]
name = "heater"                                 # test "dryer: heater"
cmd = "lua heater.lua"                          # executed in /host/tests, prints SUMMARY line
timeout = 60
```
Test programs can use `testlib.lua` of the workspace (`require("testlib")`, it
is copied to `/host/tests` when the project has no own). Each project is
tested in its own simulator, the tests of dnx RTOS are not executed with option
`--no-dnx`:
```
python3 tools/simtest.py --no-dnx --suite projects/dryer/sim-env    # tests of the project
python3 tools/simtest.py                                            # tests of dnx RTOS
```
