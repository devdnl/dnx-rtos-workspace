--[[----------------------------------------------------------------------------
  A1335 test executed in dnx RTOS (lua program) with board boards/test.lua:
  angle sensor with SPI interface on SPI:4 (CS PE9, mode 3, magnet at 45
  degrees) and sensor with I2C interface on I2C:2 0x0C (200 degrees). SPI
  frames of 16 bits (one CS activation each) are transferred by
  dnx.spi.transceive, the I2C sensor is accessed by the device file with
  1-byte sub-address. The magnet, temperature and errors are set by the test
  control device (I2C:0 0x30).
------------------------------------------------------------------------------]]

local T = require("testlib")
local spi = require("dnx.spi")
local test, expect = T.test, T.expect

local CTL = "/dev/i2c-ow-ctl"
local SPI_DEV = "/dev/spi-a1335"
local I2C_DEV = "/dev/i2c-a1335"

-- registers (byte addresses)
local EWA, EWD, EWCS, ERA, ERCS, ERD = 0x02, 0x04, 0x08, 0x0A, 0x0C, 0x0E
local CTRL, ANG, STA, ERR, XERR, TSEN, FIELD = 0x1E, 0x20, 0x22, 0x24, 0x26, 0x28, 0x2A

-- CTRL commands: high byte, keycode
local CER, CXE, CSR = 0x01, 0x02, 0x04
local IDLE, RUN = 0x80, 0xC0
local SFR, HDR = 0x10, 0x20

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

local function popcount(v)
    local n = 0
    while v ~= 0 do
        n = n + (v & 1)
        v = v >> 1
    end
    return n
end

local function code_of(deg)
    return math.floor(deg * 4096 / 360 + 0.5) % 4096
end

-- SPI -------------------------------------------------------------------------
local function frame(data)
    local r, err = spi.transceive(SPI_DEV, data)
    if not r then
        error("transceive: " .. tostring(err), 3)
    end
    return (string.unpack(">I2", r))
end

-- read of register: selected by the first frame, sent in the next frame
local function sread(addr)
    frame(string.char(addr & 0x3F, 0))
    return frame(string.char(addr & 0x3F, 0))
end

local function swrite(addr, byte)
    frame(string.char(0x40 | (addr & 0x3F), byte))
end

local function sctrl(cmd, key)
    swrite(CTRL, cmd)
    swrite(CTRL + 1, key)
end

local function sext_write(addr, value)
    swrite(EWA, addr >> 8)
    swrite(EWA + 1, addr & 0xFF)
    for i = 0, 3 do
        swrite(EWD + i, (value >> (24 - 8 * i)) & 0xFF)
    end
    swrite(EWCS, 0x80)
end

-- I2C -------------------------------------------------------------------------
local function iread(addr, n)
    local f = open(I2C_DEV)
    f:seek("set", addr)
    local data, err = f:read(n)
    f:close()
    if not data then
        error(string.format("read of 0x%02X: %s", addr, tostring(err)), 2)
    end
    return data
end

local function iwrite(addr, data)
    local f = open(I2C_DEV)
    f:seek("set", addr)
    local ok, err = f:write(data)
    f:close()
    if not ok then
        error(string.format("write of 0x%02X: %s", addr, tostring(err)), 2)
    end
end

-- checks of ANG register: angle, odd parity, flags
local function check_ang(v, deg, ef, msg)
    expect(v & 0x8000 == 0, string.format("%s: RIDC set (0x%04X)", msg, v))
    expect(popcount(v) % 2 == 1, string.format("%s: parity (0x%04X)", msg, v))
    expect(v & 0x0FFF == code_of(deg), string.format("%s: angle %d, expected %d", msg, v & 0xFFF, code_of(deg)))
    expect((v & 0x4000 ~= 0) == (ef or false), string.format("%s: EF (0x%04X)", msg, v))
end

-- tests ------------------------------------------------------------------------------
test("Create devices (modprobe -c), power-on of sensors", function()
    T.modprobe("I2C", 0, 22, CTL, "address=0x30")
    ctl = open(CTL)
    T.modprobe("GPIO", 4, 0, "/dev/gpioe")
    T.modprobe("SPI", 4, 0, "/dev/spi-ads", "cs_port=4,cs_pin=0,mode=1") -- CS of ADS8332 inactive
    T.modprobe("SPI", 4, 1, SPI_DEV, "cs_port=4,cs_pin=9,mode=3")
    T.modprobe("I2C", 2, 47, I2C_DEV, "address=0x0C,sub_addr_mode=1")
    control("a1335 spi angle 45")
    control("a1335 spi power")
    control("a1335 i2c angle 200")
    control("a1335 i2c power")
end)

