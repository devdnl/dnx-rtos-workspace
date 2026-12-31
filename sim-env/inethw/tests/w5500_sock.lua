--[[----------------------------------------------------------------------------
  Test of TCP/IP stack based on hardware sockets (kernel net/inethw) with W5500
  in the socket mode (models/w5500.lua) executed in dnx RTOS with board
  boards/test.lua: network "inet1" (192.168.78.0/24) with netdev 192.168.78.50.
  Argument "irq": INTn pin of the chip (PB11) is used, otherwise the driver
  reads the chip periodically.
------------------------------------------------------------------------------]]

local T = require("testlib")
local dnx = require("dnx")
local lfs = require("lfs")
local test, expect = T.test, T.expect

local W5500 = "/dev/eth-w5500"
local IRQ = arg and arg[1] == "irq"
local CONFIG = "spi_path=/dev/spi-w5500,reset_port=1,reset_pin=10,backlog=2" .. (IRQ and ",irq_port=1,irq_pin=11" or "")
local NET = "inet1"
local SYS = "192.168.78.2"
local DEV = "192.168.78.50"
local PROG = "/opt/testappset/inethwtest"

local ctl

local function control(cmd)
    ctl:seek("set", 0)
    assert(ctl:write(cmd))
    ctl:seek("set", 0)
    return assert(ctl:read(128)):match("^[^%z]*")
end

-- wait until fn() returns true, returns the last value
local function wait_for(fn, timeout)
    local t0 = dnx.sys.uptime()
    while true do
        local v = fn()
        if v or dnx.sys.uptime() - t0 > timeout then
            return v
        end
        T.msleep(50)
    end
end

local function wait_network(text, present, timeout)
    return wait_for(function()
        local _, out = T.run("ifconfig " .. NET)
        return (out:find(text, 1, true) ~= nil) == present
    end, timeout or 10000)
end

local function read_file(path)
    local f = io.open(path, "rb")
    if not f then
        return ""
    end
    local s = f:read("a")
    f:close()
    return s
end

local function spawn(cmd, out)
    return assert(dnx.proc.spawn(cmd, { stdin = "/dev/null", stdout = out, stderr = out }))
end

local function wait(pid, timeout)
    local status, err = dnx.proc.wait(pid, timeout or 15000)
    if not status then
        dnx.proc.kill(pid)
        dnx.proc.wait(pid, 1000)
        error("program does not finish: " .. tostring(err), 2)
    end
    return status
end

local function burst(port, n)
    control(string.format("net2 burst %s %d %d", SYS, port, n))
    return wait_for(function()
        local ok, failed = control("net2 burstres"):match("(%d+) (%d+)")
        return tonumber(ok) + tonumber(failed) == n and ok .. " " .. failed
    end, 10000) or control("net2 burstres")
end

-- all sockets of chip are closed, except of n
local function sockets_open(n)
    return wait_for(function()
        local _, closed = control("w5500 sockets"):gsub("00", "")
        return 8 - closed == n
    end, 8000)
end

test("Network configured by netmgr (socket mode)", function()
    T.spi_devices()
    T.modprobe("I2C", 0, 22, "/dev/i2c-ow-ctl", "address=0x30")
    ctl = assert(io.open("/dev/i2c-ow-ctl", "r+b"))
    ctl:setvbuf("no")
    if lfs.attributes(W5500) then -- device of the previous test, configuration is changed without the network
        local out
        expect(
            wait_for(function()
                T.run("ifconfig " .. NET .. " rm") -- netmgr can add the network again
                local ok
                ok, out = T.run("modprobe -c " .. W5500 .. " " .. CONFIG)
                return ok
            end, 5000),
            out
        )
    end
    control("w5500 link 1")
    T.modprobe("W5500", 2, 0, W5500, CONFIG)
    expect(wait_network(SYS, true), "inet1 not configured")
    expect(control("w5500 sockets") == "00 00 00 00 00 00 00 00", control("w5500 sockets"))
end)

