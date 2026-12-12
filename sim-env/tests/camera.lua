--[[----------------------------------------------------------------------------
  DCI driver and camera models test executed in dnx RTOS (lua program) with
  board boards/test.lua: OV2640 (SCCB I2C:1 0x30, frames DCI:0) and OV5640
  (SCCB I2C:1 0x3C, frames DCI:1) are configured by their registers and frames
  are read from the device files of the DCI driver. DCI:2 has no camera model,
  so the driver returns its own test image.

  The size of the frame of the DCI driver is set by the configuration of the
  simulator kernel (__DCI_CAM_RES_X__, __DCI_CAM_RES_Y__, __DCI_BYTES_PER_PIXEL__
  of config/sim-kernel/arch/posix/dci_flags.h: 160x120 RGB565).
------------------------------------------------------------------------------]]

local T = require("testlib")
local test, expect = T.test, T.expect

local CTL = "/dev/i2c-ow-ctl"
local SCCB_2640, SCCB_5640 = "/dev/i2c-ov2640", "/dev/i2c-ov5640"
local VIDEO0, VIDEO1, VIDEO2 = "/dev/video0", "/dev/video1", "/dev/video2"
local GPIOD = "/dev/gpiod"
local PWDN_2640, RESET_5640 = 3, 4 -- pins of port D
local DELAY = 20 -- ms, time for board reaction on GPIO changes

-- frame of the DCI driver (configuration of the simulator kernel)
local WIDTH, HEIGHT, PIXEL_SIZE = 160, 120, 2
local FRAME_SIZE = WIDTH * HEIGHT * PIXEL_SIZE

-- colors of the color bars of the test image (models/camframe.lua) in RGB565
local BARS = { 0xFFFF, 0xFFE0, 0x07FF, 0x07E0, 0xF81F, 0xF800, 0x001F, 0x0000 }

local ctl
local pd_out -- output state of port D (read at the first change)

local function open(path, mode)
    local f = assert(io.open(path, mode or "r+b"))
    f:setvbuf("no")
    return f
end

local function control(cmd)
    ctl:seek("set", 0)
    assert(ctl:write(cmd))
    ctl:seek("set", 0)
    local r = assert(ctl:read(128)):match("^[^%z]*")
    expect(not r:match("^error"), "control '" .. cmd .. "': " .. r)
    return r
end

-- pin of port D (other pins of the port are not changed: they are used by
-- other devices of the board)
local function pd_set(pin, level)
    if not pd_out then
        local f = open(GPIOD, "rb")
        pd_out = string.unpack("<I4", assert(f:read(4)))
        f:close()
    end

    pd_out = level and (pd_out | (1 << pin)) or (pd_out & ~(1 << pin))

    local f = open(GPIOD)
    f:write(string.pack("<I4", pd_out))
    f:close()
    T.msleep(DELAY)
end

-- write of registers of the camera: {addr, value}, ... (register address is the
-- file position, the I2C driver sends it before the data)
-- the file is closed also on error: the I2C device is locked by the open file
local function write_regs(path, regs)
    local f = open(path)
    for _, r in ipairs(regs) do
        f:seek("set", r[1])
        if not f:write(string.char(r[2])) then
            f:close()
            error(string.format("write of register %Xh", r[1]), 2)
        end
    end
    f:close()
end

local function read_regs(path, addr, count)
    local f = open(path, "rb")
    f:seek("set", addr)
    local data = f:read(count)
    f:close()
    if not data then
        error(string.format("read of register %Xh", addr), 2)
    end
    return data
end

local function read_frame(path, size)
    local f = open(path, "rb")
    local data = f:read(size or FRAME_SIZE)
    f:close()
    return data
end

local function pixel(frame, x, y)
    return (string.unpack("<I2", frame, (y * WIDTH + x) * PIXEL_SIZE + 1))
end

-- QQVGA (160x120) RGB565 configuration of the OV2640 (as the driver of the chip)
local function ov2640_qqvga()
    write_regs(SCCB_2640, {
        { 0xFF, 0x00 }, -- BANK_SEL: DSP
        { 0x5A, (WIDTH >> 2) & 0xFF }, -- ZMOW: OUTW[7:0] (real/4)
        { 0x5B, (HEIGHT >> 2) & 0xFF }, -- ZMOH: OUTH[7:0] (real/4)
        { 0x5C, ((HEIGHT >> 8) & 0x04) | ((WIDTH >> 10) & 0x03) }, -- ZMHH
        { 0xDA, 0x08 }, -- IMAGE_MODE: RGB565
    })
