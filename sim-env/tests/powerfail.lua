--[[----------------------------------------------------------------------------
  Power loss test executed in dnx RTOS (lua program): host disk 5 (simulator
  option --disk 5=<file>, 8 MiB, free after the partition test) is accessed by
  the HOSTDISK driver, which emulates a power loss during write (keys
  fail_after and torn, see hostdisk_ioctl.h of the driver): after N write
  requests the next one is interrupted (only the first `torn` bytes reach the
  disk) and all following data are dropped without error, so the file system
  works as if the data were written, but the disk keeps the state from the
  moment of the power loss.

  Each cycle (file system, N, torn):
    1. format, create the baseline files, unmount (the baseline is on the disk),
    2. mount, arm the power loss, run the workload (create, append, overwrite,
       rename, remove), unmount (data are dropped after the power loss),
    3. restore the power, mount again (recovery),
    4. check: the mount succeeds, the baseline files (not touched by the
       workload) are intact, every directory and file of the tree can be read
       and the file system accepts new data.

  File systems with the power loss protection are tested: flatfs and ext3/ext4
  with the journal. The last file system stays unmounted (ext4), so
  tools/simtest.py checks the disk image by e2fsck.
  Arguments: [quick] - shorter list of cut points.
------------------------------------------------------------------------------]]

local T = require("testlib")
local lfs = require("lfs")
local test, expect = T.test, T.expect

local RAW = "/dev/hostdisk5"
local MNT = "/mnt/powerfail"
local BASE_FILES = 8

-- number of write requests that complete before the power loss
local CUT_POINTS = { 0, 1, 2, 3, 5, 8, 13, 21, 34, 55, 100, 200, 400, 800, 1600 }
local QUICK_CUT_POINTS = { 0, 2, 5, 13, 55 }

-- bytes of the interrupted request that reach the disk
local TORN = { 0, 512 }

local FILESYSTEMS = {
    { name = "flatfs", mkfs = "mkflatfs " .. RAW .. " 64", fs = "flatfs" },
    { name = "ext3 (journal)", mkfs = "mkext -e 3 -j -l pf3 -i " .. RAW, fs = "ext4fs" },
    { name = "ext4 (journal)", mkfs = "mkext -e 4 -j -l pf4 -i " .. RAW, fs = "ext4fs" },
}

local function run(cmd)
    local ok, out = T.run(cmd)
    if not ok then
        error(cmd .. ": " .. out, 2)
    end
    return out
end

local function pattern(n, seed)
    local t, x = {}, seed
    for i = 1, n do
        x = (x * 1103515245 + 12345) & 0x7FFFFFFF
        t[i] = string.char((x >> 16) & 0xFF)
    end
    return table.concat(t)
end

-- the file is closed also on write error (otherwise the file system stays busy)
local function write_file(path, data, mode)
    local f, err = io.open(path, mode or "wb")
    if not f then
        error(err, 2)
    end
    local ok, werr = f:write(data)
    f:close()
    if not ok then
        error(werr, 2)
    end
end

local function read_file(path)
    local f, err = io.open(path, "rb")
    if not f then
        error(err, 2)
    end
    local data, rerr = f:read("a")
    f:close()
    if not data then
        error(path .. ": " .. tostring(rerr), 2)
    end
    return data
end

local function baseline_data(i)
    return pattern(1500 + i * 700, 100 + i)
end

local function power(cfg)
    run("modprobe -c " .. RAW .. " " .. cfg)
end

