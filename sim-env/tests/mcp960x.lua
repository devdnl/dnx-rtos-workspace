--[[----------------------------------------------------------------------------
  MCP960x test executed in dnx RTOS (lua program) with board boards/test.lua:
  MCP9600 on I2C:2 0x60 (type K, hot junction 100 C, cold junction 22.5 C,
  ALERT1 -> PE5, ALERT2 -> PE6) and MCP9601 on 0x67 (250 C, 25 C, open and
  short circuit detection). Registers are accessed by the I2C device files
  with 1-byte sub-address (register pointer), temperatures of junctions and
  faults are set by the test control device (I2C:0 0x30). Conversions of the
  model take the time of the chip (18 bits: 320 ms, cold junction 250 ms).
------------------------------------------------------------------------------]]

local T = require("testlib")
local test, expect = T.test, T.expect

local CTL = "/dev/i2c-ow-ctl"
local MCP = { [0] = "/dev/i2c-mcp0", [1] = "/dev/i2c-mcp1" }
local GPIOE = "/dev/gpioe"

-- registers
local TH, TD, TC, RAW, STATUS, SENSOR, DEVICE = 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06
local ALERT_CFG, HYST, LIMIT, ID = 0x08, 0x0C, 0x10, 0x20

local CONV = 400 -- ms, conversion of 18 bits (320 ms) with margin
local ALERT1, ALERT2 = 5, 6 -- pins of port E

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

local function rd(n, reg, len)
    local f = open(MCP[n])
    f:seek("set", reg)
    local data, err = f:read(len or 1)
    f:close()
    if not data then
        error(string.format("read of register 0x%02X: %s", reg, tostring(err)), 2)
    end
    return data
end

local function wr(n, reg, data)
    local f = open(MCP[n])
    f:seek("set", reg)
    local ok, err = f:write(data)
    f:close()
    if not ok then
        error(string.format("write of register 0x%02X: %s", reg, tostring(err)), 2)
    end
end

local function reg8(n, reg)
    return rd(n, reg):byte()
end