test("SPI: zeros before the first read, ANG in the next frame", function()
    local v = frame("\x20\x00")
    expect(v == 0, string.format("first frame 0x%04X", v))
    v = frame("\x20\x00")
    check_ang(v, 45, false, "ANG")
    expect(v & 0x2000 ~= 0, string.format("NF not set (0x%04X)", v))
end)

test("SPI: STA, ERR, XERR, FIELD, TSEN after power-on", function()
    local sta = sread(STA)
    expect(sta == 0x8A11, string.format("STA 0x%04X (POR, NF, MPS, run)", sta))
    expect(sread(ERR) == 0xA000, string.format("ERR 0x%04X", sread(ERR)))
    expect(sread(XERR) == 0xB000, string.format("XERR 0x%04X", sread(XERR)))
    expect(sread(FIELD) == 0xE258, string.format("FIELD 0x%04X (600 G)", sread(FIELD)))
    expect(sread(TSEN) == 0xF951, string.format("TSEN 0x%04X (25 C)", sread(TSEN)))
    control("a1335 spi temp 85")
    expect(sread(TSEN) == 0xFB31, string.format("TSEN 0x%04X (85 C)", sread(TSEN)))
end)

test("SPI: angle follows the magnet", function()
    for _, deg in ipairs({ 0, 90, 270.5, 359.9 }) do
        control("a1335 spi angle " .. deg)
        check_ang(sread(ANG), deg, false, deg .. " deg")
    end
end)

test("SPI: weak and strong field (ML, MH latched, CER)", function()
    control("a1335 spi field 100")
    check_ang(sread(ANG), 359.9, true, "weak field")
    expect(sread(ERR) == 0xA001, string.format("ERR 0x%04X (ML)", sread(ERR)))
    expect(sread(STA) & 0x0100 ~= 0, "STA: ERR not set")
    control("a1335 spi field 1500")
    expect(sread(ERR) == 0xA003, string.format("ERR 0x%04X (ML, MH)", sread(ERR)))
    control("a1335 spi field 600")
    expect(sread(ERR) == 0xA003, "flags not latched")
    sctrl(CER, 0x46)
    expect(sread(ERR) == 0xA000, string.format("ERR 0x%04X after CER", sread(ERR)))
    check_ang(sread(ANG), 359.9, false, "after CER")
end)

test("SPI: idle mode (CDS): frozen angle, NR error; run mode", function()
    control("a1335 spi angle 120")
    sctrl(IDLE, 0x46)
    expect(query("a1335 spi mode") == "idle", "mode " .. query("a1335 spi mode"))
    control("a1335 spi angle 200")
    local v = sread(ANG)
    check_ang(v, 120, true, "idle")
    expect(v & 0x2000 == 0, "NF set in idle")
    expect(sread(ERR) == 0xA080, string.format("ERR 0x%04X (NR)", sread(ERR)))
    expect(sread(STA) & 0x000F == 0, "STA: phase not idle")
    sctrl(RUN, 0x46)
    sctrl(CER, 0x46)
    expect(query("a1335 spi mode") == "run", "mode " .. query("a1335 spi mode"))
    check_ang(sread(ANG), 200, false, "run")
    expect(sread(ERR) == 0xA000, string.format("ERR 0x%04X after CER", sread(ERR)))
end)

test("SPI: extended access to SRAM (EWA, EWD, EWCS, ERA, ERCS, ERD)", function()
    sext_write(0x0010, 0x12345678)
    expect(sread(EWCS) == 0x0001, "WDN not set")
    swrite(ERA, 0x00)
    swrite(ERA + 1, 0x10)
    swrite(ERCS, 0x80)
    expect(sread(ERCS) == 0x0001, "RDN not set")
    local hi, lo = sread(ERD), sread(ERD + 2)
    expect(hi == 0x1234 and lo == 0x5678, string.format("ERD 0x%04X%04X", hi, lo))
end)

test("SPI: EEPROM write needs the customer access code", function()
    sext_write(0x0306, 0xCAFEBABE)
    expect(query("a1335 spi eeprom 306") == "00000000", "locked EEPROM written")
    sext_write(0xFFFE, 0x27811F77)
    sext_write(0x0306, 0xCAFEBABE)
    expect(query("a1335 spi eeprom 306") == "CAFEBABE", "EEPROM " .. query("a1335 spi eeprom 306"))
    sext_write(0x0300, 0x11111111)
    expect(query("a1335 spi eeprom 300") == "00000000", "read only EEPROM word written")
end)

