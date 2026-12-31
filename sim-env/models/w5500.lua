--[[----------------------------------------------------------------------------
  W5500 Ethernet controller model (WIZnet), SPI mode 0 or 3, variable data
  length mode. The chip is connected to the Ethernet of the simulator
  (eth.attach()) as other device models.

  MACRAW mode of socket 0: frames sent by SEND command go to the network,
  frames received from the network are stored in the RX memory of socket 0
  (2-byte length header, MAC filter MFEN: own MAC address, broadcast, multicast
  if MMB = 0).

  Hardware TCP/IP stack: TCP and UDP modes of all sockets, ARP and ping reply
  when the address (SIPR) is set. The stack of models/netdev.lua is used, data are
  stored in RX and TX memory of sockets as in the chip (TCP window is free RX
  memory, datagrams have 8-byte header and are lost when RX memory is full).
  Multicast of UDP mode (MULTI: IGMPv2 report and leave, group is Sn_DIPR), SEND_MAC
  of multicast datagrams. IPRAW mode (6-byte header, ping reply of the chip is
  disabled when ICMP socket is opened).

  Usage:
    local w5500 = require("models.w5500")
    local chip = w5500.new{reset = "PB10"}:attach("SPI:0", "PB9")
    chip:set_link(false)                       -- cable disconnected

  Options of new():
    reset       GPIO pin connected to RSTn (low: chip in reset), optional
    int         GPIO pin driven by INTn, optional
    link        link state at start (default true, 100 Mbps full duplex)
    segment     Ethernet segment (default "lan", see eth.attach())

  Registers: common (MR with software reset, GAR, SUBR, SHAR, SIPR, SIR,
  PHYCFGR with link state, speed and duplex of configured mode, VERSIONR = 0x04),
  socket registers of 8 sockets, buffer sizes Sn_RXBUF_SIZE/Sn_TXBUF_SIZE,
  commands OPEN, LISTEN, CONNECT, DISCON, CLOSE, SEND, RECV, interrupts of Sn_IR
  (CON, DISCON, RECV, TIMEOUT, SEND_OK), Sn_TX_FSR, Sn_RX_RSR, pointers (RX/TX
  memory address wraps in the socket buffer). INTn is low while an interrupt of
  a socket enabled by Sn_IMR and SIMR is pending.

  Not modeled: common interrupts (IR, IMR), INTLEVEL, keep alive, SEND_MAC of unicast, SEND_KEEP,
  retransmission registers (timeouts are timeouts of netdev), PPPoE, WOL.

  Methods:
    chip:attach(bus, cs)        connect to SPI bus and Ethernet
    chip:set_link(on)           link state
    chip:stats()                frames sent, received, dropped (RX memory
                                full or MAC filter)
    chip:sockets()              states (Sn_SR) of all sockets, text
    chip:last_igmp()            the last IGMP message "<join|leave> <group> <own IP>"
------------------------------------------------------------------------------]]

local netdev = require("models.netdev")

local M = {}

local CHIP = {}
CHIP.__index = CHIP

-- commands (Sn_CR)
local OPEN, LISTEN, CONNECT, DISCON, CLOSE, SEND, RECV = 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40
local SEND_MAC = 0x21
-- interrupts (Sn_IR)
local IR_CON, IR_DISCON, IR_RECV, IR_TIMEOUT, IR_SENDOK = 0x01, 0x02, 0x04, 0x08, 0x10
-- status (Sn_SR)
local ST_CLOSED, ST_INIT, ST_LISTEN, ST_SYNSENT, ST_ESTABLISHED = 0x00, 0x13, 0x14, 0x15, 0x17
local ST_FIN_WAIT, ST_CLOSE_WAIT, ST_LAST_ACK, ST_UDP, ST_MACRAW = 0x18, 0x1C, 0x1D, 0x22, 0x42
local ST_IPRAW = 0x32
-- modes (Sn_MR)
local MODE_TCP, MODE_UDP, MODE_IPRAW, MODE_MACRAW = 0x01, 0x02, 0x03, 0x04
local MULTI, UCASTB = 0x80, 0x10

