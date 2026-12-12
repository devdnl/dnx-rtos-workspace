--[[----------------------------------------------------------------------------
  OV2640 camera model (OmniVision 2 Mpx sensor with JPEG compression).

  The model describes the SCCB (I2C) interface of the chip: register banks,
  chip identification, software reset, output size, pixel format and the frame
  sent by the parallel interface (DVP) to the DCI driver of the simulator. The
  frame is a test image of the configured size and format (models/camframe.lua),
  the image processing of the chip (windowing, zoom, scaling, effects, light
  modes) is not modeled: registers are stored and can be read back.

  Usage:
    local ov2640 = require("models.ov2640")
    local cam = ov2640.new{ reset = "PB5", pwdn = "PB6" }
    cam:attach("I2C:0", 0x30)       -- SCCB address (7-bit, as in the datasheet)
    dci.attach("DCI:0", cam)        -- parallel interface: frames of the camera

  In dnx RTOS the chip is configured by the I2C driver (sub-address of 1 byte)
  and frames are read from the DCI driver:
    modprobe -i I2C 0 1 /dev/cam-sccb -c address=0x30,sub_addr_mode=1
    modprobe -i DCI 0 0 /dev/video

  Options of new():
    pattern     test image: "bars" (default), "gray", "grid" (models/camframe.lua)
    reset       RESETB pin (input of the system driven by the board): low level
                keeps the chip in reset (registers of the chip are default)
    pwdn        PWDN pin: high level powers the chip down (no frames, SCCB
                address is not acknowledged)
    width       size of the frame when the system does not set the output size
    height      (default: UXGA 1600x1200, as the chip after reset)
    byte_order  byte order of RGB565 frames: "le" (default, as the framebuffer
                of the LTDC driver) or "be" (as the chip sends pixels)

  Registers (bank is selected by BANK_SEL 0xFF: 0 DSP, 1 sensor):
    sensor  0x0A PID (0x26), 0x0B VER (0x42), 0x1C MIDH (0x7F), 0x1D MIDL (0xA2),
            0x12 COM7 (bit 7: reset, bit 1: color bar), 0x11 CLKRC, 0x04 REG04
            (bit 7: vertical flip, bit 6: mirror)
    DSP     0xDA IMAGE_MODE (bit 4: JPEG, bits 3-2: 0x08 RGB565, 0x00 YUV422,
            bit 6: Y8), 0x5A ZMOW, 0x5B ZMOH, 0x5C ZMHH (output size),
            0x44 QS (quantization scale of JPEG), 0xE0 RESET, 0x05 R_BYPASS

  Methods:
    cam:attach(bus, address)    connect to I2C bus (SCCB)
    cam:capture(max_size)       frame of the camera (called by the DCI driver)
    cam:resolution()            output size: width, height
    cam:format()                pixel format: "rgb565", "yuv422", "y8", "jpeg"
    cam:register(addr [, bank]) value of the register (host side, e.g. in tests)
    cam:set_pattern(pattern)    change the test image
    cam:powered()               chip is powered and out of reset
    cam:frames()                number of captured frames
    cam:on_capture(fn)          call fn(size, width, height, format) after capture
------------------------------------------------------------------------------]]

local camframe = require("models.camframe")

local M = {}

local CAM = {}
CAM.__index = CAM

-- registers of the chip which the model interprets
local BANK_SEL = 0xFF
local DSP, SENSOR = 0, 1

-- DSP bank
local R_BYPASS, QS, IMAGE_MODE, RESET = 0x05, 0x44, 0xDA, 0xE0
local ZMOW, ZMOH, ZMHH = 0x5A, 0x5B, 0x5C

-- sensor bank
local REG04, PID, VER, CLKRC, COM7, MIDH, MIDL = 0x04, 0x0A, 0x0B, 0x11, 0x12, 0x1C, 0x1D

local function default_regs(cam)
    local w, h = cam.width, cam.height

    return {
        [SENSOR] = {
            [PID] = 0x26,
            [VER] = 0x42,
            [MIDH] = 0x7F,
            [MIDL] = 0xA2,
            [COM7] = 0x00,
            [CLKRC] = 0x00,
            [REG04] = 0x00,
        },
        [DSP] = {
            [R_BYPASS] = 0x00,
            [QS] = 0x0C,
            [IMAGE_MODE] = 0x00, -- YUV422
            [RESET] = 0x00,
            [ZMOW] = (w >> 2) & 0xFF,
            [ZMOH] = (h >> 2) & 0xFF,
            [ZMHH] = ((h >> 8) & 0x04) | ((w >> 10) & 0x03),
        },
    }
