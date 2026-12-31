--[[----------------------------------------------------------------------------
  ADS112C04 16-bit, 4-channel, 2-kSPS delta-sigma ADC with I2C interface
  (Texas Instruments, SBAS894A - April 2018, revised October 2018).

  Usage:
    local ads112c04 = require("models.ads112c04")
    local adc = ads112c04.new{ avdd = 3.3 }:attach("I2C:2", 0x40)
    adc:set_input(1, 0.5)                                     -- AIN1 = 0.5 V
    adc:set_input(3, function() return fan_current() / 10 end)
    print(adc:output(), adc:conversions(), adc:register(2))

  Options of new():
    avdd          analog supply (default 3.3 V), reference with VREF = 10/11
    avss          analog ground (default 0 V)
    reference     differential external reference REFP - REFN (default 2.048 V),
                  used with VREF = 01
    inputs        table {[0] = volts or function, ... [3]} of the four analog
                  inputs (default 0 V); set_input() changes one pin
    temperature   temperature of the internal sensor in degC (default 25),
                  used in temperature sensor mode (TS = 1)

  Addresses: 0x40..0x4F (100 A1 A0, A0/A1 at DGND, DVDD, SDA or SCL).

  Configuration registers (power-up / reset value 0):
    CR0 00h  MUX[3:0] (7:4)  GAIN[2:0] (3:1)  PGA_BYPASS (0)
    CR1 01h  DR[2:0] (7:5)  MODE (4)  CM (3)  VREF[1:0] (2:1)  TS (0)
    CR2 02h  DRDY (7, read-only)  DCNT (6)  CRC[1:0] (5:4)  BCS (3)  IDAC[2:0] (0)
    CR3 03h  I1MUX[2:0] (7:5)  I2MUX[2:0] (4:2)  0 0 (read-only)

  Commands (a write frame starts with the command byte, latched after 8 bits):
    RESET      0000 011x (06h)            registers to reset, low-power state
    START/SYNC 0000 100x (08h)            start or restart conversion
    POWERDOWN  0000 001x (02h)            power down after the running conversion
    RDATA      0001 xxxx (10h)            next read returns the latest conversion
    RREG       0010 rrxx (20h | rr<<2)    next read returns register rr
    WREG       0100 rrxx (40h | rr<<2)    next byte writes register rr; another
                                          command byte may follow in the frame
  RDATA/RREG are two frames: a write with the command, then a read transaction.

  Conversions:
    CR1.CM 0: single-shot (START/SYNC starts one conversion, then low power),
             1: continuous (START/SYNC starts, conversions repeat).
    MUX[3:0]: 0..7 differential pairs (AIN0/AIN1, AIN0/AIN2, AIN0/AIN3,
              AIN1/AIN0, AIN1/AIN2, AIN1/AIN3, AIN2/AIN3, AIN3/AIN2),
              8..11 single-ended AIN0..AIN3 against AVSS (PGA bypassed, gain
              limited to 4), 12 (REFP-REFN)/4 monitor, 13 (AVDD-AVSS)/4 monitor
              (both with the internal reference and gain 1), 14 inputs shorted
              to mid-supply.
    GAIN 1, 2, 4, 8, 16, 32, 64, 128; VREF 00 internal 2.048 V, 01 REFP-REFN,
    10/11 AVDD-AVSS. TS = 1 is temperature sensor mode (14-bit left-justified
    result, 0.03125 degC/LSB, internal reference).
    Output code (binary two's complement): VIN * Gain * 32768 / VREF, clipped
    to -32768..32767 (+full scale VREF/Gain - 1 LSB = 7FFFh, -VREF/Gain = 8000h).
    DR[2:0] data rate, conversion time (single-shot, Table 12; continuous uses
    the same time): normal mode 20, 45, 90, 175, 330, 600, 1000 SPS
    (50.01, 22.27, 11.29, 5.80, 3.07, 1.71, 1.04 ms); turbo mode 40, 90, 180,
    350, 660, 1200, 2000 SPS (25.01, 11.14, 5.65, 2.90, 1.54, 0.86, 0.52 ms).
    CR2.DRDY is set when a conversion completes and cleared when its data are
    read; DCNT = 1 puts the conversion counter byte before the data, the
    counter is cleared when DCNT is changed from 0 to 1.
    A WREG restarts a conversion that is in progress (single-shot restarts it,
    continuous restarts the current conversion), as the datasheet specifies.
    General call (address 0x00) byte 06h resets the device (soft reset), other
    bytes are not acknowledged.

  Approximated / not modeled: offset, gain and noise errors; the PGA input range limits and the burn-out current
  sources (BCS) have no effect on the codes; the IDAC routing is stored only;
  data integrity output (CRC[1:0] = 01 inverted, 10 CRC16) is stored but only
  the plain conversion data are emitted; the DRDY pin is not driven (only
  CR2.DRDY); the I2C timeout and the exact start latencies (28.5/105
  tCLK); reserved MUX setting 15 and reserved data rates behave as 0 V and the
  slowest rate of the mode.

  Methods:
    adc:attach(bus, address)       connect to the I2C bus (0x40..0x4F)
    adc:set_input(pin, v)          input voltage of AIN0..AIN3 (number or fn)
    adc:input(pin)                 voltage of the input pin
    adc:set_avdd(v), adc:set_avss(v), adc:set_reference(v)
    adc:set_temperature(c)         internal temperature sensor [degC]
    adc:power_cycle()              power-on reset (same as the RESET command)
    adc:register(n)                configuration register 0..3 as read through RREG
    adc:conversions()              number of completed conversions
    adc:output()                   latest conversion result (signed 16-bit)
    adc:drdy()                     new conversion result ready (CR2 bit 7)
    adc:power_down()               in power-down mode
    adc:data_counter()             conversion data counter (8-bit)
    adc:describe()                 one line for the panel
------------------------------------------------------------------------------]]

local general_call = require("models.i2c_general_call")

local M = {}

local DEV = {}
DEV.__index = DEV

-- single-shot conversion times [ms] of Table 12 by DR[2:0] (index 7: reserved)
local CONV_MS = {
    normal = { 50.01, 22.27, 11.29, 5.80, 3.07, 1.71, 1.04, 1.04 },
    turbo = { 25.01, 11.14, 5.65, 2.90, 1.54, 0.86, 0.52, 0.52 },
}

-- MUX[3:0] -> positive and negative input pin (nil: special setting)
local MUX_PAIRS = {
    [0] = { 0, 1 },
    [1] = { 0, 2 },
    [2] = { 0, 3 },
    [3] = { 1, 0 },
    [4] = { 1, 2 },
    [5] = { 1, 3 },
    [6] = { 2, 3 },
    [7] = { 3, 2 },
}

local function warn_once(d, key, fmt, ...)
    d.warned = d.warned or {}
    if not d.warned[key] then
        d.warned[key] = true
        print(string.format("ads112c04: " .. fmt, ...))
    end
end

local function clamp(x, lo, hi)
    return math.max(lo, math.min(hi, x))
end

-- signed output code to the 16-bit two's complement register value
local function tocode(vin_gain_vref)
    local v = math.floor(vin_gain_vref + 0.5)

    v = clamp(v, -32768, 32767)
    return v & 0xFFFF
end

function M.new(opts)
    opts = opts or {}
    local d = setmetatable({}, DEV)

    d.avdd = opts.avdd or 3.3
    d.avss = opts.avss or 0.0
    d.vref_ext = opts.reference or 2.048
    d.temperature = opts.temperature or 25.0
    assert(type(d.avdd) == "number" and type(d.avss) == "number", "ads112c04: invalid supply")
    assert(type(d.vref_ext) == "number" and d.vref_ext > 0, "ads112c04: invalid reference")

    d.inputs = {}
    for pin = 0, 3 do
        d.inputs[pin] = (opts.inputs and opts.inputs[pin]) or 0.0
    end

    d:power_cycle()

    return d
end

-- host interface --------------------------------------------------------------

function DEV:set_input(pin, v)
    assert(math.type(pin) == "integer" and pin >= 0 and pin <= 3, "ads112c04: invalid input pin")
    assert(type(v) == "number" or type(v) == "function", "ads112c04: voltage or function expected")
    self.inputs[pin] = v
end

function DEV:input(pin)
    local v = self.inputs[pin]
    if type(v) == "function" then
        v = v()
    end
    return tonumber(v) or 0
end

function DEV:set_avdd(v)
    assert(type(v) == "number" and v > 0, "ads112c04: invalid supply")
    self.avdd = v
end

function DEV:set_avss(v)
    assert(type(v) == "number", "ads112c04: invalid ground")
    self.avss = v
end

function DEV:set_reference(v)
    assert(type(v) == "number" and v > 0, "ads112c04: invalid reference")
    self.vref_ext = v
end

function DEV:set_temperature(c)
    assert(type(c) == "number", "ads112c04: invalid temperature")
    self.temperature = c
end

function DEV:power_cycle()
    self.regs = { 0, 0, 0, 0 }
    self.powerdown = true
    self.pdown_pending = false
    self.conv_end = nil
    self.continuous = false
    self.result = 0
    self.data_ready = false
    self.nconv = 0
    self.counter = 0
    self.outbuf = 0
    self.out_count = 0
    self.out_gen = 0
    self.pending = nil
    self.rreg_addr = nil
    self.read_mode = nil
    self.read_idx = 0
    self.rdata = {}
    self.expect_cmd = true
    self.wreg_addr = nil
end

-- registers (regs[1] = CR0 .. regs[4] = CR3) -----------------------------------

function DEV:reg0()
    return self.regs[1]
end

function DEV:reg1()
    return self.regs[2]
end

function DEV:reg2()
    return self.regs[3]
end

function DEV:reg3()
    return self.regs[4]
end

function DEV:read_register(n)
    local v = self.regs[n + 1]
    if n == 2 then
        v = (v & 0x7F) | (self.data_ready and 0x80 or 0)
    elseif n == 3 then
        v = v & 0xFC
    end
    return v
end

-- conversion ------------------------------------------------------------------

function DEV:conv_ms()
    local cr1 = self.regs[2]
    local mode = (cr1 >> 4) & 1
    local dr = (cr1 >> 5) & 7
    return CONV_MS[mode == 1 and "turbo" or "normal"][dr + 1]
end

function DEV:start_conversion()
    self.powerdown = false
    self.pdown_pending = false
    self.continuous = ((self.regs[2] >> 3) & 1) == 1
    self.conv_end = host.time_ms() + self:conv_ms()
end

function DEV:sync()
    if not self.conv_end then
        return
    end
    local now = host.time_ms()
    if self.continuous and not self.pdown_pending then
        -- results of conversions overwritten before this access are not computed
        local skip = math.floor((now - self.conv_end) / self:conv_ms())
        if skip > 0 then
            self.nconv = self.nconv + skip
            self.counter = (self.counter + skip) & 0xFF
            self.conv_end = self.conv_end + skip * self:conv_ms()
        end
    end
    while self.conv_end and (now >= self.conv_end) do
        local t = self.conv_end
        self.nconv = self.nconv + 1
        self.counter = (self.counter + 1) & 0xFF
        self.result = self:convert()
        self.data_ready = true

        if self.continuous and not self.pdown_pending then
            self.conv_end = t + self:conv_ms()
        else
            self.conv_end = nil
            if self.pdown_pending then
                self.powerdown = true
                self.pdown_pending = false
            elseif not self.continuous then
                self.powerdown = true
            end
        end
    end
end

function DEV:convert()
    local cr0 = self.regs[1]
    local cr1 = self.regs[2]

    if (cr1 & 1) ~= 0 then
        -- temperature sensor mode: 14-bit result (0.03125 degC/LSB), left justified
        local code = clamp(math.floor(self.temperature / 0.03125), -8192, 8191)

        return ((code & 0x3FFF) << 2) & 0xFFFF
    end

    local mux = (cr0 >> 4) & 0xF
    local gain = 1 << ((cr0 >> 1) & 7)
    local vref_sel = (cr1 >> 1) & 3

    local vref
    if vref_sel == 0 then
        vref = 2.048
    elseif vref_sel == 1 then
        vref = self.vref_ext
    else
        vref = self.avdd - self.avss
    end

    local vin
    local pair = MUX_PAIRS[mux]

    if pair then
        vin = self:input(pair[1]) - self:input(pair[2])
    elseif mux >= 8 and mux <= 11 then
        -- AINN = AVSS internally: the PGA is bypassed and the gain is limited to 4
        vin = self:input(mux - 8) - self.avss
        if gain > 4 then
            gain = 4
        end
    elseif mux == 12 then
        vref = 2.048
        gain = 1
        vin = self.vref_ext / 4
    elseif mux == 13 then
        vref = 2.048
        gain = 1
        vin = (self.avdd - self.avss) / 4
    elseif mux == 14 then
        vin = 0
    else
        warn_once(self, "mux15", "reserved MUX setting 15 converts 0 V")
        vin = 0
    end

    if vref <= 0 then
        return 0
    end

    return tocode(vin * gain * 32768 / vref)
end

-- host readers ----------------------------------------------------------------

function DEV:register(n)
    assert(math.type(n) == "integer" and n >= 0 and n <= 3, "ads112c04: invalid register")
    self:sync()
    return self:read_register(n)
end

function DEV:conversions()
    self:sync()
    return self.nconv
end

function DEV:output()
    self:sync()
    return (self.result & 0x8000 ~= 0) and (self.result - 0x10000) or self.result
end

function DEV:drdy()
    self:sync()
    return self.data_ready
end

function DEV:power_down()
    self:sync()
    return self.powerdown
end

function DEV:data_counter()
    self:sync()
    return self.counter
end

function DEV:describe()
    self:sync()
    local mode
    if self.powerdown then
        mode = "power-down"
    elseif self.continuous then
        mode = "continuous"
    else
        mode = "single-shot"
    end
    return string.format(
        "%d conv, result %d, CR0 %02X CR1 %02X CR2 %02X CR3 %02X, %s%s",
        self.nconv,
        (self.result & 0x8000 ~= 0) and (self.result - 0x10000) or self.result,
        self:read_register(0),
        self:read_register(1),
        self:read_register(2),
        self:read_register(3),
        mode,
        self.data_ready and ", DRDY" or ""
    )
end

-- commands --------------------------------------------------------------------

function DEV:command(byte)
    if (byte & 0xFE) == 0x06 then
        self:power_cycle()
    elseif (byte & 0xFE) == 0x08 then
        self:start_conversion()
    elseif (byte & 0xFE) == 0x02 then
        if self.conv_end then
            self.pdown_pending = true
        else
            self.powerdown = true
            self.continuous = false
        end
    elseif (byte & 0xF0) == 0x10 then
        self.outbuf = self.result
        self.out_count = self.counter
        self.out_gen = self.nconv
        self.pending = "rdata"
    elseif (byte & 0xF0) == 0x20 then
        self.rreg_addr = (byte >> 2) & 3
        self.pending = "rreg"
    elseif (byte & 0xF0) == 0x40 then
        self.wreg_addr = (byte >> 2) & 3
        self.expect_cmd = false
    else
        warn_once(self, "cmd", "unknown command byte 0x%02X", byte)
    end
end

-- bus interface ---------------------------------------------------------------

function DEV:select(read)
    self:sync()

    if read then
        self.read_idx = 0
        self.rdata = {}

        if self.pending == "rreg" and self.rreg_addr then
            self.read_mode = "rreg"
            self.rdata[1] = self:read_register(self.rreg_addr)
        elseif self.pending == "rdata" then
            self.read_mode = "rdata"
            local i = 1
            if ((self.regs[3] >> 6) & 1) == 1 then
                self.rdata[i] = self.out_count
                i = i + 1
            end
            if ((self.regs[3] >> 4) & 3) ~= 0 then
                warn_once(self, "crc", "data integrity output (CRC/inverted data) is not emitted")
            end
            self.rdata[i] = (self.outbuf >> 8) & 0xFF
            self.rdata[i + 1] = self.outbuf & 0xFF
        else
            self.read_mode = "idle"
        end

        return true
    end

    self.read_mode = nil
    self.read_idx = 0
    self.rdata = {}
    self.expect_cmd = true
    self.wreg_addr = nil

    return true
end

function DEV:write(byte)
    self:sync()

    if not self.expect_cmd then
        local n = self.wreg_addr
        local addr = n

        if addr == 2 and (byte & ~self.regs[3]) & 0x40 ~= 0 then
            self.counter = 0 -- DCNT 0 -> 1
        end
        self.regs[addr + 1] = byte & ((addr == 2) and 0x7F or ((addr == 3) and 0xFC or 0xFF))

        if addr == 2 then
            if ((byte >> 4) & 3) ~= 0 then
                warn_once(self, "crc", "data integrity output (CRC/inverted data) is not emitted")
            end
        end

        self.expect_cmd = true
        self.wreg_addr = nil

        if self.conv_end then
            self:start_conversion()
        end

        return true
    end

    self:command(byte)

    return true
end

function DEV:read(last)
    -- "last" is not used by the device
    self.read_idx = self.read_idx + 1

    return self.rdata[self.read_idx] or 0xFF
end

function DEV:stop()
    self:sync()

    if self.read_mode == "rdata" then
        if self.nconv == self.out_gen then
            self.data_ready = false
        end
        self.pending = nil
    elseif self.read_mode == "rreg" then
        self.pending = nil
    end

    self.read_mode = nil
    self.read_idx = 0
    self.rdata = {}
    self.expect_cmd = true
    self.wreg_addr = nil
end

function DEV:on_general_call(byte)
    if byte == 0x06 then
        self:power_cycle()
        return true
    end

    return false
end

function DEV:attach(bus, address)
    if math.type(address) ~= "integer" or address < 0x40 or address > 0x4F then
        error(string.format("ads112c04: invalid address %s (0x40..0x4F)", tostring(address)), 2)
    end
    i2c.attach(bus, address, self)
    general_call.join(bus, address, self, "ads112c04")
    return self
end

return M