test("Ping of chip", function()
    control("net2 ping " .. SYS)
    local r = wait_for(function()
        local s = control("net2 pingres")
        return s ~= "pending" and s
    end, 5000)
    expect(r and r:find("^ok"), "ping: " .. tostring(r))
end)

test("Client sockets (inethwtest)", function()
    local ok, out = T.run(PROG .. " client " .. NET .. " " .. DEV)
    local failed = {}
    for l in out:gmatch("[^\n]+") do
        if l:find("FAILURE", 1, true) or l:find("^=>") then
            failed[#failed + 1] = l
        end
    end
    expect(ok, table.concat(failed, "\n") .. out:sub(-100))
end)

test("Sockets of chip are released", function()
    expect(sockets_open(0), control("w5500 sockets"))
end)

local SIZE = 60000

test("TCP: receive 60 KB", function()
    control("net2 src " .. SIZE)
    local t0 = dnx.sys.uptime()
    local ok, out = T.run("nc -n " .. NET .. " -w 10 -o /tmp/hw_src " .. DEV .. " 19")
    expect(ok, out)
    local s = read_file("/tmp/hw_src")
    expect(#s == SIZE, "received " .. #s)
    for i = 1, SIZE, 997 do
        expect(s:byte(i) == (i - 1) % 251, "wrong data at " .. i)
    end
    print(string.format("(%d ms) ", dnx.sys.uptime() - t0))
end)

test("TCP: send 60 KB", function()
    local ok, out = T.run("nc -n " .. NET .. " -w 10 -h -f /tmp/hw_src " .. DEV .. " 9")
    expect(ok, out)
    local sum = 0
    for i = 0, SIZE - 1 do
        sum = sum + i % 251
    end
    local expected = string.format("%d %d 1", SIZE, sum)
    expect(
        wait_for(function()
            return control("net2 sink") == expected
        end, 3000),
        control("net2 sink") .. ", expected " .. expected
    )
end)

test("Server: 2 clients at the same time (backlog)", function()
    local pid = spawn(PROG .. " server " .. NET .. " 7000 2", "/tmp/hw_srv")
    T.msleep(300)
    local r = burst(7000, 2)
    expect(wait(pid) == 0, read_file("/tmp/hw_srv"))
    expect(r == "2 0", "clients: " .. r)
end)

test("Server: clients one by one", function()
    local pid = spawn(PROG .. " server " .. NET .. " 7000 3", "/tmp/hw_srv")
    T.msleep(300)
    for _ = 1, 3 do
        control(string.format("net2 burst %s 7000 1", SYS))
        T.msleep(200)
    end
    expect(wait(pid) == 0, read_file("/tmp/hw_srv"))
end)

test("Closed port refuses connection", function()
    expect(burst(7001, 1) == "0 1", "connection to closed port")
end)

test("Server works after change of link and address", function()
    local pid = spawn(PROG .. " server " .. NET .. " 7000 1", "/tmp/hw_srv")
    T.msleep(300)
    control("w5500 link 0")
    expect(wait_network(SYS, false), "inet1 not disabled")
    control("w5500 link 1")
    expect(wait_network(SYS, true), "inet1 not configured again")
    T.msleep(200)
    local r = burst(7000, 1)
    expect(wait(pid) == 0, read_file("/tmp/hw_srv"))
    expect(r == "1 0", "client: " .. r)
end)

test("Connection broken by link loss is not a correct end of data", function()
    local pid = spawn(PROG .. " linkloss " .. NET .. " " .. DEV, "/tmp/hw_link")
    expect(
        wait_for(function()
            return read_file("/tmp/hw_link"):find("connected", 1, true)
        end, 5000),
        "not connected"
    )
    control("w5500 link 0")
    local status = wait(pid, 10000)
    control("w5500 link 1")
    expect(wait_network(SYS, true), "inet1 not configured again")
    expect(status == 0, read_file("/tmp/hw_link"))
end)

test("Server works after restart of interface (netmgr --conf-reload)", function()
    local pid = spawn(PROG .. " server " .. NET .. " 7000 1", "/tmp/hw_srv")
    T.msleep(300)
    expect(T.run("netmgr --conf-reload"), "netmgr")
    T.msleep(3000) -- period of netmgr is 2 s, the network can be disabled only for a moment
    expect(wait_network(SYS, true), "inet1 not configured again")
    T.msleep(200)
    local r = burst(7000, 1)
    expect(wait(pid) == 0, read_file("/tmp/hw_srv"))
    expect(r == "1 0", "client: " .. r)
end)

test("Unexpected reset of the chip: configuration and server are restored", function()
    local pid = spawn(PROG .. " server " .. NET .. " 7000 1", "/tmp/hw_srv")
    T.msleep(300)
    control("w5500 reset")
    T.msleep(3000) -- period of link check is 250 ms, of netmgr 2 s
    expect(wait_network(SYS, true), "inet1 not configured again")
    local r = burst(7000, 1)
    expect(wait(pid) == 0, read_file("/tmp/hw_srv"))
    expect(r == "1 0", "client: " .. r)
end)

local function ping_from_model()
    control("net2 ping " .. SYS)
    return wait_for(function()
        local s = control("net2 pingres")
        return s ~= "pending" and s
    end, 5000)
end

test("Program ping, echo requests are answered at the same time", function()
    local pid = spawn("ping " .. DEV .. " " .. NET, "/tmp/hw_ping")
    local first = wait_for(function()
        return read_file("/tmp/hw_ping"):find("icmp_seq=1 ttl=0", 1, true)
    end, 5000)
    local answers = {}
    for i = 1, 5 do -- the chip does not answer when ICMP socket is opened
        answers[i] = tostring(ping_from_model())
        T.msleep(130)
    end
    wait_for(function()
        return read_file("/tmp/hw_ping"):find("icmp_seq=2 ttl=0", 1, true)
    end, 5000)
    dnx.proc.kill(pid)
    dnx.proc.wait(pid, 3000)
    local out = read_file("/tmp/hw_ping")
    expect(first and out:find("icmp_seq=2 ttl=0", 1, true) and not out:find("timeout"), out)
    for _, a in ipairs(answers) do
        expect(a:find("^ok"), "ping from model: " .. table.concat(answers, ", "))
    end
    expect(sockets_open(0), "sockets: " .. control("w5500 sockets"))
    expect(tostring(ping_from_model()):find("^ok"), "ping of chip after the program")
end)

test("Program ping: no such host", function()
    local pid = spawn("ping 192.168.78.99 " .. NET, "/tmp/hw_ping")
    local ok = wait_for(function()
        return read_file("/tmp/hw_ping"):find("timeout for icmp_seq=2", 1, true)
    end, 10000)
    dnx.proc.kill(pid)
    dnx.proc.wait(pid, 3000)
    expect(ok, read_file("/tmp/hw_ping"))
end)

local HOST = "hwtest"
local HOST_A = "A " .. HOST .. ".local " .. SYS
local mdnsd

local function mdns_answer(text, timeout)
    return wait_for(function()
        for i = 1, tonumber(control("net2 mdnsres")) do
            if control("net2 mdnsres " .. i) == text then
                return true
            end
        end
    end, timeout or 3000)
end

test("mdnsd: join of group and announcement", function()
    control("net2 mdns nothing.local A") -- results are cleared
    mdnsd = spawn("mdnsd -i " .. NET .. " -n " .. HOST .. " -s 'Test,_http._tcp,80'", "/tmp/hw_mdns")
    expect(mdns_answer(HOST_A), "no announcement " .. read_file("/tmp/hw_mdns"))
    expect(control("w5500 igmp") == "join 224.0.0.251 " .. SYS, control("w5500 igmp"))
end)

test("mdnsd: multicast query and response", function()
    for _ = 1, 3 do
        control("net2 mdns " .. HOST .. ".local A")
        expect(mdns_answer(HOST_A), "no response")
        expect(control("net2 mdnsdst") == "224.0.0.251", control("net2 mdnsdst"))
    end
end)

test("mdnsd: unicast query and unicast response", function()
    for _ = 1, 3 do -- multicast is received after every unicast response
        control("net2 mdnslegacy " .. HOST .. ".local A")
        expect(mdns_answer(HOST_A), "no response to multicast query")
        expect(control("net2 mdnsdst") == DEV, control("net2 mdnsdst"))
        control("net2 mdns " .. HOST .. ".local A")
        expect(mdns_answer(HOST_A), "no response after unicast")
    end
    control("net2 mdns " .. HOST .. ".local A " .. SYS)
    expect(mdns_answer(HOST_A), "no response to unicast query")
end)

test("mdnsd -r: name of other device", function()
    local ok, out = T.run("mdnsd -i " .. NET .. " -r net2dev.local")
    expect(ok and out:find(DEV, 1, true), out)
    ok = T.run("mdnsd -i " .. NET .. " -r nobody.local")
    expect(not ok, "unknown name")
end)

test("mdnsd: group is joined again after restart of interface", function()
    control("w5500 link 0")
    expect(wait_network(SYS, false), "inet1 not disabled")
    control("w5500 link 1")
    expect(wait_network(SYS, true), "inet1 not configured again")
    T.msleep(200)
    expect(control("w5500 igmp") == "join 224.0.0.251 " .. SYS, control("w5500 igmp"))
    control("net2 mdns " .. HOST .. ".local A")
    expect(mdns_answer(HOST_A), "no response")
end)

test("mdnsd: goodbye and leave of group", function()
    control("net2 mdns nothing.local A")
    T.run("kill " .. mdnsd)
    expect(dnx.proc.wait(mdnsd, 5000) == 0, read_file("/tmp/hw_mdns"))
    expect(mdns_answer(HOST_A .. " bye"), "no goodbye")
    expect(sockets_open(0), "sockets: " .. control("w5500 sockets"))
    expect(control("w5500 igmp") == "leave 224.0.0.251 " .. SYS, control("w5500 igmp"))
end)

test("Not configured network", function()
    T.run("ifconfig " .. NET .. " down")
    local ok, out = T.run("nc -n " .. NET .. " -w 1 " .. DEV .. " 7")
    expect(not ok, out)
end)

test("DHCP and DNS clients of stack", function()
    control("net2 dhcp 1")
    -- network can be configured by netmgr in the meantime
    local ok = wait_for(function()
        T.run("ifconfig " .. NET .. " down")
        T.run("ifconfig " .. NET .. " up=dhcp")
        local _, out = T.run("ifconfig " .. NET)
        return out:find("192.168.78.100", 1, true)
    end, 15000)
    expect(ok, "DHCP: " .. control("net2 dhcplog"))
    expect(sockets_open(0), "socket of DHCP client is not released: " .. control("w5500 sockets"))
    local echo, out = T.run("nc -n " .. NET .. " -w 5 -h -s by-name echo.test.lan 7")
    expect(echo and out == "by-name", "DNS: " .. out)
    local unknown = T.run("nc -n " .. NET .. " -w 5 unknown.test.lan 7")
    expect(not unknown, "unknown name")
end)

test("DHCP lease is renewed", function()
    control("net2 dhcp 1") -- log is cleared, lease 10 s, renew after 5 s
    local ok = wait_for(function()
        return control("net2 dhcplog"):find("3:192.168.78.100", 1, true)
    end, 8000)
    expect(ok, "messages: " .. control("net2 dhcplog"))
    T.msleep(300)
    local _, out = T.run("ifconfig " .. NET)
    expect(out:find("192.168.78.100", 1, true), out)
end)

test("Interrupts of INTn pin", function()
    local n = tonumber(control("irq 11"))
    expect(IRQ and n > 100 or not IRQ and n == 0, "interrupts: " .. n)
end)

test("Close", function()
    control("net2 dhcp 0")
    T.run("ifconfig " .. NET .. " down")
    control("w5500 link 0")
    ctl:close()
    os.remove("/tmp/hw_src")
    os.remove("/tmp/hw_srv")
    os.remove("/tmp/hw_ping")
    os.remove("/tmp/hw_mdns")
end)

T.summary()
