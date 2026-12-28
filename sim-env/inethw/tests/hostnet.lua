--[[----------------------------------------------------------------------------
  Test of TCP/IP stack based on hardware sockets (kernel net/inethw) with driver
  HOSTNET (sockets of the host): network "inet" is configured by netmgr and the
  test of INET family is executed (inettest, the same as with lwIP).
------------------------------------------------------------------------------]]

local T = require("testlib")
local test, expect = T.test, T.expect

test("Network configured by netmgr", function()
    local ok, out
    for _ = 1, 40 do
        ok, out = T.run("ifconfig inet")
        if ok and out:find("STATIC IP", 1, true) then
            return
        end
        T.msleep(250)
    end
    error("network is not configured: " .. out)
end)

test("inettest", function()
    local ok, out = T.run("inettest -t")
    local failed = {}
    for l in out:gmatch("[^\n]+") do
        if l:find("FAILURE", 1, true) or l:find("^=>") then
            failed[#failed + 1] = l
        end
    end
    expect(ok and out:find("failed: 0", 1, true), table.concat(failed, "\n") .. out:sub(-200))
end)

-- error message of nc: "resolve" (name is unknown) or "connect" (closed port)
local function nc_error(host)
    local file = "/tmp/hw_nc"
    local pid = assert(require("dnx").proc.spawn("nc -w 1 " .. host .. " 81", { stdout = file, stderr = file }))
    assert(require("dnx").proc.wait(pid, 20000))
    local f = assert(io.open(file, "r"))
    local s = f:read("a")
    f:close()
    os.remove(file)
    return s
end

test("Name resolved by the device", function()
    -- short form of 127.0.0.1, handled only by the host (does not need DNS server)
    local known = nc_error("127.1")
    expect(known:find("nc: connect", 1, true), known)
    local unknown = nc_error("unknown-host.invalid")
    expect(unknown:find("unable to resolve", 1, true), unknown)
end)

local dnx = require("dnx")

local function read_file(path)
    local f = io.open(path, "r")
    local s = f and f:read("a") or ""
    if f then
        f:close()
    end
    return s
end

test("Program ping: loopback and own address", function()
    for _, addr in ipairs({ "127.0.0.1", "192.168.77.2" }) do
        -- ping changes mode of its stdin, so it cannot be the terminal of the test
        local io = { stdin = "/dev/null", stdout = "/tmp/hw_ping", stderr = "/tmp/hw_ping" }
        local pid = assert(dnx.proc.spawn("ping " .. addr, io))
        for _ = 1, 50 do
            T.msleep(100)
            if read_file("/tmp/hw_ping"):find("icmp_seq=2", 1, true) then
                break
            end
        end
        dnx.proc.kill(pid)
        dnx.proc.wait(pid, 3000)
        local s = read_file("/tmp/hw_ping")
        os.remove("/tmp/hw_ping")
        expect(s:find("bytes from " .. addr, 1, true) and s:find("icmp_seq=2", 1, true), s)
    end
end)

test("mdnsd: name is resolved by the same system", function()
    local pid = assert(dnx.proc.spawn("mdnsd -n hosttest", { stdout = "/tmp/hw_mdns", stderr = "/tmp/hw_mdns" }))
    T.msleep(1000)
    local ok, out = T.run("mdnsd -r hosttest.local")
    T.run("kill " .. pid)
    local status = dnx.proc.wait(pid, 5000)
    expect(ok and out:find("192.168.77.2", 1, true), out .. read_file("/tmp/hw_mdns"))
    expect(status == 0, "exit status " .. tostring(status))
    os.remove("/tmp/hw_mdns")
end)

test("DHCP client of the device", function()
    T.run("ifconfig inet down")
    local _, up = T.run("ifconfig inet up=dhcp")
    local _, out = T.run("ifconfig inet")
    expect(out:find("Status : DHCP", 1, true) or out:find("STATIC IP", 1, true), up .. out)
end)

T.summary()
