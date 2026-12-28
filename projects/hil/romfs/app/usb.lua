-- USB host for manual tests on the board: creates devices of all functions enabled in the USBH
-- configuration and shows connected devices.
--   lua /etc/usb.lua [start] [configuration]   e.g. lua /etc/usb.lua start port=fs (default: port=hs)
--   lua /etc/usb.lua stop                      umount file systems of USB disks first
-- The script can be started again: working devices are not changed. The number of functions is not
-- known, so "No such device" after the last disk, serial port etc. is not an error.
local HOST = "/dev/usbh"

-- device files, the first minor, number of minors (not configured ones are omitted)
local FUNCTIONS = {
    { "/dev/usbdisk", 33, 8 },
    { "/dev/ttyUSB", 1, 16 },
    { "/dev/usbkbd", 17 },
    { "/dev/usbmouse", 18 },
    { "/dev/usbpad", 19, 4 },
}

local function works(dev)
    local f = io.open(dev, "rb")
    if f then
        f:close()
    end
    return f ~= nil
end

local function modprobe(args)
    local p = assert(io.popen("modprobe " .. args, "r"))
    p:read("a")
    p:close()
end

-- a file left by a released driver is replaced
local function create(dev, minor, config)
    if not works(dev) then
        os.remove(dev)
        modprobe(string.format("-i USBH 0 %d %s%s", minor, dev, config and " -c " .. config or ""))
    end
    return works(dev)
end

local function devices()
    local list = {}
    for _, f in ipairs(FUNCTIONS) do
        for i = 0, (f[3] or 1) - 1 do
            list[#list + 1] = { dev = f[1] .. (f[3] and i or ""), minor = f[2] + i, first = i == 0 }
        end
    end
    return list
end

local cmd, config = arg[1] or "start", arg[2] or "port=hs"

if cmd == "stop" then
    local list = devices()
    for i = #list, 1, -1 do
        if works(list[i].dev) then
            modprobe("-r USBH 0 " .. list[i].minor)
        end
        os.remove(list[i].dev)
    end
    modprobe("-r USBH 0 0")
    assert(not works(HOST), "USBH is still used")
    os.remove(HOST)
    print("USB stopped")
elseif cmd == "start" then
    assert(create(HOST, 0, config), "USBH is not initialized, see dmesg")
    local names, available = { HOST }, true
    for _, d in ipairs(devices()) do
        available = (d.first or available) and create(d.dev, d.minor)
        if available then
            names[#names + 1] = d.dev
        end
    end
    print("Devices: " .. table.concat(names, " "))

    os.execute("sleep 3") -- detection of connected devices
    local log = {}
    for line in io.popen("dmesg", "r"):lines() do
        if line:find("Driver USBH:0-0 initialized", 1, true) then
            log = {}
        elseif line:find("] USBH:", 1, true) then
            log[#log + 1] = line
        end
    end
    print(#log > 0 and table.concat(log, "\n") or "No USB devices connected")
else
    print("Usage: lua " .. arg[0] .. " start|stop [configuration]")
end
