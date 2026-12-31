--[[----------------------------------------------------------------------------
  ADS8332/ADS8331 16-bit 500 kSPS 8/4-channel SAR ADC model (Texas
  Instruments), SPI interface.

  Usage:
    local ads8332 = require("models.ads8332")
    local adc = ads8332.new{vref = 4.096, convst = "PE1", eoc = "PE2",
                            reset = "PE3"}:attach("SPI:1", "PE0")
    adc:set_input(0, 1.25)                     -- voltage of IN0 (to COM)
    adc:set_input(7, function() return dac:voltage() or 0 end)
    local up = ads8332.new{convst = "PE1"}     -- daisy chain: up -> adc
    adc:chain(up)                              -- SDO of up -> CDI of adc

  Options of new():
    type        "ads8332" (default, 8 channels) or "ads8331" (4 channels)
    vref        reference voltage (default 4.096 V)
    inputs      voltages of inputs {[0] = v, ...} (numbers or functions
                fn(channel) called at each conversion), default 0 V
    convst      CONVST pin (output of the system), falling edge starts the
                conversion (manual trigger), optional
    eoc         EOC/INT pin (input of the system), optional
    reset       RESET pin (output of the system, active low), optional

  Commands (4 bits D15..D12 of the frame, MSB first): 0000..0111 select
  channel 0..7 (manual channel select; ADS8331: 0..3), 1011 wake up, 1100
  read CFR, 1101 read data, 1110 write CFR (12 bits D11..D0 follow), 1111
  default mode (CFR = FFFh). CFR (default FFFh): D11 auto channel select, D10
  internal conversion clock (stored, conversions are immediate), D9 manual
  trigger (0: auto trigger), D8 250 kSPS (0: 500 kSPS), D7 EOC/INT active low,
  D6 EOC (0: INT), D5 pin 10 is EOC/INT output (0: CDI input of daisy chain),
  D4 auto-NAP disabled (stored: the chip wakes up for conversions), D3 nap disabled (0: nap now), D2 deep power-down
  disabled (0: deep power-down now), D1 TAG enabled, D0 0: software reset.

  SDO (SPI mode 1 or 2: data latched on the falling edge of SCLK; datasheet:
  CPOL = 1, CPHA = 0): every frame (FS/CS low) shifts out the conversion
  result loaded at the falling edge of FS/CS (straight binary, LSB = VREF /
  65536), then the TAG bits (channel of the result, when TAG is enabled) and
  zeros; read CFR: 4 MSBs of the result and the 12 CFR bits; the first frame
  after reset (power-on, RESET pin, D0, default mode) shifts out ones. Daisy
  chain (pin 10 of this device is CDI, CFR D5 = 0): the word of the device
  (16 bits, 24 bits with TAG) is followed by the data of the device in chain.
  The SDI, SCLK, FS/CS and CONVST lines are common.

  Conversions are immediate (1.6 us of the chip is not visible to the
  system): manual trigger by the falling edge of CONVST (or adc:convst()),
  auto trigger: a conversion is finished at each falling edge of FS/CS
  (continuous conversions of the chip, one result per frame). Auto channel
  select: the channel is incremented after each conversion up to the last
  channel (7, ADS8331: 3), then it starts again at the channel of the last
  conversion before auto channel select was enabled. INT is activated after a
  conversion and deactivated by the falling edge of FS/CS (auto trigger: at
  the end of each frame), EOC is not visible (conversion time). In nap and
  deep power-down conversions are ignored (a warning is printed); wake up:
  command 1011 (sets D3 and D2), write of CFR with D3 = D2 = 1, default mode
  (1111) and reset.

  Methods:
    adc:attach(bus, cs)           connect to SPI bus
    adc:chain(dev)                device connected to CDI (daisy chain)
    adc:set_input(ch, v), adc:input(ch)
    adc:convst()                  start conversion (board side CONVST)
    adc:cfr(), adc:channel()      configuration register, current channel
    adc:result()                  last conversion result and its channel
    adc:conversions()             number of conversions
    adc:power()                   "active", "nap", "deep"
------------------------------------------------------------------------------]]

local M = {}

local ADC = {}
ADC.__index = ADC

local TYPES = { ads8332 = 8, ads8331 = 4 }

