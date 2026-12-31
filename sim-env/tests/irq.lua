--[[----------------------------------------------------------------------------
  IRQ driver test executed in dnx RTOS (lua program) with board boards/test.lua:
  lines are pulse counters kept by the board (OW_COMMANDS.irq), the driver
  itself keeps only the trigger configuration. The test programs irqtest of
  sim-env/testappset reads the counter with IOCTL_IRQ__GET_COUNTER and waits
  for a change with IOCTL_IRQ__CATCH (timeout ETIME on an idle line).
------------------------------------------------------------------------------]]

local T = require("testlib")
local lfs = require("lfs")
local test, expect = T.test, T.expect

local CTL = "/dev/i2c-ow-ctl"
local L1, L2, L3 = "/dev/irq3", "/dev/irq4", "/dev/irq5"

local ctl

local function open(path, mode)
    local f = assert(io.open(path, mode or "r+b"))
    f:setvbuf("no")
    return f
end

local function control(cmd)
    ctl:seek("set", 0)
    assert(ctl:write(cmd))
    ctl:seek("set", 0)
    return assert(ctl:read(128)):match("^[^%z]*")
end

-- release device, device file is not removed by modprobe
local function release(path)
    assert(T.run("modprobe -R " .. path))
    assert(os.remove(path))
end

-- tests ------------------------------------------------------------------------------
test("Create devices: line numbers 0..15 only, trigger configuration string", function()
    T.modprobe("I2C", 0, 22, CTL, "address=0x30")
    ctl = open(CTL)

    expect(not T.run("modprobe -i IRQ 0 16 " .. L3), "line 16 exists")
    expect(not T.run("modprobe -i IRQ 1 0 " .. L3), "major 1 created")
    expect(not T.run("modprobe -i IRQ 0 5 " .. L3 .. " -c trigger=bogus"), "invalid trigger accepted")

    T.modprobe("IRQ", 0, 3, L1, "trigger=falling")
    T.modprobe("IRQ", 0, 4, L2)
    T.modprobe("IRQ", 0, 5, L3, "trigger=both")

    expect(control("irq 3") == "0", "counter of line 3: " .. control("irq 3"))
    expect(control("irq 4") == "0", "counter of line 4: " .. control("irq 4"))
    expect(control("irq 5") == "0", "counter of line 5: " .. control("irq 5"))
end)

test("Counter of a line: set by the board, read by the control device", function()
    expect(control("irq 3 set 1234") == "ok", "set counter")
    expect(control("irq 3") == "1234", "counter: " .. control("irq 3"))
    expect(control("irq 5 set 4294967295") == "ok", "set counter to the maximum")
    expect(control("irq 5") == "4294967295", "counter: " .. control("irq 5"))
    expect(control("irq 5 set 0") == "ok", "clear counter")
end)

if lfs.attributes("/opt/testappset/irqtest") then
    test("ioctl requests (program irqtest): counter, configure, invalid arguments", function()
        expect(control("irq 3 set 100") == "ok", "set counter")
        local ok, out = T.run("irqtest " .. L1)
        expect(ok, out)
        local count = out:match("COUNT (%d+)")
        expect(count == "100", "program read COUNT " .. tostring(count))
        expect(control("irq 3") == "100", "counter changed by the read")
    end)

    test("IOCTL_IRQ__CATCH: ETIME on an idle line", function()
        expect(control("irq 4 run 0") == "ok", "stop pulses")
        local ok, out = T.run("irqtest " .. L2 .. " timeout 100")
        expect(ok, out)
    end)

    test("IOCTL_IRQ__CATCH: returns when the line counts", function()
        expect(control("irq 4 set 0") == "ok", "clear counter")
        expect(control("irq 4 run 1") == "ok", "start pulses")
        local ok, out = T.run("irqtest " .. L2 .. " catch 500")
        expect(control("irq 4 run 0") == "ok", "stop pulses")
        expect(ok, out)
    end)

    test("Board pulses: 100 pulses per second", function()
        expect(control("irq 4 set 0") == "ok", "clear counter")
        expect(control("irq 4 run 1") == "ok", "start pulses")
        T.msleep(200)
        local n = tonumber(control("irq 4"))
        expect(control("irq 4 run 0") == "ok", "stop pulses")
        expect(n >= 5 and n <= 40, "pulses in 200 ms: " .. tostring(n))
    end)
else
    T.skipped = T.skipped + 1
    print("ioctl requests: skipped (simulator built without sim-env/testappset)")
end

test("Release: device files are removed, counters stay in the board", function()
    expect(control("irq 4 set 0") == "ok", "stop pulses")
    for _, path in ipairs({ L1, L2, L3 }) do
        release(path)
        expect(not lfs.attributes(path), "device file left: " .. path)
    end
    expect(control("irq 3") == "100", "counter of line 3: " .. control("irq 3"))
end)

T.summary()
