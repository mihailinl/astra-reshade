-- Tests of the AstraUE UE4SS mod without a game: its maths, its follow brain, and a whole frame against a stub of
-- UE4SS's Lua API (a fake PlayerController, camera manager and pawn), checking the pipe lines it writes.
--   lua tests/astraue_tests.lua runners/unreal/AstraUE/Scripts/main.lua [lines-out.txt]
-- lines-out.txt (optional) receives every line written, for tests/core_tests to parse with the add-on's parser.
local path, lines_out = arg[1], arg[2]
local failed, checks = 0, 0
local function check(ok, what)
    checks = checks + 1
    if not ok then
        failed = failed + 1
        io.stdout:write("FAIL " .. what .. "\n")
    end
end
local function near(a, b, eps) return math.abs(a - b) <= (eps or 1e-4) end

-- The files the add-on writes her star's place and her size into: no test makes them on this disk but those that read them back.
local disk_open, gather_open, size_open = io.open, nil, nil
io.open = function(name, mode)
    if name:find("astra-size-", 1, true) then
        if size_open then return size_open(name, mode) end
        return nil
    end
    if name:find("astra-gather-", 1, true) then
        if gather_open then return gather_open(name, mode) end
        return nil
    end
    return disk_open(name, mode)
end

-------------------------------------------------------------------------------- the maths
ASTRAUE_TEST = true
local M = dofile(path)
ASTRAUE_TEST = nil

do
    local x, y, z = M.to_gl(100, 200, 300)
    check(near(x, 1) and near(y, 3) and near(z, 2), "to_gl swaps y/z and scales cm -> m")
    local fx, fy, fz, ux, uy, uz = M.rotator_axes(0, 0, 0)
    check(near(fx, 1) and near(fy, 0) and near(fz, 0) and near(ux, 0) and near(uy, 0) and near(uz, 1), "identity rotator: forward +X, up +Z")
    fx, fy, fz = M.rotator_axes(0, 90, 0)
    check(near(fx, 0) and near(fy, 1) and near(fz, 0), "yaw 90 looks along +Y (to the right)")
    fx, fy, fz, ux, uy, uz = M.rotator_axes(90, 0, 0)
    check(near(fx, 0) and near(fz, 1) and near(ux, -1) and near(uz, 0), "pitch 90 looks up, up turns to -X")
    fx, fy, fz, ux, uy, uz = M.rotator_axes(0, 0, 90)
    check(near(ux, 0) and near(uy, 1) and near(uz, 0), "roll 90 tilts up to +Y")
    -- a right-handed glTF basis: right = forward x up must be UE's +Y (the camera's right) mapped to glTF
    fx, fy, fz, ux, uy, uz = M.rotator_axes(10, 30, 5)
    local gfx, gfy, gfz = M.dir_to_gl(fx, fy, fz)
    local gux, guy, guz = M.dir_to_gl(ux, uy, uz)
    local rx, ry, rz = gfy * guz - gfz * guy, gfz * gux - gfx * guz, gfx * guy - gfy * gux
    -- UE's right axis (FRotationMatrix Y) for the same rotator
    local p, yw, r = math.rad(10), math.rad(30), math.rad(5)
    local SP, CP, SY, CY, SR, CR = math.sin(p), math.cos(p), math.sin(yw), math.cos(yw), math.sin(r), math.cos(r)
    local ex, ey, ez = M.dir_to_gl(SR * SP * CY - CR * SY, SR * SP * SY + CR * CY, -SR * CP)
    check(near(rx, ex) and near(ry, ey) and near(rz, ez), "glTF forward x up = the camera's right: no mirror")
    check(near(M.turn(170, -170, 5), 175) and near(M.turn(10, 20, 100), 20) and near(M.turn(-170, 170, 5), -175), "turn goes the short way")
end

do
    local line = M.camera_line(77, { X = 12345.6, Y = -200, Z = 150 }, { Pitch = -10, Yaw = 45, Roll = 0 }, 90, true, 0, 10)
    local f = {}
    for w in line:gmatch("%S+") do f[#f + 1] = w end
    check(#f == 15 and f[1] == "C" and f[2] == "77", "camera line: 15 fields, the frame")
    check(near(tonumber(f[3]), 123.456) and near(tonumber(f[4]), 1.5) and near(tonumber(f[5]), -2), "camera line: position in glTF metres")
    check(f[13] == "h" and near(tonumber(f[15]), 0.1), "camera line: horizontal fov, near 10 cm = 0.1 m")
    check(line:sub(-1) == "\n", "camera line ends the line")
    line = M.camera_line(77, { X = 0, Y = 0, Z = 0 }, { Pitch = 0, Yaw = 0, Roll = 0 }, 90, true, 0, 10, nil, 12.5)
    check(line:match("0%.1000 0 12%.50000\n$") ~= nil, "camera line with the game's clock: no far plane, then the clock")
end

-------------------------------------------------------------------------------- the follow brain
-- Astra's companion brain (runners/redengine/common/follow.hpp, the Unity foundation's Follower.cs) in UE centimetres.
-- Her following in every game is this brain, not a spot 1.4 m behind him that turned with his
-- body; her running natural (no sprint from a stand); her teleport in a puff of smoke where she vanishes and appears.
local function fresh_her() return { placed = false, x = 0, y = 0, z = 0, yaw = 0 } end
local function dist(her, p) return math.sqrt((her.x - p.x) ^ 2 + (her.y - p.y) ^ 2) end
local function adiff(a, b) return math.abs((a - b + 540) % 360 - 180) end
--- Runs fn with her strolls off (M.ROAM_RADIUS 0): a test of what she does while he stands, strolls aside.
local function no_roam(fn)
    local r = M.ROAM_RADIUS
    M.ROAM_RADIUS = 0
    local ok, err = pcall(fn)
    M.ROAM_RADIUS = r
    if not ok then error(err, 0) end
end
--- UE's right axis for a yaw (FRotationMatrix's Y with no pitch or roll), spelled here, not borrowed from main.lua.
local function ue_right(yaw) return -math.sin(math.rad(yaw)), math.cos(math.rad(yaw)) end

do
    -- the first time she is put near him, in her puff: in front of him at his RIGHT, 40 degrees off where he looks, 2.55 m
    -- (a first-person player sees her arrive), facing him
    local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
    M.follow(her, p, 1 / 60)
    local rx, ry = ue_right(0)
    check(her.placed and (her.x - p.x) * rx + (her.y - p.y) * ry > 100, string.format("she appears at his right - UE's right axis, +Y for yaw 0 (%.0f, %.0f)", her.x, her.y))
    check(near(her.x, M.APPEAR_AHEAD) and near(her.y, M.APPEAR_SIDE) and near(math.deg(math.atan(her.y, her.x)), 29.5, 0.5) and near(dist(her, p), 333, 1),
        "she appears in front of him at a side: 40 degrees off his look, 2.55 m")
    check(her.puffs_in == 1 and her.puffs_out == 0 and her.puffs_done == 0, "she appears in a puff (teleport_in; no teleport_out: she was nowhere)")
    check(adiff(her.yaw, math.deg(math.atan(p.y - her.y, p.x - her.x))) < 0.01, "she appears facing him")
    -- UE is left-handed: he looks along +Y (yaw 90), his right is -X
    local her2, p2 = fresh_her(), { x = 1000, y = 0, z = 0, yaw = 90, vx = 0, vy = 0, falling = false }
    M.follow(her2, p2, 1 / 60)
    rx, ry = ue_right(90)
    check(near(her2.x, 1000 - M.APPEAR_SIDE) and near(her2.y, M.APPEAR_AHEAD) and (her2.x - p2.x) * rx + (her2.y - p2.y) * ry > 100,
        string.format("he looks along +Y: she appears at his right, -X (%.0f, %.0f)", her2.x, her2.y))
    -- the puff in is let go PUFF_DONE later
    for _ = 1, math.ceil(M.PUFF_DONE * 60) + 1 do M.follow(her, p, 1 / 60) end
    check(her.puffs_done == 1 and her.puffs_out == 0, "her first puff is let go (teleport_done) PUFF_DONE later")
end

do
    -- he walks along +X at 150 cm/s for 20 s: she comes along BESIDE him on his right, a little ahead or a little behind
    -- - never in his back - never nearer than KEEP, at his pace
    local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 150, vy = 0, falling = false }
    M.follow(her, p, 1 / 60)
    local closest, lo_ang, hi_ang, lo_side, sum, n, stops = math.huge, 180, -180, math.huge, 0, 0, 0
    local rx, ry = ue_right(0)
    for i = 1, 20 * 60 do
        p.x = p.x + 150 / 60
        M.follow(her, p, 1 / 60)
        closest = math.min(closest, dist(her, p))
        if i > 10 * 60 then
            local a = math.deg(math.atan(her.y - p.y, her.x - p.x)) -- off his heading: 0 ahead, 90 at his right, 180 behind
            lo_ang, hi_ang = math.min(lo_ang, a), math.max(hi_ang, a)
            lo_side = math.min(lo_side, (her.x - p.x) * rx + (her.y - p.y) * ry)
            sum, n = sum + her.speed, n + 1
            if her.speed < 0.75 then stops = stops + 1 end
        end
    end
    check(closest >= M.KEEP - 1, string.format("walking with him: never nearer than KEEP (closest %.0f cm)", closest))
    check(lo_side > M.KEEP * 0.7, string.format("walking with him: on his right, the side she appeared on (%.0f cm to his right at least)", lo_side))
    check(lo_ang >= 40 and hi_ang <= 125, string.format("walking with him: beside him, never in his back (%.0f..%.0f degrees off his heading)", lo_ang, hi_ang))
    check(near(sum / n, 1.5, 0.15) and stops == 0, string.format("walking with him: at his pace, no stop-and-go (%.2f m/s on average, %d slow frames)", sum / n, stops))
    -- he turns round and walks back along -X: she ends up beside him again (on the side she is now on), not behind him
    p.yaw = 180
    for i = 1, 15 * 60 do
        p.x = p.x - 150 / 60
        M.follow(her, p, 1 / 60)
    end
    local a = math.abs(math.deg(math.atan(her.y - p.y, -(her.x - p.x))))
    check(a >= 40 and a <= 125 and dist(her, p) >= M.KEEP - 1, string.format("he turns round: beside him again (%.0f degrees off his heading, %.0f cm)", a, dist(her, p)))
end

do
    -- her GAIT: left behind, she gathers speed smoothly, no dash. He runs off at 350 cm/s from a stand - she speeds up at most ACCEL_TOP,
    -- the change ramping in, never past her run, and is beside him in the end
    local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
    M.follow(her, p, 1 / 60)
    for _ = 1, 60 do M.follow(her, p, 1 / 60) end
    local worst_acc, worst_jerk, fastest, last_v, last_a, at_07 = 0, 0, 0, her.v, 0, nil
    local set_off
    for i = 1, 12 * 60 do
        p.x = p.x + 350 / 60
        M.follow(her, p, 1 / 60)
        local a = (her.v - last_v) * 60
        worst_acc = math.max(worst_acc, a)
        if a > 0 then worst_jerk = math.max(worst_jerk, (a - last_a) * 60) end
        fastest = math.max(fastest, her.v)
        if set_off == nil and her.v > 0 then set_off = i end
        if set_off and i == set_off + 42 then at_07 = her.v end
        last_v, last_a = her.v, a
    end
    check(worst_acc <= M.ACCEL_TOP + 1e-6, string.format("sprint after him: she speeds up at most ACCEL_TOP (%.0f cm/s^2)", worst_acc))
    check(worst_jerk <= M.JERK_UP + 1e-3, string.format("sprint after him: her speeding up comes in gently, at most JERK_UP (%.0f cm/s^3)", worst_jerk))
    check(at_07 ~= nil and at_07 <= 0.7 * M.ACCEL_TOP, string.format("sprint after him: 0.7 s after she sets off she is not running yet (%.0f cm/s; Unity's old law: 700)", at_07 or -1))
    check(fastest <= M.RUN_TOP + 1e-6, string.format("sprint after him: never past her run (fastest %.0f cm/s)", fastest))
    check(dist(her, p) < 350, string.format("sprint after him: beside him in the end (%.0f cm)", dist(her, p)))

    -- he stops dead: she slows at most BRAKE, comes to a stand near him (not in him) and turns to him (strolls aside)
    local worst_brake = 0
    last_v = her.v
    no_roam(function()
        for _ = 1, 6 * 60 do
            M.follow(her, p, 1 / 60)
            worst_brake = math.max(worst_brake, (last_v - her.v) * 60)
            last_v = her.v
        end
    end)
    check(worst_brake <= M.BRAKE + 1e-6, string.format("he stops: she slows at most BRAKE (%.0f cm/s^2)", worst_brake))
    check(her.speed == 0 and her.mode == "idle" and dist(her, p) >= M.KEEP - 1, string.format("he stops: she stands near him (%s, %.0f cm)", her.mode, dist(her, p)))
    check(adiff(her.yaw, math.deg(math.atan(p.y - her.y, p.x - her.x))) <= 12, "he stops: she turns to him")

    -- a vehicle at 900 cm/s: she runs at her fastest, never more
    local fastest2 = 0
    p.vx = 900
    for _ = 1, 10 * 60 do
        p.x = p.x + 900 / 60
        M.follow(her, p, 1 / 60)
        fastest2 = math.max(fastest2, her.v)
    end
    check(fastest2 <= M.RUN_TOP + 1e-6 and fastest2 > M.RUN_TOP - 1, string.format("a vehicle: she runs at her fastest (%.0f cm/s)", fastest2))
end

do
    -- M.gait alone: toward 400 cm/s ahead, then a stop, then a right angle at speed
    local s = { v = 0, acc = 0, heading = 0, yaw = 0 }
    local worst_up, worst_down, over = 0, 0, 0
    for _ = 1, 6 * 60 do
        local v0 = s.v
        M.gait(s, 400, 0, 1 / 60)
        worst_up, over = math.max(worst_up, (s.v - v0) * 60), math.max(over, s.v - 400)
    end
    check(worst_up <= M.ACCEL_TOP + 1e-6 and over <= 1e-9 and near(s.v, 400, 0.5), string.format("gait: up at most ACCEL_TOP, never past the speed she wants (%.0f cm/s^2, %.1f)", worst_up, s.v))
    local stood
    for i = 1, 4 * 60 do
        local v0 = s.v
        M.gait(s, 0, 0, 1 / 60)
        worst_down = math.max(worst_down, (v0 - s.v) * 60)
        if stood == nil and s.v == 0 then stood = i / 60 end
    end
    -- (the ramp's exponential tail - SPEED_TAU - ends at STOP_SNAP: without it she still crept 0.65 cm/s 4 s after the
    -- stop, never standing)
    local tail = M.SPEED_TAU * math.log(400 / M.STOP_SNAP) + 0.5
    check(worst_down <= M.BRAKE + 1e-6 and stood ~= nil and stood < tail, string.format("gait: down at most BRAKE, to a stand (%.0f cm/s^2, stands after %s s, by %.1f)", worst_down, tostring(stood), tail))
    s = { v = 400, acc = 0, heading = 0, yaw = 0 }
    local worst_turn = 0
    for _ = 1, 120 do
        local h0, v0 = s.heading, s.v
        M.gait(s, 0, 400, 1 / 60)
        worst_turn = math.max(worst_turn, math.abs(s.heading - h0) * 60 / math.min(M.TURN_MAX, M.LATERAL / math.max(v0, 0.1)))
    end
    check(worst_turn <= 1 + 1e-9 and near(s.heading, math.pi / 2, 1e-6), string.format("gait: a turn at speed is an arc, at most LATERAL / speed (%.2f of it)", worst_turn))
end

do
    -- he stands and turns his view round: she stays where she is and keeps facing him (his body turning with a
    -- first-person view moves nothing of hers); strolls aside
    no_roam(function()
        local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
        M.follow(her, p, 1 / 60)
        for _ = 1, 120 do M.follow(her, p, 1 / 60) end
        local hx, hy, hyaw = her.x, her.y, her.yaw
        for i = 1, 240 do
            p.yaw = i * 1.5
            M.follow(her, p, 1 / 60)
        end
        for _ = 1, 60 do M.follow(her, p, 1 / 60) end
        check(near(her.x, hx, 1e-6) and near(her.y, hy, 1e-6), "he turns round on the spot: she stays where she is")
        check(adiff(her.yaw, hyaw) < 1 and adiff(her.yaw, math.deg(math.atan(p.y - her.y, p.x - her.x))) < 3, "he turns round on the spot: she keeps facing him, no spin")
    end)
end

do
    -- far from him while he stands (past her leash): she walks up along her own bearing - at most WALK_UP_TOP, a jog,
    -- never a sprint - and stops about where she would walk beside him; a view turn then leaves her be
    no_roam(function()
        local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
        M.follow(her, p, 1 / 60)
        her.x, her.y, her.yaw, her.heading = 0, -900, 90, math.rad(90) -- facing him (she sets off the way she faces)
        local fastest = 0
        for _ = 1, 8 * 60 do
            M.follow(her, p, 1 / 60)
            fastest = math.max(fastest, her.v)
        end
        local d = dist(her, p)
        check(fastest <= M.WALK_UP_TOP + 1e-6 and fastest > M.WALK_UP, string.format("far while he stands: she walks up, never a run (fastest %.0f cm/s)", fastest))
        check(near(her.x, 0, 1) and her.y < 0 and d >= M.KEEP and d <= (M.KEEP + (M.FOLLOW_START - M.KEEP) * 0.7) + 50 + 5 and her.speed == 0,
            string.format("far while he stands: she stops on her own bearing, beside-walking distance from him (%.0f cm, at %.0f/%.0f)", d, her.x, her.y))
        local cx, cy = her.x, her.y
        for i = 1, 120 do
            p.yaw = -3 * i
            M.follow(her, p, 1 / 60)
        end
        check(near(her.x, cx, 1e-6) and near(her.y, cy, 1e-6), "back near him, then a view turn: she stays")
    end)
end

do
    -- her personal space: inside KEEP she never takes a step toward him, whatever she is doing - she stands about,
    -- strolls, or he walks into her (a slow walk toward her, a jittery 36-66 cm/s)
    local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
    M.follow(her, p, 1 / 60)
    her.x, her.y = 60, 10 -- right in front of his face
    local worst = 0
    local function step()
        local x0, y0 = her.x, her.y
        local d0 = math.sqrt((x0 - p.x) ^ 2 + (y0 - p.y) ^ 2)
        M.follow(her, p, 1 / 60)
        if d0 < M.KEEP and d0 > 1e-3 then
            worst = math.max(worst, ((her.x - x0) * (p.x - x0) + (her.y - y0) * (p.y - y0)) / d0)
        end
    end
    for _ = 1, 30 * 60 do step() end
    check(worst <= 1e-9, string.format("inside KEEP she never steps toward him, standing about or strolling (worst %.4f cm)", worst))
    her.x, her.y = 600, 30
    -- (a halt, or the end of a turn, may carry her SPACE_GIVE into it: deeper than that no step is toward him)
    local deep, bad = M.KEEP - M.SPACE_GIVE, 0
    for seed = 1, 40 do
        her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
        her.rng = seed * 7919
        M.follow(her, p, 1 / 60)
        her.x, her.y = 600, 30
        for i = 1, 20 * 60 do
            p.x = p.x + (51 + 15 * math.sin(i * 0.7)) / 60
            local x0, y0 = her.x, her.y
            local d0 = math.sqrt((x0 - p.x) ^ 2 + (y0 - p.y) ^ 2)
            M.follow(her, p, 1 / 60)
            if d0 < deep and d0 > 1e-3 and (her.x - x0) * (p.x - x0) + (her.y - y0) * (p.y - y0) > 1e-6 then bad = bad + 1 end
        end
    end
    check(bad == 0, string.format("he walks into her: well inside KEEP she never steps toward him (%d steps)", bad))
end

do
    -- he stands: she mostly stands too. Every stroll has a pace of its own within the range, and she stands
    -- STAND_MIN to STAND_MAX between two of them, at her own size and beside a player of 2.26
    for _, size in ipairs({ 1, 2.26 }) do
        local rest, walking, all, slow, fast, short, long = M.REST, 0, 0, math.huge, 0, math.huge, 0
        M.REST = false
        for seed = 1, 6 do
            local her = fresh_her()
            local p = { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false, half_height = M.REF_HALF_HEIGHT * size }
            her.rng = seed * 7919
            local ended
            for i = 1, 300 * 60 do
                local was = her.mode
                M.follow(her, p, 1 / 60, i / 60)
                all, walking = all + 1, walking + (her.mode == "roam" and 1 or 0)
                if was ~= "roam" and her.mode == "roam" then
                    slow, fast = math.min(slow, her.roam_speed / size), math.max(fast, her.roam_speed / size)
                    if ended then short, long = math.min(short, (i - ended) / 60), math.max(long, (i - ended) / 60) end
                elseif was == "roam" and her.mode ~= "roam" then ended = i end
            end
        end
        M.REST = rest
        check(slow >= 90 - 0.5 and fast <= 110 + 0.5 and fast - slow > 12, string.format("strolls at %.2f: paces of %.0f to %.0f cm/s times her size", size, slow, fast))
        check(short >= M.STAND_MIN - 0.1 and long <= M.STAND_MAX + 3, string.format("strolls at %.2f: she stands %.1f to %.1f s between two", size, short, long))
        check(walking / all < 0.3, string.format("strolls at %.2f: she walks %.0f %% of the time he stands", size, 100 * walking / all))
    end
end

do
    -- he stands for three minutes: she strolls now and then (more often where he looks), never further than her leash, never
    -- nearer than KEEP, at a stroll's pace - and turns back to him in between
    local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
    M.follow(her, p, 1 / 60)
    local strolls, last, closest, furthest, fastest, faced = 0, "idle", math.huge, 0, 0, 0
    for _ = 1, 180 * 60 do
        M.follow(her, p, 1 / 60)
        if her.mode == "roam" and last ~= "roam" then strolls = strolls + 1 end
        last = her.mode
        closest, furthest, fastest = math.min(closest, dist(her, p)), math.max(furthest, dist(her, p)), math.max(fastest, her.speed)
        if her.mode == "idle" and adiff(her.yaw, math.deg(math.atan(p.y - her.y, p.x - her.x))) < 3 then faced = faced + 1 end
    end
    check(strolls >= 3, string.format("he stands: she strolls now and then (%d strolls in three minutes)", strolls))
    check(closest >= M.KEEP - 1 and furthest <= M.ROAM_RADIUS + 1, string.format("he stands: her strolls stay between KEEP and ROAM_RADIUS (%.0f..%.0f cm)", closest, furthest))
    check(fastest <= 1.9 + 1e-6, string.format("he stands: she strolls, never runs (fastest %.2f m/s)", fastest))
    check(faced > 60 * 60, string.format("he stands: between strolls she faces him (%.0f s of three minutes)", faced / 60))
end

do
    -- a stroll whose end is BEHIND her (she faces him, it lies the other way): she turns on the spot and goes - her heading
    -- was taken from her facing again every frame she meant to go, and 7 strolls of 60 never started - and
    -- she stops at its end, not past it (she still walked ~70 cm/s where a stroll ended and ran 30-50 cm on)
    local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
    M.follow(her, p, 1 / 60)
    her.x, her.y, her.yaw, her.heading, her.v, her.acc = 250, 0, 180, math.pi, 0, 0
    her.mode, her.roam_x, her.roam_y, her.roam_speed, her.roam_left = "roam", 450, 0, 150, 10
    local furthest = 0
    for _ = 1, 6 * 60 do
        M.follow(her, p, 1 / 60)
        furthest = math.max(furthest, her.x)
    end
    check(her.mode ~= "roam" and near(her.x, 450, 35) and furthest <= 450 + 5,
        string.format("a stroll behind her: she turns, goes, and stops at its end (at %.0f, furthest %.0f, %s)", her.x, furthest, her.mode))
end

do
    -- he ran off and stands: within the teleport's 30 m (times a big player's size) she comes to him on foot, no puff and
    -- no star, the same in every game; past it she is put near him
    local function he_stands(gap, size)
        local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false, half_height = M.REF_HALF_HEIGHT * size }
        M.follow(her, p, 1 / 60)
        for _ = 1, math.ceil(M.PUFF_DONE * 60) + 1 do M.follow(her, p, 1 / 60) end
        her.x, her.y, her.mode = p.x - gap, 0, "follow"
        local out0, near_at, fastest = her.puffs_out, nil, 0
        for i = 1, 20 * 60 do
            M.follow(her, p, 1 / 60)
            fastest = math.max(fastest, her.v)
            if near_at == nil and dist(her, p) < M.FOLLOW_START * size then near_at = i / 60 end
        end
        return her.puffs_out - out0, near_at or math.huge, fastest
    end
    for _, c in ipairs({ { 600, 1 }, { 1500, 1 }, { 2900, 1 }, { 2600, 2.26 }, { 6500, 2.26 } }) do
        local puffs, at, fastest = he_stands(c[1], c[2])
        check(puffs == 0 and at < 14 and fastest <= M.WALK_UP_FAR_TOP * c[2] + 1,
            string.format("%.0f m behind when he stands (his size %.2f): she comes on foot, no puff (%d), beside him after %.1f s, %.1f m/s at most",
                c[1] / 100, c[2], puffs, at, fastest / 100))
    end
    check(he_stands(3100, 1) == 1 and he_stands(7000, 2.26) == 1, "past the teleport's distance she is put near him")
end

do
    -- he goes faster than she can come (a big player's run): three quarters of the teleport's distance behind her place
    -- for FAR_SECONDS without closing in, she is put near him; behind a walker she catches, no puff
    local function walk_with_her_behind(pace, gap, secs, size)
        local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = pace, vy = 0, falling = false,
            half_height = M.REF_HALF_HEIGHT * (size or 1) }
        M.follow(her, p, 1 / 60)
        for _ = 1, 600 do -- at his pace first (her top, when she cannot match it)
            p.x = p.x + pace / 60
            M.follow(her, p, 1 / 60)
        end
        her.x, her.y, her.mode = p.x - gap, her.y, "follow"
        local out0, at, said = her.puffs_out, nil, nil
        for i = 1, secs * 60 do
            p.x = p.x + pace / 60
            M.follow(her, p, 1 / 60)
            if at == nil and her.puffs_out > out0 then at, said = i / 60, her.put_said end
        end
        return her.puffs_out - out0, at, said
    end
    local edge = M.TELEPORT * 2.26 * M.FAR_WALKING
    local puffs, at, said = walk_with_her_behind(1250, edge + 100, 8, 2.26)
    check(said ~= nil and said:find("(b: ", 1, true) ~= nil and said:find("closing", 1, true) ~= nil,
        "the puff says rule b and her closing speed: " .. tostring(said))
    check(puffs == 1 and at ~= nil and at >= M.FAR_SECONDS - 0.1 and at < M.FAR_SECONDS + 1,
        string.format("a 12.5 m/s run beside a 2.26 player she cannot match, %.0f m behind: one puff near him after %s s",
            (edge + 100) / 100, at and string.format("%.1f", at) or "-"))
    check(edge >= 5000 and edge < M.TELEPORT * 2.26, string.format("... and the rule waits until she is %.1f m behind her place: over 50, under the teleport's", edge / 100))
    puffs = walk_with_her_behind(1250, edge - 1000, 5, 2.26)
    check(puffs == 0, "behind the same run, 10 m short of that: no puff within 5 s")
    puffs = walk_with_her_behind(300, 900, 10)
    check(puffs == 0, "a walker she catches up with, 9 m behind: no puff")
end

do
    -- behind a big player (Astroneer: his walk 7.8 m/s, his size 2.25) she may go above him by as much more as he is
    -- bigger: 15 m behind she closed at 0.6 m/s with a standard + 100; behind a standard player nothing changes
    local function chase(pace, gap, secs, size)
        local half = M.REF_HALF_HEIGHT * size
        local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = pace, vy = 0, falling = false, half_height = half }
        M.follow(her, p, 1 / 60)
        for _ = 1, 600 do -- walking beside him a while first, at his pace
            p.x = p.x + pace / 60
            M.follow(her, p, 1 / 60)
        end
        her.x = her.x - gap -- then left this much further behind
        local from, top, out0 = p.x - her.x, 0, her.puffs_out
        for _ = 1, secs * 60 do
            p.x = p.x + pace / 60
            M.follow(her, p, 1 / 60)
            top = math.max(top, math.sqrt(her.vx ^ 2 + her.vy ^ 2))
        end
        return from - (p.x - her.x), top, her.puffs_out - out0
    end
    local closed, top, puffs = chase(782, 1000, 3, 2.25)
    check(closed > 400 and puffs == 0, string.format("10 m further behind a big player's 7.8 m/s walk: %.1f m closed in 3 s, no puff (a standard + 100 closes under 3)", closed / 100))
    check(top <= M.RUN_TOP * 2.25 + 1, string.format("... never past her run beside a big player (%.0f cm/s)", top))
    closed, top = chase(400, 1000, 3, 1)
    check(top <= M.RUN_TOP + 1, string.format("10 m behind a standard 4 m/s runner she keeps to her run (%.0f cm/s)", top))
    -- beside a big player her run is held to RUN_TOP times her size: behind a big player's 13.3 m/s run she runs at most that
    -- and falls behind (later put near him), never sprints after him; beside a standard player nothing changes
    local _, top133 = chase(1330, 0, 8, 2.26)
    check(top133 <= M.RUN_TOP * 2.26 + 1 and top133 >= M.RUN_TOP * 2.26 - 50,
        string.format("behind a 2.26 player's 13.3 m/s run she runs at her natural top, %.0f cm/s (%.0f)", top133, M.RUN_TOP * 2.26))
    local _, top8 = chase(800, 1000, 4, 1)
    check(top8 <= M.RUN_TOP + 1 and top8 >= M.RUN_TOP - 5, string.format("behind a standard 8 m/s runner she runs at her fastest (%.0f cm/s)", top8))
    -- beside a walker, out of step with him by a little, she jogs: no run to catch him up
    _, top = chase(300, 200, 6, 1)
    check(top <= M.JOG + 1 and top > 300, string.format("2 m further behind a 3 m/s walk she jogs (%.0f cm/s)", top))
    -- a minute's straight run in the open: at 5 m/s she stays with him, never in a puff; at 6 she seldom is
    for _, c in ipairs({ { 500, 0 }, { 600, 2 } }) do
        local her, p, now = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }, 0
        for _ = 1, 120 do now = now + 1 / 60 M.follow(her, p, 1 / 60, now) end
        local out = her.puffs_out
        for _ = 1, 3600 do
            now, p.x = now + 1 / 60, p.x + c[1] / 60
            M.follow(her, p, 1 / 60, now)
        end
        check(her.puffs_out - out <= c[2], string.format("a minute behind a %d cm/s run: %d puffs", c[1], her.puffs_out - out))
    end
    -- he runs at 6 m/s for 8 s and stands 5, again and again: she jogs up to him each time, no puff
    do
        local her, p, now = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }, 0
        for _ = 1, 120 do now = now + 1 / 60 M.follow(her, p, 1 / 60, now) end
        local out = her.puffs_out
        for i = 1, 130 * 60 do
            now = now + 1 / 60
            if i / 60 % 13 < 8 then p.x = p.x + 600 / 60 end
            M.follow(her, p, 1 / 60, now)
        end
        check(her.puffs_out == out, string.format("he runs and stops, ten times over: %d puffs", her.puffs_out - out))
    end
end

do
    -- HER HALT at him. She comes along behind him, he stops dead (or turns back at her): she stands at the edge of his
    -- personal space, at most SPACE_GIVE inside it, slowing as a person does - never stopped in one frame, never a
    -- creep to it - beside a big player the same, times his size
    local function halt(size, pace, gap, turns_back)
        local big, dt = math.max(1, size), 1 / 60
        local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = pace, vy = 0, falling = false, half_height = M.REF_HALF_HEIGHT * size }
        M.follow(her, p, dt)
        for _ = 1, 480 do p.x = p.x + pace * dt M.follow(her, p, dt) end
        her.x, her.y, her.mode = p.x - gap * size, p.y, "follow" -- straight behind him, her stride still on
        local run = turns_back and -150 * size or 0
        local hardest, closest, last, creep = 0, 1e9, her.v, 0
        for i = 1, 8 * 60 do
            if i <= 60 then p.x = p.x + run * dt end
            M.follow(her, p, dt)
            hardest = math.max(hardest, (last - her.v) / dt)
            closest = math.min(closest, dist(her, p))
            if her.mode == "idle" and her.v > 0 and her.v < 15 * big then creep = creep + 1 end
            last = her.v
        end
        return hardest / big, closest / size, dist(her, p) / size, creep, her
    end
    no_roam(function()
        for _, c in ipairs({ { 1, 300, 260 }, { 1, 300, 500 }, { 1, 500, 400 }, { 1, 500, 700 }, { 2.26, 780, 400 }, { 2.26, 1300, 800 } }) do
            local hardest, closest, stands, creep, her = halt(c[1], c[2], c[3])
            local at = string.format("size %.2f, %d cm/s, %d cm behind when he stops:", c[1], c[2], c[3])
            check(hardest <= M.HARD_BRAKE + 1, string.format("%s she brakes as a person (%.0f cm/s^2)", at, hardest))
            check(closest >= M.KEEP - M.SPACE_GIVE - 1, string.format("%s never deep in his personal space (%.0f cm)", at, closest))
            check(her.v == 0 and stands <= M.FOLLOW_START, string.format("%s she stands by him (%.0f cm)", at, stands))
            check(creep <= 12, string.format("%s no creep at the end of it (%d frames)", at, creep))
        end
        -- he comes at her himself, into the space she keeps: she stands, no dash off
        local _, _, stands, _, her = halt(1, 300, 350, true)
        check(her.v == 0 and stands <= M.FOLLOW_START, string.format("he turns back at her: she stands by him (%.0f cm)", stands))
    end)
end

