--[[----------------------------------------------------------------------------
  ADS1110 test executed in dnx RTOS (lua program) with board boards/test.lua:
  converter on I2C:2 0x4A (internal reference 2.048 V, input: output of
  DAC5571 1 at 0x4D), general call address 0x00 shared with the ADS1100
  converters (0x49, 0x4B). The converter is used by an I2C device file
  without sub-address (read: output register and configuration, write:
  configuration), the input and state are set and checked by the test control
  device (I2C:0 0x30). Conversions take the time of the chip (15 SPS: 67 ms).
------------------------------------------------------------------------------]]

local T = require("testlib")
local test, expect = T.test, T.expect

local CTL = "/dev/i2c-ow-ctl"
local ADC = "/dev/i2c-ads1110"
local ADS1100 = "/dev/i2c-ads1100-1"
local GCALL = "/dev/i2c-gcall"
local DAC1 = "/dev/i2c-dac1"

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

local function write(path, data)
    local f = open(path)
    local ok, err = f:write(data)
    f:close()
    return ok ~= nil, err
end

local function read(path, n)
    local f = open(path)
    local data, err = f:read(n)
    f:close()
    return data, err
end

-- output register (signed) and configuration register
local function sample()
    local r = assert(read(ADC, 3))
    return string.unpack(">i2", r), r:byte(3)
end

local function configure(cfg)
    assert(write(ADC, string.char(cfg)))
end

local function conversions()
    return tonumber(query("ads1110"):match("(%d+)$"))
end

local function dac(code)
    assert(write(DAC1, string.char(code >> 4, (code << 4) & 0xF0)))
end

-- tests ------------------------------------------------------------------------------
test("Create devices (modprobe -c), power-up: output 0, configuration 8Ch, FFh after three bytes", function()
    T.modprobe("I2C", 0, 22, CTL, "address=0x30")
    ctl = open(CTL)
    T.modprobe("I2C", 2, 52, ADC, "address=0x4A")
    T.modprobe("I2C", 2, 50, ADS1100, "address=0x4B")
    T.modprobe("I2C", 2, 51, GCALL, "address=0x00")
    T.modprobe("I2C", 2, 41, DAC1, "address=0x4D")
    dac(0)
    control("ads1110 init")
    local r = assert(read(ADC, 4))
    expect(r == "\x00\x00\x8C\xFF", "read: " .. hex(r))
end)

test("Continuous conversions (15 SPS, 16 bits), ST/DRDY: new data, data read before", function()
    control("ads1110 in -1.0")
    T.msleep(150)
    local v, cfg = sample()
    expect(v == -16000 and cfg == 0x0C, string.format("-1.0 V: %d, configuration %02X (new data)", v, cfg))
    v, cfg = sample()
    expect(v == -16000 and cfg == 0x8C, string.format("again: %d, configuration %02X (read before)", v, cfg))
    T.msleep(100)
    _, cfg = sample()
    expect(cfg == 0x0C, string.format("next conversion: configuration %02X", cfg))
    control("ads1110 in 1.5")
    T.msleep(150)
    local r = assert(read(ADC, 2)) -- output register only: ST/DRDY is kept
    expect(r == "\x5D\xC0", "1.5 V, output only: " .. hex(r))
    v, cfg = sample()
    expect(v == 24000 and cfg == 0x0C, string.format("after output read: %d, configuration %02X", v, cfg))
    local n = conversions()
    T.msleep(400)
    local d = conversions() - n
    expect(d >= 5 and d <= 8, "conversions in 400 ms: " .. d)
end)

test("Data rate and gain: resolution, clipping (sign extended)", function()
    control("ads1110 in 0.2")
    configure(0x03) -- 240 SPS, PGA 8
    T.msleep(20)
    local v, cfg = sample()
    expect(v == 1600 and cfg == 0x03, string.format("240 SPS, PGA 8: %d, configuration %02X", v, cfg))
    local n = conversions()
    T.msleep(500)
    local d = conversions() - n
    expect(d >= 100 and d <= 150, "conversions in 500 ms: " .. d)
    control("ads1110 in 1")
    T.msleep(20)
    expect(sample() == 2047, "positive full scale: " .. sample())
    control("ads1110 in -1")
    T.msleep(20)
    local r = assert(read(ADC, 2))
    expect(r == "\xF8\x00", "negative full scale: " .. hex(r))
    control("ads1110 in 0.5")
    configure(0x05) -- 60 SPS, PGA 2
    T.msleep(50)
    expect(sample() == 4000, "60 SPS, PGA 2: " .. sample())
    control("ads1110 in 0.25")
    configure(0x0A) -- 30 SPS, PGA 4
    T.msleep(80)
    expect(sample() == 8000, "30 SPS, PGA 4: " .. sample())
end)

