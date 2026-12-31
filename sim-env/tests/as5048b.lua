--[[----------------------------------------------------------------------------
  AS5048B test executed in dnx RTOS (lua program) with board boards/test.lua:
  magnetic rotary encoder on I2C:2 0x40 (magnet at 30 degrees, field 50 mT).
  Registers are accessed by the I2C device file with 1-byte sub-address
  (auto-increment), the magnet, OTP memory and power of the chip are
  controlled by the test control device (I2C:0 0x30).
------------------------------------------------------------------------------]]

local T = require("testlib")
local test, expect = T.test, T.expect

local CTL = "/dev/i2c-ow-ctl"
local ENC = "/dev/i2c-enc"
local ENC44 = "/dev/i2c-enc44" -- address after change of register 21 (bits 0x01)

-- registers
local PROG, ADDR, ZERO_HI, ZERO_LO = 0x03, 0x15, 0x16, 0x17
local AGC, DIAG, MAG_HI, ANGLE_HI = 0xFA, 0xFB, 0xFC, 0xFE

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

local function rd(reg, n, path)
    local f = open(path or ENC)
    f:seek("set", reg)
    local data, err = f:read(n or 1)
    f:close()
    return data, err
end

local function wr(reg, data, path)
    local f = open(path or ENC)
    f:seek("set", reg)
    local ok, err = f:write(data)
    f:close()
    if not ok then
        error("write of register " .. reg .. ": " .. tostring(err), 2)
    end
end

-- 14-bit value of registers hi (bits 13..6) and lo (bits 5..0)
local function value14(s, i)
    return (s:byte(i) << 6) | (s:byte(i + 1) & 0x3F)
end

local function angle(path)
    return value14(assert(rd(ANGLE_HI, 2, path)), 1)
end

local function code_of(deg)
    return math.floor(deg * 16384 / 360 + 0.5) % 16384
end

-- tests ------------------------------------------------------------------------------
test("Create devices (modprobe -c), new chip", function()
    T.modprobe("I2C", 0, 22, CTL, "address=0x30")
    ctl = open(CTL)
    T.modprobe("I2C", 2, 43, ENC, "address=0x40,sub_addr_mode=1")
    T.modprobe("I2C", 2, 44, ENC44, "address=0x44,sub_addr_mode=1")
    control("enc new")
    expect(query("enc addr") == "40", "address " .. query("enc addr"))
end)

test("AGC, diagnostics, magnitude and angle in one transfer", function()
    local r = assert(rd(AGC, 6))
    expect(r:byte(1) == 128, "AGC " .. r:byte(1))
    expect(r:byte(2) == 0x01, string.format("diagnostics 0x%02X (OCF expected)", r:byte(2)))
    expect(value14(r, 3) == 3800, "magnitude " .. value14(r, 3))
    expect(value14(r, 5) == code_of(30), "angle " .. value14(r, 5))
    expect(r:byte(6) & 0xC0 == 0, "bits 7..6 of angle low byte")
end)

test("Angle follows the magnet", function()
    for _, deg in ipairs({ 0, 90, 180, 359.9, 45.5 }) do
        control("enc angle " .. deg)
        local a = angle()
        expect(a == code_of(deg), string.format("%s deg: %d, expected %d", deg, a, code_of(deg)))
    end
end)

test("Zero position (registers 22, 23, volatile)", function()
    control("enc angle 90")
    wr(ZERO_HI, string.char(4096 >> 6, 4096 & 0x3F))
    local z = assert(rd(ZERO_HI, 2))
    expect(value14(z, 1) == 4096, "zero position " .. hex(z))
    expect(angle() == 0, "angle at the zero position: " .. angle())
    control("enc angle 45")
    expect(angle() == 16384 - 2048, "angle before the zero position: " .. angle())
    control("enc power")
    expect(value14(assert(rd(ZERO_HI, 2)), 1) == 0, "zero position after power cycle (OTP not burned)")
    expect(angle() == 2048, "angle after power cycle: " .. angle())
end)

test("Field: AGC, COMP high/low, magnitude, no magnet (COF)", function()
    control("enc field 20")
    local r = assert(rd(AGC, 4))
    expect(r:byte(1) == 255 and r:byte(2) == 0x09, "weak field: " .. hex(r))
    expect(value14(r, 3) == 2533, "weak field magnitude " .. value14(r, 3))
    control("enc field 80")
    r = assert(rd(AGC, 4))
    expect(r:byte(1) == 0 and r:byte(2) == 0x05, "strong field: " .. hex(r))
    expect(value14(r, 3) == 4343, "strong field magnitude " .. value14(r, 3))
    control("enc angle 45")
    control("enc field 1")
    control("enc angle 90")
    r = assert(rd(AGC, 6))
    expect(r:byte(2) == 0x0B, "no magnet: " .. hex(r))
    expect(value14(r, 3) == 0 and value14(r, 5) == 2048, "no magnet: magnitude 0, last valid angle " .. hex(r))
    control("enc field 50")
    expect(angle() == 4096, "angle after CORDIC overflow: " .. angle())
    r = assert(rd(AGC, 2))
    expect(r == "\x80\x01", "nominal field: " .. hex(r))
end)

test("Rotation: angle increases with positive speed", function()
    control("enc angle 10")
    control("enc speed 6") -- 0.036 degrees per ms
    local a1 = angle()
    T.msleep(200)
    local a2 = angle()
    control("enc speed 0")
    local d = (a2 - a1) * 360 / 16384
    expect(d > 1 and d < 60, string.format("rotation %.2f degrees in 200 ms", d))
end)

test("I2C address change by register 21 (after STOP), power cycle", function()
    expect(rd(ADDR, 1, ENC44) == nil, "chip answers at 0x44")
    wr(ADDR, "\x01")
    expect(rd(ADDR, 1) == nil, "chip answers at old address")
    expect(assert(rd(ADDR, 1, ENC44)) == "\x01", "register 21 at the new address")
    expect(query("enc addr") == "44", "address " .. query("enc addr"))
    control("enc power")
    expect(query("enc addr") == "40", "address after power cycle " .. query("enc addr"))
    expect(assert(rd(ADDR, 1)) == "\x00", "register 21 after power cycle")
end)

test("OTP programming: enable, burn, verify; kept after power cycle", function()
    wr(ZERO_HI, "\x12\x34")
    wr(PROG, "\x01")
    wr(ADDR, "\x01")
    wr(PROG, "\x08", ENC44)
    wr(PROG, "\x40", ENC44)
    expect(query("enc otp") == "1204 1 1", "OTP " .. query("enc otp"))
    expect(assert(rd(PROG, 1, ENC44)) == "\x40", "programming control register")
    wr(ZERO_HI, "\x00\x00", ENC44)
    control("enc power")
    expect(query("enc addr") == "44", "address after power cycle " .. query("enc addr"))
    local z = assert(rd(ZERO_HI, 2, ENC44))
    expect(z == "\x12\x34", "zero position from OTP: " .. hex(z))
    control("enc angle 90")
    expect(angle(ENC44) == 4096 - 1204, "angle with programmed zero " .. angle(ENC44))
end)

test("Restore: new chip at 0x40", function()
    control("enc new")
    expect(query("enc addr") == "40", "address " .. query("enc addr"))
    expect(angle() == code_of(30), "angle " .. angle())
    ctl:close()
end)

T.summary()
