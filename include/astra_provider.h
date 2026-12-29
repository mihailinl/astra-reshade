/* astra_provider.h - the in-process PROVIDER API of the astra-reshade add-on (astra.addon64).
 *
 * The add-on composites Astra into a game's picture; it knows nothing about the game. A PROVIDER - a mod
 * living in the same process (a UE4SS mod, a Unity plugin, a script) - tells it, once per game frame,
 * where the game's camera is and where she stands. The add-on does the rest: the link to her engine,
 * her picture from its frame ring, re-projection onto the presented camera, the depth test.
 *
 * Two ways in, one API:
 *   1. Native: GetModuleHandleW(L"astra.addon64") + GetProcAddress for the functions below (C ABI,
 *      x64 calling convention). The add-on is loaded by ReShade when the game's swap chain is made,
 *      which can be after your mod starts: look it up again until it is there.
 *   2. A named pipe, for providers that cannot call native code (UE4SS Lua): one text line per call,
 *      see PIPE PROTOCOL below. The pipe server calls exactly these functions.
 *
 * Every function may be called from any thread (the game thread, usually). The add-on reads at
 * presentation; a writer never blocks it and it never sees half a write (seqlocks). Calls are cheap:
 * a copy into a slot.
 *
 * COORDINATES: glTF's - right-handed, +Y up, METRES, the game's ABSOLUTE world position (double).
 * The add-on keeps a floating origin near her, so kilometres-wide worlds lose no precision.
 * (Unreal: gl = (x, z, y) * 0.01 from UE's (x forward, y right, z up) centimetres.)
 *
 * PIPE PROTOCOL (\\.\pipe\astra-provider, byte mode, ASCII lines ending in '\n', fields split by spaces):
 *   C <frame> <px> <py> <pz> <fx> <fy> <fz> <ux> <uy> <uz> <fov> <v|h> <aspect> <near> [<far> [<clock>]]
 *                                                     astra_provider_camera (with <far>: astra_provider_camera2; <far> 0:
 *                                                     none). <clock>: the game's own clock at that camera, REAL seconds
 *                                                     from any zero, a sum of the steps its world made
 *   A <px> <py> <pz> <fx> <fy> <fz> <ux> <uy> <uz> <vx> <vy> <vz> <speed> <0|1> <scale>    astra_provider_avatar
 *   N <point>                                                                             astra_provider_anchor
 *   B <0|1>                                                                               astra_provider_carried
 *   F [<qx> <qy> <qz> <qw>]                                                              astra_provider_rebase
 *   G <x> <y> <z> | G                                                                     astra_provider_look
 *   D                                                                                     astra_provider_cut
 *   S <file>                                                                              astra_provider_gather, see below
 *   Z <file> | Z <0|1>                                                                    astra_provider_size | astra_provider_sizes_her
 *   K <name> <value|null>                                                                 astra_provider_param
 *   W <scale|null>                                                                        astra_provider_time
 *   H <px> <py> <pz> <r> | H                                                              astra_provider_touch
 *   V <0|1>                                                                               astra_provider_visible
 *   L <tx> <ty> <tz> <r> <g> <b> <intensity> <visible>                                    astra_provider_light
 *   P <state> | T <token> | R                                                             astra_provider_cue
 *   I <integration> <game name ...>                                                       astra_provider_identity
 *   E <engine>                                                                            astra_provider_engine
 *   M <text>                                                                              astra_provider_log
 * While her engine takes the rests (the tokens rest_floor, rest_lie, rest_wall, rest_lean, rest_camera, rest_play, rest_end) a
 * second pipe exists, \\.\pipe\astra-provider-rests: look whether it is there (opening it succeeds, or fails with anything but
 * "no such file") before sending any of them, and never read it. A third, \\.\pipe\astra-provider-player-back, is there while
 * she takes the token player_back: send it instead of rest_end when the player is back while she is at rest_camera and does
 * not go, and let her stand 4.8 s, facing him, before she walks: she waves to him.
 * S: a pipe cannot be asked, so the add-on writes what astra_provider_gather answers into a small file of the provider's.
 * The provider makes it, empty, under a name astra-gather<...>.txt (its absolute path, the game's own code page), and
 * names it once, before its first camera. It holds one record of 96 bytes: "<n> <state> <x> <y> <z> <n>" - state 1: act
 * on it; 2: the same gathering, too late to act on; 0: none. Read it in one read, unbuffered; the two numbers differ: it
 * was half written, look again.
 * Z: the same way what astra_provider_size answers goes into a file the provider made, empty, under a name
 * astra-size<...>.txt, and named at any time. One record of 32 bytes: "<n> <k> <n>" - k the size, n one more at every
 * change; it is written at once, at every change, and when her engine is gone (k is 1 then). An empty file: not written yet.
 * Send "Z 1" once you have read the first record and right before the first A whose scale you multiplied by it: every A
 * before it is multiplied by the add-on, every A after it is not. The end of the pipe takes both back.
 * A frame's lines may come in one write ("A ...\nC ...\n"); send the avatar BEFORE the camera.
 * astra_provider_on_present has no line: a pipe cannot call back. Nor have astra_provider_feet and astra_provider_ground:
 * a pipe cannot read her feet back to cast its rays from; nor astra_provider_head.
 */
