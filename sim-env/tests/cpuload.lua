--[[----------------------------------------------------------------------------
  CPU load test executed in dnx RTOS (lua program). Load can be higher than
  expected (work of the kernel, loaded host), so mainly lower limits are checked.
------------------------------------------------------------------------------]]

local T = require("testlib")
local dnx = require("dnx")
local test, expect = T.test, T.expect

local SPIN = "local t = os.clock() while os.clock() - t < %s do for _ = 1, 10000 do end end"

local function load_after_work(cmd, count)
    for _ = 1, count do
        expect(os.execute(cmd), "command error")
    end
    return dnx.sys.cpuload()
end

local idle

test("Idle system", function()
    T.msleep(3000)
    idle = dnx.sys.cpuload()
    expect(idle.avg1sec < 60, "load " .. idle.avg1sec)
end)

test("Average is known before the end of first minute", function()
    expect(idle.avg1min > 0 and idle.avg5min > 0 and idle.avg15min > 0, "average is 0")
end)

test("Load of one process", function()
    local load = load_after_work(string.format("lua -e '%s'", SPIN:format(3)), 1)
    expect(load.avg1sec > 80 and load.avg1sec <= 100, "load " .. load.avg1sec)
end)

test("Load of processes shorter than 1 second", function()
    local load = load_after_work(string.format("lua -e '%s'", SPIN:format(0.2)), 15)
    expect(load.avg1sec > 80 and load.avg1sec <= 100, "load " .. load.avg1sec)
end)

test("Averages", function()
    local load = dnx.sys.cpuload()
    expect(load.avg1min > idle.avg1min, "1 minute: " .. load.avg1min)
    expect(load.avg1min < 100, "1 minute: " .. load.avg1min)
end)

T.summary()
