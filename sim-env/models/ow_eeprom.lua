--[[----------------------------------------------------------------------------
  1-Wire EEPROM model: DS2431 (128 bytes), DS2433/DS24B33 (512 bytes) and
  DS28EC20 (2560 bytes).

  Usage:
    local ow_eeprom = require("models.ow_eeprom")
    local m = ow_eeprom.new{type = "ds2431", serial = 0x12AB}:attach(bus)
    m:write(0, "data")                  -- memory content (host side)
    print(m:read(0, 4))
    m:protect(1, "write")               -- DS2431, DS28EC20: page protection

  Options of new():
    type          "ds2431" (default, family 2D), "ds2433" (family 23),
                  "ds28ec20" (family 43)
    serial        48-bit serial number (default: next number of module)
    data          initial content of memory (string, rest is 0xFF)
    spu           programming needs strong pull-up of master (default
                  true), without it the copy fails and a warning is printed
    timing        programming time 10 ms (DS2433: 5 ms, default true),
                  false: finished at the end of strong pull-up

  Memory: data memory followed by registers (DS2431: 0x80..0x8F, protection
  of pages 0..3 at 0x80..0x83; DS28EC20: 0xA00..0xA1F, protection of
  blocks of 8 pages at 0xA00..0xA09; DS2433: no registers). Protection byte
  55h: page is write protected, AAh: EPROM mode (bits are changed only from
  1 to 0), programmed protection byte is not changed any more.

  ROM commands: SEARCH ROM (F0), ALARM SEARCH (EC, device does not respond),
  READ ROM (33), MATCH ROM (55), SKIP ROM (CC). Memory commands: WRITE
  SCRATCHPAD (0F: TA1, TA2, data from offset T of scratchpad, inverted CRC16
  after the last byte of scratchpad (not DS2433)), READ SCRATCHPAD (AA:
  TA1, TA2, E/S, data from offset T to the end of scratchpad (DS2433: to
  E), inverted CRC16 (not DS2433)), COPY SCRATCHPAD (55: TA1, TA2, E/S must
  match, programming, then alternating 1 and 0), READ MEMORY (F0: TA1, TA2,
  data to the end of memory, then 1s).

  Methods:
    m:attach(bus), m:detach()
    m:read(addr, len)          memory content (string)
    m:write(addr, str)         set memory content
    m:protect(page, mode)      protection of page (block of DS28EC20):
                               "write", "eprom", nil (none)
    m:rom(), m:rom_string()
    m:copies()                 number of programmed rows
------------------------------------------------------------------------------]]

local M = {}

local DEV = {}
DEV.__index = DEV

local next_serial = 1

local TYPES = {
    ds2431 = { family = 0x2D, size = 128, regs = 16, sp = 8, crc = true, prog = 10, prot = { base = 0x80, pages = 1 } },
    ds2433 = { family = 0x23, size = 512, regs = 0, sp = 32, crc = false, prog = 5 },
    ds28ec20 = {
        family = 0x43,
        size = 2560,
        regs = 32,
        sp = 32,
        crc = true,
        prog = 10,
        prot = { base = 0xA00, pages = 8 },
    },
}

local PAGE = 32

local function crc8(bytes, n)
    local crc = 0
    for i = 1, n or #bytes do
        local b = bytes[i]
        for _ = 1, 8 do
            local mix = (crc ~ b) & 1
            crc = crc >> 1
            if mix ~= 0 then
                crc = crc ~ 0x8C
            end
            b = b >> 1
        end
    end
    return crc
end

local function crc16(bytes)
    local crc = 0
    for _, b in ipairs(bytes) do
        crc = crc ~ b
        for _ = 1, 8 do
            if crc & 1 ~= 0 then
                crc = (crc >> 1) ~ 0xA001
            else
                crc = crc >> 1
            end
        end
    end
    return crc
end

