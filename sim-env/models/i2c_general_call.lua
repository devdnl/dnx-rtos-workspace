--[[----------------------------------------------------------------------------
  I2C general call address (0x00) shared by the device models of a bus.

  Usage (in a device model):
    local general_call = require("models.i2c_general_call")

    -- data byte of a general call write, true: acknowledged
    function DEV:on_general_call(byte)
        if byte == 0x06 then
            self:power_cycle()
            return true
        end
        return false
    end

    general_call.join(bus, address, dev, "name")    -- in DEV:attach()

  The first model of a bus attaches the general call device at address 0x00
  when the address is free (if it is used by other device, a warning with the
  name of the model is printed and join() returns false). Each data byte of a
  general call write is passed to all devices of the bus that joined, the byte
  is acknowledged when any of them acknowledges it (wired ACK of the bus).
  Device detached from its address (i2c.detach()) does not take part in the
  general call until it is attached again. Read from the general call address
  is not acknowledged.

  Functions:
    general_call.join(bus, address, dev, name)
                            add dev (method on_general_call) attached to address
                            to the general call of bus
    general_call.ADDRESS    0x00
------------------------------------------------------------------------------]]

local M = {}

M.ADDRESS = 0x00

local GC = {}
GC.__index = GC

-- general call devices of buses: bus name -> device
local buses = {}

-- device is still attached to its address
function GC:present(address)
    return i2c.device(self.bus, address) == self.devs[address]
end

function GC:select(read)
    if not read then
        for address in pairs(self.devs) do
            if self:present(address) then
                return true
            end
        end
    end
    return false
end

function GC:write(byte)
    local ack = false
    for address, d in pairs(self.devs) do
        if self:present(address) and d:on_general_call(byte) then
            ack = true
        end
    end
    return ack
end

function M.join(bus, address, dev, name)
    assert(type(dev.on_general_call) == "function", "i2c_general_call: method on_general_call expected")
    local g = buses[bus]
    local cur = i2c.device(bus, M.ADDRESS)
    if cur == nil then
        g = setmetatable({ bus = bus, devs = {} }, GC) -- devs: address -> device
        buses[bus] = g
        i2c.attach(bus, M.ADDRESS, g)
    elseif cur ~= g then
        print(string.format("%s: general call address of %s is used by other device", name or "i2c", bus))
        return false
    end
    g.devs[address] = dev
    return true
end

return M
