-- DS2482-100 (I2C 0x18) with one externally powered DS18B20, device /dev/hil-ds2482.
local dnx = require("dnx")
local DEV = "/dev/hil-ds2482"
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

local function write(...)
    local f = assert(io.open(DEV, "r+b"))
    f:setvbuf("no")
    local ok, err = f:write(string.char(...))
    f:close()
    assert(ok, err)
end

local function read()
    local f = assert(io.open(DEV, "rb"))
    f:setvbuf("no")
    local s = f:read(1)
    f:close()
    assert(s, "read error")
    return s:byte()
end

local function wait_idle()
    for _ = 1, 100 do
        local status = read()
        if status & 0x01 == 0 then
            return status
        end
        dnx.sys.msleep(1)
    end
    error("1-Wire busy timeout")
end

local function ow_reset()
    write(0xB4)
    local status = wait_idle()
    assert(status & 0x04 == 0, "line shorted")
    assert(status & 0x02 ~= 0, "no presence pulse")
end

local function ow_write(byte)
    write(0xA5, byte)
    wait_idle()
end

local function ow_read(n)
    local t = {}
    for i = 1, n do
        write(0x96)
        wait_idle()
        write(0xE1, 0xE1)
        t[i] = read()
    end
    return t
end

local function crc8(t)
    local crc = 0
    for _, b in ipairs(t) do
        for _ = 1, 8 do
            local mix = (crc ~ b) & 1
            crc = crc >> 1
            if mix ~= 0 then
                crc = crc ~ 0x8C
            end
            b = b >> 1
        end
    end
    return crc
end

test("create I2C device", function()
    modprobe("I2C 0 20 " .. DEV .. " -c address=0x18")
end)

test("DS2482 reset and configuration", function()
    write(0xF0)
    assert(read() & 0x10 ~= 0, "RST bit not set")
    write(0xD2, 0xE1)
    assert(read() == 0x01, "configuration not written")
end)

test("DS18B20 ROM code", function()
    ow_reset()
    ow_write(0x33)
    local rom = ow_read(8)
    assert(rom[1] == 0x28, "family code " .. rom[1])
    assert(crc8(rom) == 0, "ROM CRC error")
end)

test("DS18B20 temperature", function()
    ow_reset()
    ow_write(0xCC)
    ow_write(0x44)
    dnx.sys.msleep(800)
    ow_reset()
    ow_write(0xCC)
    ow_write(0xBE)
    local data = ow_read(9)
    assert(crc8(data) == 0, "scratchpad CRC error")
    local raw = data[1] | (data[2] << 8)
    if raw >= 0x8000 then
        raw = raw - 0x10000
    end
    local t = raw / 16
    assert(t > -20 and t < 60, "temperature " .. t)
    io.write("(", t, " C) ")
end)

print(string.format("SUMMARY: executed: %d, passed: %d, failed: %d, skipped: 0", executed, passed, executed - passed))
