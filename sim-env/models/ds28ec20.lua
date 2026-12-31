--[[----------------------------------------------------------------------------
  DS28EC20 20 Kb 1-Wire EEPROM model (Analog Devices / Maxim), device of the
  1-Wire bus (models/onewire.lua, master e.g. models/ds2482.lua or
  models/onewire_uart.lua). models/ow_eeprom.lua contains a simpler model of
  the same memory (common with DS2431 and DS2433); this model implements all
  commands and flags of the DS28EC20 datasheet.

  Usage:
    local ds28ec20 = require("models.ds28ec20")
    local m = ds28ec20.new{serial = 0x0000000E0001, file = "ds28ec20.bin"}
    m:attach(ow)                         -- 1-Wire bus (or master model)
    m:write(0, "data")                   -- memory content (host side)
    m:protect(2, "write")                -- block 2 (pages 16..23) protected
    m:set_manufacturer_id(0x1234)        -- factory byte AAh, ID at 0A23h

  Options of new():
    serial      48-bit serial number (default: next number of module)
    data        initial content of the data memory (string, rest FFh)
    file        host file with the whole memory (2624 bytes: data and
                register page), loaded at start, saved after copies (delayed)
                and at simulator exit
    timing      programming time tPROG 10 ms (default true), false: copy is
                finished at the next time slot
    spu         programming needs strong pull-up of the master (default false:
                the chip does not need it), true: copy without strong pull-up
                fails (warning)
    overdrive   overdrive speed supported (default true)

  Memory (addresses 0000h..0A3Fh, the four upper bits of the target address
  are cleared): data memory 0000h..09FFh (80 pages of 32 bytes, 10 blocks of 8
  pages), register page 0A00h..0A3Fh: 0A00h..0A09h protection of blocks 0..9
  (55h: write protection, AAh: EPROM mode, bits changed only from 1 to 0,
  other: open), 0A0Ah..0A1Dh user EEPROM, 0A1Eh memory block lock (55h/AAh:
  write protected blocks are copy protected), 0A1Fh register page lock
  (55h/AAh: register page is copy protected), 0A20h factory byte (55h: no
  manufacturer ID, AAh: ID valid), 0A21h..0A22h factory trim, 0A23h..0A24h
  manufacturer ID, 0A25h..0A3Fh reserved (0A20h..0A3Fh read only). Protection
  and lock bytes programmed to 55h or AAh are read only.

  ROM commands: READ ROM (33), MATCH ROM (55), SEARCH ROM (F0), SKIP ROM
  (CC), RESUME (A5: device selected by the last MATCH ROM, SEARCH ROM or
  OVERDRIVE MATCH ROM, RC flag), OVERDRIVE SKIP ROM (3C), OVERDRIVE MATCH ROM
  (69); a device in overdrive answers only resets at overdrive speed, a reset
  at standard speed returns it to standard speed. ALARM SEARCH (EC) is not
  supported (no response).
  Memory commands:
    0F WRITE SCRATCHPAD TA1 TA2 data: data from offset T[4:0] of the 32-byte
       scratchpad (write protected target or read only byte: memory data are
       loaded, EPROM mode: AND of data and memory), E[4:0] = offset of the
       last full byte; partial byte or incomplete address: PF; data to the
       end of the scratchpad: inverted CRC16 (command, TA, data) follows;
       clears AA and BS
    AA READ SCRATCHPAD: TA1 TA2 E/S data from offset T to the end of the
       scratchpad, inverted CRC16 (command, TA, E/S, data), then 1s
    55 COPY SCRATCHPAD TA1 TA2 E/S: TA and E/S must match, PF and BS clear and
       target not copy protected: AA set, bytes T..E programmed (tPROG), then
       alternating 0 and 1; failed copy: 1s
    F0 READ MEMORY TA1 TA2: data to 0A3Fh, then FFh; sets BS (bad sequence:
       copy refused until next WRITE SCRATCHPAD)
    A5 EXTENDED READ MEMORY TA1 TA2: as READ MEMORY, inverted CRC16 after the
       end of each page (first: command, TA and data, others: page data)
  E/S register: bit 7 AA (copy done), 5 PF, 4..0 E. Power cycle sets PF.

  Methods:
    m:attach(bus), m:detach()
    m:read(addr, len), m:write(addr, str)       memory (host side)
    m:protect(block, mode)     protection of block 0..9: "write", "eprom",
                               nil (none)
    m:lock(what)               "blocks" (0A1Eh) or "registers" (0A1Fh) = 55h
    m:set_manufacturer_id(id)  factory byte AAh and ID (16-bit)
    m:es(), m:scratchpad()     E/S register, scratchpad (string)
    m:rom(), m:rom_string(), m:copies(), m:overdrive()
    m:power_cycle()            power-on: PF set, standard speed
    m:set_fault(name, on)      "crc" (inverted CRC16 values are wrong),
                               "mute" (device does not answer)
    m:save([file])
------------------------------------------------------------------------------]]