end

function M.new(opts)
    opts = opts or {}

    local cam = setmetatable({}, CAM)
    cam.name = opts.name or "ov2640"
    cam.pattern = opts.pattern or "bars"
    cam.byte_order = opts.byte_order or "le"
    cam.width = opts.width or 1600
    cam.height = opts.height or 1200
    cam.reset_pin = opts.reset
    cam.pwdn_pin = opts.pwdn
    cam.bank = DSP
    cam.ptr = 0
    cam.captures = 0
    cam.handlers = {}

    assert(cam.pattern == "bars" or cam.pattern == "gray" or cam.pattern == "grid",
        "ov2640: unknown pattern: " .. tostring(cam.pattern))
    assert(cam.byte_order == "le" or cam.byte_order == "be",
        "ov2640: invalid byte order: " .. tostring(cam.byte_order))
    assert(math.type(cam.width) == "integer" and cam.width > 0 and cam.width <= 1600, "ov2640: invalid width")
    assert(math.type(cam.height) == "integer" and cam.height > 0 and cam.height <= 1200, "ov2640: invalid height")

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
    self.bank = DSP
    self.ptr = 0
end

function CAM:powered()
    return not self.powered_down and not self.in_reset
end

function CAM:register(addr, bank)
    return self.regs[bank or self.bank][addr & 0xFF] or 0
end

function CAM:set_pattern(pattern)
    assert(pattern == "bars" or pattern == "gray" or pattern == "grid",
        "ov2640: unknown pattern: " .. tostring(pattern))
    self.pattern = pattern
end

function CAM:frames()
    return self.captures
end

function CAM:on_capture(fn)
    assert(type(fn) == "function", "ov2640: function expected")
    table.insert(self.handlers, fn)
end

-- output size of the DSP (ZMOW, ZMOH, ZMHH)
function CAM:resolution()
    local dsp = self.regs[DSP]
    local w = ((dsp[ZMOW] or 0) << 2) | ((dsp[ZMHH] or 0) & 0x03) << 10
    local h = ((dsp[ZMOH] or 0) << 2) | ((dsp[ZMHH] or 0) & 0x04) << 8

    if w == 0 or h == 0 then
        return self.width, self.height
    end

    return w, h
end

-- pixel format of the DVP interface (IMAGE_MODE)
function CAM:format()
    local mode = self.regs[DSP][IMAGE_MODE] or 0

    if mode & 0x10 ~= 0 then
        return "jpeg"
    elseif mode & 0x40 ~= 0 then
        return "y8"
    elseif mode & 0x08 ~= 0 then
        return "rgb565"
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
        local quant = (self.regs[DSP][QS] or 0x0C) & 0xFF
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
-- SCCB (I2C) interface of the chip: 1 byte register address
--------------------------------------------------------------------------------
function CAM:select(read)
    if not self:powered() then
        return false -- powered down chip does not acknowledge its address
    end

    if not read then
        self.addr_set = false
    end

    return true
end

function CAM:write(byte)
    if not self.addr_set then
        self.ptr = byte & 0xFF
        self.addr_set = true
        return true
    end

    local addr, value = self.ptr, byte & 0xFF
    self.ptr = (self.ptr + 1) & 0xFF

    if addr == BANK_SEL then
        self.bank = (value & 0x01) == 1 and SENSOR or DSP
        return true
    end

    self.regs[self.bank][addr] = value

    -- software reset of the chip (COM7 bit 7)
    if self.bank == SENSOR and addr == COM7 and (value & 0x80) ~= 0 then
        self:reset()
    end

    return true
end

function CAM:read()
    local addr = self.ptr
    self.ptr = (self.ptr + 1) & 0xFF

    if addr == BANK_SEL then
        return self.bank
    end

    return self.regs[self.bank][addr] or 0
end

function CAM:stop()
    self.addr_set = false
end

function CAM:attach(bus, address)
    i2c.attach(bus, address or 0x30, self)
    return self
end

return M
