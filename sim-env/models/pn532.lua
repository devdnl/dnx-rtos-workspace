--[[----------------------------------------------------------------------------
  PN532 NFC controller model (I2C slave) with a simulated contactless card.

  The PN532 talks to the host controller over I2C (slave address 0x48/0x49,
  7-bit 0x24) with the frames of UM0701 (preamble 00, start 00 FF, LEN, LCS,
  TFI D4/D5, data, DCS, post 00); reads are prefixed by the status byte
  (bit 0 RDY: 1 = frame available). After a command the PN532 sends the ACK
  frame (00 00 FF 00 FF 00), then the response frame.

  Usage:
    local pn532 = require("models.pn532")
    local nfc = pn532.new():attach("I2C:0", 0x24)   -- default: MIFARE Classic 1K card

  Options of new():
    card   card simulation: false (no card, default: a MIFARE Classic 1K card
           with transport configuration keys), or a table:
             type   "classic_1k" (default) or "classic_4k"
             uid    table of UID bytes (default {0xE2, 0x3F, 0xB8, 0x1E})
             atqa   ATQA override (16 bits, default 0x0004 for 1K, 0x0002 for 4K)
             sak    SAK override (default 0x08 for 1K, 0x18 for 4K)

  Methods:
    nfc:attach(bus, address)        connect to bus (address: 7-bit, default 0x24)
    nfc:card()                      card object or nil
    nfc:card_present([bool])        card in the field: get or set (memory of
                                    the card survives removal, authentication
                                    state does not)
    nfc:card:reset()                card to transport configuration

  Commands implemented: GetFirmwareVersion (0x02), SAMConfiguration (0x14),
  PowerDown (0x16), RFConfiguration (0x32), InListPassiveTarget (0x4A),
  InDataExchange (0x40) with the Mifare DataOut format (UM0701 7.3.8):
    0x60/0x61  authentication A/B: Addr + key (6) + serial number (4)
    0x30       read block: Addr, answer 16 bytes
    0xA0       write block: Addr + 16 bytes
    0xA2       write 4 bytes: Addr + 4 bytes (written at offset 0)
    0xC1/0xC0  increment/decrement: Addr + operand (4 bytes, LSB first),
               result in the internal register of the card
    0xC2/0xB0  restore/transfer: Addr

  Mifare Classic simulation (MF1S503x data sheet): sector trailer with keys
  and access bits (transport configuration FF 07 80 69, keys FFFFFFFFFFFF),
  access conditions of tables 6 and 7, value blocks (value, ~value, value,
  address x4), key blanking when the trailer is read, manufacturer block.
  Simplifications:
    - syntax errors answer status 0x10 (the real PN532 sends an error frame),
    - a NACK of the card (access violation, bad block) answers status 0x01,
    - authentication failure answers status 0x14,
    - the serial number of the authentication command is not checked,
    - the write of the sector trailer is all-or-nothing when the access bits
      allow a write of any of its fields,
    - the address bytes of a value block are not checked,
    - a value out of range wraps (32 bits),
    - PowerDown wakes on any I2C activity, targets are lost,
    - extended frames (LEN = 0xFF) are not supported, the MI bit of the Tg
      byte of InDataExchange is ignored,
    - when the trailer allows reading of key B (access conditions 000, 010,
      001), authentication with key B refuses memory access (data sheet
      remark of table 6), as on the real card.
------------------------------------------------------------------------------]]

local M = {}

-- status codes of the answer (UM0701 table 13)
local ST_OK = 0x00
local ST_TIMEOUT = 0x01 -- the target has not answered (NACK of the card)
local ST_PARAM = 0x10 -- invalid parameter (syntax error of the model)
local ST_AUTH = 0x14 -- Mifare: authentication error
local ST_NOTG = 0x27 -- unknown target number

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

local CARD_TYPES = {
    classic_1k = { sectors = 16, blocks = 64, atqa = 0x0004, sak = 0x08 },
    classic_4k = { sectors = 40, blocks = 256, atqa = 0x0002, sak = 0x18 },
}

local function card_new(opts)
    opts = opts or {}
    local t = CARD_TYPES[opts.type or "classic_1k"]
    if not t then
        error("pn532: unknown card type: " .. tostring(opts.type), 2)
    end
    local c = setmetatable({}, Card)
    c.type = opts.type or "classic_1k"
    c.uid = opts.uid or { 0xE2, 0x3F, 0xB8, 0x1E }
    c.sectors = t.sectors
    c.blocks = t.blocks
    c.atqa = opts.atqa or t.atqa
    c.sak = opts.sak or t.sak
    c.present = true
    c:reset()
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

