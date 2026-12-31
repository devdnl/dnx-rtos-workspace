--[[----------------------------------------------------------------------------
  ADS8332 test executed in dnx RTOS (lua program) with board boards/test.lua:
  converter on SPI:4 (CS PE0, mode 1, VREF 4.096 V, channels 0..5: 0.5 V *
  channel, channels 6 and 7: outputs of DAC5571 converters of I2C:2), CONVST
  <- PE1, EOC/INT -> PE2, RESET <- PE3, second converter in daisy chain
  (channels: 4.0 V - 0.5 V * channel). Frames are transferred by
  dnx.spi.transceive (one CS activation each), signals by GPIO port E,
  inputs and state of converters are checked by the test control device
  (I2C:0 0x30).
------------------------------------------------------------------------------]]

local T = require("testlib")
local spi = require("dnx.spi")
local test, expect = T.test, T.expect

local CTL = "/dev/i2c-ow-ctl"
local ADS = "/dev/spi-ads"
local ADS_M2 = "/dev/spi-ads-m2" -- the same converter, SPI mode 2
local GPIOE = "/dev/gpioe"
local DAC = { [0] = "/dev/i2c-dac0", [1] = "/dev/i2c-dac1" }

-- port E pins
local CS_ADS, CONVST, EOC, RESET, CS_A1335 = 0, 1, 2, 3, 9

-- commands (bits 15..12 of the frame)
local CMD_DATA, CMD_RD_CFR, CMD_WR_CFR, CMD_DEFAULT, CMD_WAKE = 0xD, 0xC, 0xE, 0xF, 0xB

local VREF = 4.096

local ctl

local function open(path)
    local f = assert(io.open(path, "r+b"))
    f:setvbuf("no")
    return f
end

local function query(cmd)
    ctl:seek("set", 0)
    assert(ctl:write(cmd))
    ctl:seek("set", 0)
    return (assert(ctl:read(128)):match("^[^%z]*"))
end

local function control(cmd)
    local r = query(cmd)
    expect(r == "ok", "control '" .. cmd .. "': " .. r)
end

local function hex(s)
    return (tostring(s):gsub(".", function(c)
        return string.format("%02X ", c:byte())
    end))
end

-- port E: CS pins of SPI:4 devices are kept inactive (high) ---------------------
local pe_out = 0

local function pe_write(v)
    pe_out = v | (1 << CS_ADS) | (1 << CS_A1335)
    local f = assert(io.open(GPIOE, "r+b"))
    f:setvbuf("no")
    f:write(string.pack("<I4", pe_out))
    f:close()
end

local function pe_set(n, level)
    pe_write(level and (pe_out | (1 << n)) or (pe_out & ~(1 << n)))
end

local function pe_pin(n)
    local f = assert(io.open(GPIOE, "rb"))
    f:setvbuf("no")
    local s = assert(f:read(4))
    f:close()
    return (string.unpack("<I4", s) >> n) & 1 == 1
end

local function convst()
    pe_set(CONVST, false)
    pe_set(CONVST, true)
    query("ads 0 cfr") -- request is handled by the board after events of pins
end

-- SPI frames --------------------------------------------------------------------
-- frame of command and 12 bits of data, nbytes: length of frame (default 2)
local function frame(cmd, data, nbytes, dev)
    local tx = string.pack(">I2", (cmd << 12) | ((data or 0) & 0xFFF))
    tx = tx .. string.rep("\0", (nbytes or 2) - 2)
    local r, err = spi.transceive(dev or ADS, tx)
    if not r then
        error("transceive: " .. tostring(err), 2)
    end
    return r
end

local function word(r, pos)
    return (string.unpack(">I2", r, pos))
end

local function write_cfr(v)
    frame(CMD_WR_CFR, v)
    local c = query("ads 0 cfr")
    expect(c == string.format("%03X", v), string.format("CFR %s, expected %03X", c, v))
end

-- conversion of channel (manual channel select and trigger), result
local function convert(ch)
    frame(ch)
    convst()
    return word(frame(CMD_DATA))
end

local function code_of(v)
    return math.floor(v / VREF * 65536)
end

local function dac(n, code, pd)
    local f = open(DAC[n])
    assert(f:write(string.char(((pd or 0) << 4) | (code >> 4), (code << 4) & 0xF0)))
    f:close()
end

local function conversions(n)
    return tonumber(query("ads " .. n .. " conv"))
end