local PROTO_ICMP, PROTO_IGMP = 1, 2
local IGMP_REPORT, IGMP_LEAVE = 0x16, 0x17
local ALL_ROUTERS = 0xE0000002 -- 224.0.0.2

local CONNECT_TIMEOUT = 3000 -- ms
local SERVICE_PERIOD = 2 -- ms

-- registers ---------------------------------------------------------------------
local function get16(r, a)
    return (r[a] << 8) | r[a + 1]
end

local function set16(r, a, v)
    r[a] = (v >> 8) & 0xFF
    r[a + 1] = v & 0xFF
end

local function get32(r, a)
    return get16(r, a) << 16 | get16(r, a + 2)
end

local function set32(r, a, v)
    set16(r, a, v >> 16)
    set16(r, a + 2, v)
end

function M.new(opts)
    opts = opts or {}
    local c = setmetatable({}, CHIP)
    c.mode = { [0] = true, [3] = true }
    c.link = opts.link ~= false
    c.segment = opts.segment
    c.tx_frames, c.rx_frames, c.dropped = 0, 0, 0
    c.igmp = ""
    c.int_pin = opts.int
    c:reset()
    if opts.reset then
        c.reset_pin = opts.reset
        gpio.on_change(opts.reset, function(level)
            c.in_reset = not level
            if not level then
                c:reset()
            end
        end)
    end
    return c
end

function CHIP:reset()
    if self.sock then
        for s = 0, 7 do
            self:close(s)
        end
    end
    self.common = {}
    for i = 0, 0x39 do
        self.common[i] = 0
    end
    self.common[0x2E] = 0xB8 -- PHYCFGR: RST = 1, OPMD = 0, OPMDC = 111
    self.common[0x39] = 0x04
    self.sock = {}
    self.state = {} -- internal state of sockets
    for s = 0, 7 do
        local r = {}
        for i = 0, 0x2F do
            r[i] = 0
        end
        r[0x1E], r[0x1F] = 2, 2 -- 2 KiB RX/TX buffers
        r[0x20], r[0x21] = 0x08, 0x00 -- TX_FSR = 2048
        r[0x2C] = 0xFF -- IMR
        self.sock[s] = r
        self.state[s] = { tx = {}, rx = {}, rd = 0 }
    end
    self.servers = {} -- TCP port -> server of netdev
    self.dev = nil
    self:update_int()
end

function CHIP:set_link(on)
    self.link = on
end

function CHIP:stats()
    return self.tx_frames, self.rx_frames, self.dropped
end