local function mount(fsdef)
    local ok, out = T.run("mount " .. RAW .. " " .. fsdef.fs .. " " .. MNT)
    if not ok then
        local _, log = T.run("dmesg")
        local last = {}
        for line in (log or ""):gmatch("[^\r\n]+") do
            last[#last + 1] = line
            if #last > 3 then
                table.remove(last, 1)
            end
        end
        error("mount failed: " .. out .. " [" .. table.concat(last, " | ") .. "]", 2)
    end
end

-- unmount, after the power loss the file system can report errors, so more attempts are made
local function unmount()
    for _ = 1, 3 do
        if T.run("umount " .. MNT) then
            return true
        end
    end
    return false
end

local function make_baseline()
    assert(lfs.mkdir(MNT .. "/base"))
    for i = 1, BASE_FILES do
        write_file(MNT .. "/base/b" .. i, baseline_data(i))
    end
end

-- file system operations during which the power is lost, errors are ignored
local function workload()
    local W = MNT .. "/work"
    local function try(fn, ...)
        pcall(fn, ...)
    end

    try(lfs.mkdir, W)
    for i = 1, 10 do
        try(write_file, W .. "/f" .. i, pattern(2000 + i * 900, 200 + i))
    end

    try(lfs.mkdir, W .. "/sub")
    for i = 1, 4 do
        try(write_file, W .. "/sub/s" .. i, pattern(4096 * i, 300 + i))
    end

    for i = 1, 10, 3 do
        try(os.remove, W .. "/f" .. i)
    end

    try(os.rename, W .. "/f2", W .. "/sub/f2r")
    try(write_file, W .. "/f3", pattern(3000, 400), "ab")
    try(write_file, W .. "/f5", pattern(100, 500), "r+b")
    try(write_file, W .. "/new", pattern(6000, 600))
end

-- check of the file system after the recovery
local function verify()
    for i = 1, BASE_FILES do
        expect(read_file(MNT .. "/base/b" .. i) == baseline_data(i), "baseline file b" .. i .. " damaged")
    end

    local function walk(dir)
        for name in lfs.dir(dir) do
            if name ~= "." and name ~= ".." then
                local path = dir .. "/" .. name
                local attr = lfs.attributes(path)
                expect(attr, "no attributes of " .. path)
                if attr.mode == "directory" then
                    walk(path)
                else
                    read_file(path)
                end
            end
        end
    end
    walk(MNT)

    local data = pattern(5000, 999)
    write_file(MNT .. "/after", data)
    expect(read_file(MNT .. "/after") == data, "new file")
end

-- number of files of the workload that survived the power loss
local function survivors()
    local count = 0
    if lfs.attributes(MNT .. "/work") then
        for name in lfs.dir(MNT .. "/work") do
            if name ~= "." and name ~= ".." then
                count = count + 1
            end
        end
    end
    return count
end

-- single cycle, error is raised on failure
local function cycle(fsdef, n, torn)
    power("fail_after=-1,torn=0")
    run(fsdef.mkfs)

    mount(fsdef)
    make_baseline()
    expect(unmount(), "unmount of the baseline")

    -- the power is lost while the system works (writes of the mount itself, e.g. the superblock of ext4
    -- with checksums, are not interrupted: a torn write of the only copy of a superblock is not recoverable)
    mount(fsdef)
    power("fail_after=" .. n .. ",torn=" .. torn)
    workload()
    expect(unmount(), "unmount after the power loss")

    power("fail_after=-1,torn=0")
    mount(fsdef) -- recovery
    local alive = survivors()
    verify()
    expect(unmount(), "unmount after the recovery")
    return alive
end

T.modprobe("HOSTDISK", 5, 0, RAW)
lfs.mkdir(MNT)

local cuts = (({ ... })[1] == "quick") and QUICK_CUT_POINTS or CUT_POINTS

for _, fsdef in ipairs(FILESYSTEMS) do
    test(fsdef.name .. ": power loss at " .. #cuts * #TORN .. " points", function()
        local failures = {}
        local alive = {}
        for _, n in ipairs(cuts) do
            for _, torn in ipairs(TORN) do
                local ok, err = pcall(cycle, fsdef, n, torn)
                if ok then
                    alive[#alive + 1] = n .. "/" .. torn .. ":" .. err
                else
                    failures[#failures + 1] = string.format("[after %d requests, torn %d] %s", n, torn, tostring(err))
                    T.run("umount " .. MNT) -- the next cycle starts from the unmounted disk
                end
            end
        end
        print("    entries of the workload after recovery (cut/torn:count): " .. table.concat(alive, " "))
        local shown = table.concat(failures, "; ", 1, math.min(#failures, 4))
        expect(#failures == 0, #failures .. " cycles failed: " .. shown)
    end)
end

test("Release the disk", function()
    power("fail_after=-1,torn=0")
    run("modprobe -r HOSTDISK 5 0")
    os.remove(RAW)
end)

T.summary()