#ifndef ASTRA_PROVIDER_H
#define ASTRA_PROVIDER_H

#ifdef __cplusplus
extern "C" {
#endif

/* 1: camera, avatar, visible, light, cue, identity.
 * 2: + camera2 (the far plane), anchor, param, log, on_present.
 * 3: + engine.
 * 4: + carried.
 * 5: + time.
 * 6: + feet, ground.
 * 7: + link_context, link_event, link_quiet, link_state.
 * 8: + link_tools, link_take_call, link_result, link_world.
 * 9: + touch.
 * 10: + head.
 * 11: + rebase.
 * 12: + look.
 * 13: + gather, cut.
 * 14: + clock, draws, size, sizes_her. Look a newer function up by name: an older add-on has none (GetProcAddress gives NULL). */
#define ASTRA_PROVIDER_VERSION 15

#ifdef ASTRA_PROVIDER_EXPORTS
#define ASTRA_PROVIDER_API __declspec(dllexport)
#else
#define ASTRA_PROVIDER_API
#endif

/* ASTRA_PROVIDER_VERSION of the add-on that is loaded. */
ASTRA_PROVIDER_API int astra_provider_version(void);

/* The game's camera for one game frame - the FINAL view the game renders this frame with.
 *   frame   your frame counter, increasing (a jump back is taken as a restart of the provider)
 *   pos     the eye; fwd: where it looks (unit); up: its up (unit, not parallel to fwd)
 *   fov_deg the field of view in degrees; fov_is_horizontal: 1 if fov_deg spans the width (Unreal's
 *           default), 0 if it spans the height
 *   aspect  the width/height that fov refers to; 0 = the game's back buffer's
 *   near_m  the game's near clip plane in metres (its depth buffer is linearised with it); 0 = 0.1 */
ASTRA_PROVIDER_API void astra_provider_camera(unsigned long long frame, const double pos[3], const float fwd[3], const float up[3],
	float fov_deg, int fov_is_horizontal, float aspect, float near_m);

/* The same with the game's far clip plane (metres) - for a game whose depth buffer (reversed Z) has one: the
 * add-on linearises the game's depth with near AND far. far_m 0 = none (an infinite projection, as
 * astra_provider_camera assumes). Version 2. */
ASTRA_PROVIDER_API void astra_provider_camera2(unsigned long long frame, const double pos[3], const float fwd[3], const float up[3],
	float fov_deg, int fov_is_horizontal, float aspect, float near_m, float far_m);

/* The game's own clock at the NEXT camera given from this thread: seconds from any zero, a sum of the steps its world had
 * made when it stood as that camera shows it (a camera read before the frame's step shows the step BEFORE). Say it before
 * every camera: her star flies by it, and by the cameras' arrivals alone it trembles as they do. Version 14. */
ASTRA_PROVIDER_API void astra_provider_clock(double game_s);

/* Where she stands this frame: pos = her FEET; fwd her facing; up (may be NULL: she stays upright);
 * vel her velocity m/s (may be NULL); speed her ground speed m/s (a raw fact - her animation set decides
 * walk/run); airborne: off the ground (debounce it); scale: her size, 0 = 1. */
ASTRA_PROVIDER_API void astra_provider_avatar(const double pos[3], const float fwd[3], const float up[3], const float vel[3], float speed,
	int airborne, float scale);

/* Which point of her `pos` names (astra_provider_avatar): "feet" (the default), or a VRM humanoid bone - "hips"
 * with the seat point puts her pelvis on a seat. Kept until changed; NULL or "" = "feet". Version 2. */
ASTRA_PROVIDER_API void astra_provider_anchor(const char *point);

/* Something carries her - a car she sits in, a lift, a moving platform - and the air around her moves with it: her
 * placement's motion is then not her travel through the air, and her hair and clothes feel none of it (in a car they
 * streamed as if she ran beside it). Kept until changed; 0 (the default) = she moves through still air. Version 4. */
ASTRA_PROVIDER_API void astra_provider_carried(int carried);

/* The coordinates the provider gives changed, and nobody moved: from the next astra_provider_avatar on, her placement,
 * the camera and the sun are in a new frame (a runner that follows a planet's up re-expressing her where she stands).
 * Without it her engine reads the change as a jump and her hair and particles stay behind at the old numbers. Call it
 * once, right BEFORE the placement in the new frame. turn: NULL when the new frame's axes are the old one's (only the
 * origin moved); else the unit quaternion x, y, z, w (glTF axes) that takes a direction given in the old frame to the
 * same direction given in the new one - her engine turns what it keeps about her by it (a streak of her light far from
 * her body moved by the turn's lever at every new frame, Astroneer). Version 11. */
ASTRA_PROVIDER_API void astra_provider_rebase(const float turn[4]);

/* The player's head (absolute world, glTF metres), for a game whose camera is not the player's own eyes: she looks at it, and
 * her engine takes the player's place, pace and distance from it. Without it both come from the camera - right in first
 * person, and in third person only a guess. pos NULL: none (she looks into the camera again). Goes with each
 * astra_provider_avatar from the next one on, until changed; astra_provider_rebase forgets it (it is in the old frame), so
 * after a rebase give it again before the placement. Refused: not finite. Version 12. */
ASTRA_PROVIDER_API void astra_provider_look(const double pos[3]);

/* The next astra_provider_avatar PUTS her there: she did not walk. Her engine starts her over in the new place instead of
 * reading the way there as her motion. Give that placement no speed and no velocity. Version 13. */
ASTRA_PROVIDER_API void astra_provider_cut(void);

/* Where she comes back to a body. While the player runs she flies beside him as a star; when he slows, her engine says
 * where the star is, so that she gathers there and not where her unseen body ran, behind him. Ask every frame while she
 * follows him. Returns the gathering's number - a new one for each - or 0: none (it is over, he runs again, her engine is
 * gone). pos: where the star flies - a point in the AIR, in the coordinates of your astra_provider_avatar (glTF axes,
 * metres, absolute; after an astra_provider_rebase the answer is 0 until her engine says a new one). age_ms: since the
 * engine said it. Either may be NULL.
 * On a number you have not seen, not older than 500 ms (then her engine has given up waiting): put her body ONCE on the floor
 * under it along her up - as far from him as the star is, but outside her personal space and no farther than she would set
 * off after him from; no wall between them; the point's own direction from him first, then 20, 40 and 60 degrees to
 * either side, the edge of a drop last of all; no such place: her usual one beside him. Either way astra_provider_cut and the placement, facing him, no
 * teleport_out or teleport_in. She stands there while the number stays, 3 s at most.
 * The first call also tells her engine that the provider does this (it asks no other): call it before your first camera.
 * Version 13. */
ASTRA_PROVIDER_API unsigned astra_provider_gather(double pos[3], int *age_ms);

/* Her size in this game as the player set it in Astra: 0.5 to 2 (times the add-on's own `Size`), 1 = the size you give her.
 * 1 too while no engine has told it. Ask it every frame: it changes while they play. Without astra_provider_sizes_her the
 * add-on multiplies your astra_provider_avatar's scale by it and you need not know it. A provider that fits what goes with
 * her body to it - her pace, her distances, the hand on her head - multiplies it in itself:
 *   astra_provider_sizes_her(1): the scale of every astra_provider_avatar AFTER this call has the size in it already, the
 *   add-on multiplies those by nothing. Kept until 0 - say 0 before your module unloads.
 * Version 14. */
ASTRA_PROVIDER_API float astra_provider_size(void);
ASTRA_PROVIDER_API void astra_provider_sizes_her(int on);

/* One more animator parameter for her animation set, beside speed and airborne: a RAW fact (a number; a bool
 * as 1/0), never a decision - what it means is her set's call. name: [A-Za-z_][A-Za-z0-9_]*, <= 32 characters.
 * Kept and sent with every placement until changed; a NaN value hands it back to the set's default. At most 16
 * (more are refused). Version 2. */
ASTRA_PROVIDER_API void astra_provider_param(const char *name, float value);

/* How fast the game's WORLD runs against the wall clock - a raw fact: 0.3 while a bullet time or a Sandevistan slows it
 * to 30 %, above 1 for a fast-forward (at most 4); NaN when it runs at its own rate again. Her body (her clips, her
 * hair's and clothes' springs, her breath) follows it; her voice does not. Kept until changed and said again to every
 * engine connection; call it when the rate CHANGES (a level, not a stream). A paused world is no scale: hide her
 * (astra_provider_visible) instead. Refused: a negative or infinite scale. Version 5. */
ASTRA_PROVIDER_API void astra_provider_time(float scale);

/* Her feet - the ankles of her body, the bones leftFoot and rightFoot - where the picture of her the add-on composited last
 * shows them (absolute world, glTF metres; moved along with her as that picture is): to find the ground under each
 * (astra_provider_ground). Returns which it wrote: 1 = left, 2 = right, 3 = both; 0 = none known (no picture of her for a
 * quarter of a second, a 2D character, an engine that streams no bones). Either pointer may be NULL. Version 6. */
ASTRA_PROVIDER_API int astra_provider_feet(double left[3], double right[3]);

/* Her head - the bone `head`, where her neck meets her skull - where the picture of her the add-on composited last shows it
 * (absolute world, glTF metres; moved along with her as that picture is): for a player that touches it, say a hand held on
 * her crown. Her crown is above it by her head's own height, which her body and size set. Returns 1 when it wrote pos; 0
 * when not known (no picture of her for a quarter of a second, a 2D character, an engine that streams no bones). Version 10. */
ASTRA_PROVIDER_API int astra_provider_head(double pos[3]);

/* The ground under her feet, as the game found it - a ray down from a little above each foot (astra_provider_feet),
 * through the game's static world, never her own collider. Per foot six numbers: a point of the ground under it
 * (absolute world, glTF) and the ground's up there (its surface normal, any length; zero = straight up). mask: 1 = left
 * is given, 2 = right; a side you found nothing under is left out. Her legs set her feet on it: her pelvis goes down to
 * the lower foot's ground, the other leg bends onto the higher, a planted foot lies on a slope; ground farther from her
 * `pos` than about a stair and a half is not hers and is ignored. Sent with her placement while younger than a quarter
 * of a second and while her anchor is her feet: call it each frame you have rays, and stop while she is in the air or
 * seated (without it she stands on the flat floor at her `pos`). Version 6. */
ASTRA_PROVIDER_API void astra_provider_ground(const double left[6], const double right[6], int mask);

/* What TOUCHES her this frame - a raw fact: the player's hand on her head, stroking it. pos: where the touching thing is
 * (absolute world, glTF metres: the palm, or the hand's bone); r: its size as a sphere, metres, 0 to 0.5 (about 0.08 for a
 * hand around its wrist bone). NULL pos: nothing touches her any more. Call it every frame while it touches: one older
 * than a quarter of a second is over. Her engine reads it as the desktop's mouse over her head, as CONTACT: a hand that
 * moves on her head strokes it (her head_stroke_start / head_stroke_end, raised by her engine itself), her head gives
 * the way the hand goes and her hair swings with it. Returns 1 when her engine reads touches (the link is up and its caps
 * list `touch`): then never cue those two tokens yourself. 0: no engine that does (none connected yet, or an older one) -
 * if your game knows she is being petted, say so with astra_provider_cue("trigger", "head_stroke_start"), and
 * "head_stroke_end" when it is over. A NULL pos is a harmless way to ask. Refused (nothing kept): a non-finite point, a
 * radius outside 0..0.5. Version 9. */
ASTRA_PROVIDER_API int astra_provider_touch(const double pos[3], float r);

/* 0: she is not shown (a menu, a loading screen, the game paused). Default 1. A provider that stops
 * sending cameras hides her too (after ~0.3 s). */
ASTRA_PROVIDER_API void astra_provider_visible(int visible);

/* The game's sun (or moon): toward it (unit, world), its colour (linear), intensity relative to a clear
 * noon (1), and how much of her is in it (0..1). Sent to her engine ~10 times a second. */
ASTRA_PROVIDER_API void astra_provider_light(const float toward[3], const float color[3], float intensity, float visible);

/* An animation cue, the same ones Astra's daemon sends: kind "play" (enter <name> - a state of her
 * animation set), "trigger" (raise token <name>), "resume" (name ignored). Names: [A-Za-z0-9_.-], <= 64. */
ASTRA_PROVIDER_API void astra_provider_cue(const char *kind, const char *name);

/* Who is providing (shown to Astra's owner; optional): an integration id ("astra.unreal") and the game's
 * display name. Before the first camera, or the add-on reconnects to say it. */
ASTRA_PROVIDER_API void astra_provider_identity(const char *integration, const char *game);

/* The game's engine, a raw fact: "unreal" (any Unreal 4 or 5 game). The add-on decides what it allows: in a game
 * declared Unreal, Astra is drawn BEFORE the game's tonemapper when it finds it (the game's grade, bloom and UI then
 * apply to her; her colours are mapped through Unreal's default tone curve) - anywhere else, and without this call,
 * she is drawn at presentation, over the finished picture. Names: [A-Za-z0-9_.-], <= 64; kept until changed, NULL or
 * "" = none. Version 3. */
ASTRA_PROVIDER_API void astra_provider_engine(const char *engine);

/* A line for the add-on's log (astra-reshade.log, beside Astra's settings for this game): a provider's own
 * diagnostics in the same file. Rate-limited (its first 200 lines, then every 100th). Version 2. */
ASTRA_PROVIDER_API void astra_provider_log(const char *line);

/* ASTRA LINK (AstraPlugins spec/games/link-v1.md): what happens in the game, for Astra's AI - not for her body (that is
 * astra_provider_param and astra_provider_cue). The add-on keeps the session with Astra's daemon itself, and only when
 * Astra's launcher wrote a link file for the integration named in astra_provider_identity (a Play through Astra of a
 * game integration from its signed catalogue); otherwise these calls do nothing. What reaches the AI is what the
 * person switched on for the game, checked by the daemon against the schemas in the integration's astra-gi.toml
 * ([integration.link]). No pipe line: a pipe line is at most 1 KiB, a context up to 2. Version 7.
 *
 * The context: what the game is like now, as ONE flat JSON object under the integration's context schema - plain
 * values only, no string but an enum's id (`{"district":"watson","hour":21,"combat":false}`); it replaces the last
 * one. Call it whenever a fact changes (the same value again costs nothing); it goes at most every 1.25 s, the newest
 * waiting value wins, and again at the start of every session. At most 2 KiB. */
ASTRA_PROVIDER_API void astra_provider_link_context(const char *json);

/* An event, ONCE at the moment it happens: `word` one of session_started, session_ended, player_hurt, player_fell,
 * player_died, player_revived, goal_reached, work_ended (v1's closed list); `json` its data, a flat object under the
 * event's schema (NULL or "" = {}). Dropped when no session is live, the person did not grant it, or over the rate
 * (under 2 a second). At most 4 KiB. A state that lasts is the context, never an event. */
ASTRA_PROVIDER_API void astra_provider_link_event(const char *word, const char *json);

/* 1 while a menu, a cutscene, a pause or a loading screen is up (Astra does not speak on her own meanwhile), 0 when play
 * resumes. Goes when it changes. */
ASTRA_PROVIDER_API void astra_provider_link_quiet(int on);

/* 0: no Link (none yet, none for this launch, or ended), 1: connecting, 2: live - e.g. to say session_started only
 * once a session can hear it. */
ASTRA_PROVIDER_API int astra_provider_link_state(void);

/* TOOLS (link-v1.md §4-5): what Astra's AI may ask the game for - the integration declares them in its astra-gi.toml
 * ([[integration.link.tools]]: a name, its params and result schemas, its danger), the person switches them on, and
 * the provider runs them. Version 8.
 *
 * `names`: the tools this provider runs, by their declared names (1-32 characters of [a-z0-9_]), parted by commas or
 * blanks; each call replaces the list. A call for any other tool, or for one the person has not granted (the session's
 * welcome / grants: a `game` tool only while "She may act in the game" is on), is answered `unknown_tool` at once - and
 * so is every call while the provider has named none. */
ASTRA_PROVIDER_API void astra_provider_link_tools(const char *names);

/* Call on the game's thread, once a frame: the oldest call waiting into the buffers (each `*_size` bytes with its NUL;
 * 129 for the id and 33 for the tool are always enough; a call whose args do not fit is answered `failed` for the
 * provider, and the next one taken), 1 - or 0 when none waits. `tool` is the
 * declared name; `args` one JSON object under the tool's params schema ("{}" when it has none). A call is the
 * provider's to answer with astra_provider_link_result within 9 s of its arrival: the add-on answers `busy` for a call
 * not taken by then (a loading screen) and `failed` for one taken and not answered. Work that lasts answers at once
 * and goes on (link-v1.md §5 "Long work answers at once"). */
ASTRA_PROVIDER_API int astra_provider_link_take_call(char *id, int id_size, char *tool, int tool_size, char *args, int args_size);

/* The answer to a call taken, once. `ok` 1: `json` its data, one JSON object under the tool's result schema - names
 * from its enums, numbers, booleans, never free text (NULL or "" = {}); the whole message at most 16 KiB, else it goes
 * as `too_large`. `ok` 0: `json` a refusal code of link-v1.md §5's closed list (not_holding, not_in_world, player_dead,
 * busy, not_alone, no_tool, tool_too_weak, bag_full, too_far, limit_reached, failed, unknown_tool, too_large,
 * unknown_target, bad_args); any other goes as `failed`. An answer to a call no longer waiting is dropped. */
ASTRA_PROVIDER_API void astra_provider_link_result(const char *id, int ok, const char *json);

/* 1 while the player is alone in the world - the game hosts it and no other player is in it (a single-player game: 1,
 * once) - 0 when not. Astra offers the `danger = "game"` tools only after the game said 1 in this session, and takes
 * the player as not alone at every new one: the add-on says it again itself. A game with such tools stops their work
 * at once when it says 0 (link-v1.md §5 "Actions in the game"). */
ASTRA_PROVIDER_API void astra_provider_link_world(int alone);

/* For a provider that reads the game's camera from memory at presentation (no hook on the game's own frame):
 * `callback(context)` is called on the present thread at the start of every Present, before the add-on reads
 * anything - so a camera written inside it IS the frame being presented (the add-on's camera delay does not
 * apply to it). One provider at a time: a second registration replaces the first. NULL unregisters - do it
 * before your module unloads. Contain your own faults in it (the add-on does not wrap it: fault guards of two
 * modules must not nest). Version 2.
 * Every millisecond in it is a millisecond of every frame of the game: keep it well under one. No call that waits
 * on the process's address-space lock there - WriteProcessMemory, VirtualQuery, VirtualProtect, VirtualAlloc: a game
 * streaming its world holds that lock all the time, and five WriteProcessMemory calls a frame cost The Witcher 3
 * 14 ms of every frame (33-38 fps where it made 144, 2026-12-07). The add-on logs the callback's time every 10 s
 * (`pace:`) and warns when it passes a millisecond. */
ASTRA_PROVIDER_API void astra_provider_on_present(void (*callback)(void *context), void *context);

/* In that callback: is a picture of the game's own about to be drawn with this camera (1), or is this a Present of frame
 * generation, which shows another picture of the one already drawn (0)? With frame generation the callback runs about
 * twice for every frame the game makes. Whatever is counted by the game's frames is counted where this says 1. Version 14. */
ASTRA_PROVIDER_API int astra_provider_draws(void);

/* In that callback, where astra_provider_draws says 1: how the game's camera went from the picture before to THIS one (the
 * one about to be drawn), as the game tells its own upscaler. rows: four rows r of its matrix, prev[i] = dot(r[i], clip), both
 * in the game's clip space, without the jitter; aspect: the picture's width by its height. A provider that keeps the cameras
 * of its last frames finds the picture's among them by it: a game draws on another thread than it ticks, by none or by one
 * frame behind, and its frame numbers do not say which. 1: written; 0: not known (the game told Streamline nothing of this
 * picture, a menu, the call is outside the callback's picture). Version 15. */
ASTRA_PROVIDER_API int astra_provider_camera_moved(float rows[16], float *aspect);

#ifdef __cplusplus
}
#endif

#endif