function Card:block_in_sector(block)
    local s = self:sector_of(block)
    if s < 32 then
        return block % 4
    end
    return (block - 128) % 16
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
end

-- transport configuration: keys FFFFFFFFFFFF, access bits FF 07 80, user data 69
function Card:reset()
    self.mem = {}
    for i = 0, self.blocks * 16 - 1 do
        self.mem[i] = 0
    end
    for s = 0, self.sectors - 1 do
        local t = self:trailer_block(s) * 16
        for i = 0, 5 do
            self.mem[t + i] = 0xFF -- key A
        end
        self.mem[t + 6] = 0xFF
        self.mem[t + 7] = 0x07
        self.mem[t + 8] = 0x80
        self.mem[t + 9] = 0x69 -- user data (byte 9 of the trailer)
        for i = 10, 15 do
            self.mem[t + i] = 0xFF -- key B
        end
    end
    -- manufacturer block: NUID, BCC, manufacturer data (zeros)
    local bcc = 0
    for _, b in ipairs(self.uid) do
        bcc = bcc ~ b
    end
    local s = {}
    for i = 1, 4 do
        s[i] = string.char(self.uid[i] or 0)
    end
    s[5] = string.char(bcc)
    for i = 6, 16 do
        s[i] = string.char(0)
    end
    self:set_block(0, table.concat(s))
    self.auth_state = nil
    self.reg = nil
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

-- Mifare command of InDataExchange: status of the answer, DataIn
function Card:mifare(cmd, addr, data)
    if cmd == 0x60 or cmd == 0x61 then
        return self:auth(cmd == 0x60 and 0 or 1, addr, data)
    elseif cmd == 0x30 then
        return self:read_block(addr)
    elseif cmd == 0xA0 then
        return self:write_block(addr, data)
    elseif cmd == 0xA2 then
        return self:write4_block(addr, data)
    elseif cmd == 0xC1 then
        return self:inc_dec(addr, data, 1)
    elseif cmd == 0xC0 then
        return self:inc_dec(addr, data, -1)
    elseif cmd == 0xC2 then
        return self:restore(addr)
    elseif cmd == 0xB0 then
        return self:transfer(addr)
    end
    return ST_PARAM, ""
end

function Card:auth(keynum, addr, data)
    if addr >= self.blocks or #data < 10 then
        return ST_TIMEOUT
    end
    local sector = self:sector_of(addr)
    local trailer = self:get_block(self:trailer_block(sector))
    local key = data:sub(1, 6)
    local stored = keynum == 0 and trailer:sub(1, 6) or trailer:sub(11, 16)
    if key ~= stored then
        return ST_AUTH
    end
    -- the serial number (data 6..9) is not checked by the model
    self.auth_state = { sector = sector, key = keynum }
    return ST_OK
end

function Card:read_block(addr)
    if addr >= self.blocks then
        return ST_TIMEOUT, ""
    end
    local sector = self:sector_of(addr)
    local bis = self:block_in_sector(addr)
    local a = self:gate(sector)
    if not a then
        return ST_TIMEOUT, ""
    end
    if addr == 0 then
        return ST_OK, self:get_block(0) -- manufacturer block
    end
    local c1, c2, c3 = self:access(sector)
    if bis == 3 or bis == 15 then
        -- sector trailer: key A is blanked, key B when readable
        local t = self:get_block(addr)
        local tidx = c1[3] * 4 + c2[3] * 2 + c3[3]
        local out = string.rep("\0", 6) .. t:sub(7, 10)
        if cond_ok(TR_KB_RD[tidx], a.key) then
            out = out .. t:sub(11, 16)
        else
            out = out .. string.rep("\0", 6)
        end
        return ST_OK, out
    end
    local idx = c1[bis] * 4 + c2[bis] * 2 + c3[bis]
    if not cond_ok(RD[idx], a.key) then
        return ST_TIMEOUT, ""
    end
    return ST_OK, self:get_block(addr)
end

