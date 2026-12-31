--[[----------------------------------------------------------------------------
  owfs (1-Wire file system) test executed in dnx RTOS (lua program) with
  board boards/test.lua: bus of channel 3 of DS2482-800 (I2C:0 0x1C, DS18B20
  sensors 2 and 3 of "ow8", 3: parasite power), channel 5 (EEPROMs DS2431,
  DS2433, DS28EC20 of "owm") and UART:6 master (DS18B20 sensors of "owu").
  Devices are controlled by the test control device (I2C:0 0x30).
------------------------------------------------------------------------------]]

local T = require("testlib")
local dnx = require("dnx")
local test, expect = T.test, T.expect

local I2C = "/dev/i2c-owfs"
local BUS = "/dev/ow7-3"
local MNT = "/mnt/owfs"
local MNT_U = "/mnt/owfs-u"
local BUS_M = "/dev/ow7-5"
local MNT_M = "/mnt/owfs-m"

local M1 = "2D.0000000D0001" -- DS2431, 128 B, rows of 8 bytes
local M2 = "23.0000000D0002" -- DS2433, 512 B
local M3 = "43.0000000D0003" -- DS28EC20, 2560 B

local S2 = "28.8000000C0002" -- external power
local S3 = "28.0000000C0003" -- parasite power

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
    return assert(ctl:read(128)):match("^[^%z]*")
end

local function control(cmd)
    local r = query(cmd)
    expect(r == "ok", "control '" .. cmd .. "': " .. r)
end

local function hex(s)
    return (s:gsub(".", function(c)
        return string.format("%02X", c:byte())
    end))
end

