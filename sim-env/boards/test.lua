--[[----------------------------------------------------------------------------
  Board used by automatic tests (tools/simtest.py, test programs tests/gpio.lua,
  tests/i2c.lua, tests/i2cee.lua, tests/spi.lua, tests/spiee.lua,
  tests/sdcard.lua, tests/norflash.lua, tests/onewire.lua, tests/onewire_ds2482.lua, tests/owfs.lua, tests/w5500.lua, tests/inet2.lua, tests/adc.lua, tests/ds2482.lua, tests/mcp23s17.lua, tests/uart.lua,
  tests/pwm.lua, tests/irq.lua, tests/ads112c04.lua,
  tests/ads8332.lua, tests/mcp960x.lua, tests/a1335.lua, tests/as5048b.lua,
  tests/dac5571.lua, tests/ds28ec20.lua, tests/ads1100.lua, tests/ads1110.lua,
  tests/drv8711.lua, tests/net.lua).

  GPIO connections (system outputs -> system inputs):
    PA0  -> PA8   inverter
    PA1  -> PA9   wire
    PA10          pull-up (always high)
    PA11          pulse generator (toggled every 20 ms)
    PA2  -> PA12  T flip-flop (toggled by rising edge of PA2)

  I2C:0:
    0x00  general call of ADS112C04 converter (06h: reset)
    0x18  DS2482-100, 1-Wire bus "a": DS18B20 sensors 1..7 (6: parasite
          power, 7: family 0x10), sensor 8 is connected by test (hot-plug),
          tests/ds2482.lua
    0x19  DS2482-100, 1-Wire bus "b": DS18B20 sensor 9
    0x1C  DS2482-800 (ONEWIRE driver, tests/onewire_ds2482.lua, owfs.lua):
          channel 0: DS18B20 sensor 1, channel 3: sensors 2 and 3 (3: parasite
          power), channel 5: EEPROMs DS2431, DS2433, DS28EC20
          (models/ow_eeprom.lua, models/ds28ec20.lua, memories 1..3), other channels without
          devices; control commands "ow8 temp <n> <C>", "ow8 attach <n>",
          "ow8 detach <n>", "ow8 short <ch> <0|1>", "ow8 fault <n> crc
          <count of reads>", "ow8 powercycle <n>", "owm protect <n> <page> <write|eprom|none>",
          "owm read <n> <addr> <len>" (hex), "owm fill <n> <hex byte>",
          "owm copies <n>", "owm attach <n>", "owm detach <n>"
    0x20  PCF8574, P0..P3 connected to P4..P7, INT -> PA13
    0x30  1-Wire and GPS test control: write of text command, read of response
          (text terminated by 0): "init", "powercycle", "list",
          "temp <n> <C>", "attach <n>", "detach <n>", "short <a|b> <0|1>",
          "fault <n> <crc|rom_crc|mute> <0|1>", "gps fix <0|1>",
          "gps pos <lat> <lon> <alt>", "gps motion <knots> <course>",
          "gps power <0|1>", "gps time" (board time in ms), "net ..."
          (Ethernet, see below)
    0x24  PN532 NFC controller, P70_IRQ -> PD2, MIFARE Classic 1K card
          (models/nfctag.lua), tests/pn532.lua; control commands "nfc ..."
          (see OW_COMMANDS.nfc)
    0x40  ADS112C04 ADC (AVDD 3.3 V, AIN1 0.25 V, AIN3 1.0 V), tests/ads112c04.lua
    0x48  LM75 (21.5 C), OS -> PA14, PA3 = 1 heats sensor to 90 C
    0x50  24C256 (I2CEE driver and eefs)
    0x51  24C32 (raw access tests)
  I2C:1:
    0x2C  MAX3107, chip 1 (crystal 1.8432 MHz, IRQ -> PB13,
          tests/max310x.lua)
    0x2D  MAX3107 with wrong revision ID 0x00 (chip detection test)
    0x6C  MAX3109, chip 3 (UART 1 at 0x5C, external clock 3.6864 MHz)
    0x50  24C02
    0x30  OV2640 camera (SCCB, 1 byte register address), PWDN <- PD3, frames of
          the camera are read by the DCI driver from DCI:0, tests/camera.lua
    0x3C  OV5640 camera (SCCB, 2 byte register address), RESETB <- PD4 (low
          level: chip in reset), frames: DCI:1, test image "gray"

  DCI (camera interfaces of the DCI driver, tests/camera.lua):
    DCI:0  OV2640 (I2C:1 0x30)
    DCI:1  OV5640 (I2C:1 0x3C)
    DCI:2  no camera model (test image of the driver)
    control commands "cam <0|1> size" ("<width> <height>"), "cam <n> format",
    "cam <n> frames" (number of captured frames), "cam <n> pattern
    <bars|gray|grid>", "cam <n> reg <addr> [<bank>]" (register of the chip),
    "cam <n> capture" ("<bytes> <width> <height> <format>")

  UART (UART:1 /dev/ttyS1 is used by tools/simtest.py --uart 1=<pty>):
    UART:2 /dev/ttyS2  echo (transmission timing), "?cfg\n" is answered by
                      configuration: "<baud> <parity> <stop bits>\n"
    UART:3 /dev/ttyS3  NMEA GPS (38400 8N1, fix every 200 ms, start time
                      2026-01-01 12:00:00 UTC, 52.2297 N 21.0122 E 100 m)
    UART:4 /dev/ttyS4  serial line of MAX3109 (chip 0) UART 0 (SPI:1)
    UART:5 /dev/ttyS5  serial line of MAX3109 (chip 0) UART 1 (SPI:1)
    UART:6 /dev/ttyS6  1-Wire master (ONEWIRE driver, tests/onewire.lua): DS18B20
                      sensors 1..3 (3: parasite power), strong pull-up <- PB8;
                      control commands "owu temp <n> <C>", "owu short <0|1>",
                      "owu attach <n>", "owu detach <n>"

  Ethernet (network of the simulator 192.168.77.0/24, system 192.168.77.2),
  tests/net.lua:
    192.168.77.50  netdev: ping, UDP echo port 7 (answer in upper case), TCP
                   echo port 7, TCP source port 19 (sends "net src <n>" bytes
                   of pattern: byte i = i % 251, then closes), TCP sink port 9
                   (counts received bytes)
    192.168.77.51  UDP sensor: broadcast "T=<value>" to port 5000 (500 ms,
                   enabled by test)
    192.168.77.52  UDP sensor: unicast to the system port 5001, text by format
                   function "S52 <value> #<datagram number>", no periodic
                   transmissions (only after change and on request), value
                   also by the panel (P_ETH)
    control commands (I2C:0 0x30): "net sensor <value>", "net sensor_en <0|1>",
    "net sensor_tx" (number of datagrams), "net sensor_send", "net sensor2
    <value>", "net sensor2_send", "net sensor2_tx", "net src <n>", "net sink" (last
    connection: "<bytes> <sum32> <closed 0|1>"), "net connect <ip> <port> <text>"
    (TCP client sends text and closes), "net client" (state of client:
    "connecting", "sent", "refused", ...), "net udp <ip> <port> <text>",
    "net ping <ip>", "net pingres" ("ok <ms>", "fail", "pending"), "net conns",
    "net mdns <name> <A|AAAA|PTR|SRV|TXT> [ip]" (mDNS query from port 5353 to 224.0.0.251
    or to ip,
    answers of all responses: "net mdnsres" (number), "net mdnsres <n>" ->
    "<type> <name> <data>[ bye]"),
    (open TCP connections of 192.168.77.50)

  SPI:0 (CS pins, active low):
    PA4   test memory A: returns data of the last write transaction (mode 0)
    PA6   test memory B (mode 0)
    PA7   25LC256 EEPROM (SPIEE driver)
    PA15  SD card SDHC 16 MiB (SDSPI driver)
    PA17  SD card SD v1 2 MiB (SDSPI driver)
    PB3   W25Q16 NOR flash 2 MiB, SFDP (NORFLASH driver, tests/norflash.lua)
    PB4   MX25L8005 NOR flash 1 MiB, no SFDP, deep power-down at start
    PB5   W25Q256 NOR flash 32 MiB, 4-byte address instructions
    PB6   SST26VF016 NOR flash 2 MiB, block protection set at power-up
    PB7   no device (NOR flash detection test)
    PB9   W5500 Ethernet controller (W5500 driver, tests/w5500.lua,
          tests/inet2.lua), RSTn <- PB10, INTn -> PB11, connected to Ethernet segment "lan2"
          (192.168.78.0/24, separated from the network of /dev/eth):
          192.168.78.50 netdev (ping, UDP echo port 7 in upper case, TCP echo
          port 7), 192.168.78.51 netdev (ping); control commands "w5500 link
          <0|1>", "w5500 stats" ("<sent> <received> <dropped>"), "net2 ping
          <ip>" (ping from 192.168.78.50), "net2 pingres"; hardware sockets
          (sim-env/inethw): TCP source, sink, DHCP and DNS server, mDNS client
          and host net2dev.local of net2
          control command "nor <n> stats" (n: 3..6 = PB3..PB6): "<sector
          erases> <page programs>"
  SPI:1:
    PA16  74HC595 (CS = RCLK), outputs QA..QH -> PA20..PA27
    PA29  MAX3109, chip 0 (external clock 3.6864 MHz), RST <- PA30, IRQ
          -> PB12, serial
          lines of UARTs -> UART:4, UART:5, tests/max310x.lua; control commands
          "max310x <chip> <uart> format" ("<baud> <data bits> <parity> <stop
          bits>" or "none"), "max310x <chip> <uart> reg <addr>" (register
          value), "max310x <chip> <uart> cts <0|1>" (CTS input), "max310x
          <chip> <uart> rts" (RTS output: 0|1)
    PA31  MAX3108, chip 2 (external clock 3.6864 MHz)
  SPI:2 (/dev/spi-none: no devices on its CS):
    PB2   MCP23S17 #0 (address 0) and #1 (address 1) on one CS, RESET <- PC16,
          tests/mcp23s17.lua:
          #0: GPA0..GPA7 -> PC0..PC7, PC8..PC15 -> GPB0..GPB7, INTA -> PC17,
              INTB -> PC18
          #1: GPA0..GPA7 -> GPB0..GPB7 (wire), INTA -> PC18 (shared with INTB of
              #0, wired-AND), INTB -> PC19
  SPI:3:
    PB1   ST7789 LCD 240x320 (LCD "tft" of the panel), D/C -> PB0,
          tests/spilcd.lua
    PD0   BT817 EVE3 video controller 480x272 (LCD "eve" of the panel), INT_N
          -> PD1, tests/bt817.lua; control commands "eve pixel <x> <y>" (pixel
          of LCD, RGB565 hex), "eve touch <x> <y> <0|1>", "eve touch_slot <n> <x>
          <y> <0|1>", "eve skipped" (swaps without render), "eve shown" (LCD
          shown in the panel)

  I2C:2 (sensors and converters, control commands of the test control device
  I2C:0 0x30, see below):
    0x0C  A1335 angle sensor (I2C interface, angle 200 deg), tests/a1335.lua
    0x18  DS2482-100, 1-Wire bus: DS28EC20 EEPROMs 1 (serial 0x0000000E0001)
          and 2 (0x0000000E0002), models/ds28ec20.lua, tests/ds28ec20.lua
    0x40  AS5048B magnetic rotary encoder (angle 30 deg), tests/as5048b.lua
    0x00  general call of ADS1100 and ADS1110 converters (06h: reset)
    0x48  broadcast address of DAC5571 converters
    0x49  ADS1100A1 converter 0 (VDD 3.3 V), input: VOUT of DAC5571 0,
          tests/ads1100.lua
    0x4A  ADS1110A2 converter (internal reference 2.048 V), input: VOUT of
          DAC5571 1, tests/ads1110.lua
    0x4B  ADS1100A3 converter 1 (VDD 5 V, input -1.25 V)
    0x4C  DAC5571 0 (VDD 3.3 V), VOUT -> ADS8332 0 channel 6
    0x4D  DAC5571 1 (VDD 5 V), VOUT -> ADS8332 0 channel 7, tests/dac5571.lua
    0x60  MCP9600 thermocouple converter 0 (hot junction 100 C, cold junction
          22.5 C), ALERT1 -> PE5, ALERT2 -> PE6, tests/mcp960x.lua
    0x67  MCP9601 thermocouple converter 1 (hot junction 250 C, cold junction
          25 C), open/short circuit detection
  SPI:4:
    PE0   ADS8332 0 (VREF 4.096 V, channels 0..5: 0.5 V * channel), CONVST <-
          PE1, EOC/INT -> PE2, RESET <- PE3; CDI <- SDO of ADS8332 1 (daisy
          chain, the same CS and CONVST, channels: 4.0 V - 0.5 V * channel),
          tests/ads8332.lua
    PE9   A1335 angle sensor (SPI interface, mode 3, angle 45 deg)
  control commands: "ads <0|1> in <ch> <volts>", "ads <n> cfr" (hex), "ads <n>
  conv" (number of conversions), "ads <n> power", "ads init" (inputs and
  configuration of both converters); "mcp <0|1> temp <hot> [<cold>]", "mcp
  <n> fault <open|short|none>", "mcp <n> conv", "mcp init" (new converters in
  power-on state); "enc angle
  <deg>", "enc speed <rpm>", "enc field <mT>", "enc otp" ("<zero> <address
  bits> <0|1 burned>"), "enc addr" (hex), "enc power" (power cycle), "enc
  new" (new chip at 0x40); "a1335 <spi|i2c> angle <deg>", "a1335 <n> speed
  <rpm>", "a1335 <n> field <G>", "a1335 <n> temp <C>", "a1335 <n> error
  <name> <0|1>", "a1335 <n> mode", "a1335 <n> eeprom <addr>" (hex), "a1335
  <n> power"; "dac <0|1>" ("<code> <mode> <volts|hiz>"), "dac <n> updates";
  "ds28 <1|2> read <addr> <len>" (hex), "ds28 <n> protect <block>
  <write|eprom|none>", "ds28 <n> lock <blocks|registers>", "ds28 <n> es"
  (hex), "ds28 <n> copies", "ds28 <n> od" (0|1), "ds28 <n> mid <hex>", "ds28
  <n> fault <crc|mute> <0|1>", "ds28 <n> power", "ds28 <n> new" (erased chip);
  "ads1100 <0|1>" ("<output> <configuration hex> <conversions>"), "ads1100
  <n> in <volts>", "ads1100 <n> vdd <volts>", "ads1100 <n> attach|detach",
  "ads1100 init" (power-up state and inputs of both converters); "ads1110" ("<output> <configuration
  hex> <conversions>"), "ads1110 in <volts>", "ads1110 init" (power-up state,
  input: VOUT of DAC5571 1); "ads112c04 init" (power-up state and inputs),
  "ads112c04 in <pin> <volts>", "ads112c04 temp <C>", "ads112c04 avdd
  <volts>", "ads112c04 ref <volts>", "ads112c04 reg <0..3>" (hex),
  "ads112c04 output", "ads112c04 conv", "ads112c04 drdy", "ads112c04
  pd", "ads112c04 cnt", "ads112c04 attach|detach", "ads112c04" (describe)
  SPI:5:
    PF0   DRV8711 stepper motor driver (SCS active high, mode 0, RSENSE 0.1
          Ohm, 200 steps per revolution): STEP <- PF1, DIR <- PF2, RESET <- PF3,
          SLEEPn <- PF4, FAULTn -> PF5, STALLn -> PF6, BEMF -> ADC:1 channel 4,
          tests/drv8711.lua
  control commands: "drv pos" (microsteps 1/256), "drv angle" (degrees of
  the motor), "drv el" (electrical angle), "drv cur" ("<AOUT> <BOUT>" A),
  "drv steps", "drv en" (0|1: outputs enabled), "drv bemf <volts>", "drv vm
  <volts>", "drv fault <ots|ocp_a|ocp_b|pdf_a|pdf_b> [0|1]", "drv init"
  (power-up state, VM 24 V, back EMF 0 V)

  ADC (ADC driver, tests/adc.lua): ADC:0 channels 0..3: 0 V, 1.65 V, 3.3 V,
  1.0 V, ADC:1 channel 0: 0.5 V, temperature sensors 25 C; control commands
  "adc <n> <channel> <volts>", "adc <n> temp <C>"

  PWM (PWM driver, tests/pwm.lua): control commands "pwm <n> <channel>"
  (settings of channel: "<on|off> <frequency> <duty>"), "pwm log [clear|count]"
  (changes of PWM:0 channel 1: "<value>/<reload + 1>" or "off")

  IRQ (IRQ driver, tests/irq.lua): PG9 -> line 9 (system output), PG1 ->
  inverter -> PG8 -> line 8; control commands "irq <line>" (counter of the
  line), "irq <line> set <count>", "irq <line> run <0|1>" (line counts 100
  pulses per second while running), "irq <line> connect <pin|none>", "irq
  <line> drive <pin> <0|1|z> ..." (levels of pin driven by the board)

  Buses generated by software on GPIO port H (SOFTI2C and SOFTSPI drivers,
  tests/softi2c.lua, tests/softspi.lua), decoded bit by bit:
  I2C:8 (SCL PH0, SDA PH1):
    0x48   LM75 (21.5 C)
    0x50   24C256 EEPROM
    0x2A5  LM75 (30 C, 10-bit address)
    control commands "softi2c stretch <ms>" (SCL held low after address),
    "softi2c hang <pulses>" (SDA held low for the number of SCL pulses),
    "softi2c errors" (START or STOP inside a byte)
  SPI:8 (SCK PH2, MOSI PH3, MISO PH4):
    PH5   test memory: returns data of the last write transaction, control command
          "softspi mode <0..3>" (SPI mode of the memory), "softspi lsb <0|1>"
    PH6   25LC256 EEPROM
    PH7   SD card SD v1 2 MiB
    PH8   test memory, CS active high

  Panel (tools/simtest.py, test of panel protocol, tests/panel.lua):
    P_OUT  shows PA18 (system output)
    P_IN   drives PA19 (system input)
    P_VAL  value, P_CTL control (P_VAL = 2 * P_CTL)
    P_ETH* controls of UDP sensor 192.168.77.52 (udp_sensor.panel())
    touch of LCD "ltdc" (LTDC driver) -> FT5336 (I2C:0 0x38, INT -> PA28), tests/lcd.lua
    touch of LCD "tft" (ST7789) -> P_TOUCH value: "<x> <y> <0|1> <lcd id>"
