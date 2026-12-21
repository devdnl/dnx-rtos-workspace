-- Device side of USBD driver test, the host is tools/simtest.py (USB/IP protocol) or tools/hiltest.py.
--   lua usbd.lua echo <device> <bytes> [block]   data received from serial port is sent back
--   lua usbd.lua send <device> <size>...         blocks of data are sent (each by one write)
--   lua usbd.lua report <device> <count>         reports of HID interface are sent back
local cmd, dev = arg[1], arg[2]
local f = assert(io.open(dev, "r+b"))
f:setvbuf("no")

local count = 0

if cmd == "echo" then
    local rest = tonumber(arg[3])
    local block = tonumber(arg[4] or 700)
    while rest > 0 do
        local data = assert(f:read(math.min(rest, block)))
        assert(f:write(data))
        rest = rest - #data
        count = count + #data
    end
elseif cmd == "send" then
    for i = 3, #arg do
        local size = tonumber(arg[i])
        assert(f:write(string.char(64 + i):rep(size)))
        count = count + size
    end
elseif cmd == "report" then
    for _ = 1, tonumber(arg[3]) do
        local report = assert(f:read(64))
        assert(f:write(report:reverse()))
        count = count + #report
    end
end

f:close()
print("USBD " .. cmd .. ": " .. count .. " bytes")
