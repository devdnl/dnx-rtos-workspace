--[[----------------------------------------------------------------------------
  A1335 precision Hall-effect angle sensor model (Allegro MicroSystems): I2C
  and SPI interfaces (SENT output is not modeled).

  Usage:
    local a1335 = require("models.a1335")
    local s = a1335.new{angle = 45, temperature = 30, field = 650}
    s:attach("SPI:1", "PE9")                  -- SPI (mode 3), CS pin
    a1335.new{}:attach("I2C:1", 0x0C)         -- I2C, 0x0C..0x0F (SA1, SA0)
    s:set_angle(120.5)                        -- position of the magnet
    s:set_speed(600)                          -- rotation (rpm, negative: CCW)
    s:set_field(150)                          -- weak field: ML error flag
    s:set_error("UV", true)                   -- error flag set by the board

  Options of new():
    angle         position of the magnet in degrees (default 0)
    speed         rotation speed in rpm (default 0)
    temperature   temperature of the chip in C (default 25)
    field         magnetic field in gauss (default 600)
    mag_low       field below which ML is set (default 300 G)
    mag_high      field above which MH is set (default 1000 G)
    zero          angle of the zero position in degrees (default 0)
    eeprom        initial content of EEPROM words {[0x306] = value, ...}

  Thresholds of the field and the zero position are options of the model
  (fields MAG_LOW, MAG_HIGH and the zero offset of the EEPROM of the chip are
  stored, not interpreted).

  Registers (16-bit, big endian, byte addresses): 02:03 EWA, 04:07 EWD, 08:09
  EWCS, 0A:0B ERA, 0C:0D ERCS, 0E:11 ERD (extended access), 1E:1F CTRL, 20:21
  ANG (15 RIDC = 0, 14 EF, 13 NF, 12 P odd parity, 11..0 angle * 4096 / 360),
  22:23 STA (ID 1000, 11 POR, 10 SR, 9 NF, 8 ERR, 7..4 MPS 0001, 3..0 PHASE:
  0 idle, 1 processing angles), 24:25 ERR (ID 1010, 11 XER, 10 XOV, 9 IER, 8
  CRC, 7 NR, 6 AT, 5 AH, 4 AL, 3 OV, 2 UV, 1 MH, 0 ML), 26:27 XERR (ID 1011),
  28:29 TSEN (ID 1111, temperature * 8 in K), 2A:2B FIELD (ID 1110, gauss),
  34:35 ERM (ID 1100, error mask), 36:37 XERM (ID 1101). Other addresses read
  0, writes of read-only registers are ignored. Error flags are latched,
  cleared by CER of CTRL, hard reset or power cycle. EF (ANG) and ERR (STA)
  are set by not masked errors (ERR & ~ERM), XER by not masked XERR bits.
  NF is set when a new angle is processed (the chip runs continuously, so at
  the next transfer in run mode) and cleared by read of ANG.

  CTRL (written: high byte 1E, then keycode 1F executes the command): keycode
  46h: 15..14 CDS (10 idle, 11 run: NR error and frozen angle in idle), 10 CSR
  (clear POR and SR of STA), 9 CXE (clear XERR), 8 CER (clear ERR); keycode
  B9h: 12 SFR (soft reset: run mode, SR set), 13 HDR (hard reset: as power-on,
  POR set, masks loaded from EEPROM). Keycode reads 0.

  Extended access: write EWA (address), EWD (32-bit data), then 80h to EWCS
  (byte 08): the write is executed, WDN (bit 0 of byte 09) is set; read: ERA,
  80h to ERCS (byte 0C), RDN (bit 0 of byte 0D), data in ERD. Memory: SRAM
  0x0000..0x003F (writable 0x0000..0x001A), EEPROM 0x0300..0x031F (writable
  0x0306..0x0319 after the customer access code: EWD = 0x27811F77 written to
  address 0xFFFE; locked write is ignored with a warning). Programming pulses
  of the EEPROM are not needed.

  I2C: write [register address][data bytes...], read [register address]
  repeated START [data bytes...]: the address is incremented after each byte,
  reads of ANG (0x20, 0x21) loop to its first byte. A 16-bit register is
  sampled at the read of its first byte.
  SPI (mode 3, 16-bit frames in one CS activation): bit 15 sync (0, 1: IER),
  14 R/W (1: write), 13..8 address, 7..0 data (write of one byte). A read
  selects the register, which is sent in the next frame (and the following
  frames, until the next read): 16 bits of even address, low byte of odd
  address (high byte 0); before the first read the device sends zeros. A
  frame of other length than 16 bits sets IER and is ignored (the CRC frames
  of 20 bits are not modeled).

  Methods:
    s:attach(bus, address_or_cs)  "I2C:<n>" and address or "SPI:<n>" and CS
    s:set_angle(deg), s:set_speed(rpm), s:set_temperature(c), s:set_field(g)
    s:position()                  position of the magnet (degrees)
    s:angle_code()                12-bit angle (zero position applied)
    s:register(addr)              16-bit register (host view, no side effects)
    s:set_error(name, on)         error of ERR ("ML", "MH", "UV", "OV", "AL",
                                  "AH", "AT") or XERR ("ST", "ME", ...), on:
                                  set (latched) or false
    s:mode()                      "run" or "idle"
    s:power_cycle()               power-on reset
    s:ext_read(addr), s:ext_write(addr, value)   extended memory (host)
------------------------------------------------------------------------------]]

