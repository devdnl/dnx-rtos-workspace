--[[----------------------------------------------------------------------------
  DAC5571 I2C 8-bit digital-to-analog converter model (Texas Instruments).

  Usage:
    local dac5571 = require("models.dac5571")
    local dac = dac5571.new{vdd = 3.3}:attach("I2C:1", 0x4C)   -- A0 = 0
    dac:connect_adc("ADC:0", 4)                 -- VOUT -> channel 4 of ADC:0
    dac:on_change(function(v, code, mode) print(v, code, mode) end)
    print(dac:voltage(), dac:code(), dac:mode())

  Options of new():
    vdd         supply (and reference) voltage, default 3.3 V
    code        initial value of the DAC register (default 0: power-on reset)
    broadcast   answer the broadcast address 0x48 of the bus (default true),
                see below
    readback    read transfers return the DAC register (default true), false:
                read address is not acknowledged

  Addresses: 0x4C (A0 = 0) and 0x4D (A0 = 1), broadcast address 0x48 (all
  DAC5571 devices of the bus, regardless of A0: synchronous update or power
  down of more devices; read is not acknowledged). The broadcast address is
  attached by the first DAC of the bus, when it is not used by other device.

  Write transfer: pairs of bytes, control/most significant byte
  0 0 PD1 PD0 D7 D6 D5 D4 and least significant byte D3 D2 D1 D0 x x x x;
  the DAC register and the power-down mode are updated after the second byte
  of each pair (more pairs in one transfer: fast update), a single byte
  without its pair is ignored. Power-down modes (PD1 PD0): 00 normal
  operation, 01 output 1 kOhm to GND, 10 100 kOhm to GND, 11 high impedance;
  the DAC register is not changed by power-down. VOUT = VDD * D / 256.
  Read transfer (the datasheet describes only writes, as readback of other
  devices of the family): the same two bytes (PD bits and data), repeated.

  Methods:
    dac:attach(bus, address)    connect to I2C bus (0x4C or 0x4D)
    dac:code()                  DAC register (0..255)
    dac:mode()                  "normal", "1k", "100k" or "hiz"
    dac:voltage()               output voltage (V), 0 in power-down with
                                resistor to GND, nil: high impedance
    dac:set_vdd(v)              supply voltage
    dac:updates()               number of updates of the DAC register
    dac:on_change(fn)           fn(voltage, code, mode) after each update
    dac:connect_adc(bus, ch)    output connected to channel of ADC of the
                                system (adc.set(), high impedance: 0 V)
------------------------------------------------------------------------------]]

local M = {}

local DAC = {}
DAC.__index = DAC

local MODES = { [0] = "normal", "1k", "100k", "hiz" }
local BROADCAST = 0x48

-- broadcast devices of buses: bus name -> {devs = {...}}
local broadcast = {}

function M.new(opts)
    opts = opts or {}
    local d = setmetatable({}, DAC)
    d.vdd = opts.vdd or 3.3
    assert(type(d.vdd) == "number" and d.vdd > 0, "dac5571: invalid vdd")
    d.reg = opts.code or 0
    assert(math.type(d.reg) == "integer" and d.reg >= 0 and d.reg <= 255, "dac5571: invalid code")
    d.pd = 0
    d.broadcast = opts.broadcast ~= false
    d.readback = opts.readback ~= false
    d.nupdates = 0
    d.callbacks = {}
    return d
end

-- host interface --------------------------------------------------------------
function DAC:code()
    return self.reg
end

function DAC:mode()
    return MODES[self.pd]
end

function DAC:voltage()
    if self.pd == 0 then
        return self.vdd * self.reg / 256
    elseif self.pd == 3 then
        return nil
    end
    return 0
end

function DAC:set_vdd(v)
    assert(type(v) == "number" and v > 0, "dac5571: invalid vdd")
    self.vdd = v
    self:notify()
end

function DAC:updates()
    return self.nupdates
end

function DAC:on_change(fn)
    table.insert(self.callbacks, fn)
    return self
end

function DAC:connect_adc(bus, ch)
    local function set(v)
        adc.set(bus, ch, v or 0)
    end
    set(self:voltage())
    return self:on_change(set)
end

function DAC:notify()
    local v = self:voltage()
    for _, fn in ipairs(self.callbacks) do
        fn(v, self.reg, MODES[self.pd])
    end
end

-- update of DAC register by pair of bytes
function DAC:load(msb, lsb)
    if msb & 0xC0 ~= 0 and not self.warned then
        self.warned = true
        print(string.format("dac5571: bits 7..6 of control byte should be 0 (0x%02X)", msb))
    end
    self.pd = (msb >> 4) & 3
    self.reg = ((msb & 0x0F) << 4) | (lsb >> 4)
    self.nupdates = self.nupdates + 1
    self:notify()
end

-- bus interface ---------------------------------------------------------------
function DAC:select(read)
    if read and not self.readback then
        return false
    end
    self.msb = nil
    self.rcnt = 0
    return true
end

function DAC:write(byte)
    if self.msb == nil then
        self.msb = byte
    else
        self:load(self.msb, byte)
        self.msb = nil
    end
    return true
end

function DAC:read()
    local v
    if self.rcnt % 2 == 0 then
        v = (self.pd << 4) | (self.reg >> 4)
    else
        v = (self.reg << 4) & 0xF0
    end
    self.rcnt = self.rcnt + 1
    return v
end

function DAC:stop()
    self.msb = nil -- byte without its pair is ignored
end

-- broadcast address: bytes are passed to all devices of the bus
local function broadcast_device(list)
    local b = { devs = list }

    function b:select(read)
        if read then
            return false
        end
        for _, d in ipairs(self.devs) do
            d:select(false)
        end
        return true
    end

    function b:write(byte)
        for _, d in ipairs(self.devs) do
            d:write(byte)
        end
        return true
    end

    function b:stop()
        for _, d in ipairs(self.devs) do
            d:stop()
        end
    end

    return b
end

function DAC:attach(bus, address)
    if address ~= 0x4C and address ~= 0x4D then
        error(string.format("dac5571: invalid address 0x%02X (0x4C, 0x4D)", tonumber(address) or -1), 2)
    end
    i2c.attach(bus, address, self)
    if self.broadcast then
        local b = broadcast[bus]
        if not b or i2c.device(bus, BROADCAST) ~= b then
            if i2c.device(bus, BROADCAST) == nil then
                b = broadcast_device({})
                broadcast[bus] = b
                i2c.attach(bus, BROADCAST, b)
            else
                print(string.format("dac5571: broadcast address 0x%02X of %s is used by other device", BROADCAST, bus))
                b = nil
            end
        end
        if b then
            table.insert(b.devs, self)
        end
    end
    return self
end

return M