function CHIP:sockets()
    local t = {}
    for s = 0, 7 do
        t[#t + 1] = string.format("%02X", self.sock[s][0x03])
    end
    return table.concat(t, " ")
end

function CHIP:buf_size(s, dir)
    return self.sock[s][dir == "rx" and 0x1E or 0x1F] * 1024
end

-- TX_FSR and RX_RSR
function CHIP:update_sizes(s)
    local r, st = self.sock[s], self.state[s]
    local txsize, rxsize = self:buf_size(s, "tx"), self:buf_size(s, "rx")
    local used = (get16(r, 0x24) - get16(r, 0x22)) & 0xFFFF
    if st.conn then
        used = used + st.conn:pending() -- data are kept until they are acknowledged
    end
    set16(r, 0x20, math.max(0, txsize - used))
    set16(r, 0x26, rxsize == 0 and 0 or (get16(r, 0x2A) - st.rd) & 0xFFFF)
end

function CHIP:phycfgr()
    local v = self.common[0x2E] & 0xF8
    local opmdc = (v >> 3) & 7
    local spd, dpx = 1, 1
    if v & 0x40 ~= 0 and opmdc < 4 then -- forced mode
        spd, dpx = (opmdc >> 1) & 1, opmdc & 1
    elseif v & 0x40 ~= 0 and opmdc == 4 then
        spd, dpx = 1, 0
    end
    if not self.link then
        return v
    end
    return v | (dpx << 2) | (spd << 1) | 1
end

function CHIP:interrupt(s, bits)
    self.sock[s][0x02] = self.sock[s][0x02] | bits
    self:update_int()
end

-- INTn pin (active low)
function CHIP:update_int()
    if self.int_pin then
        local level = self:sir() & self.common[0x18] == 0
        if level ~= self.int_level then
            self.int_level = level
            gpio.set(self.int_pin, level)
        end
    end
end

-- socket interrupt register (SIR)
function CHIP:sir()
    local v = 0
    for s = 0, 7 do
        if self.sock[s][0x02] & self.sock[s][0x2C] ~= 0 then
            v = v | 1 << s
        end
    end
    return v
end

-- memory ------------------------------------------------------------------------
function CHIP:rx_free(s)
    self:update_sizes(s)
    return self:buf_size(s, "rx") - get16(self.sock[s], 0x26)
end

function CHIP:rx_store(s, data)
    if #data > self:rx_free(s) then
        self.dropped = self.dropped + 1
        return false
    end
    local r, rx, size = self.sock[s], self.state[s].rx, self:buf_size(s, "rx")
    local wr = get16(r, 0x2A)
    for i = 1, #data do
        rx[(wr + i - 1) % size] = data:byte(i)
    end
    set16(r, 0x2A, (wr + #data) & 0xFFFF)
    self:interrupt(s, IR_RECV)
    self:update_sizes(s)
    return true
end

-- data written since the last SEND
function CHIP:tx_take(s)
    local r, tx, size = self.sock[s], self.state[s].tx, self:buf_size(s, "tx")
    local rd, wr = get16(r, 0x22), get16(r, 0x24)
    local t = {}
    for i = 0, ((wr - rd) & 0xFFFF) - 1 do
        t[#t + 1] = string.char(tx[(rd + i) % size] or 0)
    end
    set16(r, 0x22, wr)
    return table.concat(t)
end

-- hardware TCP/IP stack -------------------------------------------------------------
function CHIP:mac()
    return string.char(table.unpack(self.common, 0x09, 0x0E))
end

-- device of the network with the current configuration of registers
function CHIP:stack()
    local ip = get32(self.common, 0x0F)
    local dev = self.dev
    if not dev then
        dev = netdev.new({ ip = ip })
        dev.eth_send = function(_, dst, etype, payload)
            local frame = dst .. self:mac() .. string.pack(">I2", etype) .. payload
            if self.link and not self.in_reset then
                eth.send(frame .. string.rep("\0", 60 - #frame), self)
                self.tx_frames = self.tx_frames + 1
            end
        end
        dev.raw_input = function(_, proto, src, _, data)
            return self:ipraw_receive(proto, src, data)
        end
        self.dev = dev
    end
    local gateway = get32(self.common, 0x01)
    dev.ip = ip
    dev.mac = self:mac()
    dev.mask = get32(self.common, 0x05)
    dev.tcp_window = self:buf_size(0, "rx")
    dev.gateway = gateway ~= 0 and gateway or nil
    dev.bcast = (ip & dev.mask) | (~dev.mask & 0xFFFFFFFF)
    return dev
end

-- connection of socket: events of netdev are changed to state of socket
function CHIP:bind_conn(s, conn)
    local r, st = self.sock[s], self.state[s]
    st.conn = conn
    r[0x03] = ST_ESTABLISHED
    set32(r, 0x0C, conn.rip)
    set16(r, 0x10, conn.remote_port)
    conn:set_window(function()
        return self:rx_free(s)
    end)
    conn:on_data(function(data)
        self:rx_store(s, data)
    end)
    conn:on_end(function()
        r[0x03] = ST_CLOSE_WAIT
        self:interrupt(s, IR_DISCON)
    end)
    conn:on_close(function(reason)
        st.conn = nil
        st.sending = nil
        r[0x03] = ST_CLOSED
        self:interrupt(s, reason == "timeout" and IR_TIMEOUT or IR_DISCON)
    end)
    self:interrupt(s, IR_CON)
end

-- server of port exists when any socket listens on it (otherwise connection is refused)
function CHIP:update_server(port)
    local listening = false
    for s = 0, 7 do
        if self.sock[s][0x03] == ST_LISTEN and get16(self.sock[s], 0x04) == port then
            listening = true
        end
    end
    local srv = self.servers[port]
    if listening and not srv then
        self.servers[port] = self:stack():tcp_listen(port, function(conn)
            for s = 0, 7 do
                if self.sock[s][0x03] == ST_LISTEN and get16(self.sock[s], 0x04) == port then
                    self:bind_conn(s, conn)
                    self:update_server(port)
                    return
                end
            end
            conn:abort()
        end)
    elseif not listening and srv then
        srv:close()
        self.servers[port] = nil
    end
end

function CHIP:connect(s)
    local r = self.sock[s]
    local ip, port = get32(r, 0x0C), get16(r, 0x10)
    r[0x03] = ST_SYNSENT
    self.state[s].conn = self:stack():tcp_connect(ip, port, function(conn, err)
        if conn then
            self:bind_conn(s, conn)
        else
            self.state[s].conn = nil
            r[0x03] = ST_CLOSED
            self:interrupt(s, err == "refused" and IR_DISCON or IR_TIMEOUT)
        end
    end, CONNECT_TIMEOUT, get16(r, 0x04))
end

-- SEND_OK when data are sent (TCP: window of remote side, UDP: ARP response)
function CHIP:service(s)
    local st = self.state[s]
    if not st.sending then
        return
    end
    local done = false
    if st.conn then
        done = st.conn:unsent() == 0
    elseif st.hop then
        done = self.dev.arp[st.hop] ~= nil
        if not done and not self.dev.arp_wait[st.hop] then
            st.sending = nil
            self:interrupt(s, IR_TIMEOUT)
            return
        end
    end
    if done then
        st.sending = nil
        self:interrupt(s, IR_SENDOK)
    else
        host.timer(SERVICE_PERIOD, function()
            if self.state[s] == st then
                self:service(s)
            end
        end)
    end
end

-- packet for sockets of IPRAW mode, returns true if the hardware stack does not handle it
-- (e.g. ping reply does not work when ICMP socket is opened)
function CHIP:ipraw_receive(proto, src, data)
    local found = false
    for s = 0, 7 do
        if self.sock[s][0x03] == ST_IPRAW and self.sock[s][0x14] == proto then
            self:rx_store(s, string.pack(">I4I2", src, #data) .. data)
            found = true
        end
    end
    return found
end

-- IGMPv2 message of multicast socket
function CHIP:igmp_send(type, group)
    local m = string.pack(">BBI2I4", type, 0, 0, group)
    m = m:sub(1, 2) .. string.pack(">I2", netdev.checksum(m)) .. m:sub(5)
    self:stack():ip_send(type == IGMP_LEAVE and ALL_ROUTERS or group, PROTO_IGMP, m)
    local text = (type == IGMP_LEAVE and "leave " or "join ") .. netdev.ip_str(group)
    self.igmp = text .. " " .. netdev.ip_str(self.dev.ip)
end

function CHIP:last_igmp()
    return self.igmp
end

function CHIP:send_datagram(s, data, mac_set)
    local r, st = self.sock[s], self.state[s]
    local dev = self:stack()
    local ip, port = get32(r, 0x0C), get16(r, 0x10)
    if dev:is_multicast(ip) then
        -- the real chip can send ARP request for the group or use MAC address of the previous
        -- datagram, so the driver has to set Sn_DHAR and use SEND_MAC
        local mac = string.char(table.unpack(r, 0x06, 0x0B))
        if not mac_set or mac ~= string.pack(">I2I4", 0x0100, 0x5E000000 | (ip & 0x7FFFFF)) then
            print("W5500: multicast datagram without SEND_MAC or with wrong Sn_DHAR")
            self:interrupt(s, IR_TIMEOUT)
            return
        end
    elseif mac_set then
        print("W5500: SEND_MAC of unicast is not modeled")
    end
    local sent
    if r[0x03] == ST_IPRAW then
        sent = dev:ip_send(ip, r[0x14], data)
    else
        sent = st.udp:send(ip, port, data)
    end
    if not sent then
        self:interrupt(s, IR_TIMEOUT)
    elseif dev:is_broadcast(ip) or dev:is_multicast(ip) then
        self:interrupt(s, IR_SENDOK)
    else
        st.sending = true
        st.hop = (ip & dev.mask) == (dev.ip & dev.mask) and ip or dev.gateway
        self:service(s)
    end
end

-- commands --------------------------------------------------------------------------
function CHIP:open(s)
    local r = self.sock[s]
    local mode = r[0x00] & 0x0F
    self:close(s)
    for _, a in ipairs({ 0x22, 0x24, 0x28, 0x2A }) do
        set16(r, a, 0)
    end
    if mode == MODE_MACRAW and s == 0 then
        r[0x03] = ST_MACRAW
    elseif mode == MODE_TCP then
        r[0x03] = ST_INIT
    elseif mode == MODE_UDP then
        local port = get16(r, 0x04)
        if not self:stack().udp_socks[port] then
            local sock = self:stack():udp(port)
            self.state[s].udp = sock
            local multi = r[0x00] & MULTI ~= 0
            if multi then
                self.state[s].multi = true
                self:igmp_send(IGMP_REPORT, get32(r, 0x0C))
            end
            sock:on_receive(function(data, ip, sport, dst)
                -- group is selected by the current value of Sn_DIPR (the worst case)
                dst = netdev.ip_parse(dst)
                if self.dev:is_multicast(dst) then
                    if not multi or dst ~= get32(r, 0x0C) then
                        return
                    end
                elseif multi and r[0x00] & UCASTB ~= 0 and dst == self.dev.ip then
                    return
                end
                local hdr = string.pack(">I4I2I2", netdev.ip_parse(ip), sport, #data)
                self:rx_store(s, hdr .. data)
            end)
            r[0x03] = ST_UDP
        end
    elseif mode == MODE_IPRAW and r[0x14] ~= 6 and r[0x14] ~= 17 then
        self:stack()
        r[0x03] = ST_IPRAW
    end
end

-- CLOSE command: remote side is not informed
function CHIP:close(s)
    local r, st = self.sock[s], self.state[s]
    local was = r[0x03]
    r[0x03] = ST_CLOSED
    self.state[s] = { tx = {}, rx = {}, rd = 0 }
    if st.conn then
        st.conn.handlers = {}
        st.conn.connect_fn = nil
        st.conn:finish("closed")
    end
    if st.multi then
        self:igmp_send(IGMP_LEAVE, get32(r, 0x0C))
    end
    if st.udp then
        st.udp:close()
    end
    if was == ST_LISTEN then
        self:update_server(get16(r, 0x04))
    end
end

function CHIP:command(s, cmd)
    local r, st = self.sock[s], self.state[s]
    local sr = r[0x03]
    if cmd == OPEN then
        self:open(s)
    elseif cmd == CLOSE then
        self:close(s)
    elseif cmd == LISTEN and sr == ST_INIT then
        r[0x03] = ST_LISTEN
        self:update_server(get16(r, 0x04))
    elseif cmd == CONNECT and sr == ST_INIT then
        self:connect(s)
    elseif cmd == DISCON and st.conn and (sr == ST_ESTABLISHED or sr == ST_CLOSE_WAIT) then
        r[0x03] = sr == ST_ESTABLISHED and ST_FIN_WAIT or ST_LAST_ACK
        st.conn:close()
    elseif cmd == SEND and sr == ST_MACRAW then
        local frame = self:tx_take(s)
        if #frame >= 14 and #frame <= 1514 and self.link then
            eth.send(frame, self)
            self.tx_frames = self.tx_frames + 1
        end
        self:interrupt(s, IR_SENDOK)
    elseif (cmd == SEND or cmd == SEND_MAC) and (sr == ST_UDP or sr == ST_IPRAW) then
        if st.sending then
            print("W5500: SEND command before SEND_OK of the previous one")
        end
        self:send_datagram(s, self:tx_take(s), cmd == SEND_MAC)
    elseif cmd == SEND and st.conn and (sr == ST_ESTABLISHED or sr == ST_CLOSE_WAIT) then
        if st.sending then
            print("W5500: SEND command before SEND_OK of the previous one")
        end
        st.conn:send(self:tx_take(s))
        st.sending = true
        self:service(s)
    elseif cmd == RECV then
        local full = self:rx_free(s) < 1460
        self.state[s].rd = get16(r, 0x28)
        self:update_sizes(s)
        if get16(r, 0x26) > 0 then
            self:interrupt(s, IR_RECV)
        end
        if full and st.conn then
            st.conn:update_window()
        end
    end
    r[0x01] = 0
    self:update_sizes(s)
end

-- Ethernet ---------------------------------------------------------------------
function CHIP:receive(frame)
    if self.in_reset or not self.link then
        return
    end
    local r = self.sock[0]
    if r[0x03] == ST_MACRAW then
        local dst = frame:sub(1, 6)
        local bcast = dst == "\xFF\xFF\xFF\xFF\xFF\xFF"
        local mcast = dst:byte(1) & 1 == 1
        if r[0x00] & 0x80 ~= 0 then -- MFEN
            if not (dst == self:mac() or bcast or (mcast and r[0x00] & 0x20 == 0)) then
                return
            end
        end
        if bcast and r[0x00] & 0x40 ~= 0 then -- BCASTB
            return
        end
        if self:rx_store(0, string.pack(">I2", #frame + 2) .. frame) then
            self.rx_frames = self.rx_frames + 1
        end
        return
    end
    -- address is set or socket is used without address (e.g. DHCP client)
    if self.dev or get32(self.common, 0x0F) ~= 0 then
        self.rx_frames = self.rx_frames + 1
        self:stack():receive(frame)
    end
end

-- SPI interface ----------------------------------------------------------------
function CHIP:select()
    self.hdr = {}
end

function CHIP:access(byte)
    local blk, write, addr = self.blk, self.write, self.addr
    local v = 0
    if blk == 0 then
        if write then
            if addr == 0x00 and byte & 0x80 ~= 0 then
                self:reset()
                return 0
            end
            if addr <= 0x38 then
                self.common[addr] = byte
                if addr == 0x18 then -- SIMR
                    self:update_int()
                end
            end
        elseif addr == 0x2E then
            v = self:phycfgr()
        elseif addr == 0x17 then
            v = self:sir()
        else
            v = self.common[addr] or 0
        end
    else
        local s = (blk - 1) // 4
        local kind = (blk - 1) % 4
        if kind == 0 then
            local r = self.sock[s]
            if write then
                if addr == 0x02 then
                    r[0x02] = r[0x02] & ~byte -- Sn_IR: write 1 clears
                    self:update_int()
                elseif addr == 0x01 then
                    self:command(s, byte)
                elseif addr <= 0x2F and addr ~= 0x03 then
                    r[addr] = byte
                    if addr == 0x2C then -- Sn_IMR
                        self:update_int()
                    end
                end
            else
                if addr == 0x20 or addr == 0x26 then
                    self:update_sizes(s)
                end
                v = r[addr] or 0
            end
        elseif kind == 1 then
            local size = self:buf_size(s, "tx")
            if write and size > 0 then
                self.state[s].tx[addr % size] = byte
            end
        elseif kind == 2 then
            local size = self:buf_size(s, "rx")
            if not write and size > 0 then
                v = self.state[s].rx[addr % size] or 0
            end
        end
    end
    self.addr = (addr + 1) & 0xFFFF
    return v
end

function CHIP:transfer(byte)
    if self.in_reset then
        return 0xFF
    end
    local hdr = self.hdr
    if #hdr < 3 then
        hdr[#hdr + 1] = byte
        if #hdr == 3 then
            self.addr = (hdr[1] << 8) | hdr[2]
            self.blk = hdr[3] >> 3
            self.write = hdr[3] & 0x04 ~= 0
        end
        return 0
    end
    return self:access(byte)
end

function CHIP:deselect()
    self.hdr = nil
end

function CHIP:attach(bus, cs)
    spi.attach(bus, cs, self)
    eth.attach(self, self.segment)
    return self
end

return M
