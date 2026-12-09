--[[----------------------------------------------------------------------------
  PN532 NFC controller test executed in dnx RTOS (lua program) with board
  boards/test.lua: PN532 on I2C:0 (0x24, P70_IRQ -> PD2) with a simulated
  card. The test is the host controller of the PN532: it sends the frames of
  UM0701 (00 00 FF LEN LCS D4 PD0..PDn DCS 00) over I2C and reads the answers
  as the drivers do (status byte and frame in one read transaction). The card
  (models/nfctag.lua) is controlled by the test control device (I2C:0 0x30):
  "nfc card <0|1>", "nfc reset", "nfc insert <type> [<UID>|-] [ro] [file]",
  "nfc detach", "nfc attach", "nfc keys <A|-> <B|->", "nfc fault <name>
  <0|1>", "nfc stats", "nfc wake", "nfc power", "nfc block <n>", "nfc page
  <n>".
------------------------------------------------------------------------------]]

local T = require("testlib")
local test, expect = T.test, T.expect

local GPIOD = "/dev/gpiod"
local IRQ_PIN = 2 -- PD2

-- I2C device file (as in tests/ds2482.lua) ------------------------------------------------
local Dev = {}
Dev.__index = Dev

local function device(path)
    local f, err = io.open(path, "r+b")
    if not f then
        error(path .. ": " .. tostring(err), 2)
    end
    f:setvbuf("no")
    return setmetatable({ f = f, path = path }, Dev)
end

function Dev:write(s)
    self.f:seek("set", 0)
    local ok, err = self.f:write(s)
    return ok ~= nil, err
end

function Dev:read(n)
    self.f:seek("set", 0)
    local s, err = self.f:read(n)
    if not s then
        error(self.path .. ": read: " .. tostring(err), 2)
    end
    return s
end

function Dev:close()
    self.f:close()
end

local nfc, ctl

-- command of the test control device (I2C:0 0x30), returns the response
local function control(cmd)
    local ok, err = ctl:write(cmd)
    expect(ok, "control: " .. tostring(err))
    local r = ctl:read(1024):match("^[^%z]*")
    if r:find("^error") then
        error("control '" .. cmd .. "': " .. r, 2)
    end
    return r
end

-- P70_IRQ level (true: high)
local function irq()
    local f = assert(io.open(GPIOD, "rb"))
    f:setvbuf("no")
    local s = assert(f:read(4))
    f:close()
    return (string.unpack("<I4", s) >> IRQ_PIN) & 1 == 1
end

local function hex(s)
    return (tostring(s):gsub(".", function(c)
        return string.format("%02X", c:byte())
    end))
end

local function unhex(h)
    return (h:gsub("%s", ""):gsub("%x%x", function(x)
        return string.char(tonumber(x, 16))
    end))
end

-- PN532 frames ----------------------------------------------------------------------------------
local ACK = unhex("00 00 FF 00 FF 00")
local NACK = unhex("00 00 FF FF 00 00")
local SYNTAX_ERROR = unhex("00 00 FF 01 FF 7F 81 00")

-- information frame of the host with data PD0..PDn
local function frame(pd)
    local len = #pd + 1 -- TFI D4 + PD0..PDn
    local sum = 0xD4
    for i = 1, #pd do
        sum = sum + pd:byte(i)
    end
    return string.char(0x00, 0x00, 0xFF, len, -len & 0xFF, 0xD4) .. pd .. string.char(-sum & 0xFF, 0x00)
end

local function send(pd)
    local ok, err = nfc:write(frame(pd))
    expect(ok, "write: " .. tostring(err))
end

-- status byte (RDY) of a read transaction of 1 byte
local function ready()
    return nfc:read(1):byte() & 1 == 1
end

-- wait for a frame (status RDY), returns false on timeout
local function wait_ready(ms)
    for _ = 1, ms or 100 do
        if ready() then
            return true
        end
        T.msleep(1)
    end
    return false
end

-- read a frame: the header is read first (the frame is not consumed), then
-- the whole frame in one transaction; returns the frame without the status
-- byte, nil when no frame is ready
local function read_frame(ms)
    if not wait_ready(ms) then
        return nil
    end
    local hdr = nfc:read(6) -- status 00 00 FF LEN LCS
    expect(hdr:byte(1) & 1 == 1, "status byte of header")
    expect(hdr:sub(2, 4) == unhex("00 00 FF"), "frame start: " .. hex(hdr))
    local len, lcs = hdr:byte(5), hdr:byte(6)
    local n
    if len == 0x00 and lcs == 0xFF then
        n = 6 -- ACK
    else
        expect((len + lcs) & 0xFF == 0, "LCS: " .. hex(hdr))
        n = len + 7
    end
    local s = nfc:read(1 + n)
    expect(s:byte(1) & 1 == 1, "status byte of frame")
    return s:sub(2)
