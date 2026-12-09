--[[----------------------------------------------------------------------------
  PN532 NFC controller model (I2C slave, firmware V1.6, UM0701-02). The cards
  in its RF field are models/nfctag.lua.

  Host link (I2C, 7-bit address 0x24): command frames 00 00 FF LEN LCS D4
  PD0..PDn DCS 00. Every read transaction starts with the status byte (bit 0
  RDY: 1 = a frame is ready) followed by the frame. A frame read completely is
  consumed (the next one follows); a read stopped before the end of the frame
  leaves it to be read again from its beginning, so the host may read the
  status byte alone, or the header first and the whole frame later. After a
  command the PN532 sends the ACK frame (00 00 FF 00 FF 00), then the
  response frame, or the syntax error frame (00 00 FF 01 FF 7F 81 00) when
  the command is unknown or its parameters are wrong. A new command discards
  the frames not read yet and aborts a command waiting for a card. The ACK
  frame of the host aborts the waiting command, the NACK frame (00 00 FF FF
  00 00) sends the last frame again. P70_IRQ (option irq) is low while a frame
  is ready, when SAMConfiguration has not disabled it.

  Usage:
    local pn532 = require("models.pn532")
    local nfctag = require("models.nfctag")
    local nfc = pn532.new({ irq = "PD2" }):attach("I2C:0", 0x24)  -- with a Classic 1K card

    local reader = pn532.new({ card = false }):attach("I2C:1", 0x24)
    nfctag.new({ type = "ultralight" }):attach(reader)

  Options of new():
    card       card in the field: false (no card), true or nil (MIFARE Classic
               1K with transport configuration), or a table of options of
               nfctag.new()
    irq        P70_IRQ pin (e.g. "PD2"), not connected when nil
    registers  table of register values {[address] = value} overriding the
               defaults (CIU_Version 0x6327 = 0x80, CIU_RFCfg 0x6316 = 0x59,
               other registers read 0x00)

  Methods:
    nfc:attach(bus, address)        connect to bus (address: 7-bit, default 0x24)
    nfc.card                        the card attached (models/nfctag.lua) or nil;
                                    one card is in the field, a card attached
                                    replaces the previous one
    nfc:insert(opts)                nfctag.new(opts):attach(nfc), returns the card
    nfc:card_present([bool])        nfc.card in the field: get or set
    nfc:power()                     true when the PN532 is not in Power Down
    nfc:wake()                      wake-up by a source other than I2C (e.g.
                                    INT0, RF field)

  Commands: GetFirmwareVersion (0x02), GetGeneralStatus (0x04),
  ReadRegister (0x06), WriteRegister (0x08), ReadGPIO (0x0C), WriteGPIO
  (0x0E), SetParameters (0x12), SAMConfiguration (0x14), PowerDown (0x16),
  RFConfiguration (0x32), InDataExchange (0x40), InDeselect (0x44),
  InListPassiveTarget (0x4A), InRelease (0x52), InSelect (0x54), InAutoPoll
  (0x60). Other commands answer the syntax error frame.

  InListPassiveTarget detects the card at 106 kbps type A (BrTy 0) only. With
  no card it answers NbTg = 0, or with MxRtyPassiveActivation = 0xFF (the
  value after reset, RFConfiguration item 5) it waits for a card. InAutoPoll
  (types 0x00 and 0x10 detect the card) waits PollNr * Period * 150 ms for a
  card, without end for PollNr = 0xFF.

  PowerDown enters the Power Down mode when its response has been read: the
  RF field is off and the targets are lost. With the I2C wake-up source (bit 7
  of WakeUpEnable) the address of the PN532 wakes it up, without it the
  PN532 does not acknowledge its address until nfc:wake().

  InDataExchange with the Mifare DataOut format (UM0701 7.3.8), commands of
  the card (see models/nfctag.lua): 0x60/0x61 authentication A/B (Addr + key
  (6) + serial number (4)), 0x30 read (16 bytes), 0xA0 write (16 bytes), 0xA2
  write (4 bytes), 0xC1/0xC0 increment/decrement (operand of 4 bytes, LSB
  first), 0xC2 restore, 0xB0 transfer. Status of the answer: 0x00 OK, 0x01
  NACK or no answer of the card, 0x02 CRC error, 0x03 parity error, 0x10 bad
  DataOut, 0x14 authentication error, 0x27 unknown target. A deselected
  target is selected again by InDataExchange.

  Simplifications:
    - the timing of the commands and of the RF communication is not
      simulated (except InAutoPoll), the answer is ready at once,
    - extended frames (LEN = 0xFF) are not supported, the MI bit of the Tg
      byte of InDataExchange is ignored,
    - settings of RFConfiguration (except the RF field and MaxRetries),
      SetParameters and registers have no effect on the RF communication,
    - the GPIO of ReadGPIO/WriteGPIO are not connected to pins.
------------------------------------------------------------------------------]]