do
    -- HER PACES ABOUT HIM WHO STANDS go by her size alone: a giant's beside a giant (2.26 of her own size) are 2.0 to 2.5
    -- m/s strolling and 1.2 to 3.8 walking up, and every other size's are the same of her own metres
    local giant = 2.26
    check(near(M.STROLL_SLOWEST * giant, 203, 8) and near(M.STROLL_FASTEST * giant, 249, 8), "a giant's strolls: 2.0 to 2.5 m/s")
    check(near(M.walk_up(50, giant), 122, 8) and near(M.walk_up(300, giant), 190, 8) and near(M.walk_up(600 * giant, giant), 384, 1), "a giant walks up at 1.2 to 3.8 m/s")
    check(near(M.walk_up(600, 1), 170, 1e-6) and near(M.walk_up(900, 1), 275, 1e-6) and near(M.walk_up(3000, 1), 380, 1e-6),
        "far behind she jogs up, and walks the last six of her metres")
    local worst, slower = 0, 0
    for _, size in ipairs({ 0.5, 1, 1.1, 1.64, giant }) do
        for left = 0, 1200, 25 do
            worst = math.max(worst, math.abs(M.walk_up(left * size, size) / size - M.walk_up(left, 1)))
            slower = math.max(slower, M.walk_up(left, size) - M.walk_up(left + 25, size))
        end
    end
    check(worst < 1e-6 and slower <= 0, string.format("walking up goes by her size (%.3f cm/s off), never slower for being further", worst))
    -- and in the brain itself: her strolls beside players of three sizes, each reached before its time is up
    for _, size in ipairs({ 0.6, 1, giant }) do
        local her, p, now = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false,
            half_height = M.REF_HALF_HEIGHT * size }, 0
        local rest, n, short, slow, fast, last = M.REST, 0, 0, 1e9, 0, nil
        M.REST = false
        for _ = 1, 600 * 60 do
            now = now + 1 / 60
            local mode, x, y = her.mode, her.roam_x, her.roam_y
            M.follow(her, p, 1 / 60, now)
            if her.mode == "roam" and mode ~= "roam" then
                n, slow, fast = n + 1, math.min(slow, her.roam_speed), math.max(fast, her.roam_speed)
            elseif mode == "roam" and her.mode ~= "roam" and math.sqrt((her.x - x) ^ 2 + (her.y - y) ^ 2) > 60 * math.max(1, size) then
                short = short + 1
            end
        end
        M.REST = rest
        check(n > 20 and short == 0 and slow >= M.STROLL_SLOWEST * her.scale - 1e-6 and fast <= M.STROLL_FASTEST * her.scale + 1e-6,
            string.format("size %.2f: %d strolls, %.0f to %.0f cm/s, %d cut short", her.scale, n, slow, fast, short))
    end
    -- the slowest stroll straight into a wall ends soon at half her size too: she does not step on the spot at it until
    -- the stroll's time is out
    for _, size in ipairs({ 0.5, 1 }) do
        local her, p, now = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false,
            half_height = M.REF_HALF_HEIGHT * size }, 0
        local fastest, rest = M.STROLL_FASTEST, M.REST
        M.STROLL_FASTEST, M.REST = M.STROLL_SLOWEST, false
        local wall, since, n, longest = nil, 0, 0, 0
        -- (an endless wall across her way; a step along it or off it is free)
        local function sweep(x0, y0, x1, y1)
            if not wall then return false end
            local from, to = (x0 - wall.x) * wall.nx + (y0 - wall.y) * wall.ny, (x1 - wall.x) * wall.nx + (y1 - wall.y) * wall.ny
            return to > 0 and to > from
        end
        for _ = 1, 240 * 60 do
            now = now + 1 / 60
            local mode = her.mode
            M.follow(her, p, 1 / 60, now, nil, sweep)
            if her.mode == "roam" and mode ~= "roam" then
                -- 40 cm of her own ahead of where she sets off
                local dx, dy = her.roam_x - her.x, her.roam_y - her.y
                local d = math.sqrt(dx * dx + dy * dy)
                wall = { nx = dx / d, ny = dy / d, x = her.x + dx / d * 40 * size, y = her.y + dy / d * 40 * size }
                since = now
            elseif wall and her.mode == "roam" then
                longest = math.max(longest, now - since)
            elseif wall then
                wall, n = nil, n + 1
            end
        end
        M.STROLL_FASTEST, M.REST = fastest, rest
        check(n > 10 and longest <= 4, string.format("size %.2f: a stroll into a wall ends (%d of them, the longest %.1f s)", size, n, longest))
    end
end

do
    -- STANDING ABOUT beside him: slow strolls that keep clear of him, and never one the moment after she turned to him
    local slowest, fastest, nearest, strolls, soonest = 1e9, 0, 1e9, 0, 1e9
    for seed = 1, 4 do
        local her, p, now, turned = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }, 0, nil
        her.rng = seed * 7919
        local rest = M.REST
        M.REST = false
        for i = 1, 300 * 60 do
            now = now + 1 / 60
            -- he takes two quick steps about now and then: she turns to him for it
            if i % 400 < 20 then p.x, p.y = p.x + (i % 800 < 400 and 3 or -3), p.y + (i % 1600 < 800 and 2 or -2) end
            local mode = her.mode
            M.follow(her, p, 1 / 60, now)
            if her.turning then turned = now end
            if mode ~= "roam" and her.mode == "roam" then
                strolls = strolls + 1
                slowest, fastest = math.min(slowest, her.roam_speed), math.max(fastest, her.roam_speed)
                if turned then soonest = math.min(soonest, now - turned) end
                -- the nearest her straight way comes to him
                local dx, dy = her.roam_x - her.x, her.roam_y - her.y
                local u = math.max(0, math.min(1, ((p.x - her.x) * dx + (p.y - her.y) * dy) / (dx * dx + dy * dy)))
                local gap = math.sqrt((her.x + dx * u - p.x) ^ 2 + (her.y + dy * u - p.y) ^ 2)
                nearest = math.min(nearest, gap - math.min(dist(her, p), M.KEEP + M.STROLL_CLEAR))
            end
        end
        M.REST = rest
    end
    check(strolls > 40 and slowest >= M.STROLL_SLOWEST and fastest <= M.STROLL_FASTEST, string.format("strolls: a slow walk (%.0f to %.0f cm/s, %d of them)", slowest, fastest, strolls))
    check(nearest >= -5.01, string.format("strolls: their way keeps clear of his personal space (%.1f cm)", nearest))
    check(soonest >= M.LOOK_BEFORE_STROLL - 0.02 and soonest < 5, string.format("strolls: turned to him, she looks at him a moment first (%.2f s)", soonest))
end

do
    -- filmed from behind him, her strolls end in the picture whichever way he faces against the camera, and she does
    -- stroll; through his own eyes they go anywhere, as before. A big player (Astroneer: 2.26) films from as much further
    local function stand(faces, back, size, seed)
        local her = fresh_her()
        local p = { x = 0, y = 0, z = 0, yaw = faces, vx = 0, vy = 0, falling = false, lens = { x = -back, y = 0, z = 160, yaw = 0, pitch = 0 } }
        if size > 1 then p.half_height = 88 * size end
        local ds = M.his_scale(p)
        her.rng = seed * 7919
        local strolls, unseen, hidden, last = 0, 0, 0, nil
        for i = 1, 180 * 60 do
            M.follow(her, p, 1 / 60, i / 60)
            if last == "roam" and her.mode ~= "roam" then
                local x, y = her.x + back, her.y
                strolls = strolls + 1
                if x < 140 * ds or math.abs(y) > x then unseen = unseen + 1 end
                if x > back + 30 * ds and math.abs(y) / x * back < 50 * ds then hidden = hidden + 1 end
            end
            last = her.mode
        end
        return strolls, unseen, ds, hidden
    end
    local rest = M.REST
    M.REST = false
    for _, c in ipairs({ { 1, 260 }, { 2.26, 590 } }) do
        for _, faces in ipairs({ 0, 90, 180 }) do
            local least, unseen, ds, hidden = 1e9, 0, nil, 0
            for seed = 1, 10 do
                local n, out, d, back = stand(faces, c[2], c[1], seed)
                least, unseen, ds, hidden = math.min(least, n), unseen + out, d, hidden + back
            end
            check(least >= 3 and unseen == 0, string.format("filmed from behind, size %.2f, facing %d: %d strolls at least in 3 min, %d end out of the picture", ds, faces, least, unseen))
            check(hidden == 0, string.format("filmed from behind, size %.2f, facing %d: %d strolls end behind his back", ds, faces, hidden))
        end
    end
    local own = { x = 0, y = 0, lens = { x = -30, y = 0 } }
    check(M.stroll_in_picture({ x = 200, y = 0 }, own, -400, 50, 1) and not M.filmed({ x = 0, y = 0 }, 1),
        "through his own eyes, or with no lens known: a stroll may end anywhere")
    M.REST = rest
end

do
    -- he turns round and walks back: she turns with him and comes after him, never put near him for it. Beside a big
    -- player (Astroneer: his walk 8.4 m/s, his size 2.26) her gait at a standard person's 300 cm/s^2 up and 450 down
    -- ran on 9 m the old way and took 3.5 s back up to his pace: 30 m behind in 4 s, put near him (UE4SS.log, five
    -- times in eight minutes); her gait scales with her size
    local function turn_back(pace, size, secs)
        local half = M.REF_HALF_HEIGHT * size
        local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = pace, vy = 0, falling = false, half_height = half }
        M.follow(her, p, 1 / 60)
        for _ = 1, 600 do
            p.x = p.x + pace / 60
            M.follow(her, p, 1 / 60)
        end
        p.vx, p.yaw = -pace, 180
        local out0, furthest, last = her.puffs_out, 0, 0
        for _ = 1, secs * 60 do
            p.x = p.x - pace / 60
            M.follow(her, p, 1 / 60)
            last = dist(her, p)
            furthest = math.max(furthest, last)
        end
        return her.puffs_out - out0, furthest, last
    end
    local puffs, furthest, last = turn_back(840, 2.26, 20)
    check(puffs == 0 and furthest < M.TELEPORT * 0.8,
        string.format("a big player turns round at 8.4 m/s: she comes after him, no puff (furthest %.1f m)", furthest / 100))
    check(last < 600 * 2.26, string.format("... and is back beside him within 20 s (%.1f m)", last / 100))
    -- every puff says which rule put her: far from him, it is the 30 m one
    local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
    M.follow(her, p, 1 / 60)
    her.x = p.x - M.TELEPORT - 500
    M.follow(her, p, 1 / 60)
    check(her.put_said ~= nil and her.put_said:find("too far: 35.0 m from him", 1, true) == 1, "a puff from 35 m says the 30 m rule: " .. tostring(her.put_said))
    -- ...and beside a big player the 30 m are times his size: 50 m from a 2.26 one is no puff, 70 m is
    local function put_from(size, far)
        local q = { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false, half_height = M.REF_HALF_HEIGHT * size }
        local h = fresh_her()
        M.follow(h, q, 1 / 60)
        h.x = q.x - far
        local out0 = h.puffs_out
        M.follow(h, q, 1 / 60)
        return h.puffs_out - out0, h.put_said
    end
    local n50, s50 = put_from(2.26, 5000)
    local n70, s70 = put_from(2.26, 7000)
    local n35 = put_from(0.8, 3500)
    check(n50 == 0 and n70 == 1 and s70 ~= nil and s70:find("(over 68 m)", 1, true) ~= nil,
        string.format("beside a 2.26 player: 50 m is no puff (%d), 70 m is one: %s", n50, tostring(s70)))
    check(n35 == 1, "beside a smaller player it is still 30 m, never less")
    puffs, furthest, last = turn_back(300, 1, 10)
    check(puffs == 0 and last < 600, string.format("a standard walker turns round: she comes after him, no puff (furthest %.1f m, then %.1f m)", furthest / 100, last / 100))
end

do
    -- a slow walker (60 cm/s, below WALKING: Poppy Playtime's measured slow walk was 51-70 cm/s): he counts as standing
    -- about, so she comes along in calm walk-ups once he is past her leash - never a run, never into him
    local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 60, vy = 0, falling = false }
    M.follow(her, p, 1 / 60)
    local furthest, fastest, closest = 0, 0, math.huge
    for i = 1, 40 * 60 do
        p.x = p.x + 60 / 60
        M.follow(her, p, 1 / 60)
        if i > 60 then furthest, closest = math.max(furthest, dist(her, p)), math.min(closest, dist(her, p)) end
        fastest = math.max(fastest, her.v)
    end
    local leash = math.max(M.FOLLOW_START, M.ROAM_RADIUS + 100)
    check(furthest <= leash + 100 and p.x - her.x < leash + 100, string.format("a slow walker: she keeps up (furthest %.0f cm)", furthest))
    check(fastest <= M.WALK_UP_TOP + 1e-6 and closest >= M.KEEP - 1, string.format("a slow walker: calm walk-ups, never a run, never into him (fastest %.0f cm/s, closest %.0f)", fastest, closest))
end