local M = {}

local DEV = {}
DEV.__index = DEV

local ERR_BITS =
    { XER = 11, XOV = 10, IER = 9, CRC = 8, NR = 7, AT = 6, AH = 5, AL = 4, OV = 3, UV = 2, MH = 1, ML = 0 }
local XERR_BITS = { SS = 11, ES = 10, AW = 9, TR = 8, SU = 7, EU = 6, WC = 5, WT = 4, RC = 3, XE = 2, ME = 1, ST = 0 }

local ACCESS_CODE = 0x27811F77

local function parity_odd(v)
    local n = 0
    while v ~= 0 do
        n = n + (v & 1)
        v = v >> 1
    end
    return n % 2 == 1
end

function M.new(opts)
    opts = opts or {}
    local d = setmetatable({}, DEV)
    d.pos = opts.angle or 0
    d.speed = opts.speed or 0
    d.t0 = host.time_ms()
    d.temp = opts.temperature or 25
    d.gauss = opts.field or 600
    d.mag_low = opts.mag_low or 300
    d.mag_high = opts.mag_high or 1000
    d.zero_deg = opts.zero or 0
    d.sram = {}
    d.eeprom = {}
    for a = 0x300, 0x31F do
        d.eeprom[a] = 0
    end
    for a, v in pairs(opts.eeprom or {}) do
        d.eeprom[a] = v & 0xFFFFFFFF
    end
    d.forced = { err = 0, xerr = 0 }
    d:power_cycle()
    d.i2c_if = d:i2c_interface()
    d.spi_if = d:spi_interface()
    return d
end

-- host interface --------------------------------------------------------------
function DEV:position()
    local p = self.pos + self.speed * 360 / 60000 * (host.time_ms() - self.t0)
    return p % 360
end

function DEV:set_angle(deg)
    self.pos = deg
    self.t0 = host.time_ms()
end

function DEV:set_speed(rpm)
    self.pos = self:position()
    self.t0 = host.time_ms()
    self.speed = rpm
end

function DEV:set_temperature(c)
    self.temp = c
end

function DEV:set_field(g)
    self.gauss = g
end

function DEV:mode()
    return self.run and "run" or "idle"
end

function DEV:set_error(name, on)
    local bit, reg = ERR_BITS[name], "err"
    if not bit then
        bit, reg = XERR_BITS[name], "xerr"
    end
    assert(bit, "a1335: unknown error " .. tostring(name))
    if on then
        self[reg] = self[reg] | (1 << bit)
        self.forced[reg] = self.forced[reg] | (1 << bit)
    else
        self.forced[reg] = self.forced[reg] & ~(1 << bit)
        self[reg] = self[reg] & ~(1 << bit)
    end
end

function DEV:angle_code()
    return math.floor((self:position() - self.zero_deg) * 4096 / 360 + 0.5) % 4096
end

function DEV:power_cycle()
    self.ctrl_hi = 0
    self.run = true
    self.por, self.sr = true, false
    self.err, self.xerr = self.forced.err, self.forced.xerr
    self.erm, self.xerm = 0, 0 -- masks of EEPROM (EMSK): none
    self.ewa, self.ewd, self.wdn = 0, 0, false
    self.era, self.erd, self.rdn = 0, 0, false
    self.unlocked = false
    self.ang = self:angle_code()
    self.nf = false
    self.spi_sel = nil
end