local nfctag = require("models.nfctag")

local M = {}

-- status codes of the answer (UM0701 table 13)
local ST_OK = 0x00
local ST_TIMEOUT = 0x01 -- the target has not answered (NACK of the card)
local ST_CRC = 0x02 -- CRC error
local ST_PARITY = 0x03 -- parity error
local ST_PARAM = 0x10 -- invalid parameter (bad DataOut of a Mifare command)
local ST_AUTH = 0x14 -- Mifare: authentication error
local ST_NOTG = 0x27 -- unknown target number

------------------------------------------------------------------------------
-- PN532
------------------------------------------------------------------------------

local PN532 = {}
PN532.__index = PN532

local ACK_FRAME = string.char(0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00)
local ERROR_FRAME = string.char(0x00, 0x00, 0xFF, 0x01, 0xFF, 0x7F, 0x81, 0x00)

-- register values after reset (others read 0x00)
local DEFAULT_REGS = {
    [0x6316] = 0x59, -- CIU_RFCfg
    [0x6327] = 0x80, -- CIU_Version
}

-- data length of the items of RFConfiguration (7.3.1)
local RFCFG_LEN = { [0x01] = 1, [0x02] = 3, [0x04] = 1, [0x05] = 3, [0x0A] = 11, [0x0B] = 8, [0x0C] = 3, [0x0D] = 9 }

-- target types of InAutoPoll (7.3.13)
local AUTOPOLL_TYPES = {
    [0x00] = true, [0x01] = true, [0x02] = true, [0x03] = true, [0x04] = true,
    [0x10] = true, [0x11] = true, [0x12] = true, [0x20] = true, [0x23] = true,
    [0x40] = true, [0x41] = true, [0x42] = true, [0x80] = true, [0x81] = true, [0x82] = true,
}
local AUTOPOLL_MIFARE = 0x10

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
    nfc.irq = opts.irq
    nfc.regs = {}
    for a, v in pairs(DEFAULT_REGS) do
        nfc.regs[a] = v
    end
    for a, v in pairs(opts.registers or {}) do
        nfc.regs[a] = v & 0xFF
    end
    nfc.txq = {}
    nfc.targets = {}
    nfc.powered_down = false
    nfc.wake_enable = 0
    nfc.retries = { atr = 0xFF, psl = 0x01, passive = 0xFF }
    nfc.p3, nfc.p7 = 0x3F, 0x06
    nfc.params = 0x00
    nfc.err = 0x00
    nfc.field = false
    nfc.sam_irq = true
    nfc:update_irq()
    if opts.card ~= false then
        nfctag.new(type(opts.card) == "table" and opts.card or nil):attach(nfc)
    end
    return nfc
end

