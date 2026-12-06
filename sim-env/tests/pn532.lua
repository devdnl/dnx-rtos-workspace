--[[----------------------------------------------------------------------------
  PN532 NFC controller test executed in dnx RTOS (lua program) with board
  boards/test.lua. The PN532 is an I2C protocol device (no sub-address): the
  test sends PN532 frames (00 00 FF LEN LCS D4 PD0..PDn DCS 00) over I2C and
  reads the answers ([status][frame]). A simulated MIFARE Classic 1K card is
  attached to the PN532 and is controlled by the test control device
  (I2C:0 0x30): "nfc card <0|1>" (card in the field), "nfc reset".
------------------------------------------------------------------------------]]

local T = require("testlib")
local test, expect = T.test, T.expect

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

function Dev:write(...)
    self.f:seek("set", 0)
    local ok, err = self.f:write(string.char(...))
    return ok ~= nil, err
end

function Dev:read(n)
    self.f:seek("set", 0)
    local s, err = self.f:read(n or 1)
    if not s then
        error(self.path .. ": read: " .. tostring(err), 2)
    end
    return s
end

function Dev:close()
    self.f:close()
end

-- test control device of the board (I2C:0 0x30)
local ctl

local function control(cmd)
    local ok, err = ctl:write(cmd:byte(1, -1))
    expect(ok, "control: " .. tostring(err))
    local r = ctl:read(1024)
    r = r:match("^[^%z]*")
    if r:find("^error") then
        error("control '" .. cmd .. "': " .. r, 2)
    end
    return r
end

-- PN532 I2C protocol ----------------------------------------------------------------------------
local nfc

-- send a command frame; the answers are read by read_frame()
local function command(code, ...)
    local data = string.char(code, ...)
    local len = 1 + #data -- D4 TFI + PD0..PDn
    local lcs = -len & 0xFF
    local sum = 0xD4
    for i = 1, #data do
        sum = sum + data:byte(i)
    end
    local dcs = -sum & 0xFF
    local frame = string.char(0x00, 0x00, 0xFF, len, lcs, 0xD4) .. data .. string.char(dcs, 0x00)
    local ok, err = nfc:write(frame:byte(1, -1))
    expect(ok, "write: " .. tostring(err))
end

-- read one answer frame (status byte then the frame); nil when no frame is ready.
-- verifies the checksum of a data frame, the ACK frame has no checksum.
local function read_frame()
    local st = nfc:read(1)
    if st:byte() ~= 0x01 then
        return nil
    end
    local hdr = nfc:read(4) -- 00 00 FF LEN
    expect(hdr:sub(1, 3) == string.char(0x00, 0x00, 0xFF), "frame start")
    local len = hdr:byte(4)
    if len == 0 then
        return hdr .. nfc:read(2) -- ACK frame: 00 00 FF 00 FF 00
    end
    local frame = hdr .. nfc:read(len + 3) -- LCS TFI PD0..PDn DCS 00
    local sum = 0
    for i = 6, len + 5 do
        sum = sum + frame:byte(i)
    end
    expect((sum + frame:byte(len + 6)) & 0xFF == 0, "checksum")
    expect(frame:byte(len + 7) == 0x00, "postamble")
    return frame
end

-- send a command, read the ACK and the answer, return the answer data PD0..PDn
local function transceive(code, ...)
    command(code, ...)
    local ack = read_frame()
    expect(ack ~= nil and #ack == 6, "ACK frame")
    local frame = read_frame()
    expect(frame ~= nil, "answer frame")
    local len = frame:byte(4)
    expect(frame:byte(7) == code + 1, "PD0 = command + 1")
    return frame:sub(7, len + 5)
end

-- InDataExchange of a MIFARE command: returns the MIFARE status and DataIn
local function mifare(cmd, addr, ...)
    local data = transceive(0x40, 0x01, cmd, addr, ...)
    expect(data:byte(1) == 0x41, "InDataExchange PD0")
    return data:byte(2), data:sub(3)
end

local function hex(s)
    return (s:gsub(".", function(c)
        return string.format("%02X", c:byte())
    end))
end

-- default key A of a fresh MIFARE card
local KEY_A = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF }
local UID = { 0xE2, 0x3F, 0xB8, 0x1E }

-- tests ---------------------------------------------------------------------------------------
-- NOTE: table.unpack() in the middle of an argument list is truncated to one
-- value by Lua (only the last expression of a list is expanded), so the bytes
-- of the MIFARE command are joined into one string and unpacked at the end.
local function auth(keynum, block)
    local cmd = keynum == 0 and 0x60 or 0x61
    local data = string.char(table.unpack(KEY_A)) .. string.char(table.unpack(UID))
    return mifare(cmd, block, data:byte(1, -1))
end

test("Create I2C devices (modprobe)", function()
    T.modprobe("I2C", 0, 40, "/dev/i2c-nfc", "address=0x24,sub_addr_mode=0")
    T.modprobe("I2C", 0, 41, "/dev/i2c-ctl", "address=0x30,sub_addr_mode=0")
    nfc = device("/dev/i2c-nfc")
    ctl = device("/dev/i2c-ctl")
end)

