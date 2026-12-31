--[[----------------------------------------------------------------------------
  DRV8711 test executed in dnx RTOS (lua program) with board boards/test.lua:
  stepper motor driver on SPI:5 (SCS PF0 active high: cs_reverse=1, mode 0,
  RSENSE 0.1 Ohm), STEP <- PF1, DIR <- PF2, RESET <- PF3, SLEEPn <- PF4,
  FAULTn -> PF5, STALLn -> PF6, BEMF -> ADC:1 channel 4. Registers are
  accessed by 16-bit frames (dnx.spi.transceive), signals by GPIO port F,
  position, currents, back EMF and faults by the test control device (I2C:0
  0x30).
------------------------------------------------------------------------------]]

local T = require("testlib")
local spi = require("dnx.spi")
local dnxadc = require("dnx.adc")
local test, expect = T.test, T.expect

local CTL = "/dev/i2c-ow-ctl"
local DRV = "/dev/spi-drv8711"
local GPIOF = "/dev/gpiof"
local ADC1 = "/dev/adc1"

-- port F pins
local STEP, DIR, RESET, SLEEPN, FAULTN, STALLN = 1, 2, 3, 4, 5, 6

-- registers
local CTRL, TORQUE, OFF, BLANK, DECAY, STALL, DRIVE, STATUS = 0, 1, 2, 3, 4, 5, 6, 7
local DEFAULTS = { [0] = 0xC10, 0x1FF, 0x030, 0x080, 0x110, 0x040, 0xA59, 0x000 }

local ITRIP = 2.75 * 255 / (256 * 5 * 0.1) -- default TORQUE and ISGAIN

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

-- port F (SCS, bit 0, stays inactive: low) ---------------------------------------
local pf_out = 0

local function pf_write(v)
    pf_out = v & ~1
    local f = assert(io.open(GPIOF, "r+b"))
    f:setvbuf("no")
    f:write(string.pack("<I4", pf_out))
    f:close()
end

local function pf_set(n, level)
    pf_write(level and (pf_out | (1 << n)) or (pf_out & ~(1 << n)))
end

local function pf_pin(n)
    local f = assert(io.open(GPIOF, "rb"))
    f:setvbuf("no")
    local s = assert(f:read(4))
    f:close()
    return (string.unpack("<I4", s) >> n) & 1 == 1
end

local function step(n)
    for _ = 1, n or 1 do
        pf_set(STEP, true)
        pf_set(STEP, false)
    end
end

-- SPI -------------------------------------------------------------------------
local function frame(word)
    local r, err = spi.transceive(DRV, string.pack(">I2", word))
    if not r then
        error("transceive: " .. tostring(err), 3)
    end
    return (string.unpack(">I2", r))
end

local function rd(addr)
    return frame(0x8000 | (addr << 12))
end

local function wr(addr, v)
    frame((addr << 12) | (v & 0xFFF))
end

local function expect_reg(addr, v, msg)
    local r = rd(addr)
    expect(r == v, string.format("%s: register %d = %03X, expected %03X", msg, addr, r, v))
end

local function num(cmd)
    return tonumber(query(cmd))
end

local function el()
    return num("drv el")
end

local function currents()
    local a, b = query("drv cur"):match("^(%S+) (%S+)$")
    return tonumber(a), tonumber(b)
end

-- currents of electrical angle (degrees)
local function expect_currents(deg, itrip, msg)
    local a, b = currents()
    local ea, eb = itrip * math.sin(math.rad(deg)), itrip * math.cos(math.rad(deg))
    expect(
        math.abs(a - ea) < 0.001 and math.abs(b - eb) < 0.001,
        string.format("%s: currents %.4f %.4f, expected %.4f %.4f", msg, a, b, ea, eb)
    )
end

-- tests ------------------------------------------------------------------------------
test("Create devices (modprobe -c), driver out of sleep", function()
    T.modprobe("I2C", 0, 22, CTL, "address=0x30")
    ctl = open(CTL)
    T.modprobe("GPIO", 5, 0, GPIOF)
    T.modprobe("SPI", 5, 0, DRV, "cs_port=5,cs_pin=0,cs_reverse=1,mode=0")
    T.modprobe("ADC", 1, 0, ADC1)
    control("drv init")
    pf_write((1 << SLEEPN) | (1 << DIR))
    expect(pf_pin(FAULTN) and pf_pin(STALLN), "FAULTn or STALLn active")
end)

