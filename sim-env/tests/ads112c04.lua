--[[----------------------------------------------------------------------------
  ADS112C04 test executed in dnx RTOS (lua program) with board boards/test.lua:
  converter on I2C:0 0x40 (AVDD 3.3 V, AIN1 0.25 V, AIN3 1.0 V). The converter
  is driven by I2C device files (write: command byte or WREG command + data,
  read: register after RREG or conversion data after RDATA), inputs and state
  are set and checked by the test control device (I2C:0 0x30). Conversion
  times are those of Table 12 of the datasheet (1000 SPS: 1.04 ms, 20 SPS:
  50.01 ms).
------------------------------------------------------------------------------]]

local T = require("testlib")
local test, expect = T.test, T.expect

local CTL = "/dev/i2c-ow-ctl"
local DEV = "/dev/i2c-ads112c04"
local GCALL = "/dev/i2c-gcall-ads"

local ctl

local function open(path, mode)
    local f = assert(io.open(path, mode or "r+b"))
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

local function state(cmd)
    return query("ads112c04 " .. cmd)
end

local function write(path, data)
    local f = open(path)
    local ok, err = f:write(data)
    f:close()
    return ok ~= nil, err
end

local function read(path, n)
    local f = open(path, "rb")
    local data, err = f:read(n)
    f:close()
    return data, err
end

local function cmd(byte)
    assert(write(DEV, string.char(byte)))
end

local function hex(s)
    return (tostring(s):gsub(".", function(c)
        return string.format("%02X ", c:byte())
    end))
end

-- WREG of one register / of registers 0..3 in one frame
local function wreg(n, v)
    assert(write(DEV, string.char(0x40 | (n << 2), v)))
end