function DEV:ext_read(addr)
    if addr >= 0x300 and addr <= 0x31F then
        return self.eeprom[addr]
    elseif addr >= 0 and addr <= 0x3F then
        return self.sram[addr] or 0
    end
    return 0
end

function DEV:ext_write(addr, v)
    if addr >= 0x300 and addr <= 0x31F then
        self.eeprom[addr] = v & 0xFFFFFFFF
    elseif addr >= 0 and addr <= 0x3F then
        self.sram[addr] = v & 0xFFFFFFFF
    end
end

-- device ----------------------------------------------------------------------
-- processing of the chip before an access: new angle, errors of conditions
function DEV:update()
    if self.run then
        self.ang = self:angle_code()
        self.nf = true
    else
        self.err = self.err | (1 << ERR_BITS.NR)
    end
    if self.gauss < self.mag_low then
        self.err = self.err | (1 << ERR_BITS.ML)
    end
    if self.gauss > self.mag_high then
        self.err = self.err | (1 << ERR_BITS.MH)
    end
end

function DEV:err_value()
    local e = self.err & 0x7FF
    if (self.xerr & ~self.xerm) & 0xFFF ~= 0 then
        e = e | (1 << ERR_BITS.XER)
    end
    return e
end

function DEV:error_flag()
    return (self:err_value() & ~self.erm) & 0xFFF ~= 0
end

function DEV:register(addr)
    addr = addr & ~1
    if addr == 0x02 then
        return self.ewa
    elseif addr == 0x04 then
        return (self.ewd >> 16) & 0xFFFF
    elseif addr == 0x06 then
        return self.ewd & 0xFFFF
    elseif addr == 0x08 then
        return self.wdn and 1 or 0
    elseif addr == 0x0A then
        return self.era
    elseif addr == 0x0C then
        return self.rdn and 1 or 0
    elseif addr == 0x0E then
        return (self.erd >> 16) & 0xFFFF
    elseif addr == 0x10 then
        return self.erd & 0xFFFF
    elseif addr == 0x1E then
        return self.ctrl_hi << 8
    elseif addr == 0x20 then
        local v = self.ang | (self.nf and 0x2000 or 0) | (self:error_flag() and 0x4000 or 0)
        if not parity_odd(v) then
            v = v | 0x1000
        end
        return v
    elseif addr == 0x22 then
        local v = 0x8000 | 0x0010 | (self.run and 1 or 0)
        v = v | (self.por and 0x0800 or 0) | (self.sr and 0x0400 or 0)
        v = v | (self.nf and 0x0200 or 0) | (self:error_flag() and 0x0100 or 0)
        return v
    elseif addr == 0x24 then
        return 0xA000 | self:err_value()
    elseif addr == 0x26 then
        return 0xB000 | (self.xerr & 0xFFF)
    elseif addr == 0x28 then
        local t = math.floor((self.temp + 273.15) * 8 + 0.5)
        return 0xF000 | math.max(0, math.min(0xFFF, t))
    elseif addr == 0x2A then
        return 0xE000 | math.max(0, math.min(0xFFF, math.floor(self.gauss + 0.5)))
    elseif addr == 0x34 then
        return 0xC000 | (self.erm & 0xFFF)
    elseif addr == 0x36 then
        return 0xD000 | (self.xerm & 0xFFF)
    end
    return 0
end

-- register read with side effects (NF cleared by read of ANG)
function DEV:read_register(addr)
    local v = self:register(addr)
    if addr & ~1 == 0x20 then
        self.nf = false
    end
    return v
end

function DEV:write_byte(addr, v)
    local hi = addr & 1 == 0
    if addr == 0x02 or addr == 0x03 then
        self.ewa = hi and ((v << 8) | (self.ewa & 0xFF)) or ((self.ewa & 0xFF00) | v)
    elseif addr >= 0x04 and addr <= 0x07 then
        local sh = 8 * (7 - addr)
        self.ewd = (self.ewd & ~(0xFF << sh)) | (v << sh)
    elseif addr == 0x08 then
        if v & 0x80 ~= 0 then
            self:ext_command_write()
        end
    elseif addr == 0x0A or addr == 0x0B then
        self.era = hi and ((v << 8) | (self.era & 0xFF)) or ((self.era & 0xFF00) | v)
    elseif addr == 0x0C then
        if v & 0x80 ~= 0 then
            self:ext_command_read()
        end
    elseif addr == 0x1E then
        self.ctrl_hi = v
    elseif addr == 0x1F then
        self:control(self.ctrl_hi, v)
    elseif addr == 0x34 or addr == 0x35 then
        self.erm = hi and (((v & 0x0F) << 8) | (self.erm & 0xFF)) or ((self.erm & 0xF00) | v)
    elseif addr == 0x36 or addr == 0x37 then
        self.xerm = hi and (((v & 0x0F) << 8) | (self.xerm & 0xFF)) or ((self.xerm & 0xF00) | v)
    end