local M = {}

local DEV = {}
DEV.__index = DEV

local FAMILY = 0x43
local DATA_SIZE = 0x0A00
local TOTAL = 0x0A40
local PAGE = 32
local REG_LOCK_BLOCKS, REG_LOCK_PAGE, REG_FACTORY = 0x0A1E, 0x0A1F, 0x0A20
local T_PROG = 10 -- ms

local next_serial = 1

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

local function crc16_byte(crc, b)
    crc = crc ~ b
    for _ = 1, 8 do
        if crc & 1 ~= 0 then
            crc = (crc >> 1) ~ 0xA001
        else
            crc = crc >> 1
        end
    end
    return crc
end

local function locked(v)
    return v == 0x55 or v == 0xAA
end

function M.new(opts)
    opts = opts or {}
    local d = setmetatable({}, DEV)
    local serial = opts.serial
    if serial == nil then
        serial = next_serial
        next_serial = next_serial + 1
    end
    d.rom_code = { FAMILY }
    for i = 0, 5 do
        d.rom_code[i + 2] = (serial >> (8 * i)) & 0xFF
    end
    d.rom_code[8] = crc8(d.rom_code, 7)

    d.mem = {}
    for i = 0, TOTAL - 1 do
        d.mem[i] = 0x00 -- register page: blocks open, not locked
        if i < DATA_SIZE or (i >= 0x0A0A and i <= 0x0A1D) then
            d.mem[i] = 0xFF -- data memory and user EEPROM erased
        end
    end
    d.mem[REG_FACTORY] = 0x55 -- no manufacturer ID
    if opts.data then
        d:write(0, opts.data)
    end
    d.timing = opts.timing ~= false
    d.spu = opts.spu == true
    d.od_capable = opts.overdrive ~= false
    d.faults = {}
    d.scratch = {}
    for i = 0, PAGE - 1 do
        d.scratch[i] = 0xFF
    end
    d.ta, d.es_reg = 0, 0
    d.bs = false
    d.ncopies = 0
    d.drive = 1
    d.od = false
    d.rc = false

    if opts.file then
        d.file = opts.file
        d:load(d.file)
        host.on_exit(function()
            d:flush()
        end)
    end
    d:power_cycle()
    return d
end