function Card:write_block(addr, data)
    if addr >= self.blocks or #data ~= 16 then
        return ST_TIMEOUT
    end
    local sector = self:sector_of(addr)
    local bis = self:block_in_sector(addr)
    local a = self:gate(sector)
    if not a or addr == 0 then
        return ST_TIMEOUT -- manufacturer block is read only
    end
    local c1, c2, c3 = self:access(sector)
    if bis == 3 or bis == 15 then
        -- sector trailer: the write is allowed when the access bits permit a
        -- write of any field with the authenticated key (simplified)
        local tidx = c1[3] * 4 + c2[3] * 2 + c3[3]
        if not (cond_ok(TR_KA_WR[tidx], a.key) or cond_ok(TR_AB_WR[tidx], a.key) or cond_ok(TR_KB_WR[tidx], a.key)) then
            return ST_TIMEOUT
        end
        self:set_block(addr, data)
        return ST_OK
    end
    local idx = c1[bis] * 4 + c2[bis] * 2 + c3[bis]
    if not cond_ok(WR[idx], a.key) then
        return ST_TIMEOUT
    end
    self:set_block(addr, data)
    return ST_OK
end

function Card:write4_block(addr, data)
    if addr >= self.blocks or #data ~= 4 then
        return ST_TIMEOUT
    end
    local sector = self:sector_of(addr)
    local bis = self:block_in_sector(addr)
    local a = self:gate(sector)
    if not a or addr == 0 then
        return ST_TIMEOUT
    end
    local c1, c2, c3 = self:access(sector)
    if bis == 3 or bis == 15 then
        local tidx = c1[3] * 4 + c2[3] * 2 + c3[3]
        if not (cond_ok(TR_KA_WR[tidx], a.key) or cond_ok(TR_AB_WR[tidx], a.key) or cond_ok(TR_KB_WR[tidx], a.key)) then
            return ST_TIMEOUT
        end
    else
        local idx = c1[bis] * 4 + c2[bis] * 2 + c3[bis]
        if not cond_ok(WR[idx], a.key) then
            return ST_TIMEOUT
        end
    end
    for i = 1, 4 do
        self.mem[addr * 16 + i - 1] = data:byte(i)
    end
    return ST_OK
end

function Card:inc_dec(addr, data, sign)
    if addr >= self.blocks or #data ~= 4 then
        return ST_TIMEOUT
    end
    local sector = self:sector_of(addr)
    local bis = self:block_in_sector(addr)
    local a = self:gate(sector)
    if not a or bis == 3 or bis == 15 then
        return ST_TIMEOUT -- value operations are for data blocks
    end
    local v = self:value_block(addr)
    if not v then
        return ST_TIMEOUT
    end
    local c1, c2, c3 = self:access(sector)
    local idx = c1[bis] * 4 + c2[bis] * 2 + c3[bis]
    if not cond_ok(INC[idx], a.key) then
        return ST_TIMEOUT
    end
    local op = wrap32(u32(data, 1))
    self.reg = wrap32(v + sign * op)
    return ST_OK
end

function Card:restore(addr)
    if addr >= self.blocks then
        return ST_TIMEOUT
    end
    local sector = self:sector_of(addr)
    local bis = self:block_in_sector(addr)
    local a = self:gate(sector)
    if not a or bis == 3 or bis == 15 then
        return ST_TIMEOUT
    end
    local v = self:value_block(addr)
    if not v then
        return ST_TIMEOUT
    end
    local c1, c2, c3 = self:access(sector)
    local idx = c1[bis] * 4 + c2[bis] * 2 + c3[bis]
    if not cond_ok(DTR[idx], a.key) then
        return ST_TIMEOUT
    end
    self.reg = v
    return ST_OK
end

function Card:transfer(addr)
    if addr >= self.blocks or self.reg == nil then
        return ST_TIMEOUT
    end
    local sector = self:sector_of(addr)
    local bis = self:block_in_sector(addr)
    local a = self:gate(sector)
    if not a or bis == 3 or bis == 15 then
        return ST_TIMEOUT
    end
    if not self:value_block(addr) then
        return ST_TIMEOUT
    end
    local c1, c2, c3 = self:access(sector)
    local idx = c1[bis] * 4 + c2[bis] * 2 + c3[bis]
    if not cond_ok(DTR[idx], a.key) then
        return ST_TIMEOUT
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
    return ST_OK
end

------------------------------------------------------------------------------
-- PN532
------------------------------------------------------------------------------

local PN532 = {}
PN532.__index = PN532

