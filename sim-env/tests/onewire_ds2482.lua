--[[----------------------------------------------------------------------------
  ONEWIRE driver test with DS2482 masters executed in dnx RTOS (lua program)
  with board boards/test.lua: DS2482-800 at I2C:0 0x1C (channel 0: DS18B20
  sensor 1, channel 3: sensors 2 and 3, 3: parasite power), DS2482-100 at
  0x19 (DS18B20 sensor 9 of board). Channels of DS2482-800 are devices of the
  same major number sharing the chip. Bus is used by luadnx module
  dnx.onewire (ioctl), by read/write of the device file and by program
  owscan. Sensors are controlled by the test control device (I2C:0 0x30).
------------------------------------------------------------------------------]]

local T = require("testlib")
local ow = require("dnx.onewire")
local test, expect = T.test, T.expect

local I2C = "/dev/i2c-ow8"
local CH0 = "/dev/ow5-0"
local CH1 = "/dev/ow5-1"
local CH3 = "/dev/ow5-3"
local DS100 = "/dev/ow4"
local CFG = "type=ds2482-800,path=" .. I2C

local ctl

local function open(path)
    local f = assert(io.open(path, "r+b"))
    f:setvbuf("no")
    return f
end

local function control(cmd)
    ctl:seek("set", 0)
    assert(ctl:write(cmd))
    ctl:seek("set", 0)
    local r = assert(ctl:read(128)):match("^[^%z]*")
    expect(r == "ok", "control '" .. cmd .. "': " .. r)
end

local function crc8(s)
    local crc = 0
    for i = 1, #s do
        crc = crc ~ s:byte(i)
        for _ = 1, 8 do
            crc = (crc & 1 == 1) and ((crc >> 1) ~ 0x8C) or (crc >> 1)
        end
    end
    return crc
end

-- ROM code (hex, bus order) of DS18B20 with serial number
local function rom_of(serial)
    local b = string.char(0x28) .. string.pack("<I6", serial)
    b = b .. string.char(crc8(b))
    return (b:gsub(".", function(c)
        return string.format("%02X", c:byte())
    end))
end

local ROMS = { rom_of(0x0000000C0001), rom_of(0x8000000C0002), rom_of(0x0000000C0003) }
local ROM9 = rom_of(0x00000000BEEF)

local function sorted(t)
    local c = { table.unpack(t) }
    table.sort(c)
    return table.concat(c, ",")
end

local function check(...)
    local r, msg = ...
    if r == nil then
        error(msg, 2)
    end
    return ...
end

local function modprobe(major, minor, path, config)
    return T.run(string.format("modprobe -i ONEWIRE %d %d %s -c %s", major, minor, path, config))
end

-- temperature of sensor (scratchpad read by MATCH ROM), TH, TL
local function temperature(dev, rom)
    local sp = check(ow.transfer(dev, rom, "\xBE", 9))
    expect(crc8(sp:sub(1, 8)) == sp:byte(9), "scratchpad CRC error")
    local raw = string.unpack("<i2", sp)
    return raw / 16, string.unpack("i1", sp, 3), string.unpack("i1", sp, 4)
end

-- conversion takes 750 ms (model: host time), margin for delays of threads of the simulator
local SPU_MS = 800

local function convert(dev, spu_ms)
    check(ow.transfer(dev, nil, "\x44", 0, spu_ms))
    if spu_ms == 0 then
        T.msleep(800)
    end
end

-- tests ------------------------------------------------------------------------------
test("Create devices: DS2482-800 channels 0, 1, 3", function()
    T.modprobe("I2C", 0, 22, "/dev/i2c-ow-ctl", "address=0x30")
    ctl = open("/dev/i2c-ow-ctl")
    T.modprobe("I2C", 0, 30, I2C, "address=0x1C")
    for _, d in ipairs({ { 0, CH0 }, { 1, CH1 }, { 3, CH3 } }) do
        local ok, out = modprobe(5, d[1], d[2], CFG)
        expect(ok, "channel " .. d[1] .. ": " .. out)
    end
end)

test("Invalid configuration is refused", function()
    T.modprobe("I2C", 0, 32, "/dev/i2c-owx", "address=0x1A")
    expect(
        not modprobe(5, 4, "/dev/ow5-4", "type=ds2482-800,path=/dev/i2c-owx"),
        "other chip with the same major number accepted"
    )
    expect(not modprobe(6, 0, "/dev/ow6", "type=ds2482,path=/dev/i2c-owx"), "not existing chip accepted")
    expect(not modprobe(6, 0, "/dev/ow6", "type=ds2482,path=" .. I2C), "I2C device file of other chip accepted")
    expect(not modprobe(6, 0, "/dev/ow6", "type=ds2482-800,path=/dev/i2c-owx,channel=8"), "channel 8 accepted")
    expect(not modprobe(6, 0, "/dev/ow6", "type=ds2433,path=" .. I2C), "unknown type accepted")
    for _, d in ipairs({ "/dev/ow5-4", "/dev/ow6", "/dev/i2c-owx" }) do
        T.run("modprobe -R " .. d)
        os.remove(d)
    end
end)

test("Reset: presence on channels 0 and 3, none on channel 1", function()
    expect(check(ow.reset(CH0)) == true, "channel 0: no presence")
    expect(check(ow.reset(CH3)) == true, "channel 3: no presence")
    expect(check(ow.reset(CH1)) == false, "channel 1: presence")
end)

