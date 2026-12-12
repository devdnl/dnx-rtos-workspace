--[[----------------------------------------------------------------------------
  Test frames of camera models (helper module, not a model of a chip).

  Frames of a camera (test images of the sensor) are built once for the given
  parameters and cached, so a model can return a frame of every capture without
  a cost (the frame is a constant image).

  Usage (in the model of a camera, e.g. models/ov2640.lua):
    local camframe = require("models.camframe")
    local frame = camframe.raw{ width = 640, height = 480, format = "rgb565" }
    local jpg = camframe.jpeg{ width = 640, height = 480 }

  Options:
    width, height   size of the frame in pixels (mandatory)
    format          pixel format of raw frames:
                      "rgb565"   2 bytes per pixel, little endian (as the
                                 framebuffer of the LTDC driver)
                      "rgb565be" 2 bytes per pixel, big endian (as the sensor
                                 sends pixels: high byte first)
                      "rgb888"   3 bytes per pixel: B, G, R (framebuffer layout)
                      "yuyv"     YUV422: Y0, U, Y1, V (2 bytes per pixel)
                      "y8"       1 byte per pixel (luminance)
    pattern         test image: "bars" (color bars with a gradient, default),
                    "gray" (gray scale ramp), "grid" (grid with a cross)
    quant           JPEG only: quantization value 1..255 (default 16, bigger
                    value: smaller image)

  JPEG frames are baseline JPEG images (YCbCr 4:4:4) where each 8x8 block has
  one color (only the DC coefficient is coded), so the image of the pattern is
  decoded correctly by every decoder, the stream ends with the EOI marker and
  its length depends on the content (as the stream of the camera).

  Functions:
    camframe.raw(opts)      raw frame (string of bytes)
    camframe.jpeg(opts)     JPEG frame (string of bytes)
    camframe.pixel(pattern, x, y, width, height)
                            color of the pixel: r, g, b (0..255)
    camframe.formats        table of supported raw formats (bytes per pixel)
------------------------------------------------------------------------------]]

local M = {}

M.formats = {
    rgb565 = 2,
    rgb565be = 2,
    rgb888 = 3,
    yuyv = 2,
    y8 = 1,
}

-- colors of the color bars: white, yellow, cyan, green, magenta, red, blue, black
local BARS = {
    { 255, 255, 255 },
    { 255, 255, 0 },
    { 0, 255, 255 },
    { 0, 255, 0 },
    { 255, 0, 255 },
    { 255, 0, 0 },
    { 0, 0, 255 },
    { 0, 0, 0 },
}

local cache = {}

local function check(opts, name)
    opts = opts or {}
    local w, h = opts.width, opts.height
    if math.type(w) ~= "integer" or w < 1 or math.type(h) ~= "integer" or h < 1 then
        error(string.format("camframe.%s: invalid frame size: %sx%s", name, tostring(w), tostring(h)), 3)
    end
    local pattern = opts.pattern or "bars"
    if pattern ~= "bars" and pattern ~= "gray" and pattern ~= "grid" then
        error("camframe." .. name .. ": unknown pattern: " .. tostring(pattern), 3)
    end
    return w, h, pattern
end