------------------------------------------------------------------------------]]

local eeprom = require("models.24cxx")
local pcf8574 = require("models.pcf8574")
local lm75 = require("models.lm75")
local spiee = require("models.25xx")
local sdcard = require("models.sdcard")
local norflash = require("models.norflash")
local hc595 = require("models.74hc595")
local ft5336 = require("models.ft5336")
local st7789 = require("models.st7789")
local ds2482 = require("models.ds2482")
local ds18b20 = require("models.ds18b20")
local mcp23s17 = require("models.mcp23s17")
local nmea_gps = require("models.nmea_gps")
local netdev = require("models.netdev")
local udp_sensor = require("models.udp_sensor")
local bt817 = require("models.bt817")
local max310x = require("models.max310x")
local onewire_uart = require("models.onewire_uart")
local ow_eeprom = require("models.ow_eeprom")
local w5500 = require("models.w5500")
local pn532 = require("models.pn532")
local nfctag = require("models.nfctag")
local ov2640 = require("models.ov2640")
local ov5640 = require("models.ov5640")
local ads8332 = require("models.ads8332")
local mcp960x = require("models.mcp960x")
local a1335 = require("models.a1335")
local as5048b = require("models.as5048b")
local dac5571 = require("models.dac5571")
local ds28ec20 = require("models.ds28ec20")
local ads1100 = require("models.ads1100")
local ads1110 = require("models.ads1110")
local ads112c04 = require("models.ads112c04")
local drv8711 = require("models.drv8711")

