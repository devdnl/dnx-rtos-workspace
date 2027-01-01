--[[----------------------------------------------------------------------------
  Common functions of tests executed in dnx RTOS (lua program), the SUMMARY
  line is printed in the fstest format (checked by tools/simtest.py).
------------------------------------------------------------------------------]]

local dnx = require("dnx")

local T = { executed = 0, passed = 0, failed = 0, skipped = 0 }

-- run test function, error message is printed on failure
function T.test(name, fn)
    T.executed = T.executed + 1
    io.write(string.format("TEST %2d: %s... ", T.executed, name))
    local ok, err = pcall(fn)
    if ok then
        T.passed = T.passed + 1
        print("[SUCCESS]")
    else
        T.failed = T.failed + 1
        print("[FAILURE]")
        print("=> " .. tostring(err))
    end
end

function T.expect(cond, msg)
    if not cond then
        error(msg, 2)
    end
end

function T.msleep(ms)
    dnx.sys.msleep(ms)
end

function T.summary()
    print(
        string.format(
            "\nSUMMARY: executed: %d, passed: %d, failed: %d, skipped: %d",
            T.executed,
            T.passed,
            T.failed,
            T.skipped
        )
    )
end

-- Default accounts of the system are files of ROMFS image mounted in /etc.
-- Tests of a system without accounts hide them by unmounting /etc.
function T.default_accounts(visible)
    local cmd = visible and "mount /dev/rom romfs /etc validate" or "umount /etc"
    local ok, out = T.run(cmd)
    if not ok then
        error(cmd .. ": " .. out, 2)
    end
end

-- GPIO port A (/dev/gpio, port state as 32-bit word)
local GPIO = "/dev/gpio"
local out = 0

function T.port_read()
    local f = assert(io.open(GPIO, "rb"))
    f:setvbuf("no")
    local s = assert(f:read(4))
    f:close()
    return (string.unpack("<I4", s))
end

function T.port_write(v)
    out = v
    local f = assert(io.open(GPIO, "r+b"))
    f:setvbuf("no")
    f:write(string.pack("<I4", v))
    f:close()
end

function T.pin_set(n, level)
    if level then
        T.port_write(out | (1 << n))
    else
        T.port_write(out & ~(1 << n))
    end
end

function T.pin_get(n)
    return (T.port_read() >> n) & 1 == 1
end

-- execute shell command, returns true on success and output
function T.run(cmd)
    local p = assert(io.popen(cmd, "r"))
    local output = p:read("a")
    local ok = p:close()
    return ok, output
end

-- create device file if not exists (modprobe), raises error on failure
function T.modprobe(module, major, minor, path, config)
    if require("lfs").attributes(path) then
        return -- exists (can be opened by other driver)
    end
    local cmd = string.format("modprobe -i %s %d %d %s", module, major, minor, path)
    if config then
        cmd = cmd .. " -c " .. config
    end
    local ok, out = T.run(cmd)
    if not ok then
        error(cmd .. ": " .. out, 2)
    end
end

-- control device of test board (I2C:0 address 30h): command, returns response
function T.control(cmd)
    local path = "/dev/i2c-ow-ctl"
    T.modprobe("I2C", 0, 22, path, "address=0x30")
    local f = assert(io.open(path, "r+b"))
    f:setvbuf("no")
    assert(f:write(cmd))
    f:seek("set", 0)
    local r = assert(f:read(128)):match("^[^%z]*")
    f:close()
    return r
end

-- SPI devices of test board: all CS pins are configured (CS inactive) before
-- the first transfer, otherwise not configured devices are selected (CS low)
T.SPI_DEVICES = {
    { "/dev/spi-a", 0, 10, "cs_port=0,cs_pin=4" },
    { "/dev/spi-b", 0, 11, "cs_port=0,cs_pin=6" },
    { "/dev/spi-b-lsb", 0, 12, "cs_port=0,cs_pin=6,msb_first=0" },
    { "/dev/spi-a-mode1", 0, 13, "cs_port=0,cs_pin=4,mode=1" },
    { "/dev/spi-25lc256", 0, 14, "cs_port=0,cs_pin=7" },
    { "/dev/spi-sd", 0, 15, "cs_port=0,cs_pin=15" },
    { "/dev/spi-sdv1", 0, 16, "cs_port=0,cs_pin=17" },
    { "/dev/spi-nor-a", 0, 17, "cs_port=1,cs_pin=3" },
    { "/dev/spi-nor-b", 0, 18, "cs_port=1,cs_pin=4" },
    { "/dev/spi-nor-c", 0, 19, "cs_port=1,cs_pin=5" },
    { "/dev/spi-nor-d", 0, 20, "cs_port=1,cs_pin=6" },
    { "/dev/spi-nor-none", 0, 21, "cs_port=1,cs_pin=7" },
    { "/dev/spi-w5500", 0, 22, "cs_port=1,cs_pin=9" },
    { "/dev/spi-595", 1, 10, "cs_port=0,cs_pin=16" },
    { "/dev/spi-max3109", 1, 11, "cs_port=0,cs_pin=29" },
    { "/dev/spi-max3108", 1, 12, "cs_port=0,cs_pin=31" },
    { "/dev/spi-none", 2, 10, nil },
    { "/dev/spi-mcp", 2, 11, "cs_port=1,cs_pin=2" },
    { "/dev/spi-lcd", 3, 0, "cs_port=1,cs_pin=1,mode=0" },
    { "/dev/spi-eve", 3, 1, "cs_port=3,cs_pin=0,mode=0" },
}

function T.spi_devices()
    for _, d in ipairs(T.SPI_DEVICES) do
        T.modprobe("SPI", d[2], d[3], d[1], d[4])
    end
end

return T
