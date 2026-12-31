--[[----------------------------------------------------------------------------
  DAC5571 test executed in dnx RTOS (lua program) with board boards/test.lua:
  two converters on I2C:2 (0x4C: VDD 3.3 V, 0x4D: VDD 5 V) and their broadcast
  address 0x48. Converters are written by I2C device files without
  sub-address (pairs of bytes: 0 0 PD1 PD0 D7..D4, D3..D0 x x x x), the output
  voltage and mode are checked by the test control device (I2C:0 0x30).
------------------------------------------------------------------------------]]

local T = require("testlib")
local test, expect = T.test, T.expect

local CTL = "/dev/i2c-ow-ctl"
local DAC = { [0] = "/dev/i2c-dac0", [1] = "/dev/i2c-dac1" }
local BCAST = "/dev/i2c-dacb"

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

local function hex(s)
    return (tostring(s):gsub(".", function(c)
        return string.format("%02X ", c:byte())
    end))
end

-- pair of bytes of code and power-down mode
local function pair(code, pd)
    return string.char(((pd or 0) << 4) | (code >> 4), (code << 4) & 0xF0)
end

local function expect_dac(n, state, msg)
    local r = query("dac " .. n)
    expect(r == state, string.format("%s: DAC %d: '%s', expected '%s'", msg, n, r, state))
end

local function updates(n)
    return tonumber(query("dac " .. n .. " updates"))
end

-- tests ------------------------------------------------------------------------------
test("Create devices (modprobe -c)", function()
    T.modprobe("I2C", 0, 22, CTL, "address=0x30")
    ctl = open(CTL)
    T.modprobe("I2C", 2, 40, DAC[0], "address=0x4C")
    T.modprobe("I2C", 2, 41, DAC[1], "address=0x4D")
    T.modprobe("I2C", 2, 42, BCAST, "address=0x48")
    assert(write(BCAST, pair(0)))
    expect_dac(0, "0 normal 0.0000", "initial state")
    expect_dac(1, "0 normal 0.0000", "initial state")
end)

test("Write of code: output voltage VDD * D / 256", function()
    assert(write(DAC[0], pair(0x80)))
    expect_dac(0, "128 normal 1.6500", "code 0x80")
    assert(write(DAC[1], pair(0xFF)))
    expect_dac(1, "255 normal 4.9805", "code 0xFF")
    expect_dac(0, "128 normal 1.6500", "other converter changed")
end)

test("Read back: PD bits and data, repeated", function()
    local r = assert(read(DAC[0], 2))
    expect(r == "\x08\x00", "DAC 0: " .. hex(r))
    r = assert(read(DAC[1], 4))
    expect(r == "\x0F\xF0\x0F\xF0", "DAC 1: " .. hex(r))
end)

test("Fast update: more pairs in one transfer", function()
    local n = updates(0)
    assert(write(DAC[0], pair(0x10) .. pair(0x20) .. pair(0x33)))
    expect_dac(0, "51 normal 0.6574", "last pair")
    expect(updates(0) == n + 3, "updates: " .. updates(0) - n)
end)

test("Byte without its pair is ignored", function()
    local n = updates(0)
    assert(write(DAC[0], "\x0A"))
    assert(write(DAC[0], pair(0x40) .. "\x05"))
    expect_dac(0, "64 normal 0.8250", "single byte")
    expect(updates(0) == n + 1, "updates: " .. updates(0) - n)
end)

test("Power-down modes: 1 kOhm, 100 kOhm, high impedance; DAC register kept", function()
    assert(write(DAC[1], pair(0x80, 1)))
    expect_dac(1, "128 1k 0.0000", "PD 01")
    assert(write(DAC[1], pair(0x80, 2)))
    expect_dac(1, "128 100k 0.0000", "PD 10")
    assert(write(DAC[1], pair(0x80, 3)))
    expect_dac(1, "128 hiz hiz", "PD 11")
    local r = assert(read(DAC[1], 2))
    expect(r == "\x38\x00", "read back in power-down: " .. hex(r))
    assert(write(DAC[1], pair(0x80, 0)))
    expect_dac(1, "128 normal 2.5000", "normal operation")
end)

test("Broadcast address 0x48: both converters, read not acknowledged", function()
    assert(write(BCAST, pair(0x40)))
    expect_dac(0, "64 normal 0.8250", "broadcast")
    expect_dac(1, "64 normal 1.2500", "broadcast")
    assert(write(BCAST, pair(0x40, 3)))
    expect_dac(0, "64 hiz hiz", "broadcast power-down")
    expect_dac(1, "64 hiz hiz", "broadcast power-down")
    local data, err = read(BCAST, 2)
    expect(data == nil, "data read from broadcast address: " .. hex(data))
    expect(tostring(err):find("No such device or address"), "unexpected error: " .. tostring(err))
end)

test("Restore: code 0, normal operation", function()
    assert(write(BCAST, pair(0)))
    expect_dac(0, "0 normal 0.0000", "DAC 0")
    expect_dac(1, "0 normal 0.0000", "DAC 1")
    ctl:close()
end)

T.summary()
