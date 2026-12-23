-- Disk of USB host driver (USBH), executed by tools/simtest.py and tools/hiltest.py.
--   lua usbh.lua read <device> <KiB>    two reads of data from the begin of the disk, data must be the same
--   lua usbh.lua write <device> <KiB>   data (after the first 32 KiB) is replaced by random data, read back
--                                       and restored
--   lua usbh.lua serial <device> <count>  data written to serial port must be received (adapter with connected
--                                       TX and RX)
local dnx = require("dnx")

local BLOCK = 32768

local cmd, dev, kib = arg[1], arg[2], tonumber(arg[3])
local f = assert(io.open(dev, (cmd == "write" or cmd == "serial") and "r+b" or "rb"))
f:setvbuf("no")

local function speed(bytes, start)
    local time = math.max(dnx.sys.uptime() - start, 1)
    return string.format("%d KiB/s", bytes // 1024 * 1000 // time)
end

if cmd == "read" then
    local sums, info = {}, ""

    for i = 1, 2 do
        assert(f:seek("set", 0))
        local sum, n, start = 0, 0, dnx.sys.uptime()
        while n < kib * 1024 do
            local data = assert(f:read(BLOCK))
            for pos = 1, #data - 3, 509 do
                sum = (sum * 31 + string.unpack("<I4", data, pos)) & 0x7FFFFFFF
            end
            n = n + #data
        end
        sums[i], info = sum, speed(n, start)
    end

    assert(sums[1] == sums[2], "data of the second read is different")
    print("USBH read: OK, " .. info)
elseif cmd == "write" then
    local info

    for n = BLOCK, kib * 1024, BLOCK do
        assert(f:seek("set", n))
        local old = assert(f:read(BLOCK))

        local t = {}
        for i = 1, BLOCK / 64 do
            t[i] = string.pack("<I4", math.random(0, 0x7FFFFFFF)):rep(16)
        end
        local new = table.concat(t)

        assert(f:seek("set", n))
        local start = dnx.sys.uptime()
        assert(f:write(new))
        info = "the last block " .. speed(BLOCK, start)

        assert(f:seek("set", n))
        local data = assert(f:read(BLOCK))

        assert(f:seek("set", n))
        assert(f:write(old))
        assert(f:seek("set", n))
        local restored = assert(f:read(BLOCK))

        assert(data == new, "read data is different than written")
        assert(restored == old, "data is not restored")
    end

    print("USBH write: OK, " .. info)
elseif cmd == "serial" then
    for i = 1, kib do
        local t = {}
        for n = 1, math.random(1, 900) do
            t[n] = string.char(math.random(0, 255))
        end
        local data = table.concat(t)
        assert(f:write(data))
        assert(f:read(#data) == data, "received data is different than sent")
    end
    print("USBH serial: OK")
end

f:close()
