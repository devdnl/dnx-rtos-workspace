--[[----------------------------------------------------------------------------
  DS28EC20 test executed in dnx RTOS (lua program) with board boards/test.lua:
  two 20 Kb 1-Wire EEPROMs (models/ds28ec20.lua, serial numbers 0x0000000E0001
  and 0x0000000E0002) on the bus of DS2482-100 at I2C:2 0x18. Memory
  commands are executed by transactions of luadnx module dnx.onewire (MATCH
  ROM), the memory is also used by the owfs file system. Content, protection
  and faults of memories are checked and set by the test control device
  (I2C:0 0x30).
------------------------------------------------------------------------------]]

local T = require("testlib")
local ow = require("dnx.onewire")
local lfs = require("lfs")
local test, expect = T.test, T.expect

local CTL = "/dev/i2c-ow-ctl"
local I2C = "/dev/i2c-ds28"
local BUS = "/dev/ow-ds28"
local MNT = "/mnt/owfs-ds28"

local ctl

local function open(path)
    local f = assert(io.open(path, "r+b"))
    f:setvbuf("no")
    return f
end

local function query(cmd)
    ctl:seek("set", 0)
    assert(ctl:write(cmd))
    ctl:seek("set", 0)
    return (assert(ctl:read(128)):match("^[^%z]*"))
end

local function control(cmd)
    local r = query(cmd)
    expect(r == "ok", "control '" .. cmd .. "': " .. r)
end

local function hex(s)
    return (tostring(s):gsub(".", function(c)
        return string.format("%02X", c:byte())
    end))
end

local function crc8(s)
    local crc = 0
    for i = 1, #s do
        crc = crc ~ s:byte(i)
        for _ = 1, 8 do
            crc = (crc & 1 == 1) and ((crc >> 1) ~ 0x8C) or (crc >> 1)
        end
    end
    return crc
end

local function crc16(s)
    local crc = 0
    for i = 1, #s do
        crc = crc ~ s:byte(i)
        for _ = 1, 8 do
            crc = (crc & 1 == 1) and ((crc >> 1) ~ 0xA001) or (crc >> 1)
        end
    end
    return crc
end

-- inverted CRC16 sent by the device (LSB first)
local function crc_ok(data, crc_bytes)
    return string.unpack("<I2", crc_bytes) == (~crc16(data) & 0xFFFF)
end

-- ROM code (hex, bus order) of DS28EC20 with serial number
local function rom_of(serial)
    local b = string.char(0x43) .. string.pack("<I6", serial)
    return hex(b .. string.char(crc8(b)))
end

local ROM1, ROM2 = rom_of(0x0000000E0001), rom_of(0x0000000E0002)
local NAME1 = "43.0000000E0001"

-- transactions --------------------------------------------------------------------
local function xfer(rom, tx, rxlen, spu_ms)
    local r, err = ow.transfer(BUS, rom, tx, rxlen or 0, spu_ms or 0)
    if not r then
        error("transfer: " .. tostring(err), 3)
    end
    return r
end

local function read_mem(rom, addr, len)
    return xfer(rom, "\xF0" .. string.pack("<I2", addr), len)
end

local function write_sp(rom, addr, data, rxlen)
    return xfer(rom, "\x0F" .. string.pack("<I2", addr) .. data, rxlen)
end

-- READ SCRATCHPAD: target address, E/S, data (from T to the end), CRC is checked
local function read_sp(rom)
    local r = xfer(rom, "\xAA", 3)
    local ta = string.unpack("<I2", r)
    local n = 32 - (ta % 32)
    r = xfer(rom, "\xAA", 3 + n + 2)
    expect(crc_ok("\xAA" .. r:sub(1, 3 + n), r:sub(-2)), "CRC16 of READ SCRATCHPAD")
    return string.unpack("<I2", r), r:byte(3), r:sub(4, 3 + n)
end

-- COPY SCRATCHPAD (authorization: TA, E/S), result: first byte after tPROG
local function copy(rom, addr, es)
    return xfer(rom, "\x55" .. string.pack("<I2", addr) .. string.char(es), 1, 15)
end

local function copied(r)
    return r == "\xAA" or r == "\x55"
end