-- P70_IRQ: low while a frame is ready
function PN532:update_irq()
    if self.irq then
        gpio.set(self.irq, not (self.sam_irq and #self.txq > 0))
    end
end

function PN532:queue(frame)
    self.txq[#self.txq + 1] = frame
    self:update_irq()
end

-- response frame (PD0 = command code + 1)
function PN532:answer(cmd, params)
    self:queue(build_frame(0xD5, string.char(cmd + 1) .. (params or "")))
end

function PN532:syntax_error()
    self:queue(ERROR_FRAME)
end

-- a frame read completely by the host
function PN532:consumed()
    self.last = table.remove(self.txq, 1)
    if self.pd_after and self.last ~= ACK_FRAME then
        -- PowerDown: the mode is entered when its response has been sent
        self.pd_after = nil
        self.powered_down = true
        self.targets = {}
        self.field = false
    end
    self:update_irq()
end

function PN532:power()
    return not self.powered_down
end

function PN532:wake()
    self.powered_down = false
    return self
end

-- interface of the card models (models/nfctag.lua): one card in the field
function PN532:card_enter(card)
    local old = self.card
    self.card = card
    if old and old ~= card then
        old:detach()
    end
    self:poll_pending()
end

function PN532:card_leave(card)
    if self.card == card then
        self.card = nil -- the targets stay, they do not answer
    end
end

function PN532:card_changed(card)
    if card == self.card and card.present then
        self:poll_pending() -- a card brought in completes a waiting command
    end
end

function PN532:card_present(present)
    if present == nil then
        return self.card ~= nil and self.card.present
    end
    if self.card then
        self.card:set_present(present)
    end
    return self
end

function PN532:insert(opts)
    return nfctag.new(opts):attach(self)
end

-- the card detected at 106 kbps type A (selected), or nil
function PN532:detect(filter)
    local c = self.card
    if not c then
        return nil
    end
    if filter and #filter > 0 then
        -- InitiatorData: UID of the wanted card
        if #filter ~= #c.uid then
            return nil
        end
        for i = 1, #filter do
            if filter:byte(i) ~= c.uid[i] then
                return nil
            end
        end
    end
    if not c:select() then
        return nil
    end
    self.targets = { [1] = { card = c } }
    return c
end

-- target data of InListPassiveTarget: Tg, SENS_RES, SEL_RES, NFCIDLength, NFCID1
local function target_data(c)
    local t = { string.char(1, (c.atqa >> 8) & 0xFF, c.atqa & 0xFF, c.sak, #c.uid) }
    for _, b in ipairs(c.uid) do
        t[#t + 1] = string.char(b)
    end
    return table.concat(t)
end

-- complete a command waiting for a card
function PN532:poll_pending()
    local p = self.pending
    if not p then
        return
    end
    if p.cmd == 0x4A then
        local c = p.br_ty == 0 and self:detect(p.filter)
        if c then
            self.pending = nil
            self:answer(0x4A, string.char(1) .. target_data(c))
        end
    elseif p.cmd == 0x60 then
        local c = p.mifare and self:detect()
        if c then
            self:end_pending()
            local td = target_data(c)
            self:answer(0x60, string.char(1, AUTOPOLL_MIFARE, #td) .. td)
        end
    end
end

function PN532:end_pending()
    if self.pending and self.pending.timer then
        self.pending.timer:stop()
    end
    self.pending = nil
end

-- commands -------------------------------------------------------------------

local CMD = {}

CMD[0x02] = function(self) -- GetFirmwareVersion: IC, Ver, Rev, Support
    self:answer(0x02, string.char(0x32, 0x01, 0x06, 0x07))
end

CMD[0x04] = function(self) -- GetGeneralStatus: Err, Field, NbTg, [Tg BrRx BrTx Type], SAM
    local n, t = 0, {}
    for tg = 1, 2 do
        if self.targets[tg] then
            n = n + 1
            t[#t + 1] = string.char(tg, 0x00, 0x00, 0x00) -- 106 kbps, Mifare/ISO14443A
        end
    end
    self:answer(0x04, string.char(self.err, self.field and 1 or 0, n) .. table.concat(t) .. string.char(0x00))
end

CMD[0x06] = function(self, p) -- ReadRegister: ADR (MSB, LSB) ...
    if #p == 0 or #p % 2 ~= 0 then
        return self:syntax_error()
    end
    local t = {}
    for i = 1, #p, 2 do
        t[#t + 1] = string.char(self.regs[(p:byte(i) << 8) | p:byte(i + 1)] or 0)
    end
    self:answer(0x06, table.concat(t))
end

CMD[0x08] = function(self, p) -- WriteRegister: ADR (MSB, LSB), VAL ...
    if #p == 0 or #p % 3 ~= 0 then
        return self:syntax_error()
    end
    for i = 1, #p, 3 do
        self.regs[(p:byte(i) << 8) | p:byte(i + 1)] = p:byte(i + 2)
    end
    self:answer(0x08)
end

CMD[0x0C] = function(self) -- ReadGPIO: P3, P7, I0I1 (I2C: I0 = 1, I1 = 0)
    self:answer(0x0C, string.char(self.p3, self.p7, 0x01))
end

CMD[0x0E] = function(self, p) -- WriteGPIO: P3, P7 (bit 7: validation)
    if #p ~= 2 then
        return self:syntax_error()
    end
    if p:byte(1) & 0x80 ~= 0 then
        self.p3 = p:byte(1) & 0x3F
    end
    if p:byte(2) & 0x80 ~= 0 then
        self.p7 = p:byte(2) & 0x06
    end
    self:answer(0x0E)
end

CMD[0x12] = function(self, p) -- SetParameters: Flags
    if #p ~= 1 then
        return self:syntax_error()
    end
    self.params = p:byte(1)
    self:answer(0x12)
end

CMD[0x14] = function(self, p) -- SAMConfiguration: Mode, [Timeout], [IRQ]
    local mode = p:byte(1)
    if not mode or mode < 1 or mode > 4 or #p > 3 or (mode == 2 and #p < 2) then
        return self:syntax_error()
    end
    self.sam_irq = (p:byte(3) or 1) ~= 0
    self:answer(0x14)
end

CMD[0x16] = function(self, p) -- PowerDown: WakeUpEnable, [GenerateIRQ]
    if #p < 1 or #p > 2 then
        return self:syntax_error()
    end
    self.wake_enable = p:byte(1)
    self.pd_after = true
    self:answer(0x16, string.char(ST_OK))
end

CMD[0x32] = function(self, p) -- RFConfiguration: CfgItem, ConfigurationData
    local item = p:byte(1)
    if not item or RFCFG_LEN[item] ~= #p - 1 then
        return self:syntax_error()
    end
    if item == 0x01 then -- RF field: bit 1 RF on
        self.field = p:byte(2) & 0x02 ~= 0
        if not self.field then
            self.targets = {}
        end
    elseif item == 0x05 then -- MaxRetries: MxRtyATR, MxRtyPSL, MxRtyPassiveActivation
        self.retries = { atr = p:byte(2), psl = p:byte(3), passive = p:byte(4) }
    end
    self:answer(0x32)
end

-- target of Tg (0x00: all targets), status of the command
local function each_target(self, tg, fn)
    if tg == 0 then
        for n, t in pairs(self.targets) do
            fn(n, t)
        end
        return ST_OK
    end
    local t = self.targets[tg]
    if not t then
        return ST_NOTG
    end
    fn(tg, t)
    return ST_OK
end

CMD[0x44] = function(self, p) -- InDeselect: Tg
    if #p ~= 1 then
        return self:syntax_error()
    end
    local st = each_target(self, p:byte(1), function(_, t)
        t.deselected = true
        t.card:halt()
    end)
    self:answer(0x44, string.char(st))
end

CMD[0x52] = function(self, p) -- InRelease: Tg
    if #p ~= 1 then
        return self:syntax_error()
    end
    local st = each_target(self, p:byte(1), function(n, t)
        self.targets[n] = nil
        t.card:halt()
    end)
    self:answer(0x52, string.char(st))
end

-- the card of a target in the field and answering, selected again when it
-- was deselected
local function reachable(self, t)
    local c = t.card
    if c ~= self.card then
        return nil
    end
    if t.deselected then
        if not c:select() then
            return nil
        end
        t.deselected = nil
    end
    return c
end

CMD[0x54] = function(self, p) -- InSelect: Tg
    if #p ~= 1 then
        return self:syntax_error()
    end
    local t = self.targets[p:byte(1)]
    local st = ST_NOTG
    if t then
        st = ST_TIMEOUT
        if reachable(self, t) and t.card:select() then
            st = ST_OK
        end
    end
    self.err = st ~= ST_OK and st or self.err
    self:answer(0x54, string.char(st))
end

CMD[0x4A] = function(self, p) -- InListPassiveTarget: MaxTg, BrTy, [InitiatorData]
    local max_tg, br_ty = p:byte(1), p:byte(2)
    if not max_tg or not br_ty then
        return self:syntax_error()
    end
    if br_ty == 0 or br_ty == 3 then
        if max_tg < 1 or max_tg > 2 then
            return self:syntax_error()
        end
    elseif br_ty == 4 then
        if max_tg ~= 1 then
            return self:syntax_error()
        end
    elseif br_ty ~= 1 and br_ty ~= 2 then
        return self:syntax_error()
    end
    self.targets = {}
    self.field = true
    local c = br_ty == 0 and self:detect(p:sub(3))
    if c then
        self:answer(0x4A, string.char(1) .. target_data(c))
    elseif self.retries.passive == 0xFF then
        self.pending = { cmd = 0x4A, br_ty = br_ty, filter = p:sub(3) } -- wait for a card
    else
        self:answer(0x4A, string.char(0))
    end
end

CMD[0x60] = function(self, p) -- InAutoPoll: PollNr, Period, Type1..TypeN
    local poll_nr, period = p:byte(1), p:byte(2)
    local ntypes = #p - 2
    if not poll_nr or poll_nr == 0 or not period or period < 1 or period > 0x0F or ntypes < 1 or ntypes > 15 then
        return self:syntax_error()
    end
    local mifare = false
    for i = 3, #p do
        local ty = p:byte(i)
        if not AUTOPOLL_TYPES[ty] then
            return self:syntax_error()
        end
        if ty == 0x00 or ty == 0x10 then
            mifare = true
        end
    end
    self.targets = {}
    self.field = true
    self.pending = { cmd = 0x60, mifare = mifare }
    self:poll_pending()
    if self.pending and poll_nr ~= 0xFF then
        local pending = self.pending
        pending.timer = host.timer(poll_nr * period * 150, function()
            if self.pending == pending then
                self.pending = nil
                self:answer(0x60, string.char(0))
            end
        end)
    end
end

-- status of the results of the card
local CARD_STATUS = { ok = ST_OK, nack = ST_TIMEOUT, timeout = ST_TIMEOUT, crc = ST_CRC, parity = ST_PARITY, auth = ST_AUTH }

-- Mifare commands of InDataExchange: number of bytes after Addr
local MIFARE_DATA = { [0x60] = 10, [0x61] = 10, [0x30] = 0, [0xB0] = 0, [0xC2] = 0, [0xA0] = 16, [0xA2] = 4, [0xC1] = 4, [0xC0] = 4 }

CMD[0x40] = function(self, p) -- InDataExchange: Tg, DataOut
    if #p < 1 then
        return self:syntax_error()
    end
    local st, din
    -- the MI bit (bit 6) of Tg is ignored by the model
    local t = self.targets[p:byte(1) & 0x3F]
    if not t then
        st = ST_NOTG
    else
        local c = reachable(self, t)
        local dout = p:sub(2)
        local cmd = dout:byte(1)
        if not c then
            st = ST_TIMEOUT -- the card is gone
        elseif #dout < 2 or MIFARE_DATA[cmd] ~= #dout - 2 then
            st = ST_PARAM
        else
            local r
            r, din = c:exchange(cmd, dout:byte(2), dout:sub(3))
            st = CARD_STATUS[r]
        end
    end
    if st ~= ST_OK then
        self.err = st
    end
    self:answer(0x40, string.char(st) .. (din or ""))
end

-- information frame of the host
function PN532:command(pd)
    local cmd = pd:byte(1)
    -- a new command discards the frames not read and aborts a waiting command
    self:end_pending()
    self.txq = {}
    self:queue(ACK_FRAME)
    local fn = CMD[cmd]
    if fn then
        fn(self, pd:sub(2))
    else
        self:syntax_error()
    end
end

-- I2C device of the PN532 -----------------------------------------------------

local function pn532_device(nfc)
    local dev = {}

    function dev:select(read)
        if nfc.powered_down then
            if nfc.wake_enable & 0x80 == 0 then
                return false -- I2C is not a wake-up source: address NACK
            end
            nfc.powered_down = false -- woken up by its address
        end
        dev.reading = read
        if read then
            dev.frame = nil
            dev.pos = -1 -- status byte first
        else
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
        elseif n == 5 then
            if dev.rx_len == 0x00 and rx[5] == 0xFF then
                dev.ack = true -- ACK frame of the host
            elseif dev.rx_len == 0xFF and rx[5] == 0x00 then
                dev.nack = true -- NACK frame of the host
            elseif dev.rx_len < 2 or (dev.rx_len + rx[5]) & 0xFF ~= 0 then
                dev.rx_bad = true -- bad length or LCS, extended frame
            end
        elseif n == 6 and (dev.ack or dev.nack) then
            if rx[6] == 0x00 then
                if dev.ack then
                    nfc:end_pending() -- abort of the command
                elseif nfc.last then
                    table.insert(nfc.txq, 1, nfc.last) -- send the last frame again
                    nfc:update_irq()
                end
            end
            dev.ack, dev.nack, dev.rx_bad = nil, nil, true
        elseif n == 6 then
            if rx[6] ~= 0xD4 then
                dev.rx_bad = true
            end
        elseif dev.rx_len and n >= dev.rx_len + 7 then
            -- complete frame: data (PD0..PDn), DCS, postamble; a frame with
            -- a bad checksum is ignored (no ACK)
            local sum = 0
            for i = 6, dev.rx_len + 5 do
                sum = sum + rx[i]
            end
            local dcs = rx[dev.rx_len + 6]
            local post = rx[dev.rx_len + 7]
            dev.rx_bad = true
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
        if dev.pos < 0 then
            -- status byte: RDY = a frame is ready
            dev.pos = 0
            dev.frame = nfc.txq[1]
            return dev.frame and 0x01 or 0x00
        end
        if not dev.frame then
            return 0x00
        end
        dev.pos = dev.pos + 1
        return dev.frame:byte(dev.pos) or 0x00
    end

    function dev:stop()
        if dev.reading and dev.frame and dev.pos >= #dev.frame and nfc.txq[1] == dev.frame then
            nfc:consumed()
        end
        dev.reading = nil
        dev.frame = nil
    end

    return dev
end

function PN532:attach(bus, address)
    i2c.attach(bus or "I2C:0", address or 0x24, pn532_device(self))
    return self
end


return M
