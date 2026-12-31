--[[----------------------------------------------------------------------------
  ADS1110 16-bit self-calibrating delta-sigma ADC model with 2.048 V internal
  reference (Texas Instruments), I2C interface.

  Usage:
    local ads1110 = require("models.ads1110")
    local adc = ads1110.new{input = 1.0}:attach("I2C:1", 0x4A)  -- ADS1110A2
    adc:set_input(-0.25)                         -- VIN+ - VIN- (V)
    adc:set_input(function() return dac:voltage() or 0 end)
    print(adc:output(), adc:config(), adc:conversions(), adc:data_ready())

  Options of new():
    input       differential input voltage VIN+ - VIN- (number or function
                fn() called at each conversion, default 0 V)
    timing      conversion time of the chip (default true): 1 / data rate
                (240, 60, 30, 15 SPS); false: single conversion is finished
                at once, continuous mode converts at each access
    general_call  answer the general call address 0x00 of the bus (default
                true, shared with other models, models/i2c_general_call.lua),
                see below

  Addresses: 0x48..0x4F (ADS1110A0..A7, marking ED0..ED7, address 1001aaa set
  at the factory).

  Read transfer: output register MSB, LSB, configuration register, then FFh.
  Write transfer: one byte (configuration register), next bytes are not
  acknowledged and ignored.
  Configuration register (power-up 8Ch): bit 7 ST/DRDY, bits 6..5 reserved
  (0, written 1s are ignored with a warning), bit 4 SC (1: single
  conversion, 0: continuous), bits 3..2 DR (00 240 SPS, 01 60 SPS, 10 30 SPS,
  11 15 SPS), bits 1..0 PGA (gain 1, 2, 4, 8).
  Output code (two's complement, sign extended): -min_code * PGA * VIN /
  2.048 V (rounded down), min_code: 240 SPS -2048 (12 bits), 60 SPS -8192,
  30 SPS -16384, 15 SPS -32768 (16 bits); clipped to min_code..-min_code - 1.
  ST/DRDY (read): 0 when the output register holds new data, 1 when the data
  was read before. It is cleared when a conversion result is written to the
  output register and set after the configuration register is read (third
  byte of a read transfer; a read of the output register only keeps it). In
  single conversion mode it reads 1 during a conversion.
  Continuous mode: writes of ST/DRDY are ignored, the output register is
  updated after each conversion (a change of DR or PGA restarts the
  conversion). Single conversion mode: write of ST/DRDY = 1 starts a
  conversion when the device is idle (ignored during conversion), the device
  powers down after the conversion. Switch from continuous to single mode: the
  current conversion is finished, then the device powers down.
  The output register is 0 after power-up until the first conversion
  (ST/DRDY 1). Conversions are computed when the device is accessed (the chip
  has no output pins), with the time of the host.
  General call (address 0x00, shared with other models of the bus): data byte
  06h resets the device (as power-up: conversion interrupted, output 0,
  configuration 8Ch), 04h is acknowledged (no effect), other bytes are not
  acknowledged; read is not acknowledged.

  Methods:
    adc:attach(bus, address)    connect to I2C bus (0x48..0x4F)
    adc:set_input(v), adc:input()   differential input voltage
    adc:output()                output register (signed)
    adc:config()                configuration register (ST/DRDY as read,
                                not changed by this call)
    adc:data_ready()            true: the output register holds new data
                                (ST/DRDY 0)
    adc:conversions()           number of finished conversions
    adc:busy()                  true: single conversion in progress
    adc:power_cycle()           power-up reset
  Constant: ads1110.VREF        internal reference voltage (2.048 V)
------------------------------------------------------------------------------]]

local general_call = require("models.i2c_general_call")

local M = {}

M.VREF = 2.048

local DEV = {}
DEV.__index = DEV

local RATES = { [0] = 240, 60, 30, 15 } -- SPS
local MIN_CODE = { [0] = -2048, -8192, -16384, -32768 }
local CFG_RESET = 0x8C

function M.new(opts)
    opts = opts or {}
    local d = setmetatable({}, DEV)
    d:set_input(opts.input or 0)
    d.timing = opts.timing ~= false
    d.general_call = opts.general_call ~= false
    d.nconv = 0
    d:power_cycle()
    return d
end

-- host interface --------------------------------------------------------------
function DEV:set_input(v)
    assert(type(v) == "number" or type(v) == "function", "ads1110: voltage or function expected")
    self.vin = v
end

function DEV:input()
    local v = self.vin
    if type(v) == "function" then
        v = v()
    end
    return tonumber(v) or 0
end

function DEV:output()
    self:sync()
    return (self.out & 0x8000 ~= 0) and (self.out - 0x10000) or self.out
end

function DEV:config()
    self:sync()
    return self:config_value()
end

function DEV:data_ready()
    self:sync()
    return self:status() == 0
end

function DEV:conversions()
    self:sync()
    return self.nconv
end

function DEV:busy()
    self:sync()
    return self.single and self.busy_until ~= nil
end

function DEV:power_cycle()
    self.cfg = CFG_RESET & 0x1F
    self.out = 0
    self.drdy = 1 -- no new data
    self.single = false
    self.busy_until = nil
    self:restart()
end

-- conversions -----------------------------------------------------------------
function DEV:period()
    return 1000 / RATES[(self.cfg >> 2) & 3]
end

function DEV:restart()
    self.t0 = host.time_ms()
    self.done = 0 -- conversions of continuous mode since t0
end

function DEV:convert()
    local dr = (self.cfg >> 2) & 3
    local min = MIN_CODE[dr]
    local gain = 1 << (self.cfg & 3)
    local code = math.floor(-min * gain * self:input() / M.VREF)
    code = math.max(min, math.min(-min - 1, code))
    self.out = code & 0xFFFF
    self.drdy = 0 -- new data
    self.nconv = self.nconv + 1
end

-- conversions finished until now
function DEV:sync()
    local now = host.time_ms()
    if self.single then
        if self.busy_until and (not self.timing or now >= self.busy_until) then
            self.busy_until = nil
            self:convert()
        end
    elseif not self.timing then
        self:convert()
    else
        local n = math.floor((now - self.t0) / self:period())
        if n > self.done then
            self.nconv = self.nconv + (n - self.done - 1) -- conversions not seen (overwritten)
            self.done = n
            self:convert()
        end
    end
end

-- ST/DRDY as read
function DEV:status()
    if self.single and self.busy_until then
        return 1 -- conversion in progress: output register holds old data
    end
    return self.drdy
end

function DEV:config_value()
    return (self:status() << 7) | self.cfg
end

function DEV:write_config(v)
    self:sync()
    if v & 0x60 ~= 0 and not self.warned then
        self.warned = true
        print(string.format("ads1110: reserved bits 6..5 of configuration should be 0 (0x%02X)", v))
    end
    local old = self.cfg
    self.cfg = v & 0x1F
    local single = v & 0x10 ~= 0
    if single and not self.single then
        -- continuous -> single: the current conversion is finished
        self.single = true
        self.busy_until = self.t0 + (self.done + 1) * (1000 / RATES[(old >> 2) & 3])
        if not self.timing then
            self.busy_until = nil
        end
    elseif not single and self.single then
        self.single = false
        self.busy_until = nil
        self:restart()
    elseif not single and (old & 0x0F) ~= (self.cfg & 0x0F) then
        self:restart() -- new data rate or gain
    end
    if self.single and v & 0x80 ~= 0 and not self.busy_until then
        self.busy_until = host.time_ms() + self:period()
        if not self.timing then
            self:sync()
        end
    end
end

-- bus interface ---------------------------------------------------------------
function DEV:select(read)
    self.n = 0
    if read then
        self:sync()
        self.rdata = { self.out >> 8, self.out & 0xFF, self:config_value() }
    end
    return true
end

function DEV:write(byte)
    self.n = self.n + 1
    if self.n > 1 then
        return false -- only the first byte is acknowledged
    end
    self:write_config(byte)
    return true
end

function DEV:read()
    self.n = self.n + 1
    if self.n == 3 then
        self.drdy = 1 -- configuration register read: the data is not new
    end
    return self.rdata[self.n] or 0xFF
end

-- data byte of general call (address 0x00): 06h reset, 04h acknowledged
function DEV:on_general_call(byte)
    if byte == 0x06 then
        self:power_cycle()
        return true
    end
    return byte == 0x04
end

function DEV:attach(bus, address)
    if math.type(address) ~= "integer" or address < 0x48 or address > 0x4F then
        error(string.format("ads1110: invalid address %s (0x48..0x4F)", tostring(address)), 2)
    end
    i2c.attach(bus, address, self)
    if self.general_call then
        general_call.join(bus, self, "ads1110")
    end
    return self
end

return M