function M.new(opts)
    opts = opts or {}
    local d = setmetatable({}, DEV)
    d.type = opts.type or "ds2431"
    d.t = assert(TYPES[d.type], "ow_eeprom: unknown type " .. tostring(opts.type))

    local serial = opts.serial
    if serial == nil then
        serial = next_serial
        next_serial = next_serial + 1
    end
    d.rom_code = { d.t.family }
    for i = 0, 5 do
        d.rom_code[i + 2] = (serial >> (8 * i)) & 0xFF
    end
    d.rom_code[8] = crc8(d.rom_code, 7)

    d.total = d.t.size + d.t.regs
    d.mem = {}
    for i = 0, d.total - 1 do
        d.mem[i] = (i < d.t.size) and 0xFF or 0x00
    end
    if opts.data then
        d:write(0, opts.data)
    end

    d.spu = opts.spu ~= false
    d.timing = opts.timing ~= false
    d.scratch = {}
    for i = 0, d.t.sp - 1 do
        d.scratch[i] = 0xFF
    end
    d.ta = 0
    d.es = 0
    d.ncopies = 0
    d.co = nil
    d.drive = 1
    return d
end

-- host interface --------------------------------------------------------------
function DEV:attach(bus)
    if type(bus) == "table" and bus.ow then
        bus = bus.ow
    end
    assert(type(bus) == "table" and bus.add, "ow_eeprom: 1-Wire bus expected")
    if self.bus then
        self.bus:remove(self)
    end
    self.bus = bus
    bus:add(self)
    self.co = nil
    return self
end

function DEV:detach()
    if self.bus then
        self.bus:remove(self)
        self.bus = nil
    end
    self.co = nil
    self.busy = nil
end

