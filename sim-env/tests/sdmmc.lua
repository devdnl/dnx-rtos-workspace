--[[----------------------------------------------------------------------------
  SDMMC driver test executed in dnx RTOS (lua program): common part of the
  driver with low level driver of the simulator. Card is the host disk selected
  by key host_disk: disk 7 (simulator option --disk 7=<file>, tools/simtest.py).
  Tested: selection of the host disk, configuration string (initialization and IOCTL_SDMMC__CONFIGURE_STR
  by modprobe -c), reinitialization of the card with new configuration, data
  transfers and file system on the card.
------------------------------------------------------------------------------]]

local T = require("testlib")
local lfs = require("lfs")
local test, expect = T.test, T.expect

local DEV = "/dev/sdmmc0"
local MNT = "/mnt/sdmmc"
local SIZE = 16 * 1024 * 1024 -- card size (tools/simtest.py)
local DISK = "host_disk=7"
local BLOCK = 512
local BASE = 200 * BLOCK -- tested area
local AREA = 8 * BLOCK -- tested area size

local function run(cmd)
    local ok, out = T.run(cmd)
    if not ok then
        error(cmd .. ": " .. out, 2)
    end
    return out
end

local function fails(cmd)
    local ok = T.run(cmd)
    return not ok
end

local function pattern(n, seed)
    local t, x = {}, seed
    for i = 1, n do
        x = (x * 1103515245 + 12345) & 0x7FFFFFFF
        t[i] = string.char((x >> 16) & 0xFF)
    end
    return table.concat(t)
end

local function dev_rw(pos, data, len)
    local f = assert(io.open(DEV, "r+b"))
    f:setvbuf("no")
    f:seek("set", pos)
    local res, err
    if data then
        res, err = f:write(data)
    else
        res, err = f:read(len)
    end
    f:close()
    if not res then
        error((data and "write" or "read") .. " error at " .. pos .. ": " .. tostring(err), 2)
    end
    return res
end

local model -- expected content of tested area

test("Controller without card is not initialized", function()
    expect(fails("modprobe -i SDMMC 1 0 /dev/sdmmc1"), "initialized without host_disk")
    expect(fails("modprobe -i SDMMC 1 0 /dev/sdmmc1 -c host_disk=10"), "accepted host_disk=10")
    expect(not lfs.attributes("/dev/sdmmc1"), "node created")
end)

test("Invalid configuration strings are rejected", function()
    for _, cfg in ipairs({
        "bus_wide=3",
        "bus_wide=2", -- index of name is not accepted for numeric names
        "device_type=emmc",
        "device_type=sd,speed_mode=mmc_ddr",
        "device_type=mmc,speed_mode=sd_ultra",
    }) do
        expect(fails("modprobe -i SDMMC 0 0 " .. DEV .. " -c " .. cfg .. "," .. DISK), "accepted: " .. cfg)
    end
    expect(not lfs.attributes(DEV), "node created")
end)

test("Initialize with configuration string", function()
    T.modprobe("SDMMC", 0, 0, DEV, "bus_wide=4,speed_mode=high,hw_flow_ctrl," .. DISK)
    expect(lfs.attributes(DEV, "mode") == "block device", "not a block device")
    expect(lfs.attributes(DEV, "size") == SIZE, "size: " .. tostring(lfs.attributes(DEV, "size")))
end)

test("Host disk used by card is not available for other controller", function()
    expect(fails("modprobe -i SDMMC 1 0 /dev/sdmmc1 -c " .. DISK), "disk opened twice")
    expect(not lfs.attributes("/dev/sdmmc1"), "node created")
end)

test("Write and read blocks", function()
    model = pattern(AREA, 1)
    dev_rw(BASE, model)
    expect(dev_rw(BASE, nil, AREA) == model, "data mismatch")
end)

test("Unaligned write and read", function()
    local d = pattern(700, 2)
    dev_rw(BASE + 300, d)
    model = model:sub(1, 300) .. d .. model:sub(300 + #d + 1)
    expect(dev_rw(BASE, nil, AREA) == model, "data mismatch")
    expect(dev_rw(BASE + 511, nil, 3) == model:sub(512, 514), "data mismatch (small read)")
end)

test("Reconfiguration initializes card again, data is kept", function()
    run("modprobe -c " .. DEV .. " device_type=mmc,bus_wide=8,clock_div=4," .. DISK)
    expect(dev_rw(BASE, nil, AREA) == model, "data mismatch")
end)

test("Invalid reconfiguration is rejected, device works", function()
    expect(fails("modprobe -c " .. DEV .. " device_type=mmc,speed_mode=sd_ultra," .. DISK), "accepted")
    expect(fails("modprobe -c " .. DEV .. " bus_wide=2," .. DISK), "accepted")
    expect(fails("modprobe -c " .. DEV .. " host_disk=-2"), "accepted host_disk=-2")
    expect(dev_rw(BASE, nil, AREA) == model, "data mismatch")
end)

test("Reconfiguration without host_disk removes card", function()
    expect(fails("modprobe -c " .. DEV .. " bus_wide=4"), "card initialized without host_disk")
    local f = assert(io.open(DEV, "rb"))
    local d = f:read(BLOCK)
    f:close()
    expect(not d, "read without card")
    run("modprobe -c " .. DEV .. " bus_wide=4," .. DISK)
    expect(dev_rw(BASE, nil, AREA) == model, "data mismatch")
end)

test("File system on card after reconfiguration", function()
    run("mkext -i " .. DEV)
    run("mkdir " .. MNT)
    run("mount " .. DEV .. " ext4fs " .. MNT)
    local data = pattern(30000, 3)
    local f = assert(io.open(MNT .. "/file.bin", "wb"))
    assert(f:write(data))
    f:close()
    run("umount " .. MNT)

    run("modprobe -c " .. DEV .. " device_type=sd,bus_wide=1," .. DISK)

    run("mount " .. DEV .. " ext4fs " .. MNT)
    f = assert(io.open(MNT .. "/file.bin", "rb"))
    local rd = f:read("a")
    f:close()
    run("umount " .. MNT)
    expect(rd == data, "file data mismatch")
end)

T.summary()
