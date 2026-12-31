--[[----------------------------------------------------------------------------
  DRV8711 stepper motor pre-driver model (Texas Instruments): SPI registers,
  microstepping indexer (STEP/DIR pins or RSTEP bit), current of windings,
  stall detection, fault reporting.

  Usage:
    local drv8711 = require("models.drv8711")
    local drv = drv8711.new{step = "PF1", dir = "PF2", reset = "PF3",
                            sleep = "PF4", fault = "PF5", stall = "PF6",
                            rsense = 0.1}:attach("SPI:5", "PF0")
    drv:connect_bemf("ADC:1", 4)             -- BEMF pin -> ADC channel
    drv:set_bemf(2.5)                        -- back EMF of the motor (V)
    drv:on_step(function(pos) print(drv:angle()) end)
    print(drv:currents())                    -- AOUT, BOUT (A)

  Options of new():
    step, dir     STEP and DIR pins (outputs of the system), optional (no
                  DIR pin: DIR high)
    reset         RESET pin (output of the system, active high), optional
    sleep         SLEEPn pin (output of the system, low: sleep), optional
    fault         FAULTn pin (input of the system, active low), optional
    stall         STALLn/BEMFVn pin (input of the system, active low)
    rsense        sense resistor (default 0.1 Ohm)
    steps_per_rev full steps per revolution of the motor (default 200)
    vm            motor supply voltage (default 24 V)
    sdthr_lsb     stall threshold step (default 1.8 V / 256): the datasheet
                  gives no scale (SDTHR is determined experimentally), the
                  model compares BEMF / VDIV with SDTHR * sdthr_lsb

  SPI (mode 0 or 3: SDATI latched on the rising edge, phase is not modeled;
  SCS active high: attach with cs_active_high, in dnx RTOS
  cs_reverse=1): 16-bit frame, MSB first: bit 15 R/W (1: read), bits 14..12
  address, bits 11..0 data. Read: SDATO shifts out 0000 and the 12 bits of the
  register in the same frame. Write: SDATO is 0, the register is written when
  SCS goes low after exactly 16 bits (other lengths are ignored). SPI is
  ignored while RESET is active, it works in sleep. RESET does not function
  in sleep (SLEEPn low): it takes effect when SLEEPn goes high.

  Registers (power-up values): 0 CTRL C10h (11..10 DTIME, 9..8 ISGAIN 5/10/
  20/40, 7 EXSTALL, 6..3 MODE full step (71%) .. 1/256 step, 2 RSTEP (write
  1: one step, reads 0), 1 RDIR, 0 ENBL), 1 TORQUE 1FFh (10..8 SMPLTH,
  bit 10 is write only and reads 0, 7..0 TORQUE), 2 OFF 030h (8 PWMMODE, 7..0 TOFF), 3 BLANK 080h (8 ABT, 7..0
  TBLANK), 4 DECAY 110h (10..8 DECMOD, 7..0 TDECAY), 5 STALL 040h (11..10
  VDIV /32 /16 /8 /4, 9..8 SDCNT 1, 2, 4, 8 steps, 7..0 SDTHR), 6 DRIVE A59h,
  7 STATUS (7 STDLAT, 6 STD, 5 UVLO, 4 BPDF, 3 APDF, 2 BOCP, 1 AOCP, 0 OTS;
  write 0 clears a latched bit, STD is read only). Reserved bits read 0.
  Timing fields (DTIME, TOFF, TBLANK, TDECAY, DECMOD, DRIVE) and direct PWM
  mode (PWMMODE: xIN pins) are stored, not modeled.

  Indexer: 1024 states per electrical cycle (1/256 step), home state 45
  degrees (both windings 71%) after power-up and RESET. A rising edge of STEP
  or RSTEP moves to the next valid state of MODE (full step: 45 + k * 90
  degrees; after a change of MODE the next valid state of the new mode),
  forward when DIR xor RDIR is 1. Steps are accepted when ENBL is 1, the
  device is not in sleep or reset (the datasheet does not say whether STEP
  works with ENBL = 0, the model ignores it as DRV8825). AOUT current =
  ITRIP * sin(angle), BOUT = ITRIP * cos(angle), ITRIP = 2.75 V * TORQUE /
  (256 * ISGAIN * RSENSE); 0 when outputs are disabled.

  Stall detection: at each step to a zero-current state (multiples of 90
  degrees, not in full step mode) the back EMF of the motor (set_bemf) is
  sampled: BEMF / VDIV is the voltage of the BEMF pin (connect_bemf). Internal
  mode (EXSTALL = 0): below SDTHR * sdthr_lsb for SDCNT steps sets STD,
  STDLAT and STALLn low, a sample above the threshold clears STD and releases
  STALLn. External mode (EXSTALL = 1): STALLn is low from the sample (valid
  BEMF) to the next step. The SMPLTH time is not checked.

  Faults: UVLO (VM below 6.3 V, recovery above 7.5 V), OTS (set_fault("ots",
  on)), AOCP/BOCP/APDF/BPDF (set_fault("ocp_a"), "ocp_b", "pdf_a", "pdf_b":
  event, outputs are disabled until the bit is cleared). FAULTn is low while
  UVLO or overtemperature lasts or an OCP/PDF bit is set.

  Methods:
    drv:attach(bus, cs)          connect to SPI bus (CS active high)
    drv:register(addr)           register value (read view)
    drv:position()               microsteps (1/256 step) from the start
    drv:angle()                  mechanical angle of the motor (degrees)
    drv:electrical()             electrical angle of the indexer (degrees)
    drv:currents()               AOUT, BOUT current (A)
    drv:itrip()                  full scale current (A)
    drv:enabled()                outputs enabled
    drv:steps()                  number of accepted steps
    drv:set_vm(v), drv:set_bemf(v), drv:set_fault(name, on)
    drv:connect_bemf(bus, ch)    BEMF pin -> ADC channel of the system
    drv:on_step(fn)              fn(position) after each step
    drv:power_cycle()
------------------------------------------------------------------------------]]