-- temperature register (0.0625 C, two's complement)
local function temp(n, reg)
    return string.unpack(">i2", rd(n, reg, 2)) / 16
end

local function pin(n)
    local f = assert(io.open(GPIOE, "rb"))
    f:setvbuf("no")
    local s = assert(f:read(4))
    f:close()
    return (string.unpack("<I4", s) >> n) & 1 == 1
end

-- waits for the next conversions of TH (count of the model)
local function conversions(n, count)
    local c0 = tonumber(query("mcp " .. n .. " conv"))
    for _ = 1, 50 do
        T.msleep(50)
        if tonumber(query("mcp " .. n .. " conv")) >= c0 + (count or 1) then
            return
        end
    end
    error("no conversion of converter " .. n, 2)
end

local function set_temp(n, hot, cold)
    control(string.format("mcp %d temp %s%s", n, hot, cold and (" " .. cold) or ""))
    conversions(n, 2)
end

local function near(v, exp, tol)
    return math.abs(v - exp) <= (tol or 0.0625)
end

-- tests ------------------------------------------------------------------------------
test("Create devices (modprobe -c), converters in power-on state", function()
    T.modprobe("I2C", 0, 22, CTL, "address=0x30")
    ctl = open(CTL)
    T.modprobe("I2C", 2, 45, MCP[0], "address=0x60,sub_addr_mode=1")
    T.modprobe("I2C", 2, 46, MCP[1], "address=0x67,sub_addr_mode=1")
    T.modprobe("GPIO", 4, 0, GPIOE)
    control("mcp init")
    conversions(0)
    conversions(1)
end)

test("Device ID and revision", function()
    local r = rd(0, ID, 2)
    expect(r == "\x40\x10", "MCP9600: " .. hex(r))
    r = rd(1, ID, 2)
    expect(r == "\x41\x10", "MCP9601: " .. hex(r))
end)

test("TH, TD, TC in one read (type K, 18 bits)", function()
    local r = rd(0, TH, 6)
    local th, td, tc = string.unpack(">i2>i2>i2", r)
    expect(th == 1600, "TH " .. th / 16)
    expect(td == 1254, "TD " .. td / 16)
    expect(tc == 360, "TC " .. tc / 16)
end)

test("Raw ADC data (24 bits, 2 uV)", function()
    local r = rd(0, RAW, 3)
    local raw = string.unpack(">i3", r)
    expect(raw == 1599, "raw " .. raw .. ": " .. hex(r))
end)

test("Default configuration registers, power-on alerts inactive (low active: high)", function()
    expect(reg8(0, SENSOR) == 0x00 and reg8(0, DEVICE) == 0x00, "configuration")
    expect(rd(0, LIMIT, 2) == "\0\0" and reg8(0, HYST) == 0, "alert limit and hysteresis")
    expect(pin(ALERT1) and pin(ALERT2), "alert outputs active")
end)

test("Change of temperatures followed by conversions", function()
    set_temp(0, 250, 25)
    expect(temp(0, TH) == 250 and temp(0, TC) == 25, "TH " .. temp(0, TH) .. ", TC " .. temp(0, TC))
    expect(temp(0, TD) == 225.3125, "TD " .. temp(0, TD))
    set_temp(0, -50.5, 25)
    expect(near(temp(0, TH), -50.5, 0.125), "negative TH " .. temp(0, TH))
end)

test("Thermocouple type J (sensor configuration)", function()
    wr(0, SENSOR, "\x10")
    expect(reg8(0, SENSOR) == 0x10, "sensor configuration")
    set_temp(0, 250, 25)
    expect(temp(0, TH) == 250, "TH " .. temp(0, TH))
    expect(temp(0, TD) == 227, "TD " .. temp(0, TD))
    wr(0, SENSOR, "\x00")
end)

test("Input range: type T above 400 C, TH not updated", function()
    set_temp(0, 300, 25)
    wr(0, SENSOR, "\x20") -- type T
    set_temp(0, 500, 25)
    expect(reg8(0, STATUS) & 0x10 ~= 0, string.format("input range not set: 0x%02X", reg8(0, STATUS)))
    wr(0, SENSOR, "\x00")
    set_temp(0, 100, 22.5)
    expect(reg8(0, STATUS) & 0x10 == 0, string.format("input range set: 0x%02X", reg8(0, STATUS)))
    expect(temp(0, TH) == 100, "TH " .. temp(0, TH))
end)

test("Input range: EMF of type S below the range (TD < 250 C), TH and TD not updated", function()
    wr(0, SENSOR, "\x40") -- type S
    set_temp(0, 300, 25)
    expect(reg8(0, STATUS) & 0x10 == 0 and near(temp(0, TH), 300, 1), "TH " .. temp(0, TH))
    set_temp(0, 260, 25) -- TH in the range, TD 242 C
    expect(reg8(0, STATUS) & 0x10 ~= 0, string.format("input range not set: 0x%02X", reg8(0, STATUS)))
    expect(near(temp(0, TH), 300, 1), "TH updated " .. temp(0, TH))
    wr(0, SENSOR, "\x00")
    set_temp(0, 100, 22.5)
end)

test("Status: TH update cleared by write of 0, set by conversion", function()
    expect(reg8(0, STATUS) & 0x40 ~= 0, "TH update not set")
    wr(0, DEVICE, "\x01") -- shutdown: no conversion between write and read
    wr(0, STATUS, "\x00")
    expect(reg8(0, STATUS) & 0x40 == 0, "TH update not cleared")
    wr(0, DEVICE, "\x00")
    conversions(0)
    expect(reg8(0, STATUS) & 0x40 ~= 0, "TH update not set after conversion")
end)

test("Digital filter (16 bits, coefficient 4): TH approaches the temperature", function()
    wr(0, DEVICE, "\x20") -- 16 bits (80 ms)
    wr(0, SENSOR, "\x04") -- type K, filter 4 (k = 1/17)
    conversions(0, 2)
    expect(near(temp(0, TH), 100, 0.25), "TH before change " .. temp(0, TH))
    control("mcp 0 temp 300")
    conversions(0, 2)
    local t1 = temp(0, TH)
    expect(t1 > 100.5 and t1 < 200, "TH after two conversions " .. t1)
    T.msleep(5000)
    local t2 = temp(0, TH)
    expect(t2 > t1 and t2 > 280 and t2 <= 300.5, "TH after 5 s " .. t2)
    wr(0, SENSOR, "\x00")
    wr(0, DEVICE, "\x00")
    set_temp(0, 100, 22.5)
end)

test("Shutdown and burst mode (2 samples, 12 bits), burst complete", function()
    wr(0, DEVICE, "\x01")
    local c0 = tonumber(query("mcp 0 conv"))
    T.msleep(CONV)
    expect(tonumber(query("mcp 0 conv")) == c0, "conversions in shutdown")
    wr(0, STATUS, "\x00")
    wr(0, DEVICE, "\x66") -- 12 bits, 2 samples, burst
    T.msleep(100)
    expect(tonumber(query("mcp 0 conv")) == c0 + 2, "burst conversions: " .. tonumber(query("mcp 0 conv")) - c0)
    expect(reg8(0, STATUS) & 0x80 ~= 0, string.format("burst complete not set: 0x%02X", reg8(0, STATUS)))
    T.msleep(50)
    expect(tonumber(query("mcp 0 conv")) == c0 + 2, "conversions after burst")
    wr(0, DEVICE, "\x00")
    conversions(0)
    wr(0, STATUS, "\x00")
end)

test("Device configuration, mode 11: resolution is changed, mode is not changed", function()
    wr(0, DEVICE, "\x63") -- 12 bits
    conversions(0, 2)
    expect(reg8(0, DEVICE) & 0xE0 == 0x60, string.format("configuration 0x%02X", reg8(0, DEVICE)))
    wr(0, DEVICE, "\x01")
    local c0 = tonumber(query("mcp 0 conv"))
    wr(0, DEVICE, "\x03")
    T.msleep(CONV)
    expect(tonumber(query("mcp 0 conv")) == c0, "conversions in shutdown after mode 11")
    wr(0, DEVICE, "\x00")
    conversions(0)
end)

test("Alert 1: comparator, rising, active high, hysteresis (PE5)", function()
    wr(0, LIMIT, string.pack(">i2", 150 * 16))
    wr(0, HYST, "\x05")
    wr(0, ALERT_CFG, "\x05") -- active high, enabled
    expect(rd(0, LIMIT, 2) == "\x09\x60", "limit " .. hex(rd(0, LIMIT, 2)))
    expect(reg8(0, ALERT_CFG) == 0x05, "configuration")
    expect(not pin(ALERT1), "alert active at 100 C")
    set_temp(0, 160)
    expect(pin(ALERT1) and reg8(0, STATUS) & 0x01 ~= 0, "alert inactive at 160 C")
    set_temp(0, 147)
    expect(pin(ALERT1), "alert inactive at 147 C (hysteresis)")
    set_temp(0, 140)
    expect(not pin(ALERT1) and reg8(0, STATUS) & 0x01 == 0, "alert active at 140 C")
    wr(0, ALERT_CFG, "\x00")
end)

test("Alert 2: interrupt mode, active low, interrupt clear (PE6)", function()
    wr(0, LIMIT + 1, string.pack(">i2", 200 * 16))
    wr(0, HYST + 1, "\x0A")
    wr(0, ALERT_CFG + 1, "\x03") -- interrupt, active low, enabled
    expect(pin(ALERT2), "alert active at 140 C")
    set_temp(0, 210)
    expect(not pin(ALERT2), "alert inactive at 210 C")
    wr(0, ALERT_CFG + 1, "\x83") -- interrupt clear
    expect(pin(ALERT2), "alert not cleared")
    conversions(0)
    expect(pin(ALERT2), "alert activated again above the limit")
    set_temp(0, 100)
    expect(not pin(ALERT2) and reg8(0, STATUS) & 0x02 ~= 0, "alert inactive below limit - hysteresis")
    wr(0, ALERT_CFG + 1, "\x83")
    conversions(0)
    expect(pin(ALERT2), "alert not cleared")
    wr(0, ALERT_CFG + 1, "\x00")
end)

test("MCP9601: open and short circuit detection", function()
    expect(near(temp(1, TH), 250), "TH " .. temp(1, TH))
    control("mcp 1 fault open")
    conversions(1)
    expect(reg8(1, STATUS) & 0x30 == 0x10, string.format("open circuit: status 0x%02X", reg8(1, STATUS)))
    control("mcp 1 fault short")
    conversions(1)
    expect(reg8(1, STATUS) & 0x30 == 0x20, string.format("short circuit: status 0x%02X", reg8(1, STATUS)))
    control("mcp 1 fault none")
    conversions(1)
    expect(reg8(1, STATUS) & 0x30 == 0, string.format("no fault: status 0x%02X", reg8(1, STATUS)))
    local r = query("mcp 0 fault open")
    expect(r:find("^error"), "fault of MCP9600 accepted: " .. r)
end)

test("Restore: converters in power-on state", function()
    control("mcp init")
    conversions(0)
    expect(temp(0, TH) == 100, "TH " .. temp(0, TH))
    expect(pin(ALERT1) and pin(ALERT2), "alert outputs")
    ctl:close()
end)

T.summary()
