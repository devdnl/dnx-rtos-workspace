--[[----------------------------------------------------------------------------
  Test of hardware tools executed in dnx RTOS (lua program) with board
  boards/test.lua: i2cdetect, i2cget, i2cset (I2C:0: PCF8574 0x20, LM75
  0x48, 24C256 0x50, ...), gpioget, gpioset (wire PA1 -> PA9, inverter
  PA0 -> PA8), spitool (JEDEC ID of W25Q16), flashtool (NOR flash on
  NORFLASH driver), owscan (DS18B20 sensors on UART:6, ONEWIRE driver) and
  memtest.
------------------------------------------------------------------------------]]

local T = require("testlib")
local test, expect = T.test, T.expect

local function run(cmd)
    local ok, out = T.run(cmd)
    return ok, out or ""
end

local function lines(out)
    local t = {}
    for l in out:gmatch("[^\n]+") do
        t[#t + 1] = l
    end
    return t
end

local function write_file(path, data)
    local f = assert(io.open(path, "wb"))
    f:write(data)
    f:close()
end

local function read_file(path)
    local f = io.open(path, "rb")
    if not f then
        return nil
    end
    local s = f:read("a")
    f:close()
    return s
end

-- tests --------------------------------------------------------------------------------
test("i2cdetect: devices of I2C:0", function()
    local ok, out = run("i2cdetect -l 0")
    expect(ok, "i2cdetect: " .. out)
    local found = table.concat(lines(out), " ")
    for _, a in ipairs({ "0x20", "0x48", "0x50", "0x51" }) do
        expect(found:find(a, 1, true), a .. " not found: " .. found)
    end
    expect(not found:find("0x33", 1, true), "0x33 found: " .. found)
    ok, out = run("i2cdetect 0")
    expect(ok and out:find("50: 50 51 --", 1, true), "table: " .. out)
end)

test("i2cget: LM75 temperature register (21.5 C)", function()
    local ok, out = run("i2cget 0 0x48 0 2")
    expect(ok and out == "0x15 0x80\n", "i2cget: " .. out)
end)

test("i2cset/i2cget: EEPROM with 2 byte address", function()
    local ok, out = run("i2cset -w 2 0 0x50 0x0123 0xde 0xad 0xbe 0xef")
    expect(ok, "i2cset: " .. out)
    T.msleep(20) -- write cycle
    ok, out = run("i2cget -w 2 0 0x50 0x0123 4")
    expect(ok and out == "0xde 0xad 0xbe 0xef\n", "i2cget: " .. out)
    ok, out = run("i2cget -w 2 0 0x50 0x0124 2")
    expect(ok and out == "0xad 0xbe\n", "i2cget offset: " .. out)
end)

test("i2cget: missing device and invalid arguments", function()
    expect(not run("i2cget 0 0x33"), "read of missing device")
    expect(not run("i2cget 0 0x50 0 0"), "count 0 accepted")
    expect(not run("i2cset -w 5 0 0x50 0 1"), "register size 5 accepted")
end)

test("gpioset/gpioget: wire PA1 -> PA9, inverter PA0 -> PA8", function()
    expect(run("gpioset PA1=1 PA0=1"), "gpioset")
    T.msleep(50)
    local ok, out = run("gpioget PA9 PA8 0.9")
    expect(ok and out == "PA9=1\nPA8=0\nPA9=1\n", "gpioget: " .. out)
    expect(run("gpioset PA1=0 0:0=0"), "gpioset")
    T.msleep(50)
    ok, out = run("gpioget -n PA9 PA8")
    expect(ok and out == "0\n1\n", "gpioget -n: " .. out)
    expect(run("gpioset PA1=t"), "toggle")
    T.msleep(50)
    ok, out = run("gpioget -n PA9")
    expect(ok and out == "1\n", "toggle: " .. out)
    expect(run("gpioset PA1=0"), "gpioset")
    expect(not run("gpioset PA1=2"), "invalid value accepted")
    expect(not run("gpioget PX"), "invalid pin accepted")
end)

test("spitool: JEDEC ID of W25Q16", function()
    T.spi_devices()
    local ok, out = run("spitool /dev/spi-nor-a 0x9F -r 3 -q")
    expect(ok and out == "ef 40 15\n", "spitool: " .. out)
    ok, out = run("spitool /dev/spi-nor-a x9f000000")
    expect(ok and out == "ff ef 40 15\n", "spitool hex: " .. out)
    expect(not run("spitool /dev/spi-nor-a x9"), "odd hex string accepted")
end)

test("flashtool: info, write with verify, CRC, erase, blank, read", function()
    T.modprobe("NORFLASH", 7, 0, "/dev/flash-ht", "path=/dev/spi-nor-a")
    local ok, out = run("flashtool /dev/flash-ht info")
    expect(ok and out:find("JEDEC ID     : EF 40 15", 1, true) and out:find("2097152 bytes", 1, true), "info: " .. out)

    local data = {}
    for i = 0, 9999 do
        data[#data + 1] = string.char((i * 7 + 13) % 256)
    end
    data = table.concat(data)
    write_file("/tmp/ht_fw.bin", data)

    ok, out = run("flashtool /dev/flash-ht write 4k /tmp/ht_fw.bin")
    expect(ok and out:find("verify: 10000 bytes", 1, true), "write: " .. out)

    -- CRC32 of data (as zlib crc32)
    local crc = 0xFFFFFFFF
    for i = 1, #data do
        crc = crc ~ data:byte(i)
        for _ = 1, 8 do
            crc = (crc >> 1) ~ (0xEDB88320 & -(crc & 1))
        end
    end
    crc = crc ~ 0xFFFFFFFF
    ok, out = run("flashtool /dev/flash-ht crc 0x1000 10000")
    expect(ok and out == string.format("0x%08x\n", crc), "crc: " .. out)

    ok, out = run("flashtool /dev/flash-ht read 4k 10000 /tmp/ht_rd.bin")
    expect(ok and read_file("/tmp/ht_rd.bin") == data, "read: " .. out)

    ok, out = run("flashtool /dev/flash-ht blank 4k 4k")
    expect(not ok and out:find("not erased", 1, true), "blank of data: " .. out)
    ok, out = run("flashtool /dev/flash-ht erase 4k 12k")
    expect(ok, "erase: " .. out)
    ok, out = run("flashtool /dev/flash-ht blank 4k 12k")
    expect(ok and out:find("12288 bytes erased", 1, true), "blank: " .. out)
    ok, out = run("flashtool /dev/flash-ht verify 4k /tmp/ht_fw.bin")
    expect(not ok and out:find("verify: FAILED", 1, true), "verify of erased: " .. out)
    expect(not run("flashtool /dev/flash-ht read 2M 1 /tmp/ht_rd.bin"), "range after end accepted")

    os.remove("/tmp/ht_fw.bin")
    os.remove("/tmp/ht_rd.bin")
    run("modprobe -R /dev/flash-ht")
end)

test("owscan: sensors and temperatures", function()
    -- temperatures of sensors set by test control device (I2C:0 0x30)
    T.modprobe("I2C", 0, 23, "/dev/i2c-ht-ctl", "address=0x30")
    local ctl = assert(io.open("/dev/i2c-ht-ctl", "r+b"))
    ctl:setvbuf("no")
    for n, t in ipairs({ 23.5, -5.25, 60.125 }) do
        ctl:seek("set", 0)
        assert(ctl:write("owu temp " .. n .. " " .. t))
        ctl:seek("set", 0)
        ctl:read(128)
    end
    ctl:close()
    run("modprobe -R /dev/i2c-ht-ctl")

    T.modprobe("ONEWIRE", 2, 0, "/dev/ow-ht", "path=/dev/ttyS6,spu_port=1,spu_pin=8")
    local ok, out = run("owscan /dev/ow-ht")
    local l = lines(out)
    expect(ok and #l == 3, "owscan: " .. out)
    for _, s in ipairs(l) do
        expect(s:find("^28%-%x+  DS18B20 %(thermometer%)$"), "line: " .. s)
    end
    ok, out = run("owscan -t -s 750 /dev/ow-ht")
    for _, t in ipairs({ "23.5000 C", "-5.2500 C", "60.1250 C" }) do
        expect(ok and out:find(t, 1, true), t .. ": " .. out)
    end
    run("modprobe -R /dev/ow-ht")
end)

test("memtest: heap buffer, patterns and byte access", function()
    local ok, out = run("memtest -s 16k")
    expect(ok and out:find("memtest: OK", 1, true) and out:find("byte/halfword access   OK", 1, true), out)
    expect(not run("memtest -a 0x1000 -s 64"), "test at address without -f")
end)

T.summary()