-- tests ------------------------------------------------------------------------------
test("Create devices (modprobe -c), RESET and CONVST inactive", function()
    T.modprobe("I2C", 0, 22, CTL, "address=0x30")
    ctl = open(CTL)
    T.modprobe("GPIO", 4, 0, GPIOE)
    T.modprobe("SPI", 4, 0, ADS, "cs_port=4,cs_pin=0,mode=1")
    T.modprobe("SPI", 4, 1, "/dev/spi-a1335", "cs_port=4,cs_pin=9,mode=3") -- CS of A1335 inactive
    T.modprobe("SPI", 4, 2, ADS_M2, "cs_port=4,cs_pin=0,mode=2")
    T.modprobe("I2C", 2, 40, DAC[0], "address=0x4C")
    T.modprobe("I2C", 2, 41, DAC[1], "address=0x4D")
    pe_write((1 << CONVST) | (1 << RESET))
    control("ads init")
    expect(query("ads 0 cfr") == "FFF", "CFR " .. query("ads 0 cfr"))
end)

test("RESET pin and default mode command: the first frame shifts out ones", function()
    frame(CMD_DATA)
    pe_set(RESET, false)
    pe_set(RESET, true)
    local r = frame(CMD_DATA)
    expect(r == "\xFF\xFF", "frame after RESET: " .. hex(r))
    r = frame(CMD_DATA)
    expect(r ~= "\xFF\xFF", "second frame: " .. hex(r))
    frame(CMD_DEFAULT)
    r = frame(CMD_DATA)
    expect(r == "\xFF\xFF", "frame after default mode command: " .. hex(r))
end)

test("Manual channel select, conversion started by CONVST (falling edge)", function()
    write_cfr(0x7FD) -- default FFFh: auto channel select
    local n = conversions(0)
    for ch = 0, 5 do
        local v = convert(ch)
        expect(v == 8000 * ch, string.format("channel %d: %d, expected %d", ch, v, 8000 * ch))
    end
    expect(conversions(0) == n + 6, "conversions " .. conversions(0) - n)
    control("ads 0 in 2 3.3")
    expect(convert(2) == code_of(3.3), "channel 2 set by board: " .. convert(2))
    control("ads 0 in 2 4.2")
    expect(convert(2) == 0xFFFF, "input above VREF: " .. convert(2))
    control("ads 0 in 2 1.0")
end)

test("Read and write of CFR (both converters receive SDI)", function()
    local v = convert(5)
    local r = word(frame(CMD_RD_CFR))
    expect(r & 0x0FFF == 0x7FD, string.format("CFR read 0x%03X", r & 0xFFF))
    expect(r >> 12 == v >> 12, string.format("4 MSBs of the result: %X, expected %X", r >> 12, v >> 12))
    write_cfr(0x6FD)
    expect(word(frame(CMD_RD_CFR)) & 0xFFF == 0x6FD, "CFR read after write")
    expect(query("ads 1 cfr") == "6FD", "CFR of the second converter " .. query("ads 1 cfr"))
end)

test("INT after CONVST (manual trigger), cleared by the frame; polarity", function()
    write_cfr(0x7BD) -- INT, active low
    expect(pe_pin(EOC), "INT active before conversion")
    convst()
    expect(not pe_pin(EOC), "INT not active after conversion")
    expect(word(frame(CMD_DATA)) == 8000 * 5, "result")
    expect(pe_pin(EOC), "INT not cleared by the frame")
    write_cfr(0x73D) -- INT, active high
    expect(not pe_pin(EOC), "INT active (active high)")
    convst()
    expect(pe_pin(EOC), "INT not active after conversion (active high)")
    frame(CMD_DATA)
    expect(not pe_pin(EOC), "INT not cleared (active high)")
    write_cfr(0x7FD) -- EOC
    expect(pe_pin(EOC), "EOC active")
end)

test("Auto trigger: conversion at each frame, INT after the frame", function()
    write_cfr(0x5BD) -- auto trigger, INT active low, manual channel select
    expect(not pe_pin(EOC), "INT not active after the frame")
    frame(3)
    local n = conversions(0)
    local v = word(frame(CMD_DATA))
    expect(v == 24000, "channel 3: " .. v)
    frame(1)
    v = word(frame(CMD_DATA))
    expect(v == 8000, "channel 1: " .. v)
    expect(conversions(0) == n + 3, "conversions " .. conversions(0) - n)
    expect(not pe_pin(EOC), "INT not active")
    convst()
    expect(conversions(0) == n + 3, "conversion started by CONVST in auto trigger mode")
    write_cfr(0x7FD)
end)

