-- Walks AstraUE's follow brain along the routes tests/walk_routes.py --plain wrote, with no game, and says where she
-- was twenty times a second, in metres: "route seed t player-x player-y her-x her-y puts". tests/walk_routes.py judges it.
--   lua tests/walk_routes.lua runners/unreal/AstraUE/Scripts/main.lua <routes.txt> <trace.txt> [seeds]
local path, routes_in, trace_out, seeds = arg[1], arg[2], arg[3], tonumber(arg[4] or 10)

local routes = {}
for line in io.lines(routes_in) do
    local what, n = line:match("^%s*(%a+)"), {}
    for v in line:gmatch("%s([-%d.]+)") do n[#n + 1] = tonumber(v) end
    if what == "route" then
        routes[#routes + 1] = { go = {}, walls = {} }
    elseif what == "go" then
        table.insert(routes[#routes].go, n)
    elseif what == "wall" then
        table.insert(routes[#routes].walls, { n[1] * 100, n[2] * 100, n[3] * 100, n[4] * 100 })
    end
end

-- The files the add-on writes for a game (her size, her star's place): none here.
local disk = io.open
io.open = function(name, mode)
    if name:find("astra-size-", 1, true) or name:find("astra-gather-", 1, true) then return nil end
    return disk(name, mode)
end
ASTRAUE_TEST = true
local M = dofile(path)
ASTRAUE_TEST = nil

--- The game's capsule sweep: is the way blocked by a wall, and how far along it.
local function sweep_of(walls)
    return function(x1, y1, x2, y2, radius)
        local r, first = radius or M.SWEEP_RADIUS, nil
        for _, w in ipairs(walls) do
            local t0, t1 = 0, 1
            for _, side in ipairs({ { x1, x2 - x1, w[1] - r, w[3] + r }, { y1, y2 - y1, w[2] - r, w[4] + r } }) do
                local from, d, lo, hi = side[1], side[2], side[3], side[4]
                if d == 0 then
                    if from <= lo or from >= hi then t1 = -1 end
                else
                    local a, b = (lo - from) / d, (hi - from) / d
                    t0, t1 = math.max(t0, math.min(a, b)), math.min(t1, math.max(a, b))
                end
            end
            if t0 <= t1 and (not first or t0 < first) then first = t0 end
        end
        if first then return true, first end
        return false
    end
end

local out = assert(disk(trace_out, "w"))
local dt = 1 / 60
for r, route in ipairs(routes) do
    local sweep = sweep_of(route.walls)
    for seed = 1, seeds do
        local her = { placed = false, x = 0, y = 0, z = 0, yaw = 0, rng = (seed * 2654435761) & 0xFFFFFFFF }
        local p = { x = 0, y = 0, z = 0, yaw = 0 }
        local t, frame, before = -1, 0, 0 -- a second to appear in, before the route
        local function step(vx, vy)
            p.x, p.y, t = p.x + vx * 100 * dt, p.y + vy * 100 * dt, t + dt
            if vx ~= 0 or vy ~= 0 then p.yaw = math.deg(math.atan(vy, vx)) end
            M.follow(her, p, dt, t + 2, function() return 0 end, sweep)
        end
        while t < 0 do step(0, 0) end
        before = her.puffs_in or 0
        for _, go in ipairs(route.go) do
            for _ = 1, math.floor(go[1] / dt + 0.5) do
                step(go[2], go[3])
                if frame % 3 == 0 then
                    out:write(string.format("%d %d %.3f %.3f %.3f %.3f %.3f %d\n", r - 1, seed, t, p.x / 100, p.y / 100, her.x / 100, her.y / 100, (her.puffs_in or 0) - before))
                end
                frame = frame + 1
            end
        end
    end
end
out:close()
