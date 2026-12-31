--[[----------------------------------------------------------------------------
  CRC driver test executed in dnx RTOS (lua program). Polynomial and initial
  value are set by ioctl (program crctest of sim-env/testappset).
------------------------------------------------------------------------------]]

local T = require("testlib")
local lfs = require("lfs")
local test, expect = T.test, T.expect

local DEV = "/dev/crc"

local function open()
    local f = assert(io.open(DEV, "r+b"))
    f:setvbuf("no")
    return f
end

local function crc(data)
    local f = open()
    assert(f:write(data))
    f:seek("set", 0)
    local result = assert(f:read(4))
    f:close()
    return (string.unpack("<I4", result))
end

-- the same calculation as in the CRC unit: little-endian words, the most significant bit first,
-- bytes which do not fill the whole word one by one
local function expected(data)
    local value = 0xFFFFFFFF
    local function add(v, bits)
        value = value ~ (v << (32 - bits))
        for _ = 1, bits do
            value = (value & 0x80000000) ~= 0 and ((value << 1) ~ 0x04C11DB7) & 0xFFFFFFFF or value << 1
        end
    end
    local words = #data // 4
    for i = 0, words - 1 do
        add(string.unpack("<I4", data, i * 4 + 1), 32)
    end
    for i = words * 4 + 1, #data do
        add(data:byte(i), 8)
    end
    return value
end

local function check(data, value)
    local result = crc(data)
    if result ~= value then
        error(string.format("%d bytes: %08X, expected %08X", #data, result, value), 2)
    end
end

-- tests ------------------------------------------------------------------------------
test("Create device", function()
    T.modprobe("CRC", 0, 0, DEV)
    expect(lfs.attributes(DEV, "size") == 4, "device size")
    expect(not T.run("modprobe -i CRC 1 0 /dev/crc1"), "major 1 created")
    expect(not T.run("modprobe -i CRC 0 1 /dev/crc0-1"), "minor 1 created")
end)

test("Known value (CRC-32/MPEG-2 of 123456789, bytes of words reversed)", function()
    check("432187659", 0x0376E6E7)
end)

test("Data of size 1..17 bytes and 1000 bytes", function()
    local data = {}
    for i = 1, 1000 do
        data[i] = string.char((i * 73 + 11) & 0xFF)
    end
    data = table.concat(data)
    for n = 1, 17 do
        check(data:sub(1, n), expected(data:sub(1, n)))
    end
    check(data, expected(data))
end)

test("Calculation starts from the initial value at each write", function()
    local f = open()
    assert(f:write("abcdefgh"))
    f:seek("set", 0)
    assert(f:write("432187659"))
    f:seek("set", 0)
    expect(string.unpack("<I4", f:read(4)) == 0x0376E6E7, "second write")
    f:close()
end)

test("Read of part of the result", function()
    local f = open()
    assert(f:write("432187659"))
    f:seek("set", 1)
    expect(f:read(2) == "\xE6\x76", "bytes 1..2")
    f:seek("set", 4)
    expect(f:read(1) == nil, "read after the end")
    f:close()
end)

test("Device can be opened only once", function()
    local f = open()
    expect(io.open(DEV, "r+b") == nil, "opened twice")
    f:close()
    open():close()
end)

if lfs.attributes("/opt/testappset/crctest") then
    test("ioctl requests (program crctest)", function()
        local ok, out = T.run("crctest " .. DEV)
        expect(ok, out)
    end)
else
    T.skipped = T.skipped + 1
    print("ioctl requests: skipped (simulator built without sim-env/testappset)")
end

test("Release and create again", function()
    assert(T.run("modprobe -R " .. DEV))
    assert(os.remove(DEV))
    T.modprobe("CRC", 0, 0, DEV)
    check("432187659", 0x0376E6E7)
end)

T.summary()
