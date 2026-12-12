--[[----------------------------------------------------------------------------
  Camera demo executed in dnx RTOS (lua program) in the POSIX simulator with
  the example board and the board panel:
    make run-sim PANEL=1 SIM_OPTS="--board sim-env/boards/example.lua --hostfs host=sim-env"
    lua /host/demos/camdemo.lua [<frames>]

  Configures the OV2640 camera of the board (SCCB on I2C:0, address 0x30) to
  the resolution of the DCI driver in RGB565, reads frames from /dev/video0 and
  shows them (scaled 2x) on the LCD of the board panel (LTDC driver, /dev/lcd).
  The camera model sends a test image (color bars), so all frames are the same.
------------------------------------------------------------------------------]]

local lfs = require("lfs")
local dnx = require("dnx")

local LCD_W = 480 -- __LTDC_WIDTH__ of the configuration
local PIXEL_SIZE = 2 -- RGB565

local frames = tonumber(arg and arg[1] or "") or 8

local function run(cmd)
    local p = assert(io.popen(cmd, "r"))
    local out = p:read("a")
    if not p:close() then
        error(cmd .. ": " .. out)
    end
end

local function open(path, mode)
    local f = assert(io.open(path, mode))
    f:setvbuf("no")
    return f
end

if not lfs.attributes("/dev/lcd") then
    run("modprobe -i LTDC 0 0 /dev/lcd -c pixel_format=rgb565")
end
if not lfs.attributes("/dev/i2c-cam") then
    run("modprobe -i I2C 0 10 /dev/i2c-cam -c address=0x30,sub_addr_mode=1")
end
if not lfs.attributes("/dev/video0") then
    run("modprobe -i DCI 0 0 /dev/video0")
end

local lcd_size = lfs.attributes("/dev/lcd", "size")
local frame_size = lfs.attributes("/dev/video0", "size")
local lcd_h = lcd_size // (LCD_W * PIXEL_SIZE)

-- size of the frame of the DCI driver: the width is the configuration of the
-- kernel (__DCI_CAM_RES_X__ of config/sim-kernel/arch/posix/dci_flags.h), the
-- height is calculated from the size of the frame; the camera is configured to
-- the same resolution, so the whole frame is captured
local CAM_WIDTH = 160
local width, height = CAM_WIDTH, frame_size // (CAM_WIDTH * PIXEL_SIZE)
print(string.format("camera %ux%u RGB565 (%u bytes), LCD %ux%u", width, height, frame_size, LCD_W, lcd_h))

-- OV2640: output size (ZMOW, ZMOH, ZMHH of the DSP bank) and RGB565 (IMAGE_MODE)
local cam = open("/dev/i2c-cam", "r+b")
local function write_reg(addr, value)
    cam:seek("set", addr)
    assert(cam:write(string.char(value)))
end

write_reg(0xFF, 0x00) -- BANK_SEL: DSP bank
write_reg(0x5A, (width >> 2) & 0xFF)
write_reg(0x5B, (height >> 2) & 0xFF)
write_reg(0x5C, ((height >> 8) & 0x04) | ((width >> 10) & 0x03))
write_reg(0xDA, 0x08) -- IMAGE_MODE: RGB565

cam:seek("set", 0x0A)
local pid = assert(cam:read(1)):byte()
print(string.format("camera PID: %02Xh (DSP bank register)", pid))

-- frame is shown in the middle of the LCD, every pixel and row is doubled
local x0 = ((LCD_W - 2 * width) // 2) * PIXEL_SIZE
local y0 = (lcd_h - 2 * height) // 2

local video = open("/dev/video0", "rb")
local lcd = open("/dev/lcd", "r+b")

for n = 1, frames do
    local frame = video:read(frame_size)
    if not frame then
        error("no frame of the camera")
    end

    for y = 0, height - 1 do
        -- row of the frame scaled 2x
        local row = {}
        for x = 0, width - 1 do
            local px = frame:sub((y * width + x) * PIXEL_SIZE + 1, (y * width + x + 1) * PIXEL_SIZE)
            row[2 * x + 1] = px
            row[2 * x + 2] = px
        end
        row = table.concat(row)

        for i = 0, 1 do
            lcd:seek("set", (y0 + 2 * y + i) * LCD_W * PIXEL_SIZE + x0)
            assert(lcd:write(row))
        end
    end

    print(string.format("frame %u: %u bytes", n, #frame))
    dnx.sys.msleep(500)
end

video:close()
lcd:close()
cam:close()