gpio.connect("PA0", "PA8", true)
gpio.connect("PA1", "PA9")

gpio.set("PA10", true)

local pulse = false
host.timer(20, function()
    pulse = not pulse
    gpio.set("PA11", pulse)
end, true)

local q = false
gpio.set("PA12", q)
gpio.on_change("PA2", function(level)
    if level then
        q = not q
        gpio.set("PA12", q)
    end
end)

-- I2C:0
local io8 = pcf8574.new({ int = "PA13" }):attach("I2C:0", 0x20)
io8:on_change(function(latch)
    for n = 0, 3 do
        io8:drive(n + 4, (latch >> n) & 1 == 1)
    end
end)

local sensor = lm75.new({ temperature = 21.5, os = "PA14" }):attach("I2C:0", 0x48)
gpio.on_change("PA3", function(level)
    sensor:set_temperature(level and 90 or 21.5)
end)

eeprom.new({ type = "24c256" }):attach("I2C:0", 0x50)
eeprom.new({ type = "24c32" }):attach("I2C:0", 0x51)

-- PN532 NFC controller with a simulated MIFARE Classic 1K card (tests/pn532.lua),
-- the card is controlled by the test control device ("nfc ..." commands)
local nfc = pn532.new({ irq = "PD2" }):attach("I2C:0", 0x24)

-- I2C:0: DS2482-100 bridges with DS18B20 sensors, ROM codes are selected for
-- SEARCH ROM: discrepancies in the family code, in the first and last bits of
-- serial number, sensors that differ only in CRC
local ow = { a = ds2482.new({}):attach("I2C:0", 0x18), b = ds2482.new({}):attach("I2C:0", 0x19) }

local OW_SENSORS = {
    { bus = "a", serial = 0x000000000001, temperature = 25.0625 },
    { bus = "a", serial = 0x000000000003, temperature = -10.5 },
    { bus = "a", serial = 0x800000000001, temperature = 0 },
    { bus = "a", serial = 0x800000000000, temperature = 125 },
    { bus = "a", serial = 0x7FFFFFFFFFFF, temperature = -55 },
    { bus = "a", serial = 0x0000A1B2C3D4, temperature = 21.5, parasite = true },
    { bus = "a", serial = 0x000000000001, temperature = 30, family = 0x10 },
    { bus = "a", serial = 0x123456789ABC, temperature = 40, unplugged = true },
    { bus = "b", serial = 0x00000000BEEF, temperature = 22.25 },
}

local sensors = {}

local function ow_init()
    for _, s in ipairs(sensors) do
        s:detach()
    end
    for n, o in ipairs(OW_SENSORS) do
        sensors[n] = ds18b20.new({
            serial = o.serial,
            family = o.family,
            temperature = o.temperature,
            parasite = o.parasite,
        })
        if not o.unplugged then
            sensors[n]:attach(ow[o.bus])
        end
    end
    ow.a.ow:set_short(false)
    ow.b.ow:set_short(false)
end

ow_init()

-- I2C:0 0x1C: DS2482-800 used by the ONEWIRE driver (tests/onewire_ds2482.lua)
local ow8 = ds2482.new({ channels = 8 }):attach("I2C:0", 0x1C)
local ow8_sensors = {
    { ch = 0, s = ds18b20.new({ serial = 0x0000000C0001, temperature = 18.5 }) },
    { ch = 3, s = ds18b20.new({ serial = 0x8000000C0002, temperature = 26 }) },
    { ch = 3, s = ds18b20.new({ serial = 0x0000000C0003, temperature = 5.5, parasite = true }) },
}
for _, o in ipairs(ow8_sensors) do
    o.s:attach(ow8.channel[o.ch + 1])
end

-- channel 5 of DS2482-800: 1-Wire EEPROMs (tests/owfs.lua)
local owm = {
    ow_eeprom.new({ type = "ds2431", serial = 0x0000000D0001 }),
    ow_eeprom.new({ type = "ds2433", serial = 0x0000000D0002 }),
    ds28ec20.new({ serial = 0x0000000D0003, spu = true }),
}
for _, m in ipairs(owm) do
    m:attach(ow8.channel[6])
end

local function sensor(n)
    return assert(sensors[tonumber(n)], "no sensor " .. tostring(n)), OW_SENSORS[tonumber(n)]
end

local OW_COMMANDS = {
    init = function()
        ow_init()
    end,
    powercycle = function()
        for _, s in ipairs(sensors) do
            s:power_cycle()
        end
    end,
    list = function()
        local t = {}
        for n, s in ipairs(sensors) do
            local rom = {}
            for i, b in ipairs(s:rom()) do
                rom[i] = string.format("%02X", b)
            end
            t[#t + 1] = string.format(
                "%d %s %d %s %.4f %d",
                n,
                OW_SENSORS[n].bus,
                s.bus and 1 or 0,
                table.concat(rom),
                s:temperature(),
                s.parasite and 1 or 0
            )
        end
        return table.concat(t, "\n")
    end,
    temp = function(n, c)
        sensor(n):set_temperature(assert(tonumber(c), "temperature"))
    end,
    attach = function(n)
        local s, o = sensor(n)
        s:attach(ow[o.bus])
    end,
    detach = function(n)
        sensor(n):detach()
    end,
    short = function(bus, on)
        assert(ow[bus], "no bus " .. tostring(bus)).ow:set_short(on == "1")
    end,
    fault = function(n, name, on)
        sensor(n):set_fault(name, on == "1")
    end,
}

