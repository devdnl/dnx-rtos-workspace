--[[----------------------------------------------------------------------------
  OV5640 camera model (OmniVision 5 Mpx sensor with JPEG compression).

  The model describes the SCCB (I2C) interface of the chip: 16-bit register
  addresses, chip identification, software reset and power down, output size of
  the DVP interface, pixel format and the frame sent by the parallel interface
  to the DCI driver of the simulator. The frame is a test image of the
  configured size and format (models/camframe.lua), the image processing of the
  chip (windowing, binning, scaling, AEC/AGC, AWB) is not modeled: registers are
  stored and can be read back.

  Usage:
    local ov5640 = require("models.ov5640")
    local cam = ov5640.new{ reset = "PB5", pwdn = "PB6" }
    cam:attach("I2C:0", 0x3C)       -- SCCB address (7-bit, as in the datasheet)
    dci.attach("DCI:0", cam)        -- parallel interface: frames of the camera

  In dnx RTOS the chip is configured by the I2C driver (sub-address of 2 bytes)
  and frames are read from the DCI driver:
    modprobe -i I2C 0 1 /dev/cam-sccb -c address=0x3C,sub_addr_mode=2
    modprobe -i DCI 0 0 /dev/video

  Options of new():
    pattern     test image: "bars" (default), "gray", "grid" (models/camframe.lua)
    reset       RESETB pin (output of the system): low level keeps the chip in
                reset (registers of the chip are default)
    pwdn        PWDN pin: high level powers the chip down (no frames, SCCB
                address is not acknowledged)
    width       size of the frame when the system does not set the output size
    height      (default: 2592x1944, as the chip after reset)
    byte_order  byte order of RGB565 frames: "le" (default, as the framebuffer
                of the LTDC driver) or "be" (as the chip sends pixels)

  Registers interpreted by the model:
    0x300A, 0x300B  chip ID (0x56, 0x40)
    0x3008          system control: bit 7 software reset, bit 6 software power down
    0x3103          SCCB system control (PLL/clock source, stored)
    0x3808, 0x3809  DVP output horizontal size (DVPHO)
    0x380A, 0x380B  DVP output vertical size (DVPVO)
    0x3820, 0x3821  timing control: flip, mirror, bit 5 of 0x3821: JPEG mode
    0x4300          format control: 0x6x RGB565, 0x3x YUV422, 0x2x RGB888, 0x1x Y8
    0x501F          format MUX control (stored)
    0x4407          JPEG quantization scale (quality of the JPEG stream)
    0x503D          pre ISP test setting: bit 7 color bar
    0x4740          polarity control of the DVP signals (stored)

  Methods:
    cam:attach(bus, address)    connect to I2C bus (SCCB)
    cam:capture(max_size)       frame of the camera (called by the DCI driver)
    cam:resolution()            output size of the DVP interface: width, height
    cam:format()                pixel format: "rgb565", "rgb888", "yuv422", "y8", "jpeg"
    cam:register(addr)          value of the register (host side, e.g. in tests)
    cam:set_pattern(pattern)    change the test image
    cam:powered()               chip is powered, out of reset and not in power down
    cam:frames()                number of captured frames
    cam:on_capture(fn)          call fn(size, width, height, format) after capture
------------------------------------------------------------------------------]]

local camframe = require("models.camframe")

local M = {}

local CAM = {}
CAM.__index = CAM

-- registers of the chip which the model interprets
local CHIP_ID_HIGH, CHIP_ID_LOW = 0x300A, 0x300B
local SYSTEM_CTRL0 = 0x3008
local SCCB_SYSTEM_CTRL1 = 0x3103
local DVPHO_HIGH, DVPHO_LOW = 0x3808, 0x3809
local DVPVO_HIGH, DVPVO_LOW = 0x380A, 0x380B
local TIMING_TC_REG20, TIMING_TC_REG21 = 0x3820, 0x3821
local FORMAT_CTRL00, FORMAT_MUX_CTRL = 0x4300, 0x501F
local JPEG_CTRL07 = 0x4407
local PRE_ISP_TEST1 = 0x503D
local POLARITY_CTRL = 0x4740

local function default_regs(cam)
    local w, h = cam.width, cam.height

    return {
        [CHIP_ID_HIGH] = 0x56,
        [CHIP_ID_LOW] = 0x40,
        [SYSTEM_CTRL0] = 0x02,
        [SCCB_SYSTEM_CTRL1] = 0x03,
        [DVPHO_HIGH] = (w >> 8) & 0xFF,
        [DVPHO_LOW] = w & 0xFF,
        [DVPVO_HIGH] = (h >> 8) & 0xFF,
        [DVPVO_LOW] = h & 0xFF,
        [TIMING_TC_REG20] = 0x40,
        [TIMING_TC_REG21] = 0x00,
        [FORMAT_CTRL00] = 0x30, -- YUV422
        [FORMAT_MUX_CTRL] = 0x00,
        [JPEG_CTRL07] = 0x04,
        [PRE_ISP_TEST1] = 0x00,
        [POLARITY_CTRL] = 0x00,
    }
end