test("Write: only the first byte is acknowledged", function()
    local ok = write(ADC, "\x0C\x00")
    expect(not ok, "second byte acknowledged")
    local _, cfg = sample()
    expect(cfg & 0x7F == 0x0C, string.format("configuration %02X", cfg))
end)

test("Single conversion: ST/DRDY, power-down after conversion", function()
    control("ads1110 in 1.0")
    T.msleep(150)
    configure(0x1C) -- single conversion mode: the current conversion is finished
    T.msleep(150)
    local v, cfg = sample()
    expect(cfg == 0x1C and v == 16000, string.format("after switch: %d, configuration %02X", v, cfg))
    _, cfg = sample()
    expect(cfg == 0x9C, string.format("data read before: configuration %02X", cfg))
    local n = conversions()
    control("ads1110 in 1.5")
    T.msleep(200)
    expect(conversions() == n and sample() == 16000, "conversion in power-down")
    configure(0x9C)
    configure(0x9C) -- ignored during conversion
    _, cfg = sample()
    expect(cfg == 0x9C, string.format("ST/DRDY not set during conversion: %02X", cfg))
    T.msleep(150)
    v, cfg = sample()
    expect(cfg == 0x1C and v == 24000, string.format("result %d, configuration %02X", v, cfg))
    expect(conversions() == n + 1, "conversions " .. conversions() - n)
end)

test("Return to continuous mode: ST/DRDY 0 after the first conversion", function()
    configure(0x0C)
    local n = conversions()
    local _, cfg = sample()
    expect(cfg == 0x8C, string.format("before conversion: configuration %02X", cfg))
    T.msleep(300)
    _, cfg = sample()
    expect(cfg == 0x0C and conversions() >= n + 3, string.format("configuration %02X, no conversions", cfg))
end)

test("Input from DAC5571 1 output (VDD 5 V), internal 2.048 V reference", function()
    control("ads1110 init")
    dac(0x40) -- 1.25 V
    T.msleep(150)
    local v = sample()
    expect(v == 20000, "1.25 V: " .. v)
    dac(0x80) -- 2.5 V: over full scale
    T.msleep(150)
    v = sample()
    expect(v == 32767, "2.5 V: " .. v)
end)

test("General call: reset (06h) of ADS1110 and ADS1100 converters, other bytes", function()
    configure(0x1C)
    assert(write(ADS1100, "\x1C"))
    expect(assert(write(GCALL, "\x06")), "general call reset not acknowledged")
    local r = assert(read(ADC, 3))
    expect(r == "\x00\x00\x8C", "ADS1110: " .. hex(r))
    r = assert(read(ADS1100, 3))
    expect(r == "\x00\x00\x8C", "ADS1100: " .. hex(r))
    expect(write(GCALL, "\x04"), "04h not acknowledged")
    expect(not write(GCALL, "\x05"), "05h acknowledged")
    expect(read(GCALL, 1) == nil, "general call read")
end)

test("General call: detached ADS1100 is not reset", function()
    configure(0x1C)
    assert(write(ADS1100, "\x1C"))
    control("ads1100 1 detach")
    local ok = write(GCALL, "\x06")
    control("ads1100 1 attach")
    expect(ok, "general call reset not acknowledged by ADS1110")
    local r = assert(read(ADC, 3))
    expect(r == "\x00\x00\x8C", "ADS1110: " .. hex(r))
    r = assert(read(ADS1100, 3))
    expect(r:byte(3) & 0x7F == 0x1C, "ADS1100: " .. hex(r))
end)

test("Restore: power-up state, DAC 0", function()
    dac(0)
    control("ads1110 init")
    control("ads1100 init")
    ctl:close()
end)

T.summary()