local M = {}

local DEV = {}
DEV.__index = DEV

local DEFAULTS = { [0] = 0xC10, 0x1FF, 0x030, 0x080, 0x110, 0x040, 0xA59, 0x000 }
local READ_MASK = { [0] = 0xFFB, 0x3FF, 0x1FF, 0x1FF, 0x7FF, 0xFFF, 0xFFF, 0x0FF }
local ISGAIN = { [0] = 5, 10, 20, 40 }
local VDIV = { [0] = 32, 16, 8, 4 }
local SDCNT = { [0] = 1, 2, 4, 8 }
local CLEARABLE = 0xBF -- STATUS bits cleared by write of 0 (not STD)
local FAULT_BITS = { ots = 0x01, ocp_a = 0x02, ocp_b = 0x04, pdf_a = 0x08, pdf_b = 0x10 }
local HOME = 128 -- 45 degrees

function M.new(opts)
    opts = opts or {}
    local d = setmetatable({}, DEV)
    d.pins = {
        step = opts.step,
        dir = opts.dir,
        reset = opts.reset,
        sleep = opts.sleep,
        fault = opts.fault,
        stall = opts.stall,
    }
    d.rsense = opts.rsense or 0.1
    d.steps_per_rev = opts.steps_per_rev or 200
    d.vm = opts.vm or 24
    d.sdthr_lsb = opts.sdthr_lsb or (1.8 / 256)
    d.bemf = 0
    d.pos = 0
    d.nsteps = 0
    d.callbacks = {}
    d.mode = { [0] = true, [3] = true } -- SPI mode (phase is not modeled)
    d.uv = d.vm < 6.3
    d.ot = false
    d.asleep = d.pins.sleep ~= nil and not gpio.get(d.pins.sleep)
    d.in_reset = false
    d:reset_state()
    d:check_reset()
    if d.pins.step then
        gpio.on_change(d.pins.step, function(level)
            if level then
                d:step()
            end
        end)
    end
    if d.pins.reset then
        gpio.on_change(d.pins.reset, function()
            d:check_reset()
            d:update_pins()
        end)
    end
    if d.pins.sleep then
        gpio.on_change(d.pins.sleep, function(level)
            d.asleep = not level
            d:check_reset()
            d:update_pins()
        end)
    end
    d:update_pins()
    return d
end

-- state of RESET pin, it does not function in sleep
function DEV:check_reset()
    local active = self.pins.reset ~= nil and gpio.get(self.pins.reset) and not self.asleep
    if active and not self.in_reset then
        self:reset_state()
    end
    self.in_reset = active
end

-- registers and indexer to the power-up state
function DEV:reset_state()
    self.regs = {}
    for a = 0, 7 do
        self.regs[a] = DEFAULTS[a]
    end
    self.status = self.uv and 0x20 or 0
    self.std = false
    self.stall_cnt = 0
    self.ext_valid = false
    self.idx = HOME
end

-- host interface --------------------------------------------------------------
function DEV:register(addr)
    if addr == 7 then
        return (self.status | (self.std and 0x40 or 0)) & READ_MASK[7]
    end
    return self.regs[addr] & READ_MASK[addr]
end

function DEV:position()
    return self.pos
end

function DEV:angle()
    return self.pos / 256 * 360 / self.steps_per_rev
end

function DEV:electrical()
    return self.idx * 360 / 1024
end

function DEV:itrip()
    local ctrl, torque = self.regs[0], self.regs[1] & 0xFF
    return 2.75 * torque / (256 * ISGAIN[(ctrl >> 8) & 3] * self.rsense)
end

function DEV:enabled()
    return self.regs[0] & 1 == 1
        and not self.asleep
        and not self.in_reset
        and not self.uv
        and not self.ot
        and self.status & 0x1E == 0
end

function DEV:currents()
    if not self:enabled() then
        return 0, 0
    end
    local a = self.idx * 2 * math.pi / 1024
    local i = self:itrip()
    return i * math.sin(a), i * math.cos(a)
end

function DEV:steps()
    return self.nsteps
end

function DEV:set_vm(v)
    self.vm = v
    if v < 6.3 then
        self.uv = true
        self.status = self.status | 0x20
    elseif v > 7.5 then
        self.uv = false
    end
    self:update_pins()