-- color of the pixel of the pattern
function M.pixel(pattern, x, y, width, height)
    if pattern == "gray" then
        local v = width > 1 and (x * 255) // (width - 1) or 128
        return v, v, v
    elseif pattern == "grid" then
        if x == width // 2 or y == height // 2 then
            return 255, 0, 0
        elseif x % 32 == 0 or y % 32 == 0 then
            return 255, 255, 255
        else
            return 48, 48, 48
        end
    else
        local bar = BARS[math.min(#BARS, (x * #BARS) // width + 1)]
        local r, g, b = bar[1], bar[2], bar[3]
        if y >= (height * 3) // 4 then
            -- bottom of the image: brightness of the bars
            r, g, b = (r * x) // width, (g * x) // width, (b * x) // width
        end
        return r, g, b
    end
end

local function luminance(r, g, b)
    return (77 * r + 150 * g + 29 * b) // 256
end

-- pixel of the format at the position (the position is needed by YUV422: pairs of pixels)
local function pixel_bytes(format, r, g, b, x)
    if format == "rgb565" or format == "rgb565be" then
        local v = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
        if format == "rgb565" then
            return string.char(v & 0xFF, (v >> 8) & 0xFF)
        else
            return string.char((v >> 8) & 0xFF, v & 0xFF)
        end
    elseif format == "rgb888" then
        return string.char(b, g, r)
    elseif format == "y8" then
        return string.char(luminance(r, g, b))
    else -- yuyv: Y of every pixel, U and V of pixel pairs
        local y = luminance(r, g, b)
        local u = math.max(0, math.min(255, 128 + (b - y) * 113 // 200))
        local v = math.max(0, math.min(255, 128 + (r - y) * 179 // 250))
        if x % 2 == 0 then
            return string.char(y, u)
        else
            return string.char(y, v)
        end
    end
end

--------------------------------------------------------------------------------
-- raw frame of the pattern (rows of the pattern are built once and repeated)
--------------------------------------------------------------------------------
function M.raw(opts)
    local w, h, pattern = check(opts, "raw")
    local format = opts.format or "rgb565"
    if not M.formats[format] then
        error("camframe.raw: unknown pixel format: " .. tostring(format), 2)
    end

    local key = string.format("raw:%s:%s:%dx%d", format, pattern, w, h)
    if cache[key] then
        return cache[key]
    end

    local rows = {}      -- row of the image (the same rows are built once)
    local frame = {}

    for y = 0, h - 1 do
        -- rows of the patterns depend on the position of the row only
        local rkey
        if pattern == "bars" then
            rkey = (y >= (h * 3) // 4) and "grad" or "bars"
        elseif pattern == "gray" then
            rkey = "gray"
        elseif y == h // 2 then
            rkey = "cross"
        else
            rkey = (y % 32 == 0) and "line" or "normal"
        end

        local row = rows[rkey]
        if not row then
            local px = {}
            for x = 0, w - 1 do
                local r, g, b = M.pixel(pattern, x, y, w, h)
                px[x + 1] = pixel_bytes(format, r, g, b, x)
            end
            row = table.concat(px)
            rows[rkey] = row
        end

        frame[y + 1] = row
    end

    local data = table.concat(frame)
    cache[key] = data
    return data
end

--------------------------------------------------------------------------------
-- JPEG frame of the pattern (baseline, YCbCr 4:4:4, DC coefficients only)
--------------------------------------------------------------------------------

-- Huffman tables of the stream: DC tables of the JPEG specification (Annex K,
-- categories 0..11) and minimal AC tables: blocks have no AC coefficients, so
-- the tables contain only the EOB code (value 0x00, one bit)
local DC_LUM_BITS = { 0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0 }
local DC_LUM_VAL = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }
local DC_CHR_BITS = { 0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0 }
local DC_CHR_VAL = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }
local AC_LUM_BITS = { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }
local AC_LUM_VAL = { 0x00 }
local AC_CHR_BITS = { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }
local AC_CHR_VAL = { 0x00 }

-- code table of the Huffman table: code[value] = {code, length}
local function huffman_codes(bits, values)
    local codes, code, k = {}, 0, 1
    for len = 1, 16 do
        for _ = 1, bits[len] do
            local v = values[k]
            if v == nil then
                break
            end
            codes[v] = { code, len }
            code = code + 1
            k = k + 1
        end
        code = code << 1
    end
    return codes
end

local DC_LUM_CODES = huffman_codes(DC_LUM_BITS, DC_LUM_VAL)
local DC_CHR_CODES = huffman_codes(DC_CHR_BITS, DC_CHR_VAL)

-- EOB (end of block) code of the AC tables: value 0x00, one bit
local EOB_LUM = { 0, 1 }
local EOB_CHR = { 0, 1 }

local function bit_writer()
    local w = { out = {}, acc = 0, cnt = 0 }

    function w:put(code, len)
        for i = len - 1, 0, -1 do
            self.acc = (self.acc << 1) | ((code >> i) & 1)
            self.cnt = self.cnt + 1
            if self.cnt == 8 then
                local b = self.acc & 0xFF
                self.out[#self.out + 1] = string.char(b)
                if b == 0xFF then
                    self.out[#self.out + 1] = "\0" -- byte stuffing
                end
                self.acc, self.cnt = 0, 0
            end
        end
    end

    function w:flush()
        while self.cnt ~= 0 do
            self:put(1, 1) -- padding with ones
        end
    end

    function w:data()
        return table.concat(self.out)
    end

    return w
end

-- number of bits of the magnitude category and its value bits (JPEG DC coding)
local function magnitude(diff)
    local v = diff < 0 and -diff or diff
    local size = 0
    while v > 0 do
        size = size + 1
        v = v >> 1
    end
    local bits = diff < 0 and (diff + (1 << size) - 1) or diff
    return size, bits
end

local function marker(id, payload)
    return string.char(0xFF, id, ((#payload + 2) >> 8) & 0xFF, (#payload + 2) & 0xFF) .. payload
end

local function huffman_segment(class, id, bits, values)
    local t = { string.char((class << 4) | id) }
    for len = 1, 16 do
        t[#t + 1] = string.char(bits[len])
    end
    for _, v in ipairs(values) do
        t[#t + 1] = string.char(v)
    end
    return table.concat(t)
end

function M.jpeg(opts)
    local w, h, pattern = check(opts, "jpeg")
    local quant = opts.quant or 16
    if math.type(quant) ~= "integer" or quant < 1 or quant > 255 then
        error("camframe.jpeg: invalid quantization value: " .. tostring(quant), 2)
    end

    local key = string.format("jpeg:%s:%dx%d:%d", pattern, w, h, quant)
    if cache[key] then
        return cache[key]
    end

    -- header: SOI, APP0 (JFIF), DQT, SOF0, DHT, SOS
    local t = { string.char(0xFF, 0xD8) }

    t[#t + 1] = marker(0xE0, "JFIF\0\1\1\0\0\1\0\1\0\0")

    local qt = { "\0" }
    for _ = 1, 64 do
        qt[#qt + 1] = string.char(quant)
    end
    t[#t + 1] = marker(0xDB, table.concat(qt))

    local sof = { string.char(8, (h >> 8) & 0xFF, h & 0xFF, (w >> 8) & 0xFF, w & 0xFF, 3) }
    for c = 1, 3 do
        -- component id, sampling 1x1 (4:4:4), quantization table 0
        sof[#sof + 1] = string.char(c, 0x11, 0)
    end
    t[#t + 1] = marker(0xC0, table.concat(sof))

    t[#t + 1] = marker(0xC4, huffman_segment(0, 0, DC_LUM_BITS, DC_LUM_VAL))
    t[#t + 1] = marker(0xC4, huffman_segment(1, 0, AC_LUM_BITS, AC_LUM_VAL))
    t[#t + 1] = marker(0xC4, huffman_segment(0, 1, DC_CHR_BITS, DC_CHR_VAL))
    t[#t + 1] = marker(0xC4, huffman_segment(1, 1, AC_CHR_BITS, AC_CHR_VAL))

    t[#t + 1] = marker(0xDA, string.char(3, 1, 0x00, 2, 0x11, 3, 0x11, 0, 63, 0))

    -- entropy coded data: every block has one color (DC coefficient only)
    local bw = bit_writer()
    local pred = { 0, 0, 0 }
    local blocks_x = (w + 7) // 8
    local blocks_y = (h + 7) // 8

    for by = 0, blocks_y - 1 do
        for bx = 0, blocks_x - 1 do
            -- color of the block: pixel of its center (inside the image)
            local x = math.min(w - 1, bx * 8 + 4)
            local y = math.min(h - 1, by * 8 + 4)
            local r, g, b = M.pixel(pattern, x, y, w, h)

            local yy = luminance(r, g, b)
            local cb = math.max(0, math.min(255, 128 + (-43 * r - 85 * g + 128 * b) // 256))
            local cr = math.max(0, math.min(255, 128 + (128 * r - 107 * g - 21 * b) // 256))

            local value = { yy, cb, cr }

            for c = 1, 3 do
                -- DC coefficient of the block of one color: 8 * (value - 128)
                local dc = (8 * (value[c] - 128)) // quant
                local diff = dc - pred[c]
                pred[c] = dc

                local codes = (c == 1) and DC_LUM_CODES or DC_CHR_CODES
                local size, bits = magnitude(diff)
                local code = codes[size]
                bw:put(code[1], code[2])
                if size > 0 then
                    bw:put(bits, size)
                end

                -- end of block (AC coefficients are zero)
                local eob = (c == 1) and EOB_LUM or EOB_CHR
                bw:put(eob[1], eob[2])
            end
        end
    end

    bw:flush()
    t[#t + 1] = bw:data()
    t[#t + 1] = string.char(0xFF, 0xD9)

    local data = table.concat(t)
    cache[key] = data
    return data
end

return M