-- write of data by scratchpad and copy (one row)
local function program(rom, addr, data)
    write_sp(rom, addr, data)
    local ta, es = read_sp(rom)
    expect(ta == addr and es == (addr % 32) + #data - 1, string.format("TA %04X, E/S %02X", ta, es))
    local r = copy(rom, addr, es)
    expect(copied(r), "copy failed: " .. hex(r))
end

local function sorted(t)
    local c = { table.unpack(t) }
    table.sort(c)
    return table.concat(c, ",")
end

local function cat(path)
    local f = io.open(path, "rb")
    if not f then
        return nil
    end
    local d = f:read("a")
    f:close()
    return d
end

-- tests ------------------------------------------------------------------------------
test("Create devices (modprobe -c), erased memories", function()
    T.modprobe("I2C", 0, 22, CTL, "address=0x30")
    ctl = open(CTL)
    T.modprobe("I2C", 2, 48, I2C, "address=0x18")
    T.modprobe("ONEWIRE", 9, 0, BUS, "type=ds2482,path=" .. I2C)
    control("ds28 1 new")
    control("ds28 2 new")
end)

test("SEARCH ROM: both memories (family 43h)", function()
    local roms, err = ow.search(BUS)
    expect(roms, tostring(err))
    expect(sorted(roms) == sorted({ ROM1, ROM2 }), "found: " .. sorted(roms))
end)

test("READ MEMORY: erased data memory, register page, end of memory", function()
    expect(read_mem(ROM1, 0x0000, 64) == string.rep("\xFF", 64), "data memory")
    local reg = read_mem(ROM1, 0x0A00, 64)
    local exp = string.rep("\0", 10) .. string.rep("\xFF", 20) .. "\0\0\x55" .. string.rep("\0", 31)
    expect(reg == exp, "register page: " .. hex(reg))
    expect(read_mem(ROM1, 0x0A3E, 4) == "\0\0\xFF\xFF", "after the end of memory")
end)

test("WRITE SCRATCHPAD, READ SCRATCHPAD: TA, E/S, data, CRC16", function()
    write_sp(ROM1, 0x0040, "12345678")
    local ta, es, data = read_sp(ROM1)
    expect(ta == 0x0040 and es == 0x07, string.format("TA %04X, E/S %02X", ta, es))
    expect(data == "12345678" .. string.rep("\xFF", 24), "scratchpad " .. hex(data))
    expect(query("ds28 1 es") == "07", "E/S of model " .. query("ds28 1 es"))
end)

test("COPY SCRATCHPAD: programming, AA flag, alternating 0 and 1", function()
    local r = copy(ROM1, 0x0040, 0x07)
    expect(copied(r), "copy result " .. hex(r))
    expect(read_mem(ROM1, 0x0040, 9) == "12345678\xFF", "memory")
    local _, es = read_sp(ROM1)
    expect(es == 0x87, string.format("E/S %02X (AA)", es))
    expect(query("ds28 1 copies") == "1", "copies " .. query("ds28 1 copies"))
    expect(query("ds28 1 read 40 8") == hex("12345678"), "model " .. query("ds28 1 read 40 8"))
    expect(read_mem(ROM2, 0x0040, 8) == string.rep("\xFF", 8), "other memory written")
end)

test("Copy refused: wrong TA or E/S, BS after READ MEMORY", function()
    write_sp(ROM1, 0x0048, "ABCD")
    local _, es = read_sp(ROM1)
    expect(es == 0x0B, string.format("E/S %02X", es))
    expect(copy(ROM1, 0x0048, 0x0A) == "\xFF", "copy with wrong E/S")
    expect(copy(ROM1, 0x0049, 0x0B) == "\xFF", "copy with wrong TA")
    expect(read_mem(ROM1, 0x0048, 4) == "\xFF\xFF\xFF\xFF", "memory written")
    expect(copy(ROM1, 0x0048, 0x0B) == "\xFF", "copy after READ MEMORY (BS)")
    program(ROM1, 0x0048, "ABCD")
    expect(read_mem(ROM1, 0x0040, 12) == "12345678ABCD", "memory")
end)

test("Incomplete target address of WRITE SCRATCHPAD: PF, copy refused", function()
    xfer(ROM1, "\x0F\x50")
    local ta, es = read_sp(ROM1)
    expect(es & 0x20 ~= 0, string.format("PF not set: E/S %02X", es))
    expect(copy(ROM1, ta, es) == "\xFF", "copy with PF")
end)

test("Write of the whole scratchpad: CRC16 of command, TA and data", function()
    local data = ""
    for i = 0, 31 do
        data = data .. string.char(i * 7 & 0xFF)
    end
    local crc = write_sp(ROM1, 0x0060, data, 2)
    expect(crc_ok("\x0F\x60\x00" .. data, crc), "CRC16 " .. hex(crc))
    local r = copy(ROM1, 0x0060, 0x1F)
    expect(copied(r), "copy " .. hex(r))
    expect(read_mem(ROM1, 0x0060, 32) == data, "memory")
end)

test("EXTENDED READ MEMORY: CRC16 after each page, upper bits of TA ignored", function()
    local r = xfer(ROM1, "\xA5\x40\x00", 68)
    expect(r:sub(1, 12) == "12345678ABCD", "page 2 data")
    expect(crc_ok("\xA5\x40\x00" .. r:sub(1, 32), r:sub(33, 34)), "CRC16 of the first page")
    expect(crc_ok(r:sub(35, 66), r:sub(67, 68)), "CRC16 of the second page")
    expect(read_mem(ROM1, 0xF040, 12) == "12345678ABCD", "TA with upper bits")
end)

test("Write protection and EPROM mode of blocks, block lock", function()
    control("ds28 1 protect 1 write")
    write_sp(ROM1, 0x0100, "ABCDEFGH")
    local _, es, data = read_sp(ROM1)
    expect(data:sub(1, 8) == string.rep("\xFF", 8), "scratchpad of protected block " .. hex(data))
    expect(copied(copy(ROM1, 0x0100, es)), "copy to protected block refused")
    expect(read_mem(ROM1, 0x0100, 8) == string.rep("\xFF", 8), "protected block written")
    control("ds28 1 protect 1 eprom")
    program(ROM1, 0x0100, "\x0F")
    program(ROM1, 0x0100, "\xF3")
    expect(read_mem(ROM1, 0x0100, 2) == "\x03\xFF", "EPROM mode: " .. hex(read_mem(ROM1, 0x0100, 2)))
    control("ds28 1 protect 2 write")
    control("ds28 1 lock blocks")
    expect(read_mem(ROM1, 0x0A00, 3) == "\x00\xAA\x55", "protection bytes")
    expect(read_mem(ROM1, 0x0A1E, 1) == "\x55", "block lock byte")
    write_sp(ROM1, 0x0200, "X")
    _, es = read_sp(ROM1)
    expect(copy(ROM1, 0x0200, es) == "\xFF", "copy to locked block")
end)

test("Register page: user EEPROM, protection byte programmed by copy", function()
    program(ROM2, 0x0A0A, "user")
    expect(read_mem(ROM2, 0x0A0A, 4) == "user", "user EEPROM")
    program(ROM2, 0x0A03, "\x55")
    expect(query("ds28 2 read A03 1") == "55", "protection byte " .. query("ds28 2 read A03 1"))
    write_sp(ROM2, 0x0A03, "\x00")
    local _, _, data = read_sp(ROM2)
    expect(data:byte(1) == 0x55, "programmed protection byte is not read only")
    write_sp(ROM2, 0x0300, "Y")
    _, _, data = read_sp(ROM2)
    expect(data:byte(1) == 0xFF, "write protected block 3 written to scratchpad")
end)

test("Manufacturer ID, read only factory bytes", function()
    control("ds28 2 mid 1234")
    expect(read_mem(ROM2, 0x0A20, 5) == "\xAA\x00\x00\x34\x12", "factory bytes " .. hex(read_mem(ROM2, 0x0A20, 5)))
    write_sp(ROM2, 0x0A20, "\x00")
    local _, _, data = read_sp(ROM2)
    expect(data:byte(1) == 0xAA, "factory byte written to scratchpad")
end)

test("owfs: DS28EC20 files, memory read, page write, protected page", function()
    T.run("mkdir /mnt")
    T.run("mkdir " .. MNT)
    local ok, out = T.run("mount " .. BUS .. " owfs " .. MNT)
    expect(ok, "mount: " .. out)
    local dev = MNT .. "/" .. NAME1
    local found = false
    for e in lfs.dir(MNT) do
        found = found or e == NAME1
    end
    expect(found, NAME1 .. " not found")
    expect(cat(dev .. "/type") == "DS28EC20\n", "type " .. tostring(cat(dev .. "/type")))
    expect(lfs.attributes(dev .. "/memory", "size") == 2560, "size of memory")
    local m = assert(io.open(dev .. "/memory", "rb"))
    m:seek("set", 0x40)
    local d = m:read(12)
    m:close()
    expect(d == "12345678ABCD", "memory file " .. hex(d))
    local page = string.rep("owfs", 8)
    local f = open(dev .. "/pages/page.24")
    local w = f:write(page)
    f:close()
    expect(w, "write of page.24")
    expect(query("ds28 1 read 300 20") == hex(page), "model " .. query("ds28 1 read 300 20"))
    f = open(dev .. "/pages/page.16")
    local w2, err = f:write("protected")
    f:close()
    expect(not w2, "protected page.16 written")
    expect(tostring(err):find("denied"), "error " .. tostring(err))
    expect(read_mem(ROM1, 0x0200, 9) == string.rep("\xFF", 9), "protected page written")
    ok, out = T.run("umount " .. MNT)
    expect(ok, "umount: " .. out)
end)

test("Power cycle: PF set, faults (CRC, no answer)", function()
    control("ds28 1 power")
    local _, es = read_sp(ROM1)
    expect(es & 0x20 ~= 0, string.format("PF not set after power cycle: %02X", es))
    control("ds28 2 fault crc 1")
    local r = xfer(ROM2, "\xAA", 3 + 32 + 2)
    expect(not crc_ok("\xAA" .. r:sub(1, 35), r:sub(36, 37)), "CRC16 with fault is valid")
    control("ds28 2 fault crc 0")
    control("ds28 1 fault mute 1")
    control("ds28 2 fault mute 1")
    expect(ow.reset(BUS) == false, "presence of mute devices")
    control("ds28 1 fault mute 0")
    control("ds28 2 fault mute 0")
    expect(ow.reset(BUS) == true, "no presence")
end)

test("Restore: erased memories", function()
    control("ds28 1 new")
    control("ds28 2 new")
    expect(read_mem(ROM1, 0x0040, 4) == "\xFF\xFF\xFF\xFF", "memory 1")
    ctl:close()
end)

T.summary()
