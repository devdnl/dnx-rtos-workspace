--[[----------------------------------------------------------------------------
  IRQ driver test executed in dnx RTOS (lua program) with board boards/test.lua:
  lines 3..5 are pulse counters set by the board (OW_COMMANDS.irq), line 9 is
  connected to PG9 (output of the system) and line 8 to PG8 (PG1 by an inverter
  of the board): edges selected by the trigger are counted. The test program
  irqtest of sim-env/testappset reads the counter with IOCTL_IRQ__GET_COUNTER
  and waits for a pulse with IOCTL_IRQ__CATCH (timeout ETIME on an idle line).
------------------------------------------------------------------------------]]

local T = require("testlib")
local dnx = require("dnx")
local lfs = require("lfs")
local test, expect = T.test, T.expect

local CTL = "/dev/i2c-ow-ctl"
local L1, L2, L3 = "/dev/irq3", "/dev/irq4", "/dev/irq5"
local L8, L9 = "/dev/irq8", "/dev/irq9"
local GPIOG, GPIOH = "/dev/gpiog", "/dev/gpioh"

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

-- counter of line
local function count(line)
    return tonumber(control("irq " .. line))
end

-- write states of GPIO port (all pins)
local function port_write(path, ...)
    local f = open(path)
    for _, v in ipairs({ ... }) do
        assert(f:write(string.pack("<I4", v)))
    end
    f:close()
end

local function trigger(path, mode)
    assert(T.run(string.format("modprobe -c %s trigger=%s", path, mode)))
end

