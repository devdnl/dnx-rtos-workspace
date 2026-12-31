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

    general_call.join(bus, dev, "name")     -- in DEV:attach()

  The first model of a bus attaches the general call device at address 0x00
  when the address is free (if it is used by other device, a warning with the
  name of the model is printed and join() returns false). Each data byte of a
  general call write is passed to all devices of the bus that joined, the byte
  is acknowledged when any of them acknowledges it (wired ACK of the bus).
  Read from the general call address is not acknowledged.

  Functions:
    general_call.join(bus, dev, name)   add dev (method on_general_call) to
                                        the general call of bus
    general_call.ADDRESS                0x00
------------------------------------------------------------------------------]]

local M = {}

M.ADDRESS = 0x00

local GC = {}
GC.__index = GC

-- general call devices of buses: bus name -> device
local buses = {}

function GC:select(read)
    return not read
end

function GC:write(byte)
    local ack = false
    for _, d in ipairs(self.devs) do
        if d:on_general_call(byte) then
            ack = true
        end
    end
    return ack
end

function M.join(bus, dev, name)
    assert(type(dev.on_general_call) == "function", "i2c_general_call: method on_general_call expected")
    local g = buses[bus]
    local cur = i2c.device(bus, M.ADDRESS)
    if cur == nil then
        g = setmetatable({ devs = {} }, GC)
        buses[bus] = g
        i2c.attach(bus, M.ADDRESS, g)
    elseif cur ~= g then
        print(string.format("%s: general call address of %s is used by other device", name or "i2c", bus))
        return false
    end
    for _, d in ipairs(g.devs) do
        if d == dev then
            return true
        end
    end
    table.insert(g.devs, dev)
    return true
end

return M