end

-- data PD1..PDn of a response frame (checksum and PD0 = command + 1 checked)
local function response_data(f, code)
    expect(f ~= nil, "no response frame")
    expect(f ~= SYNTAX_ERROR, "syntax error frame")
    local len = f:byte(4)
    local sum = 0
    for i = 6, len + 5 do
        sum = sum + f:byte(i)
    end
    expect((sum + f:byte(len + 6)) & 0xFF == 0, "DCS: " .. hex(f))
    expect(f:byte(len + 7) == 0x00, "postamble: " .. hex(f))
    expect(f:byte(6) == 0xD5 and f:byte(7) == code + 1, "TFI/PD0: " .. hex(f))
    return f:sub(8, len + 5)
end

local function expect_ack()
    local f = read_frame()
    expect(f == ACK, "ACK frame: " .. hex(f))
end

-- send a command, read the ACK and the response, return the data PD1..PDn
local function command(code, params)
    send(string.char(code) .. (params or ""))
    expect_ack()
    return response_data(read_frame(), code)
end

-- send a command, the PN532 answers the syntax error frame
local function syntax_error(code, params)
    send(string.char(code) .. (params or ""))
    expect_ack()
    local f = read_frame()
    expect(f == SYNTAX_ERROR, "syntax error frame expected: " .. hex(f))
end

local function set_retries(n)
    expect(command(0x32, string.char(0x05, 0xFF, 0x01, n)) == "", "RFConfiguration MaxRetries")
end

-- InListPassiveTarget of one card at 106 kbps type A: NbTg, Tg, ATQA, SAK, UID
local function list()
    local d = command(0x4A, string.char(0x01, 0x00))
    if d:byte(1) == 0 then
        return nil
    end
    expect(d:byte(1) == 1 and d:byte(2) == 1, "NbTg/Tg: " .. hex(d))
    return { atqa = (d:byte(3) << 8) | d:byte(4), sak = d:byte(5), uid = d:sub(7, 6 + d:byte(6)) }
end

-- InDataExchange with target 1: status, DataIn
local function exchange(dout)
    local d = command(0x40, string.char(0x01) .. dout)
    return d:byte(1), d:sub(2)
end

-- the card -------------------------------------------------------------------------------------
local UID = unhex("E2 3F B8 1E")
local KEY = unhex("FF FF FF FF FF FF")
local KEY_A = unhex("11 22 33 44 55 66")
local KEY_B = unhex("AA BB CC DD EE FF")

local function auth(block, key, keyb, uid)
    return (exchange(string.char(keyb and 0x61 or 0x60, block) .. key .. (uid or UID)))
end

local function read_block(block)
    local st, din = exchange(string.char(0x30, block))
    if st ~= 0 then
        return nil, st
    end
    return din
end

local function write_block(block, data)
    return (exchange(string.char(0xA0, block) .. data))
end

-- select the card again (it is IDLE after a NACK or failed authentication)
local function reselect()
    local t = list()
    expect(t and t.uid == UID, "card not selected again")
end

-- value block: value, ~value, value, address, ~address, address, ~address
local function value_block(v, addr)
    local s = string.pack("<I4", v & 0xFFFFFFFF)
    local inv = string.pack("<I4", ~v & 0xFFFFFFFF)
    return s .. inv .. s .. string.char(addr, 0xFF - addr, addr, 0xFF - addr)
end

-- tests ---------------------------------------------------------------------------------------
test("Create devices (modprobe)", function()
    T.modprobe("I2C", 0, 40, "/dev/i2c-nfc", "address=0x24,sub_addr_mode=0")
    T.modprobe("I2C", 0, 41, "/dev/i2c-ctl", "address=0x30,sub_addr_mode=0")
    T.modprobe("GPIO", 3, 0, GPIOD)
    nfc = device("/dev/i2c-nfc")
    ctl = device("/dev/i2c-ctl")
    control("nfc insert mifare1k")
end)

