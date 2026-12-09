--[[----------------------------------------------------------------------------
  Contactless card model (ISO/IEC 14443 type A, 106 kbps): MIFARE Classic
  1K/4K (MF1S503x, MF1S703x) and MIFARE Ultralight (MF0ICU1).

  The card is not connected to a bus of the system: it is put in the RF field
  of a reader model (models/pn532.lua), as the 1-Wire devices are connected to
  the bus of a DS2482 model. The reader implements the reader chip and its
  host protocol, the card implements its memory and its commands.

  Usage:
    local pn532 = require("models.pn532")
    local nfctag = require("models.nfctag")

    local nfc = pn532.new({ card = false }):attach("I2C:0", 0x24)
    local card = nfctag.new({ type = "mifare1k", uid = { 0x04, 0x1D, 0x84, 0x4A } })
    card:attach(nfc)                        -- the card in the field of the reader
    card:set_present(false)                 -- out of the field (kept attached)
    card:detach()                           -- removed from the reader

  Options of new():
    type       "mifare1k" (default), "mifare4k", "ultralight"
    uid        UID: table or string of bytes, 4 or 7 bytes for Classic,
               7 bytes for Ultralight (default E2 3F B8 1E for Classic,
               04 01 02 03 04 05 06 for Ultralight)
    atqa       ATQA (SENS_RES, 16 bits) override, default of the type
               (Classic 1K 0x0004, 4K 0x0002, bit 6 set for a 7-byte UID,
               Ultralight 0x0044)
    sak        SAK (SEL_RES) override (Classic 1K 0x08, 4K 0x18, Ultralight
               0x00)
    key_a      Classic: key A of all sector trailers (6 bytes, default FF..FF)
    key_b      Classic: key B of all sector trailers (6 bytes, default FF..FF)
    access     Classic: access bits and user byte of all sector trailers
               (4 bytes, default FF 07 80 69, the transport configuration)
    file       host file with the memory of the card: loaded at start (if it
               exists), saved after changes and at simulator exit
    read_only  write commands of the card are refused (NACK)

  Methods:
    card:attach(reader)          put the card in the field of the reader (the
                                 card attached before is detached)
    card:detach()                remove the card from the reader
    card:set_present(on)         card in the field or out of it; the memory
                                 is kept, the state of the card is not
    card.present                 true when the card is in the field
    card:reset()                 memory to the initial content (options)
    card:set_keys(key_a, key_b)  Classic: keys of all sector trailers (nil:
                                 the key is kept)
    card:set_fault(name, on)     "mute" (no answer), "crc" (answers with a
                                 bad CRC), "parity" (parity error), "auth"
                                 (every authentication fails)
    card:read_block(n)           Classic: block n (16 bytes, key A included)
    card:write_block(n, data)    Classic: write block n (host side)
    card:read_page(n)            Ultralight: page n (4 bytes)
    card:write_page(n, data)     Ultralight: write page n (host side)
    card:stats()                 numbers of reads, writes and authentications
    card:save([file])            save the memory to the file

  Interface for the reader models:
    reader:card_enter(card)      a card attached to the reader
    reader:card_leave(card)      the card detached from the reader
    reader:card_changed(card)    the card entered or left the field
    card.uid, card.atqa, card.sak, card.present
    card:select()                anticollision and selection (REQA/WUPA,
                                 SELECT): true when the card answers, the
                                 card is ACTIVE (not authenticated)
    card:halt()                  HLTA: the card stops answering until it is
                                 selected again
    card:exchange(cmd, addr, data)
                                 MIFARE command (0x60/0x61 authentication
                                 with key (6) + serial number (4), 0x30 read,
                                 0xA0 write, 0xA2 write 4 bytes, 0xC1/0xC0
                                 increment/decrement, 0xC2 restore, 0xB0
                                 transfer), returns "ok" and the data, or the
                                 error: "nack" (NACK of the card), "auth"
                                 (authentication failed), "timeout" (no
                                 answer), "crc", "parity"

  The card (data sheets of the cards): a NACK or a failed authentication puts
  the card to the IDLE state, it answers nothing until it is selected again;
  a card that enters the field is IDLE. The serial number of the
  authentication must be the UID of the card (the last 4 bytes of a 7-byte
  UID): the reader passes the key, the Crypto1 handshake is not simulated.
  MIFARE Classic: sector trailers with keys and access bits, access conditions
  of tables 6 and 7, value blocks (value, ~value, value, address x4), key
  blanking when the trailer is read, manufacturer block. Ultralight: 16 pages,
  UID and check bytes in pages 0..2, lock bytes and block-locking bits, OTP
  page (bits are only set), read of 4 pages wraps to page 0.

  Simplifications:
    - the write of the sector trailer is all-or-nothing when the access bits
      allow a write of any of its fields,
    - the address bytes of a value block are not checked,
    - a value out of range wraps (32 bits),
    - when the trailer allows reading of key B (access conditions 000, 010,
      001), authentication with key B refuses memory access (data sheet
      remark of table 6), as on the real card.
------------------------------------------------------------------------------]]

