--[[----------------------------------------------------------------------------
  Test of service programs executed in dnx RTOS (lua program) with board
  boards/test.lua (network for 127.0.0.1): syslogd (syslog() of libc by
  logger, rotation of log file, copy of kernel log), logread, crond and
  crontab (system table, table of user started as the user, output of
  commands in the system log), mqtt_pub and mqtt_sub (mqtt_broker).
------------------------------------------------------------------------------]]

local T = require("testlib")
local dnx = require("dnx")
local test, expect = T.test, T.expect

local LOG = "/tmp/svc/messages"

local function run(cmd)
    local ok, out = T.run(cmd)
    return ok, out or ""
end

local function write_file(path, data)
    local f = assert(io.open(path, "wb"))
    f:write(data)
    f:close()
end

local function read_file(path)
    local f = io.open(path, "rb")
    if not f then
        return nil
    end
    local s = f:read("a")
    f:close()
    return s
end

local function wait_for(fn, timeout)
    local t0 = dnx.sys.uptime()
    local v
    repeat
        v = fn()
        if v then
            return v
        end
        dnx.sys.msleep(50)
    until dnx.sys.uptime() - t0 > timeout
    return v
end

local function spawn(cmd, out)
    -- stdin of program is not the terminal of the test (keys are checked by programs)
    return assert(
        dnx.proc.spawn(cmd, { stdin = "/dev/null", stdout = out or "/dev/null", stderr = out or "/dev/null" })
    )
end

local function stop(pid)
    run("kill " .. pid)
    local status = dnx.proc.wait(pid, 5000)
    if not status then
        dnx.proc.kill(pid)
        dnx.proc.wait(pid, 1000)
    end
    return status
end

-- log contains text (logread)
local function logged(text, timeout)
    return wait_for(function()
        local _, out = run("logread -F " .. LOG)
        return out:find(text, 1, true) and out
    end, timeout or 2000)
end

local syslogd

-- tests --------------------------------------------------------------------------------
test("syslogd: start, socket for all users", function()
    syslogd = spawn("syslogd -O " .. LOG .. " -K")
    expect(logged("syslog.info syslogd: started"), "start message not logged")
    local ok, out = run("ls /run")
    expect(ok and out:find("srw%-rw%-rw%-[^\n]*syslog%.sock"), "socket: " .. out)
end)

test("logger: priority, tag, process ID", function()
    expect(run("logger -t svc -p daemon.err -i error message"), "logger")
    expect(run("logger plain text"), "logger")
    local out = logged("daemon.err svc[")
    expect(out and out:find("daemon%.err svc%[%d+%]: error message"), "tagged: " .. tostring(out))
    expect(out:find("user.notice logger: plain text", 1, true), "plain: " .. out)
    expect(not run("logger -p nothing.err x"), "invalid facility accepted")
end)

test("syslogd -K: kernel log messages", function()
    expect(run("modprobe -i ZERO 5 0 /dev/zero-svc"), "modprobe")
    expect(logged("kern.notice kernel:", 3000), "kernel message not copied")
end)

test("logread -n: the last lines", function()
    local ok, out = run("logread -F " .. LOG .. " -n 1")
    expect(ok and select(2, out:gsub("\n", "")) == 1, "logread -n 1: " .. out)
end)