-- UART:2: echo, UART:3: GPS (UARTs connected by simulator option --uart are not used)
local echo = { pending = "" }
function echo:receive(data)
    local out = {}
    for ch in data:gmatch(".") do
        local p = self.pending .. ch
        if p == "?cfg\n" then
            local c = uart.config("UART:2")
            out[#out + 1] = string.format("%d %s %d\n", c.baud, c.parity, c.stop_bits)
            p = ""
        elseif ("?cfg\n"):sub(1, #p) ~= p then
            out[#out + 1] = p -- not a query: echo
            p = ""
        end
        self.pending = p
    end
    if #out > 0 then
        uart.send("UART:2", table.concat(out))
    end
end
if uart.available("UART:2") then
    uart.attach("UART:2", echo)
end

local gps = nmea_gps.new({
    baud = 38400,
    rate = 200,
    start_time = 1767268800,
    lat = 52.2297,
    lon = 21.0122,
    alt = 100,
    ttff = { hot = 600, warm = 600, cold = 600 },
})
-- GPS is powered on by the UART test only: data of unread port is lost (receiver
-- overrun reported by board) and it is not needed by other tests
gps:set_enabled(false)
if uart.available("UART:3") then
    gps:attach("UART:3")
end

OW_COMMANDS.gps = function(what, a, b, c)
    if what == "power" then
        gps:set_enabled(a == "1")
    elseif what == "fix" then
        gps:set_fix(a == "1")
    elseif what == "pos" then
        gps:set_position(assert(tonumber(a)), assert(tonumber(b)), tonumber(c))
    elseif what == "motion" then
        gps:set_motion(assert(tonumber(a)), assert(tonumber(b)))
    elseif what == "time" then
        return string.format("%.0f", host.time_ms()) -- board time (GPS time = start_time + board time)
    else
        error("gps: unknown command " .. tostring(what))
    end
end

-- Ethernet devices
local net = netdev.new({ ip = "192.168.77.50" }):attach()
local net_state = { src = 0, sink = "0 0 0", client = "none", ping = "none" }

local udp_echo = net:udp(7)
udp_echo:on_receive(function(data, ip, port)
    udp_echo:send(ip, port, data:upper())
end)

net:tcp_listen(7, function(conn)
    conn:on_data(function(data)
        conn:send(data)
    end)
end)

net:tcp_listen(19, function(conn)
    local n = net_state.src
    local t = {}
    for i = 0, n - 1 do
        t[#t + 1] = string.char(i % 251)
    end
    conn:send(table.concat(t))
    conn:close()
end)

net:tcp_listen(9, function(conn)
    local bytes, sum = 0, 0
    net_state.sink = "0 0 0"
    conn:on_data(function(data)
        bytes = bytes + #data
        for i = 1, #data do
            sum = (sum + data:byte(i)) & 0xFFFFFFFF
        end
        net_state.sink = string.format("%d %d 0", bytes, sum)
    end)
    conn:on_close(function()
        net_state.sink = string.format("%d %d 1", bytes, sum)
    end)
end)

local sensor_eth = udp_sensor
    .new({
        ip = "192.168.77.51",
        port = 5000,
        value = 21.5,
        format = "T=%.1f",
        interval = 500,
        delay = 500,
        enabled = false,
    })
    :attach()

local sensor_eth2 = udp_sensor
    .new({
        ip = "192.168.77.52",
        port = 5001,
        dst = "192.168.77.2",
        value = 10,
        interval = 3600000,
        delay = 3600000,
        format = function(v, s)
            return string.format("S52 %.2f #%d", v, s:transmissions() + 1)
        end,
    })
    :attach()

-- SPI:3: BT817
local eve = bt817.new({ id = "eve", width = 480, height = 272, int = "PD1" })
eve:attach("SPI:3", "PD0")

OW_COMMANDS.eve = function(what, a, b, c, d)
    if what == "pixel" then
        return string.format("%04X", eve.lcd:pixel(assert(tonumber(a)), assert(tonumber(b))) or 0)
    elseif what == "touch" then
        eve:touch(assert(tonumber(a)), assert(tonumber(b)), c == "1")
    elseif what == "touch_slot" then -- "eve touch_slot <n> <x> <y> <0|1>"
        eve:touch_slot(assert(tonumber(a)), assert(tonumber(b)), assert(tonumber(c)), d == "1")
    elseif what == "skipped" then -- "eve skipped": swaps without render (unchanged frame)
        return tostring(eve.skipped or 0)
    elseif what == "shown" then
        return tostring(eve.lcd.enabled)
    else
        error("eve: unknown command " .. tostring(what))
    end
end

-- mDNS client of the netdev (tests/mdns.lua): query to 224.0.0.251:5353, answers of
-- received responses are collected as "<type> <name> <data>"
local mdns = { results = {} }
local MDNS_TYPES = { A = 1, PTR = 12, TXT = 16, SRV = 33, AAAA = 28, NSEC = 47 }

local function dns_name(pkt, off)
    local labels, hops, next_off = {}, 0, nil
    while off <= #pkt do
        local l = pkt:byte(off)
        if l == 0 then
            return table.concat(labels, "."), next_off or off + 1
        elseif l >= 0xC0 then
            hops = hops + 1
            if hops > 8 then
                return nil
            end
            next_off = next_off or off + 2
            off = ((l & 0x3F) << 8 | pkt:byte(off + 1)) + 1
        else
            labels[#labels + 1] = pkt:sub(off + 1, off + l)
            off = off + 1 + l
        end
    end
    return nil
end

local function mdns_input(pkt)
    if #pkt < 12 or (pkt:byte(3) & 0x80) == 0 then
        return
    end
    local qd, an, ns, ar = string.unpack(">I2I2I2I2", pkt, 5)
    local off = 13
    for _ = 1, qd do
        local _, o = dns_name(pkt, off)
        if not o then
            return
        end
        off = o + 4
    end
    for _ = 1, an + ns + ar do
        local name, o = dns_name(pkt, off)
        if not name or o + 9 > #pkt then
            return
        end
        local typ, _, ttl, len = string.unpack(">I2I2I4I2", pkt, o)
        local rd = o + 10
        local data
        if typ == 1 and len == 4 then
            data = string.format("%d.%d.%d.%d", pkt:byte(rd, rd + 3))
        elseif typ == 12 then
            data = dns_name(pkt, rd)
        elseif typ == 33 then
            data = string.format("%d %s", string.unpack(">I2", pkt, rd + 4), dns_name(pkt, rd + 6) or "?")
        elseif typ == 16 then
            local t, p = {}, rd
            while p < rd + len do
                local l = pkt:byte(p)
                t[#t + 1] = pkt:sub(p + 1, p + l)
                p = p + 1 + l
            end
            data = table.concat(t, ",")
        elseif typ == 47 then -- NSEC: types of window 0 of bitmap
            local _, p = dns_name(pkt, rd)
            local t = {}
            if p and pkt:byte(p) == 0 then
                for i = 0, pkt:byte(p + 1) - 1 do
                    local byte = pkt:byte(p + 2 + i)
                    for bit = 0, 7 do
                        if byte & (0x80 >> bit) ~= 0 then
                            local n = i * 8 + bit
                            t[#t + 1] = ({ [1] = "A", [28] = "AAAA" })[n] or tostring(n)
                        end
                    end
                end
            end
            data = table.concat(t, ",")
        end
        if data then
            local tname = ({ [1] = "A", [12] = "PTR", [16] = "TXT", [33] = "SRV", [47] = "NSEC" })[typ]
            mdns.results[#mdns.results + 1] = string.format("%s %s %s%s", tname, name, data, ttl == 0 and " bye" or "")
        end
        off = rd + len
    end
end

local mdns_sock = net:udp(5353)
mdns_sock:on_receive(function(data)
    mdns_input(data)
end)

local function mdns_query(sock, name, typ, ip)
    mdns.results = {}
    local q = { string.pack(">I2I2I2I2I2I2", 0, 0, 1, 0, 0, 0) }
    for label in name:gmatch("[^.]+") do
        q[#q + 1] = string.char(#label) .. label
    end
    q[#q + 1] = "\0" .. string.pack(">I2I2", assert(MDNS_TYPES[typ], "mdns: type"), 1)
    sock:send(ip or "224.0.0.251", 5353, table.concat(q)) -- address: unicast query
end

-- number of answers or answer <n> (1..)
local function mdns_result(n)
    if n then
        return mdns.results[assert(tonumber(n))] or ""
    end
    return tostring(#mdns.results)
end

OW_COMMANDS.net = function(what, a, b, ...)
    if what == "sensor" then
        sensor_eth:set_value(assert(tonumber(a)))
    elseif what == "sensor_en" then
        sensor_eth:set_enabled(a == "1")
    elseif what == "sensor_tx" then
        return tostring(sensor_eth:transmissions())
    elseif what == "sensor_send" then
        return tostring(sensor_eth:send())
    elseif what == "sensor2" then
        sensor_eth2:set_value(assert(tonumber(a)))
    elseif what == "sensor2_send" then
        return tostring(sensor_eth2:send())
    elseif what == "sensor2_tx" then
        return tostring(sensor_eth2:transmissions())
    elseif what == "src" then
        net_state.src = assert(tonumber(a))
    elseif what == "sink" then
        return net_state.sink
    elseif what == "connect" then
        local text = table.concat({ ... }, " ")
        net_state.client = "connecting"
        net:tcp_connect(a, assert(tonumber(b)), function(conn, err)
            if not conn then
                net_state.client = err
                return
            end
            net_state.client = "connected"
            conn:on_close(function(reason)
                net_state.client = net_state.client .. " " .. reason
            end)
            conn:send(text)
            conn:close()
            net_state.client = "sent"
        end)
    elseif what == "client" then
        return net_state.client
    elseif what == "udp" then
        udp_echo:send(a, assert(tonumber(b)), table.concat({ ... }, " "))
    elseif what == "ping" then
        net_state.ping = "pending"
        net:ping(a, function(ok, ms)
            net_state.ping = ok and string.format("ok %.0f", ms) or "fail"
        end)
    elseif what == "pingres" then
        return net_state.ping
    elseif what == "mdns" then
        mdns_query(mdns_sock, a, b, ...)
    elseif what == "mdnsres" then
        return mdns_result(a)
    elseif what == "conns" then
        local n = 0
        for _ in pairs(net.conns) do
            n = n + 1
        end
        return tostring(n)
    else
        error("net: unknown command " .. tostring(what))
    end
end

-- PN532 control of the test control device: "nfc card <0|1>" (card in the
-- field), "nfc reset" (card to its initial content), "nfc insert <type>
-- [<UID hex>|-] [ro] [file]" (new card, read only, memory in a host file),
-- "nfc detach", "nfc attach" (the last card), "nfc keys <A hex|-> <B hex|->",
-- "nfc fault <mute|crc|parity|auth> <0|1>", "nfc stats", "nfc wake" (wake-up
-- by other source than I2C), "nfc power" (1: not in Power Down), "nfc block
-- <n>", "nfc page <n>" (memory of the card in hex)
local NFC_FILE = os.tmpname()
host.on_exit(function()
    os.remove(NFC_FILE)
end)

local function hex(s)
    return (s:gsub(".", function(c)
        return string.format("%02X", c:byte())
    end))
end

local function unhex(h)
    if h == nil or h == "-" then
        return nil
    end
    return (h:gsub("%x%x", function(x)
        return string.char(tonumber(x, 16))
    end))
end

local nfc_card = nfc.card

OW_COMMANDS.nfc = function(what, a, b, ...)
    if what == "card" then
        nfc:card_present(a == "1")
    elseif what == "reset" then
        nfc.card:reset()
    elseif what == "insert" then
        local opts = { type = a, uid = unhex(b) }
        for _, flag in ipairs({ ... }) do
            if flag == "ro" then
                opts.read_only = true
            elseif flag == "file" then
                opts.file = NFC_FILE
            end
        end
        nfc_card = nfctag.new(opts):attach(nfc)
    elseif what == "detach" then
        nfc.card:detach()
    elseif what == "attach" then
        nfc_card:attach(nfc)
    elseif what == "keys" then
        nfc.card:set_keys(unhex(a), unhex(b))
    elseif what == "fault" then
        nfc.card:set_fault(a, b == "1")
    elseif what == "stats" then
        return nfc.card:stats()
    elseif what == "wake" then
        nfc:wake()
    elseif what == "power" then
        return nfc:power() and "1" or "0"
    elseif what == "block" then
        return hex(nfc.card:read_block(tonumber(a)))
    elseif what == "page" then
        return hex(nfc.card:read_page(tonumber(a)))
    else
        return "error: unknown nfc command " .. tostring(what)
    end
end

local ow_ctl = { resp = "", pos = 1 }
function ow_ctl:select(read)
    if not read then
        self.cmd = {}
    end
    self.pos = 1
    return true
end
function ow_ctl:write(byte)
    table.insert(self.cmd, string.char(byte))
end
function ow_ctl:read()
    local b = self.resp:byte(self.pos) or 0
    self.pos = self.pos + 1
    return b
end
function ow_ctl:stop()
    if not self.cmd then
        return
    end
    local args = {}
    for w in table.concat(self.cmd):gmatch("%S+") do
        args[#args + 1] = w
    end
    self.cmd = nil
    local fn = OW_COMMANDS[args[1] or ""]
    if not fn then
        self.resp = "error: unknown command " .. tostring(args[1])
        return
    end
    local ok, r = pcall(fn, table.unpack(args, 2))
    self.resp = ok and (r or "ok") or ("error: " .. tostring(r))
end
i2c.attach("I2C:0", 0x30, ow_ctl)

-- I2C:1
eeprom.new({ type = "24c02" }):attach("I2C:1", 0x50)

-- cameras: SCCB on I2C:1, frames are read by the DCI driver (DCI:0, DCI:1)
local cams = {
    [0] = ov2640.new({ pwdn = "PD3" }):attach("I2C:1", 0x30),
    [1] = ov5640.new({ reset = "PD4", pattern = "gray" }):attach("I2C:1", 0x3C),
}
dci.attach("DCI:0", cams[0])
dci.attach("DCI:1", cams[1])

OW_COMMANDS.cam = function(n, what, a, b)
    local cam = cams[tonumber(n or "")]
    if not cam then
        return "error: unknown camera " .. tostring(n)
    end

    if what == "size" then
        local w, h = cam:resolution()
        return w .. " " .. h
    elseif what == "format" then
        return cam:format()
    elseif what == "frames" then
        return tostring(cam:frames())
    elseif what == "pattern" then
        cam:set_pattern(a)
    elseif what == "reg" then
        return string.format("%u", cam:register(tonumber(a), b and tonumber(b) or nil))
    elseif what == "capture" then
        local data = cam:capture()
        if not data then
            return "none"
        end
        local w, h = cam:resolution()
        return string.format("%u %u %u %s", #data, w, h, cam:format())
    else
        return "error: unknown cam command " .. tostring(what)
    end
end

-- SPI:0: test memory, returns data of the last transaction that contains other
-- bytes than 0x00 and 0xFF (read transaction does not overwrite data);
-- block: transfers by dev:transfer_block()
local function spi_memory(block)
    local d = { mode = 0, buf = "" }
    if block then
        function d:transfer_block(data)
            local r = self.buf:sub(self.n + 1, self.n + #data)
            self.rx[#self.rx + 1] = data
            self.n = self.n + #data
            return r -- missing bytes: 0xFF
        end
    end
    function d:select()
        self.rx, self.n = {}, 0
    end
    function d:transfer(byte)
        self.n = self.n + 1
        self.rx[self.n] = string.char(byte)
        return self.buf:byte(self.n) or 0xFF
    end
    function d:peek()
        return self.buf:byte(self.n + 1)
    end
    function d:deselect()
        local data = table.concat(self.rx or {})
        if data:find("[^\0\xFF]") then
            self.buf = data
        end
    end
    return d
end

spi.attach("SPI:0", "PA4", spi_memory())
spi.attach("SPI:0", "PA6", spi_memory(true))
-- second device on PA6: block transfer refused (nil: dev:transfer() for every
-- byte), sends 0xFF (data of PA6 memory combined by AND are not changed)
local spi_fallback = { mode = 0, count = 0 }
function spi_fallback:transfer_block()
    return nil
end
function spi_fallback:transfer()
    self.count = self.count + 1
    return 0xFF
end
spi.attach("SPI:0", "PA6", spi_fallback)
OW_COMMANDS.spi = function(what) -- "spi fallback": bytes received by transfer() of second PA6 device
    if what == "fallback" then
        return tostring(spi_fallback.count)
    end
end
spiee.new({ type = "25lc256" }):attach("SPI:0", "PA7")
sdcard.new({ type = "sdhc", size = 16 * 1024 * 1024 }):attach("SPI:0", "PA15")
sdcard.new({ type = "sdv1", size = 2 * 1024 * 1024 }):attach("SPI:0", "PA17")

-- I2C:8 and SPI:8: buses generated by software on GPIO port H (SOFTI2C and SOFTSPI
-- drivers), tests/softi2c.lua, tests/softspi.lua
local softi2c = i2c.connect("I2C:8", "PH0", "PH1")
lm75.new({ temperature = 21.5 }):attach("I2C:8", 0x48)
eeprom.new({ type = "24c256" }):attach("I2C:8", 0x50)
i2c.attach("I2C:8", 0x2A5, lm75.new({ temperature = 30 }), true)
OW_COMMANDS.softi2c = function(what, a)
    if what == "stretch" then
        softi2c.stretch = tonumber(a)
    elseif what == "hang" then
        softi2c.hang(tonumber(a))
    elseif what == "errors" then
        return tostring(softi2c.errors)
    else
        return "error: unknown softi2c command " .. tostring(what)
    end
end

spi.connect("SPI:8", { sck = "PH2", mosi = "PH3", miso = "PH4" })
local softspi_memory = spi.attach("SPI:8", "PH5", spi_memory())
spiee.new({ type = "25lc256" }):attach("SPI:8", "PH6")
sdcard.new({ type = "sdv1", size = 2 * 1024 * 1024 }):attach("SPI:8", "PH7")
spi.attach("SPI:8", "PH8", spi_memory(), { cs_active_high = true })
OW_COMMANDS.softspi = function(what, a)
    if what == "mode" then
        softspi_memory.mode = tonumber(a)
    elseif what == "lsb" then
        softspi_memory.lsb_first = a == "1"
    else
        return "error: unknown softspi command " .. tostring(what)
    end
end

-- UART:6: 1-Wire master on UART (ONEWIRE driver), tests/onewire.lua
local owu = onewire_uart.new({ spu = "PB8" }):attach("UART:6")
local owu_sensors = {
    ds18b20.new({ serial = 0x0000000A0001, temperature = 23.5 }),
    ds18b20.new({ serial = 0x8000000A0002, temperature = -5.25 }),
    ds18b20.new({ serial = 0x0000000A0003, temperature = 60.125, parasite = true }),
}
for _, s in ipairs(owu_sensors) do
    s:attach(owu)
end
OW_COMMANDS.owm = function(what, n, a, b)
    local m = assert(owm[tonumber(n)], "owm: memory " .. tostring(n))
    if what == "protect" then
        -- page of DS2431, block of 8 pages of DS28EC20
        m:protect(assert(tonumber(a), "page"), b ~= "none" and b or nil)
    elseif what == "read" then
        local s = m:read(assert(tonumber(a), "address"), assert(tonumber(b), "length"))
        return (s:gsub(".", function(c)
            return string.format("%02X", c:byte())
        end))
    elseif what == "fill" then
        local size = ({ 128, 512, 2560 })[tonumber(n)]
        m:write(0, string.rep(string.char(tonumber(a, 16)), size))
    elseif what == "copies" then
        return tostring(m:copies())
    elseif what == "attach" then
        m:attach(ow8.channel[6])
    elseif what == "detach" then
        m:detach()
    else
        error("owm: unknown command " .. tostring(what))
    end
end

OW_COMMANDS.ow8 = function(what, a, b, c)
    if what == "short" then
        assert(ow8.channel[tonumber(a) + 1], "ow8: channel"):set_short(b == "1")
        return
    end
    if what == "fault" then -- ow8 fault <n> crc <count of reads>
        assert(ow8_sensors[tonumber(a)], "ow8: sensor").s:set_fault(b, tonumber(c))
        return
    end
    if what == "powercycle" then
        assert(ow8_sensors[tonumber(a)], "ow8: sensor").s:power_cycle()
        return
    end
    local o = assert(ow8_sensors[tonumber(a)], "ow8: sensor " .. tostring(a))
    if what == "temp" then
        o.s:set_temperature(assert(tonumber(b), "temperature"))
    elseif what == "attach" then
        o.s:attach(ow8.channel[o.ch + 1])
    elseif what == "detach" then
        o.s:detach()
    else
        error("ow8: unknown command " .. tostring(what))
    end
end

OW_COMMANDS.owu = function(what, a, b)
    local s = owu_sensors[tonumber(a)]
    if what == "temp" and s then
        s:set_temperature(tonumber(b))
        return "ok"
    elseif what == "short" then
        owu.ow:set_short(a == "1")
        return "ok"
    elseif what == "attach" and s then
        s:attach(owu)
        return "ok"
    elseif what == "detach" and s then
        s:detach()
        return "ok"
    end
end

-- ADC (ADC driver), tests/adc.lua
local function adc_init()
    for ch, v in pairs({ [0] = 0, 1.65, 3.3, 1.0 }) do
        adc.set("ADC:0", ch, v)
    end
    adc.set("ADC:1", 0, 0.5)
end
adc_init()
OW_COMMANDS.adc = function(n, ch, v)
    local name = "ADC:" .. tostring(n)
    if ch == "temp" then
        adc.set_temperature(name, tonumber(v))
    elseif ch == "init" then
        adc_init()
    else
        adc.set(name, tonumber(ch), tonumber(v))
    end
    return "ok"
end

-- PWM (PWM driver), tests/pwm.lua
local pwm_log = {}
pwm.on_change("PWM:0", 1, function(s)
    pwm_log[#pwm_log + 1] = s.enabled and string.format("%d/%d", s.value, s.reload + 1) or "off"
end)
OW_COMMANDS.pwm = function(n, arg)
    if n ~= "log" then
        local s = pwm.get("PWM:" .. n, tonumber(arg))
        return string.format("%s %.3f %.4f", s.enabled and "on" or "off", s.frequency, s.duty)
    elseif arg == "clear" then
        pwm_log = {}
    elseif arg == "count" then
        return tostring(#pwm_log)
    else
        return table.concat(pwm_log, " ")
    end
end

-- IRQ driver (GPIO pins connected to lines, counters set by this board), tests/irq.lua
gpio.connect("PG1", "PG8", true)
irq.connect("IRQ:0", 8, "PG8")
irq.connect("IRQ:0", 9, "PG9")

local irq_run = {}
OW_COMMANDS.irq = function(line, what, a, ...)
    line = assert(tonumber(line), "irq: line")
    if what == "set" then
        irq.set_counter("IRQ:0", line, assert(math.tointeger(tonumber(a)), "irq: count"))
    elseif what == "run" then
        if a == "1" then
            if not irq_run[line] then
                local n = irq.counter("IRQ:0", line)
                local t = host.timer(10, function()
                    n = n + 1
                    irq.set_counter("IRQ:0", line, n)
                end, true)
                irq_run[line] = t
            end
        else
            local t = irq_run[line]
            if t then
                t:stop()
            end
            irq_run[line] = nil
        end
    elseif what == "connect" then
        irq.connect("IRQ:0", line, a ~= "none" and a or nil)
    elseif what == "drive" then
        for _, v in ipairs({ ... }) do
            if v == "z" then
                gpio.release(a)
            else
                gpio.set(a, v == "1")
            end
        end
    elseif what == nil then
        return tostring(irq.counter("IRQ:0", line))
    else
        error("irq: unknown command " .. tostring(what))
    end
    return "ok"
end

-- W5500 Ethernet controller (W5500 driver), tests/w5500.lua, tests/inet2.lua: Ethernet
-- segment "lan2" (192.168.78.0/24) with netdev models 192.168.78.50 (ping, UDP echo port 7
-- in upper case, TCP echo port 7) and 192.168.78.51 (ping)
local eth_w5500 = w5500.new({ reset = "PB10", int = "PB11", segment = "lan2" }):attach("SPI:0", "PB9")
local net2 = netdev.new({ ip = "192.168.78.50", segment = "lan2" }):attach()
netdev.new({ ip = "192.168.78.51", segment = "lan2" }):attach()
local net2_udp = net2:udp(7)
net2_udp:on_receive(function(data, ip, port)
    net2_udp:send(ip, port, data:upper())
end)
net2:tcp_listen(7, function(conn)
    conn:on_data(function(data)
        conn:send(data)
    end)
end)
-- TCP source (port 19) and sink (port 9) as in network 192.168.77.0/24, DHCP server (address
-- 192.168.78.100, lease 10 s) and DNS server (sim-env/inethw/tests/w5500_sock.lua)
local net2_state = { src = 0, sink = "0 0 0", dhcp = false, dhcp_log = "" }
net2:tcp_listen(19, function(conn)
    local t = {}
    for i = 0, net2_state.src - 1 do
        t[#t + 1] = string.char(i % 251)
    end
    conn:send(table.concat(t))
    conn:close()
end)
net2:tcp_listen(9, function(conn)
    local bytes, sum = 0, 0
    net2_state.sink = "0 0 0"
    conn:on_data(function(data)
        bytes = bytes + #data
        for i = 1, #data do
            sum = (sum + data:byte(i)) & 0xFFFFFFFF
        end
        net2_state.sink = string.format("%d %d 0", bytes, sum)
    end)
    conn:on_close(function()
        net2_state.sink = string.format("%d %d 1", bytes, sum)
    end)
end)

local net2_dhcp = net2:udp(67)
net2_dhcp:on_receive(function(data, ip)
    if not net2_state.dhcp or #data < 240 or data:sub(237, 240) ~= "\x63\x82\x53\x63" then
        return
    end
    local type
    local i = 241
    while i < #data and data:byte(i) ~= 255 do
        if data:byte(i) == 53 then
            type = data:byte(i + 2)
        end
        i = i + 2 + data:byte(i + 1)
    end
    net2_state.dhcp_log = net2_state.dhcp_log .. string.format("%d:%s ", type, ip)
    local reply = type == 1 and 2 or 5 -- OFFER, ACK
    local addr = string.pack(">I4", netdev.ip_parse("192.168.78.100"))
    local own = string.pack(">I4", net2.ip)
    local msg = "\x02\x01\x06\0" .. data:sub(5, 8) .. data:sub(9, 16) .. addr .. own .. "\0\0\0\0"
    msg = msg .. data:sub(29, 44) .. string.rep("\0", 192) .. "\x63\x82\x53\x63"
    msg = msg .. "\x35\x01" .. string.char(reply) .. "\x36\x04" .. own .. "\x33\x04" .. string.pack(">I4", 10)
    msg = msg .. "\x01\x04\xFF\xFF\xFF\0" .. "\x03\x04" .. own .. "\x06\x04" .. own .. "\xFF"
    net2_dhcp:send(ip == "0.0.0.0" and "255.255.255.255" or ip, 68, msg)
end)

local net2_dns = net2:udp(53)
net2_dns:on_receive(function(data, ip, port)
    local name, i = {}, 13
    while data:byte(i) ~= 0 do
        name[#name + 1] = data:sub(i + 1, i + data:byte(i))
        i = i + data:byte(i) + 1
    end
    local known = table.concat(name, ".") == "echo.test.lan"
    local flags = known and 0x8180 or 0x8183
    local msg = data:sub(1, 2) .. string.pack(">I2I2I2I2I2", flags, 1, known and 2 or 0, 0, 0) .. data:sub(13)
    if known then -- alias and its address
        msg = msg .. string.pack(">I2I2I2I4I2", 0xC00C, 5, 1, 60, 6) .. "\3srv\xC0\x11"
        msg = msg .. string.pack(">I2I2I2I4I2I4", 0xC000 | (#data + 12), 1, 1, 60, 4, net2.ip)
    end
    net2_dns:send(ip, port, msg)
end)

-- <n> connections at the same time: every client sends text and checks echo
local function net2_burst(ip, port, n)
    net2_state.burst = { ok = 0, failed = 0, n = n }
    for i = 1, n do
        net2:tcp_connect(ip, port, function(conn)
            local b = net2_state.burst
            if not conn then
                b.failed = b.failed + 1
                return
            end
            local text, received = "client " .. i, ""
            conn:on_data(function(data)
                received = received .. data
                if received == text then
                    b.ok = b.ok + 1
                    conn:close()
                end
            end)
            conn:send(text)
        end)
    end
end

-- mDNS client of net2: port 5353 and other port (legacy query, response is unicast); host
-- name.local of the client answers to mdnsd -r
local net2_mdns = net2:udp(5353)
net2_mdns:on_receive(function(data, ip, port, dst)
    mdns_input(data)
    local query = "\7net2dev\5local\0"
    if data:byte(3) & 0x80 == 0 and data:sub(13, 12 + #query) == query then
        local msg = data:sub(1, 2) .. string.pack(">I2I2I2I2I2", 0x8400, 0, 1, 0, 0) .. query
        net2_mdns:send(ip, port, msg .. string.pack(">I2I2I4I2I4", 1, 1, 120, 4, net2.ip))
    end
    net2_state.mdns_dst = dst
end)
local net2_mdns_legacy = net2:udp(40000)
net2_mdns_legacy:on_receive(function(data, _, _, dst)
    mdns_input(data)
    net2_state.mdns_dst = dst
end)

local net2_ping = "none"
OW_COMMANDS.net2 = function(what, a, b, c)
    if what == "src" then
        net2_state.src = assert(tonumber(a))
        return "ok"
    elseif what == "sink" then
        return net2_state.sink
    elseif what == "dhcp" then
        net2_state.dhcp = a == "1"
        net2_state.dhcp_log = ""
        return "ok"
    elseif what == "dhcplog" then -- messages: "<type>:<source address> ..."
        return net2_state.dhcp_log
    elseif what == "burst" then -- "net2 burst <ip> <port> <n>"
        net2_burst(a, assert(tonumber(b)), assert(tonumber(c)))
        return "ok"
    elseif what == "burstres" then -- "<ok> <failed>"
        return string.format("%d %d", net2_state.burst.ok, net2_state.burst.failed)
    elseif what == "mdns" then -- "net2 mdns <name> <type> [ip]", answers: "mdnsres [n]"
        mdns_query(net2_mdns, a, b, c)
        return "ok"
    elseif what == "mdnslegacy" then
        mdns_query(net2_mdns_legacy, a, b, c)
        return "ok"
    elseif what == "mdnsres" then
        return mdns_result(a)
    elseif what == "mdnsdst" then -- destination address of the last mDNS message
        return net2_state.mdns_dst or ""
    end
    if what == "ping" then
        net2_ping = "pending"
        net2:ping(a, function(ok, ms)
            net2_ping = ok and string.format("ok %.0f", ms) or "fail"
        end)
        return "ok"
    elseif what == "pingres" then
        return net2_ping
    end
end
OW_COMMANDS.w5500 = function(what, a)
    if what == "link" then
        eth_w5500:set_link(a == "1")
        return "ok"
    elseif what == "stats" then
        return string.format("%d %d %d", eth_w5500:stats())
    elseif what == "sockets" then -- state (Sn_SR) of 8 sockets
        return eth_w5500:sockets()
    elseif what == "igmp" then -- the last IGMP message
        return eth_w5500:last_igmp()
    elseif what == "reset" then -- unexpected reset (e.g. drop of supply voltage)
        eth_w5500:reset()
        return "ok"
    end
end

-- NOR flash memories (NORFLASH driver), tests/norflash.lua
local nor_chips = {
    [3] = norflash.new({ type = "w25q16" }):attach("SPI:0", "PB3"),
    [4] = norflash.new({ type = "mx25l8005", power_down = true }):attach("SPI:0", "PB4"),
    [5] = norflash.new({ type = "w25q256" }):attach("SPI:0", "PB5"),
    [6] = norflash.new({ type = "sst26vf016" }):attach("SPI:0", "PB6"),
}
OW_COMMANDS.nor = function(n, what)
    local chip = nor_chips[tonumber(n)]
    if chip and what == "stats" then
        return string.format("%d %d", chip:stats())
    end
end

-- SPI:2: two MCP23S17 on one CS (hardware addresses 0 and 1)
local mcp0 = mcp23s17.new({ address = 0, int_a = "PC17", int_b = "PC18", reset = "PC16" }):attach("SPI:2", "PB2")
local mcp1 = mcp23s17.new({ address = 1, int_a = "PC18", int_b = "PC19", reset = "PC16" }):attach("SPI:2", "PB2")
for i = 0, 7 do
    mcp0:connect_output(i, "PC" .. i)
    mcp0:connect_input(8 + i, "PC" .. (8 + i))
end
local function mcp1_wire(_, changed)
    for i = 0, 7 do
        if changed == nil or (changed >> i) & 1 == 1 then
            mcp1:set_input(8 + i, mcp1:pin(i))
        end
    end
end
mcp1:on_change(mcp1_wire)
mcp1_wire()

-- SPI:1
hc595.new({ outputs = { "PA20", "PA21", "PA22", "PA23", "PA24", "PA25", "PA26", "PA27" } }):attach("SPI:1", "PA16")

-- MAX310x: chips of tests/max310x.lua, chip with wrong revision ID
local max310x_chips = {
    [0] = max310x.new({ type = "max3109", clock = 3686400, reset = "PA30", irq = "PB12" }):attach("SPI:1", "PA29"),
    [1] = max310x.new({ type = "max3107", clock = 1843200, irq = "PB13" }):attach("I2C:1", 0x2C),
    [2] = max310x.new({ type = "max3108", clock = 3686400 }):attach("SPI:1", "PA31"),
    [3] = max310x.new({ type = "max3109", clock = 3686400 }):attach("I2C:1", 0x6C),
}
max310x.new({ revid = 0x00 }):attach("I2C:1", 0x2D)
if uart.available("UART:4") then
    max310x_chips[0]:uart(0):connect_uart("UART:4")
end
if uart.available("UART:5") then
    max310x_chips[0]:uart(1):connect_uart("UART:5")
end

OW_COMMANDS.max310x = function(c, n, what, a)
    local chip = assert(max310x_chips[tonumber(c)], "max310x: unknown chip")
    local u = chip:uart(tonumber(n))
    if what == "format" then
        local f = u:format()
        return f and string.format("%.0f %d %s %d", f.baud, f.data_bits, f.parity, f.stop_bits) or "none"
    elseif what == "reg" then
        return tostring(u:register(assert(tonumber(a))))
    elseif what == "cts" then
        u:set_cts(a == "1")
    elseif what == "rts" then
        return u:rts() and "1" or "0"
    else
        error("max310x: unknown command " .. tostring(what))
    end
end

-- I2C:2: DAC5571 converters, outputs connected to channels 6 and 7 of ADS8332 0
local dacs = {
    [0] = dac5571.new({ vdd = 3.3 }):attach("I2C:2", 0x4C),
    [1] = dac5571.new({ vdd = 5.0 }):attach("I2C:2", 0x4D),
}

OW_COMMANDS.dac = function(n, what)
    local d = assert(dacs[tonumber(n)], "dac: unknown converter " .. tostring(n))
    if what == "updates" then
        return tostring(d:updates())
    end
    local v = d:voltage()
    return string.format("%d %s %s", d:code(), d:mode(), v and string.format("%.4f", v) or "hiz")
end

-- SPI:4: ADS8332 0 (CS PE0) and ADS8332 1 in daisy chain (SDO of 1 -> CDI of 0)
local ads = {
    [0] = ads8332.new({ vref = 4.096, convst = "PE1", eoc = "PE2", reset = "PE3" }):attach("SPI:4", "PE0"),
    [1] = ads8332.new({ vref = 4.096, convst = "PE1" }),
}
ads[0]:chain(ads[1])

local function ads_init()
    ads[0]:reset_state()
    ads[1]:reset_state()
    for ch = 0, 5 do
        ads[0]:set_input(ch, 0.5 * ch)
    end
    for ch = 0, 7 do
        ads[1]:set_input(ch, 4.0 - 0.5 * ch)
    end
    for ch = 6, 7 do
        local d = dacs[ch - 6]
        ads[0]:set_input(ch, function()
            return d:voltage() or 0
        end)
    end
end
ads_init()

OW_COMMANDS.ads = function(n, what, a, b)
    if n == "init" then
        ads_init()
        return
    end
    local d = assert(ads[tonumber(n)], "ads: unknown converter " .. tostring(n))
    if what == "in" then
        d:set_input(assert(tonumber(a), "ads: channel"), assert(tonumber(b), "ads: voltage"))
    elseif what == "cfr" then
        return string.format("%03X", d:cfr())
    elseif what == "conv" then
        return tostring(d:conversions())
    elseif what == "power" then
        return d:power()
    else
        error("ads: unknown command " .. tostring(what))
    end
end

-- I2C:2: MCP9600 (alerts 1, 2 -> PE5, PE6) and MCP9601
local mcps = {}

-- new converters (power-on state): the previous ones are stopped (shutdown) and detached
local function mcp_init()
    for n, m in pairs(mcps) do
        m:write_register(0x06, 0x01)
        i2c.detach("I2C:2", n == 0 and 0x60 or 0x67)
    end
    mcps[0] = mcp960x.new({ type = "mcp9600", hot = 100, cold = 22.5, alerts = { "PE5", "PE6" } }):attach("I2C:2", 0x60)
    mcps[1] = mcp960x.new({ type = "mcp9601", hot = 250, cold = 25 }):attach("I2C:2", 0x67)
end
mcp_init()

OW_COMMANDS.mcp = function(n, what, a, b)
    if n == "init" then
        mcp_init()
        return
    end
    local m = assert(mcps[tonumber(n)], "mcp: unknown converter " .. tostring(n))
    if what == "temp" then
        m:set_temperature(assert(tonumber(a), "mcp: temperature"), tonumber(b))
    elseif what == "fault" then
        m:set_fault(a ~= "none" and a or nil)
    elseif what == "conv" then
        return tostring(m:conversions())
    else
        error("mcp: unknown command " .. tostring(what))
    end
end

-- I2C:2: AS5048B
local enc = as5048b.new({ angle = 30 }):attach("I2C:2", 0x40)

OW_COMMANDS.enc = function(what, a)
    if what == "angle" then
        enc:set_angle(assert(tonumber(a), "enc: angle"))
    elseif what == "speed" then
        enc:set_speed(assert(tonumber(a), "enc: speed"))
    elseif what == "field" then
        enc:set_field(assert(tonumber(a), "enc: field"))
    elseif what == "otp" then
        local o = enc:otp()
        return string.format("%d %d %d", o.zero, o.address, o.burned and 1 or 0)
    elseif what == "addr" then
        return string.format("%02X", enc:address())
    elseif what == "power" then
        enc:power_cycle()
    elseif what == "new" then
        i2c.detach("I2C:2", enc:address())
        enc = as5048b.new({ angle = 30 }):attach("I2C:2", 0x40)
    else
        error("enc: unknown command " .. tostring(what))
    end
end

-- A1335: SPI:4 (CS PE9) and I2C:2 0x0C
local a1335s = {
    spi = a1335.new({ angle = 45 }):attach("SPI:4", "PE9"),
    i2c = a1335.new({ angle = 200 }):attach("I2C:2", 0x0C),
}

OW_COMMANDS.a1335 = function(n, what, a, b)
    local s = assert(a1335s[n], "a1335: unknown sensor " .. tostring(n))
    if what == "angle" then
        s:set_angle(assert(tonumber(a), "a1335: angle"))
    elseif what == "speed" then
        s:set_speed(assert(tonumber(a), "a1335: speed"))
    elseif what == "field" then
        s:set_field(assert(tonumber(a), "a1335: field"))
    elseif what == "temp" then
        s:set_temperature(assert(tonumber(a), "a1335: temperature"))
    elseif what == "error" then
        s:set_error(a, b == "1")
    elseif what == "mode" then
        return s:mode()
    elseif what == "eeprom" then
        return string.format("%08X", s:ext_read(assert(tonumber(a, 16), "a1335: address")))
    elseif what == "power" then
        s:power_cycle()
    else
        error("a1335: unknown command " .. tostring(what))
    end
end

-- I2C:2 0x18: DS2482-100 with DS28EC20 EEPROMs
local ow28 = ds2482.new({}):attach("I2C:2", 0x18)
local DS28_SERIALS = { 0x0000000E0001, 0x0000000E0002 }
local ds28s = {}
for n, serial in ipairs(DS28_SERIALS) do
    ds28s[n] = ds28ec20.new({ serial = serial }):attach(ow28)
end

OW_COMMANDS.ds28 = function(n, what, a, b)
    local idx = tonumber(n)
    local m = assert(ds28s[idx], "ds28: unknown memory " .. tostring(n))
    if what == "read" then
        local str = m:read(assert(tonumber(a, 16), "ds28: address"), assert(tonumber(b, 16), "ds28: length"))
        return (str:gsub(".", function(c)
            return string.format("%02X", c:byte())
        end))
    elseif what == "protect" then
        m:protect(assert(tonumber(a), "ds28: block"), b ~= "none" and b or nil)
    elseif what == "lock" then
        m:lock(a)
    elseif what == "es" then
        return string.format("%02X", m:es())
    elseif what == "copies" then
        return tostring(m:copies())
    elseif what == "od" then
        return m:overdrive() and "1" or "0"
    elseif what == "mid" then
        m:set_manufacturer_id(assert(tonumber(a, 16), "ds28: manufacturer ID"))
    elseif what == "fault" then
        m:set_fault(a, b == "1")
    elseif what == "power" then
        m:power_cycle()
    elseif what == "new" then
        m:detach()
        ds28s[idx] = ds28ec20.new({ serial = DS28_SERIALS[idx] }):attach(ow28)
    else
        error("ds28: unknown command " .. tostring(what))
    end
end

-- I2C:2: ADS1100 converters (input of 0: output of DAC5571 0)
local ADS1100_ADDR = { [0] = 0x49, [1] = 0x4B }
local adcs1100 = {
    [0] = ads1100.new({ vdd = 3.3 }):attach("I2C:2", ADS1100_ADDR[0]),
    [1] = ads1100.new({ vdd = 5.0 }):attach("I2C:2", ADS1100_ADDR[1]),
}

local function ads1100_init()
    adcs1100[0]:set_vdd(3.3)
    adcs1100[0]:set_input(function()
        return dacs[0]:voltage() or 0
    end)
    adcs1100[1]:set_vdd(5.0)
    adcs1100[1]:set_input(-1.25)
    for _, d in pairs(adcs1100) do
        d:power_cycle()
    end
end
ads1100_init()

OW_COMMANDS.ads1100 = function(n, what, a)
    if n == "init" then
        ads1100_init()
        return
    end
    local d = assert(adcs1100[tonumber(n)], "ads1100: unknown converter " .. tostring(n))
    if what == nil then
        return string.format("%d %02X %d", d:output(), d:config(), d:conversions())
    elseif what == "in" then
        d:set_input(assert(tonumber(a), "ads1100: voltage"))
    elseif what == "vdd" then
        d:set_vdd(assert(tonumber(a), "ads1100: voltage"))
    elseif what == "attach" then
        d:attach("I2C:2", ADS1100_ADDR[tonumber(n)])
    elseif what == "detach" then
        i2c.detach("I2C:2", ADS1100_ADDR[tonumber(n)])
    else
        error("ads1100: unknown command " .. tostring(what))
    end
end

-- I2C:2: ADS1110 converter (input: output of DAC5571 1)
local adc1110 = ads1110.new({}):attach("I2C:2", 0x4A)

local function ads1110_init()
    adc1110:set_input(function()
        return dacs[1]:voltage() or 0
    end)
    adc1110:power_cycle()
end
ads1110_init()

OW_COMMANDS.ads1110 = function(what, a)
    if what == nil then
        return string.format("%d %02X %d", adc1110:output(), adc1110:config(), adc1110:conversions())
    elseif what == "in" then
        adc1110:set_input(assert(tonumber(a), "ads1110: voltage"))
    elseif what == "init" then
        ads1110_init()
    else
        error("ads1110: unknown command " .. tostring(what))
    end
end

-- I2C:0 0x40: ADS112C04 16-bit ADC (AIN1 0.25 V, AIN3 1.0 V)
local adc112 = ads112c04.new({ avdd = 3.3 }):attach("I2C:0", 0x40)

local function ads112c04_init()
    adc112:set_avdd(3.3)
    adc112:set_avss(0.0)
    adc112:set_reference(2.048)
    adc112:set_temperature(25)
    adc112:set_input(0, 0.0)
    adc112:set_input(1, 0.25)
    adc112:set_input(2, 0.0)
    adc112:set_input(3, 1.0)
    adc112:power_cycle()
end
ads112c04_init()

OW_COMMANDS.ads112c04 = function(what, a, b)
    if what == nil or what == "state" then
        return adc112:describe()
    elseif what == "init" then
        ads112c04_init()
    elseif what == "attach" then
        adc112:attach("I2C:0", 0x40)
    elseif what == "detach" then
        i2c.detach("I2C:0", 0x40)
    elseif what == "in" then
        adc112:set_input(assert(math.tointeger(tonumber(a)), "ads112c04: pin"), assert(tonumber(b), "ads112c04: volts"))
    elseif what == "temp" then
        adc112:set_temperature(assert(tonumber(a), "ads112c04: temperature"))
    elseif what == "avdd" then
        adc112:set_avdd(assert(tonumber(a), "ads112c04: volts"))
    elseif what == "ref" then
        adc112:set_reference(assert(tonumber(a), "ads112c04: volts"))
    elseif what == "reg" then
        return string.format("%02X", adc112:register(assert(math.tointeger(tonumber(a)), "ads112c04: register 0..3")))
    elseif what == "output" then
        return tostring(adc112:output())
    elseif what == "conv" then
        return tostring(adc112:conversions())
    elseif what == "drdy" then
        return adc112:drdy() and "1" or "0"
    elseif what == "pd" then
        return adc112:power_down() and "1" or "0"
    elseif what == "cnt" then
        return tostring(adc112:data_counter())
    else
        error("ads112c04: unknown command " .. tostring(what))
    end
end

-- SPI:5: DRV8711 stepper motor driver
local drv = drv8711
    .new({
        step = "PF1",
        dir = "PF2",
        reset = "PF3",
        sleep = "PF4",
        fault = "PF5",
        stall = "PF6",
        rsense = 0.1,
    })
    :attach("SPI:5", "PF0")
drv:connect_bemf("ADC:1", 4)

OW_COMMANDS.drv = function(what, a, b)
    if what == "pos" then
        return tostring(drv:position())
    elseif what == "angle" then
        return string.format("%.4f", drv:angle())
    elseif what == "el" then
        return string.format("%.4f", drv:electrical())
    elseif what == "cur" then
        return string.format("%.4f %.4f", drv:currents())
    elseif what == "steps" then
        return tostring(drv:steps())
    elseif what == "en" then
        return drv:enabled() and "1" or "0"
    elseif what == "bemf" then
        drv:set_bemf(assert(tonumber(a), "drv: voltage"))
    elseif what == "vm" then
        drv:set_vm(assert(tonumber(a), "drv: voltage"))
    elseif what == "fault" then
        drv:set_fault(a, b ~= "0")
    elseif what == "init" then
        drv:set_fault("ots", false)
        drv:set_vm(24)
        drv:set_bemf(0)
        drv:power_cycle()
    else
        error("drv: unknown command " .. tostring(what))
    end
end

-- panel
panel.output("P_OUT", "PA18")
panel.input("P_IN", "PA19")
panel.value("P_VAL", 0)
panel.control("P_CTL", function(v)
    panel.set("P_VAL", v * 2)
end)

local ts = ft5336.new({ int = "PA28" }):attach("I2C:0", 0x38)
panel.on_touch(function(x, y, pressed)
    ts:touch(x, y, pressed)
end, "ltdc")

-- SPI:3: LCD of board model
panel.value("P_TOUCH", "")
st7789.new({ id = "tft", width = 240, height = 320, dc = "PB0" }):attach("SPI:3", "PB1")
panel.on_touch(function(x, y, pressed, id)
    if id ~= "ltdc" then
        panel.set("P_TOUCH", string.format("%d %d %d %s", x, y, pressed and 1 or 0, id))
    end
end)

-- controls of UDP sensor 192.168.77.52: P_ETH, P_ETH_EN, P_ETH_SEND, P_ETH_TX, P_ETH_TEXT
udp_sensor.panel(sensor_eth2, "P_ETH", { label = "UDP sensor", min = -40, max = 85 })

print("test board loaded")