function DEV:read(addr, len)
    local t = {}
    for i = addr, addr + len - 1 do
        t[#t + 1] = string.char(self.mem[i] or 0xFF)
    end
    return table.concat(t)
end

function DEV:write(addr, str)
    for i = 1, #str do
        assert(addr + i - 1 < self.total, "ow_eeprom: address out of memory")
        self.mem[addr + i - 1] = str:byte(i)
    end
end

function DEV:protect(page, mode)
    local p = assert(self.t.prot, "ow_eeprom: " .. self.type .. " has no protection")
    local v = (mode == "write") and 0x55 or ((mode == "eprom") and 0xAA or 0x00)
    self.mem[p.base + (page // p.pages)] = v
end

function DEV:rom()
    return { table.unpack(self.rom_code) }
end

function DEV:rom_string()
    local s = string.format("%02x-", self.rom_code[1])
    for i = 7, 2, -1 do
        s = s .. string.format("%02x", self.rom_code[i])
    end
    return s
end

function DEV:copies()
    return self.ncopies
end

-- protection byte of address (nil: no protection)
function DEV:prot_of(addr)
    local p = self.t.prot
    if not p then
        return nil
    end
    if addr < self.t.size then
        return self.mem[p.base + ((addr // PAGE) // p.pages)]
    end
    -- programmed protection registers are not changed any more
    local v = self.mem[addr]
    if addr >= p.base and addr < p.base + 16 and (v == 0x55 or v == 0xAA) then
        return 0x55
    end
    return nil
end

-- programming -----------------------------------------------------------------
function DEV:now()
    return host.time_ms()
end

function DEV:update(force)
    local b = self.busy
    if not b then
        return false
    end
    local due
    if self.timing then
        due = force or self:now() >= b.done
    else
        due = force or not self.spu or b.powered
    end
    if due then
        self.busy = nil
        if self.spu and (not b.powered or b.lost) then
            print(string.format("ow_eeprom %s: copy failed, no strong pull-up", self:rom_string()))
        else
            local base = self.ta - (self.ta % self.t.sp)
            for i = self.ta % self.t.sp, self.es & 0x1F do
                local addr = base + i
                if addr < self.total then
                    local prot = self:prot_of(addr)
                    local v = self.scratch[i]
                    if prot == 0x55 then
                        v = self.mem[addr]
                    elseif prot == 0xAA then
                        v = self.mem[addr] & v
                    end
                    self.mem[addr] = v
                end
            end
            self.es = self.es | 0x80 -- AA: copy done
            self.ncopies = self.ncopies + 1
        end
    end
    return self.busy ~= nil
end

function DEV:activity()
    if self.busy and not self.timing then
        self:update(true)
    end
end

-- bit level protocol ----------------------------------------------------------
local function slot(drive)
    return coroutine.yield(drive)
end

local function rx_byte()
    local v = 0
    for i = 0, 7 do
        if slot(1) == 1 then
            v = v | (1 << i)
        end
    end
    return v
end

local function tx_byte(v)
    for i = 0, 7 do
        slot((v >> i) & 1)
    end
end

local function rom_bit(rom, n)
    return (rom[(n >> 3) + 1] >> (n & 7)) & 1
end

local function ones()
    while true do
        slot(1)
    end
end

function DEV:transaction()
    local cmd = rx_byte()

    if cmd == 0xF0 then
        local rom = self.rom_code
        for n = 0, 63 do
            local b = rom_bit(rom, n)
            slot(b)
            slot(b ~ 1)
            if slot(1) ~= b then
                return
            end
        end
    elseif cmd == 0xEC then
        return -- no alarm
    elseif cmd == 0x33 then
        for _, b in ipairs(self.rom_code) do
            tx_byte(b)
        end
    elseif cmd == 0x55 then
        local match = true
        for n = 0, 63 do
            if slot(1) ~= rom_bit(self.rom_code, n) then
                match = false
            end
        end
        if not match then
            return
        end
    elseif cmd ~= 0xCC then
        return
    end

    self:memory_command(rx_byte())
end

function DEV:memory_command(cmd)
    self:update()
    local sp = self.t.sp

    if cmd == 0x0F then -- WRITE SCRATCHPAD
        local ta1, ta2 = rx_byte(), rx_byte()
        local crc = { cmd, ta1, ta2 }
        self.ta = ta1 | (ta2 << 8)
        self.es = self.ta % sp -- E = T, AA = 0, PF = 0 (no byte yet)
        for i = self.ta % sp, sp - 1 do
            local b = rx_byte()
            self.scratch[i] = b
            self.es = i
            crc[#crc + 1] = b
        end
        if self.t.crc then
            local c = (~crc16(crc)) & 0xFFFF
            tx_byte(c & 0xFF)
            tx_byte(c >> 8)
        end
        ones()
    elseif cmd == 0xAA then -- READ SCRATCHPAD
        local out = { self.ta & 0xFF, self.ta >> 8, self.es }
        local last = self.t.crc and (sp - 1) or (self.es & 0x1F)
        for i = self.ta % sp, last do
            out[#out + 1] = self.scratch[i]
        end
        local crc = { cmd, table.unpack(out) }
        for _, b in ipairs(out) do
            tx_byte(b)
        end
        if self.t.crc then
            local c = (~crc16(crc)) & 0xFFFF
            tx_byte(c & 0xFF)
            tx_byte(c >> 8)
        end
        ones()
    elseif cmd == 0x55 then -- COPY SCRATCHPAD
        local ta1, ta2, es = rx_byte(), rx_byte(), rx_byte()
        if (ta1 | (ta2 << 8)) ~= self.ta or es ~= self.es or self.busy then
            ones()
        end
        self.busy = { done = self:now() + self.t.prog, powered = false, lost = false }
        self:update()
        -- alternating 1 and 0 at the end of programming
        local bit = 0
        while true do
            local busy = self:update()
            if busy then
                slot(1)
            else
                slot(bit)
                bit = bit ~ 1
            end
        end
    elseif cmd == 0xF0 then -- READ MEMORY
        local addr = rx_byte() | (rx_byte() << 8)
        while addr < self.total do
            tx_byte(self.mem[addr])
            addr = addr + 1
        end
        ones()
    end
end

-- device interface of the 1-Wire bus ------------------------------------------
function DEV:ow_reset(overdrive)
    self:update()
    self:activity()
    self.co = nil
    self.drive = 1
    if overdrive or (self.bus and self.bus.short) then
        return false
    end
    self.co = coroutine.create(function()
        self:transaction()
    end)
    local ok, v = coroutine.resume(self.co)
    if not ok then
        self.co = nil
        error(v)
    end
    self.drive = v
    return true
end

function DEV:ow_drive()
    return self.drive
end

function DEV:ow_sample(level)
    self:activity()
    if not self.co then
        return
    end
    local ok, v = coroutine.resume(self.co, level)
    if not ok then
        self.co = nil
        self.drive = 1
        error(v)
    end
    if coroutine.status(self.co) == "dead" then
        self.co = nil
        self.drive = 1
    else
        self.drive = v
    end
end

function DEV:ow_power(on)
    local b = self.busy
    if not b then
        return
    end
    if on then
        b.powered = true
        self:update()
    elseif self:update() then
        b.lost = true
        if not self.timing then
            self:update(true)
        end
    end
end

return M