test("Registers after power-up", function()
    for a = 0, 7 do
        expect_reg(a, DEFAULTS[a], "default")
    end
end)

test("Write and read of registers, reserved bits read 0", function()
    wr(TORQUE, 0x180)
    expect_reg(TORQUE, 0x180, "TORQUE")
    wr(TORQUE, 0xFFF)
    expect_reg(TORQUE, 0x3FF, "TORQUE with reserved bit, bit 10 is write only")
    wr(OFF, 0xFFF)
    expect_reg(OFF, 0x1FF, "OFF with reserved bits")
    wr(TORQUE, DEFAULTS[TORQUE])
    wr(OFF, DEFAULTS[OFF])
    expect_reg(DRIVE, DEFAULTS[DRIVE], "DRIVE")
end)

test("STEP ignored and outputs off with ENBL = 0", function()
    local s = num("drv steps")
    step(3)
    expect(num("drv steps") == s, "steps accepted")
    expect(query("drv en") == "0" and query("drv cur") == "0.0000 0.0000", "outputs enabled")
end)

test("Indexer: 1/4 step from home (45 degrees), DIR, currents", function()
    wr(CTRL, 0xC11) -- ENBL
    expect(query("drv en") == "1", "outputs disabled")
    expect(el() == 45, "home " .. el())
    expect_currents(45, ITRIP, "home")
    local p = num("drv pos")
    step(1)
    expect(el() == 67.5 and num("drv pos") == p + 64, "1/4 step: " .. el())
    step(1)
    expect_currents(90, ITRIP, "90 degrees")
    pf_set(DIR, false)
    step(2)
    expect(el() == 45 and num("drv pos") == p, "back: " .. el())
end)

test("RDIR reverses DIR, RSTEP bit (reads 0)", function()
    local p = num("drv pos")
    wr(CTRL, 0xC13) -- RDIR, ENBL (DIR low)
    step(1)
    expect(num("drv pos") == p + 64, "RDIR: " .. num("drv pos") - p)
    wr(CTRL, 0xC17) -- RSTEP
    expect(num("drv pos") == p + 128, "RSTEP: " .. num("drv pos") - p)
    expect_reg(CTRL, 0xC13, "CTRL after RSTEP")
end)

test("Full step (71%), MODE change, 1/256 step, motor angle", function()
    pf_set(DIR, true)
    wr(CTRL, 0xC01) -- full step, ENBL
    local p, a = num("drv pos"), num("drv angle")
    step(1)
    expect(el() == 135, "next valid state of full step: " .. el())
    expect_currents(135, ITRIP, "full step")
    step(4)
    expect(el() == 135 and num("drv pos") == p + 128 + 1024, "electrical cycle: " .. num("drv pos") - p)
    expect(math.abs(num("drv angle") - a - (128 + 1024) / 256 * 1.8) < 0.001, "angle " .. num("drv angle"))
    wr(CTRL, 0xC41) -- 1/256 step
    step(5)
    expect(math.abs(el() - (135 + 5 * 360 / 1024)) < 0.001, "1/256 step: " .. el())
    expect_currents(el(), ITRIP, "1/256 step")
end)

test("ITRIP: TORQUE and ISGAIN", function()
    wr(TORQUE, 0x180) -- TORQUE 128
    wr(CTRL, 0xD41) -- ISGAIN 10
    expect_currents(el(), 2.75 * 128 / (256 * 10 * 0.1), "TORQUE 128, ISGAIN 10")
    wr(TORQUE, DEFAULTS[TORQUE])
    wr(CTRL, 0xC41)
end)

test("Stall detection (1/2 step): STD, STDLAT, STALLn, BEMF pin", function()
    wr(CTRL, 0xC09) -- 1/2 step, internal stall detection
    control("drv bemf 32") -- 1.0 V after VDIV /32, SDTHR 40h
    step(4)
    wr(STATUS, 0)
    expect_reg(STATUS, 0, "no stall")
    expect(pf_pin(STALLN), "STALLn active")
    local _, v = dnxadc.read(ADC1, 4)
    expect(v and math.abs(v - 1.0) < 0.01, "BEMF pin " .. tostring(v))
    control("drv bemf 6.4") -- 0.2 V
    step(2)
    expect_reg(STATUS, 0x0C0, "stall")
    expect(not pf_pin(STALLN) and pf_pin(FAULTN), "STALLn not active")
    control("drv bemf 32")
    step(2)
    expect_reg(STATUS, 0x080, "STD cleared, STDLAT kept")
    expect(pf_pin(STALLN), "STALLn active after stall")
    wr(STATUS, 0)
    expect_reg(STATUS, 0, "STDLAT cleared")
end)