local CFR_AUTO_CH = 0x800
local CFR_MANUAL_TRIG = 0x200
local CFR_ACTIVE_LOW = 0x080
local CFR_EOC = 0x040
local CFR_PIN10_OUT = 0x020
local CFR_NAP_DIS = 0x008
local CFR_DEEP_DIS = 0x004
local CFR_TAG = 0x002
local CFR_NO_RESET = 0x001

function M.new(opts)
    opts = opts or {}
    local d = setmetatable({}, ADC)
    d.type = string.lower(opts.type or "ads8332")
    d.nch = assert(TYPES[d.type], "ads8332: unknown type " .. tostring(opts.type))
    d.vref = opts.vref or 4.096
    assert(type(d.vref) == "number" and d.vref > 0, "ads8332: invalid vref")
    d.inputs = {}
    for ch, v in pairs(opts.inputs or {}) do
        d:set_input(ch, v)
    end
    d.convst_pin = opts.convst
    d.eoc_pin = opts.eoc
    d.reset_pin = opts.reset
    d.mode = { [1] = true, [2] = true }
    d.odr, d.odr_ch = 0, 0
    d.nconv = 0
    d.int_active = false
    d:reset_state()
    if d.convst_pin then
        gpio.on_change(d.convst_pin, function(level)
            if not level then
                d:convst()
            end
        end)
    end
    if d.reset_pin then
        d.in_reset = not gpio.get(d.reset_pin)
        gpio.on_change(d.reset_pin, function(level)
            d.in_reset = not level
            if not level then
                d:reset_state()
            end
        end)
    end
    return d
end

-- reset: default CFR, first frame shifts out ones
function ADC:reset_state()
    self.cfr_reg = 0xFFF
    self.channel_n = self.channel_n or 0
    self.start_ch = self.channel_n
    self.pd = "active"
    self.ones = true
    self.int_active = false
    self:drive_pin()
end

-- host interface --------------------------------------------------------------
function ADC:set_input(ch, v)
    assert(math.type(ch) == "integer" and ch >= 0 and ch < self.nch, "ads8332: invalid channel " .. tostring(ch))
    assert(type(v) == "number" or type(v) == "function", "ads8332: voltage or function expected")
    self.inputs[ch] = v
end

function ADC:input(ch)
    local v = self.inputs[ch] or 0
    if type(v) == "function" then
        v = v(ch)
    end
    return tonumber(v) or 0
end

function ADC:cfr()
    return self.cfr_reg
end

function ADC:channel()
    return self.channel_n
end

function ADC:result()
    return self.odr, self.odr_ch
end

function ADC:conversions()
    return self.nconv
end

function ADC:power()
    return self.pd
end

function ADC:chain(dev)
    assert(getmetatable(dev) == ADC, "ads8332: device of daisy chain must be ADS833x model")
    self.upstream = dev
    return self
end

-- conversion ------------------------------------------------------------------
function ADC:convert()
    if self.in_reset then
        return
    end
    if self.pd ~= "active" then
        if not self.pd_warned then
            self.pd_warned = true
            print(string.format("ads8332: conversion ignored, device in %s power-down", self.pd))
        end
        return
    end
    local ch = self.channel_n
    local code = math.floor(self:input(ch) / self.vref * 65536)
    self.odr = math.max(0, math.min(0xFFFF, code))
    self.odr_ch = ch
    self.nconv = self.nconv + 1
    if self.cfr_reg & CFR_AUTO_CH ~= 0 then
        local nxt = ch + 1
        if nxt >= self.nch then
            nxt = self.start_ch
        end
        self.channel_n = nxt
    end
    if self.cfr_reg & CFR_EOC == 0 then
        self.int_active = true
        self:drive_pin()
    end
end

function ADC:convst()
    if self.cfr_reg & CFR_MANUAL_TRIG ~= 0 then
        self:convert()
    end
end

-- EOC/INT pin: active INT, EOC never active (conversion time is not visible)
function ADC:drive_pin()
    if not self.eoc_pin then
        return
    end
    local cfr = self.cfr_reg
    if cfr & CFR_PIN10_OUT == 0 then
        gpio.release(self.eoc_pin) -- CDI input
        return
    end
    local active = cfr & CFR_EOC == 0 and self.int_active
    local active_level = cfr & CFR_ACTIVE_LOW == 0
    gpio.set(self.eoc_pin, active == active_level)
end