-- host interface --------------------------------------------------------------
function DEV:attach(bus)
    if type(bus) == "table" and bus.ow then
        bus = bus.ow
    end
    assert(type(bus) == "table" and bus.add, "ds28ec20: 1-Wire bus expected")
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
    self:update()
    local t = {}
    for i = addr, addr + len - 1 do
        t[#t + 1] = string.char(self.mem[i] or 0xFF)
    end
    return table.concat(t)
end

function DEV:write(addr, str)
    for i = 1, #str do
        assert(addr + i - 1 < TOTAL, "ds28ec20: address out of memory")
        self.mem[addr + i - 1] = str:byte(i)
    end
    self:mark_dirty()
end

function DEV:protect(block, mode)
    assert(math.type(block) == "integer" and block >= 0 and block <= 9, "ds28ec20: invalid block")
    self.mem[0x0A00 + block] = (mode == "write") and 0x55 or ((mode == "eprom") and 0xAA or 0x00)
    self:mark_dirty()
end

function DEV:lock(what)
    local addr = (what == "blocks") and REG_LOCK_BLOCKS or ((what == "registers") and REG_LOCK_PAGE)
    assert(addr, "ds28ec20: lock 'blocks' or 'registers' expected")
    self.mem[addr] = 0x55
    self:mark_dirty()
end

function DEV:set_manufacturer_id(id)
    self.mem[REG_FACTORY] = 0xAA
    self.mem[0x0A23] = id & 0xFF
    self.mem[0x0A24] = (id >> 8) & 0xFF
    self:mark_dirty()
end

function DEV:es()
    return self.es_reg
end

function DEV:scratchpad()
    local t = {}
    for i = 0, PAGE - 1 do
        t[#t + 1] = string.char(self.scratch[i])
    end
    return table.concat(t)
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

function DEV:overdrive()
    return self.od
end

function DEV:power_cycle()
    self:update(true)
    self.es_reg = (self.es_reg & 0x1F) | 0x20 -- PF: power loss
    self.od, self.rc, self.bs = false, false, false
    self.co, self.drive = nil, 1
    self.busy = nil
end

function DEV:set_fault(name, on)
    assert(name == "crc" or name == "mute", "ds28ec20: unknown fault " .. tostring(name))
    self.faults[name] = on and true or nil
end

-- host file -------------------------------------------------------------------
function DEV:load(file)
    local f = io.open(file, "rb")
    if not f then
        return false
    end
    local data = f:read("a")
    f:close()
    for i = 1, math.min(#data, TOTAL) do
        self.mem[i - 1] = data:byte(i)
    end
    return true
end

function DEV:save(file)
    file = file or self.file
    local f = assert(io.open(file, "wb"))
    f:write(self:read(0, TOTAL))
    f:close()
end

function DEV:mark_dirty()
    if not self.file or self.dirty then
        return
    end
    self.dirty = true
    host.timer(500, function()
        self:flush()
    end)
end

function DEV:flush()
    if self.dirty then
        self.dirty = false
        self:save()
    end
end

-- memory protection -----------------------------------------------------------
-- protection of byte: nil (writable), "write" (memory data loaded), "eprom"
function DEV:prot_of(addr)
    if addr < DATA_SIZE then
        local v = self.mem[0x0A00 + addr // (8 * PAGE)]
        return (v == 0x55) and "write" or ((v == 0xAA) and "eprom" or nil)
    elseif addr >= REG_FACTORY then
        return "write" -- read only
    elseif addr <= 0x0A09 or addr == REG_LOCK_BLOCKS or addr == REG_LOCK_PAGE then
        return locked(self.mem[addr]) and "write" or nil
    end
    return nil
end

-- copy protection of target address
function DEV:copy_protected(addr)
    if addr < DATA_SIZE then
        return locked(self.mem[REG_LOCK_BLOCKS]) and self:prot_of(addr) == "write"
    end
    return locked(self.mem[REG_LOCK_PAGE])
end

-- programming -----------------------------------------------------------------
function DEV:update(force)
    local b = self.busy
    if not b then
        return false
    end
    local due
    if self.timing then
        due = force or host.time_ms() >= b.done
    else
        due = force or not self.spu or b.powered
    end
    if due then
        self.busy = nil
        if self.spu and (not b.powered or b.lost) then
            print(string.format("ds28ec20 %s: copy failed, no strong pull-up", self:rom_string()))
            self.es_reg = self.es_reg & 0x7F
        else
            local base = self.ta - (self.ta % PAGE)
            for i = self.ta % PAGE, self.es_reg & 0x1F do
                local addr = base + i
                local prot = self:prot_of(addr)
                if addr < TOTAL and prot ~= "write" then
                    local v = self.scratch[i]
                    if prot == "eprom" then
                        v = self.mem[addr] & v
                    end
                    self.mem[addr] = v
                end
            end
            self.ncopies = self.ncopies + 1
            self:mark_dirty()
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

local function rx_byte(dev)
    local v = 0
    for i = 0, 7 do
        if slot(1) == 1 then
            v = v | (1 << i)
        end
        if dev.ws then
            dev.ws.bits = dev.ws.bits + 1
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

function DEV:tx_crc(crc)
    local c = ~crc & 0xFFFF
    if self.faults.crc then
        c = c ~ 0x5A5A
    end
    tx_byte(c & 0xFF)
    tx_byte(c >> 8)
end

function DEV:match_rom()
    local match = true
    for n = 0, 63 do
        if slot(1) ~= rom_bit(self.rom_code, n) then
            match = false
        end
    end
    return match
end

function DEV:transaction()
    local cmd = rx_byte(self)

    if cmd == 0xF0 then -- SEARCH ROM
        self.rc = false
        local rom = self.rom_code
        for n = 0, 63 do
            local b = rom_bit(rom, n)
            slot(b)
            slot(b ~ 1)
            if slot(1) ~= b then
                return
            end
        end
        self.rc = true
    elseif cmd == 0x33 then -- READ ROM
        self.rc = false
        for _, b in ipairs(self.rom_code) do
            tx_byte(b)
        end
    elseif cmd == 0x55 or cmd == 0x69 then -- MATCH ROM, OVERDRIVE MATCH ROM
        self.rc = false
        local was_od = self.od
        if cmd == 0x69 then
            if not self.od_capable then
                return
            end
            self.od = true
        end
        if not self:match_rom() then
            self.od = was_od -- not selected: speed not changed
            return
        end
        self.rc = true
    elseif cmd == 0xCC then -- SKIP ROM
        self.rc = false
    elseif cmd == 0x3C then -- OVERDRIVE SKIP ROM
        self.rc = false
        if not self.od_capable then
            return
        end
        self.od = true
    elseif cmd == 0xA5 then -- RESUME
        if not self.rc then
            return
        end
    else
        return -- ALARM SEARCH and unknown commands
    end

    self:memory_command(rx_byte(self))
end

-- target address (TA1, TA2), PF when the reset interrupts it
function DEV:rx_address()
    local ta1 = rx_byte(self)
    local ta2 = rx_byte(self)
    return ta1, ta2, (ta1 | (ta2 << 8)) & 0x0FFF
end

function DEV:memory_command(cmd)
    self:update()

    if cmd == 0x0F then -- WRITE SCRATCHPAD
        self.ws = { bits = 0, phase = "ta" }
        local ta1, ta2, ta = self:rx_address()
        self.ta = ta
        self.bs = false
        local t = ta % PAGE
        self.es_reg = t -- E = T, PF = 0, AA = 0
        self.ws.phase, self.ws.bits = "data", 0
        local crc = crc16_byte(crc16_byte(crc16_byte(0, cmd), ta1), ta2)
        local base = ta - t
        for i = t, PAGE - 1 do
            local b = rx_byte(self)
            crc = crc16_byte(crc, b)
            local addr = base + i
            local prot = "write" -- out of memory
            if addr < TOTAL then
                prot = self:prot_of(addr)
            end
            if prot == "write" then
                b = self.mem[addr] or 0xFF
            elseif prot == "eprom" then
                b = self.mem[addr] & b
            end
            self.scratch[i] = b
            self.es_reg = i
        end
        self.ws = nil
        self:tx_crc(crc)
        ones()
    elseif cmd == 0xAA then -- READ SCRATCHPAD
        local out = { self.ta & 0xFF, self.ta >> 8, self.es_reg }
        for i = self.ta % PAGE, PAGE - 1 do
            out[#out + 1] = self.scratch[i]
        end
        local crc = crc16_byte(0, cmd)
        for _, b in ipairs(out) do
            crc = crc16_byte(crc, b)
            tx_byte(b)
        end
        self:tx_crc(crc)
        ones()
    elseif cmd == 0x55 then -- COPY SCRATCHPAD
        local ta1, ta2, es = rx_byte(self), rx_byte(self), rx_byte(self)
        if
            (ta1 | (ta2 << 8)) ~= self.ta
            or es ~= self.es_reg
            or self.es_reg & 0x20 ~= 0
            or self.bs
            or self.busy
            or self:copy_protected(self.ta)
        then
            ones()
        end
        self.es_reg = self.es_reg | 0x80 -- AA
        local busy = { done = host.time_ms() + T_PROG, powered = false, lost = false }
        self.busy = busy
        if self.timing then
            host.timer(T_PROG, function()
                if self.busy == busy then
                    self:update()
                end
            end)
        end
        self:update()
        local bit = 0
        while true do
            if self:update() then
                slot(1)
            else
                slot(bit)
                bit = bit ~ 1
            end
        end
    elseif cmd == 0xF0 or cmd == 0xA5 then -- READ MEMORY, EXTENDED READ MEMORY
        local ta1, ta2, addr = self:rx_address()
        self.bs = true
        local crc = crc16_byte(crc16_byte(crc16_byte(0, cmd), ta1), ta2)
        while addr < TOTAL do
            local b = self.mem[addr]
            tx_byte(b)
            crc = crc16_byte(crc, b)
            addr = addr + 1
            if cmd == 0xA5 and addr % PAGE == 0 then
                self:tx_crc(crc)
                crc = 0
            end
        end
        ones()
    end
end

-- device interface of the 1-Wire bus ------------------------------------------
function DEV:ow_reset(overdrive)
    self:update()
    self:activity()
    local ws = self.ws
    if ws and (ws.phase == "ta" or ws.bits % 8 ~= 0) then
        self.es_reg = self.es_reg | 0x20 -- PF: incomplete address or partial byte
    end
    self.ws = nil
    self.co = nil
    self.drive = 1
    if overdrive then
        if not self.od then
            return false -- standard speed device does not see the reset
        end
    else
        self.od = false
    end
    if self.faults.mute or (self.bus and self.bus.short) then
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
