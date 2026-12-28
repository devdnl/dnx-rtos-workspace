-- MCP23S17 on SPI2 (A2..A0 = 0, RESET high), device /dev/hil-mcp, port pins not connected.
local spi = require("dnx.spi")
local DEV = "/dev/hil-mcp"
local IODIRA, IODIRB, OLATA = 0x00, 0x01, 0x14
local executed, passed = 0, 0

local function test(name, fn)
    executed = executed + 1
    io.write("TEST ", executed, ": ", name, "... ")
    local ok, err = pcall(fn)
    if ok then
        passed = passed + 1
    end
    print(ok and "[SUCCESS]" or ("[FAILURE] " .. tostring(err)))
end

-- create device file if not exists (modprobe)
local function modprobe(args)
    if require("lfs").attributes(DEV) then
        return
    end
    local p = assert(io.popen("modprobe -i " .. args, "r"))
    local out = p:read("a")
    assert(p:close(), out)
end

local function write(reg, value)
    assert(spi.transceive(DEV, string.char(0x40, reg, value)))
end

local function read(reg)
    local r = assert(spi.transceive(DEV, string.char(0x41, reg, 0)))
    return r:byte(3)
end

test("create SPI device", function()
    modprobe("SPI 1 20 " .. DEV .. " -c mode=0,clk_divider=64,cs_port=2,cs_pin=2")
end)

test("register write and read", function()
    for i = 0, 255 do
        write(OLATA, i)
        local v = read(OLATA)
        assert(v == i, "written " .. i .. ", read " .. v)
    end
    write(OLATA, 0)
end)

test("two registers keep own values", function()
    write(IODIRA, 0xA5)
    write(IODIRB, 0x5A)
    assert(read(IODIRA) == 0xA5, "IODIRA")
    assert(read(IODIRB) == 0x5A, "IODIRB")
    write(IODIRA, 0xFF)
    write(IODIRB, 0xFF)
end)

print(string.format("SUMMARY: executed: %d, passed: %d, failed: %d, skipped: 0", executed, passed, executed - passed))