-- memory content of model (hex), read by parts (response of control device)
local function model_mem(n, addr, len)
    local t = {}
    while len > 0 do
        local l = math.min(len, 48)
        t[#t + 1] = query(string.format("owm read %d %d %d", n, addr, l))
        addr, len = addr + l, len - l
    end
    return table.concat(t)
end

-- binary write/read with position (nil, message if error)
local function pwrite(path, off, data)
    local f, msg = io.open(path, "r+b")
    if not f then
        return nil, msg
    end
    f:setvbuf("no")
    f:seek("set", off)
    local ok, err = f:write(data)
    f:close()
    return ok and true or nil, err
end

local function pread(path, off, len)
    local f, msg = io.open(path, "rb")
    if not f then
        return nil, msg
    end
    f:seek("set", off)
    local s = f:read(len)
    f:close()
    return s
end

local function pattern(len, seed)
    local t = {}
    for i = 1, len do
        t[i] = string.char((i * 7 + seed) & 0xFF)
    end
    return table.concat(t)
end

-- content of file (nil, message if error)
local function cat(path)
    local f, msg = io.open(path, "rb")
    if not f then
        return nil, msg
    end
    local s, err = f:read("a")
    f:close()
    if not s then
        return nil, err
    end
    return s
end

local function value(path)
    local s, msg = cat(path)
    if not s then
        error(path .. ": " .. tostring(msg), 2)
    end
    return s:gsub("\n$", "")
end

local function write(path, v)
    local f, msg = io.open(path, "wb")
    if not f then
        return nil, msg
    end
    local ok, err = f:write(v)
    local ok2, err2 = f:close()
    if not ok then
        return nil, err
    end
    if not ok2 then
        return nil, err2
    end
    return true
end

local function list(path)
    local t = {}
    local ok, err = pcall(function()
        for name in require("lfs").dir(path) do
            if name ~= "." and name ~= ".." then
                t[#t + 1] = name
            end
        end
    end)
    if not ok then
        return nil, err
    end
    table.sort(t)
    return t
end

local function joined(t)
    return t and table.concat(t, ",") or "nil"
end

local function timed(fn)
    local t0 = dnx.sys.uptime()
    local r = { fn() }
    return dnx.sys.uptime() - t0, table.unpack(r)
end

-- tests ------------------------------------------------------------------------------
test("Mount owfs (DS2482-800 channel 3), not 1-Wire device refused", function()
    T.modprobe("I2C", 0, 22, "/dev/i2c-ow-ctl", "address=0x30")
    ctl = open("/dev/i2c-ow-ctl")
    T.modprobe("I2C", 0, 33, I2C, "address=0x1C")
    T.modprobe("ONEWIRE", 7, 3, BUS, "type=ds2482-800,path=" .. I2C)
    for _, d in ipairs({ "/mnt", MNT, MNT_U }) do
        T.run("mkdir " .. d) -- can exist
    end
    expect(not T.run("mount /dev/null owfs " .. MNT), "/dev/null mounted")
    expect(not T.run("mount /dev/not-exists owfs " .. MNT), "not existing device mounted")
    local ok, out = T.run("mount " .. BUS .. " owfs " .. MNT .. " cache=2,dircache=1")
    expect(ok, out)
    control("ow8 temp 2 21.5625")
    control("ow8 temp 3 -3.0625")
end)

test("Root directory: devices and special directories", function()
    local l = list(MNT)
    expect(joined(l) == table.concat({ S3, S2, "alarm", "simultaneous", "uncached" }, ","), joined(l))
    expect(joined(list(MNT .. "/uncached")) == S3 .. "," .. S2, "uncached")
    expect(joined(list(MNT .. "/simultaneous")) == "temperature", "simultaneous")
end)

test("Device directory: files of DS18B20", function()
    local l = list(MNT .. "/" .. S2)
    local exp = {
        "address",
        "crc8",
        "family",
        "id",
        "power",
        "present",
        "resolution",
        "temperature",
        "temperature10",
        "temperature11",
        "temperature12",
        "temperature9",
        "temphigh",
        "templow",
        "type",
    }
    expect(joined(l) == table.concat(exp, ","), joined(l))
end)

test("Common files: address, crc8, family, id, type, present", function()
    local d = MNT .. "/" .. S2 .. "/"
    expect(value(d .. "family") == "28", "family")
    expect(value(d .. "id") == "8000000C0002", "id: " .. value(d .. "id"))
    local addr = value(d .. "address")
    expect(addr:match("^2802000C000080%x%x$"), "address: " .. addr)
    expect(addr:sub(15) == value(d .. "crc8"), "crc8")
    expect(value(d .. "type") == "DS18B20", "type")
    expect(value(d .. "present") == "1", "present")
end)

test("Temperature: external and parasite power, negative value", function()
    expect(value(MNT .. "/" .. S2 .. "/temperature") == "21.5625", "S2")
    expect(value(MNT .. "/" .. S3 .. "/temperature") == "-3.0625", "S3")
    expect(value(MNT .. "/" .. S2 .. "/power") == "1", "S2 power")
    expect(value(MNT .. "/" .. S3 .. "/power") == "0", "S3 power")
end)

test("Name is case insensitive, unknown device and file not found", function()
    expect(value(MNT .. "/" .. S2:lower() .. "/family") == "28", "lower case name")
    expect(not cat(MNT .. "/28.123456789ABC/temperature"), "unknown device")
    expect(not cat(MNT .. "/" .. S2 .. "/humidity"), "unknown file")
    expect(not cat(MNT .. "/28.8000000C02/temperature"), "short name")
    expect(not cat(MNT .. "/" .. S2 .. "/temperature/x"), "file as directory")
end)

test("Cache: value is kept, uncached directory measures", function()
    control("ow8 temp 2 30")
    local dt, v = timed(function()
        return value(MNT .. "/" .. S2 .. "/temperature")
    end)
    expect(v == "21.5625", "cached value: " .. v)
    expect(dt < 300, "cached value read in " .. dt .. " ms")
    expect(value(MNT .. "/uncached/" .. S2 .. "/temperature") == "30", "uncached")
    T.msleep(2100)
    expect(value(MNT .. "/" .. S2 .. "/temperature") == "30", "value after cache time")
end)

test("Simultaneous conversion: following reads do not wait", function()
    control("ow8 temp 2 12.5")
    control("ow8 temp 3 7.25")
    expect(write(MNT .. "/simultaneous/temperature", "1\n"), "write simultaneous")
    expect(value(MNT .. "/simultaneous/temperature") == "1", "simultaneous valid")
    local dt, v2, v3 = timed(function()
        return value(MNT .. "/" .. S2 .. "/temperature"), value(MNT .. "/" .. S3 .. "/temperature")
    end)
    expect(v2 == "12.5" and v3 == "7.25", "values: " .. v2 .. " " .. v3)
    expect(dt < 500, "read after simultaneous conversion in " .. dt .. " ms")
    T.msleep(2100)
    expect(value(MNT .. "/simultaneous/temperature") == "0", "simultaneous not valid after cache time")
end)

test("Resolution: write, temperature of resolution, temperature12", function()
    control("ow8 temp 2 21.5625")
    expect(write(MNT .. "/" .. S2 .. "/resolution", "10"), "write resolution")
    expect(value(MNT .. "/" .. S2 .. "/resolution") == "10", "resolution")
    expect(value(MNT .. "/uncached/" .. S2 .. "/temperature") == "21.5", "10-bit temperature")
    expect(value(MNT .. "/" .. S2 .. "/temperature12") == "21.5625", "temperature12")
    expect(value(MNT .. "/" .. S2 .. "/temperature9") == "21.5", "temperature9")
    expect(value(MNT .. "/" .. S2 .. "/resolution") == "10", "resolution changed by temperatureN")
    expect(not write(MNT .. "/" .. S2 .. "/resolution", "13"), "resolution 13 accepted")
    expect(not write(MNT .. "/" .. S2 .. "/resolution", "x"), "text accepted")
    expect(write(MNT .. "/" .. S2 .. "/resolution", "12"), "write resolution 12")
end)

test("Alarm thresholds and alarm directory", function()
    local d = MNT .. "/" .. S2 .. "/"
    expect(write(d .. "temphigh", "40"), "temphigh")
    expect(write(d .. "templow", "-20"), "templow")
    expect(value(d .. "temphigh") == "40" and value(d .. "templow") == "-20", "TH/TL")
    expect(not write(d .. "temphigh", "126"), "TH 126 accepted")
    local d3 = MNT .. "/" .. S3 .. "/"
    expect(write(d3 .. "temphigh", "40") and write(d3 .. "templow", "-20"), "TH/TL of parasite sensor")
    control("ow8 temp 2 45")
    control("ow8 temp 3 10")
    expect(write(MNT .. "/simultaneous/temperature", "1"), "conversion")
    local l = list(MNT .. "/alarm")
    expect(joined(l) == S2, "alarm: " .. joined(l))
    expect(value(MNT .. "/alarm/" .. S2 .. "/temperature") == "45", "file in alarm directory")
    expect(not cat(MNT .. "/alarm/" .. S3 .. "/temperature"), "device not in alarm")
end)

test("Read only files and file system", function()
    expect(not write(MNT .. "/" .. S2 .. "/temperature", "1"), "temperature written")
    expect(not write(MNT .. "/" .. S2 .. "/new", "1"), "file created")
    expect(not os.remove(MNT .. "/" .. S2 .. "/power"), "file removed")
    expect(not T.run("mkdir " .. MNT .. "/dir"), "directory created")
end)

test("Hot-plug: detached sensor disappears", function()
    control("ow8 detach 2")
    T.msleep(1100)
    local l = list(MNT)
    local missing = not cat(MNT .. "/" .. S2 .. "/temperature")
    control("ow8 attach 2")
    expect(joined(l) == table.concat({ S3, "alarm", "simultaneous", "uncached" }, ","), joined(l))
    expect(missing, "detached sensor accessed")
    expect(value(MNT .. "/" .. S2 .. "/present") == "1", "attached sensor not found")
end)

test("Mount options: invalid values refused", function()
    T.run("mkdir /mnt/owfs-o")
    T.run("mkdir /mnt/owfs-z")
    expect(not T.run("mount " .. BUS .. " owfs /mnt/owfs-o resolution=13"), "resolution 13")
    expect(not T.run("mount " .. BUS .. " owfs /mnt/owfs-o resolution=8"), "resolution 8")
    expect(not T.run("mount " .. BUS .. " owfs /mnt/owfs-o retries=11"), "retries 11")
    expect(not T.run("mount " .. BUS .. " owfs /mnt/owfs-o retries=-1"), "retries -1")
end)

test("Mount option retries: repeated read of scratchpad with CRC error", function()
    local ok, out = T.run("mount " .. BUS .. " owfs /mnt/owfs-z retries=0")
    expect(ok, out)
    ok, out = T.run("mount " .. BUS .. " owfs /mnt/owfs-o retries=3,resolution=10")
    expect(ok, out)
    local f = "/uncached/" .. S2 .. "/temperature"
    control("ow8 fault 2 crc 1")
    expect(not cat("/mnt/owfs-z" .. f), "retries=0: CRC error not reported")
    control("ow8 fault 2 crc 1")
    expect(cat(MNT .. f), "retries=1 (default): one CRC error")
    control("ow8 fault 2 crc 2")
    expect(not cat(MNT .. f), "retries=1: two CRC errors not reported")
    control("ow8 fault 2 crc 3")
    expect(cat("/mnt/owfs-o" .. f), "retries=3: three CRC errors")
    control("ow8 fault 2 crc 0")
end)

test("Mount option resolution: set at measurement, stored in EEPROM", function()
    -- resolution is set at the first measurement after mount
    local ok, out = T.run("umount /mnt/owfs-o")
    expect(ok, out)
    expect(write(MNT .. "/" .. S2 .. "/resolution", "12"), "resolution 12")
    expect(write(MNT .. "/" .. S3 .. "/resolution", "12"), "resolution 12 of parasite sensor")
    ok, out = T.run("mount " .. BUS .. " owfs /mnt/owfs-o resolution=10")
    expect(ok, out)
    control("ow8 temp 2 21.5625")
    control("ow8 temp 3 -3.0625")
    expect(value("/mnt/owfs-o/uncached/" .. S2 .. "/temperature") == "21.5", "10-bit temperature")
    expect(value(MNT .. "/" .. S2 .. "/resolution") == "10", "resolution of S2")
    expect(write("/mnt/owfs-o/simultaneous/temperature", "1"), "simultaneous conversion")
    expect(value(MNT .. "/" .. S3 .. "/resolution") == "10", "resolution of S3 (simultaneous)")
    expect(value("/mnt/owfs-o/" .. S3 .. "/temperature") == "-3.25", "10-bit temperature of S3")
    control("ow8 powercycle 2")
    expect(value(MNT .. "/" .. S2 .. "/resolution") == "10", "resolution after power cycle")
    expect(value("/mnt/owfs-o/" .. S2 .. "/temperature12") == "21.5625", "temperature12")
    for _, d in ipairs({ "/mnt/owfs-o", "/mnt/owfs-z" }) do
        local ok, out = T.run("umount " .. d)
        expect(ok, out)
    end
    expect(write(MNT .. "/" .. S2 .. "/resolution", "12"), "restore resolution")
    expect(write(MNT .. "/" .. S3 .. "/resolution", "12"), "restore resolution of S3")
end)

test("UART master: devices and temperature", function()
    T.modprobe("ONEWIRE", 0, 0, "/dev/ow0", "path=/dev/ttyS6,spu_port=1,spu_pin=8")
    local ok, out = T.run("mount /dev/ow0 owfs " .. MNT_U)
    expect(ok, out)
    control("owu temp 1 23.5")
    control("owu temp 3 60.125")
    local l = list(MNT_U)
    expect(joined(l) == "28.0000000A0001,28.0000000A0003,28.8000000A0002,alarm,simultaneous,uncached", joined(l))
    expect(value(MNT_U .. "/uncached/28.0000000A0001/temperature") == "23.5", "sensor 1")
    expect(value(MNT_U .. "/uncached/28.0000000A0003/temperature") == "60.125", "parasite sensor 3")
end)

test("EEPROM: mount, devices, files, size of memory and pages", function()
    T.modprobe("ONEWIRE", 7, 5, BUS_M, "type=ds2482-800,path=" .. I2C)
    T.run("mkdir " .. MNT_M)
    local ok, out = T.run("mount " .. BUS_M .. " owfs " .. MNT_M)
    expect(ok, out)
    for n = 1, 3 do
        control("owm fill " .. n .. " FF")
    end
    local l = list(MNT_M)
    expect(joined(l) == table.concat({ M2, M1, M3, "alarm", "simultaneous", "uncached" }, ","), joined(l))
    l = list(MNT_M .. "/" .. M1)
    expect(joined(l) == "address,crc8,family,id,memory,pages,present,type", joined(l))
    local lfs = require("lfs")
    local exp = { [M1] = { "DS2431", 128, 4 }, [M2] = { "DS2433", 512, 16 }, [M3] = { "DS28EC20", 2560, 80 } }
    for id, e in pairs(exp) do
        expect(value(MNT_M .. "/" .. id .. "/type") == e[1], id .. " type")
        local size = lfs.attributes(MNT_M .. "/" .. id .. "/memory", "size")
        expect(size == e[2], id .. " size: " .. tostring(size))
        expect(#list(MNT_M .. "/" .. id .. "/pages") == e[3], id .. " pages")
        expect(lfs.attributes(MNT_M .. "/" .. id .. "/pages/page." .. (e[3] - 1), "size") == 32, id .. " page size")
    end
    expect(not cat(MNT_M .. "/" .. M1 .. "/pages/page.4"), "page.4 of DS2431")
    expect(not cat(MNT_M .. "/" .. M1 .. "/pages/page.01"), "page.01")
    expect(not cat(MNT_M .. "/" .. M1 .. "/temperature"), "temperature of EEPROM")
    expect(#list(MNT_M .. "/alarm") == 0, "EEPROM in alarm")
end)

test("EEPROM: read and write of whole memory (DS2431, DS28EC20)", function()
    local m1 = MNT_M .. "/" .. M1 .. "/memory"
    expect(cat(m1) == string.rep("\xFF", 128), "erased memory")
    local data = pattern(128, 1)
    expect(write(m1, data), "write DS2431")
    expect(cat(m1) == data, "read DS2431")
    expect(model_mem(1, 0, 128) == hex(data), "memory of model")
    local m3 = MNT_M .. "/" .. M3 .. "/memory"
    local big = pattern(2560, 5)
    local dt = timed(function()
        expect(write(m3, big), "write DS28EC20")
    end)
    expect(cat(m3) == big, "read DS28EC20")
    expect(model_mem(3, 2500, 60) == hex(big:sub(2501)), "memory of model")
    io.write("(2560 B written in ", dt, " ms) ")
end)

test("EEPROM: partial write of rows, unchanged rows are not written", function()
    local m1 = MNT_M .. "/" .. M1 .. "/memory"
    local before = cat(m1)
    local c0 = tonumber(query("owm copies 1"))
    expect(pwrite(m1, 13, "ABCDE"), "write at 13") -- rows 8..15 and 16..23
    local after = cat(m1)
    expect(after == before:sub(1, 13) .. "ABCDE" .. before:sub(19), "content after partial write")
    expect(tonumber(query("owm copies 1")) == c0 + 2, "two rows programmed")
    expect(pwrite(m1, 13, "ABCDE"), "same data")
    expect(tonumber(query("owm copies 1")) == c0 + 2, "rows without change programmed")
    expect(pread(m1, 120, 100) == after:sub(121), "read at the end")
    expect(not pwrite(m1, 128, "X"), "write behind memory")
end)

test("EEPROM: pages (DS2433), write behind end of page", function()
    local p = MNT_M .. "/" .. M2 .. "/pages/page."
    expect(write(p .. "2", "page two\n"), "write page.2")
    expect(cat(p .. "2") == "page two\n" .. string.rep("\xFF", 23), "read page.2")
    expect(pread(MNT_M .. "/" .. M2 .. "/memory", 64, 8) == "page two", "page in memory file")
    expect(pwrite(p .. "15", 30, "XY"), "write at end of page 15")
    expect(not pwrite(p .. "3", 0, string.rep("Z", 40)), "40 bytes written to page")
    expect(cat(p .. "3") == string.rep("Z", 32), "page 3")
    expect(cat(p .. "4") == string.rep("\xFF", 32), "next page changed")
end)

test("EEPROM: protection of page (DS2431) and block (DS28EC20)", function()
    local p = MNT_M .. "/" .. M1 .. "/pages/page."
    control("owm protect 1 3 write")
    local old = cat(p .. "3")
    local ok, msg = write(p .. "3", "x")
    expect(not ok and tostring(msg):find("denied"), "write protected page: " .. tostring(msg))
    expect(cat(p .. "3") == old, "protected page changed")
    expect(write(p .. "2", string.rep("\xFF", 32)), "erase page 2")
    control("owm protect 1 2 eprom")
    expect(write(p .. "2", "\x0F"), "EPROM: bits 1 to 0")
    expect(not write(p .. "2", "\xF0"), "EPROM: bits 0 to 1")
    expect(pread(p .. "2", 0, 1) == "\x0F", "EPROM page")
    control("owm protect 3 1 write") -- block 1: pages 8..15
    expect(not write(MNT_M .. "/" .. M3 .. "/pages/page.10", "x"), "page of protected block")
    expect(write(MNT_M .. "/" .. M3 .. "/pages/page.7", "x"), "page before protected block")
    expect(write(MNT_M .. "/" .. M3 .. "/pages/page.16", "y"), "page after protected block")
    for _, c in ipairs({ "owm protect 1 3 none", "owm protect 1 2 none", "owm protect 3 1 none" }) do
        control(c)
    end
end)

test("EEPROM: hot-plug", function()
    control("owm detach 1")
    local data = cat(MNT_M .. "/uncached/" .. M1 .. "/memory")
    control("owm attach 1")
    expect(not data, "detached memory read")
end)

test("Unmount", function()
    local ok, out = T.run("umount " .. MNT)
    expect(ok, out)
    ok, out = T.run("umount " .. MNT_U)
    expect(ok, out)
    ok, out = T.run("umount " .. MNT_M)
    expect(ok, out)
    T.run("modprobe -R " .. BUS_M)
    os.remove(BUS_M)
    expect(not cat(MNT .. "/" .. S2 .. "/family"), "file system still mounted")
    T.run("modprobe -R " .. BUS)
    os.remove(BUS)
    T.run("modprobe -R " .. I2C)
    os.remove(I2C)
    ctl:close()
end)

T.summary()