do
    -- far away (a fast travel, a load): she vanishes in a puff where she stands (teleport_out), stands in it VANISH, is
    -- put near him (teleport_in), and PUFF_DONE later the puff is let go (teleport_done) - each exactly once
    local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
    M.follow(her, p, 1 / 60)
    for _ = 1, 90 do M.follow(her, p, 1 / 60) end
    local seen = {}
    M.puff_lines(her, seen) -- her first appearance's cues, already raised
    local ox, oy, before = her.x, her.y, her.teleports
    p.x = p.x + 100000
    local events, moved_while_vanishing = {}, false
    for i = 1, 150 do
        M.follow(her, p, 1 / 60)
        for token in M.puff_lines(her, seen):gmatch("T (%S+)") do events[#events + 1] = { token, i, her.x, her.y } end
        if #events == 1 and (her.x ~= ox or her.y ~= oy) then moved_while_vanishing = true end
    end
    local names = {}
    for _, e in ipairs(events) do names[#names + 1] = e[1] end
    check(table.concat(names, " ") == "teleport_out teleport_in teleport_done", "a far jump: teleport_out, teleport_in, teleport_done, once each (" .. table.concat(names, " ") .. ")")
    if #events == 3 then
        check(events[1][2] == 1 and near(events[1][3], ox) and near(events[1][4], oy) and not moved_while_vanishing,
            "a far jump: she vanishes where she stood, and stands in her puff until she is put")
        local vanish = (events[2][2] - events[1][2]) / 60
        check(vanish >= M.VANISH and vanish < M.VANISH + 1.5 / 60, string.format("a far jump: put VANISH after the puff out (%.3f s)", vanish))
        check(near(events[2][3], p.x + M.APPEAR_AHEAD, 1) and near(events[2][4], p.y + M.APPEAR_SIDE, 1), "a far jump: put in front of him at his right, in her puff in")
        check(near((events[3][2] - events[2][2]) / 60, M.PUFF_DONE, 1.5 / 60), "a far jump: teleport_done PUFF_DONE after the puff in")
    end
    check(her.teleports == before + 1, "a far jump: one teleport")
    -- the puff lines a frame writes are in order: done, out, in
    local lines = M.puff_lines({ puffs_out = 1, puffs_in = 1, puffs_done = 1 }, {})
    check(lines == "T teleport_done\nT teleport_out\nT teleport_in\n", "puff lines: teleport_done, teleport_out, teleport_in, in that order")
    -- a teleport while her last puff in still settles (its teleport_done due 0.1 s later, while she vanishes again):
    -- that teleport_done would cut the new puff short - it is cancelled, and the new puff in gets its own PUFF_DONE
    p.x = p.x - 100000
    for _ = 1, 90 do
        M.follow(her, p, 1 / 60)
        if her.done_left > 0 and her.done_left <= 0.1 + 1e-9 then break end
    end
    local done0, in0 = her.puffs_done, her.puffs_in
    p.x = p.x + 100000
    for _ = 1, 30 do M.follow(her, p, 1 / 60) end
    check(her.puffs_in == in0 + 1 and her.puffs_done == done0, "a teleport while her puff in settles: its teleport_done is cancelled, not thrown into the new puff")
    -- an arrival let go (teleport_done) in the very frame a new teleport begins: the done is written BEFORE the out -
    -- her engine folds a frame's cues and the last one wins, so a done after the out sent her back to rest and the
    -- vanishing never showed (2 teleports in ~10)
    for _ = 1, 120 do
        if her.done_left > 0 and her.done_left <= 1 / 60 then break end
        M.follow(her, p, 1 / 60)
    end
    M.puff_lines(her, seen)
    local done1, out1 = her.puffs_done, her.puffs_out
    p.x = p.x - 100000
    M.follow(her, p, 1 / 60)
    check(her.puffs_done == done1 + 1 and her.puffs_out == out1 + 1, "an arrival let go and a new teleport in one frame")
    local same = M.puff_lines(her, seen)
    check(same == "T teleport_done\nT teleport_out\n", "an arrival's teleport_done in the frame of a teleport_out is written first (" .. same:gsub("\n", " ") .. ")")
end

do
    -- he falls off a ledge and lands 10 m below: while he falls she keeps her ground; a floor apart, she is put near him
    -- in her puff, on his floor
    local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
    M.follow(her, p, 1 / 60)
    for _ = 1, 60 do M.follow(her, p, 1 / 60) end
    p.falling, p.z = true, -500
    M.follow(her, p, 1 / 60)
    check(near(her.z, 0, 1) and her.puffs_out == 0, "while he falls she keeps her ground")
    p.falling, p.z = false, -1000
    local before = her.teleports
    M.follow(her, p, 1 / 60)
    check(her.puffs_out == 1 and near(her.z, 0, 1), "a floor apart: she vanishes in a puff, where she stood")
    for _ = 1, math.ceil(M.VANISH * 60) + 1 do M.follow(her, p, 1 / 60) end
    check(her.teleports == before + 1 and her.puffs_in == 2 and near(her.z, -1000), "a floor apart: VANISH later she is put on his floor")
end

-------------------------------------------------------------------------------- his flight: a pod, a rocket, a long fall
do
    -- flat ground at z = 0, found only within a trace's reach (as in a game: nothing under a pod high up)
    local function flat_ground(_, _, from, to) return from >= 0 and to <= 0 and 0 or nil end
    local FPS = 60

    -- a landing pod: no fall reported, 0..580 m/s in 6 s and back to none over the ground, 150 m/s sideways with it
    local her, now = fresh_her(), 0
    local p = { x = 0, y = 0, z = 250000, yaw = 0, vx = 0, vy = 0, falling = false, half_height = 150 }
    local function step(ground) now = now + 1 / FPS; M.follow(her, p, 1 / FPS, now, ground) end
    for _ = 1, 60 do step(flat_ground) end
    local puffs, vz, most_apart, flew_at, slow_flying, seen = her.puffs_out, 0, 0, nil, 0, 0
    while p.z > 0 do
        vz = math.min(58000, vz + 9700 / FPS, math.sqrt(2 * 30000 * p.z) + 100)
        p.z = math.max(0, p.z - vz / FPS)
        p.x = p.x + math.min(vz, 15000) / FPS
        step(flat_ground)
        if her.airborne then
            flew_at = flew_at or vz
            seen = seen + 1
            if seen > 2 * FPS then most_apart = math.max(most_apart, math.sqrt(dist(her, p) ^ 2 + (her.z - p.z) ^ 2)) end
            if vz > 5000 and her.speed < 0.6 * vz * 0.01 then slow_flying = slow_flying + 1 end
        end
    end
    check(flew_at ~= nil and flew_at < 9000, "a landing pod: she flies beside him soon after it is fast: " .. tostring(flew_at))
    check(her.puffs_out == puffs, "a landing pod: not one puff on the way down: " .. (her.puffs_out - puffs))
    check(most_apart < 700, string.format("a landing pod: beside him all the way, sideways too: %.0f cm", most_apart))
    check(slow_flying == 0, "a landing pod: her speed is his whole one, down with it: " .. slow_flying)
    for _ = 1, 3 * FPS do step(flat_ground) end
    check(her.puffs_out == puffs + 1 and near(her.z, 0, 1), "landed: one puff, on the ground: " .. (her.puffs_out - puffs))
    check(not her.airborne and not her.flying and her.speed < 3 and dist(her, p) < 900, "landed: she stands beside him")
end

do
    -- she sits when his pod sets off: she is up (rest_end, once) as she flies, and rests no more until he has landed
    local her, now, z = fresh_her(), 0, 500000
    local function step(down) now, z = now + 1 / 60, z - down; M.follow(her, { x = 0, y = 0, z = z, yaw = 0, vx = 0, vy = 0, falling = false }, 1 / 60, now, nil) end
    for _ = 1, 60 do step(0) end
    her.mode, her.rest_phase, her.rest_left, her.rest_said = "rest", "down", 60, nil
    for _ = 1, 120 do step(200) end
    local _, ends = (her.rest_said or ""):gsub("rest_end", "")
    check(her.airborne and her.mode ~= "rest" and ends == 1, "she sits when he flies off: up once, and beside him: " .. ends)
end

do
    -- not a flight: a jump, a fall of 20 m, a run down a steep slope; and he falls off a cliff she stands on
    local function flat_ground(_, _, from, to) return from >= 0 and to <= 0 and 0 or nil end
    local function run(falling, z_at, seconds, ground)
        local her, now = fresh_her(), 0
        local p = { x = 0, y = 0, z = z_at(0), yaw = 0, vx = 0, vy = 0, falling = falling }
        for _ = 1, 60 do now = now + 1 / 60; M.follow(her, p, 1 / 60, now, ground) end
        local flew = false
        for i = 1, seconds * 60 do
            p.z, now = z_at(i / 60), now + 1 / 60
            M.follow(her, p, 1 / 60, now, ground)
            flew = flew or her.airborne or her.flying
        end
        return flew, her
    end
    for _, falling in ipairs({ true, false }) do -- (a pawn with no CharacterMovement never says it falls)
        check(not run(falling, function(t) return math.max(0, 900 * t - 490 * t * t) end, 3, flat_ground), "a jump is no flight")
        check(not run(falling, function(t) return math.max(-2000, -490 * t * t) end, 3, nil), "a fall of 20 m is no flight")
        check(not run(falling, function(t) return -1500 * t end, 3, nil), "down at 15 m/s is no flight")
    end
    local flew, her = run(true, function(t) return -490 * t * t end, 6, flat_ground)
    check(not flew and near(her.z, 0, 1), "he falls off a cliff she stands on: she stays on it")

    -- he is moved 100 m up in one frame (a fast travel): a puff there within a third of a second, no flight
    local n
    flew, her = run(false, function(t) n = t > 1 and 10000 or 0; return n end, 2, nil)
    check(not flew and her.puffs_out == 1 and near(her.z, 10000, 1), "a fast travel is a puff, not a flight: " .. her.puffs_out)
end

do
    -- a new frame of his up in the middle of a flight: she goes on beside him, at the same place in the world
    local her, now, z = fresh_her(), 0, 500000
    local tilt = math.rad(20)
    local F = M.next_frame(nil, 0, 0, z, 0, math.sin(tilt), math.cos(tilt))
    check(F ~= nil, "a frame of his up, tilted")
    local frame = nil
    local function step()
        now, z = now + 1 / 60, z - 200
        local x, y, lz = M.to_local(frame, 0, 0, z)
        M.follow(her, { x = x, y = y, z = lz, yaw = 0, vx = 0, vy = 0, falling = false }, 1 / 60, now, nil)
    end
    for _ = 1, 180 do step() end
    check(her.airborne, "she flies before the new frame")
    local ax, ay, az = M.to_world(frame, her.x, her.y, her.z)
    M.reframe(her, frame, F)
    frame = F
    local puffs = her.puffs_out
    step()
    local bx, by, bz = M.to_world(frame, her.x, her.y, her.z)
    check(math.abs(bx - ax) < 10 and math.abs(by - ay) < 10 and near(bz - az, -200, 10),
        string.format("a new frame moves her only as he goes: %.1f %.1f %.1f", bx - ax, by - ay, bz - az))
    for _ = 1, 30 do step() end
    check(her.airborne and her.puffs_out == puffs and near(her.speed, 120, 2), "and she flies on, at his speed: " .. her.speed)
end

-------------------------------------------------------------------------------- 0.2.5: one speed, no second filter (C)
do
    -- the speed reported to the engine must be the SAME quantity that moves her: recompute her real
    -- per-frame displacement independently (from her.x/y before and after) and compare against her.speed,
    -- through an accel-then-abrupt-stop run - the scenario behind symptom 1 ("slides with no walk
    -- animation": the old code's separately filtered + 0.05-snapped `s.speed` could disagree with a
    -- position that was still moving, because it decayed at a different rate than `s.v`).
    local her = { placed = false, x = 0, y = 0, z = 0, yaw = 0 }
    local p = { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
    M.follow(her, p, 1 / 60)
    local worst = 0
    for i = 1, 120 do
        p.vx = i <= 60 and 90 or 0 -- 1 s walking at 90 cm/s, then the player stops dead
        p.x = p.x + p.vx / 60
        local px, py = her.x, her.y
        M.follow(her, p, 1 / 60)
        local real_pace = math.sqrt((her.x - px) ^ 2 + (her.y - py) ^ 2) * 60 * 0.01 -- m/s, from the actual displacement
        worst = math.max(worst, math.abs(her.speed - real_pace))
    end
    check(worst < 1e-4, string.format("one speed: her reported speed always equals her real displacement (worst diff %.4f m/s)", worst))
end

-------------------------------------------------------------------------------- 0.2.5: scale-aware distances (F)
do
    -- a capsule half the reference height: she is put at half the distance
    local ref = math.sqrt(M.APPEAR_AHEAD ^ 2 + M.APPEAR_SIDE ^ 2)
    local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false, half_height = M.REF_HALF_HEIGHT * 0.5 }
    M.follow(her, p, 1 / 60)
    check(near(dist(her, p), ref * 0.5, 1), string.format("scale: a half-height capsule gets her at half the distance (%.1f vs %.1f)", dist(her, p), ref * 0.5))
    -- a reference-sized capsule (88 cm, the stub pawn's own), or no half_height read at all (a degrading game): unscaled
    local her2 = fresh_her()
    M.follow(her2, { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false, half_height = M.REF_HALF_HEIGHT }, 1 / 60)
    check(near(her2.x, M.APPEAR_AHEAD, 1) and near(her2.y, M.APPEAR_SIDE, 1), "scale: a reference 88 cm capsule: the distances as tuned")
    local her3 = fresh_her()
    M.follow(her3, { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }, 1 / 60)
    check(near(her3.x, M.APPEAR_AHEAD, 1) and near(her3.y, M.APPEAR_SIDE, 1), "scale: no half_height read: the distances as tuned (a degrading game)")
    -- and walking with a half-size pawn she keeps half the personal space
    local closest = math.huge
    p.vx = 150
    for _ = 1, 15 * 60 do
        p.x = p.x + 150 / 60
        M.follow(her, p, 1 / 60)
        closest = math.min(closest, dist(her, p))
    end
    check(closest >= M.KEEP * 0.5 - 1 and closest < M.KEEP, string.format("scale: a half-height pawn's personal space is half KEEP (closest %.0f cm)", closest))
end

-------------------------------------------------------------------------------- the ground under her
do
    -- the rate limit: at once, then not before TRACE_MIN, at TRACE_MAX at the latest, in between when she moved
    local g = {}
    check(M.should_trace(g, 10, 0, 0), "the first trace is at once")
    g.at, g.x, g.y = 10, 0, 0
    check(not M.should_trace(g, 10 + M.TRACE_MIN / 2, 500, 0), "never twice within TRACE_MIN, however far she went")
    check(not M.should_trace(g, 10 + M.TRACE_MIN * 1.5, M.TRACE_MOVE / 2, 0), "standing nearly still: not yet")
    check(M.should_trace(g, 10 + M.TRACE_MIN * 1.5, M.TRACE_MOVE * 1.5, 0), "moved TRACE_MOVE: again")
    check(M.should_trace(g, 10 + M.TRACE_MAX, 0, 0), "standing still: again after TRACE_MAX")

    -- a slope (10 % along +X) and stairs (20 cm every 30 cm along +Y): she walks on them, not at the player's height
    local traces = 0
    local function slope(x, y, top, bottom)
        traces = traces + 1
        local z = 0.1 * x
        if y > 3000 then z = math.floor((y - 3000) / 30) * 20 end
        if z > top or z < bottom then return nil end
        return z
    end
    local her = { placed = false, x = 0, y = 0, z = 0, yaw = 0 }
    local p = { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
    local now = 0
    M.follow(her, p, 1 / 60, now, slope)
    check(near(her.z, 0.1 * her.x, 0.5), "put at her spot, she stands on the slope there (" .. string.format("%.1f vs %.1f", her.z, 0.1 * her.x) .. ")")
    -- the player walks up the slope at 3 m/s for 4 s (his feet on it too)
    local worst = 0
    traces = 0
    for i = 1, 240 do
        now = now + 1 / 60
        p.x, p.vx = p.x + 300 / 60, 300
        p.z = 0.1 * p.x
        M.follow(her, p, 1 / 60, now, slope)
        if i > 60 then worst = math.max(worst, math.abs(her.z - 0.1 * her.x)) end
    end
    -- (her height eases at 8/s: at speed v on a slope s she trails by v * s / 8 - 7.5 cm at the 600 cm/s she may catch
    -- up with a 300 cm/s walker at; the old brain's catch-up kept under 6)
    check(worst < 8, "walking up the slope her feet stay on it (worst " .. string.format("%.1f", worst) .. " cm)")
    check(traces <= 4 * 20 + 1 and traces >= 4 * 4, "walking: traced at most 20 and at least 4 times a second (" .. traces .. " in 4 s)")
    -- standing still (he stopped and she came to a stand beside him; her strolls aside): at most 4 traces a second
    p.vx = 0
    no_roam(function()
        for _ = 1, 4 * 60 do
            now = now + 1 / 60
            M.follow(her, p, 1 / 60, now, slope)
        end
        traces = 0
        for _ = 1, 120 do
            now = now + 1 / 60
            M.follow(her, p, 1 / 60, now, slope)
        end
    end)
    check(her.speed == 0 and traces <= 2 * 4 + 1, "standing: at most 4 traces a second (" .. traces .. " in 2 s)")

    -- stairs (20 cm every 30 cm along +Y): the player stands on them looking down; she is put a few steps below him and
    -- stands on the step she is on
    her = { placed = false, x = 0, y = 0, z = 0, yaw = 0 }
    p = { x = 0, y = 3300, z = 200, yaw = -90, vx = 0, vy = 0, falling = false }
    for _ = 1, 120 do
        now = now + 1 / 60
        M.follow(her, p, 1 / 60, now, slope)
    end
    local step = math.floor((her.y - 3000) / 30) * 20
    check(near(her.z, step, 1), "on stairs she stands on her step (" .. string.format("%.1f vs %d", her.z, step) .. ")")

    -- a trace that misses keeps the last ground GROUND_KEEP seconds, then the player's
    her = { placed = false, x = 0, y = 0, z = 0, yaw = 0 }
    p = { x = 0, y = 0, z = 50, yaw = 0, vx = 0, vy = 0, falling = false }
    local function at(z) return function() return z end end
    M.follow(her, p, 1 / 60, now, at(80))
    check(near(her.ground, 80), "a hit is her ground (80, the player at 50)")
    for _ = 1, math.floor(M.GROUND_KEEP * 60 * 0.5) do
        now = now + 1 / 60
        M.follow(her, p, 1 / 60, now, at(nil))
    end
    check(near(her.ground, 80), "misses for half of GROUND_KEEP: the last ground holds")
    for _ = 1, math.floor(M.GROUND_KEEP * 60) do
        now = now + 1 / 60
        M.follow(her, p, 1 / 60, now, at(nil))
    end
    check(near(her.ground, 50), "misses for longer: the player's ground")
    check(her.trace.misses > 0 and her.trace.traces > her.trace.misses, "traces and misses are counted")

    -- a floor at 0 everywhere and solids over it: { x from, x to, top face, bottom face (nil: it stands on the floor) }.
    -- A trace down hits the highest top face at or below its start; a trace up the lowest bottom face above its start;
    -- a trace starting inside a solid does not hit that solid (as Unreal's line traces).
    local function world_with(solids)
        return function(x, _, from, to)
            local best
            if from >= to then
                if from >= 0 and to <= 0 then best = 0 end
                for _, s in ipairs(solids) do
                    if x >= s[1] and x <= s[2] and s[3] <= from and s[3] >= to and (best == nil or s[3] > best) then best = s[3] end
                end
            else
                for _, s in ipairs(solids) do
                    if s[4] and x >= s[1] and x <= s[2] and s[4] >= from and s[4] <= to and (best == nil or s[4] < best) then best = s[4] end
                end
            end
            return best
        end
    end
    -- the player stands on a balcony (its floor 2.5 m up, 20 cm thick) right over her: she stays on her floor
    local balcony = world_with({ { -500, 500, 250, 230 } })
    her = { placed = false, x = 0, y = 0, z = 0, yaw = 0 }
    p = { x = -20, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
    M.follow(her, p, 1 / 60, now, balcony)
    p.x, p.z = 100, 250 -- he went up (stairs elsewhere) and stands over her
    local highest = 0
    for _ = 1, 180 do
        now = now + 1 / 60
        M.follow(her, p, 1 / 60, now, balcony)
        highest = math.max(highest, her.z)
    end
    check(highest < 1 and (her.trace.ceilings or 0) > 0, "a balcony over her head is a ceiling: she stays on her floor (highest " .. string.format("%.1f", highest) .. ")")
    -- the player climbed a ledge (solid to the floor, 2 m up): walking up to him on it, she steps up onto it
    local ledge = world_with({ { 200, 5000, 200, nil } })
    her = { placed = false, x = 0, y = 0, z = 0, yaw = 0 }
    p = { x = -400, y = -90, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
    M.follow(her, p, 1 / 60, now, ledge)
    check(her.x < 200 and near(her.z, 0), "a ledge: she is put on the floor before it")
    p.x, p.z = 800, 200
    for _ = 1, 300 do
        now = now + 1 / 60
        M.follow(her, p, 1 / 60, now, ledge)
    end
    check(her.x > 200 and near(her.z, 200, 2), "a ledge he climbed: she stands on it (" .. string.format("x %.0f z %.1f", her.x, her.z) .. ")")
end

-------------------------------------------------------------------------------- the sun
do
    -- colour temperature: a black body - warm at 2000 K, about white at 6500 K, blue above
    local r, g, b = M.temperature_rgb(2000)
    check(near(r, 1) and g < 0.4 and b < 0.1, string.format("2000 K is orange (%.2f %.2f %.2f)", r, g, b))
    r, g, b = M.temperature_rgb(6500)
    check(r > 0.9 and g > 0.9 and b > 0.85, string.format("6500 K is about white (%.2f %.2f %.2f)", r, g, b))
    local _, _, b9 = M.temperature_rgb(9000)
    r = M.temperature_rgb(9000)
    check(near(b9, 1) and r < 1, "9000 K is blue")
    check(near(M.srgb_to_linear(255), 1) and near(M.srgb_to_linear(0), 0) and near(M.srgb_to_linear(188), 0.5, 0.01), "sRGB 8-bit to linear")

    -- the sun among the directional lights: the atmosphere's sun first, then the brightest that lights the world
    check(M.pick_sun({ { intensity = 2, name = "Fill" }, { intensity = 10, name = "Sun" } }) == 2, "the brightest")
    check(M.pick_sun({ { intensity = 50, name = "Fill" }, { intensity = 3, atmosphere = true, name = "Sun" } }) == 2, "the atmosphere's sun first")
    check(M.pick_sun({ { intensity = 50, affects = false }, { intensity = 50, visible = false }, { intensity = 50, name = "Default__DirectionalLightComponent" },
        { intensity = 0 } }) == nil, "none: off, hidden, a class default, dark")

    -- how much of her the sun reaches: rays up both her sides
    do
        local low, high, sides = 1e9, 0, {}
        for i = 0, M.SUN_RAYS - 1 do
            local x, y, z = M.sun_ray_from(i)
            low, high = math.min(low, z), math.max(high, z)
            sides[x .. "," .. y] = true
        end
        local n = 0
        for _ in pairs(sides) do n = n + 1 end
        check(low >= 10 and high <= 160 and n == 4, "the rays start from her shins to her head, on four sides")
        local asked, reach = 0, { lit = {}, next = 0 }
        local function sun_over(z0) return function(_, _, z) asked = asked + 1; return z > z0 end end
        check(M.sun_reach(reach, 0, 0, 0, 1, sun_over(0)) == 1 and asked == M.SUN_RAYS, "the first time all of them: in the sun")
        asked = 0
        local last, step = 1, 0
        for _ = 1, 4 do
            local now = M.sun_reach(reach, 0, 0, 0, 1, sun_over(80))
            step, last = math.max(step, last - now), now
        end
        check(asked == 4 * M.SUN_RAYS_AT_ONCE and near(last, 0.5) and step <= 0.26, "a wall to her waist: half of her, not in one step")
        asked = 0
        check(M.sun_reach(reach, 1000, 0, 0, 1, sun_over(1000)) == 0 and asked == M.SUN_RAYS, "put elsewhere: all of them at once")
        check(M.sun_reach({ lit = {}, next = 0 }, 0, 0, 0, 1, function() return nil end) == nil, "no ray answers: not known")
        local top = 0
        M.sun_reach({ lit = {}, next = 0 }, 0, 0, 0, 0.5, function(_, _, z) top = math.max(top, z); return true end)
        check(near(top, high / 2), "a small one's rays start lower")
    end

    -- the light line: a sun 45 degrees up, shining along +X and down: toward it is up and back (-X)
    local line = M.light_line({ Pitch = -45, Yaw = 0, Roll = 0 }, { R = 255, G = 128, B = 0 }, nil, 10, 1)
    local f = {}
    for w in line:gmatch("%S+") do f[#f + 1] = w end
    check(#f == 9 and f[1] == "L", "the light line: 9 fields")
    check(near(tonumber(f[2]), -0.7071, 1e-3) and near(tonumber(f[3]), 0.7071, 1e-3) and near(tonumber(f[4]), 0, 1e-3), "toward the sun, glTF: up and back")
    check(near(tonumber(f[5]), 1) and near(tonumber(f[6]), M.srgb_to_linear(128), 1e-3) and near(tonumber(f[7]), 0), "its colour, linear, max 1")
    check(near(tonumber(f[8]), 1) and near(tonumber(f[9]), 1), "a daylight sun (no lux scale): intensity 1, visible")
    M.SUN_LUX = 20
    line = M.light_line({ Pitch = -45, Yaw = 0, Roll = 0 }, { R = 255, G = 255, B = 255 }, 6500, 10, 0)
    M.SUN_LUX = nil
    f = {}
    for w in line:gmatch("%S+") do f[#f + 1] = w end
    check(near(tonumber(f[8]), 0.5) and near(tonumber(f[9]), 0) and tonumber(f[7]) < 1, "a lux scale, the temperature, in shade")
end

-------------------------------------------------------------------------------- a stub of UE4SS and a game
--- A fake game: a PlayerController with its camera manager and pawn, UE4SS's helpers and kismet library.
--- opts.no_pawn: pc.Pawn is nil (GTA DE's Gameface - no Pawn/Possess at all); w.view_target (settable after
--- the call, read live by pc:GetViewTarget()) stands in for the controller's view target, nil meaning none.
--- opts.no_pcm: pc.PlayerCameraManager is nil too (no camera at all).
--- opts.axis: the local player's AspectRatioAxisConstraint (default 1, MaintainXFOV). opts.draws = { tan_v, w, h }: the
--- PlayerController answers ProjectWorldLocationToScreen with that projection (no answer at all without it).
--- opts.ortho: the camera's POV is orthographic. w.cam_loc / w.cam_rot (settable): the camera, else a fixed one.
--- w.pawn_loc / w.pawn_vel (settable): the pawn's location and what GetVelocity says, else fixed / zero.
--- w.delta (settable): the world's frame time GameplayStatics' GetWorldDeltaSeconds answers (nil: the call throws, as
--- where a game cannot answer it); w.clock_step(i) (run_frames): the tick clock's gap before frame i, else 1/60 s.
--- opts.pov_near: the camera POV's PerspectiveNearClipPlane (default 10; <= 0: "the engine's"); opts.engine_near: the
--- Engine object's NearClipPlane (none without it).
function make_world(opts)
    opts = opts or {}
    local w = { frame = 1000, view_target = opts.view_target }
    local function object(t)
        t.IsValid = function() return true end
        t.GetFullName = function() return "BP_PlayerController_C /Game/Test" end
        return t
    end
    w.object = object -- exposed so a test can build its own actors (a view target) the same way
    w.traces = 0
    local kismet = object({
        GetFrameCount = function() return w.frame end,
        GetGameName = function() return { ToString = function() return "TestGame" end } end,
        -- UE4SS's call: (world context, start, end, channel, complex, ignore, draw, out hit, ignore self, colours, time)
        LineTraceSingle = function(_, context, from, to, channel, complex, ignore, draw, hit, ignore_self)
            w.traces = w.traces + 1
            if w.trace_error then error("LineTraceSingle is not a function in this game") end
            w.trace_args = { context = context, from = from, to = to, channel = channel, ignore = ignore, ignore_self = ignore_self }
            if w.planet then
                -- a round planet (w.planet: centre cx, cy, cz and radius r, cm): the segment's first point on its surface
                local P = w.planet
                local dx, dy, dz = to.X - from.X, to.Y - from.Y, to.Z - from.Z
                local mx, my, mz = from.X - P.cx, from.Y - P.cy, from.Z - P.cz
                local a, b, c = dx * dx + dy * dy + dz * dz, 2 * (mx * dx + my * dy + mz * dz), mx * mx + my * my + mz * mz - P.r * P.r
                local disc = b * b - 4 * a * c
                if a <= 0 or disc < 0 then return false end
                local t = (-b - math.sqrt(disc)) / (2 * a)
                if t < 0 or t > 1 then return false end
                w.ground_hits = (w.ground_hits or 0) + 1
                hit.ImpactPoint = { X = from.X + dx * t, Y = from.Y + dy * t, Z = from.Z + dz * t }
                hit.bBlockingHit = true
                return true
            end
            if to.Z > from.Z then return w.sun_blocked == true end -- a trace up toward the sun
            if w.ground == nil or w.ground > from.Z or w.ground < to.Z then return false end
            hit.ImpactPoint = { X = from.X, Y = from.Y, Z = w.ground }
            hit.bBlockingHit = true
            return true
        end,
        -- UE4SS's call for the capsule-on-a-channel family (fix #1 - NEVER *ForObjects: see main.lua's own
        -- comment on M.SWEEP_RADIUS): (world context, start, end, radius, half height, trace channel, complex,
        -- ignore, draw, out hit, ignore self, colours, time). w.capsule_error: the call throws (a UE4SS build
        -- without this binding). w.boxes: axis-aligned {x1, y1, x2, y2[, top[, bottom]]} obstacles in the XY
        -- plane - top/bottom (world Z, cm) optional: absent, the box blocks at any height (today's wall); given,
        -- it blocks only a capsule whose swept Z range [z-half_height, z+half_height] overlaps [bottom or 0,
        -- top] - good enough to exercise the slide/stuck logic AND fix #2's step allowance without a real
        -- capsule-vs-mesh test. w.capsule_calls: how many times this was actually invoked; w.capsule_args: the
        -- last call's context/channel/ignore/ignore_self, for the contract checks below.
        CapsuleTraceSingle = function(_, context, from, to, radius, half_height, channel, complex, ignore, draw, hit, ignore_self)
            w.capsule_calls = (w.capsule_calls or 0) + 1
            if w.capsule_error then error("CapsuleTraceSingle is not a function in this game") end
            w.capsule_args = { context = context, channel = channel, ignore = ignore, ignore_self = ignore_self }
            local lo, hi = from.Z - half_height, from.Z + half_height
            local best_t
            for _, b in ipairs(w.boxes or {}) do
                if b[5] == nil or (lo <= b[5] and hi >= (b[6] or 0)) then
                    local bx1, by1, bx2, by2 = b[1] - radius, b[2] - radius, b[3] + radius, b[4] + radius
                    -- segment (from.X,from.Y)-(to.X,to.Y) vs the inflated box, Liang-Barsky slab test
                    local dx, dy = to.X - from.X, to.Y - from.Y
                    local tmin, tmax = 0, 1
                    local function clip(p, q)
                        if p == 0 then
                            if q < 0 then return false end
                        elseif p < 0 then
                            local r = q / p
                            if r > tmax then return false end
                            if r > tmin then tmin = r end
                        else
                            local r = q / p
                            if r < tmin then return false end
                            if r < tmax then tmax = r end
                        end
                        return true
                    end
                    if clip(-dx, from.X - bx1) and clip(dx, bx2 - from.X) and clip(-dy, from.Y - by1) and clip(dy, by2 - from.Y) and tmin <= tmax then
                        if best_t == nil or tmin < best_t then best_t = tmin end
                    end
                end
            end
            if best_t ~= nil then
                local dx, dy = to.X - from.X, to.Y - from.Y
                hit.ImpactPoint = { X = from.X + dx * best_t, Y = from.Y + dy * best_t, Z = from.Z }
                hit.bBlockingHit = true
                hit.Time = best_t
                hit.bStartPenetrating = best_t <= 0
                return true
            end
            hit.Time = 1
            return false
        end,
    })
    local pawn = object({
        K2_GetActorLocation = function() return w.pawn_loc or { X = 1000, Y = 2000, Z = 188 } end,
        K2_GetActorRotation = function() return w.pawn_rot or { Pitch = 0, Yaw = 90, Roll = 0 } end,
        -- w.pawn_up (settable): his up, else the world's +Z (a planet's player is tilted: the planet test below)
        GetActorUpVector = function() return w.pawn_up or { X = 0, Y = 0, Z = 1 } end,
        GetVelocity = function() return w.pawn_vel or { X = 0, Y = 0, Z = 0 } end,
        CapsuleComponent = object({ GetScaledCapsuleHalfHeight = function() return w.pawn_half or 88 end }),
        CharacterMovement = object({ IsFalling = function() return false end }),
    })
    local pcm = object({
        GetCameraLocation = function() return w.cam_loc or { X = 700, Y = 1800, Z = 260 } end,
        GetCameraRotation = function() return w.cam_rot or { Pitch = -15, Yaw = 80, Roll = 0 } end,
        GetFOVAngle = function() return 90 end,
        CameraCachePrivate = { POV = { bConstrainAspectRatio = false, AspectRatio = 1.7778, PerspectiveNearClipPlane = opts.pov_near or 10,
            ProjectionMode = opts.ortho and 1 or 0 } },
    })
    -- what a real UE 5.6 offers: no IsPaused on the PlayerController (plain C++), GameplayStatics' IsGamePaused
    -- w.level: bumped by a test, a new level - the old PlayerController is gone, a new one is found
    w.level = 1
    local pc
    local function make_pc()
        local level = w.level
        pc = object({ Player = { AspectRatioAxisConstraint = opts.axis or 1 } })
        if not opts.no_pcm then pc.PlayerCameraManager = pcm end
        if opts.draws then
            -- the game's real projection (opts.draws: tan of its half vertical fov, its view in pixels); w.draws_off:
            -- it answers false (a loading screen). The pinhole is spelled here, not borrowed from main.lua.
            pc.ProjectWorldLocationToScreen = function(_, at, screen, relative)
                w.projections, w.relative = (w.projections or 0) + 1, relative
                if w.draws_off then return false end
                local d, cl, cr = opts.draws, pcm.GetCameraLocation(), pcm.GetCameraRotation()
                local P, Y, R = math.rad(cr.Pitch), math.rad(cr.Yaw), math.rad(cr.Roll)
                local SP, CP, SY, CY, SR, CR = math.sin(P), math.cos(P), math.sin(Y), math.cos(Y), math.sin(R), math.cos(R)
                local fx, fy, fz = CP * CY, CP * SY, SP                                       -- FRotationMatrix X
                local ux, uy, uz = -(CR * SP * CY + SR * SY), CY * SR - CR * SP * SY, CR * CP -- FRotationMatrix Z
                local dx, dy, dz = at.X - cl.X, at.Y - cl.Y, at.Z - cl.Z
                local depth = dx * fx + dy * fy + dz * fz
                if depth <= 0 then return false end
                screen.X = d.w / 2
                screen.Y = d.h / 2 - ((dx * ux + dy * uy + dz * uz) / depth) / d.tan_v * (d.h / 2)
                return true
            end
        end
        if not opts.no_pawn then pc.Pawn = pawn end
        pc.IsValid = function() return w.level == level end
        pc.GetViewTarget = function() return w.view_target end
        return pc
    end
    make_pc()
    local statics = object({ IsGamePaused = function(_, context) return context == pc and w.paused == true end,
        GetWorldDeltaSeconds = function(_, context)
            if w.delta == nil or context ~= pc then error("GetWorldDeltaSeconds: no answer in this test") end
            return w.delta
        end,
        GetGlobalTimeDilation = function() return w.rate or error("GetGlobalTimeDilation: no answer in this test") end })
    package.loaded["UEHelpers"] = nil
    package.preload["UEHelpers"] = function()
        return { GetKismetSystemLibrary = function() return kismet end,
            GetPlayerController = function() if not pc:IsValid() then make_pc() end return pc end,
            GetGameplayStatics = function() return statics end }
    end
    UnrealVersion = { GetMajor = function() return 5 end, GetMinor = function() return 6 end }
    EngineTickAvailable = true
    -- a navmesh path stub, reached through StaticFindObject the same way GameplayStatics/KismetSystemLibrary's
    -- CDOs already are. w.nav_error: the lookup itself throws (no NavigationSystem module). w.nav_points: the
    -- path's PathPoints, an array of {X=,Y=,Z=} (nil/absent: IsValid() answers false, as a level with no baked
    -- NavMesh would). w.nav_partial: IsPartial() answers true (a path that doesn't actually reach the goal).
    -- w.nav_calls: how many times FindPathToLocationSynchronously was actually invoked.
    local navsys = object({
        -- UE4SS checks a UFunction's arity: FindPathToLocationSynchronously takes FIVE (WorldContextObject, PathStart,
        -- PathEnd, PathfindingContext, FilterClass) - Mecha Chameleon: "UFunction expected 5
        -- parameters, received 3" when the last two were left out
        FindPathToLocationSynchronously = function(_, ...)
            local n = select('#', ...)
            if n ~= 5 then error(string.format("[UFunction::setup_metamethods -> __call] UFunction expected 5 parameters, received %d", n)) end
            w.nav_calls = (w.nav_calls or 0) + 1
            return { PathPoints = w.nav_points,
                IsValid = function() return w.nav_points ~= nil end,
                IsPartial = function() return w.nav_partial == true end }
        end,
    })
    StaticFindObject = function(name)
        if w.nav_error then error("StaticFindObject is not a function in this game") end
        if name == "/Script/NavigationSystem.Default__NavigationSystemV1" then return navsys end
        return nil
    end
    -- two directional lights: a fill and the sun (40 degrees up, warm). w.lights_valid = false: they are gone (a level
    -- change). w.ue4: Unreal 4's properties - no bAtmosphereSunLight (reading it throws), bUsedAsAtmosphereSunLight on the
    -- sun, which is the dimmer light there (picked only if that flag is read)
    w.finds = 0
    local function light(name, intensity, pitch, atmosphere)
        local l = object({ Intensity = intensity, bAffectsWorld = true, bVisible = true, LightColor = { R = 255, G = 240, B = 220, A = 255 },
            bUseTemperature = false, K2_GetComponentRotation = function() return { Pitch = pitch, Yaw = 30, Roll = 0 } end })
        l.GetFullName = function() return name end
        l.IsValid = function() return w.lights_valid ~= false end
        if w.ue4 then
            l.bUsedAsAtmosphereSunLight = atmosphere == true
            setmetatable(l, { __index = function(_, k)
                if k == "bAtmosphereSunLight" then error("property bAtmosphereSunLight not found in DirectionalLightComponent") end
            end })
        end
        return l
    end
    FindFirstOf = function(class)
        if class == "Engine" and opts.engine_near then return object({ NearClipPlane = opts.engine_near }) end
        return nil
    end
    FindAllOf = function(class)
        w.finds = w.finds + 1
        if class ~= "DirectionalLightComponent" or w.no_lights then return nil end
        return { light("DirectionalLightComponent /Game/Maps/Test.Test:PersistentLevel.Fill.Light", 2, -70),
            light("DirectionalLightComponent /Game/Maps/Test.Test:PersistentLevel.Sun.Light", w.ue4 and 1 or 8, -40, true) }
    end
    return w
end

-------------------------------------------------------------------------------- one frame, UE4SS stubbed
do
    local written = {}
    local fake_pipe = {
        write = function(self, s) written[#written + 1] = s return self end,
        setvbuf = function() end,
        close = function() end,
    }
    local real_open = io.open
    io.open = function(name, mode)
        if name == M.PIPE then
            check(mode == "r+b", "the pipe is opened for writing without truncation (r+b)")
            return fake_pipe
        end
        return real_open(name, mode)
    end
    local clock = 100.0
    local real_clock = os.clock
    os.clock = function() return clock end
    local logs = {}
    print = function(s) logs[#logs + 1] = s end

    local world = make_world()
    local function set_frame(n) world.frame = n end
    UnrealVersion = { GetMajor = function() return 5 end, GetMinor = function() return 6 end }
    EngineTickAvailable = true
    local loop
    LoopInGameThreadAfterFrames = function(n, fn)
        check(n == 1, "it runs every engine frame")
        loop = fn
    end
    dofile(path)
    check(loop ~= nil, "it registered its frame loop")
    for i = 1, 5 do
        set_frame(1000 + i)
        clock = clock + 1 / 60
        loop()
        loop() -- a second call in the same engine frame sends nothing
    end
    local first_five = #written

    -- the game pauses (its pause menu): she hides within a tenth of a second, and comes back with the game
    local sent = #written
    world.paused = true
    for i = 1, 10 do
        set_frame(2000 + i)
        clock = clock + 1 / 60
        loop()
    end
    local during = table.concat(written, "", sent + 1)
    check(during:find("V 0\n", 1, true) ~= nil and select(2, during:gsub("\nC ", "")) <= 6,
        "paused: she is hidden (V 0) within 0.1 s (" .. during:gsub("\n", " | "):sub(1, 120) .. ")")
    world.paused = false
    for i = 1, 10 do
        set_frame(3000 + i)
        clock = clock + 1 / 60
        loop()
    end
    check(table.concat(written, "", #written - 1):find("V 1\n", 1, true) ~= nil, "unpaused: she is back")
    io.open, os.clock = real_open, real_clock

    local all = table.concat(written)
    check(all:find("I astra.unreal TestGame\n", 1, true) ~= nil, "it says who it is")
    check(all:find("\nE unreal\n", 1, true) ~= nil, "it says the game is an Unreal game (the add-on draws her before its tonemapper)")
    local cams, avatars, last_c = 0, 0, nil
    for l in table.concat(written, "", 1, first_five):gmatch("[^\n]+") do
        if l:sub(1, 2) == "C " then cams, last_c = cams + 1, l end
        if l:sub(1, 2) == "A " then avatars = avatars + 1 end
    end
    check(cams == 5 and avatars == 5, "one avatar and one camera per engine frame (" .. cams .. ", " .. avatars .. ")")
    check(last_c and last_c:find("^C 1005 7%.0000 2%.6000 18%.0000 ") ~= nil, "the camera: frame, glTF metres (" .. tostring(last_c) .. ")")
    check(last_c and last_c:find(" 90%.0000 h 0%.00000 0%.1000$") ~= nil, "the camera: fov 90 horizontal, near 0.1 m")
    -- her feet: at the capsule's bottom (188 - 88 cm = 1 m up)
    local a = all:match("A [^\n]+")
    local f = {}
    for w in a:gmatch("%S+") do f[#f + 1] = w end
    check(#f == 16 and near(tonumber(f[3]), 1.0, 0.05), "her feet are on the player's ground (" .. a .. ")")
    local seen_log = false
    for _, s in ipairs(logs) do if s:find("[AstraUE] connected", 1, true) then seen_log = true end end
    check(seen_log, "it logs the connection")
    if lines_out then
        local out = assert(real_open(lines_out, "wb"))
        out:write(all)
        out:close()
    end
end

-------------------------------------------------------------------------------- the ground, traced through UE4SS's stub
do
    local written = {}
    local fake_pipe = { write = function(self, s) written[#written + 1] = s return self end, setvbuf = function() end, close = function() end }
    local real_open, real_clock, real_print = io.open, os.clock, print
    io.open = function(name, mode)
        if name == M.PIPE then return fake_pipe end
        return real_open(name, mode)
    end
    local clock = 200.0
    os.clock = function() return clock end
    local logs = {}
    print = function(s) logs[#logs + 1] = s end
    local world = make_world()
    world.ground = 130 -- the ground under her spot is 30 cm above the player's feet (100): a slope
    local loop
    LoopInGameThreadAfterFrames = function(_, fn) loop = fn end
    dofile(path)
    for i = 1, 120 do
        world.frame = 7000 + i
        clock = clock + 1 / 60
        loop()
    end
    local a = table.concat(written):match("A [^\n]+\n$") or table.concat(written):match(".*(A [^\n]+)")
    local f = {}
    for w in a:gmatch("%S+") do f[#f + 1] = w end
    check(near(tonumber(f[3]), 1.3, 0.02), "her feet on the traced ground, 1.3 m (" .. a .. ")")
    check(world.traces >= 2 * 4 and world.traces <= 2 * 20 + 1 + M.SUN_RAYS + 10 * (M.SUN_RAYS_AT_ONCE - 1), "rate-limited: " .. world.traces .. " traces in 2 s")
    check(world.trace_args.ignore_self == true and world.trace_args.channel == M.TRACE_CHANNEL, "traces on the Visibility channel, ignoring the player")
    -- the sun: found once in 2 s (not each frame), a light line ~5 times a second, the brighter light, in sun
    local text = table.concat(written)
    local lines = {}
    for l in text:gmatch("L [^\n]+") do lines[#lines + 1] = l end
    check(world.finds == 1, "the sun is searched for once in 2 s (" .. world.finds .. ")")
    check(#lines >= 8 and #lines <= 12, "a light line about 5 times a second (" .. #lines .. " in 2 s)")
    local lf = {}
    for w in (lines[#lines] or ""):gmatch("%S+") do lf[#lf + 1] = w end
    check(#lf == 9 and tonumber(lf[3]) > 0.6 and near(tonumber(lf[9]), 1), "the sun's line: 40 degrees up, she is in it (" .. tostring(lines[#lines]) .. ")")
    local said = false
    for _, s in ipairs(logs) do if s:find("the game's sun: DirectionalLightComponent /Game/Maps/Test.Test:PersistentLevel.Sun.Light", 1, true) then said = true end end
    check(said, "it says which light is the sun")
    -- something between her and the sun: in shade
    world.sun_blocked = true
    for i = 1, 90 do -- every ray asked again
        world.frame = 7500 + i
        clock = clock + 1 / 60
        loop()
    end
    lines = {}
    for l in table.concat(written):gmatch("L [^\n]+") do lines[#lines + 1] = l end
    lf = {}
    for w in lines[#lines]:gmatch("%S+") do lf[#lf + 1] = w end
    check(near(tonumber(lf[9]), 0), "a roof between her and the sun: visible 0 (" .. lines[#lines] .. ")")
    world.sun_blocked = false
    -- the sun found stays found: no search while it is valid (FindAllOf walks every object - a hitch every 5 s before)
    for i = 1, 12 * 60 do
        world.frame = 9000 + i
        clock = clock + 1 / 60
        loop()
    end
    check(world.finds == 1, "a valid sun is not searched for again (" .. world.finds .. " searches in 14 s)")
    -- ...until it is gone (a level change): searched for at once
    world.lights_valid = false
    for i = 1, 30 do
        world.frame = 11000 + i
        clock = clock + 1 / 60
        loop()
    end
    check(world.finds == 2, "the sun gone: searched for again (" .. world.finds .. ")")
    world.lights_valid = true
    -- a game where the call fails: logged once, never called again, she stands on the player's ground
    world.trace_error = true
    local before = world.traces
    for i = 1, 90 do
        world.frame = 8000 + i
        clock = clock + 1 / 60
        loop()
    end
    local said = 0
    for _, s in ipairs(logs) do if s:find("cannot trace the ground", 1, true) then said = said + 1 end end
    check(said == 1 and world.traces == before + 1, "a failing trace: said once, not called again (" .. said .. ", " .. (world.traces - before) .. ")")
    a = table.concat(written):match(".*(A [^\n]+)")
    f = {}
    for w in a:gmatch("%S+") do f[#f + 1] = w end
    check(near(tonumber(f[3]), 1.0, 0.05), "after that: the player's ground, 1.0 m (" .. a .. ")")
    io.open, os.clock, print = real_open, real_clock, real_print
end

-------------------------------------------------------------------------------- a level with no directional light
do
    local fake_pipe = { write = function(self) return self end, setvbuf = function() end, close = function() end }
    local real_open, real_clock, real_print = io.open, os.clock, print
    io.open = function(name, mode)
        if name == M.PIPE then return fake_pipe end
        return real_open(name, mode)
    end
    local clock = 900.0
    os.clock = function() return clock end
    print = function() end
    local world = make_world()
    world.no_lights = true
    local loop
    LoopInGameThreadAfterFrames = function(_, fn) loop = fn end
    dofile(path)
    local function run(seconds)
        for _ = 1, math.floor(seconds * 30) do
            world.frame = world.frame + 1
            clock = clock + 1 / 30
            loop()
        end
    end
    run(130)
    local in_130 = world.finds
    check(in_130 <= 6, "no sun in the level: searched for less and less often (" .. in_130 .. " searches in 130 s, every 5 s would be 26)")
    -- a new level: searched for at once, the wait starts over
    world.level = world.level + 1
    run(3)
    check(world.finds == in_130 + 1, "a new level: the sun searched for again at once (" .. (world.finds - in_130) .. ")")
    run(6)
    check(world.finds == in_130 + 2, "...and again 5 s later, the wait started over (" .. (world.finds - in_130) .. ")")
    io.open, os.clock, print = real_open, real_clock, real_print
end

-------------------------------------------------------------------------------- Unreal 4: the sun's atmosphere flag under its old name
do
    local fake_pipe = { write = function(self) return self end, setvbuf = function() end, close = function() end }
    local real_open, real_clock, real_print = io.open, os.clock, print
    io.open = function(name, mode)
        if name == M.PIPE then return fake_pipe end
        return real_open(name, mode)
    end
    local clock = 700.0
    os.clock = function() return clock end
    local logs = {}
    print = function(s) logs[#logs + 1] = s end
    local world = make_world()
    world.ue4 = true
    local loop
    LoopInGameThreadAfterFrames = function(_, fn) loop = fn end
    dofile(path)
    for i = 1, 60 do
        world.frame = 12000 + i
        clock = clock + 1 / 60
        loop()
    end
    io.open, os.clock, print = real_open, real_clock, real_print
    local sun = false
    for _, s in ipairs(logs) do if s:find("the game's sun: DirectionalLightComponent /Game/Maps/Test.Test:PersistentLevel.Sun.Light", 1, true) then sun = true end end
    check(sun, "Unreal 4: the atmosphere's sun (bUsedAsAtmosphereSunLight) is the sun, though bAtmosphereSunLight does not exist")
end

-------------------------------------------------------------------------------- the player crouches, a whole run
do
    local written = {}
    local fake_pipe = { write = function(self, s) written[#written + 1] = s return self end, setvbuf = function() end, close = function() end }
    local real_open, real_clock, real_print = io.open, os.clock, print
    io.open = function(name, mode)
        if name == M.PIPE then return fake_pipe end
        return real_open(name, mode)
    end
    local clock = 900.0
    os.clock = function() return clock end
    local logs = {}
    print = function(s) logs[#logs + 1] = s end
    local world = make_world()
    local loop
    LoopInGameThreadAfterFrames = function(_, fn) loop = fn end
    dofile(path)
    for i = 1, 1500 do -- 25 s: standing, crouched from the 5th second to the 15th (the capsule 40, its middle 48 lower), standing
        local low = i > 300 and i <= 900
        world.pawn_half, world.pawn_loc = low and 40 or 88, { X = 1000, Y = 2000, Z = low and 140 or 188 }
        world.frame = 20000 + i
        clock = clock + 1 / 60
        loop()
    end
    io.open, os.clock, print = real_open, real_clock, real_print
    local lines, same = 0, true
    for _, w in ipairs(written) do
        for a in w:gmatch("A [^\n]+") do
            lines = lines + 1
            same = same and a:match("(%S+)$") == "1"
        end
    end
    local read, low = 0, false
    for _, l in ipairs(logs) do
        if l:find("the player's capsule", 1, true) then read = read + 1 end
        if l:find("her size x1.00, his capsule 40 of 88 cm", 1, true) then low = true end
    end
    check(lines > 1000 and same, "the player crouches and stands up: every line of hers keeps her size")
    check(read == 1, "... his mesh is read once, not at each crouch")
    check(low, "... and the log gives her size and his capsule as they are")
end

-------------------------------------------------------------------------------- no add-on: it still reads and logs the camera
do
    local real_open, real_clock, real_print = io.open, os.clock, print
    local clock = 500.0
    io.open = function(name, mode)
        if name == M.PIPE then return nil, "no such pipe" end
        return real_open(name, mode)
    end
    os.clock = function() return clock end
    local logs = {}
    print = function(s) logs[#logs + 1] = s end
    local world = make_world()
    local loop
    LoopInGameThreadAfterFrames = function(_, fn) loop = fn end
    dofile(path)
    for i = 1, 130 do
        world.frame = 5000 + i
        clock = clock + 1 / 60
        loop()
    end
    io.open, os.clock, print = real_open, real_clock, real_print
    local logged = false
    for _, s in ipairs(logs) do if s:find("[AstraUE] frame", 1, true) and s:find("camera 700 1800 260", 1, true) then logged = true end end
    check(logged, "without the add-on it still logs the camera it reads")
    for _, s in ipairs(logs) do if s:find("error", 1, true) then check(false, "no errors without the add-on: " .. s) end end
end

-------------------------------------------------------------------------------- no Pawn (GTA DE's Gameface): the view target
do
    local written, logs = {}, {}
    local fake_pipe = { write = function(self, s) written[#written + 1] = s return self end, setvbuf = function() end, close = function() end }
    local real_open, real_clock, real_print = io.open, os.clock, print
    io.open = function(name, mode)
        if name == M.PIPE then return fake_pipe end
        return real_open(name, mode)
    end
    local clock = 300.0
    os.clock = function() return clock end
    print = function(s) logs[#logs + 1] = s end
    local world = make_world({ no_pawn = true })
    local loop
    LoopInGameThreadAfterFrames = function(_, fn) loop = fn end
    dofile(path)
    world.view_target = world.object({
        K2_GetActorLocation = function() return { X = 500, Y = -200, Z = 90 } end,
        K2_GetActorRotation = function() return { Pitch = 0, Yaw = 180, Roll = 0 } end,
        GetVelocity = function() return { X = 0, Y = 0, Z = 0 } end,
    })
    world.view_target.GetFullName = function() return "BP_GTAViewTarget_C /Game/GTA3" end -- object() sets a default; override after
    for i = 1, 30 do
        world.frame = 6000 + i
        clock = clock + 1 / 60
        loop()
    end
    local cams, avatars = 0, 0
    for l in table.concat(written):gmatch("[^\n]+") do
        if l:sub(1, 2) == "C " then cams = cams + 1 end
        if l:sub(1, 2) == "A " then avatars = avatars + 1 end
    end
    check(cams == 30 and avatars == 30, "no Pawn, a view target: a camera and her placement every frame regardless (" .. cams .. ", " .. avatars .. ")")
    local c = table.concat(written):match(".*(C [^\n]+)")
    local cf = {}
    for w2 in c:gmatch("%S+") do cf[#cf + 1] = w2 end
    check(near(tonumber(cf[3]), 7.0) and near(tonumber(cf[4]), 2.6) and near(tonumber(cf[5]), 18.0),
        "no Pawn: the camera itself (pcm) is unaffected, still sent (" .. c .. ")")
    local a = table.concat(written):match(".*(A [^\n]+)")
    local f = {}
    for w2 in a:gmatch("%S+") do f[#f + 1] = w2 end
    -- the view target at 500,-200 looks along -X (yaw 180): its right is -Y - she is put 290 cm ahead (-X), 164 cm right
    check(near(tonumber(f[2]), 2.10, 0.02) and near(tonumber(f[3]), 0.90, 0.02) and near(tonumber(f[4]), -3.64, 0.02),
        "no Pawn, a view target: she is put near IT (in front of it at its right), not the camera (" .. a .. ")")
    local said_pcm = 0
    for _, s in ipairs(logs) do if s:find("camera manager:", 1, true) then said_pcm = said_pcm + 1 end end
    check(said_pcm == 1, "the camera manager's class is said once at start (" .. said_pcm .. ")")

    -- the game pauses: no camera (V 0) once paused() notices (its own 0.1 s cache), and the WHY diagnostic
    -- names the view target's class
    world.paused = true
    for i = 1, 30 do
        world.frame = 6100 + i
        clock = clock + 1 / 60
        loop()
    end
    check(written[#written] == "V 0\n", "paused: no camera, even with a view target (" .. tostring(written[#written]) .. ")")
    local said_why = false
    for _, s in ipairs(logs) do
        if s:find("no camera sent (paused)", 1, true) and s:find("pc.Pawn none", 1, true) and s:find("BP_GTAViewTarget_C", 1, true) then said_why = true end
    end
    check(said_why, "paused: WHY, with pc.Pawn's and the view target's class")
    io.open, os.clock, print = real_open, real_clock, real_print
end

-------------------------------------------------------------------------------- no Pawn and no view target: the camera alone
do
    local written, logs = {}, {}
    local fake_pipe = { write = function(self, s) written[#written + 1] = s return self end, setvbuf = function() end, close = function() end }
    local real_open, real_clock, real_print = io.open, os.clock, print
    io.open = function(name, mode)
        if name == M.PIPE then return fake_pipe end
        return real_open(name, mode)
    end
    local clock = 400.0
    os.clock = function() return clock end
    print = function(s) logs[#logs + 1] = s end
    local world = make_world({ no_pawn = true }) -- view_target left nil: no actor for the player at all
    local loop
    LoopInGameThreadAfterFrames = function(_, fn) loop = fn end
    dofile(path)
    for i = 1, 30 do
        world.frame = 7000 + i
        clock = clock + 1 / 60
        loop()
    end
    io.open, os.clock, print = real_open, real_clock, real_print
    local cams, avatars = 0, 0
    for l in table.concat(written):gmatch("[^\n]+") do
        if l:sub(1, 2) == "C " then cams = cams + 1 end
        if l:sub(1, 2) == "A " then avatars = avatars + 1 end
    end
    check(cams == 30 and avatars == 30, "no Pawn, no view target: a camera and her placement every frame all the same (" .. cams .. ", " .. avatars .. ")")
    -- put near the CAMERA (pos 700,1800,260 yaw 80) as near a Pawn: 290 cm along its look, 164 cm to its right
    -- (700 + 290 cos 80 - 164 sin 80, 1800 + 290 sin 80 + 164 cos 80)
    local a = table.concat(written):match(".*(A [^\n]+)")
    local f = {}
    for w2 in a:gmatch("%S+") do f[#f + 1] = w2 end
    check(near(tonumber(f[2]), 5.8885, 0.01) and near(tonumber(f[3]), 2.60, 0.01) and near(tonumber(f[4]), 21.1407, 0.01),
        "no Pawn, no view target: she is placed relative to the camera alone (" .. a .. ")")
end

-------------------------------------------------------------------------------- no camera manager at all: WHY, rate-limited
do
    local written, logs = {}, {}
    local fake_pipe = { write = function(self, s) written[#written + 1] = s return self end, setvbuf = function() end, close = function() end }
    local real_open, real_clock, real_print = io.open, os.clock, print
    io.open = function(name, mode)
        if name == M.PIPE then return fake_pipe end
        return real_open(name, mode)
    end
    local clock = 600.0
    os.clock = function() return clock end
    print = function(s) logs[#logs + 1] = s end
    local world = make_world({ no_pcm = true })
    local loop
    LoopInGameThreadAfterFrames = function(_, fn) loop = fn end
    dofile(path)
    for i = 1, 25 * 60 do
        world.frame = 9000 + i
        clock = clock + 1 / 60
        loop()
    end
    io.open, os.clock, print = real_open, real_clock, real_print
    local cams = 0
    for l in table.concat(written):gmatch("[^\n]+") do if l:sub(1, 2) == "C " then cams = cams + 1 end end
    check(cams == 0, "no camera manager: never a camera (" .. cams .. ")")
    local said = 0
    for _, s in ipairs(logs) do if s:find("no camera sent (no pcm)", 1, true) and s:find("pc.Pawn BP_PlayerController_C", 1, true) then said = said + 1 end end
    check(said >= 2 and said <= 3, "no camera manager: the WHY diagnostic, at most once every 10 s over 25 s (" .. said .. ")")
end

-------------------------------------------------------------------------------- the fov she is drawn with: the game's own projection
-- Mecha Chameleon drew her far too small (UE 5.6, its settings read "fov 90.0v"). A wrong axis
-- draws her ~0.56x (or 1.8x) her size; so the fov is measured from where the game itself projects two points.
do
    -- the pure measure, against an independent pinhole: any pitch/yaw/roll, any fov, any pixel size or scale
    local worst = 0
    for _, tv in ipairs({ math.tan(math.rad(17.5)), math.tan(math.rad(29.36)), 1.0, math.tan(math.rad(60)) }) do
        for _, size in ipairs({ { 2560, 1440 }, { 1280, 720 }, { 3440, 1440 }, { 1080, 1920 } }) do
            for _, r in ipairs({ { 0, 0, 0 }, { -15, 80, 0 }, { 60, -120, 0 }, { -40, 33, 90 }, { 10, 200, -35 } }) do
                local fx, fy, fz, ux, uy, uz = M.rotator_axes(r[1], r[2], r[3])
                local cam = { 500, -300, 120 }
                local function project(x, y, z)
                    local dx, dy, dz = x - cam[1], y - cam[2], z - cam[3]
                    local depth = dx * fx + dy * fy + dz * fz
                    if depth <= 0 then return nil end
                    return size[1] / 2, size[2] / 2 - ((dx * ux + dy * uy + dz * uz) / depth) / tv * (size[2] / 2)
                end
                local t = M.projected_tan_v(project, cam[1], cam[2], cam[3], fx, fy, fz, ux, uy, uz)
                worst = math.max(worst, t and math.abs(t - tv) / tv or 1)
            end
        end
    end
    check(worst < 1e-6, string.format("measured fov: exact for every pose, fov and view size (worst relative error %.2g)", worst))
    check(M.projected_tan_v(function() return nil end, 0, 0, 0, 1, 0, 0, 0, 0, 1) == nil, "measured fov: no answer, no measure")
    check(M.projected_tan_v(function() return 640, 360 end, 0, 0, 0, 1, 0, 0, 0, 0, 1) == nil, "measured fov: a degenerate answer is refused")
end

local function run_frames(opts, n, before, hers)
    local written = {}
    local fake_pipe = { write = function(self, str) written[#written + 1] = str return self end, setvbuf = function() end, close = function() end }
    local real_open, real_clock, real_print = io.open, os.clock, print
    io.open = function(name, mode)
        if name == M.PIPE then return fake_pipe end
        return real_open(name, mode)
    end
    local clock = 300.0
    os.clock = function() return clock end
    local logs = {}
    print = function(str) logs[#logs + 1] = str end
    local world = make_world(opts)
    if before then before(world) end
    local loop
    LoopInGameThreadAfterFrames = function(_, fn) loop = fn end
    dofile(path)
    for i = 1, n do
        world.frame = 9000 + i
        clock = clock + (world.clock_step and world.clock_step(i) or 1 / 60)
        if world.on_frame then world.on_frame(i) end
        local before_n = #written
        loop()
        if hers then
            for l in table.concat(written, "", before_n + 1):gmatch("A [^\n]+") do
                local f = {}
                for x in l:gmatch("%S+") do f[#f + 1] = tonumber(x) end
                hers[#hers + 1] = { f[1], f[3] } -- glTF x, z: UE x, y (metres; "A" itself is no number)
            end
        end
    end
    io.open, os.clock, print = real_open, real_clock, real_print
    local last_c
    for l in table.concat(written):gmatch("[^\n]+") do if l:sub(1, 2) == "C " then last_c = l end end
    local f = {}
    for x in (last_c or ""):gmatch("%S+") do f[#f + 1] = x end
    return f, world, logs, written
end
do
    -- Mecha Chameleon's case: its settings say MaintainYFOV ("90.0v"), but the game draws 90 degrees ACROSS a 16:9
    -- view (vertical 58.72): she is sent the drawn fov, not the settings' reading
    local tv = math.tan(math.rad(45)) * 1440 / 2560
    local f, world = run_frames({ axis = 0, draws = { tan_v = tv, w = 2560, h = 1440 } }, 10)
    check(f[13] == "v" and near(tonumber(f[12]), math.deg(2 * math.atan(tv)), 0.01),
        string.format("drawn fov: the game's own projection is sent (%s%s, want %.2fv)", tostring(f[12]), tostring(f[13]), math.deg(2 * math.atan(tv))))
    check(world.relative == true, "drawn fov: asked in the player's own view (letterboxing and split screens measure their view)")
    -- a game whose settings are right: the same fov as before, now measured
    local f2 = run_frames({ axis = 1, draws = { tan_v = tv, w = 1280, h = 720 } }, 10)
    check(near(tonumber(f2[12]), 58.72, 0.01) and f2[13] == "v", "drawn fov: a game read right before is drawn the same (" .. tostring(f2[12]) .. f2[13] .. ")")
    -- no answer this frame (a loading screen): the settings' fov, and it keeps asking
    local f3, world3 = run_frames({ axis = 0, draws = { tan_v = tv, w = 2560, h = 1440 } }, 40, function(w) w.draws_off = true end)
    check(f3[13] == "v" and near(tonumber(f3[12]), 90, 0.001) and (world3.projections or 0) >= 40,
        "drawn fov: no answer - the settings' fov, still asking every frame (" .. tostring(f3[12]) .. tostring(f3[13]) .. ", " .. tostring(world3.projections) .. ")")
    -- a game without the function: the settings' fov; after 2 s it is asked once a second, said once
    local f4, world4, logs4 = run_frames({ axis = 1 }, 600) -- the stub PlayerController has no ProjectWorldLocationToScreen
    local said = 0
    for _, l in ipairs(logs4) do if l:find("does not say where it draws", 1, true) then said = said + 1 end end
    check(f4[13] == "h" and near(tonumber(f4[12]), 90, 0.001) and said == 1, "drawn fov: no such function - the settings' fov, said once (" .. said .. ")")
    -- a long stretch without an answer, then answers again (an alt-tab, a long load): asked about once a second
    -- meanwhile, and measured again within a second of the game answering - never given up for good
    local asked_while_off
    local f5, world5 = run_frames({ axis = 0, draws = { tan_v = tv, w = 2560, h = 1440 } }, 900, function(w)
        w.draws_off = true
        w.on_frame = function(i)
            if i == 600 then asked_while_off, w.draws_off = w.projections, false end
        end
    end)
    check(asked_while_off ~= nil and asked_while_off < 120 + 12, "drawn fov: no answer for 10 s - asked about once a second after the first 2 s (" .. tostring(asked_while_off) .. " asks)")
    check(near(tonumber(f5[12]), math.deg(2 * math.atan(tv)), 0.01) and f5[13] == "v", "drawn fov: answers again - measured again (" .. tostring(f5[12]) .. tostring(f5[13]) .. ")")
    -- an orthographic camera: not measured (the measure is a pinhole's), the settings' fov
    local f6, world6 = run_frames({ axis = 1, ortho = true, draws = { tan_v = tv, w = 2560, h = 1440 } }, 120)
    check(f6[13] == "h" and (world6.projections or 0) == 0, "drawn fov: an orthographic camera is not measured (" .. tostring(world6.projections) .. " asks)")
    -- a NaN answer (a degenerate view) is no answer
    check(M.projected_tan_v(function() return 0 / 0, 0 / 0 end, 0, 0, 0, 1, 0, 0, 0, 0, 1) == nil, "drawn fov: a NaN answer is refused")
end

-------------------------------------------------------------------------------- the camera alone: its view turning is not him going
do
    -- no Pawn and no view target: his pace is the camera's own motion, which a third-person boom has whenever the view
    -- turns. A brisk look round (300 cm boom, 20 deg/s: the camera moves ~105 cm/s, past WALKING) is not him going; she
    -- stays. (Measured before her first stroll, 3 s at the earliest: a stroll is no reaction to the view.)
    local hers = {}
    run_frames({ no_pawn = true }, 170, function(w)
        w.on_frame = function(i)
            local yaw = i <= 20 and 0 or i <= 140 and 20 * (i - 20) / 60 or 40 -- a 40 degree look round, then still
            local yr = math.rad(yaw)
            w.cam_loc = { X = 1000 - math.cos(yr) * 300, Y = 2000 - math.sin(yr) * 300, Z = 260 }
            w.cam_rot = { Pitch = -15, Yaw = yaw, Roll = 0 }
        end
    end, hers)
    local moved = 0
    for i = 1, #hers do moved = math.max(moved, 100 * math.sqrt((hers[i][1] - hers[1][1]) ^ 2 + (hers[i][2] - hers[1][2]) ^ 2)) end
    check(#hers >= 170 and moved < 1, string.format("camera alone: a brisk view turn is not him going - she stays (moved %.1f cm)", moved))
    -- the camera carried forward (him walking, 150 cm/s): she follows
    local hers2 = {}
    run_frames({ no_pawn = true }, 600, function(w)
        w.on_frame = function(i)
            w.cam_loc = { X = 700 + 150 * i / 60, Y = 1800, Z = 260 }
            w.cam_rot = { Pitch = -15, Yaw = 0, Roll = 0 }
        end
    end, hers2)
    local went = 100 * (hers2[#hers2][1] - hers2[60][1])
    check(went > 300, string.format("camera alone: a camera carried forward is him going - she follows (%.0f cm)", went))
end

-------------------------------------------------------------------------------- 0.2.6: his speed is what he really does
do
    -- the pure measure: a report that agrees is taken; a report of ~0 while he moves is not; no report: the displacement;
    -- a teleport is no speed
    local st = {}
    local vx, vy
    for i = 0, 30 do vx, vy = M.real_velocity(st, 300 * i / 60, 0, 300, 0, i / 60) end
    check(near(vx, 300, 0.01) and near(vy, 0, 0.01), "his speed: a report that agrees is his speed")
    st = {}
    for i = 0, 30 do vx, vy = M.real_velocity(st, 300 * i / 60, 0, 0, 0, i / 60) end
    check(near(vx, 300, 3), string.format("his speed: a report of 0 while he walks 300 cm/s is not taken (%.1f)", vx))
    st = {}
    for i = 0, 30 do vx, vy = M.real_velocity(st, 0, 120 * i / 60, nil, nil, i / 60) end
    check(near(vy, 120, 2), string.format("his speed: no report - his displacement (%.1f)", vy))
    vx, vy = M.real_velocity(st, 100000, 0, 0, 0, 31 / 60)
    check(math.abs(vx) < 1 and math.abs(vy) < 200, string.format("his speed: a teleport is no speed (%.0f, %.0f)", vx, vy))
    -- standing still with a jittery position (a few mm a frame): no speed to speak of
    st = {}
    for i = 0, 120 do vx, vy = M.real_velocity(st, (i % 2) * 0.3, 0, 0, 0, i / 60) end
    check(math.sqrt(vx * vx + vy * vy) < M.GO_STOP, string.format("his speed: millimetre jitter is standing (%.1f cm/s)", math.sqrt(vx * vx + vy * vy)))
    -- review of 0.2.6: a 1 s hitch while he walks 300 cm/s (reported right) is no 3000 cm/s spike; a 15 m respawn while
    -- he stands (reported 0) is no sprint; a stretch with no sample (the actor did not answer) starts over
    local worst = 0
    st = {}
    local t, x = 0, 0
    for i = 1, 120 do
        local step = (i == 60) and 1.0 or 1 / 60
        t, x = t + step, x + 300 * step
        vx = M.real_velocity(st, x, 0, 300, 0, t)
        worst = math.max(worst, vx)
    end
    check(worst <= 300 * 1.5 + M.GO_START, string.format("his speed: a 1 s hitch is no spike (worst %.0f cm/s)", worst))
    st, worst = {}, 0
    for i = 1, 120 do
        vx = M.real_velocity(st, i == 60 and 1500 or (i > 60 and 1500 or 0), 0, 0, 0, i / 60)
        worst = math.max(worst, math.abs(vx))
    end
    check(worst < M.GO_STOP, string.format("his speed: a 15 m respawn is no speed (worst %.0f cm/s)", worst))
end
do
    -- the whole frame, Mecha Chameleon's pawn: GetVelocity says 0 while he walks 300 cm/s for 6 s - she keeps up, at
    -- his pace, never teleported
    local hers, speeds = {}, {}
    local _, world = run_frames({}, 420, function(w)
        w.on_frame = function(i)
            local x = 1000 + (i > 60 and 300 * (i - 60) / 60 or 0)
            w.pawn_loc = { X = x, Y = 2000, Z = 188 }
            w.pawn_vel = { X = 0, Y = 0, Z = 0 }
            w.cam_loc = { X = x - 300, Y = 1800, Z = 260 }
        end
    end, hers)
    local last = hers[#hers]
    local gap = math.sqrt((last[1] - 28) ^ 2 + (last[2] - 20) ^ 2) * 100 -- him: 1000 + 300 * 6 = 2800 cm, 2000 cm
    check(#hers >= 420 and gap < 400, string.format("a pawn whose GetVelocity says 0: she keeps up with him (%.0f cm away)", gap))
end
do
    -- her steps go by the game's frame time, not by when the tick happens to run: polled every 4 ms (no EngineTick) a
    -- tick lands anywhere in its frame - here the gaps alternate 4 and 29 ms while every frame is 1/60 s and he walks
    -- evenly - and she moved by uneven steps and shook (as seen in Cyberpunk)
    local hers = {}
    run_frames({}, 600, function(w)
        w.delta = 1 / 60
        w.clock_step = function(i) return i % 2 == 0 and 0.004 or 2 / 60 - 0.004 end
        w.on_frame = function(i)
            local x = 1000 + 300 * i / 60
            w.pawn_loc = { X = x, Y = 2000, Z = 188 }
            w.pawn_vel = { X = 300, Y = 0, Z = 0 }
            w.cam_loc = { X = x - 300, Y = 1800, Z = 260 }
        end
    end, hers)
    -- the last 3 s: she walks beside him, each step as long as the one before it
    local hi, jump, last = 0, 0, nil
    for k = #hers - 180, #hers do
        local d = math.sqrt((hers[k][1] - hers[k - 1][1]) ^ 2 + (hers[k][2] - hers[k - 1][2]) ^ 2) * 100
        hi, jump, last = math.max(hi, d), math.max(jump, math.abs(d - (last or d))), d
    end
    check(#hers >= 600 and hi > 3 and jump < 0.1,
        string.format("uneven ticks, even frames: her steps are even (%.2f cm a frame at most, %.3f from one to the next)", hi, jump))
end
do
    -- the camera's clock (the last field of its C line) is the sum of the game's own steps, whenever the ticks run; in
    -- real seconds, so a slowed world's steps are longer; and none where the game gives no step
    local function clocks(delta, rate)
        local _, _, _, written = run_frames({}, 120, function(w)
            w.delta, w.rate = delta, rate
            w.clock_step = function(i) return i % 2 == 0 and 0.004 or 2 / 60 - 0.004 end
        end)
        local out, lines = {}, 0
        for line in table.concat(written):gmatch("C [^\n]+") do
            local f = {}
            for x in line:gmatch("%S+") do f[#f + 1] = x end
            lines = lines + 1
            if #f == 17 then out[#out + 1] = tonumber(f[17]) end
        end
        return out, lines
    end
    for _, case in ipairs({ { 1 / 60, nil }, { 1 / 60, 1 }, { 1 / 120, 0.5 } }) do
        local c = clocks(case[1], case[2])
        local even = #c > 60
        for k = 2, #c do even = even and near(c[k] - c[k - 1], 1 / 60, 3e-5) end
        check(even, string.format("the camera's clock goes by the game's steps (rate %s)", tostring(case[2])))
    end
    local c, lines = clocks(nil, nil)
    check(#c == 0 and lines > 60, "no step from the game: the camera line has no clock")
end
do
    -- first person (the camera at his head) or third: she is put at the same place, in front of him at a side - in a
    -- first-person view she is seen arriving, and she never walks in his back to be lost there (no distance of hers
    -- depends on the camera any more: the old first-person scale is gone with the spot behind him)
    local spot = math.sqrt(M.APPEAR_AHEAD ^ 2 + M.APPEAR_SIDE ^ 2)
    local function placed_at(cam)
        local hers = {}
        run_frames({}, 3, function(w)
            w.cam_loc = cam
            w.cam_rot = { Pitch = 0, Yaw = 90, Roll = 0 }
        end, hers)
        return math.sqrt((hers[#hers][1] - 10) ^ 2 + (hers[#hers][2] - 20) ^ 2) * 100
    end
    local fp, tp = placed_at({ X = 1000, Y = 2000, Z = 238 }), placed_at({ X = 1000, Y = 1700, Z = 300 })
    check(near(fp, spot, 2) and near(tp, spot, 2), string.format("first or third person: she is put at the same place (%.0f, %.0f cm, want %.0f)", fp, tp, spot))
end

do
    -- her teleport through the whole glue: the pawn jumps 1 km (a fast travel) - the frame's ONE pipe write carries her
    -- A line, then T teleport_out, then the camera's C line (the add-on takes her pose, then the cues, then the camera);
    -- VANISH later another write carries T teleport_in with her A line at her new place near him; PUFF_DONE after it,
    -- T teleport_done. Her first appearance is a puff in too.
    local jump_at = 120
    local _, _, logs, written = run_frames({}, jump_at + 120, function(w)
        w.ground = 100
        w.pawn_loc = { X = 1000, Y = 2000, Z = 188 }
        w.on_frame = function(i)
            if i == jump_at then w.pawn_loc = { X = 101000, Y = 2000, Z = 188 } end
        end
    end)
    local cues = {}
    for n, chunk in ipairs(written) do
        for token in chunk:gmatch("\nT (%S+)") do cues[#cues + 1] = { token = token, write = n, chunk = chunk } end
    end
    local names = {}
    for _, c in ipairs(cues) do names[#names + 1] = c.token end
    check(table.concat(names, " ") == "teleport_in teleport_done teleport_out teleport_in teleport_done",
        "the glue: her first puff in, its done, then the jump's out, in, done - once each (" .. table.concat(names, " ") .. ")")
    local function order_ok(chunk, token)
        local a, t, c = chunk:find("\nA ", 1, true), chunk:find("\nT " .. token .. "\n", 1, true), chunk:find("\nC ", 1, true)
        return a ~= nil and t ~= nil and c ~= nil and a < t and t < c and select(2, chunk:gsub("\nT ", "")) == 1
    end
    local out, arrive
    for _, c in ipairs(cues) do
        if c.token == "teleport_out" then out = c end
        if c.token == "teleport_in" and out ~= nil and arrive == nil then arrive = c end
    end
    check(out ~= nil and order_ok(out.chunk, "teleport_out"), "the glue: the teleport frame's write is A, then T teleport_out, then C (" ..
        tostring(out and out.chunk:gsub("\n", " | ")) .. ")")
    check(arrive ~= nil and order_ok(arrive.chunk, "teleport_in"), "the glue: the arrival frame's write is A, then T teleport_in, then C")
    if out and arrive then
        local f = {}
        for x in out.chunk:match("\nA ([^\n]+)"):gmatch("%S+") do f[#f + 1] = tonumber(x) end
        local g = {}
        for x in arrive.chunk:match("\nA ([^\n]+)"):gmatch("%S+") do g[#g + 1] = tonumber(x) end
        -- the pawn looks along +Y (yaw 90): she is put 195 cm along +Y and 164 cm to its right (-X)
        check(f[1] < 20 and near(g[1], (101000 - M.APPEAR_SIDE) / 100, 0.02) and near(g[3], (2000 + M.APPEAR_AHEAD) / 100, 0.02),
            string.format("the glue: she vanishes where she stood (x %.2f m) and arrives near him (%.2f, %.2f m)", f[1], g[1], g[3]))
    end
    local said = 0
    for _, s in ipairs(logs) do if s:find("her teleport: teleport_out", 1, true) then said = said + 1 end end
    check(said == 1, "the glue: her teleport is logged (" .. said .. ")")
end

-------------------------------------------------------------------------------- the near plane: the camera's, else the engine's
do
    -- Mecha Chameleon's case: no per-camera near plane (POV -1), the engine's is 1 cm - the camera line carries 0.01 m
    local f = run_frames({ pov_near = -1, engine_near = 1 }, 5)
    check(f[15] ~= nil and near(tonumber(f[15]), 0.01, 1e-6), "near plane: no camera's own - the engine's NearClipPlane (" .. tostring(f[15]) .. " m)")
    -- a camera with its own near plane keeps it
    local f2 = run_frames({ pov_near = 25, engine_near = 1 }, 5)
    check(near(tonumber(f2[15]), 0.25, 1e-6), "near plane: a camera's own wins (" .. tostring(f2[15]) .. " m)")
    -- neither: 0 (the add-on's 10 cm)
    local f3 = run_frames({ pov_near = -1 }, 5)
    check(near(tonumber(f3[15]), 0, 1e-9), "near plane: none known - 0, the add-on assumes 10 cm (" .. tostring(f3[15]) .. ")")
end

-------------------------------------------------------------------------------- collision-aware walking + the ground fix
-- A pure-Lua stand-in for a capsule sweep against axis-aligned boxes in the XY plane (Z ignored - exercises
-- M.walk_collide/M.follow's logic without a game; the integration tests further down use the REAL stub's
-- CapsuleTraceSingle, which does the identical segment-vs-box test). boxes: {x1, y1, x2, y2}. Returns
-- (blocked, time) - time (0..1, the nearest hit) is read by fix #3's placement sweep (sweep_place); every
-- existing caller only reads the first value, so this is unchanged for them.
local function box_sweep(boxes, radius)
    radius = radius or 0
    return function(x1, y1, x2, y2)
        local best_t
        for _, b in ipairs(boxes) do
            local bx1, by1, bx2, by2 = b[1] - radius, b[2] - radius, b[3] + radius, b[4] + radius
            local dx, dy = x2 - x1, y2 - y1
            local tmin, tmax = 0, 1
            local function clip(p, q)
                if p == 0 then
                    if q < 0 then return false end
                elseif p < 0 then
                    local r = q / p
                    if r > tmax then return false end
                    if r > tmin then tmin = r end
                else
                    local r = q / p
                    if r < tmin then return false end
                    if r < tmax then tmax = r end
                end
                return true
            end
            if clip(-dx, x1 - bx1) and clip(dx, bx2 - x1) and clip(-dy, y1 - by1) and clip(dy, by2 - y1) and tmin <= tmax then
                if best_t == nil or tmin < best_t then best_t = tmin end
            end
        end
        if best_t ~= nil then return true, best_t end
        return false
    end
end

do
    -- fail-safe (A): `sweep == nil` and `nav == nil` (the call is missing, or was withdrawn after it threw) is
    -- BYTE FOR BYTE today's behaviour, not just "close enough" - every M.follow line the new parameters touch
    -- is skipped entirely. Driven with a player who moves, turns, stops and starts over 400 random frames.
    math.randomseed(20261020)
    for trial = 1, 5 do
        local her1, her2 = fresh_her(), fresh_her()
        local p = { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
        local now, diverged = 0, false
        for i = 1, 400 do
            p.x, p.y = p.x + (math.random() - 0.5) * 20, p.y + (math.random() - 0.5) * 20
            p.yaw = p.yaw + (math.random() - 0.5) * 10
            p.vx, p.vy = (math.random() - 0.5) * 300, (math.random() - 0.5) * 300
            now = now + 1 / 60
            M.follow(her1, p, 1 / 60, now)
            M.follow(her2, p, 1 / 60, now, nil, nil, nil)
            if her1.x ~= her2.x or her1.y ~= her2.y or her1.z ~= her2.z or her1.yaw ~= her2.yaw then diverged = true end
        end
        check(not diverged, string.format("fail-safe: sweep/nav omitted vs explicitly nil are byte-identical (trial %d)", trial))
    end
end

do
    -- the ground fix (B): an isolated prop (a crate/table/railing) near the player, who stays on the real
    -- floor - she must not end up standing ON it (she sometimes stayed on them). Modelled
    -- as a solid with a top face and NO bottom face registered (world_with's "s[4] = nil": nothing reads back
    -- as a ceiling above it, exactly the isolated-prop case M.OBJECT_BAND targets - see update_ground's doc).
    local function world_with(solids)
        return function(x, _, from, to)
            local best
            if from >= to then
                if from >= 0 and to <= 0 then best = 0 end
                for _, s in ipairs(solids) do
                    if x >= s[1] and x <= s[2] and s[3] <= from and s[3] >= to and (best == nil or s[3] > best) then best = s[3] end
                end
            else
                for _, s in ipairs(solids) do
                    if s[4] and x >= s[1] and x <= s[2] and s[4] >= from and s[4] <= to and (best == nil or s[4] < best) then best = s[4] end
                end
            end
            return best
        end
    end
    local crate = world_with({ { 150, 250, 75, nil } }) -- a 75 cm crate spanning x in [150, 250]
    local her, p, now, climbed = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 120, vy = 0, falling = false }, 0, false
    M.follow(her, p, 1 / 60, now, crate)
    for _ = 1, 600 do
        p.x = p.x + 2
        now = now + 1 / 60
        M.follow(her, p, 1 / 60, now, crate)
        if her.x >= 150 and her.x <= 250 and her.z > 10 then climbed = true end
    end
    check(not climbed and near(her.z, 0, 0.5), string.format("the ground fix: she never stands on a crate near the player's own floor (z %.1f)", her.z))
    -- the SAME fix on the teleport path (force = true): a teleport destination landing over the crate's
    -- footprint is accepted completely unconditionally before this fix - it must land on the real floor instead.
    local her2 = fresh_her()
    local p2 = { x = -90, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false } -- her spot (p.x + APPEAR_AHEAD = 200) lands inside [150,250]
    M.follow(her2, p2, 1 / 60, 0, crate)
    check(near(her2.z, 0, 0.5) and (her2.trace.objects or 0) > 0,
        string.format("the ground fix: a teleport landing over the crate lands on the floor, not on it (z %.1f, objects %s)",
            her2.z, tostring(her2.trace.objects)))
end

do
    -- a small room, most strolls end at its walls: after such a one she stands as long as after any other
    local sweep = box_sweep({ { -340, -340, 340, -300 }, { -340, 300, 340, 340 }, { -340, -340, -300, 340 }, { 300, -340, 340, 340 } }, M.SWEEP_RADIUS)
    local rest, short, ends, cut = M.REST, math.huge, 0, 0
    M.REST = false
    for seed = 1, 6 do
        local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
        her.rng = seed * 7919
        for i = 1, 300 * 60 do
            local was, tx, ty = her.mode, her.roam_x, her.roam_y
            M.follow(her, p, 1 / 60, i / 60, nil, sweep)
            if was == "roam" and her.mode == "idle" then
                ends, short = ends + 1, math.min(short, her.idle_left)
                if dist(her, { x = tx, y = ty }) > 40 then cut = cut + 1 end
            end
        end
    end
    M.REST = rest
    check(cut > 5 and short >= M.STAND_MIN - 0.1, string.format("a small room: she stands %.1f s at least after a stroll (%d of %d ended at a wall)", short, cut, ends))
end

do
    M.TRAIL = false -- (he goes through a solid wall here: the slide and the rescue alone)
    -- collision (C): a wall with a gap, offset from her natural walking line - she must slide to find it. Ported
    -- in spirit from the Death Stranding follower's try_step/slide (astra.cpp:580-607): never straight through
    -- the wall, never stuck forever either (the gap IS reachable).
    local sweep = box_sweep({ { -20, -1000, 20, 300 }, { -20, 420, 20, 1000 } }, M.SWEEP_RADIUS) -- gap in y: [300, 420]
    local her, p, now, entered_wall, blocked = fresh_her(), { x = -400, y = 0, z = 0, yaw = 0, vx = 300, vy = 0, falling = false }, 0, false, 0
    M.follow(her, p, 1 / 60, now, nil, sweep) -- her lane beside him (y ~= 160-210) runs into the FIRST wall segment
    for _ = 1, 900 do
        p.x = math.min(p.x + 4, 400)
        p.vx = (p.x < 400) and 300 or 0
        now = now + 1 / 60
        M.follow(her, p, 1 / 60, now, nil, sweep)
        if her.x > -20 and her.x < 20 and (her.y < 300 or her.y > 420) then entered_wall = true end
        if her.collide_blocked then blocked = blocked + 1 end
    end
    check(not entered_wall, "collision: a wall with a gap - she never enters the solid part of it")
    check(blocked > 0 and her.x > 20 and her.stuck_teleports == nil, string.format("collision: a wall with a gap - she slides to it and through, without the stuck escape (her %.0f %.0f, %d blocked frames)", her.x, her.y, blocked))
    M.TRAIL = true
end

do
    -- collision + stuck (D): a SEALED wall (no gap) while the player keeps walking away - the TELEPORT distance
    -- threshold (2500 cm) would eventually rescue her anyway, but the stuck detector (astra.cpp:494-516, ported)
    -- must do it much sooner, and she must never have entered the wall first.
    local sweep = box_sweep({ { -20, -1000, 20, 1000 } }, M.SWEEP_RADIUS)
    local her, p, now, entered_wall = fresh_her(), { x = -500, y = 0, z = 0, yaw = 0, vx = 300, vy = 0, falling = false }, 0, false
    M.follow(her, p, 1 / 60, now, nil, sweep)
    local rescued_frame, said
    for i = 1, 600 do
        p.x = p.x + 5
        now = now + 1 / 60
        M.follow(her, p, 1 / 60, now, nil, sweep)
        if her.x > -20 and her.x < 20 then entered_wall = true end
        if (her.stuck_teleports or 0) > 0 and rescued_frame == nil then rescued_frame, said = i, her.put_said end
    end
    check(said ~= nil and said:find("stuck: ", 1, true) == 1, "collision + stuck: the puff says it was the stuck rule: " .. tostring(said))
    check(not entered_wall, "collision + stuck: a sealed wall, player walking away - she never enters it")
    check(rescued_frame ~= nil and rescued_frame / 60 < M.TELEPORT / 300,
        string.format("collision + stuck: rescued well before the raw TELEPORT distance would have caught it (%s frames)", tostring(rescued_frame)))
    check(her.puffs_out >= 1 and her.puffs_in >= 2 and her.x > 20, "collision + stuck: the rescue is a teleport in her puff, to his side of the wall")
end

do
    M.TRAIL = false -- (he goes through a solid wall here: the slide and the rescue alone)
    -- collision + stuck (E): a SEALED wall, the PLAYER past it STANDING STILL - raw distance (TELEPORT) never grows
    -- here; she walks up to him, is wedged with her goal over STUCK_DISTANCE beyond the wall, and the stuck rule puts
    -- her near him in a puff; she must still never enter the wall, and must be freed, not loop forever.
    local sweep = box_sweep({ { -20, -1000, 20, 1000 } }, M.SWEEP_RADIUS)
    local her, p, now, entered_wall = fresh_her(), { x = -500, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }, 0, false
    M.follow(her, p, 1 / 60, now, nil, sweep)
    for i = 1, 160 do -- he walks to the far side of the wall (x = 300, well past the [-20, 20] band), then stops
        p.x = math.min(p.x + 5, 300)
        p.vx = (p.x < 300) and 300 or 0
        now = now + 1 / 60
        M.follow(her, p, 1 / 60, now, nil, sweep)
    end
    local rescued_frame
    for i = 1, 900 do -- up to 15 s
        now = now + 1 / 60
        M.follow(her, p, 1 / 60, now, nil, sweep)
        if her.x > -20 and her.x < 20 then entered_wall = true end
        if (her.stuck_teleports or 0) > 0 and rescued_frame == nil then rescued_frame = i end
    end
    check(not entered_wall, "collision + stuck: a sealed wall, player standing still - she never enters it")
    check(rescued_frame ~= nil and rescued_frame < 900, string.format("collision + stuck: a stationary player still frees her, not an infinite loop (%s frames)", tostring(rescued_frame)))
    M.TRAIL = true
end

do
    -- collision (F): never pushed into the player while sliding - a wall channels her toward him.
    local sweep = box_sweep({ { -20, -1000, 20, 1000 }, { 20, -1000, 300, -50 } }, M.SWEEP_RADIUS)
    local her, p, now, closest = fresh_her(), { x = -400, y = 0, z = 0, yaw = 0, vx = 300, vy = 0, falling = false }, 0, 1e9
    M.follow(her, p, 1 / 60, now, nil, sweep)
    for _ = 1, 600 do
        p.x = math.min(p.x + 4, 100)
        now = now + 1 / 60
        M.follow(her, p, 1 / 60, now, nil, sweep)
        closest = math.min(closest, math.sqrt((her.x - p.x) ^ 2 + (her.y - p.y) ^ 2))
    end
    check(closest > M.NEAR_PLAYER, string.format("collision: sliding along a channelling wall never pushes her into the player (closest %.0f cm)", closest))
end

do
    -- integration (G): the REAL stub's CapsuleTraceSingle against w.boxes, through the FULL game
    -- glue (tick()'s own kismet call shape, not a hand-rolled sweep) - a wall box sits across her usual
    -- walking offset the whole way; run_frames drives the whole tick(), not just M.follow.
    local _, world = run_frames({}, 480, function(w)
        w.ground = 0
        w.boxes = { { -1000, 50, 1000, 300 } } -- walls off her usual offset band (y in [50, 300]) the whole corridor
        w.pawn_loc = { X = -400, Y = 0, Z = 88 }
        w.on_frame = function(i)
            w.pawn_loc.X = math.min(w.pawn_loc.X + 3, 400)
            w.pawn_vel = { X = (w.pawn_loc.X < 400) and 180 or 0, Y = 0, Z = 0 }
        end
    end)
    check((world.capsule_calls or 0) > 0, string.format("integration: CapsuleTraceSingle is actually called through the real glue (%s calls)", tostring(world.capsule_calls)))
end

do
    -- integration (H), fail-safe: the stub's capsule sweep THROWS (a UE4SS build without this binding) - she
    -- must end up exactly where the SAME run with no wall at all would put her (today's behaviour resumes).
    local f1, world1 = run_frames({}, 200, function(w)
        w.ground = 0
        w.capsule_error = true
        w.boxes = { { -1000, 50, 1000, 300 } }
        w.pawn_loc = { X = -400, Y = 0, Z = 88 }
        w.on_frame = function(i) w.pawn_loc.X = w.pawn_loc.X + 3 w.pawn_vel = { X = 180, Y = 0, Z = 0 } end
    end)
    local f2, world2 = run_frames({}, 200, function(w)
        w.ground = 0 -- no boxes at all: today, unmodified
        w.pawn_loc = { X = -400, Y = 0, Z = 88 }
        w.on_frame = function(i) w.pawn_loc.X = w.pawn_loc.X + 3 w.pawn_vel = { X = 180, Y = 0, Z = 0 } end
    end)
    check((world1.capsule_calls or 0) > 0, "integration fail-safe: the throwing call is actually attempted (not skipped)")
    local said = false
    -- (logs are not captured here without `hers`/a logs sink in this call form; the throw's own effect - matching
    -- the no-wall run exactly - is the behavioural proof that today's behaviour resumed, see check below)
    check(f1[1] == f2[1] and f1[2] == f2[2], "integration fail-safe: a throwing capsule sweep ends up exactly where no sweep at all would (camera line matches)")
end

do
    -- integration (I), the nav stub: with NAV_QUERY off (the default) FindPathToLocationSynchronously is never
    -- asked, even with a navmesh there - a synchronous query hung Satisfactory's game thread - and she still
    -- comes along with him by the straight line.
    local hers = {}
    local _, world = run_frames({}, 120, function(w) -- 2 s at 60 fps
        w.ground = 0
        w.nav_points = { { X = 100, Y = 0, Z = 0 }, { X = 200, Y = 0, Z = 0 } }
        w.pawn_loc = { X = -400, Y = 0, Z = 88 }
        w.on_frame = function(i) w.pawn_loc.X = w.pawn_loc.X + 3 w.pawn_vel = { X = 180, Y = 0, Z = 0 } end
    end, hers)
    check(not M.NAV_QUERY and (world.nav_calls or 0) == 0,
        string.format("integration: the navmesh is never asked for a path while NAV_QUERY is off (%s calls in 2 s)", tostring(world.nav_calls)))
    check(#hers > 1 and hers[#hers][1] > hers[1][1], "integration: without the navmesh she still comes along with him")
    local _, world2 = run_frames({}, 60, function(w)
        w.ground = 0
        w.nav_error = true
        w.pawn_loc = { X = -400, Y = 0, Z = 88 }
        w.on_frame = function(i) w.pawn_loc.X = w.pawn_loc.X + 3 w.pawn_vel = { X = 180, Y = 0, Z = 0 } end
    end)
    check((world2.nav_calls or 0) == 0, "integration: a throwing navmesh lookup is asked once, then withdrawn for the session")
end

do
    -- fix #1 (J): the sweep is a TRACE CHANNEL query (CapsuleTraceSingle, M.TRACE_CHANNEL), never an object-type
    -- one (CapsuleTraceSingleForObjects) - RE-UE4SS#378's silently-empty ObjectTypes array, and an object-type
    -- query hitting Trigger volumes a channel trace does not (both named in main.lua's own comment). The player
    -- himself is the WorldContextObject with bIgnoreSelf = true, and ActorsToIgnore is empty - never a reliance
    -- on naming him there instead.
    local _, world = run_frames({}, 60, function(w)
        w.ground = 0
        w.boxes = { { -1000, 50, 1000, 300 } }
        w.pawn_loc = { X = -400, Y = 0, Z = 88 }
        w.on_frame = function(i) w.pawn_loc.X = w.pawn_loc.X + 3 w.pawn_vel = { X = 180, Y = 0, Z = 0 } end
    end)
    check((world.capsule_calls or 0) > 0, "fix #1: the capsule sweep is actually exercised")
    local a = world.capsule_args or {}
    check(a.context ~= nil and a.context.IsValid ~= nil, "fix #1: the sweep's WorldContextObject is the followed actor (the pawn/view target), not nil")
    check(a.channel == M.TRACE_CHANNEL, string.format("fix #1: the sweep is a TRACE CHANNEL query, M.TRACE_CHANNEL (got %s)", tostring(a.channel)))
    check(type(a.ignore) == "table" and #a.ignore == 0, string.format("fix #1: ActorsToIgnore is empty - bIgnoreSelf keeps the player out, not this array (got %s entries)", tostring(a.ignore and #a.ignore)))
    check(a.ignore_self == true, "fix #1: bIgnoreSelf is true")
end

do
    -- fix #2 (K): step allowance - a riser no taller than M.STEP_UP (20 cm, three of them: "stairs") never
    -- blocks her sweep; a 1 m box in the same spot still does. w.boxes' 5th field is the box's world-Z top
    -- (the stub's Z-aware CapsuleTraceSingle, see make_world's own comment); her feet stay flat at 0 throughout
    -- (w.ground = 0) - this is purely the horizontal sweep's own tolerance, independent of the ground ray.
    local function entered(hers, bx1, by1, bx2, by2)
        for _, h in ipairs(hers) do
            local x, y = h[1] * 100, h[2] * 100 -- glTF metres -> UE cm
            if x >= bx1 and x <= bx2 and y >= by1 and y <= by2 then return true end
        end
        return false
    end
    -- (in her lane: she walks beside him on his right, +Y here, about 180-290 cm out)
    local steps = { { 0, 30, 40, 330, 20 }, { 200, 30, 240, 330, 20 }, { 400, 30, 440, 330, 20 } }
    local hers = {}
    local _, world = run_frames({}, 400, function(w)
        w.ground = 0
        w.boxes = steps
        w.pawn_loc = { X = -400, Y = 0, Z = 88 }
        w.on_frame = function(i)
            w.pawn_loc.X = math.min(w.pawn_loc.X + 4, 900)
            w.pawn_vel = { X = (w.pawn_loc.X < 900) and 240 or 0, Y = 0, Z = 0 }
        end
    end, hers)
    check((world.capsule_calls or 0) > 0, "fix #2: the capsule sweep is actually exercised")
    for i, b in ipairs(steps) do
        check(entered(hers, b[1], b[2], b[3], b[4]), string.format("fix #2: a %d cm riser (step %d) never blocks her sweep", b[5], i))
    end
    local hers2 = {}
    run_frames({}, 400, function(w)
        w.ground = 0
        w.boxes = { { 0, 30, 40, 330, 100 } } -- same footprint, 1 m tall
        w.pawn_loc = { X = -400, Y = 0, Z = 88 }
        w.on_frame = function(i)
            w.pawn_loc.X = math.min(w.pawn_loc.X + 4, 900)
            w.pawn_vel = { X = (w.pawn_loc.X < 900) and 240 or 0, Y = 0, Z = 0 }
        end
    end, hers2)
    check(not entered(hers2, 0, 30, 40, 330), "fix #2: the same footprint, 1 m tall, still blocks her sweep")
end

do
    -- fix #3 (L): placement never lands her inside a wall. A wall sits squarely between the player and her
    -- spot (both her spot's line AND its mirror cross it, by construction) - she must end up on HIS side of
    -- it, never inside or past it, on first placement (s.placed == false, exactly the branch this fix changes).
    -- (her spot is in front of him, +X here: the wall crosses x in [70, 90]; she lands at his right, out of his
    -- personal space)
    local sweep = box_sweep({ { 70, -1000, 90, 1000 } }, M.SWEEP_RADIUS)
    local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
    M.follow(her, p, 1 / 60, 0, nil, sweep)
    local d = math.sqrt((her.x - p.x) ^ 2 + (her.y - p.y) ^ 2)
    check(her.x < 70, string.format("fix #3: a wall between him and her spot - she lands on his side of it (x %.1f)", her.x))
    check(not (her.x >= 70 and her.x <= 90), string.format("fix #3: never placed inside the wall itself (x %.1f)", her.x))
    check(d >= M.KEEP, string.format("fix #3: put on his side, still out of his personal space (dist %.1f)", d))

    -- without a sweep: she lands exactly at her spot, wall or not (no regression).
    local her2 = fresh_her()
    M.follow(her2, p, 1 / 60, 0, nil, nil)
    check(near(her2.x, M.APPEAR_AHEAD) and near(her2.y, M.APPEAR_SIDE), string.format("fix #3: without a sweep she lands exactly at her spot (x %.1f, y %.1f)", her2.x, her2.y))
end

do
    -- review fix (M): try_move's near-player veto must reject only SLIDE candidates, never the plain direct
    -- move - with no obstacle at all, walking near him (45 cm, well inside KEEP) while he moves away must never
    -- count as "blocked" or slow her, just because the veto's own clear_r check fired on a step that had nothing to do
    -- with an obstacle: she walks exactly as with no sweep at all.
    local function run(sweep)
        local her = fresh_her()
        her.placed, her.x, her.y, her.z, her.yaw, her.v = true, 45, 0, 0, 180, 0
        local p = { x = 0, y = 0, z = 0, yaw = 0, vx = 300, vy = 0, falling = false }
        local now, vs = 0, {}
        for i = 1, 240 do
            p.x = p.x + 5
            now = now + 1 / 60
            M.follow(her, p, 1 / 60, now, nil, sweep)
            vs[i] = her.v
        end
        return her, vs
    end
    local her, vs = run(function() return false end) -- never blocks: there is no obstacle in this test
    local _, plain = run(nil)
    local worst = 0
    for i = 1, #vs do worst = math.max(worst, math.abs(vs[i] - plain[i])) end
    check((her.blocked_frames or 0) == 0, string.format("review fix: no obstacle - a direct move near him is never read as blocked (blocked_frames %s)", tostring(her.blocked_frames)))
    check(worst < 1e-6 and vs[#vs] > 250, string.format("review fix: no obstacle - her pace near him is her pace with no sweep (worst diff %.3f, v %.1f)", worst, vs[#vs]))
end

do
    -- review fix (N): the stuck detector accumulates only on frames a sweep actually reported a block, never
    -- on raw distance from the spot alone - (a) an open-field sprint, sweep == nil, must be BYTE-IDENTICAL to
    -- today (never stuck: there is nothing to block her) even though she plateaus at her own speed cap and the
    -- gap to a 900 cm/s player never closes.
    local her = fresh_her()
    local p = { x = 0, y = 0, z = 0, yaw = 0, vx = 900, vy = 0, falling = false }
    local now = 0
    M.follow(her, p, 1 / 60, now, nil, nil)
    for _ = 1, 600 do -- 10 s
        p.x = p.x + 900 / 60
        now = now + 1 / 60
        M.follow(her, p, 1 / 60, now, nil, nil)
    end
    check((her.stuck_teleports or 0) == 0, string.format("review fix: a 10 s open-field sprint with no sweep is never read as stuck (stuck_teleports %s)", tostring(her.stuck_teleports)))
    -- the existing fail-safe test (sweep/nav omitted vs explicitly nil are byte-identical) already covers the
    -- "byte-identical to today" half of this at the top of the file; this one adds the SUSTAINED-sprint shape
    -- the review flagged specifically (a plateaued catch-up gap, not just 400 random frames).

    -- (b) DOCUMENTED LIMITATION (round-2 review, the conservative DS rule): wedged against a sealed wall with
    -- her goal only a little past it (WITHIN M.STUCK_DISTANCE) while he paces nearby, never running far enough
    -- away to cross that threshold - she is never teleported for this (the same limitation the Death Stranding
    -- follower itself has), but she must still never enter the wall; collision avoidance is unconditional,
    -- the stuck-rescue is the part that is bounded.
    local sweep = box_sweep({ { -20, -100000, 20, 100000 } }, M.SWEEP_RADIUS)
    local her2 = { placed = true, x = -54, y = 90, z = 0, yaw = 90, v = 0 }
    local p2, now2, entered_wall = { x = 286, y = 0, z = 0, yaw = 0, vx = 300, vy = 0, falling = false }, 0, false
    for i = 1, 600 do -- 10 s of pacing, always registering as "going"
        p2.x = 286 + 10 * math.sin(i * 0.3)
        p2.vx = 300 * ((i % 2 == 0) and 1 or -1)
        now2 = now2 + 1 / 60
        M.follow(her2, p2, 1 / 60, now2, nil, sweep)
        if her2.x > -20 and her2.x < 20 then entered_wall = true end
    end
    check(not entered_wall, "review fix: wedged within STUCK_DISTANCE of her spot while he paces - she never enters the wall")
    check((her2.stuck_teleports or 0) == 0, string.format("review fix: wedged within STUCK_DISTANCE of her spot - the documented limitation holds, never teleported for it (stuck_teleports %s)", tostring(her2.stuck_teleports)))

    -- (c) the round-2 defect itself: a 16 cm/s creep, cleanly SLIDING AROUND a small (40x40 cm) pillar sitting
    -- on her way - the round-1 gate ("any try_move failed this frame") teleported her twice in 20 s
    -- here, because it did not care whether the stall was a genuine wedge or a few ordinary slide-negotiation
    -- frames on an otherwise-fine detour. She starts already negotiating the pillar (placed, not swept-placed
    -- into it); 20 s of creeping past it must give zero stuck teleports.
    local sweep3 = box_sweep({ { 100, 70, 140, 110 } }, M.SWEEP_RADIUS)
    local her3 = { placed = true, x = 60, y = 90, z = 0, yaw = 90, v = 0 }
    local p3, now3 = { x = 200, y = 0, z = 0, yaw = 0, vx = 16, vy = 0, falling = false }, 0
    local any_blocked3 = false
    for _ = 1, 1200 do -- 20 s
        p3.x = p3.x + 16 / 60
        now3 = now3 + 1 / 60
        M.follow(her3, p3, 1 / 60, now3, nil, sweep3)
        if her3.collide_blocked then any_blocked3 = true end
    end
    check(any_blocked3, "review fix: the pillar creep actually negotiates a block (the test exercises the defect)")
    check((her3.stuck_teleports or 0) == 0, string.format("review fix: a 16 cm/s creep sliding cleanly around a small pillar - zero stuck teleports (stuck_teleports %s)", tostring(her3.stuck_teleports)))
end

do
    -- review fix (O): placement's last-resort "beside him" fallback was unswept and could land her inside a
    -- wall in a corridor narrower than her spot's own lateral reach. The player is centred in a 120 cm corridor
    -- (walls at |y| >= 60); her spot in front of him and its mirror reach for |y| = APPEAR_SIDE (past the walls)
    -- and fail, and so do the right-/left-side candidates - every swept candidate that reaches sideways fails; she
    -- must still never land inside either wall box.
    local walls = { { -100000, 60, 100000, 100000 }, { -100000, -100000, 100000, -60 } }
    local sweep = box_sweep(walls, M.SWEEP_RADIUS)
    local her = fresh_her()
    local p = { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
    M.follow(her, p, 1 / 60, 0, nil, sweep)
    local inside = her.y >= 60 - M.SWEEP_RADIUS or her.y <= -60 + M.SWEEP_RADIUS
    check(not inside, string.format("review fix: a 120 cm corridor, both swept side spots fail - she never lands inside a wall box (y %.1f)", her.y))
end

do
    -- She is left far behind, down a hill, and put near him at its top: the sweeps for her place are cast at HIS height.
    -- At hers they ran through the hill, no way was free, and she stood in his own spot.
    local her, now, low = fresh_her(), 0, 0
    local hill = function(x) return x > 2000 and 500 or 0 end
    local ground = function(x, _, top, bottom)
        local z = hill(x)
        return z <= top and z >= bottom and z or nil
    end
    local sweep = function(_, _, x2) -- (the glue's own reads her height as it is at the call, too)
        if her.z < hill(x2) - 50 then low = low + 1 return true, 0 end
        return false
    end
    M.follow(her, { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }, 1 / 60, now, ground, sweep)
    local p = { x = 6000, y = 0, z = 500, yaw = 0, vx = 0, vy = 0, falling = false }
    for _ = 1, 60 do
        now = now + 1 / 60
        M.follow(her, p, 1 / 60, now, ground, sweep)
    end
    check(her.puffs_in == 2 and near(her.z, 500, 1), string.format("he is up a hill, far off: she is put up there (z %.0f, %s puffs)", her.z, tostring(her.puffs_in)))
    check(dist(her, p) > M.NEAR_PLAYER and low == 0, string.format("...beside him, not in his own spot (%.0f cm off, %d sweeps under the ground)", dist(her, p), low))
end

do
    -- (P): he stands by a sealed wall (x in [100, 120]) for 2 minutes and she strolls about him. A stroll into the
    -- wall ends after STUCK_GIVEUP (she stands, never pressed against it until its 10 s are up); no stroll ever ends
    -- in a teleport (only coming along with him may); she never enters the wall; and the wall's slide never carries
    -- her into his personal space (at the old brain's 90 cm slide veto, it took her from 255 cm to 91 cm of him, where
    -- no stroll may start again: frozen until he walked off).
    local sweep = box_sweep({ { 100, -100000, 120, 100000 } }, M.SWEEP_RADIUS)
    local her, p, now = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }, 0
    M.follow(her, p, 1 / 60, now, nil, sweep)
    check(near(her.x, 0) and near(her.y, math.sqrt(M.APPEAR_AHEAD ^ 2 + M.APPEAR_SIDE ^ 2)),
        string.format("a wall in front of him: she is put at his right, as far as her spot in front (%.0f, %.0f)", her.x, her.y))
    local closest, gave_up, strolls, entered, last, began = 1e9, 0, 0, false, her.mode, 0
    for i = 1, 120 * 60 do
        now = now + 1 / 60
        local rx, ry, x0, y0 = her.roam_x, her.roam_y, her.x, her.y
        M.follow(her, p, 1 / 60, now, nil, sweep)
        if her.mode == "roam" and last ~= "roam" then strolls, began = strolls + 1, i end
        if last == "roam" and her.mode == "idle" and (i - began) / 60 < 9.5 and math.sqrt((rx - x0) ^ 2 + (ry - y0) ^ 2) >= 30 then gave_up = gave_up + 1 end
        if her.x > 100 - M.SWEEP_RADIUS + 1 and her.x < 120 then entered = true end
        closest = math.min(closest, math.sqrt(her.x ^ 2 + her.y ^ 2))
        last = her.mode
    end
    check(strolls >= 3 and gave_up >= 1, string.format("a stroll into a wall ends after STUCK_GIVEUP (%d strolls, %d given up)", strolls, gave_up))
    check((her.stuck_teleports or 0) == 0 and her.puffs_out == 0 and not entered, string.format("strolls by a wall: never a teleport, never in the wall (stuck_teleports %s)", tostring(her.stuck_teleports)))
    check(closest >= M.KEEP - 1, string.format("strolls by a wall: its slide never carries her into his personal space (closest %.0f cm)", closest))
end

do
    -- review fix (Q): M.OBJECT_BAND's retrace (from z - 1 down) must only REPLACE z when it actually finds
    -- something lower (a crate over a floor) - finding NOTHING there is not "no floor": on a continuous
    -- slope, the surface already found IS the only floor there is, and discarding it (the old code) sank her
    -- through her own real floor the moment she stood more than OBJECT_BAND above the player's own feet on
    -- one. A plain slope, height 0.6 * y: her spot's y is APPEAR_SIDE (164: p.yaw = 0, p.y = 0) - 98 cm up,
    -- comfortably past M.OBJECT_BAND (50) above the player's floor (0); walking beside him she stays on that side.
    local function slope(x, y, from, to)
        local h = 0.6 * y
        if from >= to then
            if h <= from and h >= to then return h end
        else
            if h >= from and h <= to then return h end
        end
        return nil
    end
    local her = fresh_her()
    local p = { x = 0, y = 0, z = 0, yaw = 0, vx = 120, vy = 0, falling = false }
    M.follow(her, p, 1 / 60, 0, slope)
    check(near(her.z, 0.6 * M.APPEAR_SIDE, 1), string.format("OBJECT_BAND fix: placed on a slope, she stands on it, not on the player's floor (z %.1f)", her.z))
    local now = 0
    for _ = 1, 300 do
        p.x = p.x + 2
        now = now + 1 / 60
        M.follow(her, p, 1 / 60, now, slope)
    end
    check(her.z > M.OBJECT_BAND and near(her.z, 0.6 * her.y, 3), string.format("OBJECT_BAND fix: walking on a slope, she stays on it, not on the player's floor (z %.1f at y %.0f)", her.z, her.y))
    -- the crate case (a solid WITH a bottom face registered separately, so the retrace DOES find the floor
    -- under it) must still give 0 - the "the ground fix (B)" tests above already cover this unchanged; this
    -- is the same assertion, inline, as the two-sided confirmation this fix's own test asks for.
    local function world_with(solids)
        return function(x, _, from, to)
            local best
            if from >= to then
                if from >= 0 and to <= 0 then best = 0 end
                for _, s in ipairs(solids) do
                    if x >= s[1] and x <= s[2] and s[3] <= from and s[3] >= to and (best == nil or s[3] > best) then best = s[3] end
                end
            end
            return best
        end
    end
    local crate = world_with({ { 150, 250, 75 } })
    local her2 = fresh_her()
    local p2 = { x = 0, y = 0, z = 0, yaw = 0, vx = 120, vy = 0, falling = false }
    M.follow(her2, p2, 1 / 60, 0, crate)
    for _ = 1, 300 do
        p2.x = p2.x + 2
        M.follow(her2, p2, 1 / 60, _ / 60, crate)
    end
    check(near(her2.z, 0, 0.5), string.format("OBJECT_BAND fix: the crate case still gives 0 (z %.1f)", her2.z))
end

do
    -- review fix (R), round 2 (round 3: never his EXACT position, not "never within M.SWEEP_RADIUS" - that
    -- guarantee was dropped by the round-3 fix below, in favour of never freezing her in a tight space; see
    -- review fix (U)). A tight room (170 cm) can leave every one of the five swept candidates short of
    -- near_player; the old code then fell back to his exact position, inside his own capsule. Now it keeps the
    -- best PARTIAL result among the five - whichever reached the most free distance - never his exact (p.x, p.y).
    -- Checked from BOTH a far-away start (well past M.TELEPORT) and an already-nearby one (same XY, just far
    -- enough on Z to trip FLOOR_APART) - the cascade's own candidates do not depend on where she started, and must
    -- not. Either way she first vanishes where she is, and is put VANISH later.
    local walls = {
        { 85, -1000, 1086, 1000 }, { -1086, -1000, -85, 1000 }, -- right / left
        { -1000, 85, 1000, 1086 }, { -1000, -1086, 1000, -85 }, -- top / bottom (a 170 cm square room)
    }
    local sweep = box_sweep(walls, M.SWEEP_RADIUS)
    local function check_room(her, p, label)
        local frames = 0
        repeat
            frames = frames + 1
            M.follow(her, p, 1 / 60, frames / 60, nil, sweep)
        until (her.puffs_in or 0) > 0 or frames > 60
        check(her.puffs_out == 1 and her.puffs_in == 1, string.format("review fix: a 170 cm room (%s) - she is put there in her puff", label))
        local dist = math.sqrt((her.x - p.x) ^ 2 + (her.y - p.y) ^ 2)
        check(dist >= 1.0, string.format("review fix: a 170 cm room (%s) - never his exact position (dist %.2f)", label, dist))
        local inside = false
        for _, b in ipairs(walls) do
            if her.x >= b[1] - M.SWEEP_RADIUS and her.x <= b[3] + M.SWEEP_RADIUS and her.y >= b[2] - M.SWEEP_RADIUS and her.y <= b[4] + M.SWEEP_RADIUS then inside = true end
        end
        check(not inside, string.format("review fix: a 170 cm room (%s) - never inside a wall (her %.1f, %.1f)", label, her.x, her.y))
    end
    check_room({ placed = true, x = 5000, y = 5000, z = 0, yaw = 0, v = 0 }, -- far away, past M.TELEPORT
        { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }, "far away")
    check_room({ placed = true, x = 200, y = 200, z = 1000, yaw = 0, v = 0 }, -- nearby XY, floor-apart on Z
        { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }, "already nearby")
end

do
    -- review fix (S), round 2, made CONSERVATIVE in round 3: M.OBJECT_BAND's keep-z (fe33078) cannot tell a
    -- continuous slope/balcony from an isolated object over a void - "nothing lower found" reads the same
    -- for both. Round 2's continuity check (comparing the midpoint to the AVERAGE of her and his heights)
    -- discarded two legitimate cases too eagerly: a balcony reached by stairs NOT on the straight line to the
    -- player (the midpoint over the straight line is open air, so it finds nothing - never evidence of
    -- anything) and a player who is airborne or on a ladder (p.z is not a floor height at all there). Round 3:
    -- discard z ONLY on CLEAR evidence - he is not falling AND the midpoint actually finds a surface AND that
    -- surface reads within M.OBJECT_CONTINUITY of HIS OWN height (p.z, not the average) - a floor at his
    -- level right beside her raised one. Every other case keeps z. M.update_ground is called directly here
    -- (not through M.follow) to isolate the ground logic from the placement cascade's own spot math.

    -- a hillside rising ahead of him: her spot is above the whole trace window (put at his height there she stood inside
    -- the hill and sank to her neck as she strolled up it, Astroneer). She looks from LOOK_UP higher and stands on it -
    -- whether a ray from inside meets the hill's surface (both sides) or not (one side)
    for _, case in ipairs({ { false, 1 }, { true, 1 }, { false, 2.25 } }) do
        local both, size = case[1], case[2]
        local function hill(x, y, from, to)
            local h = 0.6 * x
            if from >= to then
                if h <= from and h >= to then return h end
            elseif both and h >= from and h <= to then
                return h
            end
            return nil
        end
        local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false, half_height = M.REF_HALF_HEIGHT * size }
        local now = 0
        M.follow(her, p, 1 / 60, now, hill)
        local first = her.z - 0.6 * her.x
        local worst = 0
        for i = 1, 10 * 60 do
            now = now + 1 / 60
            M.follow(her, p, 1 / 60, now, hill)
            if i > 60 then worst = math.max(worst, math.abs(her.z - 0.6 * her.x)) end
        end
        local kind = (both and "(a ray from inside meets it" or "(a ray from inside passes") .. (size > 1 and ", a big player)" or ")")
        check(her.x > 100 and math.abs(first) < 1, string.format("put on a hillside above the trace window: she stands on it %s (%.0f cm off)", kind, first))
        check(worst < 15, string.format("... and stays on it as she strolls about %s (worst %.0f cm)", kind, worst))
    end

    -- a building: a hole in the floor at her spot, and an upper floor over it all (a slab, or one plane seen from above
    -- only). Looking from higher finds the upper floor: never hers - a ceiling over her (a slab), a floor at his level
    -- between them (the OBJECT_BAND rule), or, the hole reaching to his feet, no rise toward it (RISE_SHARE)
    local function upstairs(hole_from, slab)
        return function(x, y, from, to)
            local hole = x > hole_from and x < 450 and y > -350 and y < 350
            if from >= to then
                if 280 <= from and 280 >= to then return 280 end
                if not hole and 0 <= from and 0 >= to then return 0 end
            elseif slab and 250 >= from and 250 <= to then
                return 250
            end
            return nil
        end
    end
    check(M.surface(upstairs(150, true), 300, 0, 0, 100, -300, 1) == nil, "looking from higher: an upper floor over a slab's underside is a ceiling")
    check(M.surface(upstairs(150, false), 300, 0, 0, 100, -300, 1) == 280, "looking from higher: one plane seen from above only is found (the other rules judge it)")
    for _, case in ipairs({ { 150, true }, { 150, false }, { 50, true }, { 50, false } }) do
        local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
        M.follow(her, p, 1 / 60, 0, upstairs(case[1], case[2]))
        check(her.z < 100, string.format("a hole from %d cm, an upper floor over it (%s): she is not put upstairs (%.0f cm)", case[1],
            case[2] and "a slab" or "one plane", her.z))
    end


    -- (i) the slope still stands at 54 cm (fe33078's own case, unaffected: the slope's midpoint reads neither
    -- nil nor close to p.z, so it never qualifies as "clear evidence").
    local function slope(x, y, from, to)
        local h = 0.6 * y
        if from >= to then
            if h <= from and h >= to then return h end
        else
            if h >= from and h <= to then return h end
        end
        return nil
    end
    local s1, p1 = { x = 0, y = 90, z = 54, trace = {} }, { x = 0, y = 0, z = 0, falling = false }
    M.update_ground(s1, p1, 0, slope, true)
    check(near(s1.ground, 54, 1), string.format("OBJECT_BAND continuity: a slope still stands at 54 cm (ground %s)", tostring(s1.ground)))

    -- (ii) the crate over a floor (the ground fix (B)'s own case) still gives 0 - the retrace finds the real
    -- floor directly, the continuity check never even runs.
    local function crate_over_floor(x, y, from, to)
        local best
        if from >= to then
            if 0 <= from and 0 >= to then best = 0 end
            if x >= 150 and x <= 250 and 75 <= from and 75 >= to and (best == nil or 75 > best) then best = 75 end
        end
        return best
    end
    local s2, p2 = { x = 200, y = 0, z = 75, trace = {} }, { x = 0, y = 0, z = 0, falling = false }
    M.update_ground(s2, p2, 0, crate_over_floor, true)
    check(near(s2.ground, 0, 0.5), string.format("OBJECT_BAND continuity: a crate over a floor still gives 0 (ground %s)", tostring(s2.ground)))

    -- (iii) a crate at a pit's edge WITH a floor at HIS OWN level somewhere between them (the clear-evidence
    -- case) - the retrace at HER position finds nothing (no floor under the crate itself), but the midpoint
    -- between her and him finds the pit floor, at his own height: an object, not a slope - she must not
    -- stand on the crate.
    local function pit_with_floor(x, y, from, to)
        local best
        if from >= to then
            if x >= 250 and x <= 400 and -90 <= from and -90 >= to then best = -90 end -- the pit floor (not under the crate)
            if x >= 150 and x <= 250 and 75 <= from and 75 >= to and (best == nil or 75 > best) then best = 75 end
        end
        return best
    end
    local s3, p3 = { x = 200, y = 0, z = 75, trace = {} }, { x = 320, y = 0, z = -90, falling = false }
    M.update_ground(s3, p3, 0, pit_with_floor, true)
    check(not near(s3.ground, 75, 1), string.format("OBJECT_BAND continuity: a crate at a pit's edge, a floor at his level between them - she does not stand on the crate (ground %s)", tostring(s3.ground)))

    -- (iii-b) the PURE void case (review round 4: round 3 reopened it): a crate at a pit's edge, nothing under it
    -- and nothing at the midpoint either (the pit), him down in the pit - she must not stand on the crate.
    local function pit_with_crate(x, y, from, to)
        local best
        if from >= to then
            if (x < 150 or x > 400) and 0 <= from and 0 >= to then best = 0 end -- the floor outside the pit
            if x >= 150 and x <= 250 and 75 <= from and 75 >= to and (best == nil or 75 > best) then best = 75 end
        end
        return best
    end
    local s6, p6 = { x = 200, y = 0, z = 75, trace = {} }, { x = 320, y = 0, z = -90, falling = false }
    M.update_ground(s6, p6, 0, pit_with_crate, true)
    check(not near(s6.ground, 75, 1), string.format("OBJECT_BAND continuity: a crate over a pure void, him in the pit - she does not stand on the crate (ground %s)", tostring(s6.ground)))

    -- (iv) a balcony reached by stairs NOT on the straight line to the player - the midpoint along that
    -- straight line is open air (nil): the ambiguous case, and the POLICY is that she stays on HIS floor, not the
    -- balcony (a modest companion, never one on a floating crate - main.lua's comment).
    local function balcony_offline(x, y, from, to)
        if from >= to then
            if x >= 0 and x <= 50 and y >= 0 and y <= 50 and 75 <= from and 75 >= to then return 75 end -- the balcony
            if x >= 150 and x <= 250 and y >= 150 and y <= 250 and 0 <= from and 0 >= to then return 0 end -- the ground, near the (off-line) stairs
        end
        return nil
    end
    local s4, p4 = { x = 25, y = 25, z = 75, trace = {} }, { x = 200, y = 200, z = 0, falling = false }
    M.update_ground(s4, p4, 0, balcony_offline, true)
    check(not near(s4.ground, 75, 1), string.format("OBJECT_BAND continuity: a balcony off the straight-line stairs - unclear, she stays on his floor (ground %s)", tostring(s4.ground)))

    -- (v) him airborne (or on a ladder) over the SAME "clear evidence" geometry as (iii) - even a floor
    -- reading right at his height must not count while p.z is not a floor height at all: she keeps z.
    local s5, p5 = { x = 200, y = 0, z = 75, trace = {} }, { x = 320, y = 0, z = -90, falling = true }
    M.update_ground(s5, p5, 0, pit_with_floor, true)
    check(near(s5.ground, 75, 1), string.format("OBJECT_BAND continuity: him airborne - she keeps z (ground %s)", tostring(s5.ground)))
end

do
    M.TRAIL = false -- (he goes through a solid wall here: the slide and the rescue alone)
    -- (T): a small sway of the PLAYER must not keep re-arming a genuinely sealed-off walk-up. He walks past a sealed
    -- wall and stands there swaying +-30 cm (never going anywhere); she is wedged on the other side with her goal past
    -- STUCK_DISTANCE. His sway moves her goal, never nearer by STUCK_IMPROVE than its best: she is still put near him
    -- in her puff, about as soon as with him standing still (collision + stuck (E)).
    local sweep = box_sweep({ { -20, -1000, 20, 1000 } }, M.SWEEP_RADIUS)
    local her, p, now = fresh_her(), { x = -500, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }, 0
    M.follow(her, p, 1 / 60, now, nil, sweep)
    for _ = 1, 160 do
        p.x = math.min(p.x + 5, 300)
        now = now + 1 / 60
        M.follow(her, p, 1 / 60, now, nil, sweep)
    end
    local rescued
    for i = 1, 900 do -- 15 s
        p.x = 300 + 30 * math.sin(i * 0.03)
        now = now + 1 / 60
        M.follow(her, p, 1 / 60, now, nil, sweep)
        if rescued == nil and (her.stuck_teleports or 0) > 0 then rescued = i end
    end
    check(rescued ~= nil and her.puffs_out >= 1 and her.x > 20, string.format("a sealed-off walk-up with the player swaying +-30 cm still rescues her, in her puff (after %s frames)", tostring(rescued)))
    M.TRAIL = true
end

do
    -- review fix (U), round 3: "stay put" was a PERMANENT no-op in a tight space - she is already placed in
    -- a 170 cm room and the player paces nearby; her goal sat past M.STUCK_DISTANCE, the stuck timer fired
    -- every ~M.STUCK_SECONDS, and each "rescue" landed her at s.x, s.y (unchanged) while still resetting the
    -- stuck bookkeeping and counting a teleport - frozen for the whole session, every single "rescue" a
    -- no-op. Fix A: never stay put - the best PARTIAL candidate (whichever reached the most free distance)
    -- is used for a RE-placement too, offset by 1 cm along its own direction if even that is under 1 cm free
    -- (still never his exact position). Fix B (belt and braces): a placement that moves her under 1 cm does
    -- not count a teleport - it was never a real rescue.
    local half = 85
    local walls = {
        { half, -1000, half + 1000, 1000 }, { -half - 1000, -1000, -half, 1000 },
        { -1000, half, 1000, half + 1000 }, { -1000, -half - 1000, 1000, -half },
    }
    local sweep = box_sweep(walls, M.SWEEP_RADIUS)
    -- placed in a far corner of the room from the natural spot direction, so to_spot clears STUCK_DISTANCE
    local her = { placed = true, x = 45, y = -29, z = 0, yaw = 0, v = 0 }
    local p = { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }
    local now, last_teleports, frozen_rescue, entered_wall = 0, her.stuck_teleports or 0, false, false
    for i = 1, 3600 do -- 60 s, a 3 cm circle at ~27 cm/s
        local ang = i * 2 * math.pi * 27 / (2 * math.pi * 3) / 60
        p.x, p.y = 3 * math.cos(ang), 3 * math.sin(ang)
        p.vx, p.vy = -3 * math.sin(ang) * (27 / 3), 3 * math.cos(ang) * (27 / 3)
        now = now + 1 / 60
        local prevx, prevy = her.x, her.y
        M.follow(her, p, 1 / 60, now, nil, sweep)
        if (her.stuck_teleports or 0) ~= last_teleports then
            if math.sqrt((her.x - prevx) ^ 2 + (her.y - prevy) ^ 2) < 1.0 then frozen_rescue = true end
            last_teleports = her.stuck_teleports
        end
        for _, b in ipairs(walls) do
            if her.x >= b[1] - M.SWEEP_RADIUS and her.x <= b[3] + M.SWEEP_RADIUS and her.y >= b[2] - M.SWEEP_RADIUS and her.y <= b[4] + M.SWEEP_RADIUS then entered_wall = true end
        end
    end
    check(not frozen_rescue, "review fix: a tight room, the player pacing - no stuck teleport leaves her within 1 cm of where she was")
    check(not entered_wall, "review fix: a tight room, the player pacing - she never enters a wall")
end

-------------------------------------------------------------------------------- her size against his (Astroneer)
do
    check(M.size_for(nil) == 1 and M.size_for(0) == 1, "no capsule read: her own size")
    check(M.size_for(M.REF_HALF_HEIGHT) == 1 and M.size_for(M.REF_HALF_HEIGHT * 0.8) == 1 and M.size_for(M.REF_HALF_HEIGHT * 1.3) == 1,
        "a capsule near a human's (Poppy Playtime's smaller one too): her own size")
    check(near(M.size_for(M.REF_HALF_HEIGHT * 2), 2), "a capsule twice a human's: she is twice as tall")
    check(near(M.size_for(M.REF_HALF_HEIGHT * 0.5), 0.5), "a capsule half a human's: she is half as tall")
    check(M.size_for(M.REF_HALF_HEIGHT * 10) == M.SIZE_LIMITS[2] and M.size_for(1) == M.SIZE_LIMITS[1], "an absurd capsule: within SIZE_LIMITS")
    -- his mesh standing above his capsule (Astroneer: suit, helmet, pack) sizes her by the mesh
    local big = M.REF_HALF_HEIGHT * 1.7
    check(near(M.size_for(big, 2 * big * 1.3), 1.7 * 1.3), "a mesh 1.3 times his capsule: she is sized by the mesh")
    check(near(M.size_for(big, 2 * big * 0.8), 1.7), "a mesh below his capsule: the capsule")
    check(near(M.size_for(big, 2 * big * 3), 1.7), "a mesh far past his capsule (a weapon, a cape): not believed")
    check(M.size_for(M.REF_HALF_HEIGHT, 2 * M.REF_HALF_HEIGHT * 1.5) == 1, "a human capsule keeps her own size, whatever his mesh")
    -- his mesh's height: a static mesh's local bounds; a skeletal one (Astroneer's astronaut: GetLocalBounds is not a
    -- function of it, the call throws) through its asset's imported bounds, extended bounds, or the property
    local function throws() error("no such function") end
    local static = { GetLocalBounds = function(_, lo, hi) lo.Z, hi.Z = -10, 170 end }
    local t, how = M.mesh_tall(static)
    check(t == 180 and how:find("static", 1, true) ~= nil, "a static mesh: its local bounds")
    local function skeletal(asset_name, asset)
        return setmetatable({ GetLocalBounds = throws }, { __index = function(_, k) if k == asset_name then return asset end error("no " .. k) end })
    end
    local astro = { IsValid = function() return true end, GetImportedBounds = function() return { BoxExtent = { Z = 205 } } end }
    t, how = M.mesh_tall(skeletal("SkeletalMesh", astro))
    check(t == 410 and how:find("GetImportedBounds", 1, true) ~= nil, "a skeletal mesh (UE4): its imported bounds, the box's full height")
    local ue5 = { GetImportedBounds = throws, GetBounds = function() return { BoxExtent = { Z = 90 } } end }
    t, how = M.mesh_tall(skeletal("SkeletalMeshAsset", ue5))
    check(t == 180 and how:find("GetBounds", 1, true) ~= nil, "UE5's SkeletalMeshAsset, no imported-bounds function: its extended bounds")
    local prop = { GetImportedBounds = throws, GetBounds = throws, ImportedBounds = { BoxExtent = { Z = 100 } } }
    t, how = M.mesh_tall(skeletal("SkinnedAsset", prop))
    check(t == 200 and how:find("ImportedBounds", 1, true) ~= nil, "no bounds function at all: the ImportedBounds property")
    local invalid = { IsValid = function() return false end, GetImportedBounds = function() return { BoxExtent = { Z = 205 } } end }
    check(M.mesh_tall(skeletal("SkeletalMesh", invalid)) == nil, "an invalid asset is not read")
    check(M.mesh_tall(skeletal("SkeletalMesh", { GetImportedBounds = function() return { BoxExtent = { Z = 0 } } end })) == nil,
        "empty bounds: unknown")
    check(M.mesh_tall(nil) == nil and M.mesh_tall({ GetLocalBounds = throws }) == nil, "no mesh, or nothing readable: unknown")
    check(near(M.size_for(150, 410), 410 / (2 * M.REF_HALF_HEIGHT)), "Astroneer: a 410 cm astronaut over a 150 cm half-height capsule")
    -- his mesh component: an ACharacter's Mesh; else the first of each class asked (Astroneer's pawn has no Mesh)
    local function comp(name, ok) return { IsValid = function() return ok ~= false end, GetFName = function() return { ToString = function() return name end } end } end
    local skel_cls, static_cls = {}, {}
    local character = { Mesh = comp("CharacterMesh0") }
    local m, found = M.player_mesh(character, { skel_cls })
    check(m == character.Mesh and found == "Mesh", "an ACharacter: its Mesh")
    local astro_suit = comp("Body")
    local no_mesh = setmetatable({ GetComponentByClass = function(_, c) if c == skel_cls then return astro_suit end return nil end },
        { __index = function(_, k) error("no property " .. k) end })
    m, found = M.player_mesh(no_mesh, { skel_cls, static_cls })
    check(m == astro_suit and found == "Body", "no Mesh property: the first skeletal mesh component, named in the log")
    local only_static = comp("Hull")
    local pawn_static = { Mesh = comp("dead", false), GetComponentByClass = function(_, c) if c == static_cls then return only_static end return nil end }
    m, found = M.player_mesh(pawn_static, { skel_cls, static_cls })
    check(m == only_static and found == "Hull", "an invalid Mesh and no skeletal one: a static mesh component")
    check(M.player_mesh({ GetComponentByClass = function() return nil end }, { skel_cls }) == nil and M.player_mesh(nil) == nil,
        "nothing found: none")
    -- his mesh's world scale: the reflected K2_GetComponentScale (GetComponentScale is C++ only in UE4)
    local ue4_comp = { K2_GetComponentScale = function() return { X = 0.8, Y = 0.8, Z = 0.8 } end, GetComponentScale = throws }
    local sz, by = M.mesh_scale(ue4_comp)
    check(near(sz, 0.8) and by == "K2_GetComponentScale", "UE4: the scale from K2_GetComponentScale")
    sz, by = M.mesh_scale({ K2_GetComponentScale = throws, GetComponentScale = throws, RelativeScale3D = { Z = -1.25 } })
    check(near(sz, 1.25) and by == "RelativeScale3D", "no scale function: RelativeScale3D, a mirrored mesh's as its size")
    sz, by = M.mesh_scale({ K2_GetComponentScale = function() return { Z = 0 } end })
    check(sz == 1 and by == "none", "a zero scale or none readable: 1")
    check(M.mesh_scale(nil) == 1, "no mesh: 1")
    -- his skeleton's height: the highest bone over the lowest, in the mesh's own space
    local function name(s) return { ToString = function() return s end } end
    local bones = { { "root", 0 }, { "foot_l", 8 }, { "head", 300 }, { "helmet", 340 } }
    local skel = { GetNumBones = function() return #bones end, GetBoneName = function(_, i) return bones[i + 1][1] end,
        GetBoneLocation = function(_, nm, space) if space ~= 1 then error("not component space") end
            for _, b in ipairs(bones) do if b[1] == nm then return { Z = b[2] } end end end }
    local h, top, n = M.skeleton_tall(skel)
    check(h == 340 and top == "helmet" and n == 4, "the highest bone over the lowest, named")
    for _, b in ipairs(bones) do b[1] = name(b[1]) end
    skel.GetBoneLocation = function(_, nm, space) for _, b in ipairs(bones) do if b[1] == nm then return { Z = b[2] } end end end
    h, top = M.skeleton_tall(skel)
    check(h == 340 and top == "helmet", "FName bone names read by ToString")
    check(M.skeleton_tall({ GetNumBones = throws }) == nil and M.skeleton_tall(nil) == nil, "no bones readable: nil")
    -- his height: midway between his top bone (inside his head) and his asset's box (all it holds)
    check(near(M.his_height(506, 289), 397.5), "Astroneer: midway between the box and the bones")
    check(M.his_height(180, 190) == 190, "a box lower than his bones: the bones")
    check(M.his_height(460, nil) == 460 and M.his_height(nil, 170) == 170 and M.his_height(nil, nil) == nil, "one of them, or none")
    -- a navmesh path only near him: never across the world (a new level's first frame, her spot from the last one)
    check(M.nav_near(7480, -174666, 2716, 7620, -174756, 2716), "nav: 2 m from him - asked")
    check(not M.nav_near(7480, -174666, 2716, -81600, 217477, 1396), "nav: 4 km from him (Satisfactory's menu to its world) - not asked")
    check(M.nav_near(0, 0, 0, M.NAV_MAX, 0, 0) and not M.nav_near(0, 0, 0, M.NAV_MAX + 1, 0, 0), "nav: NAV_MAX is the edge")
    check(near(M.size_for(150, M.his_height(506, 289)), 397.5 / (2 * M.REF_HALF_HEIGHT)), "Astroneer's astronaut: her size from the midway height")
    local function last_field(s)
        local f = {}
        for v in M.avatar_line(s):gmatch("%S+") do f[#f + 1] = v end
        return #f, tonumber(f[#f])
    end
    local base = { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, speed = 0 }
    local n, sc = last_field(base)
    check(n == 16 and sc == 1, "her line without a size: 16 fields, scale 1 (what every add-on reads)")
    base.scale = 2
    n, sc = last_field(base)
    check(n == 16 and near(sc, 2), "her line carries her size as its scale")
    local s, p = {}, { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, half_height = M.REF_HALF_HEIGHT * 2 }
    M.follow(s, p, 0, 100, nil, nil, nil)
    check(near(s.scale, 2), "following a big player sets her size")
    -- another player of another height: held for SIZE_HOLD, then smoothly, never at a step
    local now, step, before = 100, 0, s.scale
    local function on(seconds, him)
        for _ = 1, math.floor(seconds * 60 + 0.5) do
            now, before = now + 1 / 60, s.scale
            M.follow(s, him, 1 / 60, now, nil, nil, nil)
            step = math.max(step, math.abs(s.scale - before))
        end
    end
    local human = { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, half_height = M.REF_HALF_HEIGHT }
    on(0.9, human)
    check(s.scale == 2, "a human one after him: her size holds first")
    on(3, human)
    check(s.scale == 1 and step < 0.06, "... then she is her own size again, smoothly")
    M.follow(s, p, 1 / 60, now, nil, nil, nil)
    on(0.3, human)
    check(s.scale == 1, "one odd frame never resizes her")
    -- the player crouches: the capsule he has now is lower, how tall he stands is not
    local function crouch(stand, low, tall)
        local w, h, pawn = {}, {}, {}
        local lo, hi = 1e9, 0
        local t = 0
        for i = 1, 900 do -- 5 s standing, 5 s crouched, 5 s standing
            local half = (i > 300 and i <= 600) and low or stand
            t = t + 1 / 60
            M.follow(h, { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, half_height = half, tall = tall,
                standing = M.standing(w, pawn, half, 1, half == low) }, 1 / 60, t, nil, nil, nil)
            lo, hi = math.min(lo, h.scale), math.max(hi, h.scale)
        end
        return lo, hi
    end
    local lo, hi = crouch(88, 40, 180)
    check(lo == 1 and hi == 1, "he crouches, 88 to 40 cm and back: her size stays 1")
    lo, hi = crouch(150, 75, 398)
    check(lo == hi and near(lo, 398 / (2 * M.REF_HALF_HEIGHT)), "a big one crouches, 150 to 75 cm and back: hers stays")
    local w, a, b = {}, {}, {}
    check(M.standing(w, a, 88, 1) == 88 and M.standing(w, a, 40, 1) == 88 and M.standing(w, a, 0, nil) == 88, "standing: the tallest of this pawn, a vehicle keeps it")
    check(M.standing(w, a, 44, 0.5) == 44, "... scaled down to a half he is half as tall")
    check(M.standing(w, b, 150, 1) == 150 and M.standing(w, a, 88, 1) == 88, "another pawn starts over, taller or lower")
    check(M.standing(w, b, 40, 1, true) == 88 and M.standing(w, b, 150, 1, false) == 150, "first seen crouched: the last one's height until he stands")
    check(M.standing({}, a, 40, 1, true) == M.REF_HALF_HEIGHT and M.standing({}, a, 0) == nil, "... with no one before him a standard character's; never a capsule: none")
end

-------------------------------------------------------------------------------- his head: where she looks, where he is
do
    local ref = 2 * M.REF_HALF_HEIGHT
    local him = { x = 100, y = 50, z = 10, half_height = M.REF_HALF_HEIGHT }
    local x, y, z = M.head_of(him, -300, 50, 200, false)
    check(x == 100 and y == 50 and near(z, 10 + ref * M.EYES), "third person: his head over his feet")
    check(M.head_of(him, 100, 50, 10 + ref * M.EYES + 5, true) == nil, "first person: the camera is his eyes, no head is given")
    local head = 10 + ref * M.EYES
    check(M.head_of(him, 100 - 75, 50, head, true) ~= nil and M.head_of(him, 100 - 75, 50, head, false) == nil,
        "a camera between EYES_NEAR and EYES_FAR keeps the answer it had")
    check(M.head_of(him, 100 - 95, 50, head, false) ~= nil and M.head_of(him, 100 - 55, 50, head, true) == nil, "... past either it changes")
    check(M.head_of({ x = 0, y = 0, z = 0, from_camera = true, half_height = 88 }, 500, 0, 0, false) == nil, "no actor: the camera")
    check(M.head_of({ x = 0, y = 0, z = 0, half_height = 0 }, 500, 0, 0, false) == nil and M.head_of({ x = 0, y = 0, z = 0 }, 500, 0, 0, false) == nil,
        "no capsule: the camera")
    local _, _, tall = M.head_of({ x = 0, y = 0, z = 0, half_height = 150, tall = 397.5 }, -900, 0, 400, false)
    check(near(tall, 397.5 * M.EYES), "Astroneer's astronaut: the head of his whole height, not of his capsule")
    check(M.size_for(150, 397.5) == 397.5 / ref, "... the height her size is taken from")
    check(M.look_line(100, 50, 175) == "G 1.0000 1.7500 0.5000\n" and M.look_line(nil) == "G\n", "its line, in glTF metres; none: G alone")
end

-------------------------------------------------------------------------------- her frame: his own up (a planet)
do
    local function unit(x, y, z) local n = math.sqrt(x * x + y * y + z * z) return x / n, y / n, z / n end
    local function dot(a, b) return a[1] * b[1] + a[2] * b[2] + a[3] * b[3] end

    -- the world's up gives back the world's axes, and no frame is taken for it
    local F = M.make_frame(0, 0, 0, 0, 0, 1, 1, 0, 0)
    check(near(F.ex[1], 1) and near(F.ey[2], 1) and near(F.ez[3], 1), "a frame on the world's up has the world's axes (X, Y, Z: UE's handedness)")
    check(M.next_frame(nil, 5, 6, 7, 0.01, 0, 1) == nil, "an up within UP_ENGAGE of +Z keeps the world's axes (every ordinary game)")
    check(M.next_frame(nil, 5, 6, 7, nil, nil, nil) == nil, "an up that cannot be read keeps the world's axes")
    local a, b, c = M.to_local(nil, 1, 2, 3)
    check(a == 1 and b == 2 and c == 3, "the world's axes change nothing")

    -- a tilted up: an orthonormal frame, ez along it, ex the world's X laid flat, points there and back
    local ux, uy, uz = unit(math.sin(math.rad(40)), 0, math.cos(math.rad(40)))
    F = M.next_frame(nil, 100, 200, 300, ux, uy, uz)
    check(F ~= nil, "an up 40 degrees off +Z takes her own frame")
    check(near(dot(F.ez, { ux, uy, uz }), 1) and near(dot(F.ex, F.ey), 0) and near(dot(F.ex, F.ez), 0) and near(dot(F.ey, F.ez), 0)
        and near(dot(F.ex, F.ex), 1) and near(dot(F.ey, F.ey), 1), "her frame is orthonormal, ez his up")
    local cx, cy, cz = F.ex[2] * F.ey[3] - F.ex[3] * F.ey[2], F.ex[3] * F.ey[1] - F.ex[1] * F.ey[3], F.ex[1] * F.ey[2] - F.ex[2] * F.ey[1]
    check(near(cx, F.ez[1]) and near(cy, F.ez[2]) and near(cz, F.ez[3]), "ex x ey = ez: the world's handedness, no mirror")
    local lx, ly, lz = M.to_local(F, 100, 200, 300)
    check(near(lx, 0) and near(ly, 0) and near(lz, 0), "his feet are her frame's origin")
    lx, ly, lz = M.to_local(F, 100 + ux * 50, 200 + uy * 50, 300 + uz * 50)
    check(near(lx, 0) and near(ly, 0) and near(lz, 50), "50 cm along his up is 50 cm up in her frame")
    local wx, wy, wz = M.to_world(F, M.to_local(F, 1234, -567, 89))
    check(near(wx, 1234, 1e-6) and near(wy, -567, 1e-6) and near(wz, 89, 1e-6), "a point goes to her frame and back unchanged")
    check(M.next_frame(F, 0, 0, 0, unit(math.sin(math.rad(42)), 0, math.cos(math.rad(42)))) == F, "an up turned less than UP_REANCHOR keeps her frame")
    -- (his forward, well off her frame's ex, is passed as a caller might: a new frame must not take it)
    local G = M.next_frame(F, 0, 0, 0, math.sin(math.rad(45)), 0, math.cos(math.rad(45)), -0.8, 0.6, 0)
    check(G ~= F and G ~= nil, "an up turned past UP_REANCHOR sets her frame again at his feet")
    -- a new frame turns about his up as little as it can: its ex is the old one's laid flat, so a heading keeps its
    -- angle across it (an ex from his forward swung the frame round, and her engine saw her turn by as much)
    check(dot(F.ex, G.ex) > math.cos(math.rad(M.UP_REANCHOR + 3)), string.format("a new frame keeps the old one's ex but for the tilt (%.1f deg)",
        math.deg(math.acos(math.min(1, dot(F.ex, G.ex))))))
    do
        local t = { x = 0, y = 0, z = 0, yaw = 150, heading = math.rad(150) }
        M.reframe(t, F, G)
        check(math.abs((t.yaw - 150 + 540) % 360 - 180) < M.UP_REANCHOR + 3, string.format("her yaw's number barely moves across a new frame (150 -> %.1f)", t.yaw))
    end

    -- the turn her engine is told on a rebase: a direction given in the old frame (glTF axes, as her A line gives it),
    -- turned by it, is the same direction given in the new one - from the world's axes into a frame, and between frames
    do
        local function rotate(qx, qy, qz, qw, vx, vy, vz)
            -- v + 2w (q x v) + 2 q x (q x v)
            local cx, cy, cz = qy * vz - qz * vy, qz * vx - qx * vz, qx * vy - qy * vx
            local dx, dy, dz = qy * cz - qz * cy, qz * cx - qx * cz, qx * cy - qy * cx
            return vx + 2 * (qw * cx + dx), vy + 2 * (qw * cy + dy), vz + 2 * (qw * cz + dz)
        end
        local function same_way(A, B, what)
            local qx, qy, qz, qw = M.frame_turn(A, B)
            local worst = 0
            for _, d in ipairs({ { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { unit(0.3, -0.7, 0.4) } }) do
                local ax, ay, az = M.dir_to_gl(M.dir_to_local(A, d[1], d[2], d[3]))
                local bx, by, bz = M.dir_to_gl(M.dir_to_local(B, d[1], d[2], d[3]))
                local rx, ry, rz = rotate(qx, qy, qz, qw, ax, ay, az)
                worst = math.max(worst, math.abs(rx - bx), math.abs(ry - by), math.abs(rz - bz))
            end
            check(qx ~= nil and qw > 0 and math.abs(qx * qx + qy * qy + qz * qz + qw * qw - 1) < 1e-9 and worst < 1e-9,
                string.format("%s: the turn takes a direction in the old frame to the same one in the new (off by %.1e)", what, worst))
            return qw
        end
        local w = same_way(F, G, "a new frame")
        check(math.abs(math.deg(2 * math.acos(w)) - 5) < 0.5, string.format("... and turns by the frames' tilt (%.2f deg)", math.deg(2 * math.acos(w))))
        same_way(nil, F, "the world's axes into her frame")
        same_way(G, nil, "her frame back to the world's axes")
        check(M.frame_turn(F, F) == nil and M.frame_turn(nil, nil) == nil, "the same axes: no turn")
        check(M.rebase_line(F, F) == "F\n", "the same axes: the rebase line alone")
        local line = M.rebase_line(F, G)
        local n = 0
        for v in line:gmatch("%S+") do n = n + 1 end
        check(line:sub(1, 2) == "F " and n == 5 and line:sub(-1) == "\n", "a turn: F and its four numbers - " .. line:gsub("\n", ""))
    end

    -- re-expressed in another frame, she stays where she was in the world, facing and moving the same way
    local s = { x = 120, y = -40, z = 3, yaw = 30, heading = math.rad(30), vx = 50, vy = 10, ground = 2, goal_x = 300, goal_y = 0,
        trace = { x = 120, y = -40, z = 2 } }
    local before = { M.to_world(F, s.x, s.y, s.z) }
    local fwd = { M.dir_to_world(F, math.cos(math.rad(30)), math.sin(math.rad(30)), 0) }
    local vel = { M.dir_to_world(F, 50, 10, 0) }
    M.reframe(s, F, G)
    local after = { M.to_world(G, s.x, s.y, s.z) }
    check(near(after[1], before[1], 1e-6) and near(after[2], before[2], 1e-6) and near(after[3], before[3], 1e-6),
        "a new frame never moves her in the world")
    local fwd2 = { M.dir_to_world(G, math.cos(math.rad(s.yaw)), math.sin(math.rad(s.yaw)), 0) }
    local tilt = math.cos(math.rad(5)) - 1e-6 -- G is 5 degrees from F: a heading across it tilts by that much at most
    check(dot(fwd, fwd2) > tilt, "a new frame keeps the way she faces (within its 5 degree turn)")
    local vel2 = { M.dir_to_world(G, s.vx, s.vy, 0) }
    check(dot({ unit(vel[1], vel[2], vel[3]) }, { unit(vel2[1], vel2[2], vel2[3]) }) > tilt, "... and the way she moves")
    local gw = { M.to_world(G, s.trace.x, s.trace.y, s.trace.z) }
    local gb = { M.to_world(F, 120, -40, 2) }
    check(near(gw[1], gb[1], 1e-6) and near(gw[3], gb[3], 1e-6), "her last ground hit is re-expressed with her")
    local s2 = { x = 10, y = 20, z = 30, yaw = 45 }
    M.reframe(s2, nil, nil)
    check(s2.x == 10 and s2.y == 20 and s2.z == 30 and near(s2.yaw, 45), "the world's axes to the world's: nothing changes")
end

-------------------------------------------------------------------------------- his head along his own up
do
    local up = { math.sin(math.rad(3)), 0, math.cos(math.rad(3)) }
    local x, y, z = M.head_of({ x = 0, y = 0, z = 0, up = up, half_height = 150, tall = 397.5 }, -900, 0, 400, false)
    local over = 397.5 * M.EYES
    check(near(x, up[1] * over) and y == 0 and near(z, up[3] * over), "his up leans in her frame: his head leans with it")
end

-------------------------------------------------------------------------------- a planet, a whole run through UE4SS's stub
do
    local written = {}
    local fake_pipe = { write = function(self, s) written[#written + 1] = s return self end, setvbuf = function() end, close = function() end }
    local real_open, real_clock, real_print = io.open, os.clock, print
    io.open = function(name, mode)
        if name == M.PIPE then return fake_pipe end
        return real_open(name, mode)
    end
    local clock = 500.0
    os.clock = function() return clock end
    local logs = {}
    print = function(s) logs[#logs + 1] = s end
    local world = make_world()
    -- a small planet (50 m: its curve shows within her few metres) centred below the origin; he stands 100 degrees
    -- round it from its top (past its equator: a ray down the world's -Z there never meets it), his up away from its\n    -- centre, facing along +Y (round the planet's side)
    local R, C = 5000, { 0, 0, -5000 }
    world.planet = { cx = C[1], cy = C[2], cz = C[3], r = R }
    local function stand(deg)
        local ux, uz = math.sin(math.rad(deg)), math.cos(math.rad(deg))
        world.pawn_up = { X = ux, Y = 0, Z = uz }
        world.pawn_loc = { X = C[1] + ux * (R + 88), Y = C[2], Z = C[3] + uz * (R + 88) }
        world.pawn_rot = { Pitch = 0, Yaw = 90, Roll = 0 }
        -- the camera 3 m behind him (round the planet: -Y) and 2 m up his up, looking along +Y
        world.cam_loc = { X = C[1] + ux * (R + 200), Y = C[2] - 300, Z = C[3] + uz * (R + 200) }
    end
    stand(100)
    local loop
    LoopInGameThreadAfterFrames = function(_, fn) loop = fn end
    local Mw = dofile(path)
    local function run(n)
        for _ = 1, n do
            world.frame = world.frame + 1
            clock = clock + 1 / 60
            loop()
        end
    end
    run(240)
    local said = false
    for _, l in ipairs(logs) do if l:find("she follows his own up", 1, true) then said = true end end
    check(said and Mw.frame ~= nil, "a player 100 degrees round a planet: she takes his up for hers (and says so)")
    -- her feet from her A line (glTF metres in her frame) back to the world: on the planet's surface, beside him
    local function her_world()
        local a
        for i = #written, 1, -1 do
            a = written[i]:match("\nA [^\n]+") or written[i]:match("^A [^\n]+")
            if a then break end
        end
        local f = {}
        for v in a:gmatch("%S+") do f[#f + 1] = tonumber(v) or v end
        return Mw.to_world(Mw.frame, f[2] * 100, f[4] * 100, f[3] * 100)
    end
    local hx, hy, hz = her_world()
    local r = math.sqrt((hx - C[1]) ^ 2 + (hy - C[2]) ^ 2 + (hz - C[3]) ^ 2)
    local feet = { world.pawn_loc.X - world.pawn_up.X * 88, world.pawn_loc.Y, world.pawn_loc.Z - world.pawn_up.Z * 88 }
    local apart = math.sqrt((hx - feet[1]) ^ 2 + (hy - feet[2]) ^ 2 + (hz - feet[3]) ^ 2)
    check(math.abs(r - R) < 5, string.format("she stands on the planet's surface, not in the air or inside it (%.1f cm off)", r - R))
    check(apart > 50 and apart < 600, string.format("she stands beside him (%.0f cm)", apart))
    check((world.ground_hits or 0) > 0, "her ground rays hit the planet (along his up, not the world's -Z)")
    -- the camera and she, as the add-on is told: the same distance apart as in the world (one rigid change of axes)
    local c
    for i = #written, 1, -1 do c = written[i]:match("\nC [^\n]+") or written[i]:match("^C [^\n]+") if c then break end end
    local cf = {}
    for v in c:gmatch("%S+") do cf[#cf + 1] = tonumber(v) or v end
    local cwx, cwy, cwz = Mw.to_world(Mw.frame, cf[3] * 100, cf[5] * 100, cf[4] * 100)
    -- his head goes out in the same frame, after a frame's F line and before her placement, in every write
    local function heads()
        local worst, order, count = 0, true, 0
        for _, w in ipairs(written) do
            local g, a = w:find("\nG [^\n]+\n"), w:find("\nA ")
            if a then
                count = count + 1
                if not g or g > a or (w:find("\nF") and w:find("\nF") > g) then order = false end
            end
        end
        local g = {}
        for v in (written[#written]:match("\nG ([^\n]+)") or ""):gmatch("%S+") do g[#g + 1] = tonumber(v) end
        if #g ~= 3 then return false, order, count end
        local gx, gy, gz = Mw.to_world(Mw.frame, g[1] * 100, g[3] * 100, g[2] * 100)
        local up, over = world.pawn_up, 176 * Mw.EYES - 88
        worst = math.max(math.abs(gx - world.pawn_loc.X - up.X * over), math.abs(gy - world.pawn_loc.Y), math.abs(gz - world.pawn_loc.Z - up.Z * over))
        -- (her frame may lag his up by UP_REANCHOR; his head never does, or it would step sideways at every new frame)
        return worst < 0.1, order, count
    end
    local right, order, count = heads()
    check(right and order and count > 100, "his head: over his feet along his own up, given with every placement")
    check(near(cwx, world.cam_loc.X, 0.5) and near(cwy, world.cam_loc.Y, 0.5) and near(cwz, world.cam_loc.Z, 0.5),
        "the camera line is the camera, in her frame")

    -- he walks round the planet 8 degrees (about 7 m): her frame is set again at his feet, she keeps to the surface
    local F0 = Mw.frame
    local steady = true
    for i = 1, 80 do
        stand(100 + i * 0.1)
        run(3)
        steady = steady and heads()
    end
    check(steady, "his head is over his feet along his own up at every step of it, between new frames too")
    run(240)
    local u = world.pawn_up
    check(Mw.frame ~= F0 and Mw.angle_deg(Mw.frame.ez[1], Mw.frame.ez[2], Mw.frame.ez[3], u.X, u.Y, u.Z) <= Mw.UP_REANCHOR,
        "walking round the planet sets her frame again near his up")
    hx, hy, hz = her_world()
    r = math.sqrt((hx - C[1]) ^ 2 + (hy - C[2]) ^ 2 + (hz - C[3]) ^ 2)
    feet = { world.pawn_loc.X - u.X * 88, world.pawn_loc.Y, world.pawn_loc.Z - u.Z * 88 }
    apart = math.sqrt((hx - feet[1]) ^ 2 + (hy - feet[2]) ^ 2 + (hz - feet[3]) ^ 2)
    right, order = heads()
    check(right and order, "after new frames his head is in the frame of the placement it goes with")
    check(math.abs(r - R) < 5, string.format("after his walk she is still on the surface (%.1f cm off)", r - R))
    check(apart < 600, string.format("after his walk she is still beside him (%.0f cm)", apart))
    io.open, os.clock, print = real_open, real_clock, real_print
end

do
    -- HIS TRAIL: something she cannot slide round stands between them, and she goes the way he went. `drive` walks him
    -- along `way` at `pace`, then he stands `still` seconds; what she did on the way is returned.
    local function drive(boxes, way, pace, still, trail)
        local was, roam = M.TRAIL, M.ROAM_RADIUS
        M.TRAIL, M.ROAM_RADIUS = trail, 0
        local n, most, inside = 0, 0, false
        local function sweep(x1, y1, x2, y2, radius)
            n = n + 1
            return box_sweep(boxes, radius or M.SWEEP_RADIUS)(x1, y1, x2, y2)
        end
        local her, p, now = fresh_her(), { x = way[1][1], y = way[1][2], z = 0, yaw = 0, vx = 0, vy = 0, falling = false }, 0
        local function frame()
            now, n = now + 1 / 60, 0
            M.follow(her, p, 1 / 60, now, nil, sweep)
            most = math.max(most, n)
            for _, b in ipairs(boxes) do
                if her.x > b[1] and her.x < b[3] and her.y > b[2] and her.y < b[4] then inside = true end
            end
        end
        for _ = 1, 30 do frame() end
        for k = 2, #way do
            while true do
                local dx, dy = way[k][1] - p.x, way[k][2] - p.y
                local d = math.sqrt(dx * dx + dy * dy)
                if d < pace / 60 then break end
                p.yaw = math.deg(math.atan(dy, dx))
                p.x, p.y = p.x + dx / d * pace / 60, p.y + dy / d * pace / 60
                frame()
            end
        end
        for _ = 1, still * 60 do frame() end
        M.TRAIL, M.ROAM_RADIUS = was, roam
        return her, p, inside, most
    end
    -- a room (walls 20 cm thick) with its door in the far wall; he goes out and back along the outside
    local room = { { -500, -400, -480, 400 }, { -500, -420, 500, -400 }, { -500, 400, 500, 420 }, { 480, -400, 500, 100 }, { 480, 220, 500, 420 } }
    local way = { { -300, 0 }, { 300, 160 }, { 600, 160 }, { 620, 520 }, { -300, 540 } }
    for _, pace in ipairs({ 200, 350, 500 }) do
        local her, p, inside, most = drive(room, way, pace, 12, true)
        check(not inside, string.format("trail: a room with a door at %d cm/s - never inside a wall", pace))
        check((her.stuck_teleports or 0) == 0 and her.teleports == 0 and her.y > 420 and dist(her, p) < 450,
            string.format("trail: a room with a door at %d cm/s - she comes out by it, without a puff (her %.0f %.0f, %.0f from him, %d puffs)",
                pace, her.x, her.y, dist(her, p), her.teleports))
        check(most <= 40, string.format("trail: a bounded number of sweeps a frame (%d)", most))
    end
    do
        local her = drive(room, way, 350, 12, false)
        check(her.teleports > 0 or her.y < 420, "trail: without it the same room keeps her or takes a puff (the test tests something)")
    end
    -- he climbs over a long wall: no way for her; she is put near him as before, not left at its foot
    do
        local her, p, inside = drive({ { 300, -5000, 320, 5000 } }, { { 0, 0 }, { 1500, 0 } }, 300, 8, true)
        check(not inside, "trail: he went over a wall - she does not walk through it")
        check(dist(her, p) < 700 and her.x > 320, string.format("trail: he went over a wall - she is put near him (%.0f from him)", dist(her, p)))
    end
end

do
    -- WHILE HE IS AWAY: she sits down now and then, by a wall when one is near, does something of her own, and gets up
    -- when he goes off.
    local function away(boxes, seconds, seed, opts)
        opts = opts or {}
        local sweep = boxes and function(x1, y1, x2, y2, radius) return box_sweep(boxes, radius or M.SWEEP_RADIUS)(x1, y1, x2, y2) end or nil
        local her, p, now = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }, 0
        her.rng = seed
        local said, downs, still = {}, {}, 0
        for _ = 1, seconds * 60 do
            now = now + 1 / 60
            if opts.each then opts.each(p, now, her) end
            M.follow(her, p, 1 / 60, now, opts.ground, sweep)
            still = her.speed < 0.05 and still + 1 / 60 or 0
            for token in M.rest_lines(her):gmatch("T (%S+)") do
                said[#said + 1] = token
                if token:match("^rest_[wflc]") then downs[#downs + 1] = { token = token, x = her.x, y = her.y, yaw = her.yaw, still = still } end
            end
            if opts.stop and opts.stop(now) then break end
        end
        return her, p, said, downs
    end
    -- the add-on's sign that her engine takes the rests: the pipe opened, then busy, then not there
    local real_open, answers, asked = io.open, {}, nil
    io.open = function(name, mode) asked = name .. " " .. mode; return table.unpack(answers, 1, 3) end
    local closed = false
    answers = { { close = function() closed = true end } }
    check(M.engine_rests() and closed and asked == [[\\.\pipe\astra-provider-rests rb]], "away: the sign is there, and let go of")
    answers = { nil, "Invalid argument", 22 }
    check(M.engine_rests(), "away: the sign is there though busy")
    answers = { nil, "No such file or directory", 2 }
    check(not M.engine_rests(), "away: no sign, an engine that takes no rests")
    local _, _, none = away(nil, 1200, 7919)
    io.open = real_open
    check(#none == 0, "away: an engine that takes no rests is asked for none")
    M.engine_rests = function() return true end
    -- in a cramped place, knee-high things all round, a search takes hundreds of traces: a few a frame, and it ends
    do
        local n, most, total, long, stands = 0, 0, 0, 0, true
        local function low(x1, y1, x2, y2, _, h)
            n = n + 1
            return h ~= nil and h <= 45 and math.abs(x2 - x1) + math.abs(y2 - y1) < 90, 0.3
        end
        local her, p, now = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }, 0
        her.rng = 7919
        local run, strolls = 0, 0
        for _ = 1, 900 * 60 do
            now, n = now + 1 / 60, 0
            local mode, looking = her.mode, her.search ~= nil
            M.follow(her, p, 1 / 60, now, function() n = n + 1 return 0 end, low)
            stands = stands and (her.search == nil or her.speed == 0)
            if looking then
                run = run + n
                if her.search == nil then total, long, run = total + 1, math.max(long, run), 0 end
            end
            if mode ~= "roam" and her.mode == "roam" then strolls = strolls + 1 end
            most = math.max(most, n)
        end
        check(total >= 3 and long > 200 and most <= M.SEARCH_TRACES + 6 and strolls >= 20 and stands,
            string.format("away: a cramped place is searched a few traces a frame, she standing (%d searches, the longest %d traces, at most %d a frame, %d strolls)", total, long, most, strolls))
    end
    -- he is back in the middle of it: she stops looking, and strolls
    do
        local her, p, now, stopped = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }, 0, false
        her.rng = 7919
        for _ = 1, 900 * 60 do
            now = now + 1 / 60
            local looking = her.search ~= nil
            if looking then p.yaw = p.yaw + 30 end
            M.follow(her, p, 1 / 60, now, function() return 0 end, function(_, _, _, _, _, h) return h ~= nil, 0.3 end)
            if looking then stopped = her.search == nil and her.mode ~= "rest" and her.rest_to == nil break end
        end
        check(stopped, "away: he looks about while she looks for a place - she leaves it")
    end
    local function at_wall(d) return d.token == "rest_wall" or d.token == "rest_lean" end
    local _, _, said = away(nil, M.AFK_AFTER - 1, 7)
    check(#said == 0, "away: nothing before he has been away a while")
    local _, _, busy = away(nil, 900, 7, { each = function(p, now) p.yaw = (now * 20) % 360 end })
    check(#busy == 0, "away: he looks about - he is here, and she keeps to her strolls")
    local _, _, orbit = away(nil, 900, 7, { each = function(p, now) p.view = (now * 20) % 360 end })
    check(#orbit == 0, "away: his camera goes round him, his body still - he is here too")
    local rests, plays, ends, total = 0, 0, 0, 0
    for seed = 1, 6 do
        local _, _, all = away(nil, 1200, seed * 7919)
        for _, c in ipairs(all) do
            if c == "rest_floor" or c == "rest_lie" then rests = rests + 1 elseif c == "rest_play" then plays = plays + 1 elseif c == "rest_end" then ends = ends + 1 end
        end
        total = total + 20
    end
    check(rests >= total / 12 and rests <= total / 4 and plays >= total / 20 and plays <= total / 7, string.format("away: a rest now and then, not all the time (%d rests, %d of her own, in %d minutes)", rests, plays, total))
    check(ends >= rests - 6 and ends <= rests, string.format("away: she gets up from each (%d of %d)", ends, rests))
    -- by a wall: her back to it, at the distance her set's poses are made for
    local met, right, stood = 0, true, true
    for seed = 1, 6 do
        local _, _, _, downs = away({ { 300, -2000, 330, 2000 } }, 1200, seed * 104729)
        for _, d in ipairs(downs) do
            if at_wall(d) then
                met = met + 1
                if d.still < 0.4 then stood = false end
                if math.abs(d.x - (300 - M.WALL_BACK)) > 1.5 or adiff(d.yaw, 180) > 2 then
                    right = false
                    io.stdout:write(string.format("  %s at %.1f %.1f yaw %.1f\n", d.token, d.x, d.y, d.yaw))
                end
            end
        end
    end
    check(met >= 5 and right, string.format("away: at the wall her back is to it, its distance right (%d times)", met))
    check(stood, "away: she stands still before she sits (her set takes no rest from a walk)")
    -- filmed from behind, she rests where he sees her: on the floor, and at a wall; with none in the picture, not at all
    do
        local function filmed(p) p.lens = { x = p.x - 400, y = p.y, z = p.z + 160, yaw = 0, pitch = -5 } end
        local seen, out, hidden = 0, 0, 0
        for seed = 1, 8 do
            for _, boxes in ipairs({ false, { { 300, -2000, 330, 2000 } } }) do
                local _, p, _, downs = away(boxes or nil, 1200, seed * 104729, { each = filmed })
                for _, d in ipairs(downs) do
                    if d.token ~= "rest_camera" then
                        seen = seen + 1
                        if not M.stroll_in_picture(d, p, d.x, d.y, 1) then
                            out = out + 1
                            io.stdout:write(string.format("  %s out of the picture at %.0f %.0f\n", d.token, d.x, d.y))
                        end
                    end
                end
            end
            -- the only wall is behind the camera
            local h = { scale = 1, x = -500, y = 100, z = 0, ground = 0, rng = seed * 7919 }
            local p = { x = 0, y = 0, z = 0 }
            filmed(p)
            if M.find_wall(h, p, box_sweep({ { -730, -2000, -700, 2000 } }), function() return 0 end, M.KEEP, M.REST_FAR, 1) ~= nil then hidden = hidden + 1 end
        end
        check(seen >= 10 and out == 0, string.format("away: filmed, each rest is in the picture (%d rests, %d out of it)", seen, out))
        check(hidden == 0, string.format("away: a wall behind his camera is no place to rest at (%d of 8)", hidden))
        -- she stands behind his camera: her way to the place does not brush past it
        local went, past = 0, 0
        for seed = 1, 400 do
            local h = { scale = 1, x = -640, y = 60, z = 0, ground = 0, rng = seed * 7919 }
            local p = { x = 0, y = 0, z = 0 }
            filmed(p)
            local to = M.find_floor(h, p, nil, function() return 0 end, M.KEEP, 500, false, 1)
            if to ~= nil then
                went = went + 1
                local near = math.huge
                for i = 0, 200 do
                    near = math.min(near, math.sqrt((h.x + (to.x - h.x) * i / 200 + 400) ^ 2 + (h.y + (to.y - h.y) * i / 200) ^ 2))
                end
                if near < M.PICTURE_CLEAR - 6 then past = past + 1 end
            end
        end
        check(went >= 20 and past == 0, string.format("away: her way to a rest keeps off his camera (%d ways, %d past it)", went, past))
    end
    -- he is in a shelter, his camera 19 m off it: what stands behind it is in the picture and yet out of sight
    do
        local function shelter(all)
            return function(p)
                p.lens = { x = -1900, y = 0, z = 400, yaw = 0, pitch = -10 }
                p.sees = function(x, y, z)
                    if all then return false end
                    if x <= -250 then return true end
                    local t = (-250 + 1900) / (x + 1900) -- where the line meets the shelter's near side
                    return math.abs(y * t) > 250 or 400 + (z - 400) * t > 500
                end
            end
        end
        local rests, hidden, ends, behind, none, walked = 0, 0, 0, 0, 0, 0
        for seed = 1, 6 do
            local mode
            local _, p, _, downs = away(nil, 1200, seed * 104729, { each = function(p, _, her)
                shelter(false)(p)
                if mode ~= "roam" and her.mode == "roam" and her.rest_to == nil then
                    ends = ends + 1
                    if not p.sees(her.roam_x, her.roam_y, M.CHEST_STANDING) then behind = behind + 1 end
                end
                mode = her.mode
            end })
            for _, d in ipairs(downs) do
                if d.token ~= "rest_camera" then
                    rests = rests + 1
                    if not p.sees(d.x, d.y, M.CHEST_SITTING) then hidden = hidden + 1 end
                end
            end
            local last
            local _, _, _, blind = away(nil, 600, seed * 7919, { each = function(p, _, her)
                shelter(true)(p)
                if her.mode == "roam" and last ~= "roam" then walked = walked + 1 end
                last = her.mode
            end })
            for _, d in ipairs(blind) do if d.token ~= "rest_camera" then none = none + 1 end end
        end
        check(rests >= 8 and hidden == 0, string.format("away: no rest behind the shelter he is in (%d rests, %d hidden)", rests, hidden))
        check(ends >= 40 and behind <= ends * 0.05, string.format("away: nor is a stroll sent there (%d strolls, %d hidden)", ends, behind))
        check(none == 0 and walked >= 40, string.format("away: with every place hidden she rests nowhere and strolls on (%d rests, %d strolls)", none, walked))
        -- through his own eyes, he standing there: what a wall covers is no place either
        local asked, rested, out = 0, 0, 0
        for seed = 1, 4 do
            local _, p, _, downs = away(nil, 1200, seed * 104729, { each = function(p)
                p.lens = { x = p.x, y = p.y, z = 160, yaw = 0, pitch = 0, tan_h = 1 }
                p.sees = function(_, y) asked = asked + 1 return y > 0 end
            end })
            for _, d in ipairs(downs) do
                if d.token ~= "rest_camera" then
                    rested = rested + 1
                    if d.y <= 0 or not M.in_frame(p, d.x, d.y) then out = out + 1 end
                end
            end
        end
        check(rested >= 8 and out == 0 and asked > 0, string.format("away: through his own eyes she rests where he sees her (%d rests, %d not; %d looks)", rested, out, asked))
    end
    -- he stands, his view still, through his own eyes: her strolls end in his picture; with his view turning on, anywhere
    do
        local half = M.frame_half(1.0264) -- 16:9, 60 degrees high
        check(near(half, 36.6, 0.1) and M.frame_half(0.1) == M.FRAME_LEAST and M.frame_half(5) == M.FRAME_MOST and M.frame_half(nil) == 36,
            string.format("his picture's half: 0.8 of it (%.1f), 15 to 45 degrees, 36 when nobody measured it", half))
        local function strolls(o)
            local her, p = fresh_her(), { x = 0, y = 0, z = 0, yaw = o.yaw or 0, vx = 0, vy = 0, falling = false }
            her.rng = o.seed * 7919
            local n, out, last, now = 0, 0, nil, 0
            for i = 1, 300 * 60 do
                now = i / 60
                if o.turning then p.yaw = now * 10 end
                p.lens = { x = 0, y = 0, z = 162, yaw = p.yaw, pitch = -5, tan_h = 1.0264, tan_v = 0.577 }
                p.sees = o.sees
                local still = her.away_for or 0
                M.follow(her, p, 1 / 60, now)
                if last ~= "roam" and her.mode == "roam" then
                    n = n + 1
                    if (o.turning or still >= M.FRAMED_AFTER) and not M.in_frame(p, her.roam_x, her.roam_y) then out = out + 1 end
                end
                last = her.mode
            end
            return n, out, her, p
        end
        local rest = M.REST
        M.REST = false
        local n, out, free, wide, hid, stays = 0, 0, 0, 0, 0, 0
        for seed = 1, 10 do
            for _, yaw in ipairs({ 0, 130 }) do
                local a, b = strolls({ seed = seed, yaw = yaw })
                n, out = n + a, out + b
            end
            local c, d = strolls({ seed = seed, turning = true })
            free, wide = free + c, wide + d
            -- a wall right before him: no place in his picture is in sight. In it and seen, she stays
            local her = fresh_her()
            local p = { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false,
                lens = { x = 0, y = 0, z = 162, yaw = 0, pitch = 0, tan_h = 1, tan_v = 0.6 } }
            her.rng = seed * 7919
            for i = 1, 10 do M.follow(her, p, 1 / 60, i / 60) end
            her.x, her.y, her.away_for = 250, 60, M.FRAMED_AFTER
            local at_first = { her.x, her.y }
            p.sees = function(x, y) return math.abs(x - 250) < 60 and math.abs(y - 60) < 60 end
            for i = 1, 120 * 60 do
                M.follow(her, p, 1 / 60, i / 60)
                if her.mode == "roam" and her.away_for > M.FRAMED_AFTER then hid = hid + 1 break end
            end
            if math.abs(her.x - at_first[1]) < 60 and math.abs(her.y - at_first[2]) < 60 then stays = stays + 1 end
        end
        check(n >= 100 and out == 0, string.format("standing, through his own eyes: %d strolls, %d of them out of his picture", n, out))
        check(free >= 50 and wide > free * 0.3, string.format("his view turning: they go anywhere (%d of %d out of it)", wide, free))
        check(hid == 0 and stays == 10, string.format("every place covered, she in sight: she stays (%d strolled off, %d stayed)", hid, stays))
        -- behind him, a wall before his eyes: she does not stand there for good, she strolls as before
        local _, _, her = strolls({ seed = 3 })
        local p = { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false,
            lens = { x = 0, y = 0, z = 162, yaw = 0, pitch = 0, tan_h = 1, tan_v = 0.6 }, sees = function() return false end }
        her.x, her.y, her.mode, her.idle_left, her.away_for = -300, 0, "idle", 0, 60
        local went = false
        for i = 1, 60 * 60 do
            M.follow(her, p, 1 / 60, 300 + i / 60)
            went = went or her.mode == "roam"
        end
        check(went, "behind him, nothing in his picture in sight: she strolls all the same")
        M.REST = rest
        -- the log's count: beside his picture's edge she is out of it, before him in it
        p.sees = nil
        local s = { placed = true, away_for = 20, x = 300, y = 0, z = 0 }
        M.seen_step(s, p, 1)
        s.x = -300 M.seen_step(s, p, 1) M.seen_step(s, p, 1)
        s.x, s.y = 100, 300 M.seen_step(s, p, 1)
        s.away_for = 1 M.seen_step(s, p, 1)
        check(s.watched == 4 and s.off_view == 3 and s.off_most == 3, "seen: 3 of 4 s off his picture, 3 at once")
        -- in the picture, but behind something: out of it as well; the look is asked twice a second, not every frame
        local asked, wall = 0, true
        s = { placed = true, away_for = 20, x = 300, y = 0, z = 0 }
        p.sees = function() asked = asked + 1 return not wall end
        for _ = 1, 120 do M.seen_step(s, p, 1 / 60) end
        local hid = s.off_view
        wall = false
        for _ = 1, 120 do M.seen_step(s, p, 1 / 60) end
        check(math.abs(hid - 2) < 0.02 and s.off_view < 2.6 and asked >= 7 and asked <= 10,
            string.format("seen: behind something she is off his picture (%.2f then %.2f s, %d looks)", hid, s.off_view, asked))
        p.sees = function() return true end
        s = { placed = true, away_for = 20, x = 300, y = 0, z = 0 }
        M.seen_step(s, p, 1)
        check(s.watched == 1 and s.off_view == nil, "seen: nothing between them, she is in his picture")
        -- the looks along a line: the first that is stopped ends them, a failed one stops nothing
        local function looks(answers)
            local n = 0
            local clear, by = M.clear_sight(function() n = n + 1 return answers[n] end)
            return clear, by, n
        end
        local c1, b1, n1 = looks({ true })
        local c2, b2, n2 = looks({ false, false, true })
        local c3, b3, n3 = looks({ false, nil, false, false })
        check(c1 == false and b1 == 1 and n1 == 1 and c2 == false and b2 == 3 and n2 == 3 and c3 == true and b3 == nil
            and n3 == #M.SIGHT_LOOKS, "the looks along one line end at the first that is stopped")
    end
    -- a stopped look began inside something only when it was stopped at its very start: Astroneer sets the flag every time
    check(M.starts_inside({ bStartPenetrating = true, Time = 0 }) and M.starts_inside({ bStartPenetrating = true })
        and not M.starts_inside({ bStartPenetrating = true, Time = 0.6 }) and not M.starts_inside({ bStartPenetrating = false, Time = 0 }),
        "a look stopped halfway did not begin inside what stopped it, whatever the flag says")
    -- a camera high behind him, tilted down (Astroneer): she never strolls to a place under its picture's lower edge
    do
        local rest = M.REST
        M.REST = false
        local under, idle, strolls = 0, 0, 0
        for seed = 1, 6 do
            local her, dt, last = fresh_her(), 1 / 30, nil
            her.rng = seed * 7919
            local p = { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false, half_height = 150,
                lens = { x = -1102, y = 0, z = 719, yaw = 0, pitch = -13, tan_h = 1, tan_v = 0.5625 } }
            for i = 1, 600 * 30 do
                M.follow(her, p, dt, i * dt)
                if last ~= "roam" and her.mode == "roam" and (her.away_for or 0) > M.FRAMED_AFTER then strolls = strolls + 1 end
                if her.mode == "idle" and (her.away_for or 0) > 60 then
                    idle = idle + dt
                    if M.off_picture(her, p) then under = under + dt end
                end
                last = her.mode
            end
        end
        M.REST = rest
        check(strolls >= 60 and under == 0, string.format("a camera over him: of %.0f s she stands, %.0f under its picture (%d strolls)", idle, under, strolls))
        -- his look on the sky, no ground in the picture at all: she strolls as before, she does not freeze
        local her, p, n, last = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false, half_height = 88,
            lens = { x = 0, y = 0, z = 162, yaw = 0, pitch = 70, tan_h = 1, tan_v = 0.5625 } }, 0, nil
        her.rng = 7919
        for i = 1, 600 * 30 do
            M.follow(her, p, 1 / 30, i / 30)
            if last ~= "roam" and her.mode == "roam" then n = n + 1 end
            last = her.mode
        end
        check(n >= 10, string.format("he looks at the sky: she strolls all the same (%d in 10 minutes)", n))
    end
    -- he turns and stands: counted from the turn itself, a stroll begun in the first seconds goes where he looks now, not
    -- behind his back (180 degrees round, he himself is in most of the ways there); a wall right before him: anywhere
    do
        local rest = M.REST
        M.REST = false
        local function turns(by, wall)
            local n, out = 0, 0
            for seed = 1, 10 do
                local her, dt, deg, since, last = fresh_her(), 1 / 30, 0, 0, nil
                her.rng = seed * 7919
                local p = { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false, half_height = 88 }
                if wall then
                    p.sees = function(x, y) return x * math.cos(math.rad(deg)) + y * math.sin(math.rad(deg)) < 90 end
                end
                for i = 1, 600 * 30 do
                    since = since + dt
                    if i % 1200 == 0 then deg, since = (deg + by * (i % 2400 == 0 and -1 or 1)) % 360, 0 end
                    p.yaw = deg
                    p.lens = { x = 0, y = 0, z = 162, yaw = deg, pitch = -5, tan_h = 1.0264, tan_v = 0.577 }
                    M.follow(her, p, dt, i * dt)
                    if last ~= "roam" and her.mode == "roam" and since < M.FRAMED_AFTER then
                        n = n + 1
                        if not M.in_frame(p, her.roam_x, her.roam_y) then out = out + 1 end
                    end
                    last = her.mode
                end
            end
            return n, out
        end
        local n, out = turns(90)
        check(n >= 40 and out <= 0.05 * n, string.format("he turned 90 degrees: of %d strolls begun within 10 s, %d go out of his picture", n, out))
        n, out = turns(180)
        check(n >= 40 and out < 0.85 * n, string.format("he turned right round: of %d strolls begun within 10 s, %d go out of his picture", n, out))
        n, out = turns(90, true)
        check(n >= 40 and out > 0, string.format("he turned to a wall: she strolls all the same (%d, %d of them out of his picture)", n, out))
        M.REST = rest
        local p = { x = 0, y = 0, z = 0, lens = { x = 0, y = 0, z = 162, yaw = 0, pitch = 0 } }
        check(not M.looks_on({ away_for = 0 }, p, 1) and M.looks_on({ away_for = 0.1 }, p, 1) and not M.framed({ away_for = 9.9 }, p, 1)
            and M.framed({ away_for = 10 }, p, 1), "walking or looking about, any place will do; she rests in his picture from 10 s on")
    end
    -- he is back while she is at his lens: she waves, stands for it, then leaves; he walks off, or her engine knows no wave
    do
        local real = M.engine_waves
        local function visit(knows, back)
            M.engine_waves = function() return knows end
            for seed = 1, 30 do
                local her, p, now, at = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }, 0, nil
                her.rng = seed * 104729
                local said, left, walked = {}, nil, 0
                for _ = 1, 600 * 60 do
                    now = now + 1 / 60
                    p.lens = { x = p.x, y = p.y, z = 160, yaw = p.yaw, pitch = 0, tan_h = 1, tan_v = 0.6 }
                    if at ~= nil and now > at then
                        if back == "turns" then p.yaw = 20 elseif back == "runs" then p.vx = -500 p.x = p.x - 500 / 60 end
                    end
                    M.follow(her, p, 1 / 60, now)
                    for token in M.rest_lines(her):gmatch("T (%S+)") do
                        if token == "rest_camera" and at == nil then at = now + 3 end
                        if at ~= nil then said[#said + 1] = token end
                    end
                    if at ~= nil and now > at and left == nil and her.mode ~= "rest" then left = now - at end
                    if at ~= nil and now > at + 7 then return table.concat(said, " "), left or 99, her, p end
                end
            end
            return "no visit", 99
        end
        local said, left, her, p = visit(true, "turns")
        check(said:find("rest_camera player_back", 1, true) == 1 and not said:find("rest_end", 1, true) and left > 4.5 and left < 5.2,
            string.format("he is back before her: she waves and stands for it (%s, left after %.1f s)", said, left))
        said, left = visit(false, "turns")
        check(said:find("rest_camera rest_end", 1, true) == 1 and not said:find("player_back", 1, true) and left < 1.2,
            string.format("an engine without the wave: she leaves as before (%s, %.1f s)", said, left))
        said, left = visit(true, "runs")
        check(left < 1.5, string.format("he runs off: she comes along at once (%s, %.1f s)", said, left))
        said, left = visit(true, "stays")
        check(said:find("rest_camera", 1, true) == 1 and not said:find("player_back", 1, true), "he is not back: no wave (" .. said .. ")")
        M.engine_waves = real
        local open = io.open
        local asked
        io.open = function(name) asked = name return nil, "Invalid argument", 22 end
        check(M.engine_waves() and asked == [[\\.\pipe\astra-provider-player-back]], "the sign that her engine waves")
        io.open = function() return nil, "No such file or directory", 2 end
        check(not M.engine_waves(), "no sign: an engine without the wave")
        io.open = open
    end
    -- on the lid of a box: no room to sit, and she does not choose it; on the floor she does
    local lid = function(x, y) return math.max(math.abs(x - 200), math.abs(y)) < 15 and 18 or 0 end
    local on_lid, hill = 0, 0
    for seed = 1, 40 do
        local h = { scale = 1, x = 200, y = 0, z = 18, ground = 18, rng = seed * 7919 }
        local to = M.find_floor(h, { x = 0, y = 0 }, nil, function(x, y) return lid(x, y) end, M.KEEP, M.ROAM_RADIUS)
        if to ~= nil then
            hill = hill + 1
            if lid(to.x, to.y) > 0 then on_lid = on_lid + 1 end
        end
    end
    check(on_lid == 0 and hill > 0, string.format("away: never on the lid of a box (%d times; on the floor %d)", on_lid, hill))
    -- a table before her one way: she sits the other way
    local s = { scale = 1, x = 0, y = 0 }
    local table_ = box_sweep({ { 30, -60, 90, 60 } }, 12)
    check(not M.sit_room(s, table_, nil, 0, 0, 0, 0) and M.sit_room(s, table_, nil, 0, 0, 0, 180), "away: her legs do not go through a table")
    check(M.sit_room(s, nil, function(x) return x * 0.15 end, 0, 0, 0, 0), "away: a gentle slope is a floor")
    -- to lie down she takes level floor to both her sides
    check(M.lie_room(s, nil, function() return 0 end, 0, 0, 0, 0), "away: open floor is one to lie on")
    check(not M.lie_room(s, nil, function(_, y) return y > 60 and -20 or 0 end, 0, 0, 0, 0), "away: not over an edge beside her")
    check(not M.lie_room(s, box_sweep({ { -40, 50, 40, 70 } }, 12), nil, 0, 0, 0, 0), "away: not where a crate stands beside her")
    -- his lens: she comes up to it, faces it, knocks for a while (her set does), and goes
    -- (a lens over her, that looks level, sees her from a little farther, or nothing of her)
    for _, c in ipairs({ { 145, 0, 1, 40, "his eyes a little over hers" }, { 162, -30, 1, 40, "over her head, looking down" },
        { 162, 0, 1, 63, "over her head, level" }, { 180, 0, 1, 0, "too high for that" }, { 162, -50, 1, 0, "at the floor" },
        { 162, 40, 1, 0, "at the ceiling" }, { 60, 0, 1, 0, "crouched" }, { 300, -20, 1, 0, "a camera high behind him" },
        { 260, -5, 1.7, 68, "both bigger" } }) do
        check(math.abs((M.lens_away(c[1], c[2], c[3]) or 0) - c[4]) < 1, "away: how far from a lens she stands: " .. c[5])
    end
    -- where his picture is known her face is in it, no farther than she knocks (the same places as the Unity games')
    for _, c in ipairs({ { 164, 0, 1.25, 30, 50 }, { 145, 0, 1, 30, 60.6 }, { 160, 0, 1, 26, 102.5 }, { 320, 0, 2, 26, 205 }, { 190, -17, 1, 24, 86.7 },
        { 190, 0, 1, 24, 0 }, { 162, -50, 1, 30, 0 }, { 162, 40, 1, 30, 0 }, { 110, 26, 1, 33.7, 40 }, { 110, 28, 1, 27, 40 }, { 110, 34, 1, 20, 0 },
        { 60, 0, 1, 30, 0 }, { 300, -20, 1, 30, 0 }, { 162, 0, 1, nil, 63 } }) do
        local at = M.lens_away(c[1], c[2], c[3], c[4], M.LENS_OFF) or 0
        check(math.abs(at - c[5]) < 2, string.format("away: a lens %d up, tilted %d, its half %s: she stands %.0f from it, not %.0f", c[1], c[2], tostring(c[4]), c[5], at))
    end
    do
        local her, p = { scale = 1, x = 300, y = 200, z = 0, ground = 0 }, { x = 0, y = 0, z = 0, lens = { x = 0, y = 0, z = 135, yaw = 0, pitch = 0, tan_v = 0.6 } }
        local free = M.find_lens(her, p, function() return false, 1 end)
        local tight = M.find_lens(her, p, function(_, _, x2) return x2 > 0 and x2 < 62, 0.5 end)
        check(free ~= nil and near(free.x, 47, 1) and tight ~= nil and near(tight.x, 65, 1),
            string.format("away: before his lens as near as her face is in the picture, and a step farther where she does not fit (%s, %s)",
                free and free.x or "-", tight and tight.x or "-"))
        -- the ground there is a step lower than where she sets off: as far as her face takes from THAT ground
        local down = M.find_lens(her, p, function() return false, 1 end, function(x) return x < 200 and -20 or 0 end)
        local as = M.lens_away(155, 0, 1, math.deg(math.atan(0.6)) * M.LENS_PART, M.LENS_OFF)
        check(down ~= nil and as ~= nil and near(down.x, as, 1) and down.x > free.x + 10,
            string.format("away: a step lower before his lens she stands as far as her face takes there (%s, not %s)", down and down.x or "-", as or "-"))
        -- a step between the two places: whatever it finds, the ground it stands on agrees with how far it is
        local edge = function(x) return x < 60 and -20 or 0 end
        local to = M.find_lens(her, p, function() return false, 1 end, edge)
        check(to == nil or math.abs((M.lens_away(135 - edge(to.x), 0, 1, math.deg(math.atan(0.6)) * M.LENS_PART, 40) or 0) - to.x) < 36
            and (to.x >= 60 or to.x >= as - 6), string.format("away: at a step's edge she takes no place where her face is under the picture (%s)", to and to.x or "-"))
    end
    -- he turns and stands on: she comes into his picture, whatever she was at, and past him if he is in her way
    for _, view in ipairs({ "his own eyes", "a camera behind him" }) do
        local stood, off, ended = 0, 0, 0
        for seed = 1, 6 do
            local her, dt = { rng = seed * 7919 }, 1 / 30
            local p = { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false, half_height = 88 }
            local function look(deg)
                local back = view == "his own eyes" and 0 or 400
                p.yaw = deg
                p.lens = { x = -back * math.cos(math.rad(deg)), y = -back * math.sin(math.rad(deg)), z = back > 0 and 230 or 162, yaw = deg,
                    pitch = back > 0 and -12 or -5, tan_v = math.tan(math.rad(30)), tan_h = 16 / 9 * math.tan(math.rad(30)) }
            end
            look(0)
            for i = 1, 600 * 30 do
                if i % 2700 == 0 then look((seed * 37 + i / 2700 * 131) % 360) end
                M.follow(her, p, dt, i * dt, function() return 0 end, function() return false, 1 end)
                local down = her.rest_phase == "down" and M.off_picture(her, p) and (her.away_for or 0) > M.FRAMED_AFTER + 0.1
                if down then ended = ended + 1 end
                if (her.away_for or 0) > 15 then
                    stood = stood + dt
                    if M.off_picture(her, p) then off = off + dt end
                end
            end
        end
        check(stood > 1500 and off < 0.05 * stood, string.format("picture: through %s: he turned and stands, and she is out of it %.1f%% of the time from 15 s on", view, 100 * off / stood))
        check(ended == 0, string.format("picture: through %s: no rest goes on where he does not see it (%d frames)", view, ended))
    end
    local off_lens = M.lens_away(162, -5, 1, nil, M.LENS_OFF)
    local function eyes(p_) p_.lens = { x = p_.x, y = p_.y, z = p_.z + 162, yaw = p_.view or p_.yaw, pitch = -5 } end
    local visits, plays_, before, stays, nearest = 0, 0, true, true, 1e9
    for seed = 1, 6 do
        local came
        local _, _, tokens, downs = away({ { -500, -500, -480, 500 } }, 2400, seed * 7919, { each = function(p_, now, h)
            eyes(p_)
            if h.rest_token == "rest_camera" and h.rest_phase == "down" then came = came or now
            elseif came then
                if math.abs(now - came - M.VISIT_SECONDS) > 0.1 then stays = false end
                came = nil
            end
            nearest = math.min(nearest, h.placed and dist(h, p_) or 1e9)
        end })
        for _, t in ipairs(tokens) do if t == "rest_play" then plays_ = plays_ + 1 end end
        for _, d in ipairs(downs) do
            if d.token == "rest_camera" then
                visits = visits + 1
                if math.abs(d.x - off_lens) > 2 or math.abs(d.y) > 2 or adiff(d.yaw, 180) > 1 or d.still < 0.4 then before = false end
            end
        end
    end
    check(visits >= 4 and plays_ >= 2 and before, string.format("away: now and then she stands before his lens, facing it (%d times; %d warm-ups)", visits, plays_))
    check(stays, "away: she stays there her while")
    check(nearest >= off_lens - 10, string.format("away: never through him (%.0f)", nearest))
    -- he is back (he turns his view, looks up, or steps back too slowly for a walk): she goes, at once, out of his face
    for _, back in ipairs({ { "turns his view", function(p_) p_.view = 40 end }, { "looks up", function(_, l) l.pitch = 2 end },
        { "steps back", function(p_, _, on) p_.x = -math.min(40 * on, 25) end } }) do
        local seen_at, gone_at, off
        away(nil, 6000, 7919, { each = function(p_, now, h)
            if h.rest_token == "rest_camera" and h.rest_phase == "down" and not seen_at then seen_at = now end
            local on = seen_at and now - seen_at - 3 or -1
            if on > 0 then back[2](p_, {}, on) end
            eyes(p_)
            if on > 0 then back[2](p_, p_.lens, on) end
            if seen_at and h.rest_phase == "up" and not gone_at then gone_at = now end
            if gone_at and not off and dist(h, p_) > 120 then off = now end
        end, stop = function(now) return off or seen_at and now > seen_at + 60 end })
        check(gone_at and off and gone_at - seen_at < 3.7 and off - gone_at < 15,
            string.format("away: he %s - she leaves his lens (%.1f s on, clear of him %.1f s later)", back[1], (gone_at or 0) - (seen_at or 0), (off or 0) - (gone_at or 0)))
    end
    -- a post is no wall
    local post = 0
    for seed = 1, 4 do
        local _, _, _, downs = away({ { 200, 200, 212, 212 } }, 900, seed * 31337)
        for _, d in ipairs(downs) do if at_wall(d) then post = post + 1 end end
    end
    check(post == 0, "away: a post is no wall to lean on")
    -- no room where she stands (crates all round her): she walks to open floor near him instead of never sitting
    local near = { scale = 1, x = 200, y = 0, z = 0, rng = 7 }
    local crates = box_sweep({ { 170, 45, 230, 60 }, { 170, -60, 230, -45 }, { 245, -30, 260, 30 }, { 140, -30, 155, 30 } }, 12)
    local tight = true
    for yaw = 0, 330, 30 do if M.sit_room(near, crates, nil, near.x, near.y, 0, yaw) then tight = false end end
    local open = M.find_floor(near, { x = 0, y = 0 }, function(x1, y1, x2, y2, r) return r ~= M.SWEEP_RADIUS * 0.9 and crates(x1, y1, x2, y2, r) end, nil, M.KEEP, M.ROAM_RADIUS)
    check(tight and open ~= nil and dist(open, near) > 40 and dist(open, { x = 0, y = 0 }) <= M.ROAM_RADIUS + 1,
        "away: no room where she stands - she finds open floor near him")
    -- a wall across the room is one to sit by, and she is not called back from it while he stands
    local far, long = 0, true
    for seed = 1, 6 do
        local her_, _, said_, downs = away({ { 850, -2000, 880, 2000 } }, 1200, seed * 104729)
        for _, d in ipairs(downs) do if at_wall(d) and dist(d, { x = 0, y = 0 }) > M.ROAM_RADIUS * 1.3 then far = far + 1 end end
        if her_.teleports > 0 then long = false end
    end
    check(far >= 2 and long, string.format("away: she goes to a wall across the room (%d times)", far))
    -- he walks off while she is down: she is told to get up before she walks, and comes along
    local down_at, up_at, moved_at
    local her, p = away(nil, 2400, 7919, { each = function(p_, now, h)
        if h.rest_phase == "down" and not down_at then down_at = now end
        if down_at and now > down_at + 5 then p_.x = p_.x + 150 / 60 end
        if down_at and h.rest_phase == "up" and not up_at then up_at = now end
        if up_at and not moved_at and h.speed > 0.15 then moved_at = now end
    end, stop = function(now) return down_at and now > down_at + 20 end })
    check(up_at and moved_at and moved_at - up_at >= M.REST_UP * 0.9 and dist(her, p) < 500 and her.teleports == 0,
        string.format("away: he goes off - she gets up, then comes along (%.1f s, %.0f from him)", (moved_at or 0) - (up_at or 0), dist(her, p)))
end

-------------------------------------------------------------------------------- where her star comes back to a body
do
    local at = M.gather_of("12 1 1.500 2.000 -3.250 12   \n")
    check(at and at.n == 12 and at.go and at.x == 150 and at.y == -325 and at.z == 200, "star: the record reads as UE centimetres")
    check(M.gather_of("12 2 1.5 2 -3 12  \n").go == false, "star: a gathering too old to act on is known, not acted on")
    local none = true
    for _, t in ipairs({ "", "0 0 0 0 0 0  \n", "12 0 1 2 3 12 \n", "12 1 1 2 3 13 \n", "12 1 1 2 3 1", "12 1 a 2 3 12 \n", "12 1 1 2" }) do
        if M.gather_of(t) ~= nil then none = false end
    end
    check(none and M.gather_of(nil) == nil, "star: an empty, torn or foreign record is no gathering")

    -- the Unity games' order: near the star first, a floor off his level as two steps round, an edge last
    local C = M.gather_cost
    check(C(20, true, true) < C(0, true, false) and C(0, true, false) < C(60, true, true) and C(60, true, false) < C(0, false, true),
        "star: what a spot costs")
    check(M.gather_distance(90, 160, 350) == 160 and M.gather_distance(200, 160, 350) == 200 and M.gather_distance(1200, 160, 350) == 350,
        "star: as far from him as it flies, out of his personal space, not past where she sets off")
end

--- She runs behind him, unseen, as he runs along +X; at `slow` her engine says the star flies at (star.x, star.y) from him.
local function star_run(star, opts)
    opts = opts or {}
    local her, p, now = fresh_her(), { x = 0, y = 0, z = 0, yaw = 0, vx = 0, vy = 0, falling = false }, 0
    local seen, big = {}, opts.scale or 1
    if opts.scale then p.scale = opts.scale end
    local function step(vx)
        now = now + 1 / 60
        p.vx = vx
        p.x = p.x + vx / 60
        M.follow(her, p, 1 / 60, now, opts.ground, opts.sweep)
    end
    for _ = 1, 60 do step(0) end
    for _ = 1, 240 do step(600 * big) end
    her.vanish_left = opts.vanishing and 0.2 or her.vanish_left
    local before = { x = her.x, y = her.y, cuts = her.cuts or 0, puffs_in = her.puffs_in, line = M.cut_line(her, seen) }
    p.gather = { n = 4, go = opts.go ~= false, x = p.x + star.x, y = p.y + star.y, z = p.z + 150 }
    step(0)
    return her, p, step, before, seen
end

no_roam(function()
    -- the star flies 2 m ahead of him at his right; her body was behind him
    local her, p, step, before, seen = star_run({ x = 160, y = 120 })
    check(before.x < p.x and near(her.x - p.x, 160, 0.5) and near(her.y - p.y, 120, 0.5), string.format(
        "star: her body is put under it (%.0f, %.0f from him; it was %.0f, %.0f)", her.x - p.x, her.y - p.y, before.x - p.x, before.y - p.y))
    check(her.cuts == before.cuts + 1 and her.speed == 0 and her.vx == 0 and her.puffs_in == before.puffs_in, "star: a cut, standing, with no puff")
    check(adiff(her.yaw, math.deg(math.atan(p.y - her.y, p.x - her.x))) < 0.5, "star: she faces him")
    check(before.line == "" and M.cut_line(her, seen) == "D\n" and M.cut_line(her, seen) == "", "star: the cut is said once, before her placement")
    -- he creeps on: she stands there until her engine says she is whole, then goes about as ever
    local x, y = her.x, her.y
    for _ = 1, 60 do step(200) end
    check(her.x == x and her.y == y and her.cuts == before.cuts + 1, "star: she stands where she gathers, put once")
    p.gather = nil
    for _ = 1, 240 do step(200) end
    check(her.x > x + 100 and her.gather_left == nil, "star: whole, she comes along again")
    -- the same number again (a slow engine) puts her nowhere; a new one does, with no end between them
    local n = her.cuts
    p.gather = { n = 4, go = true, x = p.x, y = p.y + 200, z = 150 }
    step(0)
    check(her.cuts == n, "star: one gathering puts her once")
    p.gather = { n = 5, go = true, x = p.x, y = p.y + 200, z = 150 }
    step(0)
    check(her.cuts == n + 1 and near(her.y - p.y, 200, 0.5), "star: the next one puts her again")
    p.gather = { n = 6, go = true, x = p.x, y = p.y - 200, z = 150 }
    step(0)
    check(her.cuts == n + 2 and near(her.y - p.y, -200, 0.5), "star: ...even while she stood for the one before")
    -- an engine that never says it
    local held = 0
    while her.gather_left ~= nil and held < 600 do held = held + 1; step(0) end
    check(near(held / 60, M.GATHER_HOLD, 0.1), string.format("star: held %.1f s at most", held / 60))
end)

no_roam(function()
    local her, _, _, before = star_run({ x = 200, y = 0 }, { go = false })
    check((her.cuts or 0) == before.cuts, "star: too old to act on - the star lands at her body as before")
    local h2, p2 = star_run({ x = 40, y = 0 })
    check(near(dist(h2, p2), M.KEEP, 0.5), "star: right by him - not inside his personal space")
    local h3, p3 = star_run({ x = 1500, y = 0 })
    check(near(dist(h3, p3), M.FOLLOW_START, 0.5), "star: far off - no farther than she comes along from")
    local h4, p4, _, b4 = star_run({ x = 0, y = 0 })
    check(h4.cuts == b4.cuts + 1 and dist(h4, p4) >= M.KEEP - 1, "star: over his head - on her own side of him, a cut all the same")
    local h5, _, _, b5 = star_run({ x = 200, y = 0 }, { vanishing = true })
    check(h5.puffs_in == b5.puffs_in + 1 and h5.vanish_left == 0, "star: caught in her puff - it gets its other half")
end)

no_roam(function()
    -- a wall where it flies: a little round, the nearest side that is free; walls everywhere there: her usual spot, a cut
    local wall
    local function sweep(x1, y1, x2, y2, r) if wall then return wall(x1, y1, x2, y2, r) end return false, 1 end
    local her, p, step = star_run({ x = 250, y = 0 }, { sweep = sweep })
    wall = box_sweep({ { p.x + 180, p.y - 20, p.x + 200, p.y + 400 } }, 12)
    p.gather = { n = 9, go = true, x = p.x + 250, y = p.y, z = 150 }
    step(0)
    local a = math.deg(math.atan(her.y - p.y, her.x - p.x))
    check(near(a, -20, 0.5), string.format("star: a wall there - the nearest free side (%.0f degrees round)", a))
    wall = box_sweep({ { p.x + 60, p.y - 900, p.x + 80, p.y + 900 } }, 12)
    p.gather = { n = 10, go = true, x = p.x + 250, y = p.y, z = 150 }
    local cuts, puffs = her.cuts, her.puffs_in
    step(0)
    check(her.cuts == cuts + 1 and her.x < p.x + 60 and her.puffs_in == puffs, "star: behind a wall - elsewhere round him, on his side of it, no puff")
end)

no_roam(function()
    -- the floor: a table where it flies is worth a step round; the edge of a drop only when there is nothing else
    local shape
    local function ground(x, y, top, bottom)
        local z = shape and shape(x, y) or 0
        if z ~= nil and z <= top and z >= bottom then return z end
        return nil
    end
    local function put_at(big, f)
        shape = nil
        local her, p, step = star_run({ x = 250 * big, y = 0 }, { ground = ground, scale = big })
        local px, py = p.x, p.y
        shape = function(x, y) return f(x - px, y - py) end
        p.gather = { n = 9, go = true, x = p.x + 250 * big, y = p.y, z = 150 }
        step(0)
        return math.deg(math.atan(her.y - p.y, her.x - p.x)), her, p
    end
    local a, her = put_at(1, function(x, y) return (x > 200 and math.abs(y) < 60) and 45 or 0 end)
    check(near(math.abs(a), 20, 0.5) and near(her.z, 0, 0.5), string.format("star: over a table - beside it, on his floor (%.0f degrees)", a))
    a, her = put_at(1, function(x) return x * 0.2 end)
    check(near(a, 0, 0.5) and near(her.z, 50, 1), string.format("star: on a slope - under it, on the slope (%.0f degrees, %.0f cm)", a, her.z))
    a, her = put_at(1, function(x, y) return (x < 280 or math.abs(y) > 400) and 0 or -900 end)
    check(math.abs(a) >= 30, string.format("star: over the edge of a drop - a step from it (%.0f degrees)", a))
    a, her = put_at(1, function(x) return x < 270 and x > -270 and 0 or -900 end)
    check(her.z == 0, "star: never into the drop")
    local p
    -- no room on the star's side: elsewhere round him, on the floor; none anywhere: she is left where she was, no cut
    local p
    a, her, p = put_at(1, function(x) return x < 80 and 0 or -900 end)
    check(math.abs(a) >= 90 and her.x < p.x + 80 and her.z == 0 and her.cuts == 2, string.format("star: out over a drop - round him, on the floor (%.0f degrees)", a))
    a, her, p = put_at(1, function(x, y) return math.abs(x) < 80 and math.abs(y) < 80 and 0 or -900 end)
    check(her.cuts == 1 and her.gather_left == nil, "star: no floor for her anywhere round him - she is not put, no cut")
    -- a game whose floors no trace ever finds: at his height, every time
    local h, q, step = star_run({ x = 200, y = 0 }, { ground = function() return nil end })
    local first = near(h.x - q.x, 200, 0.5) and near(h.z, q.z, 0.5)
    q.gather = { n = 5, go = true, x = q.x, y = q.y + 200, z = 150 }
    step(0)
    check(first and h.cuts == 2 and near(h.y - q.y, 200, 0.5) and near(h.z, q.z, 0.5), "star: no floor is ever found - under it at his height, the second time too")
end)

-- He runs up to the edge of a drop and stops there, his middle a little short of it or a little past it (the ray under him
-- finds no floor then); the star flies on over the drop. She is never past the edge.
do
    local worst = ""
    for _, deep in ipairs({ 300, 800, 3000 }) do for _, over in ipairs({ -60, -30, 0, 10, 25 }) do for _, star in ipairs({ { 100, 170 }, { 200, 0 } }) do
        local function ground(x, _, top, bottom)
            local f = x <= 0 and 0 or -deep
            if top >= f and bottom <= f then return f end
            return nil
        end
        local s, now, x, out = {}, 0, over - 1800, 0
        local function step(vx, gather)
            now = now + 0.02
            M.follow(s, { x = x, y = 0, z = 0, vx = vx, vy = 0, yaw = 0, half_height = 90, standing = 90, falling = false, gather = gather },
                0.02, now, ground, function() return false, 1 end)
        end
        while x < over do x = math.min(over, x + 12); step(600) end
        for i = 1, 400 do
            step(0, i <= 75 and { n = 1, go = i < 25, x = over + star[1], y = star[2], z = 150 } or nil)
            if s.x > 0 or s.z < -1 then out = out + 1 end
        end
        if out > 0 or s.cuts ~= 1 then worst = worst .. string.format(" [%d cm deep, he %d past: %d frames out, %s cuts]", deep, over, out, tostring(s.cuts)) end
    end end end
    check(worst == "", "star: he stops at the edge of a drop - she is put on his side of it" .. worst)
end

-- He only slows to a walk: whole again, she goes on with him, wherever the star was.
do
    for _, side in ipairs({ 200, -200 }) do
        local s, now, x = {}, 0, 0
        local function step(v, gather)
            now, x = now + 0.02, x + v * 0.02
            M.follow(s, { x = x, y = 0, z = 0, vx = v, vy = 0, yaw = 0, half_height = 90, standing = 90, falling = false, gather = gather },
                0.02, now, function() return 0 end, function() return false, 1 end)
        end
        for _ = 1, 400 do step(600) end
        local started, stood, far = nil, true, 0
        for i = 1, 400 do -- the star touches her body 0.4 s after she is put
            step(160, i <= 20 and { n = 1, go = true, x = x + side, y = 100, z = 150 } or nil)
            if i <= 20 and s.speed > 0 then stood = false end
            if i > 20 and not started and s.v > 20 then started = (i - 20) * 0.02 end
            far = math.max(far, math.sqrt((s.x - x) ^ 2 + s.y ^ 2))
        end
        check(stood and started ~= nil and started < 1 and far < 400, string.format(
            "star %s: he walks on - she goes with him %.2f s after she is whole (%.1f m from him at most)", side > 0 and "ahead" or "behind", started or -1, far * 0.01))
    end
end

do
    -- the whole frame: the file is made, named once before the first camera, read while she comes along; the cut's line comes
    -- right before her placement
    local record, path_said, made, star = "", nil, 0, nil
    gather_open = function(name, mode)
        if mode == "wb" then made, path_said = made + 1, name; return { close = function() end } end
        return { setvbuf = function(_, how) check(how == "no", "star's file: read unbuffered") end, close = function() end, seek = function() return 0 end,
            read = function(_, n) check(n == M.GATHER_RECORD, "star's file: one whole record"); return record ~= "" and record or nil end }
    end
    local _, _, _, written = run_frames({}, 320, function(w)
        w.pawn_loc = w.pawn_loc or { X = 0, Y = 0, Z = 188 }
        w.on_frame = function(i)
            local v = i > 60 and i <= 260 and 600 or 0 -- he runs, and stops
            w.pawn_loc.X, w.pawn_vel = w.pawn_loc.X + v / 60, { X = v, Y = 0, Z = 0 }
            if i == 261 then
                star = { w.pawn_loc.X * 0.01 + 1.2, w.pawn_loc.Y * 0.01 + 1.6 } -- 2 m from him
                record = string.format("%-95s\n", string.format("3 1 %.3f 3.000 %.3f 3", star[1], star[2]))
            end
        end
    end)
    gather_open = nil
    local all = table.concat(written)
    local s_at, c_at = all:find("\nS [^\n]+astra%-gather%-TestGame%.txt\n"), all:find("\nC ")
    check(made == 1 and s_at ~= nil and c_at ~= nil and s_at < c_at and select(2, all:gsub("\nS ", "")) == 1, "star's file: made and named once, before the first camera")
    local _, cuts = all:gsub("\nD\nA ", "")
    local _, any = all:gsub("\nD\n", "")
    check(cuts == 1 and any == 1, "star's file: a cut goes right before a placement, once (" .. cuts .. " of " .. any .. ")")
    local at = {}
    for w in (all:match("\nD\n(A [^\n]+)") or ""):gmatch("%S+") do at[#at + 1] = tonumber(w) or w end
    check(at[1] == "A" and near(at[2], star[1], 0.02) and near(at[4], star[2], 0.02),
        string.format("star's file: that placement is under the star (%s, %s; star %.2f, %.2f)", tostring(at[2]), tostring(at[4]), star[1], star[2]))
    check(path_said ~= nil and all:find("\nS " .. path_said .. "\n", 1, true) ~= nil, "star's file: the one it names is the one it made")
end

do
    -- what another handle writes into the file is what the next look reads (Windows: no buffer in between)
    if os.getenv("TEMP") then
        gather_open = disk_open
        local file = M.make_gather_file("AstraUE test")
        check(file ~= nil and file:find("astra-gather-AstraUEtest.txt", 1, true) ~= nil, "star's file: made on this disk")
        local out = assert(disk_open(file, "r+b"))
        out:setvbuf("no")
        local stale = M.gather_look() ~= nil and 1 or 0
        for n = 1, 300 do
            out:seek("set", 0)
            out:write(string.format("%-95s\n", string.format("%d 1 %.3f 2.000 3.000 %d", n, n, n)))
            local g = M.gather_look()
            if g == nil or g.n ~= n or g.x ~= n * 100 then stale = stale + 1 end
        end
        out:close()
        check(stale == 0, "star's file: every look reads what was just written (" .. stale .. " stale of 300)")
        M.drop_gather_file()
        gather_open = nil
        os.remove(file)
    end
end

do
    -- the size the player set for her (Astra's slider, p.size): the laws
    check(M.pace_at(1) == 1 and M.pace_at(0.5) == 0.5 and M.pace_at(4) == 2 and M.pace_at(0) == 1 and M.pace_at(0 / 0) == 1 and M.pace_at(math.huge) == 1,
        "her size: smaller, her paces go down with it; bigger, up by its root; no size is 1")
    check(M.wider_at(1, 350, 3000) == 1 and M.wider_at(0.5, 350, 3000) == 1 and M.wider_at(2, 350, 3000) == 2 and near(M.wider_at(2, 1500, 3000), 1.4),
        "her size: only a bigger one stands farther off, and sets off no farther than 0.7 of where she is put")
    check(M.size_of(string.format("%-31s\n", "3 0.5000 3")) == 0.5 and M.size_of(string.format("%-31s\n", "3 0.5000 4")) == nil and M.size_of("") == nil
        and M.size_of(nil) == nil and M.size_of(string.format("%-31s\n", "3 0 3")) == nil, "her size: a whole record is read, a half written one is not")

    -- he walks, runs and stands; `size`: nil (never told), or what the player set. Returns what she did, frame by frame
    local function walk(size, pace, seconds, sweep, half)
        local s, px, t, o = { placed = false, x = 0, y = 0, z = 0, yaw = 0 }, 0, 0, { way = {}, top = 0, near = 1e9, far = 0, hurry = 1 }
        for _ = 1, (seconds + 40) * 60 do
            t = t + 1 / 60
            local v = t > 3 and t < 3 + seconds and pace or 0
            px = px + v / 60
            M.follow(s, { x = px, y = 0, z = 0, yaw = 0, half_height = half or 88, standing = half or 88, size = size }, 1 / 60, t, nil, sweep)
            local d = math.sqrt((s.x - px) ^ 2 + s.y ^ 2)
            o.way[#o.way + 1] = string.format("%.17g %.17g %.17g %.17g %s", s.x, s.y, s.yaw, s.speed, M.avatar_line(s))
            o.top, o.hurry, o.near = math.max(o.top, s.v or 0), math.max(o.hurry, s.hurry or 1), math.min(o.near, d)
            if v > 0 and t > 8 then o.far = math.max(o.far, d) end
            if v > 0 and t > 15 then o.steady = math.max(o.steady or 0, d) end
            if s.mode == "roam" and (s.v or 0) > (o.stroll or 0) then o.stroll = s.v end
        end
        o.s = s
        return o
    end
    for _, half in ipairs({ 88, 200 }) do
        for _, pace in ipairs({ 160, 600 }) do
            local a, b = walk(nil, pace, 20, nil, half), walk(1, pace, 20, nil, half)
            check(table.concat(a.way) == table.concat(b.way), string.format("her size: at 100 %% every step is what it is without it (%d, %d cm/s)", half, pace))
        end
    end
    local own, half, twice = walk(1, 350, 30), walk(0.5, 350, 30), walk(2, 350, 30)
    check(own.stroll >= M.STROLL_SLOWEST * 0.9 and half.stroll <= M.STROLL_FASTEST * 0.5 + 0.01 and twice.stroll <= M.STROLL_FASTEST * math.sqrt(2) + 0.01
        and twice.stroll > M.STROLL_FASTEST, string.format("her size: her strolls go by it (%.0f, %.0f and %.0f cm/s at 100, 50 and 200 %%)", own.stroll, half.stroll, twice.stroll))
    check(half.way[1]:find(" 0.500\n", 1, true) ~= nil and twice.way[1]:find(" 2.000\n", 1, true) ~= nil, "her size: it is in the first placement, no easing before she is seen")
    check(twice.near >= 2 * M.KEEP - M.SPACE_GIVE and own.near < 2 * M.KEEP and half.near >= M.KEEP - M.SPACE_GIVE,
        string.format("her size: at 200 %% she keeps twice as far off, at 50 %% as far as ever (%.0f, %.0f, %.0f cm at the nearest)", own.near, half.near, twice.near))
    check(half.hurry == M.HURRY and half.top > M.RUN_TOP * 0.5 and half.top <= M.RUN_TOP * 0.5 * M.HURRY + 0.01 and half.far < 500 and half.s.teleports == 0,
        string.format("her size: a small one hurries after him and stays with him (%.0f cm/s, %.0f cm off at most)", half.top, half.far))
    check(own.hurry == 1 and twice.hurry == 1, "her size: only a small one hurries")
    local quick, nearly = walk(0.5, 600, 30), walk(0.8, 500, 30)
    check(quick.top <= M.RUN_TOP * 0.5 * M.HURRY + 0.01 and nearly.top <= M.RUN_TOP + 0.01 and nearly.hurry <= 1.25 + 1e-9,
        string.format("her size: hurrying she is never faster than at 100 %% (%.0f cm/s at 80 %%)", nearly.top))
    -- behind a player who walks on and on she is never put beside him, nor drops back and catches up over and over
    for _, pace in ipairs({ 200, 250, 300, 350 }) do
        for _, size in ipairs({ 0.5, 0.7, 0.85, 1 }) do
            local long = walk(size, pace, 120)
            check(long.s.teleports == 0 and long.steady <= 350, string.format("her size: at %.0f %% she keeps up with a walk of %d cm/s for two minutes (%d teleports, %.0f cm off at most)",
                size * 100, pace, long.s.teleports, long.steady))
        end
    end
    -- a corridor 5 m wide, he in its middle: the wide place beside him is in the wall
    local walls = function(_, y1, _, y2)
        if math.abs(y2) <= 250 or math.abs(y2) <= math.abs(y1) then return false, 1 end
        return true, math.max(0, (250 - math.abs(y1)) / (math.abs(y2) - math.abs(y1)) - 0.02)
    end
    local hall, ordinary = walk(2, 160, 40, walls), walk(1, 160, 40, walls)
    check(hall.s.teleports <= ordinary.s.teleports and hall.s.wide < 2, string.format(
        "her size: no room for a big one's place beside him - she comes as near as at 100 %% (%d teleports, %d at 100 %%)", hall.s.teleports, ordinary.s.teleports))
    -- the slider is moved while she stands there: no jump of her size, no step of hers
    local s, t, most = { placed = false, x = 0, y = 0, z = 0, yaw = 0 }, 0, 0
    for i = 1, 200 do
        t = t + 1 / 60
        local was = M.body(s)
        M.follow(s, { x = 0, y = 0, z = 0, yaw = 0, half_height = 88, standing = 88, size = i > 100 and 2 or 1 }, 1 / 60, t)
        if i > 1 then most = math.max(most, M.body(s) - was) end
    end
    check(near(M.body(s), 2) and most <= M.SET_EASE / 60 + 1e-9, string.format("her size: a change comes in smoothly (%.4f a frame at most)", most))
    -- before his lens she stands farther off when bigger, and one too big or too small for its picture does not come up to it
    check(near(M.lens_away(160, 0, 1.2), M.LENS_OFF * 1.2) and M.lens_away(160, 0, 2) == nil and M.lens_away(160, 0, 0.5) == nil, "her size: her visit to his lens goes by it")
end

do
    -- the whole frame: the file named once, she told as sized by us right before the first placement that is, each one before
    -- it at the game's own size. `answers(i)`: what the add-on has written by frame i
    local function sized(answers, n, before)
        local record, made = "", 0
        size_open = function(_, mode)
            if mode == "wb" then made = made + 1; return { close = function() end } end
            return { setvbuf = function(_, how) check(how == "no", "size file: read unbuffered") end, close = function() end, seek = function() return 0 end,
                read = function(_, bytes) check(bytes == M.SIZE_RECORD, "size file: one whole record"); return record ~= "" and record or nil end }
        end
        local _, _, _, written = run_frames({}, n, function(w)
            w.on_frame = function(i)
                record = answers(i)
                if before then before(w, i) end
            end
        end)
        size_open = nil
        local all, scales, told_at, a = table.concat(written), {}, nil, 0
        for l in all:gmatch("[^\n]+") do
            if l == "Z 1" then told_at = told_at or a + 1 end
            if l:sub(1, 2) == "A " then a = a + 1; scales[a] = tonumber(l:match("(%S+)$")) end
        end
        return all, scales, told_at, made
    end
    local function say(k, n) return string.format("%-31s\n", string.format("%d %.4f %d", n or 1, k, n or 1)) end
    local all, scales, told_at, made = sized(function(i) return i < 10 and "" or i < 12 and string.format("%-31s\n", "1 2.0000 0") or say(2) end, 60)
    local named = all:find("\nZ [^\n]+astra%-size%-TestGame%.txt\n")
    check(made == 1 and named ~= nil and named < all:find("\nC ") and select(2, all:gsub("\nZ [^\n]+%.txt\n", "")) == 1, "size file: made and named once, before the first camera")
    check(select(2, all:gsub("Z 1\n", "")) == 1 and select(2, all:gsub("Z 1\nA ", "")) == 1, "size file: she is said to be sized here once, right before a placement")
    local first = scales[1]
    check(told_at ~= nil and told_at > 1 and near(scales[told_at - 1], first) and near(scales[told_at], first * 2, 0.002) and near(scales[#scales], first * 2, 0.002),
        string.format("size file: every placement before it is the add-on's to size, that one and all after it are ours (%s, then %s)", tostring(first), tostring(told_at and scales[told_at])))
    -- an add-on that knows no such file writes nothing into it: it, or her engine, sizes her as ever
    all, scales, told_at = sized(function() return "" end, 60)
    local same = true
    for _, k in ipairs(scales) do same = same and k == first end
    check(told_at == nil and same and #scales > 50, "size file: an older add-on - she is never said to be sized here, and is not")
    -- she comes back to the screen (a menu): a change made meanwhile is there at once
    all, scales = sized(function(i) return i < 40 and say(1) or say(0.5, 2) end, 80, function(w, i) w.paused = i >= 30 and i < 50 end)
    local steps, last = 0, scales[1]
    for _, k in ipairs(scales) do if k ~= last then steps = steps + 1 end last = k end
    check(near(last, first * 0.5, 0.002) and steps == 1, "size file: changed while she was not to be seen, it is there at once (" .. steps .. " steps to it)")
end

do
    if os.getenv("TEMP") then
        size_open = disk_open
        local file = M.make_size_file("AstraUE test")
        check(file ~= nil and file:find("astra-size-AstraUEtest.txt", 1, true) ~= nil and M.size_look() == nil, "size file: made on this disk, empty")
        local out = assert(disk_open(file, "r+b"))
        out:setvbuf("no")
        out:write(string.format("%-31s\n", "1 1.2500 1"))
        check(M.size_look() == 1.25, "size file: a look reads what was just written")
        out:close()
        M.drop_size_file()
        size_open = nil
        os.remove(file)
    end
end

io.stdout:write(string.format("AstraUE: %d checks, %d failed\n", checks, failed))
os.exit(failed == 0 and 0 or 1)
