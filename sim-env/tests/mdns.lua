--[[----------------------------------------------------------------------------
  mDNS test executed in dnx RTOS (lua program) with board boards/test.lua:
  program mdnsd (HOST.local, DNS-SD service) answers queries of the netdev
  model (192.168.77.50, mDNS client of the board: "net mdns <name> <type>
  [ip]", "net mdnsres"), announcement at start and goodbye at exit. mdnsd -r
  resolves name of other device (the model does not answer: not found). The
  socket of mdnsd is bound to port 5353 of any address and joins 224.0.0.251
  by IP_ADD_MEMBERSHIP: unicast queries are answered too. Queries of other
  types of the host (AAAA) get negative response (NSEC: only A record).
------------------------------------------------------------------------------]]

local T = require("testlib")
local dnx = require("dnx")
local test, expect = T.test, T.expect

local SYS = "192.168.77.2" -- system (projects/example/romfs/app/sim/netmgr.conf)
local HOST = "dnxtest"

-- test control device ------------------------------------------------------------
local ctl

local function control(cmd)
    ctl:seek("set", 0)
    assert(ctl:write(cmd))
    ctl:seek("set", 0)
    local r = assert(ctl:read(128)):match("^[^%z]*")
    if r:find("^error") then
        error("control '" .. cmd .. "': " .. r, 2)
    end
    return r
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

-- answers collected by the model
local function answers()
    local t = {}
    for i = 1, tonumber(control("net mdnsres")) do
        t[#t + 1] = control("net mdnsres " .. i)
    end
    return t
end

local function has(list, text)
    for _, v in ipairs(list) do
        if v == text then
            return true
        end
    end
    return false
end

-- query and wait for expected answer
local function query(name, typ, expected)
    control("net mdns " .. name .. " " .. typ)
    local r = wait_for(function()
        local a = answers()
        return has(a, expected) and a
    end, 3000)
    return r, answers()
end

local pid

-- tests --------------------------------------------------------------------------------
test("Open control device", function()
    T.modprobe("I2C", 0, 22, "/dev/i2c-ow-ctl", "address=0x30")
    ctl = assert(io.open("/dev/i2c-ow-ctl", "r+b"))
    ctl:setvbuf("no")
end)

test("Network is configured", function()
    local ok = wait_for(function()
        local _, out = T.run("ifconfig")
        return out:find("STATIC IP", 1, true) ~= nil
    end, 10000)
    expect(ok, "inet interface is not configured (netmgr)")
end)

test("Invalid service is refused", function()
    local ok = T.run("mdnsd -s 'x,http,80'")
    expect(not ok, "mdnsd started with invalid service")
end)

test("Start: announcement of host and service", function()
    control("net mdns nothing.local A") -- clears results
    pid = assert(dnx.proc.spawn("mdnsd -n " .. HOST .. " -s 'Test Device,_http._tcp,8080,path=/,v=1'", {
        stdout = "/tmp/mdnsd.log",
        stderr = "/tmp/mdnsd.log",
    }))
    local r = wait_for(function()
        local a = answers()
        return has(a, "A " .. HOST .. ".local " .. SYS) and a
    end, 3000)
    expect(r, "no announcement: " .. table.concat(answers(), "; "))
    expect(has(r, "SRV Test Device._http._tcp.local 8080 " .. HOST .. ".local"), "SRV: " .. table.concat(r, "; "))
end)

test("Query A HOST.local", function()
    local r, a = query(HOST .. ".local", "A", "A " .. HOST .. ".local " .. SYS)
    expect(r, "answers: " .. table.concat(a, "; "))
end)

test("Query A: NSEC (only A record) in additional records", function()
    local r, a = query(HOST .. ".local", "A", "NSEC " .. HOST .. ".local A")
    expect(r, "answers: " .. table.concat(a, "; "))
end)

test("Query AAAA: negative response (NSEC) and A", function()
    local r, a = query(HOST .. ".local", "AAAA", "NSEC " .. HOST .. ".local A")
    expect(r, "answers: " .. table.concat(a, "; "))
    expect(has(a, "A " .. HOST .. ".local " .. SYS), "A: " .. table.concat(a, "; "))
end)

test("Query A: name is case insensitive", function()
    local r, a = query(HOST:upper() .. ".LOCAL", "A", "A " .. HOST .. ".local " .. SYS)
    expect(r, "answers: " .. table.concat(a, "; "))
end)

test("Unicast query to port 5353 of system", function()
    control("net mdns " .. HOST .. ".local A " .. SYS)
    local r = wait_for(function()
        local a = answers()
        return has(a, "A " .. HOST .. ".local " .. SYS) and a
    end, 3000)
    expect(r, "answers: " .. table.concat(answers(), "; "))
end)

test("Query of other name is not answered", function()
    control("net mdns other.local AAAA")
    dnx.sys.msleep(500)
    expect(#answers() == 0, "answers: " .. table.concat(answers(), "; "))
    control("net mdns other.local A")
    dnx.sys.msleep(500)
    local a = answers()
    expect(#a == 0, "answers: " .. table.concat(a, "; "))
end)

test("DNS-SD: service types", function()
    local r, a = query("_services._dns-sd._udp.local", "PTR", "PTR _services._dns-sd._udp.local _http._tcp.local")
    expect(r, "answers: " .. table.concat(a, "; "))
end)

test("DNS-SD: instances of service type with SRV and TXT", function()
    local r, a = query("_http._tcp.local", "PTR", "PTR _http._tcp.local Test Device._http._tcp.local")
    expect(r, "answers: " .. table.concat(a, "; "))
    expect(has(a, "TXT Test Device._http._tcp.local path=/,v=1"), "TXT: " .. table.concat(a, "; "))
end)

test("Resolve of not existing name (mdnsd -r)", function()
    local ok, out = T.run("mdnsd -r nobody.local")
    expect(not ok, "mdnsd -r: " .. out)
end)

test("Goodbye at exit (TTL 0)", function()
    control("net mdns nothing.local A")
    T.run("kill " .. pid)
    local status = dnx.proc.wait(pid, 5000)
    expect(status == 0, "exit status " .. tostring(status))
    local r = wait_for(function()
        local a = answers()
        return has(a, "A " .. HOST .. ".local " .. SYS .. " bye") and a
    end, 2000)
    expect(r, "no goodbye: " .. table.concat(answers(), "; "))
end)

test("Close", function()
    ctl:close()
    os.remove("/tmp/mdnsd.log")
end)

T.summary()
