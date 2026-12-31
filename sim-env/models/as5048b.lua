--[[----------------------------------------------------------------------------
  AS5048B 14-bit magnetic rotary position sensor model (ams), I2C interface.

  Usage:
    local as5048b = require("models.as5048b")
    local enc = as5048b.new{angle = 30}:attach("I2C:1", 0x40)   -- A1 = A2 = 0
    enc:set_angle(90.5)                       -- position of the magnet (degrees)
    enc:set_speed(120)                        -- rotation (rpm, negative: CCW)
    enc:set_field(20)                         -- weak magnet: AGC 255, COMP high
    print(enc:angle(), enc:raw_angle(), enc:zero())

  Options of new():
    angle       position of the magnet in degrees (default 0)
    speed       rotation speed in rpm (default 0)
    field       magnetic field in mT (default 50), sets AGC and diagnostics
    noise       random noise of the angle in LSB (default 0: none)
    a1, a2      levels of address pins (default false), used by attach()
                without address
    otp         content of OTP memory: {zero = <0..16383>, address = <0..31>}
                (default 0, 0: not programmed)

  Address: 7-bit address is 1 0 0 0 0 A2 A1 with the bits 4..0 of the
  register 21 (I2C slave address, OTP) instead of the five upper bits, bit 4
  is inverted (register 0: address 0x40..0x43). attach(bus, address): pins A2
  and A1 are the bits 1..0 of the address, other bits of the address other
  than 0x40 are the programmed OTP bits of the address (e.g. 0x44: OTP
  address bits 0x01). A new address of the register 21 is used after the STOP
  of the write transfer (not when the address is used by other device).

  Registers (byte address, auto-increment of read and write transfers):
    3 (0x03)      programming control: bit 0 programming enable, bit 3 burn
                  (OTP programming of registers 21..23, only once, needs
                  programming enable), bit 6 verify (registers 21..23
                  loaded from OTP)
    21 (0x15)     I2C slave address bits 4..0 (OTP)
    22, 23        zero position bits 13..6 and 5..0 (OTP)
    250 (0xFA)    AGC: 0 strong field .. 255 weak field
    251 (0xFB)    diagnostics: bit 0 OCF (offset compensation finished,
                  set), 1 COF (CORDIC overflow: angle and magnitude not
                  valid, the angle register keeps the last valid value,
                  magnitude reads 0), 2 COMP low (strong field, AGC = 0), 3 COMP high
                  (weak field, AGC = 255)
    252, 253      magnitude bits 13..6 and 5..0
    254, 255      angle bits 13..6 and 5..0, angle = position - zero
  Other registers read 0, writes are ignored. Angle and magnitude are
  sampled at the start of the read transfer (consistent high and low bytes).
  AGC and magnitude are approximations: the datasheet does not describe the
  loop, the model keeps the magnitude at 3800 for fields 30..70 mT (AGC 255..
  0) and scales it outside; field below 2 mT (no magnet) sets COF.

  Methods:
    enc:attach(bus [, address])  connect to I2C bus (default: address of pins
                                 and OTP, 0x40..0x43)
    enc:set_angle(deg), enc:set_speed(rpm), enc:set_field(mT)
    enc:position()               position of the magnet (degrees)
    enc:raw_angle()              14-bit angle without zero position
    enc:angle()                  angle register (14-bit, zero position applied)
    enc:zero()                   zero position (register)
    enc:address()                current I2C address
    enc:otp()                    {zero = ..., address = ..., burned = bool}
    enc:power_cycle()            power-up: registers loaded from OTP
    enc:set_fault(name, on)      "cof": CORDIC overflow
------------------------------------------------------------------------------]]

local M = {}

local ENC = {}
ENC.__index = ENC

local MAG_NOMINAL = 3800

function M.new(opts)
    opts = opts or {}
    local d = setmetatable({}, ENC)
    d.pos = opts.angle or 0
    d.speed = opts.speed or 0
    d.t0 = host.time_ms()
    d.field = opts.field or 50
    d.noise = opts.noise or 0
    local otp = opts.otp or {}
    d.otp_zero = (otp.zero or 0) & 0x3FFF
    d.otp_addr = (otp.address or 0) & 0x1F
    d.burned = otp.zero ~= nil or otp.address ~= nil
    d.faults = {}
    d.pins = (opts.a2 and 2 or 0) | (opts.a1 and 1 or 0)
    d:load_otp()
    d.last_angle = 0 -- angle register before CORDIC overflow
    d.prog = 0
    d.ptr = 0
    return d
end

function ENC:load_otp()
    self.addr_reg = self.otp_addr
    self.zero_pos = self.otp_zero
end

-- host interface --------------------------------------------------------------
function ENC:position()
    local p = self.pos + self.speed * 360 / 60000 * (host.time_ms() - self.t0)
    return p % 360
end

function ENC:set_angle(deg)
    self.pos = deg
    self.t0 = host.time_ms()
end

function ENC:set_speed(rpm)
    self.pos = self:position()
    self.t0 = host.time_ms()
    self.speed = rpm
end

-- CORDIC overflow: angle and magnitude not valid
function ENC:overflow()
    return self.faults.cof or self.field < 2
end

function ENC:set_field(mt)
    self:keep_angle()
    self.field = mt
end

-- angle register keeps the last valid value in CORDIC overflow
function ENC:keep_angle()
    if not self:overflow() then
        self.last_angle = self:angle()
    end
end

