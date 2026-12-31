--[[----------------------------------------------------------------------------
  ADS1100 test executed in dnx RTOS (lua program) with board boards/test.lua:
  converters on I2C:2 0x49 (VDD 3.3 V, input: output of DAC5571 0 at 0x4C)
  and 0x4B (VDD 5 V, input -1.25 V), general call address 0x00. Converters
  are used by I2C device files without sub-address (read: output register and
  configuration, write: configuration), inputs and state are set and checked
  by the test control device (I2C:0 0x30). Conversions take the time of the
  chip (8 SPS: 125 ms).
------------------------------------------------------------------------------]]

local T = require("testlib")
local test, expect = T.test, T.expect

local CTL = "/dev/i2c-ow-ctl"
local ADC = { [0] = "/dev/i2c-ads1100-0", [1] = "/dev/i2c-ads1100-1" }
local GCALL = "/dev/i2c-gcall"
local DAC0 = "/dev/i2c-dac0"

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
local function sample(n)
    local r = assert(read(ADC[n], 3))
    return string.unpack(">i2", r), r:byte(3)
end

local function configure(n, cfg)
    assert(write(ADC[n], string.char(cfg)))
end

local function conversions(n)
    return tonumber(query("ads1100 " .. n):match("(%d+)$"))
end

local function dac(code)
    assert(write(DAC0, string.char(code >> 4, (code << 4) & 0xF0)))
end

-- tests ------------------------------------------------------------------------------
test("Create devices (modprobe -c), converters in power-up state", function()
    T.modprobe("I2C", 0, 22, CTL, "address=0x30")
    ctl = open(CTL)
    T.modprobe("I2C", 2, 49, ADC[0], "address=0x49")
    T.modprobe("I2C", 2, 50, ADC[1], "address=0x4B")
    T.modprobe("I2C", 2, 51, GCALL, "address=0x00")
    T.modprobe("I2C", 2, 40, DAC0, "address=0x4C")
    dac(0)
    control("ads1100 init")
end)

test("Power-up: output 0, configuration 8Ch, FFh after three bytes", function()
    local r = assert(read(ADC[1], 4))
    expect(r == "\x00\x00\x8C\xFF", "read: " .. hex(r))
end)

test("Continuous conversions (8 SPS, 16 bits), negative input", function()
    T.msleep(200)
    local v, cfg = sample(1)
    expect(v == -8192 and cfg == 0x8C, string.format("-1.25 V: %d, configuration %02X", v, cfg))
    control("ads1100 1 in 2.0")
    T.msleep(200)
    v = sample(1)
    expect(v == 13107, "2.0 V: " .. v)
    local n = conversions(1)
    T.msleep(400)
    local d = conversions(1) - n
    expect(d >= 2 and d <= 4, "conversions in 400 ms: " .. d)
end)

test("Data rate and gain: resolution, clipping (sign extended)", function()
    configure(1, 0x03) -- 128 SPS, PGA 8
    T.msleep(30)
    local v, cfg = sample(1)
    expect(v == 2047 and cfg == 0x83, string.format("positive full scale %d, configuration %02X", v, cfg))
    control("ads1100 1 in 0.3")
    T.msleep(30)
    expect(sample(1) == 983, "128 SPS, PGA 8: " .. sample(1))
    control("ads1100 1 in -3")
    T.msleep(30)
    local r = assert(read(ADC[1], 2))
    expect(r == "\xF8\x00", "negative full scale: " .. hex(r))
    control("ads1100 1 in 0.4")
    configure(1, 0x05) -- 32 SPS, PGA 2
    T.msleep(80)
    expect(sample(1) == 1310, "32 SPS, PGA 2: " .. sample(1))
    configure(1, 0x0A) -- 16 SPS, PGA 4
    T.msleep(150)
    expect(sample(1) == 5242, "16 SPS, PGA 4: " .. sample(1))
end)

test("Write: only the first byte is acknowledged", function()
    local ok = write(ADC[1], "\x8C\x00")
    expect(not ok, "second byte acknowledged")
    local _, cfg = sample(1)
    expect(cfg == 0x8C, string.format("configuration %02X", cfg))
end)

test("Single conversion: ST/BSY, power-down after conversion", function()
    control("ads1100 1 in 1.0")
    T.msleep(200)
    configure(1, 0x1C) -- single conversion mode: the current conversion is finished
    T.msleep(200)
    local v, cfg = sample(1)
    expect(cfg == 0x1C and v == 6553, string.format("after switch: %d, configuration %02X", v, cfg))
    local n = conversions(1)
    control("ads1100 1 in 1.5")
    T.msleep(300)
    expect(conversions(1) == n and sample(1) == 6553, "conversion in power-down")
    configure(1, 0x9C)
    configure(1, 0x9C) -- ignored during conversion
    _, cfg = sample(1)
    expect(cfg == 0x9C, string.format("ST/BSY not set: %02X", cfg))
    T.msleep(200)
    v, cfg = sample(1)
    expect(cfg == 0x1C and v == 9830, string.format("result %d, configuration %02X", v, cfg))
    expect(conversions(1) == n + 1, "conversions " .. conversions(1) - n)
end)

test("Return to continuous mode: ST/BSY reads 1", function()
    configure(1, 0x0C)
    local n = conversions(1)
    local _, cfg = sample(1)
    expect(cfg == 0x8C, string.format("configuration %02X", cfg))
    T.msleep(300)
    expect(conversions(1) >= n + 2, "no conversions")
end)

test("Input from DAC5571 output, VDD is the reference", function()
    dac(0x40) -- 0.825 V
    T.msleep(200)
    local v = sample(0)
    expect(math.abs(v - 8192) <= 1, "0.825 V, VDD 3.3 V: " .. v)
    control("ads1100 0 vdd 2.5")
    T.msleep(200)
    v = sample(0)
    expect(math.abs(v - 10813) <= 1, "0.825 V, VDD 2.5 V: " .. v)
    control("ads1100 0 vdd 3.3")
end)

test("General call: reset (06h) of both converters, other bytes", function()
    configure(1, 0x1C)
    expect(assert(write(GCALL, "\x06")), "general call reset not acknowledged")
    for n = 0, 1 do
        local r = assert(read(ADC[n], 3))
        expect(r == "\x00\x00\x8C", "converter " .. n .. ": " .. hex(r))
    end
    expect(write(GCALL, "\x04"), "04h not acknowledged")
    expect(not write(GCALL, "\x05"), "05h acknowledged")
    expect(read(GCALL, 1) == nil, "general call read")
end)

test("Restore: power-up state, DAC 0", function()
    dac(0)
    control("ads1100 init")
    ctl:close()
end)

T.summary()