local M = {}

-- results of the commands of the card
local OK = 0
local NACK = 1
local AUTH = 2

-- access conditions (0 = never, 1 = key A, 2 = key B, 3 = key A|B),
-- indexed by C1 C2 C3 of the block (table 7 of the data sheet)
local RD = { [0] = 3, [1] = 3, [2] = 3, [3] = 3, [4] = 3, [5] = 2, [6] = 3, [7] = 0 }
local WR = { [0] = 3, [1] = 0, [2] = 0, [3] = 2, [4] = 2, [5] = 0, [6] = 2, [7] = 0 }
local INC = { [0] = 3, [1] = 0, [2] = 0, [3] = 0, [4] = 0, [5] = 0, [6] = 2, [7] = 0 }
local DTR = { [0] = 3, [1] = 3, [2] = 0, [3] = 0, [4] = 0, [5] = 0, [6] = 3, [7] = 0 }

-- sector trailer (table 6): key A write, access bits write, key B write,
-- key B read, indexed by C1 C2 C3 of the trailer itself
local TR_KA_WR = { [0] = 1, [1] = 1, [2] = 0, [3] = 2, [4] = 2, [5] = 0, [6] = 0, [7] = 0 }
local TR_AB_WR = { [0] = 0, [1] = 1, [2] = 0, [3] = 2, [4] = 0, [5] = 2, [6] = 0, [7] = 0 }
local TR_KB_WR = { [0] = 1, [1] = 1, [2] = 0, [3] = 2, [4] = 0, [5] = 0, [6] = 0, [7] = 0 }
local TR_KB_RD = { [0] = 1, [1] = 1, [2] = 1, [3] = 0, [4] = 0, [5] = 0, [6] = 0, [7] = 0 }
-- access conditions where key B is readable: authentication with key B is
-- refused afterwards (grey marked lines of table 6)
local KEYB_READABLE = { [0] = true, [1] = true, [2] = true }

local function cond_ok(cond, keynum)
    if cond == 3 then
        return true
    elseif cond == 1 then
        return keynum == 0
    elseif cond == 2 then
        return keynum == 1
    end
    return false
end

local function wrap32(v)
    v = v & 0xFFFFFFFF
    if v >= 0x80000000 then
        v = v - 0x100000000
    end
    return v
end

local function u32(s, off)
    return s:byte(off) + s:byte(off + 1) * 0x100 + s:byte(off + 2) * 0x10000 + s:byte(off + 3) * 0x1000000
end

------------------------------------------------------------------------------
-- Mifare Classic card
------------------------------------------------------------------------------

local Card = {}
Card.__index = Card

local CLASSIC_TYPES = {
    mifare1k = { sectors = 16, blocks = 64, atqa = 0x0004, sak = 0x08 },
    mifare4k = { sectors = 40, blocks = 256, atqa = 0x0002, sak = 0x18 },
}

-- names of the types used by earlier versions of models/pn532.lua
local TYPE_ALIAS = { classic_1k = "mifare1k", classic_4k = "mifare4k" }

