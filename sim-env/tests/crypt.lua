--[[----------------------------------------------------------------------------
  Encrypted volume test executed in dnx RTOS (lua program): CRYPT driver
  (LUKS1) and cryptsetup program on host disk 8 (simulator option
  --disk 8=<file>) with emulated hardware constraints of SD card (block size
  512 B, buffer alignment 32 B: header of volume is written by read-modify-write
  of the block layer).
  The volume is left formatted by mkext (ext2) and closed, key slot 0 destroyed,
  key slot 1 opened by key file /tmp/crypt-key2 (tools/simtest.py executes
  fstest on it and checks the volume by libcryptsetup of Linux cryptsetup).
------------------------------------------------------------------------------]]

local T = require("testlib")
local lfs = require("lfs")
local test, expect = T.test, T.expect

local DISK = "/dev/cdisk"
local NAME = "cdisk"
local NODE = "/dev/mapper/" .. NAME
local CFG_NODE = "/dev/mapper/cfg"
local MNT = "/mnt/crypt"
local KEY1 = "/tmp/crypt-key1"
local KEY2 = "/tmp/crypt-key2"
local SECTOR = 512
local AREA = 40 * SECTOR -- tested area of data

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

local function write_file(path, data)
    local f = assert(io.open(path, "wb"))
    assert(f:write(data))
    f:close()
end

local function dev_write(f, pos, data)
    f:seek("set", pos)
    local ok, err = f:write(data)
    if not ok then
        error("write error at " .. pos .. ": " .. tostring(err), 2)
    end
end

local function dev_read(f, pos, len)
    f:seek("set", pos)
    local data, err = f:read(len)
    if not data then
        error("read error at " .. pos .. ": " .. tostring(err), 2)
    end
    return data
end

-- key slots of luksDump: table slot -> iterations (enabled slots)
local function slots()
    local out = run("cryptsetup luksDump " .. DISK)
    local s = {}
    for n, it in out:gmatch("Key Slot (%d): ENABLED%s+Iterations:%s+(%d+)") do
        s[tonumber(n)] = tonumber(it)
    end
    return s, out
end

local model -- expected content of tested area

test("Disk with constraints and key files", function()
    T.modprobe("HOSTDISK", 8, 0, DISK, "block_size=512,buffer_align=32")
    write_file(KEY1, "dnx-first-key")
    write_file(KEY2, "dnx second key\n")
    expect(fails("cryptsetup isLuks " .. DISK), "empty disk is LUKS volume")
end)

test("Format (luksFormat), header", function()
    local out = run("cryptsetup -q -d " .. KEY1 .. " --pbkdf-force-iterations 1000 luksFormat " .. DISK)
    expect(out:find("Key slot 0 created"), "output: " .. out)
    run("cryptsetup isLuks " .. DISK)

    local s, dump = slots()
    expect(s[0] == 1000 and not s[1], "key slots: " .. dump)
    expect(dump:find("Cipher mode:%s+xts%-plain64"), "cipher: " .. dump)
    expect(dump:find("Payload offset:%s+4096"), "data offset: " .. dump)
    expect(dump:find("MK bits:%s+512"), "key size: " .. dump)
end)

test("Wrong passphrase, unknown cipher", function()
    expect(fails("cryptsetup -d " .. KEY2 .. " open " .. DISK .. " " .. NAME), "opened by wrong key")
    expect(not lfs.attributes(NODE), "node of failed open exists")
    write_file("/tmp/crypt-bad", "dnx-first-ke") -- prefix of key 1
    expect(fails("cryptsetup -d /tmp/crypt-bad open " .. DISK .. " " .. NAME), "opened by wrong passphrase")
    expect(fails("cryptsetup -d " .. KEY1 .. " -S 1 open " .. DISK .. " " .. NAME), "opened by inactive slot")
    expect(
        fails("cryptsetup -q -d " .. KEY1 .. " -c serpent-xts-plain64 luksFormat " .. DISK),
        "format with unknown cipher"
    )
    expect(slots()[0] == 1000, "header changed by failed format")
end)

test("Add key (measured iterations)", function()
    local out = run("cryptsetup -d " .. KEY1 .. " -i 100 luksAddKey " .. DISK .. " " .. KEY2)
    expect(out:find("Key slot 1 created"), "output: " .. out)
    local s, dump = slots()
    expect(s[0] == 1000 and s[1] and s[1] >= 1000, "key slots: " .. dump)
end)