function M.new(opts)
    opts = opts or {}

    local cam = setmetatable({}, CAM)
    cam.name = opts.name or "ov5640"
    cam.pattern = opts.pattern or "bars"
    cam.byte_order = opts.byte_order or "le"
    cam.width = opts.width or 2592
    cam.height = opts.height or 1944
    cam.reset_pin = opts.reset
    cam.pwdn_pin = opts.pwdn
    cam.ptr = 0
    cam.captures = 0
    cam.handlers = {}

    assert(cam.pattern == "bars" or cam.pattern == "gray" or cam.pattern == "grid",
        "ov5640: unknown pattern: " .. tostring(cam.pattern))
    assert(cam.byte_order == "le" or cam.byte_order == "be",
        "ov5640: invalid byte order: " .. tostring(cam.byte_order))
    assert(math.type(cam.width) == "integer" and cam.width > 0 and cam.width <= 2592, "ov5640: invalid width")
    assert(math.type(cam.height) == "integer" and cam.height > 0 and cam.height <= 1944, "ov5640: invalid height")

    cam.regs = default_regs(cam)

    if cam.reset_pin then
        cam.in_reset = gpio.get(cam.reset_pin) == false
        gpio.on_change(cam.reset_pin, function(level)
            cam.in_reset = not level
            if cam.in_reset then
                cam:reset()
            end
        end)
    end

    if cam.pwdn_pin then
        cam.powered_down = gpio.get(cam.pwdn_pin) == true
        gpio.on_change(cam.pwdn_pin, function(level)
            cam.powered_down = level
        end)
    end

    return cam
end

-- software/hardware reset: registers of the chip are default
function CAM:reset()
    self.regs = default_regs(self)
    self.ptr = 0
end

function CAM:powered()
    return not self.powered_down and not self.in_reset
        and ((self.regs[SYSTEM_CTRL0] or 0) & 0x40) == 0 -- software power down
end

function CAM:register(addr)
    return self.regs[addr & 0xFFFF] or 0
end

function CAM:set_pattern(pattern)
    assert(pattern == "bars" or pattern == "gray" or pattern == "grid",
        "ov5640: unknown pattern: " .. tostring(pattern))
    self.pattern = pattern
end

function CAM:frames()
    return self.captures
end

function CAM:on_capture(fn)
    assert(type(fn) == "function", "ov5640: function expected")
    table.insert(self.handlers, fn)
end

-- output size of the DVP interface (DVPHO, DVPVO)
function CAM:resolution()
    local w = (((self.regs[DVPHO_HIGH] or 0) & 0x0F) << 8) | (self.regs[DVPHO_LOW] or 0)
    local h = (((self.regs[DVPVO_HIGH] or 0) & 0x0F) << 8) | (self.regs[DVPVO_LOW] or 0)

    if w == 0 or h == 0 then
        return self.width, self.height
    end

    return w, h
end

-- pixel format of the DVP interface (FORMAT_CTRL00, JPEG: TIMING_TC_REG21)
function CAM:format()
    if ((self.regs[TIMING_TC_REG21] or 0) & 0x20) ~= 0 then
        return "jpeg"
    end

    local fmt = (self.regs[FORMAT_CTRL00] or 0) >> 4

    if fmt == 0x6 then
        return "rgb565"
    elseif fmt == 0x2 then
        return "rgb888"
    elseif fmt == 0x1 then
        return "y8"
    else
        return "yuv422"
    end
end

-- frame sent by the parallel interface (DCI driver of the simulator)
function CAM:capture(max_size)
    if not self:powered() then
        return nil -- no pixel clock: the system reports a timeout
    end

    local w, h = self:resolution()
    local format = self:format()
    local data

    if format == "jpeg" then
        local quant = (self.regs[JPEG_CTRL07] or 0x04) & 0x3F
        data = camframe.jpeg({ width = w, height = h, pattern = self.pattern, quant = math.max(1, quant) })
    else
        local fmt = format
        if fmt == "yuv422" then
            fmt = "yuyv"
        elseif fmt == "rgb565" and self.byte_order == "be" then
            fmt = "rgb565be"
        end

        data = camframe.raw({ width = w, height = h, format = fmt, pattern = self.pattern })
    end

    self.captures = self.captures + 1

    if max_size and #data > max_size then
        print(string.format("%s: frame of %u bytes does not fit in %u bytes (%ux%u %s)",
                            self.name, #data, max_size, w, h, format))
    end

    for _, fn in ipairs(self.handlers) do
        fn(#data, w, h, format)
    end

    return data
end

--------------------------------------------------------------------------------
-- SCCB (I2C) interface of the chip: 16-bit register address
--------------------------------------------------------------------------------
function CAM:select(read)
    if self.powered_down or self.in_reset then
        return false -- powered down chip does not acknowledge its address
    end

    if not read then
        self.addr_bytes = 0
        self.addr = 0
    end

    return true
end

function CAM:write(byte)
    byte = byte & 0xFF

    if (self.addr_bytes or 0) < 2 then
        self.addr = ((self.addr or 0) << 8) | byte
        self.addr_bytes = (self.addr_bytes or 0) + 1

        if self.addr_bytes == 2 then
            self.ptr = self.addr & 0xFFFF
        end

        return true
    end

    local addr = self.ptr
    self.ptr = (self.ptr + 1) & 0xFFFF

    -- chip ID is read only
    if addr ~= CHIP_ID_HIGH and addr ~= CHIP_ID_LOW then
        self.regs[addr] = byte
    end

    -- software reset (SYSTEM_CTRL0 bit 7)
    if addr == SYSTEM_CTRL0 and (byte & 0x80) ~= 0 then
        self:reset()
    end

    return true
end

function CAM:read()
    local addr = self.ptr
    self.ptr = (self.ptr + 1) & 0xFFFF

    return self.regs[addr] or 0
end

function CAM:stop()
    self.addr_bytes = 0
end

function CAM:attach(bus, address)
    i2c.attach(bus, address or 0x3C, self)
    return self
end

return M