local function wreg_all(v0, v1, v2, v3)
    local t = {}
    for n, v in ipairs({ v0, v1, v2, v3 }) do
        t[#t + 1] = string.char(0x40 | ((n - 1) << 2), v)
    end
    assert(write(DEV, table.concat(t)))
end

local function rreg(n)
    assert(write(DEV, string.char(0x20 | (n << 2))))
    return assert(read(DEV, 1)):byte(1)
end

-- conversion data (signed 16-bit) after RDATA; counter byte when DCNT is set
local function rdata(n)
    assert(write(DEV, string.char(0x10)))
    local data = assert(read(DEV, n or 2))
    if n == 3 then
        return data:byte(1), string.unpack(">i2", data, 2)
    end
    return string.unpack(">i2", data)
end

-- inputs and registers of most tests (CR0 AIN1/AVSS gain 1 PGA bypass,
-- CR1 1000 SPS normal single-shot internal reference)
local function setup_fixed()
    control("ads112c04 init")
    control("ads112c04 in 1 0.5")
    wreg_all(0x91, 0xC0, 0x00, 0x00)
end

-- one single-shot conversion at 1000 SPS (1.04 ms)
local function convert()
    cmd(0x08)
    T.msleep(5)
    expect(state("drdy") == "1", "conversion not ready after 5 ms")
    return rdata(2)
end

-- tests ------------------------------------------------------------------------------
test("Create devices (modprobe -c), power-up state", function()
    T.modprobe("I2C", 0, 22, CTL, "address=0x30")
    ctl = open(CTL)
    T.modprobe("I2C", 0, 42, DEV, "address=0x40")
    T.modprobe("I2C", 0, 43, GCALL, "address=0x00")
    control("ads112c04 init")
    for n = 0, 3 do
        expect(rreg(n) == 0, string.format("CR%d after power-up: %02X", n, rreg(n)))
    end
    expect(state("pd") == "1" and state("conv") == "0" and state("output") == "0", "power-up state")
end)

test("WREG: one register, all registers in one frame, reserved bits", function()
    wreg_all(0x91, 0xC0, 0x40, 0xFF)
    expect(rreg(0) == 0x91, string.format("CR0: %02X", rreg(0)))
    expect(rreg(1) == 0xC0, string.format("CR1: %02X", rreg(1)))
    expect(rreg(2) == 0x40, string.format("CR2: %02X", rreg(2)))
    expect(rreg(3) == 0xFC, string.format("CR3 low bits: %02X", rreg(3)))
    wreg(2, 0xFF) -- DRDY bit 7 read-only
    expect(rreg(2) == 0x7F, string.format("CR2 with bit 7 written: %02X", rreg(2)))
    wreg(3, 0)
    expect(rreg(3) == 0, "CR3 cleared")
    wreg(2, 0)
    expect(rreg(2) == 0, "CR2 cleared")
    cmd(0x06) -- RESET
    for n = 0, 3 do
        expect(rreg(n) == 0, string.format("CR%d after RESET: %02X", n, rreg(n)))
    end
    expect(state("pd") == "1", "power-down after RESET")
end)

test("Single-shot: DRDY, RDATA, output code (internal 2.048 V, gain 1)", function()
    setup_fixed()
    expect(rreg(2) == 0, "DRDY before START")
    cmd(0x08)
    T.msleep(5)
    expect(state("drdy") == "1", "DRDY after conversion")
    expect(rreg(2) == 0x80, string.format("CR2 with DRDY: %02X", rreg(2)))
    local code = rdata(2)
    expect(code == 8000, "0.5 V: code " .. code)
    expect(state("drdy") == "0" and rreg(2) == 0, "DRDY cleared by RDATA")
    expect(state("output") == "8000" and state("conv") == "1", "model state")
end)

test("Conversion time of the data rate: 20 SPS (50 ms) is not ready after 10 ms", function()
    setup_fixed()
    wreg(1, 0x00) -- 20 SPS, normal, single-shot, internal reference
    cmd(0x08)
    T.msleep(10)
    expect(state("drdy") == "0", "20 SPS ready after 10 ms")
    T.msleep(60)
    expect(state("drdy") == "1", "20 SPS not ready after 70 ms")
    expect(rdata(2) == 8000, "20 SPS result")
end)

test("Differential input, gain, full-scale clipping", function()
    setup_fixed()
    -- MUX 3: AINP AIN1 (0.25 V), AINN AIN0 (1.0 V) -> -0.75 V
    control("ads112c04 in 1 0.25")
    control("ads112c04 in 0 1.0")
    wreg(0, 0x30) -- MUX 3, gain 1, PGA enabled
    expect(convert() == -12000, "differential -0.75 V")
    control("ads112c04 in 0 0.0")
    control("ads112c04 in 1 2.1")
    expect(convert() == 32767, "positive full-scale clip")
    control("ads112c04 in 1 -2.1")
    expect(convert() == -32768, "negative full-scale clip")
    -- gain 2: 0.5 V * 2 * 32768 / 2.048 = 16000
    control("ads112c04 in 0 0.0")
    control("ads112c04 in 1 0.5")
    wreg(0, 0x32) -- MUX 3, gain 2
    expect(convert() == 16000, "gain 2")
end)

test("Reference and multiplexer: AVDD reference, single-ended AIN3, monitor, shorted", function()
    setup_fixed()
    control("ads112c04 in 3 1.0")
    wreg(0, 0xB1) -- AIN3 (MUX 11), gain 1, PGA bypass
    wreg(1, 0xC4) -- 1000 SPS, single-shot, VREF = AVDD
    expect(convert() == 9930, "AIN3 1.0 V on 3.3 V reference") -- round(1.0*32768/3.3)
    wreg(1, 0xC0) -- internal 2.048 V reference
    expect(convert() == 16000, "AIN3 1.0 V on 2.048 V reference")
    wreg(0, 0xD1) -- MUX 13: (AVDD-AVSS)/4 monitor
    expect(convert() == 13200, "AVDD monitor") -- round(3.3/4*32768/2.048)
    wreg(0, 0xE1) -- MUX 14: inputs shorted to mid-supply
    expect(convert() == 0, "shorted inputs")
end)

test("Temperature sensor mode: 14-bit left-justified result", function()
    setup_fixed()
    wreg(0, 0x00) -- CR0 has no effect with TS = 1
    wreg(1, 0xC1) -- TS = 1
    control("ads112c04 temp 25")
    expect(convert() == 3200, "25 C") -- 800 * 4
    control("ads112c04 temp 75")
    expect(convert() == 9600, "75 C") -- 2400 * 4
    control("ads112c04 temp -25")
    expect(convert() == -3200, "-25 C") -- -800 * 4
end)

test("Continuous mode, conversion counter, POWERDOWN", function()
    setup_fixed()
    wreg(1, 0xC8) -- continuous
    wreg(2, 0x40) -- DCNT
    cmd(0x08)
    T.msleep(10)
    local n = tonumber(state("conv"))
    expect(n >= 5, "conversions in 10 ms: " .. n)
    expect(state("pd") == "0", "power-down while converting")
    local cnt, code = rdata(3)
    expect(code == 8000, "counter read: code " .. code)
    expect(cnt >= 1, "conversion counter: " .. cnt)
    cmd(0x02) -- POWERDOWN: the running conversion finishes first
    T.msleep(5)
    expect(state("pd") == "1", "power-down after the conversion")
    local stopped = tonumber(state("conv"))
    T.msleep(10)
    expect(tonumber(state("conv")) == stopped, "conversions after power-down")
    cmd(0x08) -- START/SYNC wakes the device
    expect(state("pd") == "0", "wake-up by START/SYNC")
    T.msleep(5)
    expect(tonumber(state("conv")) > stopped, "conversions after wake-up")
end)

test("Conversion counter: starts at 0 when DCNT is set, first conversion 1", function()
    setup_fixed()
    for _ = 1, 3 do
        convert() -- DCNT 0
    end
    wreg(2, 0x40)
    expect(state("cnt") == "0", "counter after DCNT set: " .. state("cnt"))
    for n = 1, 2 do
        cmd(0x08)
        T.msleep(5)
        local cnt = rdata(3)
        expect(cnt == n, string.format("counter %d, expected %d", cnt, n))
    end
end)

test("WREG restarts an ongoing conversion", function()
    setup_fixed()
    wreg(1, 0x00) -- 20 SPS: 50 ms conversion
    cmd(0x08)
    T.msleep(30)
    wreg(0, 0x91) -- restart at ~30 ms
    T.msleep(25) -- 55 ms from START, 25 ms from restart
    expect(state("drdy") == "0", "conversion not restarted by WREG")
    T.msleep(30)
    expect(state("drdy") == "1", "restarted conversion did not finish")
    expect(rdata(2) == 8000, "result after restart")
end)

test("General call reset (06h at address 0x00)", function()
    setup_fixed()
    wreg(1, 0xC0)
    expect(write(GCALL, string.char(0x06)), "general call reset not acknowledged")
    for n = 0, 3 do
        expect(rreg(n) == 0, string.format("CR%d after general call reset: %02X", n, rreg(n)))
    end
    expect(state("pd") == "1" and state("conv") == "0", "state after general call reset")
end)

test("General call is not acknowledged without devices", function()
    setup_fixed()
    wreg(1, 0xC0)
    control("ads112c04 detach")
    local ok = write(GCALL, string.char(0x06))
    control("ads112c04 attach")
    expect(not ok, "general call acknowledged by detached device")
    expect(rreg(1) == 0xC0, string.format("detached device was reset, CR1: %02X", rreg(1)))
    expect(write(GCALL, string.char(0x06)), "general call not acknowledged by attached device")
    expect(rreg(1) == 0, string.format("CR1 after general call reset: %02X", rreg(1)))
end)

test("Initial state (test can be repeated)", function()
    control("ads112c04 init")
end)

T.summary()