function ENC:set_fault(name, on)
    assert(name == "cof", "as5048b: unknown fault " .. tostring(name))
    self:keep_angle()
    self.faults[name] = on and true or nil
end

function ENC:raw_angle()
    local v = math.floor(self:position() * 16384 / 360 + 0.5)
    if self.noise > 0 then
        v = v + math.random(-self.noise, self.noise)
    end
    return v % 16384
end

function ENC:angle()
    return (self:raw_angle() - self.zero_pos) % 16384
end

function ENC:zero()
    return self.zero_pos
end

function ENC:otp()
    return { zero = self.otp_zero, address = self.otp_addr, burned = self.burned }
end

function ENC:address_of(reg)
    return (((reg & 0x1F) ~ 0x10) << 2) | self.pins
end

function ENC:address()
    return self.bus_addr
end

function ENC:power_cycle()
    self:load_otp()
    self.prog = 0
    self.prog_enabled = false
    self.last_angle = 0
    self:move()
end

function ENC:agc()
    local a = math.floor((70 - self.field) * 255 / 40 + 0.5)
    return math.max(0, math.min(255, a))
end

function ENC:magnitude()
    local f = self.field
    local m = MAG_NOMINAL
    if f > 70 then
        m = MAG_NOMINAL * f / 70
    elseif f < 30 then
        m = MAG_NOMINAL * f / 30
    end
    return math.max(0, math.min(0x3FFF, math.floor(m + 0.5)))
end

function ENC:diagnostics()
    local agc = self:agc()
    local v = 0x01 -- OCF
    if self:overflow() then
        v = v | 0x02
    end
    if agc == 0 then
        v = v | 0x04
    elseif agc == 255 then
        v = v | 0x08
    end
    return v
end

-- registers -------------------------------------------------------------------
function ENC:reg_read(r)
    local s = self.sample
    if r == 0x03 then
        return self.prog
    elseif r == 0x15 then
        return self.addr_reg
    elseif r == 0x16 then
        return (self.zero_pos >> 6) & 0xFF
    elseif r == 0x17 then
        return self.zero_pos & 0x3F
    elseif r == 0xFA then
        return s.agc
    elseif r == 0xFB then
        return s.diag
    elseif r == 0xFC then
        return (s.mag >> 6) & 0xFF
    elseif r == 0xFD then
        return s.mag & 0x3F
    elseif r == 0xFE then
        return (s.angle >> 6) & 0xFF
    elseif r == 0xFF then
        return s.angle & 0x3F
    end
    return 0
end

function ENC:reg_write(r, v)
    if r == 0x03 then
        self:program(v)
    elseif r == 0x15 then
        self.addr_reg = v & 0x1F
        self.addr_changed = true
    elseif r == 0x16 then
        self.zero_pos = (v << 6) | (self.zero_pos & 0x3F)
    elseif r == 0x17 then
        self.zero_pos = (self.zero_pos & 0x3FC0) | (v & 0x3F)
    end
end

function ENC:program(v)
    if v & 0x01 ~= 0 then
        self.prog_enabled = true
    end
    if v & 0x08 ~= 0 then
        if not self.prog_enabled then
            print("as5048b: burn without programming enable ignored")
        elseif self.burned then
            print("as5048b: OTP is already programmed (burn ignored)")
        else
            self.otp_zero = self.zero_pos
            self.otp_addr = self.addr_reg
            self.burned = true
        end
    end
    if v & 0x40 ~= 0 then
        self:load_otp()
        self.addr_changed = true
    end
    self.prog = v & 0x49
end

-- bus interface ---------------------------------------------------------------
function ENC:select(read)
    self.first = not read
    if read then
        local cof = self:overflow()
        self.sample = {
            angle = cof and self.last_angle or self:angle(),
            mag = cof and 0 or self:magnitude(),
            agc = self:agc(),
            diag = self:diagnostics(),
        }
    end
    return true
end

function ENC:write(byte)
    if self.first then
        self.ptr = byte
        self.first = false
    else
        self:reg_write(self.ptr, byte)
        self.ptr = (self.ptr + 1) & 0xFF
    end
    return true
end

function ENC:read()
    local v = self:reg_read(self.ptr)
    self.ptr = (self.ptr + 1) & 0xFF
    return v
end

function ENC:stop()
    if self.addr_changed then
        self.addr_changed = false
        self:move()
    end
end

-- attach at address of the register 21 (after its change)
function ENC:move()
    if not self.bus then
        return
    end
    local new = self:address_of(self.addr_reg)
    if new == self.bus_addr then
        return
    end
    local other = i2c.device(self.bus, new)
    if other ~= nil and other ~= self then
        print(string.format("as5048b: address 0x%02X of %s is used by other device (not changed)", new, self.bus))
        return
    end
    i2c.detach(self.bus, self.bus_addr)
    i2c.attach(self.bus, new, self)
    self.bus_addr = new
end

function ENC:attach(bus, address)
    if address == nil then
        address = self:address_of(self.otp_addr)
    end
    assert(math.type(address) == "integer" and address >= 0 and address <= 0x7F, "as5048b: invalid address")
    self.pins = address & 3
    self.otp_addr = ((address >> 2) & 0x1F) ~ 0x10
    if self.otp_addr ~= 0 then
        self.burned = true
    end
    self.addr_reg = self.otp_addr
    self.bus = bus
    self.bus_addr = address
    i2c.attach(bus, address, self)
    return self
end

return M