test("syslogd: rotation of log file", function()
    -- logger sends to the socket of libc: the daemon is started again with small file
    stop(syslogd)
    syslogd = spawn("syslogd -O /tmp/svc/rot -s 1 -b 2")
    T.msleep(300)
    for i = 1, 40 do
        run(string.format("logger -t rot message %03d with some text to fill the file", i))
    end
    T.msleep(300)
    local a, b = read_file("/tmp/svc/rot.0"), read_file("/tmp/svc/rot.1")
    expect(a and b, "rotated files missing")
    expect(not read_file("/tmp/svc/rot.2"), "too many rotated files")
    expect(#read_file("/tmp/svc/rot") < 1024, "current file not rotated")
    local ok, out = run("logread -F /tmp/svc/rot -a -n 3")
    expect(ok and out:find("message 038.-message 039.-message 040"), "logread -a -n 3: " .. out)
    stop(syslogd)
    syslogd = spawn("syslogd -O " .. LOG)
    T.msleep(300)
end)

test("crontab: install, list, invalid table, remove", function()
    write_file("/tmp/svc/tab", "# test\n*/1 * * * * id\n@reboot echo user-reboot\n")
    local ok, out = run("crontab -d /tmp/svc/spool -u user /tmp/svc/tab")
    expect(ok, "install: " .. out)
    ok, out = run("crontab -d /tmp/svc/spool -u user -l")
    expect(ok and out == read_file("/tmp/svc/tab"), "list: " .. out)
    write_file("/tmp/svc/bad", "0 3 * * mon-foo echo x\n")
    expect(not run("crontab -d /tmp/svc/spool -u user /tmp/svc/bad"), "invalid table installed")
    ok, out = run("crontab -d /tmp/svc/spool -u user -l")
    expect(ok and out == read_file("/tmp/svc/tab"), "table changed by invalid table: " .. out)
    expect(not run("crontab -d /tmp/svc/spool -u nobody /tmp/svc/tab"), "table of unknown user")
    expect(run("crontab -d /tmp/svc/spool -u root /tmp/svc/tab"), "install of root")
    expect(run("crontab -d /tmp/svc/spool -u root -r"), "remove")
    expect(not run("crontab -d /tmp/svc/spool -u root -l"), "removed table listed")
end)

test("crond: @reboot and minute jobs of system and user table", function()
    write_file("/tmp/svc/crontab", "* * * * * root echo tick-root\n61 * * * * root bad\n")
    -- clock is set 3 s before the next minute (restored at the end: timestamps of other tests)
    local t0, up0 = os.time(), dnx.sys.uptime()
    local t = os.date("*t")
    expect(run(string.format("date --set=%02d/%02d/%04d,%02d:%02d:57", t.day, t.month, t.year, t.hour, t.min)), "date")
    local crond = spawn("crond -v -c /tmp/svc/crontab -s /tmp/svc/spool")
    expect(logged("crond: (user) pid", 3000) and logged("user-reboot"), "@reboot of user")
    expect(logged("/tmp/svc/crontab:2: invalid time specification"), "error of table")
    expect(logged("tick-root", 6000), "minute job of root")
    local out = logged("uid=1000", 3000)
    expect(
        out and out:find("crond: %(user%) pid %d+: uid=1000%(user%)"),
        "job of user not run as user: " .. tostring(out)
    )
    stop(crond)
    t = os.date("*t", t0 + (dnx.sys.uptime() - up0) // 1000)
    run(string.format("date --set=%02d/%02d/%04d,%02d:%02d:%02d", t.day, t.month, t.year, t.hour, t.min, t.sec))
end)

test("mqtt_pub/mqtt_sub with mqtt_broker", function()
    write_file("/tmp/svc/mqtt.conf", "port = 1885\nanonymous = true\n")
    local broker = spawn("mqtt_broker --config=/tmp/svc/mqtt.conf")
    T.msleep(500)
    local sub = spawn("mqtt_sub -p 1885 -t svc/a -t svc/b -v -C 3 -W 10", "/tmp/svc/sub.txt")
    T.msleep(500)
    expect(run("mqtt_pub -p 1885 -t svc/a -m hello"), "pub")
    write_file("/tmp/svc/payload", "file payload")
    expect(run("mqtt_pub -p 1885 -q 1 -t svc/b -f /tmp/svc/payload"), "pub -f")
    expect(run("mqtt_pub -p 1885 -q 2 -t svc/a -m qos2"), "pub -q 2")
    local status = dnx.proc.wait(sub, 5000)
    expect(status == 0, "mqtt_sub status " .. tostring(status))
    local out = read_file("/tmp/svc/sub.txt") or ""
    expect(out == "svc/a hello\nsvc/b file payload\nsvc/a qos2\n", "received: " .. out)

    expect(run("mqtt_pub -p 1885 -r -t svc/r -m retained"), "pub -r")
    local ok
    ok, out = run("mqtt_sub -p 1885 -t svc/r -C 1 -W 5")
    expect(ok and out == "retained\n", "retained: " .. out)
    expect(not run("mqtt_pub -p 1999 -t x -m y"), "connection to closed port")
    stop(broker)
end)

test("Close", function()
    stop(syslogd)
    run("modprobe -r /dev/zero-svc")
    for _, f in ipairs({
        "messages",
        "rot",
        "rot.0",
        "rot.1",
        "tab",
        "bad",
        "crontab",
        "mqtt.conf",
        "sub.txt",
        "payload",
    }) do
        os.remove("/tmp/svc/" .. f)
    end
end)

T.summary()