local ACK_FRAME = string.char(0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00)

local function build_frame(tfi, data)
    -- LEN counts the TFI and the data (PD0..PDn)
    local len = 1 + #data
    local lcs = -len & 0xFF
    local sum = tfi
    for i = 1, #data do
        sum = sum + data:byte(i)
    end
    local dcs = -sum & 0xFF
    return string.char(0x00, 0x00, 0xFF, len, lcs, tfi) .. data .. string.char(dcs, 0x00)
end

function M.new(opts)
    opts = opts or {}
    local nfc = setmetatable({}, PN532)
    nfc.powered_down = false
    nfc.targets = {}
    if opts.card == false then
        nfc.card = nil
    elseif opts.card == true or opts.card == nil then
        nfc.card = card_new()
    else
        nfc.card = card_new(opts.card)
    end
    return nfc
end

function PN532:card_present(present)
    if present == nil then
        return self.card ~= nil and self.card.present
    end
    if self.card then
        self.card.present = present and true or false
        if not present then
            self.card.auth_state = nil -- the card left the field: authentication is lost
        end
    end
    return self
end

-- answer frame queued for the host (PD0 = command code + 1)
function PN532:answer(cmd, params)
    self.txq = self.txq or {}
    self.txq[#self.txq + 1] = build_frame(0xD5, string.char(cmd + 1) .. (params or ""))
end

function PN532:command(pd)
    local cmd = pd:byte(1)
    local p = pd:sub(2)

    -- ACK of the command frame
    self.txq = self.txq or {}
    self.txq[#self.txq + 1] = ACK_FRAME

    if cmd == 0x02 then -- GetFirmwareVersion: IC, Ver, Rev, Support
        self:answer(0x02, string.char(0x32, 0x01, 0x05, 0x07))
    elseif cmd == 0x14 then -- SAMConfiguration: mode, timeout, irq
        local mode = p:byte(1)
        if not mode or mode < 1 or mode > 4 or (mode == 2 and #p < 2) then
            self:answer(0x14, string.char(ST_PARAM))
        else
            self:answer(0x14)
        end
    elseif cmd == 0x16 then -- PowerDown: wake up enable, generate irq
        if #p < 1 then
            self:answer(0x16, string.char(ST_PARAM))
        else
            self:answer(0x16, string.char(ST_OK))
            self.powered_down = true
            self.targets = {}
        end
    elseif cmd == 0x32 then -- RFConfiguration: config item, value
        self:answer(0x32, string.char(ST_OK))
    elseif cmd == 0x4A then -- InListPassiveTarget: MaxTg, BrTy, [InitiatorData]
        self:list_passive(p)
    elseif cmd == 0x40 then -- InDataExchange: Tg, DataOut
        self:data_exchange(p)
    else
        self:answer(cmd, string.char(ST_PARAM))
    end
end

function PN532:list_passive(p)
    local max_tg = p:byte(1)
    local br_ty = p:byte(2)
    if not max_tg or not br_ty then
        self:answer(0x4A, string.char(ST_PARAM))
        return
    end
    if br_ty == 0 or br_ty == 3 then
        if max_tg < 1 or max_tg > 2 then
            self:answer(0x4A, string.char(ST_PARAM))
            return
        end
    elseif br_ty == 4 then
        if max_tg < 1 or max_tg > 1 then
            self:answer(0x4A, string.char(ST_PARAM))
            return
        end
    elseif br_ty ~= 1 and br_ty ~= 2 then
        self:answer(0x4A, string.char(ST_PARAM))
        return
    end

    -- previous targets are lost
    self.targets = {}
    local nb = 0
    if br_ty == 0 and self.card and self.card.present then
        local known = true
        if #p > 2 then
            -- InitiatorData: UID (or part of it) of the wanted card
            local filt = p:sub(3)
            known = #filt == #self.card.uid
            if known then
                for i = 1, #filt do
                    if filt:byte(i) ~= self.card.uid[i] then
                        known = false
                        break
                    end
                end
            end
        end
        if known then
            nb = 1
            self.targets[1] = { card = self.card }
        end
    end

    local out = string.char(nb)
    if nb == 1 then
        out = out
            .. string.char(1) -- Tg
            .. string.char((self.card.atqa >> 8) & 0xFF, self.card.atqa & 0xFF) -- SENS_RES, MSB first
            .. string.char(self.card.sak) -- SEL_RES
            .. string.char(#self.card.uid)
        for _, b in ipairs(self.card.uid) do
            out = out .. string.char(b)
        end
    end
    self:answer(0x4A, out)
end

function PN532:data_exchange(p)
    if #p < 1 then
        self:answer(0x40, string.char(ST_PARAM))
        return
    end
    -- the MI bit (bit 6) of Tg is ignored by the model
    local target = self.targets[p:byte(1) & 0x3F]
    if not target then
        self:answer(0x40, string.char(ST_NOTG))
        return
    end
    local card = target.card
    if not card or not card.present then
        self:answer(0x40, string.char(ST_TIMEOUT)) -- the card is gone
        return
    end
    local dout = p:sub(2)
    if #dout < 2 then
        self:answer(0x40, string.char(ST_PARAM))
        return
    end
    local cmd = dout:byte(1)
    local addr = dout:byte(2)
    local data = dout:sub(3)

    -- bad number of data of the command (syntax error conditions, UM0701)
    local want
    if cmd == 0x60 or cmd == 0x61 then
        want = 10 -- key (6) + serial number (4)
    elseif cmd == 0x30 or cmd == 0xB0 or cmd == 0xC2 then
        want = 0
    elseif cmd == 0xA0 then
        want = 16
    elseif cmd == 0xA2 or cmd == 0xC1 or cmd == 0xC0 then
        want = 4
    else
        want = -1 -- incorrect Cmd value
    end
    if want < 0 or #data ~= want then
        self:answer(0x40, string.char(ST_PARAM))
        return
    end

    local status, din = card:mifare(cmd, addr, data)
    self:answer(0x40, string.char(status) .. (din or ""))
end

-- I2C device of the PN532
local function pn532_device(nfc)
    local dev = {}

    function dev:select(read)
        nfc.powered_down = false -- any I2C activity wakes the PN532 up
        if not read then
            dev.rx = {}
            dev.rx_len = nil
            dev.rx_bad = false
        end
        return true
    end

    function dev:write(byte)
        local rx = dev.rx
        rx[#rx + 1] = byte
        local n = #rx
        if dev.rx_bad then
            return true
        end
        if n == 3 then
            -- preamble and start code
            if rx[1] ~= 0 or rx[2] ~= 0 or rx[3] ~= 0xFF then
                dev.rx_bad = true
            end
        elseif n == 4 then
            dev.rx_len = rx[4]
            if dev.rx_len == 0xFF then
                dev.rx_bad = true -- extended frame is not supported
            elseif dev.rx_len < 2 then
                dev.rx_bad = true
            end
        elseif n == 5 then
            if (dev.rx_len + rx[5]) & 0xFF ~= 0 then
                dev.rx_bad = true
            end
        elseif n == 6 then
            if rx[6] ~= 0xD4 then
                dev.rx_bad = true
            end
        elseif dev.rx_len and n >= dev.rx_len + 7 then
            -- complete frame: data (PD0..PDn), DCS, postamble
            local sum = 0
            for i = 6, dev.rx_len + 5 do
                sum = sum + rx[i]
            end
            local dcs = rx[dev.rx_len + 6]
            local post = rx[dev.rx_len + 7]
            dev.rx = {}
            if (sum + dcs) & 0xFF == 0 and post == 0 then
                local s = {}
                for i = 7, dev.rx_len + 5 do
                    s[#s + 1] = string.char(rx[i])
                end
                nfc:command(table.concat(s))
            end
        end
        return true
    end

    function dev:read()
        -- a frame completely read is finished: the next read returns the
        -- status byte of the next frame (ESPHome reads [status][frame])
        if dev.rd_frame ~= nil and dev.rd_pos >= #dev.rd_frame then
            dev.rd_frame = nil
        end
        -- status byte first: 1 = frame available, 0 = not ready
        if dev.rd_frame == nil then
            local q = nfc.txq
            if q and #q > 0 then
                dev.rd_frame = table.remove(q, 1)
                dev.rd_pos = 0
                return 0x01
            end
            return 0x00
        end
        dev.rd_pos = dev.rd_pos + 1
        return dev.rd_frame:byte(dev.rd_pos)
    end

    return dev
end

function PN532:attach(bus, address)
    i2c.attach(bus or "I2C:0", address or 0x24, pn532_device(self))
    return self
end

return M