end

function DEV:set_bemf(v)
    self.bemf = v
end

function DEV:set_fault(name, on)
    local bit = assert(FAULT_BITS[name], "drv8711: unknown fault " .. tostring(name))
    if name == "ots" then
        self.ot = on ~= false
        if self.ot then
            self.status = self.status | bit
        end
    elseif on ~= false then
        self.status = self.status | bit -- latched until written 0
    end
    self:update_pins()
end

function DEV:connect_bemf(bus, ch)
    self.bemf_adc = { bus, ch }
    adc.set(bus, ch, 0)
    return self
end

function DEV:on_step(fn)
    table.insert(self.callbacks, fn)
    return self
end

function DEV:power_cycle()
    self:reset_state()
    self:update_pins()
end

-- device ----------------------------------------------------------------------
function DEV:update_pins()
    if self.pins.fault then
        local fault = self.uv or self.ot or self.status & 0x1E ~= 0
        gpio.set(self.pins.fault, not fault)
    end
    if self.pins.stall then
        local active
        if self.regs[0] & 0x80 == 0 then
            active = self.std
        else
            active = self.ext_valid
        end
        gpio.set(self.pins.stall, not (active and not self.in_reset))
    end
end

-- one step of the indexer
function DEV:step()
    if self.in_reset or self.asleep or self.regs[0] & 1 == 0 then
        return
    end
    local ctrl = self.regs[0]
    local mode = (ctrl >> 3) & 0xF
    if mode > 8 then
        if not self.mode_warned then
            self.mode_warned = true
            print(string.format("drv8711: reserved MODE %d (1/256 step used)", mode))
        end
        mode = 8
    end
    local ms = mode == 0 and 256 or (256 >> mode)
    local offset = mode == 0 and HOME or 0
    local dir = true
    if self.pins.dir then
        dir = gpio.get(self.pins.dir)
    end
    local forward = dir ~= (ctrl & 2 ~= 0)
    local new
    if forward then
        new = offset + ((self.idx - offset) // ms + 1) * ms
    else
        new = offset - ((offset - self.idx) // ms + 1) * ms
    end
    self.pos = self.pos + (new - self.idx)
    self.idx = new % 1024
    self.nsteps = self.nsteps + 1
    self.ext_valid = false
    if mode ~= 0 and self.idx % 256 == 0 then
        self:sample()
    end
    self:update_pins()
    for _, fn in ipairs(self.callbacks) do
        fn(self.pos)
    end
end

-- back EMF sample at zero-current state, stall detection
function DEV:sample()
    local stall = self.regs[5]
    local v = self.bemf / VDIV[(stall >> 10) & 3]
    if self.bemf_adc then
        adc.set(self.bemf_adc[1], self.bemf_adc[2], v)
    end
    if self.regs[0] & 0x80 ~= 0 then
        self.ext_valid = true
        return
    end
    if v < (stall & 0xFF) * self.sdthr_lsb then
        self.stall_cnt = self.stall_cnt + 1
        if self.stall_cnt >= SDCNT[(stall >> 8) & 3] then
            self.std = true
            self.status = self.status | 0x80
        end
    else
        self.stall_cnt = 0
        self.std = false
    end
end

function DEV:write_register(addr, v)
    if addr == 7 then
        local clear = CLEARABLE & ~v
        if self.asleep then
            clear = clear & ~0x20 -- UVLO is not cleared in sleep
        end
        self.status = self.status & ~clear
        if self.uv then
            self.status = self.status | 0x20
        end
        if self.ot then
            self.status = self.status | 0x01
        end
    else
        self.regs[addr] = v & 0xFFF
        if addr == 0 then
            self.regs[0] = v & 0xFFB -- RSTEP is not stored
            if v & 4 ~= 0 then
                self:step()
            end
        end
    end
    self:update_pins()
end

-- SPI interface ---------------------------------------------------------------
function DEV:select()
    self.rx = {}
end

function DEV:transfer(byte)
    if self.in_reset then
        return 0
    end
    local rx = self.rx or {}
    self.rx = rx
    rx[#rx + 1] = byte
    if #rx == 1 then
        self.rd = byte & 0x80 ~= 0
        self.rval = self.rd and self:register((byte >> 4) & 7) or 0
        return (self.rval >> 8) & 0x0F
    elseif #rx == 2 then
        return self.rval & 0xFF
    end
    return 0
end

function DEV:deselect()
    local rx = self.rx
    self.rx = nil
    if self.in_reset or not rx or #rx == 0 then
        return
    end
    if #rx ~= 2 then
        if not self.len_warned then
            self.len_warned = true
            print(string.format("drv8711: frame of %d bits ignored (16 bits expected)", #rx * 8))
        end
        return
    end
    if rx[1] & 0x80 == 0 then
        self:write_register((rx[1] >> 4) & 7, ((rx[1] & 0x0F) << 8) | rx[2])
    end
end

function DEV:attach(bus, cs)
    spi.attach(bus, cs, self, { cs_active_high = true })
    return self
end

return M