test("SEARCH ROM of each channel (1-Wire triplet)", function()
    local r0 = check(ow.search(CH0))
    local r3 = check(ow.search(CH3))
    local r1 = check(ow.search(CH1))
    expect(sorted(r0) == ROMS[1], "channel 0: " .. sorted(r0))
    expect(sorted(r3) == sorted({ ROMS[2], ROMS[3] }), "channel 3: " .. sorted(r3))
    expect(#r1 == 0, "channel 1: " .. sorted(r1))
end)

test("Conversion with strong pull-up (SPU), scratchpad on both channels", function()
    convert(CH0, SPU_MS)
    convert(CH3, SPU_MS)
    local EXP = { 18.5, 26, 5.5 }
    for i, rom in ipairs(ROMS) do
        local t = temperature(i == 1 and CH0 or CH3, rom)
        expect(t == EXP[i], "sensor " .. i .. ": " .. t)
    end
end)

test("Parasite sensor without strong pull-up: conversion fails", function()
    control("ow8 temp 2 30.5")
    control("ow8 temp 3 10")
    convert(CH3, 0)
    expect(temperature(CH3, ROMS[2]) == 30.5, "sensor 2 not converted")
    expect(temperature(CH3, ROMS[3]) == 5.5, "parasite sensor converted without strong pull-up")
    convert(CH3, SPU_MS)
    expect(temperature(CH3, ROMS[3]) == 10, "parasite sensor not converted")
end)

test("Channels used alternately (channel select)", function()
    control("ow8 temp 1 -12.25")
    convert(CH0, SPU_MS)
    for _ = 1, 3 do
        expect(temperature(CH0, ROMS[1]) == -12.25, "channel 0")
        expect(temperature(CH3, ROMS[2]) == 30.5, "channel 3")
        expect(#check(ow.search(CH1)) == 0, "channel 1")
    end
end)

test("ALARM SEARCH (TH, TL written by SKIP ROM)", function()
    check(ow.transfer(CH3, nil, "\x4E\x32\xF6\x7F")) -- TH 50, TL -10, 12 bits
    local _, th, tl = temperature(CH3, ROMS[2])
    expect(th == 50 and tl == -10, "TH/TL not written: " .. th .. " " .. tl)
    control("ow8 temp 3 70")
    convert(CH3, SPU_MS)
    local roms = check(ow.search(CH3, true))
    expect(sorted(roms) == ROMS[3], "alarm: " .. sorted(roms))
end)

test("Device file: read and write of bytes (MATCH ROM, READ SCRATCHPAD)", function()
    expect(check(ow.reset(CH0)), "no presence")
    local f = open(CH0)
    local rom = ROMS[1]:gsub("%x%x", function(h)
        return string.char(tonumber(h, 16))
    end)
    assert(f:write("\x55" .. rom .. "\xBE"))
    local sp = assert(f:read(9))
    f:close()
    expect(crc8(sp:sub(1, 8)) == sp:byte(9), "scratchpad CRC error")
    expect(string.unpack("<i2", sp) / 16 == -12.25, "temperature")
end)

test("Hot-plug: detached sensor is not found", function()
    control("ow8 detach 2")
    local roms = check(ow.search(CH3))
    control("ow8 attach 2")
    expect(sorted(roms) == ROMS[3], "found: " .. sorted(roms))
    expect(#check(ow.search(CH3)) == 2, "attached sensor not found")
end)

test("Line of channel 3 shorted: error, other channel works", function()
    control("ow8 short 3 1")
    local r = ow.reset(CH3)
    local roms = ow.search(CH3)
    local r0 = ow.reset(CH0)
    control("ow8 short 3 0")
    expect(r == nil and roms == nil, "error not reported")
    expect(r0 == true, "channel 0 affected")
    expect(check(ow.reset(CH3)) == true, "no presence after short")
end)

test("owscan: devices and temperatures of channel 3", function()
    control("ow8 temp 2 21.5")
    control("ow8 temp 3 -3.0625")
    local ok, out = T.run("owscan -t -s 750 " .. CH3)
    expect(ok, "owscan: " .. out)
    expect(out:find("21.5000 C", 1, true) and out:find("-3.0625 C", 1, true), "temperatures: " .. out)
    local n = select(2, out:gsub("DS18B20", ""))
    expect(n == 2, "devices: " .. out)
end)

test("DS2482-100: search and temperature (sensor 9 of board)", function()
    T.modprobe("I2C", 0, 31, "/dev/i2c-owb", "address=0x19")
    local ok, out = modprobe(4, 0, DS100, "type=ds2482,path=/dev/i2c-owb")
    expect(ok, out)
    local roms = check(ow.search(DS100))
    expect(sorted(roms) == ROM9, "found: " .. sorted(roms))
    convert(DS100, 0)
    expect(temperature(DS100, ROM9) == 22.25, "temperature")
end)

test("Release: chip closed with the last channel, created again", function()
    for _, d in ipairs({ CH0, CH1, CH3, DS100 }) do
        local ok, out = T.run("modprobe -R " .. d)
        expect(ok, d .. ": " .. out)
        os.remove(d) -- release does not remove device file
    end
    local ok, out = modprobe(5, 3, CH3, CFG)
    expect(ok, out)
    expect(#check(ow.search(CH3)) == 2, "search after new initialization")
    for _, d in ipairs({ CH3, I2C, "/dev/i2c-owb" }) do
        T.run("modprobe -R " .. d)
        os.remove(d)
    end
    ctl:close()
end)

T.summary()
