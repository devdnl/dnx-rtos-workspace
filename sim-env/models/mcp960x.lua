--[[----------------------------------------------------------------------------
  MCP960x thermocouple EMF to temperature converter model (Microchip): MCP9600,
  MCP9601 (open and short circuit detection) and MCP96L00/L01, MCP96RL00/RL01
  (the same registers, other accuracy).

  Usage:
    local mcp960x = require("models.mcp960x")
    local tc = mcp960x.new{type = "mcp9601", hot = 250, cold = 22,
                           alerts = {"PE5", "PE6"}}:attach("I2C:1", 0x67)
    tc:set_temperature(300)                     -- hot junction (thermocouple)
    tc:set_cold(25)                             -- cold junction (the chip)
    tc:set_fault("open")                        -- MCP9601: thermocouple open
    print(tc:th(), tc:tc(), tc:delta(), tc:raw(), tc:status())

  Options of new():
    type        "mcp9600" (default), "mcp9601", "mcp96l00", "mcp96l01",
                "mcp96rl00", "mcp96rl01"
    hot         temperature of the hot junction (thermocouple), default 25 C
    cold        temperature of the cold junction (ambient), default 25 C
    alerts      pins of the outputs ALERT1..ALERT4 (inputs of the system),
                e.g. {"PE5", nil, "PE7"}, optional
    timing      conversion times of the chip (default true): ADC 320/80/20/
                5 ms (18/16/14/12 bits), cold junction 250/63 ms (0.0625/
                0.25 C); false: conversions are finished immediately (at
                each transfer and change of temperature)
    revision    revision byte of the device ID register (default 0x10)

  Address: 0x60..0x67 (ADDR pin).

  The model converts the temperatures as the chip: EMF of the thermocouple
  E(hot) - E(cold) (NIST ITS-90 reference functions of the selected type) is
  digitized by the ADC (2/8/32/128 uV per LSB), the cold junction temperature
  is measured with its resolution, TH = T(EMF + E(TC)) (inverse reference
  function) and TD (junctions temperature delta) = T(EMF), so the resolution
  of the ADC is visible in the temperatures. TH is filtered by the digital
  filter Y = k * X + (1 - k) * Y', k = 1 / (2^n + 1) (n: filter coefficient
  1..7, 0: off, write of the sensor configuration resets the filter).

  Registers (pointer byte; reads continue with the next register when the
  last byte of a register is acknowledged, writes: one register):
    00 TH hot junction temperature (16-bit, 0.0625 C, two's complement)
    01 TD junctions temperature delta (16-bit)
    02 TC cold junction temperature (16-bit, 0.0625 or 0.25 C)
    03 raw ADC data (24-bit two's complement, EMF / LSB of the resolution)
    04 STATUS: 7 burst complete, 6 TH update (both cleared by write of 0),
       5 short circuit (MCP9601), 4 input range (EMF, i.e. TD, out of the range
       of the thermocouple type or ADC overflow: TH and TD are not updated; TH
       out of the range: TH is not updated; MCP9601 also open circuit), 3..0
       alert 4..1 status
    05 thermocouple sensor configuration: 6..4 type (K, J, T, N, S, E, B, R),
       2..0 filter coefficient
    06 device configuration: 7 cold junction resolution (0.0625 / 0.25 C),
       6..5 ADC resolution (18, 16, 14, 12 bits), 4..2 burst samples (1, 2,
       4 .. 128), 1..0 mode (00 normal, 01 shutdown, 10 burst: the samples,
       then burst complete and shutdown, write of 10 starts a new burst; 11
       no change of the mode)
    07 reserved (reads 0)
    08..0B alert 1..4 configuration: 7 interrupt clear (write 1, reads 0),
       4 monitor TC (1) or TH (0), 3 falling (1) or rising (0), 2 active high
       (1) or low (0), 1 interrupt (1) or comparator (0) mode, 0 enable
    0C..0F alert 1..4 hysteresis (1 C, 0..255)
    10..13 alert 1..4 limit (16-bit, 0.25 C, bits 1..0 read 0)
    20 device ID (0x40 MCP9600/L00/RL00, 0x41 MCP9601/L01/RL01), revision
  Alert in comparator mode: rising: active when T >= limit, inactive when
  T <= limit - hysteresis (falling: T <= limit, T >= limit + hysteresis). In
  interrupt mode the output is activated when T reaches the limit (then the
  limit -/+ hysteresis, alternately) and stays active until interrupt clear.
  Ranges of types (input range flag): K -200..1372, J -150..1200, T -200..
  400, N -150..1300, E -200..1000, S, R 250..1664, B 1000..1800 C.

  Methods:
    tc:attach(bus, address)
    tc:set_temperature(hot [, cold]), tc:set_cold(cold)
    tc:hot(), tc:cold()           temperatures set by the board
    tc:th(), tc:tc(), tc:delta()  registers in C
    tc:raw()                      raw ADC data (signed)
    tc:status(), tc:register(ptr) registers
    tc:alert(n)                   state of alert n (true: active)
    tc:conversions()              number of finished TH conversions
    tc:set_fault(name)            MCP9601: "open" (thermocouple open),
                                  "short" (short to VDD or GND), nil: none
    mcp960x.emf(type, t)          EMF of thermocouple type ("K"...) in mV
    mcp960x.temperature(type, mv) inverse reference function (nil: out of
                                  the range of the function)
------------------------------------------------------------------------------]]

local M = {}

local DEV = {}
DEV.__index = DEV

-- NIST ITS-90 thermocouple reference functions (NIST SRD 60, public domain):
-- E(t) in mV, t in C, ranges {t_low, t_high, {c0, c1, ...} [, {a0, a1, a2}]},
-- type K adds a0 * exp(a1 * (t - a2)^2) for t > 0
local NIST = {
    B = {
        {
            0,
            630.615,
            {
                0.000000000000e+00,
                -0.246508183460e-03,
                0.590404211710e-05,
                -0.132579316360e-08,
                0.156682919010e-11,
                -0.169445292400e-14,
                0.629903470940e-18,
            },
        },
        {
            630.615,
            1820,
            {
                -0.389381686210e+01,
                0.285717474700e-01,
                -0.848851047850e-04,
                0.157852801640e-06,
                -0.168353448640e-09,
                0.111097940130e-12,
                -0.445154310330e-16,
                0.989756408210e-20,
                -0.937913302890e-24,
            },
        },
    },
    E = {
        {
            -270,
            0,
            {
                0.000000000000e+00,
                0.586655087080e-01,
                0.454109771240e-04,
                -0.779980486860e-06,
                -0.258001608430e-07,
                -0.594525830570e-09,
                -0.932140586670e-11,
                -0.102876055340e-12,
                -0.803701236210e-15,
                -0.439794973910e-17,
                -0.164147763550e-19,
                -0.396736195160e-22,
                -0.558273287210e-25,
                -0.346578420130e-28,
            },
        },
        {
            0,
            1000,
            {
                0.000000000000e+00,
                0.586655087100e-01,
                0.450322755820e-04,
                0.289084072120e-07,
                -0.330568966520e-09,
                0.650244032700e-12,
                -0.191974955040e-15,
                -0.125366004970e-17,
                0.214892175690e-20,
                -0.143880417820e-23,
                0.359608994810e-27,
            },
        },
    },
    J = {
        {
            -210,
            760,
            {
                0.000000000000e+00,
                0.503811878150e-01,
                0.304758369300e-04,
                -0.856810657200e-07,
                0.132281952950e-09,
                -0.170529583370e-12,
                0.209480906970e-15,
                -0.125383953360e-18,
                0.156317256970e-22,
            },
        },
        {
            760,
            1200,
            {
                0.296456256810e+03,
                -0.149761277860e+01,
                0.317871039240e-02,
                -0.318476867010e-05,
                0.157208190040e-08,
                -0.306913690560e-12,
            },
        },
    },
    K = {
        {
            -270,
            0,
            {
                0.000000000000e+00,
                0.394501280250e-01,
                0.236223735980e-04,
                -0.328589067840e-06,
                -0.499048287770e-08,
                -0.675090591730e-10,
                -0.574103274280e-12,
                -0.310888728940e-14,
                -0.104516093650e-16,
                -0.198892668780e-19,
                -0.163226974860e-22,
            },
        },
        {
            0,
            1372,
            {
                -0.176004136860e-01,
                0.389212049750e-01,
                0.185587700320e-04,
                -0.994575928740e-07,
                0.318409457190e-09,
                -0.560728448890e-12,
                0.560750590590e-15,
                -0.320207200030e-18,
                0.971511471520e-22,
                -0.121047212750e-25,
            },
            { 0.118597600000e+00, -0.118343200000e-03, 0.126968600000e+03 },
        },
    },
    N = {
        {
            -270,
            0,
            {
                0.000000000000e+00,
                0.261591059620e-01,
                0.109574842280e-04,
                -0.938411115540e-07,
                -0.464120397590e-10,
                -0.263033577160e-11,
                -0.226534380030e-13,
                -0.760893007910e-16,
                -0.934196678350e-19,
            },
        },
        {
            0,
            1300,
            {
                0.000000000000e+00,
                0.259293946010e-01,
                0.157101418800e-04,
                0.438256272370e-07,
                -0.252611697940e-09,
                0.643118193390e-12,
                -0.100634715190e-14,
                0.997453389920e-18,
                -0.608632456070e-21,
                0.208492293390e-24,
                -0.306821961510e-28,
            },
        },
    },
    R = {
        {
            -50,
            1064.18,
            {
                0.000000000000e+00,
                0.528961729765e-02,
                0.139166589782e-04,
                -0.238855693017e-07,
                0.356916001063e-10,
                -0.462347666298e-13,
                0.500777441034e-16,
                -0.373105886191e-19,
                0.157716482367e-22,
                -0.281038625251e-26,
            },
        },
        {
            1064.18,
            1664.5,
            {
                0.295157925316e+01,
                -0.252061251332e-02,
                0.159564501865e-04,
                -0.764085947576e-08,
                0.205305291024e-11,
                -0.293359668173e-15,
            },
        },
        {
            1664.5,
            1768.1,
            { 0.152232118209e+03, -0.268819888545e+00, 0.171280280471e-03, -0.345895706453e-07, -0.934633971046e-14 },
        },
    },
    S = {
        {
            -50,
            1064.18,
            {
                0.000000000000e+00,
                0.540313308631e-02,
                0.125934289740e-04,
                -0.232477968689e-07,
                0.322028823036e-10,
                -0.331465196389e-13,
                0.255744251786e-16,
                -0.125068871393e-19,
                0.271443176145e-23,
            },
        },
        {
            1064.18,
            1664.5,
            { 0.132900444085e+01, 0.334509311344e-02, 0.654805192818e-05, -0.164856259209e-08, 0.129989605174e-13 },
        },
        {
            1664.5,
            1768.1,
            { 0.146628232636e+03, -0.258430516752e+00, 0.163693574641e-03, -0.330439046987e-07, -0.943223690612e-14 },
        },
    },
    T = {
        {
            -270,
            0,
            {
                0.000000000000e+00,
                0.387481063640e-01,
                0.441944343470e-04,
                0.118443231050e-06,
                0.200329735540e-07,
                0.901380195590e-09,
                0.226511565930e-10,
                0.360711542050e-12,
                0.384939398830e-14,
                0.282135219250e-16,
                0.142515947790e-18,
                0.487686622860e-21,
                0.107955392700e-23,
                0.139450270620e-26,
                0.797951539270e-30,
            },
        },
        {
            0,
            400,
            {
                0.000000000000e+00,
                0.387481063640e-01,
                0.332922278800e-04,
                0.206182434040e-06,
                -0.218822568460e-08,
                0.109968809280e-10,
                -0.308157587720e-13,
                0.454791352900e-16,
                -0.275129016730e-19,
            },
        },
    },
}

local TYPE_NAMES = { [0] = "K", "J", "T", "N", "S", "E", "B", "R" }

-- ranges of the chip (input range flag)
local RANGES = {
    K = { -200, 1372 },
    J = { -150, 1200 },
    T = { -200, 400 },
    N = { -150, 1300 },
    E = { -200, 1000 },
    S = { 250, 1664 },
    R = { 250, 1664 },
    B = { 1000, 1800 },
}

local CHIPS = {
    mcp9600 = { id = 0x40 },
    mcp96l00 = { id = 0x40 },
    mcp96rl00 = { id = 0x40 },
    mcp9601 = { id = 0x41, detect = true },
    mcp96l01 = { id = 0x41, detect = true },
    mcp96rl01 = { id = 0x41, detect = true },
}

local ADC_LSB = { [0] = 2, 8, 32, 128 } -- uV
local ADC_BITS = { [0] = 18, 16, 14, 12 }
local ADC_TIME = { [0] = 320, 80, 20, 5 } -- ms
local CJ_TIME = { [0] = 250, 63 } -- ms

-- register sizes (bytes), not listed: 1 byte, reads 0
local SIZES = {
    [0x00] = 2,
    [0x01] = 2,
    [0x02] = 2,
    [0x03] = 3,
    [0x10] = 2,
    [0x11] = 2,
    [0x12] = 2,
    [0x13] = 2,
    [0x20] = 2,
}

local function emf(tc, t)
    local tab = assert(NIST[tc], "mcp960x: unknown thermocouple type " .. tostring(tc))
    local r = tab[#tab]
    for _, seg in ipairs(tab) do
        if t <= seg[2] then
            r = seg
            break
        end
    end
    local c = r[3]
    local e = 0
    for i = #c, 1, -1 do
        e = e * t + c[i]
    end
    if r[4] then
        local a = r[4]
        e = e + a[1] * math.exp(a[2] * (t - a[3]) ^ 2)
    end
    return e
end

-- inverse of the reference function (bisection, the functions are monotonic in
-- their ranges, type B above 42 C), nil: EMF out of the range of the function
local function temperature(tc, mv)
    local tab = assert(NIST[tc], "mcp960x: unknown thermocouple type " .. tostring(tc))
    local lo, hi = tab[1][1], tab[#tab][2]
    if tc == "B" then
        lo = 42
    end
    if mv < emf(tc, lo) or mv > emf(tc, hi) then
        return nil
    end
    for _ = 1, 50 do
        local mid = (lo + hi) / 2
        if emf(tc, mid) < mv then
            lo = mid
        else
            hi = mid
        end
    end
    return (lo + hi) / 2
end

M.emf = emf
M.temperature = temperature

local function to_reg16(c)
    local v = math.floor(c * 16 + 0.5)
    v = math.max(-32768, math.min(32767, v))
    return v & 0xFFFF
end

local function from_reg16(r)
    if r & 0x8000 ~= 0 then
        r = r - 0x10000
    end
    return r / 16
end

function M.new(opts)
    opts = opts or {}
    local d = setmetatable({}, DEV)
    d.type = string.lower(opts.type or "mcp9600")
    d.chip = assert(CHIPS[d.type], "mcp960x: unknown type " .. tostring(opts.type))
    d.thot = opts.hot or 25
    d.tcold = opts.cold or 25
    d.alert_pins = opts.alerts or {}
    d.timing = opts.timing ~= false
    d.revision = opts.revision or 0x10
    d.regs = {
        th = 0,
        td = 0,
        tc = 0,
        raw = 0,
        status = 0,
        sensor = 0,
        device = 0,
        acfg = { 0, 0, 0, 0 },
        hyst = { 0, 0, 0, 0 },
        limit = { 0, 0, 0, 0 },
    }
    d.alert_state = { false, false, false, false }
    d.armed = { false, false, false, false } -- interrupt mode: waiting for return
    d.nconv = 0
    d.mode = "normal"
    d.ptr = 0
    d.filter = nil
    for n = 1, 4 do
        d:drive_alert(n)
    end
    d:start()
    return d
end

-- host interface --------------------------------------------------------------
function DEV:set_temperature(hot, cold)
    self.thot = hot
    if cold then
        self.tcold = cold
    end
    if not self.timing then
        self:convert(true)
    end
end

function DEV:set_cold(cold)
    self.tcold = cold
    if not self.timing then
        self:convert(true)
    end
end

function DEV:hot()
    return self.thot
end

function DEV:cold()
    return self.tcold
end

function DEV:th()
    return from_reg16(self.regs.th)
end

function DEV:tc()
    return from_reg16(self.regs.tc)
end

function DEV:delta()
    return from_reg16(self.regs.td)
end

function DEV:raw()
    local r = self.regs.raw
    return (r & 0x800000 ~= 0) and (r - 0x1000000) or r
end

function DEV:status()
    return self.regs.status
end

function DEV:alert(n)
    return self.alert_state[n]
end

function DEV:conversions()
    return self.nconv
end

function DEV:set_fault(name)
    assert(self.chip.detect, "mcp960x: " .. self.type .. " does not detect open/short circuit")
    assert(name == nil or name == "open" or name == "short", "mcp960x: unknown fault " .. tostring(name))
    self.fault = name
    if not self.timing then
        self:convert(true)
    end
end

-- conversions -----------------------------------------------------------------
function DEV:tc_type()
    return TYPE_NAMES[(self.regs.sensor >> 4) & 7]
end

function DEV:adc_res()
    return (self.regs.device >> 5) & 3
end

function DEV:cj_res()
    return (self.regs.device >> 7) & 1
end

-- cold junction conversion
function DEV:convert_cold()
    local step = self:cj_res() == 1 and 0.25 or 0.0625
    local t = math.floor(self.tcold / step + 0.5) * step
    self.regs.tc = to_reg16(t)
end

-- hot junction conversion (ADC), alerts
function DEV:convert(with_cold)
    if with_cold then
        self:convert_cold()
    end
    local tc = self:tc_type()
    local res = self:adc_res()
    local lsb = ADC_LSB[res]
    local max = (1 << (ADC_BITS[res] - 1)) - 1
    local tcold = from_reg16(self.regs.tc)
    local uv = (emf(tc, self.thot) - emf(tc, self.tcold)) * 1000
    local code = math.floor(uv / lsb + 0.5)
    local overflow = code > max or code < -max - 1
    code = math.max(-max - 1, math.min(max, code))
    local st = self.regs.status & 0xC0
    if self.fault == "open" then
        st = st | 0x10
    elseif self.fault == "short" then
        st = st | 0x20
    else
        self.regs.raw = code & 0xFFFFFF
        local mv = code * lsb / 1000
        local range = RANGES[tc]
        local td = not overflow and temperature(tc, mv)
        if not td or td < range[1] or td > range[2] then
            st = st | 0x10 -- EMF out of the range: TH and TD are not updated
        else
            self.regs.td = to_reg16(td)
            local th = temperature(tc, mv + emf(tc, tcold))
            if not th or th < range[1] or th > range[2] then
                st = st | 0x10
            else
                local n = self.regs.sensor & 7
                if n > 0 and self.filter then
                    local k = 1 / ((1 << n) + 1)
                    th = k * th + (1 - k) * self.filter
                end
                self.filter = th
                self.regs.th = to_reg16(th)
            end
        end
    end
    self.regs.status = st | 0x40 -- TH update
    self.nconv = self.nconv + 1
    self:check_alerts()
end

function DEV:check_alerts()
    local st = self.regs.status & 0xF0
    for n = 1, 4 do
        local cfg = self.regs.acfg[n]
        local active = false
        if cfg & 0x01 ~= 0 then
            local t = (cfg & 0x10 ~= 0) and from_reg16(self.regs.tc) or from_reg16(self.regs.th)
            local limit = from_reg16(self.regs.limit[n] & 0xFFFC)
            local hyst = self.regs.hyst[n]
            local falling = cfg & 0x08 ~= 0
            local reached = (not falling and t >= limit) or (falling and t <= limit)
            local back = (not falling and t <= limit - hyst) or (falling and t >= limit + hyst)
            if cfg & 0x02 == 0 then -- comparator
                active = self.alert_state[n]
                if reached then
                    active = true
                elseif back then
                    active = false
                end
            else -- interrupt: active until interrupt clear
                active = self.alert_state[n]
                if not self.armed[n] and reached then
                    active, self.armed[n] = true, true
                elseif self.armed[n] and back then
                    active, self.armed[n] = true, false
                end
            end
        else
            self.armed[n] = false
        end
        self.alert_state[n] = active
        if active then
            st = st | (1 << (n - 1))
        end
        self:drive_alert(n)
    end
    self.regs.status = st
end

function DEV:drive_alert(n)
    local pin = self.alert_pins[n]
    if pin then
        local high = self.regs.acfg[n] & 0x04 ~= 0
        gpio.set(pin, self.alert_state[n] == high)
    end
end

-- operating mode and timers
function DEV:start()
    if self.timer then
        self.timer:stop()
        self.timer = nil
    end
    if self.cj_timer then
        self.cj_timer:stop()
        self.cj_timer = nil
    end
    local mode = self.regs.device & 3
    if mode == 1 then
        self.mode = "shutdown"
        return
    elseif mode == 2 then
        self.mode = "burst"
        self.burst_left = 1 << ((self.regs.device >> 2) & 7)
    else
        self.mode = "normal"
    end
    if not self.timing then
        return
    end
    self.timer = host.timer(ADC_TIME[self:adc_res()], function()
        self:tick()
    end, true)
    self.cj_timer = host.timer(CJ_TIME[self:cj_res()], function()
        self:convert_cold()
    end, true)
    self.cold_valid = false
end

function DEV:tick()
    if self.mode == "shutdown" then
        return
    end
    self:convert(not self.cold_valid)
    self.cold_valid = true
    if self.mode == "burst" then
        self.burst_left = self.burst_left - 1
        if self.burst_left <= 0 then
            self:burst_done()
        end
    end
end

function DEV:burst_done()
    self.regs.status = self.regs.status | 0x80
    self.mode = "shutdown"
    if self.timer then
        self.timer:stop()
        self.timer = nil
    end
    if self.cj_timer then
        self.cj_timer:stop()
        self.cj_timer = nil
    end
end

-- conversions without timing: at each transfer
function DEV:sync()
    if self.timing or self.mode == "shutdown" then
        return
    end
    if self.mode == "burst" then
        for _ = 1, self.burst_left do
            self:convert(true)
        end
        self:burst_done()
    else
        self:convert(true)
    end
end

-- registers -------------------------------------------------------------------
function DEV:register(ptr)
    local r = self.regs
    if ptr == 0x00 then
        return r.th
    elseif ptr == 0x01 then
        return r.td
    elseif ptr == 0x02 then
        return r.tc
    elseif ptr == 0x03 then
        return r.raw
    elseif ptr == 0x04 then
        return r.status
    elseif ptr == 0x05 then
        return r.sensor
    elseif ptr == 0x06 then
        return r.device
    elseif ptr >= 0x08 and ptr <= 0x0B then
        return r.acfg[ptr - 0x07] & 0x7F
    elseif ptr >= 0x0C and ptr <= 0x0F then
        return r.hyst[ptr - 0x0B]
    elseif ptr >= 0x10 and ptr <= 0x13 then
        return r.limit[ptr - 0x0F] & 0xFFFC
    elseif ptr == 0x20 then
        return (self.chip.id << 8) | self.revision
    end
    return 0
end

function DEV:write_register(ptr, v)
    local r = self.regs
    if ptr == 0x04 then
        -- burst complete and TH update are cleared by 0, other bits read only
        r.status = r.status & (v | 0x3F)
    elseif ptr == 0x05 then
        r.sensor = v & 0x77
        self.filter = nil
    elseif ptr == 0x06 then
        local old = r.device
        local keep = v & 3 == 3 -- 11: mode is not changed
        if keep then
            v = (v & 0xFC) | (old & 3)
        end
        r.device = v
        local burst = (v & 3) == 2 and not keep
        local resolution = (v & 0xE0) ~= (old & 0xE0) and not (keep and self.mode == "shutdown")
        if burst or (v & 3) ~= (old & 3) or resolution then
            self:start()
        end
    elseif ptr >= 0x08 and ptr <= 0x0B then
        local n = ptr - 0x07
        if v & 0x80 ~= 0 and r.acfg[n] & 0x02 ~= 0 then
            self.alert_state[n] = false -- interrupt clear
        end
        if v & 0x01 == 0 then
            self.alert_state[n] = false
        end
        r.acfg[n] = v & 0x1F
        self:check_alerts()
    elseif ptr >= 0x0C and ptr <= 0x0F then
        r.hyst[ptr - 0x0B] = v & 0xFF
    elseif ptr >= 0x10 and ptr <= 0x13 then
        r.limit[ptr - 0x0F] = v & 0xFFFC
    end
end

-- bus interface ---------------------------------------------------------------
function DEV:select(read)
    self:sync()
    self.first = not read
    self.wdata = {}
    self.rbuf = nil
    return true
end

function DEV:write(byte)
    if self.first then
        self.ptr = byte
        self.first = false
    else
        table.insert(self.wdata, byte)
    end
    return true
end

function DEV:read(last)
    if not self.rbuf then
        local size = SIZES[self.ptr] or 1
        local v = self:register(self.ptr)
        self.rbuf = {}
        for i = size - 1, 0, -1 do
            self.rbuf[#self.rbuf + 1] = (v >> (8 * i)) & 0xFF
        end
        self.rpos = 1
    end
    local b = self.rbuf[self.rpos]
    self.rpos = self.rpos + 1
    if self.rpos > #self.rbuf then
        self.rbuf = nil
        if not last then
            self.ptr = (self.ptr + 1) & 0xFF -- acknowledged: next register
        end
    end
    return b
end

function DEV:stop()
    local size = SIZES[self.ptr] or 1
    local w = self.wdata
    if w and #w >= size then
        local v = 0
        for i = 1, size do
            v = (v << 8) | w[i]
        end
        self:write_register(self.ptr, v)
    end
    self.wdata = nil
end

function DEV:attach(bus, address)
    if math.type(address) ~= "integer" or address < 0x60 or address > 0x67 then
        error(string.format("mcp960x: invalid address %s (0x60..0x67)", tostring(address)), 2)
    end
    i2c.attach(bus, address, self)
    return self
end

return M