local function classic_new(opts)
    local t = CLASSIC_TYPES[opts.type]
    local c = setmetatable({}, Card)
    c.type = opts.type
    c.uid = opts.uid or { 0xE2, 0x3F, 0xB8, 0x1E }
    c.sectors = t.sectors
    c.blocks = t.blocks
    -- ATQA of a 7-byte UID: bit 6 set (double size UID)
    c.atqa = opts.atqa or (#c.uid == 7 and (t.atqa | 0x0040) or t.atqa)
    c.sak = opts.sak or t.sak
    return c
end

-- block address of the trailer of a sector
function Card:trailer_block(sector)
    if sector < 32 then
        return sector * 4 + 3
    end
    return 128 + (sector - 32) * 16 + 15
end

function Card:sector_of(block)
    if block < 128 then
        return block // 4
    end
    return 32 + (block - 128) // 16
end

-- group of the access bits of a block (0..2: data, 3: sector trailer); in a
-- sector of 16 blocks (4K) a group covers 5 data blocks
function Card:access_group(block)
    if block < 128 then
        return block % 4
    end
    return math.min((block - 128) % 16 // 5, 3)
end

function Card:get_block(n)
    local t = {}
    for i = 0, 15 do
        t[i + 1] = string.char(self.mem[n * 16 + i] or 0)
    end
    return table.concat(t)
end

function Card:set_block(n, s)
    for i = 1, 16 do
        self.mem[n * 16 + i - 1] = s:byte(i)
    end
    self:touch()
end

-- data zeros, sector trailers: key A, access bits, key B of the options
-- (default transport configuration: keys FFFFFFFFFFFF, access bits FF 07 80,
-- user data 69)
function Card:reset()
    self.mem = {}
    for i = 0, self.blocks * 16 - 1 do
        self.mem[i] = 0
    end
    local trailer = self.key_a .. self.access_bytes .. self.key_b
    for s = 0, self.sectors - 1 do
        local t = self:trailer_block(s) * 16
        for i = 0, 15 do
            self.mem[t + i] = trailer:byte(i + 1)
        end
    end
    -- manufacturer block: NUID, BCC, manufacturer data (zeros), or the
    -- 7-byte UID and manufacturer data
    local s = {}
    if #self.uid == 7 then
        for i = 1, 7 do
            s[i] = string.char(self.uid[i])
        end
    else
        local bcc = 0
        for i = 1, 4 do
            s[i] = string.char(self.uid[i])
            bcc = bcc ~ self.uid[i]
        end
        s[5] = string.char(bcc)
    end
    for i = #s + 1, 16 do
        s[i] = string.char(0)
    end
    self:set_block(0, table.concat(s))
    self.auth_state = nil
    self.reg = nil
    self.idle = false
    self:touch()
end

-- access bits C1 C2 C3 of the blocks of a sector (tables 0..3), nil on a
-- format violation of the access bits
function Card:access(sector)
    local trailer = self:get_block(self:trailer_block(sector))
    local b6 = trailer:byte(7)
    local b7 = trailer:byte(8)
    local b8 = trailer:byte(9)
    local c1, c2, c3 = {}, {}, {}
    for i = 0, 3 do
        local a1 = (b7 >> (4 + i)) & 1
        local a2 = (b8 >> i) & 1
        local a3 = (b8 >> (4 + i)) & 1
        -- inverted copies must match
        if ((b6 >> i) & 1) ~= 1 - a1 or ((b6 >> (4 + i)) & 1) ~= 1 - a2 or ((b7 >> i) & 1) ~= 1 - a3 then
            return nil
        end
        c1[i], c2[i], c3[i] = a1, a2, a3
    end
    return c1, c2, c3
end

-- authenticated sector of the operation or nil (not authenticated, format
-- violation, or key B refused where key B is readable)
function Card:gate(sector)
    local a = self.auth_state
    if not a or a.sector ~= sector then
        return nil
    end
    local c1, c2, c3 = self:access(sector)
    if not c1 then
        return nil
    end
    local tidx = c1[3] * 4 + c2[3] * 2 + c3[3]
    if KEYB_READABLE[tidx] and a.key == 1 then
        return nil
    end
    return a
end

-- value of a value block or nil (bad format)
function Card:value_block(addr)
    if addr >= self.blocks then
        return nil
    end
    local s = self:get_block(addr)
    local v = u32(s, 1)
    if u32(s, 5) ~= 0xFFFFFFFF - v or u32(s, 9) ~= v then
        return nil
    end
    return wrap32(v)
end

-- MIFARE command: result (OK, NACK, AUTH) and data
function Card:mifare(cmd, addr, data)
    if cmd == 0x60 or cmd == 0x61 then
        return self:auth(cmd == 0x60 and 0 or 1, addr, data)
    elseif cmd == 0x30 then
        return self:op_read(addr)
    elseif cmd == 0xA0 then
        return self:op_write(addr, data)
    elseif cmd == 0xC1 then
        return self:inc_dec(addr, data, 1)
    elseif cmd == 0xC0 then
        return self:inc_dec(addr, data, -1)
    elseif cmd == 0xC2 then
        return self:restore(addr)
    elseif cmd == 0xB0 then
        return self:transfer(addr)
    end
    return NACK, "" -- not a command of the card: NACK
end

function Card:auth(keynum, addr, data)
    if addr >= self.blocks or #data < 10 then
        return NACK
    end
    local sector = self:sector_of(addr)
    local trailer = self:get_block(self:trailer_block(sector))
    local key = data:sub(1, 6)
    local stored = keynum == 0 and trailer:sub(1, 6) or trailer:sub(11, 16)
    if key ~= stored then
        self.auth_state = nil
        return AUTH
    end
    -- the serial number takes part in the authentication (Crypto1): the
    -- 4-byte UID, or the last 4 bytes of a 7-byte UID
    local uid = self.uid
    local first = #uid == 7 and 4 or 1
    for i = 0, 3 do
        if data:byte(7 + i) ~= uid[first + i] then
            self.auth_state = nil
            return AUTH
        end
    end
    self.auth_state = { sector = sector, key = keynum }
    return OK
end

function Card:op_read(addr)
    if addr >= self.blocks then
        return NACK, ""
    end
    local sector = self:sector_of(addr)
    local grp = self:access_group(addr)
    local a = self:gate(sector)
    if not a then
        return NACK, ""
    end
    if addr == 0 then
        return OK, self:get_block(0) -- manufacturer block
    end
    local c1, c2, c3 = self:access(sector)
    if grp == 3 then
        -- sector trailer: key A is blanked, key B when readable
        local t = self:get_block(addr)
        local tidx = c1[3] * 4 + c2[3] * 2 + c3[3]
        local out = string.rep("\0", 6) .. t:sub(7, 10)
        if cond_ok(TR_KB_RD[tidx], a.key) then
            out = out .. t:sub(11, 16)
        else
            out = out .. string.rep("\0", 6)
        end
        return OK, out
    end
    local idx = c1[grp] * 4 + c2[grp] * 2 + c3[grp]
    if not cond_ok(RD[idx], a.key) then
        return NACK, ""
    end
    return OK, self:get_block(addr)
end

function Card:op_write(addr, data)
    if addr >= self.blocks or #data ~= 16 then
        return NACK
    end
    local sector = self:sector_of(addr)
    local grp = self:access_group(addr)
    local a = self:gate(sector)
    if not a or addr == 0 then
        return NACK -- manufacturer block is read only
    end
    local c1, c2, c3 = self:access(sector)
    if grp == 3 then
        -- sector trailer: the write is allowed when the access bits permit a
        -- write of any field with the authenticated key (simplified)
        local tidx = c1[3] * 4 + c2[3] * 2 + c3[3]
        if not (cond_ok(TR_KA_WR[tidx], a.key) or cond_ok(TR_AB_WR[tidx], a.key) or cond_ok(TR_KB_WR[tidx], a.key)) then
            return NACK
        end
        self:set_block(addr, data)
        return OK
    end
    local idx = c1[grp] * 4 + c2[grp] * 2 + c3[grp]
    if not cond_ok(WR[idx], a.key) then
        return NACK
    end
    self:set_block(addr, data)
    return OK
end

function Card:inc_dec(addr, data, sign)
    if addr >= self.blocks or #data ~= 4 then
        return NACK
    end
    local sector = self:sector_of(addr)
    local grp = self:access_group(addr)
    local a = self:gate(sector)
    if not a or grp == 3 then
        return NACK -- value operations are for data blocks
    end
    local v = self:value_block(addr)
    if not v then
        return NACK
    end
    local c1, c2, c3 = self:access(sector)
    local idx = c1[grp] * 4 + c2[grp] * 2 + c3[grp]
    if not cond_ok(INC[idx], a.key) then
        return NACK
    end
    local op = wrap32(u32(data, 1))
    self.reg = wrap32(v + sign * op)
    return OK
end

function Card:restore(addr)
    if addr >= self.blocks then
        return NACK
    end
    local sector = self:sector_of(addr)
    local grp = self:access_group(addr)
    local a = self:gate(sector)
    if not a or grp == 3 then
        return NACK
    end
    local v = self:value_block(addr)
    if not v then
        return NACK
    end
    local c1, c2, c3 = self:access(sector)
    local idx = c1[grp] * 4 + c2[grp] * 2 + c3[grp]
    if not cond_ok(DTR[idx], a.key) then
        return NACK
    end
    self.reg = v
    return OK
end

function Card:transfer(addr)
    if addr >= self.blocks or self.reg == nil then
        return NACK
    end
    local sector = self:sector_of(addr)
    local grp = self:access_group(addr)
    local a = self:gate(sector)
    if not a or grp == 3 then
        return NACK
    end
    if not self:value_block(addr) then
        return NACK
    end
    local c1, c2, c3 = self:access(sector)
    local idx = c1[grp] * 4 + c2[grp] * 2 + c3[grp]
    if not cond_ok(DTR[idx], a.key) then
        return NACK
    end
    -- value block: value, ~value, value, address (adr, ~adr, adr, ~adr)
    local r = self.reg & 0xFFFFFFFF
    local inv = 0xFFFFFFFF - r
    local adr = addr & 0xFF
    local s = {}
    for i = 0, 3 do
        s[i + 1] = string.char((r >> (8 * i)) & 0xFF)
    end
    for i = 0, 3 do
        s[4 + i + 1] = string.char((inv >> (8 * i)) & 0xFF)
    end
    for i = 0, 3 do
        s[8 + i + 1] = string.char((r >> (8 * i)) & 0xFF)
    end
    for i = 0, 3 do
        s[12 + i + 1] = string.char(i % 2 == 0 and adr or 0xFF - adr)
    end
    self:set_block(addr, table.concat(s))
    return OK
end


------------------------------------------------------------------------------
-- Mifare Ultralight card (MF0ICU1)
------------------------------------------------------------------------------

local Ultralight = {}
Ultralight.__index = Ultralight

local function ultralight_new(opts)
    local c = setmetatable({}, Ultralight)
    c.type = "ultralight"
    c.uid = opts.uid or { 0x04, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06 }
    if #c.uid ~= 7 then
        error("nfctag: UID of Ultralight must have 7 bytes", 3)
    end
    c.atqa = opts.atqa or 0x0044
    c.sak = opts.sak or 0x00
    return c
end

-- UID and check bytes (pages 0..2), lock bytes and OTP cleared, data zeros
function Ultralight:reset()
    local u = self.uid
    self.pages = {}
    for i = 0, 15 do
        self.pages[i] = string.rep("\0", 4)
    end
    self.pages[0] = string.char(u[1], u[2], u[3], 0x88 ~ u[1] ~ u[2] ~ u[3])
    self.pages[1] = string.char(u[4], u[5], u[6], u[7])
    self.pages[2] = string.char(u[4] ~ u[5] ~ u[6] ~ u[7], 0x48, 0x00, 0x00)
    self.idle = false
    self:touch()
end

-- page locked by the lock bytes (page 2, bytes 2 and 3)
function Ultralight:locked(page)
    local l0, l1 = self.pages[2]:byte(3), self.pages[2]:byte(4)
    if page == 3 then
        return l0 & 0x08 ~= 0
    elseif page >= 4 and page <= 7 then
        return (l0 >> page) & 1 ~= 0
    elseif page >= 8 then
        return (l1 >> (page - 8)) & 1 ~= 0
    end
    return false
end

function Ultralight:op_write(addr, data)
    if addr < 2 or addr > 15 or self:locked(addr) then
        return NACK
    end
    local old = self.pages[addr]
    if addr == 2 then
        -- lock bytes: bits are only set, the block-locking bits (byte 2
        -- bits 0..2) freeze the lock bits of the OTP page, pages 4..9, 10..15
        local l0, l1 = old:byte(3), old:byte(4)
        local m0, m1 = 0xFF, 0xFF
        if l0 & 0x01 ~= 0 then
            m0 = m0 & ~0x08
        end
        if l0 & 0x02 ~= 0 then
            m0, m1 = m0 & ~0xF0, m1 & ~0x03
        end
        if l0 & 0x04 ~= 0 then
            m1 = m1 & ~0xFC
        end
        self.pages[2] = old:sub(1, 2) .. string.char(l0 | (data:byte(3) & m0), l1 | (data:byte(4) & m1))
    elseif addr == 3 then
        -- OTP: bits are only set
        local t = {}
        for i = 1, 4 do
            t[i] = string.char(old:byte(i) | data:byte(i))
        end
        self.pages[3] = table.concat(t)
    else
        self.pages[addr] = data:sub(1, 4)
    end
    self:touch()
    return OK
end

function Ultralight:mifare(cmd, addr, data)
    if cmd == 0x30 then
        if addr > 15 then
            return NACK, ""
        end
        local t = {}
        for i = 0, 3 do
            t[i + 1] = self.pages[(addr + i) % 16] -- read wraps to page 0
        end
        return OK, table.concat(t)
    elseif cmd == 0xA2 or cmd == 0xA0 then
        return self:op_write(addr, data) -- compatibility write: first 4 bytes
    elseif cmd == 0x60 or cmd == 0x61 then
        return AUTH, "" -- no Crypto1 on the card
    end
    return NACK, ""
end

------------------------------------------------------------------------------

------------------------------------------------------------------------------
-- common to the cards
------------------------------------------------------------------------------

local FAULTS = { mute = true, crc = true, parity = true, auth = true }
local RESULT = { [NACK] = "nack", [AUTH] = "auth" }
local WRITES = { [0xA0] = true, [0xA2] = true, [0xB0] = true }

local function bytes(v, what)
    if type(v) == "string" then
        local t = {}
        for i = 1, #v do
            t[i] = v:byte(i)
        end
        return t
    elseif type(v) == "table" then
        return v
    end
    error("nfctag: " .. what .. ": table or string of bytes expected", 3)
end

local function bytestr(v, n, what)
    if type(v) == "table" then
        local t = {}
        for i, b in ipairs(v) do
            t[i] = string.char(b & 0xFF)
        end
        v = table.concat(t)
    end
    if type(v) ~= "string" or #v ~= n then
        error(string.format("nfctag: %s: %d bytes expected", what, n), 3)
    end
    return v
end

local Common = {}

function Common:attach(reader)
    if self.reader and self.reader ~= reader then
        self:detach()
    end
    self.reader = reader
    self.present = true
    self.idle = true -- a card enters the field in the IDLE state
    reader:card_enter(self)
    return self
end

function Common:detach()
    local reader = self.reader
    self.reader = nil
    self.present = false
    self.auth_state = nil
    if reader then
        reader:card_leave(self)
    end
    return self
end

function Common:set_present(on)
    self.present = on and true or false
    -- the card leaves or enters the field: its state is lost
    self.auth_state = nil
    self.reg = nil
    self.idle = true
    if self.reader then
        self.reader:card_changed(self)
    end
    return self
end

function Common:set_fault(name, on)
    if not FAULTS[name] then
        error("nfctag: unknown fault: " .. tostring(name), 2)
    end
    self.faults[name] = on and true or nil
    return self
end

function Common:select()
    if not self.present or self.faults.mute then
        return false
    end
    self.auth_state = nil
    self.idle = false
    return true
end

function Common:halt()
    self.auth_state = nil
    self.idle = true
end

function Common:exchange(cmd, addr, data)
    if not self.present or self.faults.mute or self.idle then
        return "timeout"
    end
    if self.faults.crc then
        return "crc"
    elseif self.faults.parity then
        return "parity"
    end
    local auth = cmd == 0x60 or cmd == 0x61
    local st, din
    if auth and self.faults.auth then
        st = AUTH
    elseif WRITES[cmd] and self.read_only then
        st = NACK
    else
        st, din = self:mifare(cmd, addr, data)
    end
    local c = self.counters
    if auth then
        c.auth = c.auth + 1
        c.auth_fail = c.auth_fail + (st == OK and 0 or 1)
    elseif st == OK and cmd == 0x30 then
        c.read = c.read + 1
    elseif st == OK and WRITES[cmd] then
        c.write = c.write + 1
    end
    if st ~= OK then
        -- NACK or failed authentication: IDLE state
        self.auth_state = nil
        self.idle = true
        return RESULT[st]
    end
    return "ok", din or ""
end

function Common:stats()
    local c = self.counters
    return string.format(
        "%s: %d reads, %d writes, %d authentications (%d failed)",
        self.type,
        c.read,
        c.write,
        c.auth,
        c.auth_fail
    )
end

-- memory as a string (Classic: blocks, Ultralight: pages)
function Common:image()
    if self.pages then
        local t = {}
        for i = 0, 15 do
            t[#t + 1] = self.pages[i]
        end
        return table.concat(t)
    end
    local t = {}
    for i = 0, self.blocks * 16 - 1 do
        t[#t + 1] = string.char(self.mem[i])
    end
    return table.concat(t)
end

function Common:load(file)
    local f = io.open(file, "rb")
    if not f then
        return false
    end
    local data = f:read("a")
    f:close()
    if self.pages then
        for i = 0, math.min(#data // 4, 16) - 1 do
            self.pages[i] = data:sub(i * 4 + 1, i * 4 + 4)
        end
    else
        for i = 1, math.min(#data, self.blocks * 16) do
            self.mem[i - 1] = data:byte(i)
        end
    end
    return true
end

function Common:save(file)
    file = file or self.file
    local f = assert(io.open(file, "wb"))
    f:write(self:image())
    f:close()
end

-- the memory is saved with delay (many writes are saved once)
function Common:touch()
    if not self.file or self.dirty then
        return
    end
    self.dirty = true
    host.timer(500, function()
        self:flush()
    end)
end

function Common:flush()
    if self.dirty then
        self.dirty = false
        self:save()
    end
end

for name, fn in pairs(Common) do
    Card[name] = fn
    Ultralight[name] = fn
end

-- host side access to the memory

function Card:read_block(n)
    assert(n >= 0 and n < self.blocks, "nfctag: bad block number")
    return self:get_block(n)
end

function Card:write_block(n, data)
    assert(n >= 0 and n < self.blocks, "nfctag: bad block number")
    self:set_block(n, bytestr(data, 16, "block"))
end

function Card:set_keys(key_a, key_b)
    key_a = key_a and bytestr(key_a, 6, "key A")
    key_b = key_b and bytestr(key_b, 6, "key B")
    for s = 0, self.sectors - 1 do
        local n = self:trailer_block(s)
        local t = self:get_block(n)
        self:set_block(n, (key_a or t:sub(1, 6)) .. t:sub(7, 10) .. (key_b or t:sub(11, 16)))
    end
    return self
end

function Ultralight:read_page(n)
    assert(n >= 0 and n < 16, "nfctag: bad page number")
    return self.pages[n]
end

function Ultralight:write_page(n, data)
    assert(n >= 0 and n < 16, "nfctag: bad page number")
    self.pages[n] = bytestr(data, 4, "page")
    self:touch()
end

function M.new(opts)
    opts = opts or {}
    local typ = opts.type or "mifare1k"
    typ = TYPE_ALIAS[typ] or typ
    local uid = opts.uid and bytes(opts.uid, "uid")
    local c
    if CLASSIC_TYPES[typ] then
        if uid and #uid ~= 4 and #uid ~= 7 then
            error("nfctag: UID of Classic card must have 4 or 7 bytes", 2)
        end
        c = classic_new({ type = typ, uid = uid, atqa = opts.atqa, sak = opts.sak })
        c.key_a = bytestr(opts.key_a or string.rep("\xFF", 6), 6, "key_a")
        c.key_b = bytestr(opts.key_b or string.rep("\xFF", 6), 6, "key_b")
        c.access_bytes = bytestr(opts.access or "\xFF\x07\x80\x69", 4, "access")
    elseif typ == "ultralight" then
        c = ultralight_new({ uid = uid, atqa = opts.atqa, sak = opts.sak })
    else
        error("nfctag: unknown card type: " .. tostring(typ), 2)
    end
    c.present = false
    c.faults = {}
    c.read_only = opts.read_only and true or false
    c.counters = { read = 0, write = 0, auth = 0, auth_fail = 0 }
    c:reset()
    if opts.file then
        c.file = opts.file
        c:load(c.file)
        host.on_exit(function()
            c:flush()
        end)
    end
    c.idle = true
    return c
end

return M