-- tests ------------------------------------------------------------------------------
test("Create devices: line numbers 0..15 only, trigger configuration string", function()
    T.modprobe("I2C", 0, 22, CTL, "address=0x30")
    ctl = open(CTL)

    expect(not T.run("modprobe -i IRQ 0 16 " .. L3), "line 16 exists")
    expect(not T.run("modprobe -i IRQ 1 0 " .. L3), "major 1 created")
    expect(not T.run("modprobe -i IRQ 0 5 " .. L3 .. " -c trigger=bogus"), "invalid trigger accepted")
    expect(not T.run("modprobe -i IRQ 0 5 " .. L3 .. " -c trigger=low"), "level trigger accepted")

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

test("GPIO pin of line: edges selected by the trigger are counted", function()
    T.modprobe("GPIO", 6, 0, GPIOG)
    T.modprobe("GPIO", 7, 0, GPIOH)
    T.modprobe("IRQ", 0, 8, L8)
    T.modprobe("IRQ", 0, 9, L9)
    port_write(GPIOG, 0)
    -- PG9: 3 rising and 2 falling edges, then low
    for _, c in ipairs({ { "disabled", 0 }, { "rising", 3 }, { "falling", 3 }, { "both", 6 } }) do
        trigger(L9, c[1])
        local n = count(9)
        port_write(GPIOG, 1 << 9, 0, 1 << 9, 1 << 9, 0, 1 << 9, 0)
        expect(count(9) - n == c[2], string.format("trigger %s: %d edges, expected %d", c[1], count(9) - n, c[2]))
    end
    local n = count(9)
    port_write(GPIOG, 1 << 10, 0)
    expect(count(9) == n, "edge of other pin counted")
end)

test("GPIO pin of line: levels driven by the board", function()
    port_write(GPIOG, 0)
    trigger(L9, "both")
    local n = count(9)
    control("irq 9 drive PG9 1 0 1")
    expect(count(9) - n == 3, "edges driven by the board: " .. count(9) - n)
    port_write(GPIOG, 1 << 9, 0) -- pin is driven by the board: level is not changed
    expect(count(9) - n == 3, "edge of driven pin counted: " .. count(9) - n)
    control("irq 9 drive PG9 z") -- output of the system: low
    expect(count(9) - n == 4, "edge after release: " .. count(9) - n)
end)

test("GPIO pin of line: other port, disconnected line, invalid pin", function()
    trigger(L9, "rising")
    expect(control("irq 9 connect PH9") == "ok", "connect PH9")
    local n = count(9)
    port_write(GPIOG, 1 << 9, 0)
    expect(count(9) == n, "edge of disconnected PG9")
    port_write(GPIOH, 1 << 9, 0)
    expect(count(9) == n + 1, "edges of PH9: " .. count(9) - n)
    expect(control("irq 9 connect none") == "ok", "disconnect")
    port_write(GPIOH, 1 << 9, 0)
    expect(count(9) == n + 1, "edge of disconnected line")
    expect(control("irq 9 connect PG8"):find("^error"), "pin PG8 connected to line 9")
    expect(control("irq 9 connect PG9") == "ok", "connect PG9")
end)

if lfs.attributes("/opt/testappset/irqtest") then
    test("GPIO pin of line: IOCTL_IRQ__CATCH returns at the edge", function()
        local log = "/tmp/irqtest.log"
        port_write(GPIOG, 0) -- PG8 high (inverter)
        T.msleep(50)
        local pid = assert(dnx.proc.spawn("irqtest " .. L8 .. " catch 5000", { stdout = log, stderr = log }))
        T.msleep(300)
        expect(not dnx.proc.wait(pid, 1), "caught without edge")
        port_write(GPIOG, 1 << 1) -- PG8 low
        local status = dnx.proc.wait(pid, 1000)
        if not status then
            dnx.proc.kill(pid)
            dnx.proc.wait(pid, 1000)
        end
        os.remove(log)
        expect(status == 0, "falling edge not caught: " .. tostring(status))
        port_write(GPIOG, 0)
    end)

    test("IOCTL_IRQ__TRIGGER: software trigger, request without argument", function()
        local ok, out = T.run("irqtest " .. L1 .. " trigger 0")
        expect(ok, out)
    end)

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

    test("IOCTL_IRQ__CATCH: pulse counted before the call is pending, reported once", function()
        expect(T.run("modprobe -c " .. L2 .. " trigger=rising"))
        expect(T.run("irqtest " .. L2 .. " timeout 0"), "pulse pending after configuration")
        expect(control("irq 4 set 1000") == "ok", "pulses")
        local ok, out = T.run("irqtest " .. L2 .. " catch 0")
        expect(ok, "pulses before the call lost: " .. out)
        ok, out = T.run("irqtest " .. L2 .. " timeout 50")
        expect(ok, "the same pulses caught again: " .. out)
    end)

    test("IOCTL_IRQ__CATCH: counter cleared by the board is not a pulse", function()
        expect(control("irq 4 set 0") == "ok", "clear counter")
        local ok, out = T.run("irqtest " .. L2 .. " timeout 50")
        expect(ok, out)
        expect(control("irq 4 set 1") == "ok", "pulse")
        ok, out = T.run("irqtest " .. L2 .. " catch 0")
        expect(ok, out)
    end)

    test("Disabled line: pulses are ignored, also after the line is enabled", function()
        expect(T.run("modprobe -c " .. L2 .. " trigger=disabled"))
        expect(control("irq 4 set 500") == "ok", "pulses")
        local ok, out = T.run("irqtest " .. L2 .. " timeout 50") -- enables the line
        expect(ok, out)
        expect(out:match("COUNT (%d+)") == "500", "counter: " .. out)
    end)

    test("IOCTL_IRQ__CATCH: wait of killed process is finished", function()
        local log = "/tmp/irqtest.log"
        local pid = assert(dnx.proc.spawn("irqtest " .. L2 .. " timeout 20000", { stdout = log, stderr = log }))
        T.msleep(300)
        dnx.proc.kill(pid)
        local status = dnx.proc.wait(pid, 3000)
        if not status then
            dnx.proc.wait(pid, 20000)
        end
        os.remove(log)
        expect(status, "program waits after kill")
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
    expect(control("irq 4 set 0") == "ok", "clear counter")
    expect(control("irq 3 set 100") == "ok", "set counter")
    trigger(L9, "both")
    for _, path in ipairs({ L1, L2, L3, L8, L9 }) do
        release(path)
        expect(not lfs.attributes(path), "device file left: " .. path)
    end
    expect(control("irq 3") == "100", "counter of line 3: " .. control("irq 3"))
    local n = count(9)
    port_write(GPIOG, 1 << 9, 0)
    expect(count(9) == n, "edge counted after release")
end)

T.summary()
