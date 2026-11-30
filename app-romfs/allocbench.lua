-- Lua allocation benchmark: compare libc heap algorithms (os.clock: 1 ms resolution)
local function bench(name, f)
    collectgarbage("collect")
    local start = os.clock()
    f()
    print(string.format("%-8s %8.3f s %8.0f KiB", name, os.clock() - start, collectgarbage("count")))
end

-- many short-lived small tables, every 50th stays alive (fragmentation)
bench("tables", function()
    local keep = {}
    for i = 1, 200000 do
        local t = {i, i + 1}
        if i % 50 == 0 then keep[#keep + 1] = t end
    end
end)

-- strings of various sizes
bench("strings", function()
    local keep = {}
    for i = 1, 100000 do
        local s = "item " .. i .. string.rep("x", i % 64)
        if i % 50 == 0 then keep[#keep + 1] = s end
    end
end)

-- growing arrays (realloc)
bench("grow", function()
    for _ = 1, 200 do
        local t = {}
        for i = 1, 1000 do t[i] = i end
    end
end)