end

-- tests ------------------------------------------------------------------------------
test("Create devices (SCCB of cameras, DCI, port D)", function()
    T.modprobe("I2C", 0, 22, CTL, "address=0x30")
    ctl = open(CTL)
    T.modprobe("I2C", 1, 30, SCCB_2640, "address=0x30,sub_addr_mode=1")
    T.modprobe("I2C", 1, 31, SCCB_5640, "address=0x3C,sub_addr_mode=2")
    T.modprobe("GPIO", 3, 0, GPIOD)
    pd_set(PWDN_2640, false) -- OV2640 powered
    T.modprobe("DCI", 0, 0, VIDEO0)
    T.modprobe("DCI", 1, 0, VIDEO1)
    T.modprobe("DCI", 2, 0, VIDEO2, "pattern=gray")
    expect(not T.run("modprobe -i DCI 7 0 /dev/video7"), "camera interface 7 created")
end)

test("OV2640: chip and manufacturer identification", function()
    write_regs(SCCB_2640, { { 0xFF, 0x01 } }) -- BANK_SEL: sensor
    local id = read_regs(SCCB_2640, 0x0A, 2)
    expect(id:byte(1) == 0x26 and id:byte(2) == 0x42,
        string.format("PID/VER: %02Xh %02Xh", id:byte(1), id:byte(2)))
    local mid = read_regs(SCCB_2640, 0x1C, 2)
    expect(mid:byte(1) == 0x7F and mid:byte(2) == 0xA2, "manufacturer ID")
    expect(control("cam 0 size") == "1600 1200", "default resolution: " .. control("cam 0 size"))
end)

test("OV2640: output size and pixel format set by registers", function()
    ov2640_qqvga()
    expect(control("cam 0 size") == WIDTH .. " " .. HEIGHT, "resolution: " .. control("cam 0 size"))
    expect(control("cam 0 format") == "rgb565", "format: " .. control("cam 0 format"))
    expect(control("cam 0 reg 218 0") == "8", "IMAGE_MODE: " .. control("cam 0 reg 218 0"))
end)