test("Stall count SDCNT 4 steps", function()
    wr(STALL, 0x240)
    control("drv bemf 0")
    step(6)
    expect(rd(STATUS) & 0x40 == 0, "stall after 3 samples")
    step(2)
    expect(rd(STATUS) & 0x40 ~= 0 and not pf_pin(STALLN), "no stall after 4 samples")
    wr(STALL, DEFAULTS[STALL])
    control("drv bemf 32")
    step(2)
    wr(STATUS, 0)
end)

test("External stall mode: STALLn low from BEMF sample to next step", function()
    wr(CTRL, 0xC89)
    for _ = 1, 4 do
        step(1)
        local zero = el() % 90 == 0
        expect(pf_pin(STALLN) == not zero, "STALLn at " .. el())
    end
    wr(CTRL, 0xC09)
    expect(pf_pin(STALLN), "STALLn in internal mode")
end)

test("Faults: OCP, overtemperature, undervoltage, FAULTn", function()
    control("drv fault ocp_a")
    expect_reg(STATUS, 0x002, "AOCP")
    expect(not pf_pin(FAULTN) and query("drv en") == "0", "AOCP: FAULTn, outputs")
    wr(STATUS, 0x0FD)
    expect_reg(STATUS, 0, "AOCP cleared")
    expect(pf_pin(FAULTN) and query("drv en") == "1", "after AOCP: FAULTn, outputs")
    control("drv fault ots 1")
    expect(rd(STATUS) == 0x001 and not pf_pin(FAULTN), "OTS")
    wr(STATUS, 0)
    expect_reg(STATUS, 0x001, "OTS cleared while hot")
    control("drv fault ots 0")
    expect(pf_pin(FAULTN) and query("drv en") == "1", "operation not resumed after OTS")
    wr(STATUS, 0)
    control("drv vm 5")
    expect(rd(STATUS) == 0x020 and not pf_pin(FAULTN) and query("drv en") == "0", "UVLO")
    control("drv vm 24")
    expect(rd(STATUS) == 0x020 and pf_pin(FAULTN) and query("drv en") == "1", "after UVLO")
    pf_set(SLEEPN, false)
    wr(STATUS, 0)
    expect_reg(STATUS, 0x020, "UVLO cleared in sleep")
    pf_set(SLEEPN, true)
    wr(STATUS, 0)
    expect_reg(STATUS, 0, "UVLO cleared")
end)

test("SLEEPn: steps ignored, registers accessible", function()
    wr(CTRL, 0xC11)
    pf_set(SLEEPN, false)
    local s = num("drv steps")
    step(2)
    expect(num("drv steps") == s and query("drv en") == "0", "steps in sleep")
    expect_reg(CTRL, 0xC11, "CTRL in sleep")
    pf_set(SLEEPN, true)
    step(1)
    expect(num("drv steps") == s + 1, "step after sleep")
end)

test("RESET pin: SPI ignored, registers and indexer to power-up state", function()
    wr(CTRL, 0xC41)
    step(3)
    pf_set(RESET, true)
    expect(rd(CTRL) == 0, "SPI in reset")
    expect(query("drv en") == "0", "outputs in reset")
    pf_set(RESET, false)
    for a = 0, 7 do
        expect_reg(a, DEFAULTS[a], "after reset")
    end
    expect(el() == 45, "indexer after reset: " .. el())
end)

test("RESET pin does not function in sleep", function()
    wr(TORQUE, 0x155)
    pf_set(SLEEPN, false)
    pf_set(RESET, true)
    expect_reg(TORQUE, 0x155, "RESET active in sleep")
    pf_set(RESET, false)
    pf_set(SLEEPN, true)
    expect_reg(TORQUE, 0x155, "RESET pulse in sleep")
    pf_set(SLEEPN, false)
    pf_set(RESET, true)
    pf_set(SLEEPN, true)
    expect(rd(TORQUE) == 0, "RESET after exit from sleep: SPI in reset")
    pf_set(RESET, false)
    expect_reg(TORQUE, DEFAULTS[TORQUE], "after reset")
end)

test("Restore: power-up state, sleep", function()
    control("drv init")
    pf_write(0)
    ctl:close()
end)

T.summary()