test("SPI: soft reset (SFR), clear status (CSR), hard reset (HDR)", function()
    sctrl(CSR, 0x46)
    expect(sread(STA) & 0x0C00 == 0, string.format("STA 0x%04X after CSR", sread(STA)))
    sctrl(SFR, 0xB9)
    expect(sread(STA) & 0x0C00 == 0x0400, string.format("STA 0x%04X after SFR", sread(STA)))
    sctrl(CSR, 0x46)
    sctrl(HDR, 0xB9)
    expect(frame("\x22\x00") == 0, "frame after hard reset")
    expect(frame("\x22\x00") & 0x0C00 == 0x0800, "POR not set after HDR")
    sctrl(CSR, 0x46)
end)

test("SPI: invalid frames set IER (24 bits, sync bit)", function()
    spi.transceive(SPI_DEV, "\x24\x00\x00")
    expect(sread(ERR) == 0xA200, string.format("ERR 0x%04X (24-bit frame)", sread(ERR)))
    sctrl(CER, 0x46)
    frame("\xA4\x00")
    expect(sread(ERR) == 0xA200, string.format("ERR 0x%04X (sync bit)", sread(ERR)))
    sctrl(CER, 0x46)
    expect(sread(ERR) == 0xA000, string.format("ERR 0x%04X after CER", sread(ERR)))
end)

test("I2C: ANG read loops, STA, TSEN and FIELD", function()
    local r = iread(ANG, 4)
    local a1, a2 = string.unpack(">I2>I2", r)
    check_ang(a1, 200, false, "ANG 1")
    check_ang(a2, 200, false, "ANG 2 (loop)")
    local sta = string.unpack(">I2", iread(STA, 2))
    expect(sta == 0x8A11, string.format("STA 0x%04X", sta))
    r = iread(TSEN, 4)
    expect(r == "\xF9\x51\xE2\x58", "TSEN, FIELD: " .. hex(r))
    control("a1335 i2c angle 10.5")
    check_ang(string.unpack(">I2", iread(ANG, 2)), 10.5, false, "10.5 deg")
end)

test("I2C: CTRL, extended access in one transfer", function()
    iwrite(CTRL, string.char(CSR, 0x46))
    expect(string.unpack(">I2", iread(STA, 2)) & 0x0800 == 0, "POR not cleared by CSR")
    iwrite(EWA, "\x00\x11\xAA\xBB\xCC\xDD\x80")
    expect(iread(EWCS, 2) == "\x00\x01", "WDN not set")
    iwrite(ERA, "\x00\x11\x80")
    expect(iread(ERCS, 2) == "\x00\x01", "RDN not set")
    local r = iread(ERD, 4)
    expect(r == "\xAA\xBB\xCC\xDD", "ERD " .. hex(r))
end)

test("I2C: errors set by the board (not cleared by CER), XERR and XER", function()
    control("a1335 i2c error UV 1")
    expect(iread(ERR, 2) == "\xA0\x04", "ERR " .. hex(iread(ERR, 2)))
    iwrite(CTRL, string.char(CER, 0x46))
    expect(iread(ERR, 2) == "\xA0\x04", "forced error cleared by CER")
    control("a1335 i2c error UV 0")
    expect(iread(ERR, 2) == "\xA0\x00", "ERR " .. hex(iread(ERR, 2)))
    control("a1335 i2c error ST 1")
    expect(iread(XERR, 2) == "\xB0\x01", "XERR " .. hex(iread(XERR, 2)))
    expect(iread(ERR, 2) == "\xA8\x00", "ERR (XER) " .. hex(iread(ERR, 2)))
    check_ang(string.unpack(">I2", iread(ANG, 2)), 10.5, true, "EF by XER")
    control("a1335 i2c error ST 0")
    iwrite(CTRL, string.char(CXE, 0x46))
    expect(iread(ERR, 2) == "\xA0\x00", "ERR " .. hex(iread(ERR, 2)))
end)

test("Restore: power-on of sensors", function()
    control("a1335 spi temp 25")
    control("a1335 spi angle 45")
    control("a1335 spi power")
    control("a1335 i2c angle 200")
    control("a1335 i2c power")
    ctl:close()
end)

T.summary()