test("DCI:0: frame of the OV2640 (color bars)", function()
    local frames = tonumber(control("cam 0 frames"))
    local frame = read_frame(VIDEO0)
    expect(frame and #frame == FRAME_SIZE, "frame size: " .. tostring(frame and #frame))
    expect(tonumber(control("cam 0 frames")) == frames + 1, "camera was not captured")

    -- color bars of the test image: 8 bars of the same width
    for i = 1, #BARS do
        local x = (i - 1) * WIDTH // #BARS + WIDTH // (2 * #BARS)
        local px = pixel(frame, x, 4)
        expect(px == BARS[i], string.format("bar %d at x = %d: %04Xh (expected %04Xh)", i, x, px, BARS[i]))
    end

    -- bottom of the image: the bars are darker (gradient)
    expect(pixel(frame, WIDTH // 16, HEIGHT - 4) ~= BARS[1], "gradient of the bars")
end)

test("DCI:0: invalid frame size and file position", function()
    local f = open(VIDEO0, "rb")
    expect(f:read(FRAME_SIZE // 2) == nil, "frame of a half size read")
    f:seek("set", 2)
    expect(f:read(FRAME_SIZE) == nil, "frame read at position 2")
    f:close()
end)

test("DCI:0: test image of the camera (gray scale)", function()
    control("cam 0 pattern gray")
    local frame = read_frame(VIDEO0)
    expect(frame and #frame == FRAME_SIZE, "frame size")
    expect(pixel(frame, 0, 0) == 0x0000, string.format("first pixel: %04Xh", pixel(frame, 0, 0)))
    expect(pixel(frame, WIDTH - 1, 0) == 0xFFFF, string.format("last pixel: %04Xh", pixel(frame, WIDTH - 1, 0)))
    control("cam 0 pattern bars")
end)

test("DCI:0: camera in power down does not send frames", function()
    pd_set(PWDN_2640, true)
    expect(read_frame(VIDEO0) == nil, "frame of the powered down camera")
    pd_set(PWDN_2640, false)
    expect(read_frame(VIDEO0) ~= nil, "no frame after power up")
end)

test("OV5640: chip in reset does not acknowledge the SCCB address", function()
    expect(not pcall(read_regs, SCCB_5640, 0x300A, 2), "chip answered in reset")
    pd_set(RESET_5640, true) -- release RESETB
    local id = read_regs(SCCB_5640, 0x300A, 2)
    expect(id:byte(1) == 0x56 and id:byte(2) == 0x40,
        string.format("chip ID: %02Xh%02Xh", id:byte(1), id:byte(2)))
end)

test("OV5640: output size, pixel format and frame of DCI:1", function()
    write_regs(SCCB_5640, {
        { 0x3808, (WIDTH >> 8) & 0xFF }, -- DVPHO
        { 0x3809, WIDTH & 0xFF },
        { 0x380A, (HEIGHT >> 8) & 0xFF }, -- DVPVO
        { 0x380B, HEIGHT & 0xFF },
        { 0x4300, 0x6F }, -- FORMAT_CTRL00: RGB565
        { 0x501F, 0x01 }, -- FORMAT_MUX_CTRL
    })
    expect(control("cam 1 size") == WIDTH .. " " .. HEIGHT, "resolution: " .. control("cam 1 size"))
    expect(control("cam 1 format") == "rgb565", "format: " .. control("cam 1 format"))

    -- the model of this camera uses the gray scale test image
    local frame = read_frame(VIDEO1)
    expect(frame and #frame == FRAME_SIZE, "frame size: " .. tostring(frame and #frame))
    expect(pixel(frame, WIDTH // 2, HEIGHT // 2) == pixel(frame, WIDTH // 2, 0), "gray scale ramp")
end)

test("OV5640: JPEG mode of the camera (stream of the model)", function()
    local r21 = read_regs(SCCB_5640, 0x3821, 1):byte(1)
    write_regs(SCCB_5640, { { 0x3821, r21 | 0x20 } })
    expect(control("cam 1 format") == "jpeg", "format: " .. control("cam 1 format"))

    -- the DCI driver of the simulator is configured for uncompressed frames, so
    -- the JPEG stream is checked by the board (capture of the model)
    local r = control("cam 1 capture")
    local size, w, h, format = r:match("^(%d+) (%d+) (%d+) (%a+)$")
    expect(format == "jpeg" and tonumber(w) == WIDTH and tonumber(h) == HEIGHT, "capture: " .. r)
    expect(tonumber(size) > 100 and tonumber(size) < FRAME_SIZE, "JPEG stream size: " .. tostring(size))

    write_regs(SCCB_5640, { { 0x3821, r21 } })
    expect(control("cam 1 format") == "yuv422" or control("cam 1 format") == "rgb565", "format after JPEG")
end)

test("OV5640: software power down and software reset", function()
    write_regs(SCCB_5640, { { 0x3008, 0x42 } }) -- software power down
    expect(read_frame(VIDEO1) == nil, "frame of the camera in software power down")
    expect(read_regs(SCCB_5640, 0x300A, 1):byte(1) == 0x56, "SCCB does not work in power down")

    write_regs(SCCB_5640, { { 0x3008, 0x82 } }) -- software reset: default registers
    expect(control("cam 1 size") == "2592 1944", "resolution after reset: " .. control("cam 1 size"))
    expect(control("cam 1 format") == "yuv422", "format after reset: " .. control("cam 1 format"))

    -- the camera works after the reset (configuration of the registers again)
    write_regs(SCCB_5640, {
        { 0x3808, (WIDTH >> 8) & 0xFF },
        { 0x3809, WIDTH & 0xFF },
        { 0x380A, (HEIGHT >> 8) & 0xFF },
        { 0x380B, HEIGHT & 0xFF },
        { 0x4300, 0x6F },
    })
    expect(read_frame(VIDEO1) ~= nil, "no frame after the reset")
end)

test("DCI:2: test image of the driver (no camera model)", function()
    local frame = read_frame(VIDEO2)
    expect(frame and #frame == FRAME_SIZE, "frame size: " .. tostring(frame and #frame))

    -- gray scale ramp: the same value in every row, brightness grows with x
    expect(pixel(frame, 0, 0) == 0x0000, string.format("first pixel: %04Xh", pixel(frame, 0, 0)))
    expect(pixel(frame, WIDTH - 1, 0) == 0xFFFF, string.format("last pixel: %04Xh", pixel(frame, WIDTH - 1, 0)))
    expect(pixel(frame, WIDTH // 2, 0) == pixel(frame, WIDTH // 2, HEIGHT - 1), "rows of the ramp differ")

    -- the frame is constant
    expect(read_frame(VIDEO2) == frame, "frames of the test image differ")
end)

test("DCI: device size reported by stat()", function()
    expect(require("lfs").attributes(VIDEO0, "size") == FRAME_SIZE, "size of the device file")
end)

T.summary()