test("Open by key file of configuration string (wrbuf 1024)", function()
    run("modprobe -i CRYPT 9 0 " .. CFG_NODE .. " -c path=" .. DISK .. ",keyfile=" .. KEY2 .. ",wrbuf=1024")
    local out = run("cryptsetup status " .. CFG_NODE)
    expect(out:find("is active") and out:find("key slot: 1") and out:find("wrbuf:%s+1024"), "status: " .. out)
    expect(lfs.attributes(CFG_NODE, "mode") == "block device", "not a block device")
    expect(lfs.attributes(CFG_NODE, "size") == (16 * 1024 * 1024 - 4096 * SECTOR), "size of data")
end)

test("Aligned and unaligned writes, reads", function()
    local f = assert(io.open(CFG_NODE, "r+b"))
    f:setvbuf("no")

    model = pattern(AREA, 1)
    dev_write(f, 0, model)

    for i, w in ipairs({ { 3, 1 }, { 511, 2 }, { 1000, 1300 }, { 5000, 4700 }, { AREA - 1, 1 } }) do
        local off, len = w[1], w[2]
        local d = pattern(len, 10 + i)
        dev_write(f, off, d)
        model = model:sub(1, off) .. d .. model:sub(off + len + 1)
    end

    expect(dev_read(f, 0, AREA) == model, "data mismatch")
    for _, r in ipairs({ { 0, 1 }, { 1, 511 }, { 100, 1300 }, { 700, 9000 }, { AREA - 5, 5 } }) do
        local off, len = r[1], r[2]
        expect(dev_read(f, off, len) == model:sub(off + 1, off + len), "data mismatch at " .. off)
    end
    f:close()

    -- data are encrypted on disk
    f = assert(io.open(DISK, "rb"))
    local raw = dev_read(f, 4096 * SECTOR, 4096)
    f:close()
    expect(raw ~= model:sub(1, 4096), "data are not encrypted")
end)

test("Close, open by cryptsetup (wrbuf 4096), data", function()
    run("cryptsetup close " .. CFG_NODE)
    expect(not lfs.attributes(CFG_NODE), "node not removed")

    run("cryptsetup -d " .. KEY1 .. " open " .. DISK .. " " .. NAME)
    expect(fails("cryptsetup -d " .. KEY1 .. " open " .. DISK .. " " .. NAME), "opened twice")
    local f = assert(io.open(NODE, "rb"))
    f:setvbuf("no")
    local rd = dev_read(f, 0, AREA)
    f:close()
    expect(rd == model, "data mismatch")
end)

test("Format ext2 (mkext), closing of mounted volume", function()
    run("mkext -i " .. NODE)
    run("mkdir " .. MNT)
    run("mount " .. NODE .. " ext4fs " .. MNT)
    local data = pattern(30000, 3)
    write_file(MNT .. "/file.bin", data)

    expect(fails("cryptsetup close " .. NAME), "mounted volume closed")
    expect(fails("cryptsetup -q -d " .. KEY1 .. " luksFormat " .. DISK), "open volume formatted")

    run("umount " .. MNT)
    run("cryptsetup close " .. NAME)
    run("cryptsetup -d " .. KEY2 .. " open " .. DISK .. " " .. NAME)
    run("mount " .. NODE .. " ext4fs " .. MNT)
    local f = assert(io.open(MNT .. "/file.bin", "rb"))
    local rd = f:read("a")
    f:close()
    expect(rd == data, "file data mismatch")
    run("umount " .. MNT)
    run("cryptsetup close " .. NAME)
end)

test("Destroy key slot 0 (luksKillSlot)", function()
    expect(fails("cryptsetup -d " .. KEY2 .. " luksKillSlot " .. DISK .. " 2"), "inactive slot destroyed")
    run("cryptsetup -d " .. KEY2 .. " luksKillSlot " .. DISK .. " 0")
    local s, dump = slots()
    expect(not s[0] and s[1], "key slots: " .. dump)
    expect(fails("cryptsetup -d " .. KEY1 .. " open " .. DISK .. " " .. NAME), "opened by destroyed slot")
    run("cryptsetup -d " .. KEY2 .. " open " .. DISK .. " " .. NAME)
    run("cryptsetup close " .. NAME)
end)

test("Benchmark", function()
    local out = run("cryptsetup benchmark")
    local sha256 = tonumber(out:match("PBKDF2%-sha256%s+(%d+) iterations"))
    local enc, dec = out:match("aes%-xts%s+512b%s+([%d.]+) MiB/s%s+([%d.]+) MiB/s")
    expect(sha256 and sha256 > 0 and tonumber(enc) and tonumber(dec), "output: " .. out)
    out = run("cryptsetup -c aes-cbc-essiv:sha256 -s 128 benchmark")
    expect(out:find("aes%-cbc%s+128b"), "output: " .. out)
    expect(fails("cryptsetup -c twofish-xts-plain64 benchmark"), "unknown cipher measured")
end)

T.summary()