function ADC:write_cfr(v)
    local old = self.cfr_reg
    if v & CFR_NO_RESET == 0 then
        self:reset_state()
        return
    end
    self.cfr_reg = v
    if v & CFR_AUTO_CH ~= 0 and old & CFR_AUTO_CH == 0 then
        self.start_ch = self.odr_ch -- channel of the last conversion
        self.channel_n = self.start_ch
    end
    if v & CFR_DEEP_DIS == 0 then
        self:power_down("deep")
    elseif v & CFR_NAP_DIS == 0 then
        self:power_down("nap")
    else
        self.pd = "active" -- D3 and D2 set to 1: wake up
    end
    self:drive_pin()
end

function ADC:power_down(state)
    self.pd = state
    self.pd_warned = false
end

function ADC:command(cmd)
    if cmd <= 7 then
        if cmd < self.nch and self.cfr_reg & CFR_AUTO_CH == 0 then
            self.channel_n = cmd
        end
    elseif cmd == 0xB then
        self.cfr_reg = self.cfr_reg | CFR_NAP_DIS | CFR_DEEP_DIS
        self.pd = "active"
    end
end

-- SPI interface ---------------------------------------------------------------
-- bit of the output stream (1..)
function ADC:out_bit(k)
    if self.frame_ones then
        return 1
    end
    if k <= #self.word then
        return self.word[k]
    end
    if self.cfr_reg & CFR_PIN10_OUT == 0 then
        return self.cdi[k - #self.word] or 0
    end
    return 0
end

function ADC:select()
    if self.upstream then
        self.upstream:select()
    end
    if self.cfr_reg & CFR_MANUAL_TRIG == 0 then
        self:convert() -- auto trigger: continuous conversions
    end
    if self.int_active then
        self.int_active = false
        self:drive_pin()
    end
    local tag = self.cfr_reg & CFR_TAG ~= 0
    local chain = self.cfr_reg & CFR_PIN10_OUT == 0
    local len = chain and (tag and 24 or 16) or (tag and 19 or 16)
    local w = {}
    for i = 15, 0, -1 do
        w[#w + 1] = (self.odr >> i) & 1
    end
    if tag then
        for i = 2, 0, -1 do
            w[#w + 1] = (self.odr_ch >> i) & 1
        end
    end
    for _ = #w + 1, len do
        w[#w + 1] = 0
    end
    self.word = w
    self.frame_ones = self.ones
    self.cdi = {}
    self.inbits = {}
    self.pos = 0
    self.cmd = nil
end

function ADC:transfer(byte)
    if not self.inbits then
        self:select() -- always selected device (no CS)
    end
    if self.upstream then
        local up = self.upstream:transfer(byte)
        for i = 7, 0, -1 do
            self.cdi[#self.cdi + 1] = (up >> i) & 1
        end
    end
    for i = 7, 0, -1 do
        self.inbits[#self.inbits + 1] = (byte >> i) & 1
    end
    local n = #self.inbits
    if not self.cmd and n >= 4 then
        local b = self.inbits
        self.cmd = (b[1] << 3) | (b[2] << 2) | (b[3] << 1) | b[4]
        if self.cmd == 0xC then
            for i = 11, 0, -1 do
                self.word[16 - i] = (self.cfr_reg >> i) & 1
            end
            for k = 17, #self.word do
                self.word[k] = 0
            end
        end
        self:command(self.cmd)
    end
    if self.cmd == 0xE and not self.cfr_done and n >= 16 then
        self.cfr_done = true
        local v = 0
        for k = 5, 16 do
            v = (v << 1) | self.inbits[k]
        end
        self.wcfr = v
    end
    local out = 0
    for k = self.pos + 1, self.pos + 8 do
        out = (out << 1) | self:out_bit(k)
    end
    self.pos = self.pos + 8
    return out
end

function ADC:deselect()
    if self.upstream then
        self.upstream:deselect()
    end
    if self.inbits and #self.inbits > 0 then
        self.ones = false
    end
    if self.wcfr then
        self:write_cfr(self.wcfr)
    elseif self.cmd == 0xF then
        self:reset_state() -- default mode
    end
    self.wcfr, self.cfr_done, self.cmd, self.inbits = nil, nil, nil, nil
    if self.cfr_reg & CFR_MANUAL_TRIG == 0 and self.cfr_reg & CFR_EOC == 0 and self.pd == "active" then
        self.int_active = true -- auto trigger: next conversion finished
        self:drive_pin()
    end
end

function ADC:attach(bus, cs)
    spi.attach(bus, cs, self)
    return self
end

return M