test("GetFirmwareVersion", function()
    local data = transceive(0x02)
    -- PD0, IC, Ver, Rev, Support
    expect(data == string.char(0x03, 0x32, 0x01, 0x05, 0x07), "firmware: " .. hex(data))
end)

test("SAMConfiguration normal mode", function()
    local data = transceive(0x14, 0x01)
    expect(data == string.char(0x15), "SAM: " .. hex(data))
end)

test("InListPassiveTarget finds the card", function()
    local data = transceive(0x4A, 0x01, 0x00)
    -- PD0, NbTg, Tg, ATQA hi, ATQA lo, SAK, UID len, UID
    local expect_data = string.char(0x4B, 0x01, 0x01, 0x00, 0x04, 0x08, 0x04) .. string.char(table.unpack(UID))
    expect(data == expect_data, "list: " .. hex(data))
end)

test("MIFARE authentication key A of sector 1", function()
    local st = auth(0, 4)
    expect(st == 0x00, "auth status: " .. tostring(st))
end)

test("MIFARE read block 4 (zeros after reset)", function()
    local st, din = mifare(0x30, 4)
    expect(st == 0x00, "read status: " .. tostring(st))
    expect(#din == 16, "read length: " .. #din)
    expect(din == string.rep(string.char(0), 16), "read data: " .. hex(din))
end)

test("MIFARE write and read back block 4", function()
    local payload =
        string.char(0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x01)
    local st = mifare(0xA0, 4, payload:byte(1, -1))
    expect(st == 0x00, "write status: " .. tostring(st))
    st, din = mifare(0x30, 4)
    expect(st == 0x00, "read back status: " .. tostring(st))
    expect(din == payload, "read back data: " .. hex(din))
end)

test("MIFARE wrong key is refused", function()
    KEY_A[1] = 0x00
    local st = auth(0, 4)
    expect(st == 0x14, "wrong key status: " .. tostring(st))
    KEY_A[1] = 0xFF
    st = auth(0, 4)
    expect(st == 0x00, "auth after wrong key: " .. tostring(st))
end)

test("MIFARE read of a not authenticated sector", function()
    -- sector 2 (block 8) is not authenticated (sector 1 is)
    local st = mifare(0x30, 8)
    expect(st == 0x01, "no auth status: " .. tostring(st))
end)

test("Card removal: target timeout and no card", function()
    control("nfc card 0")
    -- the active target answers timeout: the card left the field
    local st = mifare(0x30, 4)
    expect(st == 0x01, "data without card: " .. tostring(st))
    -- InListPassiveTarget finds no card
    local data = transceive(0x4A, 0x01, 0x00)
    expect(data == string.char(0x4B, 0x00), "list without card: " .. hex(data))
end)

test("Card back: memory survives the removal", function()
    control("nfc card 1")
    local data = transceive(0x4A, 0x01, 0x00)
    local expect_data = string.char(0x4B, 0x01, 0x01, 0x00, 0x04, 0x08, 0x04) .. string.char(table.unpack(UID))
    expect(data == expect_data, "list with card: " .. hex(data))
    -- authentication was lost with the card, write data is still there after re-auth
    local st = auth(0, 4)
    expect(st == 0x00, "re-auth: " .. tostring(st))
    st, din = mifare(0x30, 4)
    expect(
        st == 0x00 and din:sub(1, 4) == string.char(0x11, 0x22, 0x33, 0x44),
        "memory after re-attach: " .. hex(din or "")
    )
end)

test("MIFARE value block: write, increment, transfer", function()
    local v = 1000
    local vb = string.char(v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF, (v >> 24) & 0xFF)
    local inv = string.char(
        ((0xFFFFFFFF - v) & 0xFF),
        (((0xFFFFFFFF - v) >> 8) & 0xFF),
        (((0xFFFFFFFF - v) >> 16) & 0xFF),
        (((0xFFFFFFFF - v) >> 24) & 0xFF)
    )
    local adr = string.char(0x05, 0xFA, 0x05, 0xFA)
    -- block 5 is in sector 1 (authenticated)
    local st = mifare(0xA0, 5, (vb .. inv .. vb .. adr):byte(1, -1))
    expect(st == 0x00, "write value status: " .. tostring(st))
    st = mifare(0xC1, 5, 0x05, 0x00, 0x00, 0x00) -- INC by 5
    expect(st == 0x00, "inc status: " .. tostring(st))
    st = mifare(0xB0, 5) -- TRANSFER
    expect(st == 0x00, "transfer status: " .. tostring(st))
    st, din = mifare(0x30, 5)
    expect(st == 0x00, "read value status: " .. tostring(st))
    local v2 = 1005
    local vb2 = string.char(v2 & 0xFF, (v2 >> 8) & 0xFF, (v2 >> 16) & 0xFF, (v2 >> 24) & 0xFF)
    local inv2 = string.char(
        ((0xFFFFFFFF - v2) & 0xFF),
        (((0xFFFFFFFF - v2) >> 8) & 0xFF),
        (((0xFFFFFFFF - v2) >> 16) & 0xFF),
        (((0xFFFFFFFF - v2) >> 24) & 0xFF)
    )
    expect(din == vb2 .. inv2 .. vb2 .. adr, "value block: " .. hex(din or ""))
end)

test("Release devices", function()
    nfc:close()
    ctl:close()
end)

T.summary()
