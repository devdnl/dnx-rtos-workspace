-- Shows registers of W5500 used by the W5500 driver (diagnostics, script w5500.sh must be
-- executed before). Executed by root: lua /etc/w5500regs.lua [seconds]
--   VER  04 = SPI works, other = wrong data
--   PHY  link bit, speed; OPMD 0 = chip was reset and is not configured
--   MAC, IP, GW, MASK, SIMR (FF = INTn pin is used), SR = states of sockets 0..7
-- A second SPI device with the same chip select is created: transfers of both are separate.
local spi = require("dnx.spi")
local dnx = require("dnx")

local DEV = "/dev/spi-w5500-dbg"
local CONFIG = "mode=0,msb_first=1,clk_divider=2,cs_port=10,cs_pin=1"

local function read(block, addr, n)
    local r = assert(spi.transceive(DEV, string.char(addr >> 8, addr & 255, block << 3) .. string.rep("\0", n)))
    return r:sub(4)
end

local function hex(s, sep)
    return (s:gsub(".", function(c)
        return string.format("%02X", c:byte()) .. (sep or "")
    end))
end

local function ip(s)
    return table.concat({ s:byte(1, -1) }, ".")
end

local f = io.open(DEV, "r")
if f then
    f:close()
else
    os.execute("modprobe -i SPI 4 1 " .. DEV .. " -c " .. CONFIG)
end

for _ = 1, (tonumber(arg[1]) or 10) * 2 do
    local c = read(0, 0, 0x19)
    local phy = read(0, 0x2E, 1):byte()
    local sr = ""
    for n = 0, 7 do
        sr = sr .. hex(read(n * 4 + 1, 3, 1)) .. " "
    end
    print(
        string.format(
            "VER %s PHY %02X link %d %3dM OPMD %d MAC %s IP %s GW %s MASK %s SIMR %s SR %s",
            hex(read(0, 0x39, 1)),
            phy,
            phy & 1,
            (phy & 2) ~= 0 and 100 or 10,
            (phy >> 6) & 1,
            hex(c:sub(10, 15), ":"):sub(1, -2),
            ip(c:sub(16, 19)),
            ip(c:sub(2, 5)),
            ip(c:sub(6, 9)),
            hex(c:sub(25, 25)),
            sr
        )
    )
    dnx.sys.msleep(500)
end
