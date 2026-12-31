--[[----------------------------------------------------------------------------
  PWM driver test executed in dnx RTOS (lua program) with board
  boards/test.lua: settings of channels seen by the board are read by the
  control device (I2C:0 0x30). Value is set by the device file, timer by the
  configuration string and by ioctl (program pwmtest of sim-env/testappset).
------------------------------------------------------------------------------]]

local T = require("testlib")
local lfs = require("lfs")
local test, expect = T.test, T.expect

local T0C0, T0C1, T2C3 = "/dev/pwm0-0", "/dev/pwm0-1", "/dev/pwm2-3"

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

-- check settings of channel seen by the board: "<on|off> <frequency> <duty>"
local function board(timer, channel, expected)
    local r = control(string.format("pwm %d %d", timer, channel))
    if r ~= expected then
        error(string.format("PWM:%d channel %d: '%s', expected '%s'", timer, channel, r, expected), 2)
    end
end

local function configure(path, cfg)
    return T.run(string.format("modprobe -c %s %s", path, cfg))
end

-- release device, device file is not removed by modprobe
local function release(path)
    assert(T.run("modprobe -R " .. path))
    assert(os.remove(path))
end

local function write(path, data)
    local f = open(path)
    assert(f:write(data))
    f:close()
end

local function set(path, value)
    write(path, string.pack("<I2", value))
end

local function get(path)
    local f = open(path, "rb")
    local data = f:read(2)
    f:close()
    return (string.unpack("<I2", assert(data)))
end

-- tests ------------------------------------------------------------------------------
test("Create devices (modprobe -c), channels are enabled with value 0", function()
    T.modprobe("I2C", 0, 22, "/dev/i2c-ow-ctl", "address=0x30")
    ctl = open("/dev/i2c-ow-ctl")
    board(0, 0, "off 0.000 0.0000")
    T.modprobe("PWM", 0, 0, T0C0, "prescaler=72,reload=999")
    T.modprobe("PWM", 0, 1, T0C1)
    T.modprobe("PWM", 2, 3, T2C3)
    board(0, 0, "on 1000.000 0.0000")
    board(0, 1, "on 1000.000 0.0000")
    board(2, 3, "on 1098.633 0.0000") -- reset values: prescaler 1, reload 65535
    board(0, 2, "off 0.000 0.0000")
    expect(get(T0C0) == 0, "value " .. get(T0C0))
end)

test("Not existing timer and channel, invalid configuration", function()
    expect(not T.run("modprobe -i PWM 14 0 /dev/pwm14-0"), "timer 14 created")
    expect(not T.run("modprobe -i PWM 0 4 /dev/pwm0-4"), "channel 4 created")
    expect(not T.run("modprobe -i PWM 3 0 /dev/pwm3-0 -c prescaler=65537"), "prescaler 65537 accepted")
    board(3, 0, "off 0.000 0.0000")
end)

test("Value: write and read of file", function()
    set(T0C0, 250)
    expect(get(T0C0) == 250, "value " .. get(T0C0))
    board(0, 0, "on 1000.000 0.2500")
    board(0, 1, "on 1000.000 0.0000")
    write(T0C0, "\x64") -- one byte
    expect(get(T0C0) == 100, "one byte: " .. get(T0C0))
    board(0, 0, "on 1000.000 0.1000")
end)

test("Limits of duty: value reload, reload + 1 and greater", function()
    set(T0C0, 999)
    board(0, 0, "on 1000.000 0.9990")
    set(T0C0, 1000)
    board(0, 0, "on 1000.000 1.0000")
    set(T0C0, 65535)
    expect(get(T0C0) == 65535, "value " .. get(T0C0))
    board(0, 0, "on 1000.000 1.0000")
end)

test("Configuration is common for channels of timer, not given key is not changed", function()
    set(T0C0, 500)
    set(T0C1, 100)
    assert(configure(T0C1, "prescaler=36,reload=1999"))
    board(0, 0, "on 1000.000 0.2500")
    board(0, 1, "on 1000.000 0.0500")
    assert(configure(T0C0, "prescaler=144"))
    board(0, 0, "on 250.000 0.2500")
    board(0, 1, "on 250.000 0.0500")
    board(2, 3, "on 1098.633 0.0000")
end)

test("Limits of configuration, refused configuration does not change timer", function()
    for _, cfg in ipairs({ "prescaler=65537", "reload=65536", "reload=-1", "prescaler=72,reload=65536" }) do
        expect(not configure(T0C0, cfg), cfg .. " accepted")
        board(0, 0, "on 250.000 0.2500")
    end
    assert(configure(T0C0, "prescaler=65536,reload=65535"))
    board(0, 0, "on 0.017 0.0076")
    assert(configure(T0C0, "reload=0")) -- timer does not count
    board(0, 0, "on 0.000 1.0000")
    assert(configure(T0C0, "prescaler=72,reload=999"))
    board(0, 0, "on 1000.000 0.5000")
end)

test("Board model gets all changes in order, not changed settings are not reported", function()
    control("pwm log clear")
    for _, v in ipairs({ 1, 2, 2, 3 }) do
        set(T0C1, v)
    end
    set(T0C0, 10) -- other channel
    assert(configure(T0C0, "reload=499")) -- all channels of timer
    assert(configure(T0C0, "reload=499"))
    local r = control("pwm log")
    expect(r == "1/1000 2/1000 3/1000 3/500", "changes: " .. r)

    control("pwm log clear")
    local f = open(T0C1)
    for v = 1, 200 do
        assert(f:write(string.pack("<I2", 1000 + v)))
    end
    f:close()
    r = control("pwm log count")
    expect(r == "200", "number of changes: " .. r)
end)

if lfs.attributes("/opt/testappset/pwmtest") then
    test("ioctl requests (program pwmtest)", function()
        local ok, out = T.run("pwmtest " .. T2C3)
        expect(ok, out)
        board(2, 3, "on 50.000 0.0750")
        expect(get(T2C3) == 75, "value " .. get(T2C3))
    end)
else
    T.skipped = T.skipped + 1
    print("ioctl requests: skipped (simulator built without sim-env/testappset)")
end

test("Release: channel is disabled, configuration of timer is kept", function()
    control("pwm log clear")
    release(T0C1)
    board(0, 1, "off 0.000 0.0000")
    board(0, 0, "on 2000.000 0.0200")
    expect(control("pwm log") == "off", "changes: " .. control("pwm log"))
    T.modprobe("PWM", 0, 1, T0C1)
    board(0, 1, "on 2000.000 0.0000")

    -- initial state (test can be repeated)
    assert(configure(T2C3, "prescaler=1,reload=65535"))
    for _, path in ipairs({ T0C0, T0C1, T2C3 }) do
        release(path)
    end
    board(0, 0, "off 0.000 0.0000")
end)

T.summary()