test("DAC5571 outputs on channels 6 and 7", function()
    dac(0, 0x80)
    dac(1, 0x40)
    expect(convert(6) == code_of(1.65), "channel 6 (DAC 0, 1.65 V): " .. convert(6))
    expect(convert(7) == code_of(1.25), "channel 7 (DAC 1, 1.25 V): " .. convert(7))
    dac(1, 0x40, 1)
    expect(convert(7) == 0, "channel 7 (DAC 1 power-down): " .. convert(7))
    dac(1, 0x40, 0)
end)

test("Auto channel select with TAG (24-bit frames), wrap to the start channel", function()
    convert(2)
    write_cfr(0xDBF) -- auto channel, auto trigger, TAG
    local exp = { 2, 3, 4, 5, 6, 7, 2, 3 }
    local val = { [6] = code_of(1.65), [7] = code_of(1.25) }
    for i, ch in ipairs(exp) do
        local r = string.unpack(">I3", frame(CMD_DATA, 0, 3))
        local v, tag = r >> 8, (r >> 5) & 7
        local e = val[ch] or 8000 * ch
        expect(tag == ch and v == e, string.format("frame %d: channel %d value %d, expected %d %d", i, tag, v, ch, e))
        expect(r & 0x1F == 0, "zeros after TAG")
    end
    write_cfr(0x7FD)
end)

test("Daisy chain: second converter on CDI (32 and 48-bit frames)", function()
    write_cfr(0x7DD) -- pin 10: CDI, manual trigger and channel select
    frame(1)
    convst()
    local r = frame(CMD_DATA, 0, 4)
    expect(word(r, 1) == 8000 and word(r, 3) == 56000, "chain: " .. hex(r))
    write_cfr(0x7DF) -- with TAG
    frame(4)
    convst()
    r = frame(CMD_DATA, 0, 6)
    local a, b = string.unpack(">I3>I3", r)
    expect(a == ((32000 << 8) | (4 << 5)), string.format("first converter: %06X", a))
    expect(b == ((32000 << 8) | (4 << 5)), string.format("second converter: %06X", b))
    write_cfr(0x7FD)
    r = frame(CMD_DATA, 0, 4)
    expect(word(r, 3) == 0, "CDI used with pin 10 as EOC: " .. hex(r))
end)

test("Nap and deep power-down, wake up command", function()
    convert(1)
    frame(CMD_WR_CFR, 0x7F5) -- nap
    expect(query("ads 0 power") == "nap", "power " .. query("ads 0 power"))
    local n = conversions(0)
    convst()
    expect(conversions(0) == n, "conversion in nap")
    frame(CMD_WAKE)
    expect(query("ads 0 power") == "active", "power after wake up " .. query("ads 0 power"))
    expect(query("ads 0 cfr") == "7FD", "CFR after wake up command " .. query("ads 0 cfr"))
    expect(convert(3) == 24000, "conversion after wake up")
    frame(CMD_WR_CFR, 0x7F5) -- nap
    write_cfr(0x7FD)
    expect(query("ads 0 power") == "active", "power after D3 set to 1 " .. query("ads 0 power"))
    frame(CMD_WR_CFR, 0x7F9) -- deep power-down
    expect(query("ads 0 power") == "deep", "power " .. query("ads 0 power"))
    frame(CMD_WAKE)
    expect(query("ads 0 power") == "active", "power after wake up " .. query("ads 0 power"))
    frame(CMD_WR_CFR, 0x7F9)
    frame(CMD_DEFAULT)
    expect(query("ads 0 power") == "active", "power after default mode " .. query("ads 0 power"))
    expect(query("ads 0 cfr") == "FFF", "CFR after default mode " .. query("ads 0 cfr"))
    frame(CMD_DATA)
end)

test("Software reset (CFR D0 = 0), SPI mode 2", function()
    write_cfr(0x7FD)
    frame(CMD_WR_CFR, 0x7FC)
    expect(query("ads 0 cfr") == "FFF", "CFR after reset " .. query("ads 0 cfr"))
    local r = frame(CMD_RD_CFR, 0, 2, ADS_M2)
    expect(r == "\xFF\xFF", "first frame after reset (mode 2): " .. hex(r))
    r = frame(CMD_RD_CFR, 0, 2, ADS_M2)
    expect(word(r) & 0xFFF == 0xFFF, "CFR read in mode 2: " .. hex(r))
end)

test("Restore: default mode, inputs, DAC outputs 0", function()
    frame(CMD_DEFAULT)
    control("ads init")
    dac(0, 0)
    dac(1, 0)
    ctl:close()
end)

T.summary()