end

function DEV:control(cmd, key)
    if key == 0x46 then
        local cds = (cmd >> 6) & 3
        if cds == 2 then
            self.run = false
        elseif cds == 3 then
            self.run = true
        end
        if cmd & 0x01 ~= 0 then
            self.err = self.forced.err
        end
        if cmd & 0x02 ~= 0 then
            self.xerr = self.forced.xerr
        end
        if cmd & 0x04 ~= 0 then
            self.por, self.sr = false, false
        end
    elseif key == 0xB9 then
        if cmd & 0x20 ~= 0 then -- HDR
            self:power_cycle()
        elseif cmd & 0x10 ~= 0 then -- SFR
            self.run = true
            self.sr = true
            self.unlocked = false
        end
    end
    self.ctrl_hi = 0
end

function DEV:ext_command_write()
    local a, v = self.ewa, self.ewd
    if a == 0xFFFE then
        self.unlocked = v == ACCESS_CODE
    elseif a >= 0x306 and a <= 0x319 then
        if self.unlocked then
            self.eeprom[a] = v
        else
            print(string.format("a1335: EEPROM write 0x%04X ignored (no customer access code)", a))
        end
    elseif a >= 0 and a <= 0x1A then
        self.sram[a] = v
    else
        print(string.format("a1335: extended write of address 0x%04X ignored", a))
    end
    self.wdn = true
end

function DEV:ext_command_read()
    self.erd = self:ext_read(self.era)
    self.rdn = true
end

-- I2C interface ---------------------------------------------------------------
function DEV:i2c_interface()
    local dev = self
    local i = {}

    function i:select(read)
        dev:update()
        self.first = not read
        self.cache = nil
        return true
    end

    function i:write(byte)
        if self.first then
            dev.irp = byte
            self.first = false
        else
            dev:write_byte(dev.irp, byte)
            dev.irp = (dev.irp + 1) & 0xFF
        end
        return true
    end

    function i:read()
        local a = dev.irp or 0
        local v
        if a & 1 == 0 or not self.cache or self.cache.addr ~= a - 1 then
            local r = dev:read_register(a & ~1)
            self.cache = { addr = a & ~1, value = r }
        end
        v = self.cache.value
        local b = (a & 1 == 0) and (v >> 8) or (v & 0xFF)
        a = a + 1
        if a == 0x22 then
            a = 0x20 -- ANG loops
            self.cache = nil
            dev:update()
        end
        dev.irp = a & 0xFF
        return b
    end

    return i
end

-- SPI interface ---------------------------------------------------------------
function DEV:spi_interface()
    local dev = self
    local s = { mode = 3 }

    function s:select()
        dev:update()
        self.rx = {}
        local sel = dev.spi_sel
        local v = 0
        if sel then
            v = dev:read_register(sel)
            if sel & 1 == 1 then
                v = v & 0xFF
            end
        end
        self.tx = { v >> 8, v & 0xFF }
    end

    function s:transfer(byte)
        local n = #self.rx + 1
        self.rx[n] = byte
        return self.tx[n] or 0
    end

    function s:deselect()
        local rx = self.rx
        self.rx = nil
        if not rx or #rx == 0 then
            return
        end
        if #rx ~= 2 or rx[1] & 0x80 ~= 0 then
            dev.err = dev.err | (1 << ERR_BITS.IER)
            return
        end
        local addr = rx[1] & 0x3F
        if rx[1] & 0x40 ~= 0 then
            dev:write_byte(addr, rx[2])
        else
            dev.spi_sel = addr
        end
    end

    return s
end

function DEV:attach(bus, address_or_cs)
    if tostring(bus):match("^SPI") then
        spi.attach(bus, address_or_cs, self.spi_if)
    else
        local a = address_or_cs
        if math.type(a) ~= "integer" or a < 0x0C or a > 0x0F then
            error(string.format("a1335: invalid I2C address %s (0x0C..0x0F)", tostring(a)), 2)
        end
        i2c.attach(bus, a, self.i2c_if)
    end
    return self
end

return M