test("Link: P70_IRQ high and status not ready without a frame", function()
    expect(irq(), "P70_IRQ is low")
    expect(not ready(), "status RDY without a command")
end)

test("GetFirmwareVersion: IC 32, Ver 1.6, Support 07", function()
    send(string.char(0x02))
    expect(not irq(), "P70_IRQ is not low with the ACK ready")
    expect_ack()
    local d = response_data(read_frame(), 0x02)
    expect(d == unhex("32 01 06 07"), "firmware: " .. hex(d))
    expect(irq(), "P70_IRQ is not high after the response")
end)

test("Link: status byte read alone does not consume the frame", function()
    send(string.char(0x02))
    expect(ready() and ready(), "status RDY is not kept")
    expect(nfc:read(7) == "\x01" .. ACK, "ACK in one transaction")
    expect(ready(), "response not ready")
    expect(response_data(read_frame(), 0x02) == unhex("32 01 06 07"), "response")
end)

test("Link: NACK of the host sends the last frame again", function()
    send(string.char(0x02))
    expect_ack()
    local f = read_frame()
    expect(not ready(), "frame after the response")
    expect(nfc:write(NACK), "write NACK")
    expect(read_frame() == f, "frame sent again")
end)

test("Link: frame with a bad checksum is ignored", function()
    local f = frame(string.char(0x02))
    f = f:sub(1, #f - 2) .. string.char((f:byte(#f - 1) + 1) & 0xFF) .. "\0"
    expect(nfc:write(f), "write")
    T.msleep(5)
    expect(not ready(), "ACK of a bad frame")
    expect(command(0x02) == unhex("32 01 06 07"), "chip does not answer after a bad frame")
end)

test("Syntax error frame: unknown command and bad parameters", function()
    syntax_error(0x77)
    syntax_error(0x14, string.char(0x00)) -- SAMConfiguration mode 0
    syntax_error(0x14, string.char(0x02)) -- virtual card mode without timeout
    syntax_error(0x32, string.char(0x05, 0xFF)) -- MaxRetries without data
    syntax_error(0x4A, string.char(0x03, 0x00)) -- MaxTg 3
end)

test("SAMConfiguration, RFConfiguration, SetParameters", function()
    expect(command(0x14, string.char(0x01, 0x14, 0x01)) == "", "SAMConfiguration")
    expect(command(0x12, string.char(0x14)) == "", "SetParameters")
    set_retries(0x01)
end)

test("ReadRegister/WriteRegister", function()
    local d = command(0x06, unhex("63 27 63 16"))
    expect(d == unhex("80 59"), "CIU_Version, CIU_RFCfg: " .. hex(d))
    expect(command(0x08, unhex("63 16 78")) == "", "WriteRegister")
    expect(command(0x06, unhex("63 16")) == unhex("78"), "register written")
    syntax_error(0x06, unhex("63"))
end)

test("ReadGPIO/WriteGPIO", function()
    local d = command(0x0C)
    expect(d == unhex("3F 06 01"), "GPIO after reset (I2C: I0I1 = 01): " .. hex(d))
    expect(command(0x0E, unhex("83 00")) == "", "WriteGPIO")
    d = command(0x0C)
    expect(d == unhex("03 06 01"), "P3 written, P7 not validated: " .. hex(d))
end)

test("InListPassiveTarget: MIFARE Classic 1K", function()
    local t = list()
    expect(t and t.uid == UID, "UID: " .. hex(t and t.uid))
    expect(t.atqa == 0x0004 and t.sak == 0x08, string.format("ATQA %04X SAK %02X", t.atqa, t.sak))
end)

test("MIFARE: authentication, read and write of block 4", function()
    expect(auth(4, KEY) == 0x00, "authentication")
    expect(read_block(4) == string.rep("\0", 16), "block 4 after reset")
    expect(write_block(4, "0123456789abcdef") == 0x00, "write")
    expect(read_block(4) == "0123456789abcdef", "read back")
    expect(read_block(5) == string.rep("\0", 16), "block 5 of the same sector")
    expect(control("nfc block 4") == hex("0123456789abcdef"), "memory of the card")
end)

test("MIFARE: manufacturer block (UID, BCC)", function()
    expect(auth(0, KEY) == 0x00, "authentication of sector 0")
    local b = read_block(0)
    local bcc = UID:byte(1) ~ UID:byte(2) ~ UID:byte(3) ~ UID:byte(4)
    expect(b and b:sub(1, 5) == UID .. string.char(bcc), "manufacturer block: " .. hex(b))
    expect(write_block(0, string.rep("\0", 16)) == 0x01, "write of the manufacturer block")
    reselect()
end)

test("MIFARE: not authenticated sector NACK, card IDLE until selected", function()
    expect(auth(4, KEY) == 0x00, "authentication")
    local _, st = read_block(8)
    expect(st == 0x01, "read of sector 2: " .. tostring(st))
    _, st = read_block(4)
    expect(st == 0x01, "IDLE card answered: " .. tostring(st))
    reselect()
    expect(auth(4, KEY) == 0x00, "authentication after select")
end)

test("MIFARE: wrong key and wrong serial number refused", function()
    expect(auth(8, KEY_A) == 0x14, "wrong key")
    expect(auth(8, KEY) == 0x01, "IDLE card answered")
    reselect()
    expect(auth(8, KEY, false, unhex("E2 3F B8 1F")) == 0x14, "serial number of another card")
    reselect()
    expect(auth(8, KEY) == 0x00, "authentication after select")
end)

test("MIFARE: sector trailer, new keys and access bits", function()
    -- data blocks 000, trailer 011: keys and access bits written with key B,
    -- key B is not readable (it can be used for the data blocks)
    local access = unhex("7F 07 88 69")
    expect(auth(7, KEY) == 0x00, "authentication with the transport key")
    expect(write_block(7, KEY_A .. access .. KEY_B) == 0x00, "write of the trailer")
    local t = read_block(7)
    expect(t == string.rep("\0", 6) .. access .. string.rep("\0", 6), "trailer read: " .. hex(t))
    expect(auth(4, KEY_A) == 0x00, "authentication with the new key A")
    expect(auth(4, KEY_B, true) == 0x00, "authentication with the new key B")
    expect(write_block(5, string.rep("b", 16)) == 0x00, "write with key B")
    expect(read_block(5) == string.rep("b", 16), "read with key B")
    expect(auth(4, KEY_A) == 0x00, "authentication with key A")
    expect(write_block(7, KEY .. access .. KEY) == 0x01, "trailer written with key A")
    reselect()
end)

test("MIFARE: value block increment, decrement, restore, transfer", function()
    expect(auth(8, KEY) == 0x00, "authentication of sector 2")
    expect(write_block(8, value_block(100, 8)) == 0x00, "write of the value block")
    expect(write_block(9, value_block(0, 9)) == 0x00, "write of value block 9")
    expect(write_block(10, value_block(0, 10)) == 0x00, "write of value block 10")
    expect(exchange(unhex("C1 08 32 00 00 00")) == 0x00, "increment by 50")
    expect(exchange(unhex("B0 08")) == 0x00, "transfer")
    expect(control("nfc block 8") == hex(value_block(150, 8)), "value 150")
    expect(exchange(unhex("C0 08 0A 00 00 00")) == 0x00, "decrement by 10")
    expect(exchange(unhex("B0 09")) == 0x00, "transfer to block 9")
    expect(read_block(9) == value_block(140, 9), "value 140 in block 9")
    expect(exchange(unhex("C2 08")) == 0x00, "restore")
    expect(exchange(unhex("B0 0A")) == 0x00, "transfer to block 10")
    expect(read_block(10) == value_block(150, 10), "value 150 in block 10")
    expect(write_block(9, string.rep("\0", 16)) == 0x00, "write of data to block 9")
    expect(exchange(unhex("C1 09 01 00 00 00")) == 0x01, "increment of a data block")
    reselect()
end)

test("InDataExchange: bad DataOut", function()
    expect(exchange(unhex("30")) == 0x10, "read without address")
    expect(exchange(unhex("A0 04 00")) == 0x10, "write of 1 byte")
end)

test("Card removed: timeout, card not listed, memory kept", function()
    control("nfc card 0")
    local _, st = read_block(4)
    expect(st == 0x01, "data exchange without card: " .. tostring(st))
    expect(list() == nil, "card listed")
    control("nfc card 1")
    reselect()
    expect(auth(4, KEY_A) == 0x00, "authentication")
    expect(read_block(4) == "0123456789abcdef", "memory after removal")
end)

test("InListPassiveTarget waits for a card (MaxRetries 0xFF)", function()
    set_retries(0xFF)
    control("nfc card 0")
    send(unhex("4A 01 00"))
    expect_ack()
    T.msleep(20)
    expect(not ready() and irq(), "answer without card")
    control("nfc card 1")
    local d = response_data(read_frame(), 0x4A)
    expect(d:byte(1) == 1 and d:sub(7) == UID, "card brought in: " .. hex(d))
end)

test("ACK of the host aborts the waiting command", function()
    control("nfc card 0")
    send(unhex("4A 01 00"))
    expect_ack()
    expect(nfc:write(ACK), "write ACK")
    control("nfc card 1")
    T.msleep(5)
    expect(not ready(), "answer of the aborted command")
    set_retries(0x01)
end)

test("InAutoPoll", function()
    local d = command(0x60, unhex("01 01 10"))
    expect(d:byte(1) == 1 and d:byte(2) == 0x10, "Mifare card: " .. hex(d))
    expect(d:sub(4) == unhex("01 00 04 08 04") .. UID, "target data: " .. hex(d))
    syntax_error(0x60, unhex("00 01 10")) -- PollNr 0
    syntax_error(0x60, unhex("01 00 10")) -- Period 0
    syntax_error(0x60, unhex("01 01 50")) -- unknown type
    -- DEP target: not found after PollNr * Period * 150 ms
    send(unhex("60 01 01 40"))
    expect_ack()
    T.msleep(50)
    expect(not ready(), "answer before the polling time")
    d = response_data(read_frame(300), 0x60)
    expect(d == unhex("00"), "DEP target found: " .. hex(d))
end)

test("GetGeneralStatus, InDeselect, InSelect, InRelease", function()
    reselect()
    local d = command(0x04)
    expect(d:byte(2) == 1 and d:byte(3) == 1 and d:byte(4) == 1, "Field, NbTg, Tg: " .. hex(d))
    expect(command(0x44, unhex("01")) == unhex("00"), "InDeselect")
    expect(auth(4, KEY_A) == 0x00, "InDataExchange selects the target again")
    expect(read_block(4) == "0123456789abcdef", "read after select")
    expect(command(0x54, unhex("01")) == unhex("00"), "InSelect")
    expect(command(0x52, unhex("02")) == unhex("27"), "InRelease of an unknown target")
    expect(command(0x52, unhex("00")) == unhex("00"), "InRelease of all targets")
    expect(exchange(unhex("30 04")) == 0x27, "InDataExchange with a released target")
    d = command(0x04)
    expect(d:byte(1) == 0x27 and d:byte(3) == 0, "Err, NbTg: " .. hex(d))
end)

test("Faults of the card: mute, CRC", function()
    control("nfc fault mute 1")
    expect(list() == nil, "mute card listed")
    control("nfc fault mute 0")
    reselect()
    control("nfc fault crc 1")
    expect(auth(4, KEY) == 0x02, "CRC error")
    control("nfc fault crc 0")
end)

test("MIFARE Classic 4K and 7-byte UID", function()
    control("nfc insert mifare4k 04A1B2C3D4E5F6")
    local t = list()
    expect(t and t.uid == unhex("04 A1 B2 C3 D4 E5 F6"), "UID: " .. hex(t and t.uid))
    expect(t.atqa == 0x0042 and t.sak == 0x18, string.format("ATQA %04X SAK %02X", t.atqa, t.sak))
    -- serial number of the authentication: last 4 bytes of the UID
    expect(auth(200, KEY, false, unhex("C3 D4 E5 F6")) == 0x00, "authentication of sector 36")
    expect(write_block(201, string.rep("4", 16)) == 0x00, "write of block 201")
    expect(read_block(201) == string.rep("4", 16), "read of block 201")
end)

test("MIFARE Ultralight: read, write, lock bits, OTP", function()
    local uid = unhex("04 01 02 03 04 05 06")
    control("nfc insert ultralight 04010203040506")
    local t = list()
    expect(t and t.uid == uid, "UID: " .. hex(t and t.uid))
    expect(t.atqa == 0x0044 and t.sak == 0x00, string.format("ATQA %04X SAK %02X", t.atqa, t.sak))
    local p = read_block(0)
    expect(p and p:sub(1, 9) == unhex("04 01 02 8F 03 04 05 06 04"), "UID pages: " .. hex(p))
    expect(exchange(unhex("A2 04 11 22 33 44")) == 0x00, "write of page 4")
    expect(exchange(unhex("A0 05") .. string.rep("\x55", 4) .. string.rep("\0", 12)) == 0x00, "compatibility write")
    expect(read_block(4):sub(1, 8) == unhex("11 22 33 44 55 55 55 55"), "pages 4 and 5")
    expect(read_block(15):sub(5, 8) == unhex("04 01 02 8F"), "read wraps to page 0")
    expect(exchange(unhex("A2 03 F0 00 00 00")) == 0x00, "OTP")
    expect(exchange(unhex("A2 03 0F 00 00 00")) == 0x00, "OTP")
    expect(control("nfc page 3") == "FF000000", "OTP bits are only set")
    expect(exchange(unhex("A2 02 00 00 10 00")) == 0x00, "lock of page 4")
    expect(exchange(unhex("A2 04 00 00 00 00")) == 0x01, "write of a locked page")
    expect(read_block(4) == nil, "IDLE card answered")
    t = list()
    expect(exchange(unhex("A2 00 00 00 00 00")) == 0x01, "write of page 0")
    t = list()
    expect(auth(4, KEY, false, unhex("03 04 05 06")) == 0x14, "MIFARE authentication of Ultralight")
end)

test("Card detached from the reader and attached again", function()
    control("nfc insert mifare1k")
    reselect()
    control("nfc detach")
    expect(exchange(unhex("30 04")) == 0x01, "data exchange with a detached card")
    expect(list() == nil, "detached card listed")
    control("nfc attach")
    reselect()
end)

test("Faults of the card: parity, authentication", function()
    control("nfc fault parity 1")
    expect(auth(4, KEY) == 0x03, "parity error")
    control("nfc fault parity 0")
    control("nfc fault auth 1")
    expect(auth(4, KEY) == 0x14, "authentication with the right key")
    control("nfc fault auth 0")
    reselect()
    expect(auth(4, KEY) == 0x00, "authentication after the fault")
end)

test("Card keys set by the board, statistics", function()
    control("nfc insert mifare1k")
    control("nfc keys 112233445566 -")
    reselect()
    expect(auth(4, KEY) == 0x14, "authentication with the old key A")
    reselect()
    expect(auth(4, KEY_A) == 0x00, "authentication with the new key A")
    -- transport access bits: key B is readable, it does not give access
    expect(auth(4, KEY, true) == 0x00, "authentication with key B")
    expect(read_block(4) == nil, "read with a readable key B")
    reselect()
    expect(auth(4, KEY_A) == 0x00, "authentication with key A")
    expect(read_block(4) ~= nil, "read")
    expect(write_block(4, string.rep("k", 16)) == 0x00, "write")
    local st = control("nfc stats")
    expect(st == "mifare1k: 1 reads, 1 writes, 4 authentications (1 failed)", "statistics: " .. st)
end)

test("Read only card", function()
    control("nfc insert mifare1k - ro")
    reselect()
    expect(auth(4, KEY) == 0x00, "authentication")
    expect(read_block(4) == string.rep("\0", 16), "read")
    expect(write_block(4, string.rep("r", 16)) == 0x01, "write accepted")
    reselect()
end)

test("Memory of the card in a host file", function()
    control("nfc insert mifare1k - file")
    reselect()
    expect(auth(4, KEY) == 0x00, "authentication")
    expect(write_block(5, "persistent data!") == 0x00, "write")
    T.msleep(700) -- the memory is saved with delay
    control("nfc insert mifare1k - file") -- a new card loads the file
    reselect()
    expect(auth(4, KEY) == 0x00, "authentication of the new card")
    expect(read_block(5) == "persistent data!", "memory loaded from the file")
end)

test("PowerDown: wake-up by I2C", function()
    control("nfc insert mifare1k")
    reselect()
    expect(command(0x16, unhex("80")) == unhex("00"), "PowerDown")
    expect(control("nfc power") == "0", "not in Power Down")
    expect(command(0x02) == unhex("32 01 06 07"), "GetFirmwareVersion after wake-up")
    expect(control("nfc power") == "1", "not woken up")
    expect(exchange(unhex("30 04")) == 0x27, "target kept in Power Down")
end)

test("PowerDown: no I2C wake-up source", function()
    expect(command(0x16, unhex("01")) == unhex("00"), "PowerDown (INT0)")
    expect(not nfc:write(frame(string.char(0x02))), "address acknowledged in Power Down")
    control("nfc wake")
    expect(command(0x02) == unhex("32 01 06 07"), "GetFirmwareVersion after wake-up")
end)

test("Release devices", function()
    control("nfc insert mifare1k")
    nfc:close()
    ctl:close()
end)

T.summary()
