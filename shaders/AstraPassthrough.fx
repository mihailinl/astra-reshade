// Astra (the Astra companion's avatar) in any game ReShade runs in. The astra-reshade add-on uploads her engine's
// newest picture of her (ASTRAWORLD: premultiplied colour, ASTRADEPTH: linear depth - only her rectangle of the
// picture when the engine crops, AstraRect says where) and the camera it was drawn from; this re-projects it onto
// the game's presented camera, hides her behind the game's surfaces (its depth buffer: reversed Z, as Unreal's),
// matches the game's light and fog a little, and casts her shadow from her view from the sun when there is one.
// Always enabled (annotation): AstraActive gates it, so the game passes through untouched while she isn't out.
// Two places it runs (the add-on picks, AstraHdr says which): onto the presented picture (sRGB, or HDR: ToneShownAs), or - in an
// Unreal game (its provider says so), when the add-on finds the game's tonemapper - into the game's HDR scene colour
// right before it (linear, pre-exposed): her picture is mapped into the scene's light there (the tone functions
// below), and the game's tone curve, grade, bloom and UI then apply to her as to its world. No texture here has mipmaps: ReShade makes them with a compute
// pass, and between a game's own draws that would clobber the game's compute state.
// Into a game's upscaler's input (DLSS, before its antialiasing) she also writes her own motion into the game's motion
// vectors where she covers its sample (PS_Motion): the upscaler then carries her history along with her, not with the
// ground behind her.
// Derived from the Death Stranding add-on's AstraPassthrough.fx (same author).
#include "ReShade.fxh"
// A game integration's hooks into this compositor, as data (its own AstraGame.fxh, shipped beside this file in place
// of the foundation's empty one). Each is optional:
//   ASTRA_GAME_UI <semantic> + ASTRA_GAME_UI_ACTIVE <uniform>: a game that draws its UI into a target of its own and
//     composites it with its scene in one pass leaves no picture without the UI for her to go under: the integration
//     binds that target to the texture semantic and sets the bool uniform of that name (in every effect); her picture
//     then gets the game's UI laid back over it.
//   ASTRA_OCCLUDER_TEX <texture>: another compositor in the same game (another ReShade mod drawing its own world into
//     the picture) shares this texture by name: x its coverage (> 0.5: drawn), y its depth in metres along the game
//     camera's view axis, RGBA16F at the back buffer's size. Where it is drawn nearer than her, she is hidden. The
//     integration sets AstraOccluderActive while that compositor has written it this frame.
//   ASTRA_TONE_BEND true: a game whose own tone curve rises steeper at its top than the film curve the measured one is
//     fitted with (ToneBendOn): her light colours would be shown washed out to white there.
#include "AstraGame.fxh"
#ifndef ASTRA_TONE_BEND
	#define ASTRA_TONE_BEND false
#endif

// Every texture here sized by the target (BUFFER_*) or carrying a value from one frame to the next has a name of its
// size. ReShade compiles this effect once per size of the target it runs on (a permutation): the back buffer at
// Present, and the game's scene colour when her pass runs before its upscaler (The Witcher 3 with DLSS Quality:
// 1707x960 under a 2560x1440 back buffer). Textures of ONE name are shared by every permutation, at the size of
// whichever made them first: the other draws into a corner of a texture of the wrong size. The Witcher 3, 2026-12-07:
// her picture at 2/3 of its size in the top-left of the screen, and a frozen one of the Present path beside it.
#define ASTRA_SIZED_(name, w, h) name##w##_##h
#define ASTRA_SIZED2(name, w, h) ASTRA_SIZED_(name, w, h)
#define ASTRA_SIZED(name) ASTRA_SIZED2(name, BUFFER_WIDTH, BUFFER_HEIGHT)
#define FogParamsTex ASTRA_SIZED(FogParams_)
#define FogPrevTex ASTRA_SIZED(FogPrev_)
#define AstraLightTex ASTRA_SIZED(AstraLight_)
#define AstraLightBlurTex ASTRA_SIZED(AstraLightBlur_)
#define AstraLightMeanTex ASTRA_SIZED(AstraLightMean_)
#define AstraSeenAtTex ASTRA_SIZED(AstraSeenAt_)
#define AstraLightWTex ASTRA_SIZED(AstraLightW_)
#define AstraHerDepthTex ASTRA_SIZED(AstraHerDepth_)
#define AstraHerDepthPrevTex ASTRA_SIZED(AstraHerDepthPrev_)
#define AstraDepthPrevTex ASTRA_SIZED(AstraDepthPrev_)
#define AstraHerAtTex ASTRA_SIZED(AstraHerAt_)
#define AstraMaskNowTex ASTRA_SIZED(AstraMaskNow_)
#define AstraMaskTex ASTRA_SIZED(AstraMask_)
#define AstraMaskPrevTex ASTRA_SIZED(AstraMaskPrev_)
#define AstraMotionTex ASTRA_SIZED(AstraMotion_) // the add-on copies it into the game's motion vectors by this name

texture AstraWorldTex : ASTRAWORLD;
texture AstraDepthTex : ASTRADEPTH;
sampler sAstraWorld { Texture = AstraWorldTex; AddressU = CLAMP; AddressV = CLAMP; };
sampler sAstraDepth { Texture = AstraDepthTex; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };
// her depth seen from the sun (the engine's light view): metres along SunVDir from its near plane, 0 where she isn't
texture AstraSunTex : ASTRASUN;
sampler sAstraSun { Texture = AstraSunTex; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };
// the game's fog, read off its own picture (dark channel prior): per cell of a coarse grid, an upper bound of the
// fog's density from how washed out the darkest detail is at that depth, and the haziest colours (the fog's colour)
#define FOG_W 64
#define FOG_H 36
texture FogSigmaTex { Width = FOG_W; Height = FOG_H; Format = R32F; };
sampler sFogSigma { Texture = FogSigmaTex; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };
texture FogColourTex { Width = FOG_W; Height = FOG_H; Format = RGBA16F; };
sampler sFogColour { Texture = FogColourTex; AddressU = CLAMP; AddressV = CLAMP; };
// x: density (1/m), yzw: the fog's colour; smoothed over frames (FogPrevTex: last frame's)
texture FogParamsTex { Width = 1; Height = 1; Format = RGBA16F; };
sampler sFogParams { Texture = FogParamsTex; MinFilter = POINT; MagFilter = POINT; };
texture FogPrevTex { Width = 1; Height = 1; Format = RGBA16F; };
sampler sFogPrev { Texture = FogPrevTex; MinFilter = POINT; MagFilter = POINT; };
// the game's picture (as shown: sRGB) at quarter size with its depth (alpha, metres: whose light it is - light_near),
// then 1/32 (the light around her where nothing is near her) and its mean (its grade)
texture AstraLightTex { Width = BUFFER_WIDTH / 4; Height = BUFFER_HEIGHT / 4; Format = RGBA16F; };
sampler sAstraLight { Texture = AstraLightTex; AddressU = CLAMP; AddressV = CLAMP; };
// the same picture weighed by how near each pixel's surface is to her (rgb * w, w; PS_Light): its mips average the
// weighed light, so light_near reads it smooth at any scale (light_near)
texture AstraLightWTex { Width = BUFFER_WIDTH / 4; Height = BUFFER_HEIGHT / 4; Format = RGBA16F; MipLevels = 6; };
sampler sAstraLightW { Texture = AstraLightWTex; AddressU = CLAMP; AddressV = CLAMP; };
// her mean depth (metres) over her pixels, the frame before (PS_HerDepth; 0: none of her) - what PS_Light weighs by -
// eased over frames (AstraHerDepthPrevTex: the frame before's)
texture AstraHerDepthTex { Width = 1; Height = 1; Format = R32F; };
sampler sAstraHerDepth { Texture = AstraHerDepthTex; MinFilter = POINT; MagFilter = POINT; };
texture AstraHerDepthPrevTex { Width = 1; Height = 1; Format = R32F; };
sampler sAstraHerDepthPrev { Texture = AstraHerDepthPrevTex; MinFilter = POINT; MagFilter = POINT; };
texture AstraLightBlurTex { Width = BUFFER_WIDTH / 32; Height = BUFFER_HEIGHT / 32; Format = RGBA16F; MipLevels = 4; }; // (light_near's fallback reads a mip)
sampler sAstraLightBlur { Texture = AstraLightBlurTex; AddressU = CLAMP; AddressV = CLAMP; };
texture AstraLightMeanTex { Width = 1; Height = 1; Format = RGBA16F; };
sampler sAstraLightMean { Texture = AstraLightMeanTex; MinFilter = POINT; MagFilter = POINT; };
// what the picture shows around her, for her engine (light.seen, seen.cpp reads it back): the light at 64 x 36 points of the
// picture where she is (a: 1), and out of them two colours - around her (a: 0, she is not in the picture), the whole mean
texture AstraSeenAtTex { Width = 64; Height = 36; Format = RGBA16F; };
sampler sAstraSeenAt { Texture = AstraSeenAtTex; MinFilter = POINT; MagFilter = POINT; };
texture AstraSeenTex { Width = 2; Height = 1; Format = RGBA32F; };
#ifdef ASTRA_GAME_UI
texture AstraGameUiTex : ASTRA_GAME_UI;
sampler sAstraGameUi { Texture = AstraGameUiTex; AddressU = CLAMP; AddressV = CLAMP; };
uniform bool ASTRA_GAME_UI_ACTIVE = false; // set by the integration: the target is bound this frame
uniform float GameUiGamma < ui_type = "drag"; ui_min = 0.2; ui_max = 3.0; ui_step = 0.01; ui_label = "Game UI gamma"; > = 1.0;
uniform float GameUiStrength < ui_type = "drag"; ui_min = 0.0; ui_max = 2.0; ui_step = 0.01; ui_label = "Game UI brightness"; > = 1.0;
#endif
#ifdef ASTRA_OCCLUDER_TEX
texture ASTRA_OCCLUDER_TEX { Width = BUFFER_WIDTH; Height = BUFFER_HEIGHT; Format = RGBA16F; };
sampler sAstraOccluder { Texture = ASTRA_OCCLUDER_TEX; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };
uniform bool AstraOccluderActive = false; // set by the integration: the other compositor wrote it this frame
#endif

// Loop counts the shader compiler must not see. Under Proton, ReShade compiles with Wine's d3dcompiler_47 (vkd3d-shader)
// unless the game ships Microsoft's (most Unreal games ship none): it refuses the [fastopt] ReShade writes for [loop],
// and it unrolls every loop it can count - minutes for the march below. A count read from a uniform keeps each a real
// loop on every compiler (tools/winecheck.sh compiles this effect with Wine's).
uniform int3 AstraLoops < hidden = true; > = int3(24, 7, 3); // march steps, halvings, settling steps
uniform int3 AstraCounts < hidden = true; > = int3(48, 64, 36); // PS_FogParams' blocks; PS_HerDepth's points across, down

// [tone] Exposure: her brightness in the game's scene, before its tone curve (1: as her engine drew her)
uniform float ToneExposure < hidden = true; > = 1.0;

// What changes with every frame, set by the add-on as a texture it copies through the same command list as her picture
// (its src/frame_meta.h is the layout), never as uniforms: ReShade keeps one constant buffer per effect, rewritten on
// the CPU at every run of the effects, and the GPU reads it when it executes that run - which, for her pass before
// Unreal's tonemapper, is after the next frame's values were written: her picture drawn with the next frame's rectangle
// and camera. A copy in the command stream is executed in order with the draw. Zeros (no add-on, or no texture): she is
// not drawn.
texture AstraFrameTex : ASTRAFRAME;
sampler sAstraFrame { Texture = AstraFrameTex; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };
static const int AstraFrameRect = 0;
static const int AstraFramePlanes = 1;
static const int AstraFrameHost = 2;
static const int AstraFrameWarp0 = 3;
static const int AstraFrameWarp1 = 4;
static const int AstraFrameWarp2 = 5;
static const int AstraFrameWarpT = 6;
static const int AstraFrameWarpTan = 7;
static const int AstraFrameSunCenter = 8;
static const int AstraFrameSunRight = 9;
static const int AstraFrameSunUp = 10;
static const int AstraFrameSunDir = 11;
static const int AstraFrameSunParams = 12;
static const int AstraFrameDepthScale = 14;
static const int AstraFrameJitter = 15;
static const int AstraFrameJitterPrev = 16;
static const int AstraFrameInput = 17;
static const int AstraFramePrevClip0 = 18;
static const int AstraFramePrevClip1 = 19;
static const int AstraFramePrevClip2 = 20;
static const int AstraFramePrevClip3 = 21;
static const int AstraFrameMotion = 22;
static const int AstraFrameHerMoved = 23;
static const int AstraFrameTouch = 24;
static const int AstraFrameBloom = 25;
static const int AstraFrameSeen = 26;
#define ASTRA_FRAME(i) tex2Dfetch(sAstraFrame, int2(i, 0))
// drawn into the game's upscaler's input (before its antialiasing): each pixel is ONE sample of the frame, at its centre
// moved by the upscaler's jitter, and the upscaler averages the samples over frames
#define AstraInput (ASTRA_FRAME(AstraFrameInput).x > 0.5)
// ... the motion vectors the upscaler takes were copied for this pass (ASTRAINPUTMV)
#define AstraInputMv (ASTRA_FRAME(AstraFrameInput).w > 0.5)
// ... the game's matrix from this frame's clip space (its depth values for z) to the frame before's, as rows
#define AstraPrevClip0 ASTRA_FRAME(AstraFramePrevClip0)
#define AstraPrevClip1 ASTRA_FRAME(AstraFramePrevClip1)
#define AstraPrevClip2 ASTRA_FRAME(AstraFramePrevClip2)
#define AstraPrevClip3 ASTRA_FRAME(AstraFramePrevClip3)
// ... known for this pass; the scale from the game's stored vectors to uv; they include its camera's motion
#define AstraMotionKnown (ASTRA_FRAME(AstraFrameMotion).z > 0.5)
#define AstraMvecScale ASTRA_FRAME(AstraFrameMotion).xy
#define AstraCameraMotion (ASTRA_FRAME(AstraFrameMotion).w > 0.5)
// ... how far she moved since the pass before (the game camera's space, metres), and whether that is known
#define AstraHerMoved ASTRA_FRAME(AstraFrameHerMoved).xyz
#define AstraHerMovedKnown (ASTRA_FRAME(AstraFrameHerMoved).w > 0.5)
// what touches her (the player's hand on her head): its point in the game camera's space, metres (xyz), and how far
// around it she is tested with no depth bias (w; 0: nothing touches her)
#define AstraTouch ASTRA_FRAME(AstraFrameTouch)
// the game's bloom is bound for this pass (ASTRABLOOM) and goes back dimmed under her; scene pixels per bloom texel;
// its image (texels)
#define AstraBloom (ASTRA_FRAME(AstraFrameBloom).x > 0.5)
#define AstraBloomDiv ASTRA_FRAME(AstraFrameBloom).y
// how far her engine darkens her by the picture itself (light.seen): this effect then does not
#define AstraEngineDark ASTRA_FRAME(AstraFrameSeen).x
#define AstraBloomSize ASTRA_FRAME(AstraFrameBloom).zw
// she is drawn this frame
#define AstraActive (ASTRA_FRAME(AstraFramePlanes).w > 0.5)
// drawn into the game's HDR scene colour, before its tonemapper (else onto the presented picture)
#define AstraHdr (ASTRA_FRAME(AstraFrameHost).z > 0.5)
// near, far, flags (1: [0,1] depth, 2: rows bottom-up, 4: reversed Z, 8: depth is linear metres along the view axis)
#define AstraPlanes ASTRA_FRAME(AstraFramePlanes).xyz
// the game's near and far clip (metres) for its reversed-Z depth buffer (Unreal: no far plane, a huge far stands in)
#define HostPlanes ASTRA_FRAME(AstraFrameHost).xy
// her rectangle of the whole picture in uv (x, y, width, height): the textures hold only that (1: no crop)
#define AstraRect ASTRA_FRAME(AstraFrameRect)
// rows of R_her^T R_game (game camera ray -> her picture's camera ray), the game's camera in her picture's camera
// space, x = tan(game vertical fov / 2), y = tan(her picture's vertical fov / 2), z = her picture's aspect
#define AstraWarpRow0 ASTRA_FRAME(AstraFrameWarp0).xyz
#define AstraWarpRow1 ASTRA_FRAME(AstraFrameWarp1).xyz
#define AstraWarpRow2 ASTRA_FRAME(AstraFrameWarp2).xyz
#define AstraWarpT ASTRA_FRAME(AstraFrameWarpT).xyz
#define AstraWarpIdentity (ASTRA_FRAME(AstraFrameHost).w > 0.5) // her picture is of this very camera: no re-projection
#define AstraWarpTan ASTRA_FRAME(AstraFrameWarpTan).xyz
// her view from the sun, in the game's camera space: centre, right (+u), up (+v), the way the light travels;
// half width, near, N; and how dark her shadow may be (0: no sun on her)
#define SunVActive (ASTRA_FRAME(AstraFrameSunParams).w > 0.5)
#define SunVCenter ASTRA_FRAME(AstraFrameSunCenter).xyz
#define SunVRight ASTRA_FRAME(AstraFrameSunRight).xyz
#define SunVUp ASTRA_FRAME(AstraFrameSunUp).xyz
#define SunVDir ASTRA_FRAME(AstraFrameSunDir).xyz
#define SunVParams ASTRA_FRAME(AstraFrameSunParams).xyz
#define AstraShadow ASTRA_FRAME(AstraFrameSunCenter).w
// her pass before the tonemapper: the depth buffer's uv scale, measured fresh this run by the add-on (the
// tonemapper's viewport / ReShade's own depth add-on's pick) - (0, 0) when not measured (the Present path, or no
// depth add-on bound one yet), in which case EffectiveDepthUvScale falls back to the user's own knob below
#define AstraDepthScaleAuto ASTRA_FRAME(AstraFrameDepthScale).xy
// the game's upscaler (DLSS/DLAA, FSR, XeSS), as the add-on saw the game call it (src/upscaler.h): the sub-pixel jitter
// this frame's depth was drawn with, in the game's render pixels as the game handed it over, and which upscaler (0:
// none known - she is tested as with no upscaler); ...Prev: what was handed over at the present before
#define AstraJitter ASTRA_FRAME(AstraFrameJitter).xy
#define AstraJitterApi ASTRA_FRAME(AstraFrameJitter).z
#define AstraJitterPrev ASTRA_FRAME(AstraFrameJitterPrev).xy
#define AstraJitterPrevApi ASTRA_FRAME(AstraFrameJitterPrev).z

uniform float2 DepthUvScale < ui_type = "drag"; ui_min = 0.1; ui_max = 1.0; ui_step = 0.001; ui_label = "Depth buffer part used";
	ui_tooltip = "Under upscaling (TSR, DLSS, FSR) a game may draw its depth into the top-left part of a larger buffer.\n"
				 "If her occlusion is offset or scaled, set this to render size / buffer size.\n"
				 "Before the game's tonemapper this is measured automatically; this knob is the fallback (and the Present path)."; > = float2(1.0, 1.0);
uniform float DepthBias < ui_type = "drag"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.005; ui_label = "Depth bias (m)";
	ui_tooltip = "How far behind the game's surface she may still show (her feet on the ground)."; > = 0.04;
uniform float SlopeBias < ui_type = "drag"; ui_min = 0.0; ui_max = 40.0; ui_step = 0.1; ui_label = "Depth bias per grazing slope"; > = 0.0;
uniform float MaxBias < ui_type = "drag"; ui_min = 0.1; ui_max = 10.0; ui_step = 0.1; ui_label = "Largest depth bias (m)"; > = 3.0;
// 0.45: at night she keeps ~74 % of her own brightness (0.3 kept 83 %: lit up against W3's night; 1.0 kept 42 %: too
// dark, no longer natural). In daylight the two are the same: the light around her never brightens her past her
// engine's picture (LightGainMax).
uniform float LightMatch < ui_type = "drag"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; ui_label = "Match the game's lighting";
	ui_tooltip = "Darken/tint her by the game's light around her. She is already lit (MToon) by her engine, so only partly."; > = 0.45;
// A darker night than LightMatch's own: its floor leaves her at least ~74 % of her brightness in any dark. In a night of
// Astroneer's, outside the torch's beam, her white was 154 of 255 where the player's own white suit was 65 (2026-12-23).
// Below the light where that floor begins she darkens further, down to this much of what she had (night_keep).
uniform float NightKeep < ui_type = "drag"; ui_min = 0.2; ui_max = 1.0; ui_step = 0.01; ui_label = "Dark night: how much of her brightness she keeps";
	ui_tooltip = "In a very dark scene she is darkened further, to this much of what \"Match the game's lighting\" leaves her. 1: no further."; > = 0.6;
uniform float LightReference < ui_type = "drag"; ui_min = 0.1; ui_max = 1.0; ui_step = 0.01; ui_label = "Neutral brightness"; > = 0.42;
uniform float LightGainMax < ui_type = "drag"; ui_min = 1.0; ui_max = 1.3; ui_step = 0.01; ui_label = "Match the game's lighting: largest brightening";
	ui_tooltip = "The most the light around her may brighten her. A bright surface around her (sunlit grass, sand, snow) reads as bright\n"
				 "light and washes her pale colours out. 1: never brighter than her engine draws her; 1.3: the look before this setting.\n"
				 "It never limits the darkening (shade, night)."; > = 1.0;
uniform bool ToneWhiteOn < ui_label = "Her light: held to her own colours";
	ui_tooltip = "In the game's upscaler's input: what she asks for past the game's white is seen only as the game's bloom around her.\n"
				 "Off: no such limit, as before."; > = true;
uniform bool ToneBendOn < ui_label = "Follow the game's curve at its top"; ui_tooltip = "For a game whose own tone curve rises steeper at its top than the film curve does: without it her light colours come\n"
				 "out brighter than her engine drew them there, up to plain white. Off: an exposure and a contrast only."; > = ASTRA_TONE_BEND;
uniform float LightTint < ui_type = "drag"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; ui_label = "Light colour"; > = 0.55;
// The game's picture around her is its surfaces' colour times its light: green grass reads as green light. Two guards
// on that estimate (light_tint); LightTintMax 0.5 with LightSceneCast 0 is the look before them:
uniform float LightTintMax < ui_type = "drag"; ui_min = 0.0; ui_max = 0.5; ui_step = 0.01; ui_label = "Light colour: largest shift";
	ui_tooltip = "How far the light colour may move any of her colour channels from neutral (before \"Match the game's lighting\" scales it).\n"
				 "0.5: no limit but the 0.55-1.5 clamp. Lower keeps a strongly coloured surface around her (grass, sand) from painting her."; > = 0.1;
uniform float LightSceneCast < ui_type = "drag"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; ui_label = "Light colour: ignore the scene's own cast";
	ui_tooltip = "The colour the whole picture shares (its mean: mostly its surfaces' own colour, or the game's grade) is not counted as light\n"
				 "where the picture around her shares it: a green floor around her is grass, not green light. A local colour that differs\n"
				 "from it (a red lamp in a green park) stays. Her engine lights her with the game's sun when the provider sends it. 0: off."; > = 1.0;
uniform float GradeMatch < ui_type = "drag"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; ui_label = "Match the game's colour grade";
	ui_tooltip = "Drawn at presentation only: before the game's tonemapper its own grade colours her."; > = 0.25;
uniform float FogMatch < ui_type = "drag"; ui_min = 0.0; ui_max = 2.0; ui_step = 0.01; ui_label = "Match the game's fog";
	ui_tooltip = "Her fog by the game's own: its colour and density measured from its picture every frame (1: as measured)."; > = 1.0;
uniform float ShadowStrength < ui_type = "drag"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; ui_label = "Her shadow";
	ui_tooltip = "How dark her shadow on the game's ground is in full sun (needs the game's sun from the provider)."; > = 0.5;
uniform float ShadowSoftness < ui_type = "drag"; ui_min = 0.0; ui_max = 0.1; ui_step = 0.005; ui_label = "Her shadow's softness (m)";
	ui_tooltip = "How wide her shadow's soft edge is, in metres across the light: a game's own shadows are not razor sharp."; > = 0.03;
uniform float Steady < ui_type = "drag"; ui_min = 0.0; ui_max = 0.95; ui_step = 0.01; ui_label = "Steady her over frames";
	ui_tooltip = "How much of what hides her (grass) and of her shadow is kept from the frames before: a game with temporal "
				 "antialiasing jitters its depth every frame. 0: each frame on its own."; > = 0.75;
uniform float ReprojectThickness < ui_type = "drag"; ui_min = 0.05; ui_max = 3.0; ui_step = 0.01; ui_label = "Her depth for re-projection (m)";
	ui_tooltip = "When her picture is a frame older than the camera, a point this far behind her front still counts as her."; > = 0.35;
uniform bool UseJitter < ui_label = "Test her where the game sampled its depth";
	ui_tooltip = "With the game's upscaler known (DLSS/DLAA, FSR, XeSS: the add-on reads its jitter), what hides her is tested at the very\n"
				 "point of each pixel the game drew its depth at this frame and averaged over frames as the game averages its picture:\n"
				 "grass at her feet no longer flickers. Off (or no upscaler known): tested at the pixel's centre."; > = true;
uniform float2 JitterSign < ui_type = "drag"; ui_min = -1.0; ui_max = 1.0; ui_step = 2.0; ui_label = "Upscaler jitter's direction (x, y)";
	ui_tooltip = "Where the game's sample lies from the pixel's centre: the jitter the game hands its upscaler times this. Check it with\n"
				 "the debug view \"Game depth, jitter undone\": with the right one its bands hold still where the ground recedes\n"
				 "(0, 0: as drawn)."; > = float2(-1.0, -1.0);
uniform int JitterFrame < ui_type = "combo"; ui_items = "This present's\0The present before's\0"; ui_label = "Upscaler jitter of";
	ui_tooltip = "Which jitter belongs to the depth presented: a game whose render thread evaluates its next frame before presenting\n"
				 "this one needs the one before."; > = 0;
uniform bool HerMotion < ui_label = "Her motion for the game's upscaler";
	ui_tooltip = "Before the game's upscaler (DLSS): where she covers the game's sample, its motion vectors are replaced by her own -\n"
				 "how her surface moved on the screen since the frame before - so the upscaler carries her history along with her,\n"
				 "not with the ground behind her. Off: the game's own are left there."; > = true;
uniform float2 MotionSign < ui_type = "drag"; ui_min = -1.0; ui_max = 1.0; ui_step = 2.0; ui_label = "Motion vectors' direction (x, y)";
	ui_tooltip = "From this frame's pixel to the frame before's, times this, as the game's upscaler takes them. Check it with the debug\n"
				 "view \"Motion vectors: the game's against its depth\": with the right one the still world shows no red while the camera turns."; > = float2(1.0, 1.0);
uniform int DebugView < ui_type = "combo";
	ui_items = "Composite\0Her depth (1 m bands)\0Game depth (1 m bands)\0Game depth, jitter undone by JitterSign (25 cm bands)\0How much of her shows (steadied)\0Game depth moved since the frame before (texels)\0The game's tone curve as measured (before its upscaler)\0Motion vectors as handed to the upscaler (hers where she is)\0Motion vectors: the game's against its depth (red: a pixel apart)\0Contact: the game in front of her by under 12 cm (2 cm bands from red)\0"; > = 0;

float src_linear(float d, float3 planes)
{
	const int flags = int(planes.z + 0.5);
	const float n = planes.x, f = planes.y;
	if (flags & 8)
		return d > 0.0 ? d : 1e9;
	if (flags & 4)
		return d > 0.0 ? n * f / (n + d * (f - n)) : 1e9;
	return d < 1.0 ? n * f / (f - d * (f - n)) : 1e9;
}

/// Where a point of her picture is in it: ndc (y up) -> uv of the WHOLE picture, by its row order.
float2 src_uv(float2 ndc, float3 planes)
{
	const bool bottom_up = (int(planes.z + 0.5) & 2) != 0;
	return bottom_up ? ndc * 0.5 + 0.5 : float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
}

/// The whole picture's uv -> the uploaded rectangle's; false outside it (she is transparent there).
bool rect_uv(float2 uv, out float2 r)
{
	r = (uv - AstraRect.xy) / AstraRect.zw;
	return all(r >= 0.0) && all(r <= 1.0);
}

/// Her picture ends where the screen did when it was drawn; the camera has moved a few pixels since, and past that edge
/// there is nothing of her: her legs ended in a straight line above the bottom of the screen while the camera settled (The
/// Witcher 3, 9 to 23 px of 1440). Past it by up to kPastEdge the edge's own row or column is her still. False: further off.
static const float kPastEdge = 0.04; // ndc: 29 px of 1440, 51 of 2560
bool on_her_picture(inout float2 ndc)
{
	if (any(abs(ndc) > 1.0 + kPastEdge))
		return false;
	ndc = clamp(ndc, -0.9995, 0.9995);
	return true;
}

/// Her depth (metres) at a point of the whole picture; 1e9 where she isn't.
float her_depth(float2 uv)
{
	float2 r;
	if (!rect_uv(uv, r))
		return 1e9;
	return src_linear(tex2Dlod(sAstraDepth, float4(r, 0, 0)).r, AstraPlanes);
}

/// Her depth wherever her colour's bilinear footprint holds her: the nearest of its four texels. Her picture is filtered
/// where it is scaled to the game's size (1920x1080 into 2560x1440), so its partly covered edge reaches pixels whose
/// NEAREST depth texel is outside her; a point-sampled depth cut those off - a stair of whole texels along her edge.
float her_depth_footprint(float2 uv)
{
	float2 r;
	if (!rect_uv(uv, r))
		return 1e9;
	const int2 size = tex2Dsize(sAstraDepth);
	const int2 i = int2(floor(r * float2(size) - 0.5));
	float z = 1e9;
	[unroll] for (int y = 0; y <= 1; ++y)
		[unroll] for (int x = 0; x <= 1; ++x)
			z = min(z, src_linear(tex2Dfetch(sAstraDepth, clamp(i + int2(x, y), int2(0, 0), size - 1)).r, AstraPlanes));
	return z;
}

/// Her colour (premultiplied) at a point of the whole picture; nothing outside her rectangle.
float4 her_colour(float2 uv)
{
	float2 r;
	if (!rect_uv(uv, r))
		return 0.0;
	return tex2Dlod(sAstraWorld, float4(r, 0, 0));
}

float3 warp_point(float3 p)
{
	return float3(dot(AstraWarpRow0, p), dot(AstraWarpRow1, p), dot(AstraWarpRow2, p)) + AstraWarpT;
}

/// Re-projection: march this game pixel's ray (in the game's presented camera) from near to far, moving each point
/// into the camera her picture was drawn with (rotation + how far the camera moved since). The first point behind
/// her surface there is where she is seen: refine it. She is thin and close, so she is found even when the camera
/// swung sideways. Returns her picture's uv (whole picture) and her depth in the game's camera, or false.
bool reproject(float2 uv, float zFar, out float2 suv, out float zs)
{
	suv = 0.0;
	zs = 1e9;
	const float3 planes = AstraPlanes;
	const float3 tanv = AstraWarpTan;
	const float3 ray = float3((uv.x * 2.0 - 1.0) * tanv.x * BUFFER_WIDTH * BUFFER_RCP_HEIGHT, (1.0 - uv.y * 2.0) * tanv.x, -1.0);
	const float2 scale = float2(tanv.y * tanv.z, tanv.y);
	const float zNear = 0.2;
	// her picture was drawn from this very camera: no marching, the pixel itself
	if (AstraWarpIdentity)
	{
		suv = src_uv(ray.xy / scale, planes);
		zs = her_depth_footprint(suv);
		return zs < 1e8 && zs < zFar + 0.05;
	}
	float zprev = zNear;
	float behind = 0.0; // how deep the ray was at its last step, once it is known to be behind her there; 0: it is not
	for (int i = 0; i < AstraLoops.x; ++i)
	{
		const float z = zNear * pow(zFar / zNear, i / (AstraLoops.x - 1.0));
		const float3 pm = warp_point(ray * z);
		if (pm.z > -1e-3)
			continue;
		float2 n = pm.xy / -pm.z / scale;
		if (!on_her_picture(n))
			continue;
		const float zmv = her_depth(src_uv(n, planes));
		if (zmv > -pm.z + 0.03)
		{
			zprev = z;
			behind = 0.0;
			continue; // still in front of whatever she is there
		}
		// behind her already, and her surface here is no deeper than the ray was a step ago: it met nothing between
		if (behind > 0.0 && zmv < behind + 0.03)
		{
			zprev = z;
			behind = -pm.z;
			continue;
		}
		// the step went from in front of her to behind: find where (halving), then is it her surface or a gap behind?
		float lo = zprev, hi = z;
		for (int b = 0; b < AstraLoops.y; ++b)
		{
			const float mid = 0.5 * (lo + hi);
			const float3 mb = warp_point(ray * mid);
			float2 nb = mb.xy / -mb.z / scale;
			const bool on = on_her_picture(nb);
			const float zb = mb.z < -1e-3 && on ? her_depth(src_uv(nb, planes)) : 1e9;
			if (zb > -mb.z + 0.03)
				lo = mid;
			else
				hi = mid;
		}
		{
			const float3 mh = warp_point(ray * hi);
			float2 nh = mh.xy / -mh.z / scale;
			const bool on = on_her_picture(nh);
			const float zh2 = mh.z < -1e-3 && on ? her_depth(src_uv(nh, planes)) : 1e9;
			if (zh2 > 1e8 || -mh.z - zh2 > ReprojectThickness)
			{
				zprev = z;
				behind = -pm.z;
				continue; // the ray passes behind her (taking it would smear her along the motion)
			}
			// ...or it came in from beside her, already behind her edge: that is no surface it met, and the edge's own
			// half-covered texel was drawn 3 to 4 pixels on along a sideways step (Cyberpunk 2077 at 110 fps)
			const float3 ml = warp_point(ray * lo);
			float2 nl = ml.xy / -ml.z / scale;
			const bool beside = ml.z > -1e-3 || !on_her_picture(nl) || her_depth(src_uv(nl, planes)) > 1e8;
			if (beside && -mh.z - zh2 > 0.02)
			{
				zprev = z;
				behind = -pm.z;
				continue;
			}
		}
		// crossed her surface: settle on it (fixed-point on the surface point's depth in the game's camera)
		float zg = hi;
		float2 ndc;
		{
			const float3 mh = warp_point(ray * hi);
			ndc = mh.xy / -mh.z / scale;
			on_her_picture(ndc);
		}
		for (int k = 0; k < AstraLoops.z; ++k)
		{
			const float3 mk = warp_point(ray * zg);
			if (mk.z > -1e-3)
				break;
			float2 nk = mk.xy / -mk.z / scale;
			if (!on_her_picture(nk))
				break;
			const float zk = her_depth(src_uv(nk, planes));
			if (zk > 1e8)
				break;
			ndc = nk;
			const float3 q = float3(nk * scale, -1.0) * zk - AstraWarpT;
			zg = -(q.x * AstraWarpRow0.z + q.y * AstraWarpRow1.z + q.z * AstraWarpRow2.z);
		}
		suv = src_uv(ndc, planes);
		zs = zg;
		return true;
	}
	return false;
}

/// Her depth at this game pixel as her picture has it, her camera taken for the game's (it moved little since she was
/// drawn): a bound for reproject's search where she may be; 1e9 where she isn't there.
float her_depth_here(float2 uv)
{
	const float3 tanv = AstraWarpTan;
	const float2 ndc = float2((uv.x * 2.0 - 1.0) * tanv.x * BUFFER_WIDTH * BUFFER_RCP_HEIGHT, (1.0 - uv.y * 2.0) * tanv.x);
	return her_depth_footprint(src_uv(ndc / float2(tanv.y * tanv.z, tanv.y), AstraPlanes));
}

/// The game's depth -> metres along its view axis (reversed Z; with no far plane, near / depth).
float host_linear(float d)
{
	const float n = max(HostPlanes.x, 1e-3), f = max(HostPlanes.y, n + 1.0); // (zeros: no add-on - never a NaN in the fog's history)
	return d > 0.0 ? n * f / (n + d * (f - n)) : 1e9;
}

/// The depth buffer's uv scale to use: measured fresh this run by the add-on (the tonemapper's viewport / ReShade's
/// own depth add-on's pick) before the tonemapper, when it could - else the user's own knob (DepthUvScale), as at
/// Present, where nothing measures it.
float2 EffectiveDepthUvScale()
{
	const float2 auto_scale = AstraDepthScaleAuto;
	return (AstraHdr && auto_scale.x > 0.0 && auto_scale.y > 0.0) ? min(auto_scale, 1.0) : DepthUvScale;
}

// The game's depth as this pass tests her against it. Before the game's upscaler: the depth the game hands the upscaler,
// copied by the add-on through the game's own command list in step with this pass (AstraInputDepth). ReShade's depth
// add-on picks its buffer at Present, so there it is the frame before's - The Witcher 3 alternates two, and that one
// was drawn with the other jitter. Elsewhere, and when nothing was tagged: the depth add-on's pick.
texture AstraInputDepthTex : ASTRAINPUTDEPTH;
sampler sAstraInputDepth { Texture = AstraInputDepthTex; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };
#define AstraInputDepth (ASTRA_FRAME(AstraFrameInput).y > 0.5)

int2 depth_size()
{
	return AstraInputDepth ? tex2Dsize(sAstraInputDepth) : tex2Dsize(ReShade::DepthBuffer);
}

/// A texel of the game's depth as stored (reversed Z).
float depth_texel(int2 t)
{
	if (AstraInputDepth)
		return tex2Dfetch(sAstraInputDepth, t).x;
	return tex2Dfetch(ReShade::DepthBuffer, t).x;
}

float game_depth(float2 uv)
{
	if (AstraInputDepth)
		return host_linear(tex2Dlod(sAstraInputDepth, float4(uv * EffectiveDepthUvScale(), 0, 0)).x);
	return host_linear(tex2Dlod(ReShade::DepthBuffer, float4(uv * EffectiveDepthUvScale(), 0, 0)).x);
}

/// How much of her is in front of the game's surfaces here: the depth test of the four depth texels around the sample
/// point, weighted as a bilinear filter would weigh them. Unreal's TSR draws its depth with a new sub-pixel jitter every
/// frame (up to half a texel), and thin things in it (grass at her feet, a fence) cover a texel one frame and not the
/// next: one compare against one sample hid and showed whole pixels of her feet frame by frame (in Scarlet Skips a
/// quarter of her shoes, the ground's lighting showing through in 16-pixel blocks). Weighted, a texel that flips moves
/// her by its weight, and her edge against a nearer surface is soft, as TSR leaves the game's own - while a pole, a wire
/// or a blade of grass one texel wide in front of her still hides her where it is (an equal share of nine texels let
/// 8/9 of her through it). The taps stay inside the part of the depth buffer the game drew (EffectiveDepthUvScale).
float her_visibility(float2 uv, float za, float allow)
{
	const float2 duv = EffectiveDepthUvScale();
	const int2 size = depth_size();
	const int2 last = max(int2(duv * float2(size) + 0.5) - 1, int2(0, 0));
	const float2 p = uv * duv * float2(size) - 0.5; // texel centres at whole numbers
	const int2 c = int2(floor(p));
	const float2 f = p - float2(c);
	float4 seen;
	[unroll] for (int i = 0; i < 4; ++i)
	{
		const int2 t = clamp(c + int2(i & 1, i >> 1), int2(0, 0), last);
		seen[i] = za < host_linear(depth_texel(t)) + allow ? 1.0 : 0.0;
	}
	return lerp(lerp(seen.x, seen.y, f.x), lerp(seen.z, seen.w, f.x), f.y);
}

// ---- where the game sampled its depth this frame: its upscaler's jitter ------------------------------------------
// A game with an upscaler (DLSS/DLAA, FSR, XeSS) draws each frame with its camera moved by a fraction of a pixel and its
// upscaler averages the frames: a texel of its depth is the scene at the texel's centre moved by that frame's jitter.
// The add-on reads the jitter the game hands its upscaler (src/upscaler.h): JitterSign turns it into where the sample
// was, JitterFrame picks the present it belongs to - both checked live with DebugView 3.

/// An upscaler's jitter is known this frame and is to be used.
bool jitter_known()
{
	return UseJitter && (JitterFrame == 0 ? AstraJitterApi : AstraJitterPrevApi) > 0.5;
}

/// From a depth texel's centre to where the game sampled it this frame (its render pixels).
float2 game_jitter()
{
	return (JitterFrame == 0 ? AstraJitter : AstraJitterPrev) * JitterSign;
}

/// The game's depth texel under this pixel (t, inside the part the game drew: last), and where in this effect's uv the
/// game sampled its scene for it this frame - the texel's centre moved by the jitter.
float2 game_sample(float2 uv, out int2 t, out int2 last)
{
	const float2 duv = EffectiveDepthUvScale();
	const int2 size = depth_size();
	last = max(int2(duv * float2(size) + 0.5) - 1, int2(0, 0));
	t = clamp(int2(floor(uv * duv * float2(size))), int2(0, 0), last);
	return (float2(t) + 0.5 + game_jitter()) / (float2(size) * duv);
}

/// A texel of the game's depth as stored (reversed Z), kept inside the part the game drew.
float game_raw(int2 t, int2 last)
{
	return depth_texel(clamp(t, int2(0, 0), last));
}

/// For the jitter checks (DebugView 3, 5): the game's depth as stored at this pixel's texel centre - its sample moved
/// back by `j` along the depth's slope there (g: the slope, per texel in x and y). Reversed Z is an affine function of
/// the screen over a plane, so on the ground and on walls this is exact when `j` is the sample's offset; across an edge
/// it means nothing.
float game_raw_unjittered(float2 uv, float2 j, out float2 g)
{
	int2 t, last;
	game_sample(uv, t, last);
	const float d = game_raw(t, last);
	g = 0.5 * float2(game_raw(t + int2(1, 0), last) - game_raw(t - int2(1, 0), last), game_raw(t + int2(0, 1), last) - game_raw(t - int2(0, 1), last));
	return d - dot(j, g);
}

/// How much of her is in front of the game's surfaces here, the game's upscaler known: her_visibility's four depth texels
/// and bilinear weights, each texel tested where the game sampled it this frame - her depth carried there along its
/// slope `gz` (metres per pixel) - so her sole against the ground under it gives the same answer frame after frame,
/// and a blade of grass hides her by how much of the frames' samples it covers once PS_MaskSteady averages them.
float her_visibility_sampled(float2 uv, float za, float2 gz, float allow)
{
	const float2 duv = EffectiveDepthUvScale();
	const int2 size = depth_size();
	const int2 last = max(int2(duv * float2(size) + 0.5) - 1, int2(0, 0));
	const float2 p = uv * duv * float2(size) - 0.5; // texel centres at whole numbers
	const int2 c = int2(floor(p));
	const float2 f = p - float2(c);
	const float2 pixels_per_texel = float2(BUFFER_WIDTH, BUFFER_HEIGHT) / (duv * float2(size));
	const float2 j = game_jitter();
	float4 seen;
	[unroll] for (int i = 0; i < 4; ++i)
	{
		const int2 o = int2(i & 1, i >> 1);
		// from this pixel's centre to where the game sampled texel c + o, in this effect's pixels
		const float2 d = (float2(o) - f + j) * pixels_per_texel;
		seen[i] = za + dot(d, gz) < host_linear(game_raw(c + o, last)) + allow ? 1.0 : 0.0;
	}
	return lerp(lerp(seen.x, seen.y, f.x), lerp(seen.z, seen.w, f.x), f.y);
}

float game_depth_unjittered(float2 uv, float2 j)
{
	float2 g;
	return host_linear(game_raw_unjittered(uv, j, g));
}

/// The jitter as given, of the present JitterFrame names.
float2 jitter_given()
{
	return JitterFrame == 0 ? AstraJitter : AstraJitterPrev;
}

// DebugView 5: this frame's depth (the jitter undone by JitterSign) against the frame before's, kept here
texture AstraDepthPrevTex { Width = BUFFER_WIDTH; Height = BUFFER_HEIGHT; Format = R32F; };
sampler sAstraDepthPrev { Texture = AstraDepthPrevTex; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };

float PS_DepthKeep(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	float2 g;
	return DebugView == 5 ? game_raw_unjittered(uv, jitter_given() * JitterSign, g) : 0.0;
}

float luma(float3 c)
{
	return dot(c, float3(0.2126, 0.7152, 0.0722));
}

// ---- her picture into the game's HDR scene colour: the add-on's src/tone.h is the reference ----------------------
// Unreal's DEFAULT tonemapping (the film curve, its desaturations, blue correction, the gamut expansion of bright
// saturated colours) stands in for the game's - inverted to put her into its scene, run forward to measure the light
// and fog around her as the game will show them. The add-on sets the matrices below and binds the curve's table
// (ASTRATONE: N x 2, R32F - row 0 the inverse, row 1 the curve) from tone.h each time the effects run before the
// tonemapper, so nothing here can drift from it. Unreal's scene colour is pre-exposed: its tonemapper applies ~1 more.
texture AstraToneTex : ASTRATONE;
sampler sAstraTone { Texture = AstraToneTex; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };
uniform float3 ToneToAp1_0 < hidden = true; > = float3(1.0, 0.0, 0.0);
uniform float3 ToneToAp1_1 < hidden = true; > = float3(0.0, 1.0, 0.0);
uniform float3 ToneToAp1_2 < hidden = true; > = float3(0.0, 0.0, 1.0);
uniform float3 ToneFromAp1_0 < hidden = true; > = float3(1.0, 0.0, 0.0);
uniform float3 ToneFromAp1_1 < hidden = true; > = float3(0.0, 1.0, 0.0);
uniform float3 ToneFromAp1_2 < hidden = true; > = float3(0.0, 0.0, 1.0);
uniform float3 ToneExpand0 < hidden = true; > = float3(1.0, 0.0, 0.0);
uniform float3 ToneExpand1 < hidden = true; > = float3(0.0, 1.0, 0.0);
uniform float3 ToneExpand2 < hidden = true; > = float3(0.0, 0.0, 1.0);
uniform float3 ToneFwdIn0 < hidden = true; > = float3(1.0, 0.0, 0.0);
uniform float3 ToneFwdIn1 < hidden = true; > = float3(0.0, 1.0, 0.0);
uniform float3 ToneFwdIn2 < hidden = true; > = float3(0.0, 0.0, 1.0);
uniform float3 ToneInvOut0 < hidden = true; > = float3(1.0, 0.0, 0.0);
uniform float3 ToneInvOut1 < hidden = true; > = float3(0.0, 1.0, 0.0);
uniform float3 ToneInvOut2 < hidden = true; > = float3(0.0, 0.0, 1.0);
uniform float3 ToneFwdOut0 < hidden = true; > = float3(1.0, 0.0, 0.0);
uniform float3 ToneFwdOut1 < hidden = true; > = float3(0.0, 1.0, 0.0);
uniform float3 ToneFwdOut2 < hidden = true; > = float3(0.0, 0.0, 1.0);
uniform float3 ToneInvIn0 < hidden = true; > = float3(1.0, 0.0, 0.0);
uniform float3 ToneInvIn1 < hidden = true; > = float3(0.0, 1.0, 0.0);
uniform float3 ToneInvIn2 < hidden = true; > = float3(0.0, 0.0, 1.0);
uniform float3 ToneLuma < hidden = true; > = float3(0.2722287, 0.6740818, 0.0536895);
// the table's y max, its log10 range, and ExpandGamut
uniform float4 ToneLut < hidden = true; > = float4(1.035, -8.0, 3.0, 1.0);
// how the picture the game presents is stored (tone::Shown): 0 sRGB, 1 scRGB, 2 HDR10 (PQ)
uniform int ToneShownAs < hidden = true; > = 0;
static const float ToneHdrWhite = 203.0; // her white on an HDR screen, nits (tone::kHdrWhite)
static const int ToneUnexpand = 6; // tone::kUnexpand (tests/core_tests.cpp checks they match)

float3 tone_mul(float3 r0, float3 r1, float3 r2, float3 v)
{
	return float3(dot(r0, v), dot(r1, v), dot(r2, v));
}

/// A row of the table at texel position pos, linearly between texels (tone::lut_at).
float tone_lut(float pos, int row)
{
	const float n = float(tex2Dsize(sAstraTone).x);
	pos = clamp(pos, 0.0, n - 1.0);
	const float i = min(floor(pos), n - 2.0);
	return lerp(tex2Dfetch(sAstraTone, int2(i, row)).r, tex2Dfetch(sAstraTone, int2(i + 1.0, row)).r, pos - i);
}

/// The film curve on one working-colour channel (tone::curve_from_lut).
float tone_curve(float x)
{
	const float pos = (log2(max(x, 1e-30)) * 0.30103 - ToneLut.y) / (ToneLut.z - ToneLut.y) * (float(tex2Dsize(sAstraTone).x) - 1.0);
	return x > 0.0 ? tone_lut(pos, 1) : 0.0;
}

/// ...and its inverse (tone::curve_inverse_from_lut).
float tone_curve_inverse(float y)
{
	const float pos = sqrt(saturate(y / ToneLut.x)) * (float(tex2Dsize(sAstraTone).x) - 1.0);
	return y > 0.0 ? exp2(tone_lut(pos, 0) * 3.32192809) : 0.0;
}

/// How far the gamut expansion moves an AP1 colour (tone::expand_amount).
float tone_expand_amount(float3 c)
{
	const float luma = dot(c, ToneLuma);
	const float3 d = c / max(luma, 1e-6) - 1.0;
	return luma > 1e-6 ? (1.0 - exp2(-4.0 * dot(d, d))) * (1.0 - exp2(-4.0 * ToneLut.w * luma * luma)) : 0.0;
}

float3 srgb_decode(float3 c)
{
	c = saturate(c);
	return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

float3 srgb_encode(float3 c)
{
	c = saturate(c);
	return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1.0 / 2.4) - 0.055;
}

/// The picture the game presents, as stored -> linear, sRGB primaries, 1 her white: past it in HDR only (tone::shown_linear).
float3 shown_linear(float3 c)
{
	if (ToneShownAs == 1)
		return clamp(c, 0.0, 125.0) * 80.0 / ToneHdrWhite; // (10000 nits: no infinity into the curve)
	if (ToneShownAs == 2)
	{
		const float3 p = pow(saturate(c), 1.0 / 78.84375);
		const float3 n = 10000.0 / ToneHdrWhite * pow(max(p - 0.8359375, 0.0) / (18.8515625 - 18.6875 * p), 1.0 / 0.1593017578125);
		return max(float3(dot(n, float3(1.660491, -0.587641, -0.072850)), dot(n, float3(-0.124550, 1.132900, -0.008349)),
			dot(n, float3(-0.018151, -0.100579, 1.118730))), 0.0);
	}
	return srgb_decode(c);
}

/// ...and back, as the picture is stored (tone::shown_store).
float3 shown_store(float3 c)
{
	if (ToneShownAs == 1)
		return c * ToneHdrWhite / 80.0;
	if (ToneShownAs == 2)
	{
		const float3 n = float3(dot(c, float3(0.627404, 0.329283, 0.043313)), dot(c, float3(0.069097, 0.919540, 0.011362)),
			dot(c, float3(0.016391, 0.088013, 0.895595)));
		const float3 y = pow(saturate(n * ToneHdrWhite / 10000.0), 0.1593017578125);
		return pow((0.8359375 + 18.8515625 * y) / (1.0 + 18.6875 * y), 78.84375);
	}
	return srgb_encode(c);
}

/// What the fitted line gives for a shown value, and back: the film curve's input; the value itself where the game presents
/// HDR, whose curve does not bend over at her white (tone::Fit::hdr).
float tone_input_for(float shown)
{
	return ToneShownAs > 0 ? shown : tone_curve_inverse(shown);
}

float tone_shown_for(float input)
{
	return ToneShownAs > 0 ? input : tone_curve(input);
}

// ---- the game's tone curve MEASURED (her pass into the upscaler's input) -----------------------------------------------
// Before a game's upscaler its scene colour is HDR and everything that makes it the shown picture - exposure, tone curve,
// grade - comes after, in the game's own shaders: no model of any engine's curve stands in for it here. It is measured:
// each pass into the input samples the scene colour on a grid of cells (AstraToneHdr: smooth cells only, she included),
// the add-on copies the picture the game presents of that very frame (ASTRASHOWN), and the next pass pairs the two - the
// shown luma's mean in each of TONE_BINS half-stop bins of the scene's luma - and folds them into the curve kept over
// frames (AstraToneCurve). What is used is not the bins but the film curve fitted to all of them at once (tone_fit): an
// exposure and a contrast, eased. She follows no single bin and no single channel. A curve per channel, bin by bin,
// took its colour from whatever coloured things were in view: in Cyberpunk 2077 her white went green, blue and orange
// as the camera turned, several times a second. So the game's grade is not undone on her: it tints her as
// it tints everything (GradeMatch, which stands in for it at Presentation, is off), and the game's antialiasing, bloom
// and UI come after her.
#define TONE_W 48
#define TONE_H 27
#define TONE_BINS 32
// The tone passes' loop counts, read from a uniform for the reason AstraLoops is (above): a [loop] the compiler is
// told to keep gets ReShade's [fastopt], which Wine's d3dcompiler refuses (tools/winecheck.sh).
uniform int3 AstraToneLoops < hidden = true; > = int3(TONE_W, TONE_H, TONE_BINS); // the cells of a row, rows, bins
static const float ToneLo = -12.0, ToneStep = 0.5; // the bins: log2 of the scene value, from 2^-12, half a stop each
static const float ToneLearn = 0.08;               // how far one frame's pairs move the kept curve
static const float ToneHold = 4.0;                 // how firmly the fitted contrast is held toward 1 (tone_fit)
static const float ToneMaxAge = 900.0;             // frames a bin no pair came into still counts (the exposure moves on)
#define AstraTonePair (ASTRA_FRAME(AstraFrameInput).z > 0.5)
#define AstraToneHdrTex ASTRA_SIZED(AstraToneHdr_)
#define AstraToneShownTex ASTRA_SIZED(AstraToneShown_)
#define AstraToneSumTex ASTRA_SIZED(AstraToneSum_)
#define AstraToneCurveTex ASTRA_SIZED(AstraToneCurve_)
#define AstraToneCurvePrevTex ASTRA_SIZED(AstraToneCurvePrev_)
texture AstraShownTex : ASTRASHOWN;
sampler sAstraShown { Texture = AstraShownTex; AddressU = CLAMP; AddressV = CLAMP; };
texture AstraToneHdrTex { Width = TONE_W; Height = TONE_H; Format = RGBA32F; };
sampler sAstraToneHdr { Texture = AstraToneHdrTex; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };
texture AstraToneShownTex { Width = TONE_W; Height = TONE_H; Format = RGBA32F; };
sampler sAstraToneShown { Texture = AstraToneShownTex; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };
// per bin (x) and row of cells (y): the sum of the shown lumas, how many; the last column: how far past her own colours
// her cells were shown (tone_past), how many
texture AstraToneSumTex { Width = TONE_BINS + 1; Height = TONE_H; Format = RG32F; };
sampler sAstraToneSum { Texture = AstraToneSumTex; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };
// per bin: the shown luma (linear; 0: none yet), w: frames since a pair last came into it. The texel after the bins is the
// fit (tone_fit): log2 of the film curve's input at ToneMid, the contrast, 1 once known plus the bend, how far it has
// taken over from the model (tone_share). The last one: r the most she asks of the game (tone_white; 0: not known),
// g how much of her light is taken back, log2 (tone_held; 0: none)
texture AstraToneCurveTex { Width = TONE_BINS + 2; Height = 1; Format = RGBA32F; };
sampler sAstraToneCurve { Texture = AstraToneCurveTex; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };
texture AstraToneCurvePrevTex { Width = TONE_BINS + 2; Height = 1; Format = RGBA32F; };
sampler sAstraToneCurvePrev { Texture = AstraToneCurvePrevTex; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };
/// Her pass is into the upscaler's input and the game's curve is measured: the fit stands in for the model below.
bool tone_measured()
{
	return AstraInput && tex2Dfetch(sAstraToneCurve, int2(TONE_BINS, 0)).b > 0.5;
}

float tone_top()
{
	return ToneLo + TONE_BINS * ToneStep;
}

static const float ToneMid = -3.0; // where the fit's exposure is told (log2 of the scene value): the middle of what a scene holds

// The bend at the top of the fit (ToneBendOn): from a dark mid grey on, the film curve's input grows by the square of how
// far past it is. 0: the fit is a straight line. The fit's texel holds it over the 1 that says it is known.
static const float ToneBendFrom = -3.058894; // log2 of 0.12
static const float ToneBendMax = 1.5;
float tone_bent(float l, float bend)
{
	const float past = max(l - ToneBendFrom, 0.0);
	return l + bend * past * past;
}

float tone_unbent(float u, float bend)
{
	const float past = u - ToneBendFrom;
	return bend <= 0.0 || past <= 0.0 ? u : ToneBendFrom + 2.0 * past / (1.0 + sqrt(1.0 + 4.0 * bend * past));
}

float tone_bend()
{
	return ToneBendOn ? clamp(tex2Dfetch(sAstraToneCurve, int2(TONE_BINS, 0)).b - 1.0, 0.0, ToneBendMax) : 0.0;
}

/// The scene value -> the shown one (linear), as measured.
float3 tone_measured_forward(float3 c)
{
	const float2 fit = tex2Dfetch(sAstraToneCurve, int2(TONE_BINS, 0)).rg;
	const float3 l = fit.x + fit.y * (log2(max(c, 1e-12)) - ToneMid);
	const float bend = tone_bend();
	const float3 u = exp2(float3(tone_bent(l.x, bend), tone_bent(l.y, bend), tone_bent(l.z, bend)));
	return saturate(float3(tone_shown_for(u.x), tone_shown_for(u.y), tone_shown_for(u.z)));
}

/// How much of what is used is measured, the rest the model of an ACES curve: she goes from one to the other over
/// kShare frames once the fit is known, not in one. In HDR at once: the model is of an SDR screen's curve, and until the
/// fit is known a plain scale stands in for it (ToneHdrGuess: the model's at a mid grey).
static const float kShare = 40.0;
#define ToneHdrGuess (tone_curve_inverse(0.18) / 0.18)
float tone_share()
{
	return tone_measured() ? saturate(tex2Dfetch(sAstraToneCurve, int2(TONE_BINS, 0)).a) : 0.0;
}

/// The shown value (linear) -> the scene value, as measured. The curve is flat at its top: past ToneWhite no brighter.
static const float ToneWhite = 0.985;
// a bin shown brighter than this (linear) is white: she asks for no more than it held (tone_white), for so many frames
static const float ToneIsWhite = 0.93, ToneWhiteAge = 120.0;
// under the lowest white bin one not seen for so many frames is not known: the limit goes down into it, to be told
static const float ToneLowerAge = 600.0;
static const float ToneHerLight = 0.35; // her colours lighter than this (linear luma) tell how bright she came out (tone_held)
float3 tone_measured_inverse(float3 d)
{
	const float2 fit = tex2Dfetch(sAstraToneCurve, int2(TONE_BINS, 0)).rg;
	const float3 e = min(d, ToneWhite);
	const float3 u = float3(tone_input_for(e.x), tone_input_for(e.y), tone_input_for(e.z));
	const float3 v = log2(max(u, 1e-9));
	const float bend = tone_bend();
	const float3 l = float3(tone_unbent(v.x, bend), tone_unbent(v.y, bend), tone_unbent(v.z, bend));
	const float white = tex2Dfetch(sAstraToneCurve, int2(TONE_BINS + 1, 0)).r;
	return min(exp2(ToneMid + (l - fit.x) / max(fit.y, 0.1)), ToneWhiteOn && white > 0.0 ? white : 1e30) * step(1e-6, d);
}

/// A shown colour (sRGB, as her picture holds it) -> the game's scene colour (linear, pre-exposed): the curve's model
/// inverted, no exposure trim.
float3 display_to_scene_raw(float3 d)
{
	const float share = tone_share();
	const float3 measured = share > 0.0 ? tone_measured_inverse(srgb_decode(d)) : 0.0;
	if (share >= 1.0)
		return measured;
	if (ToneShownAs > 0)
		return srgb_decode(d) * ToneHdrGuess;
	float3 c = clamp(tone_mul(ToneInvIn0, ToneInvIn1, ToneInvIn2, srgb_decode(d)), 0.0, ToneLut.x);
	c = float3(tone_curve_inverse(c.x), tone_curve_inverse(c.y), tone_curve_inverse(c.z));
	c = tone_mul(ToneInvOut0, ToneInvOut1, ToneInvOut2, c);
	const float3 target = c;
	[unroll] for (int k = 0; k < ToneUnexpand; ++k)
		c = target - tone_expand_amount(c) * (tone_mul(ToneExpand0, ToneExpand1, ToneExpand2, c) - c);
	return lerp(max(tone_mul(ToneFromAp1_0, ToneFromAp1_1, ToneFromAp1_2, c), 0.0), measured, share);
}

/// ...times her exposure trim (tone::display_to_scene) and what is taken back of her light (tone_held).
float3 display_to_scene(float3 d)
{
	const float held = AstraInput && ToneWhiteOn ? tex2Dfetch(sAstraToneCurve, int2(TONE_BINS + 1, 0)).g : 0.0;
	return display_to_scene_raw(d) * ToneExposure * exp2(held);
}

/// A colour to be shown (sRGB) -> as the picture this runs on holds it: the scene colour, or the presented picture.
float3 to_host(float3 d)
{
	return AstraHdr ? display_to_scene(d) : ToneShownAs > 0 ? shown_store(srgb_decode(d)) : d;
}

/// The game's colour where this runs -> about what the game will show there (sRGB): the light, fog and grade around her
/// are measured in her picture's own space wherever the effect runs (tone::scene_to_display). Her exposure trim is
/// hers: it never enters what the world measures.
float3 host_display(float3 c)
{
	if (!AstraHdr)
		return ToneShownAs > 0 ? srgb_encode(shown_linear(c)) : c;
	const float share = tone_share();
	const float3 measured = share > 0.0 ? tone_measured_forward(c) : 0.0;
	if (share >= 1.0)
		return srgb_encode(measured);
	if (ToneShownAs > 0)
		return srgb_encode(c / ToneHdrGuess);
	c = tone_mul(ToneToAp1_0, ToneToAp1_1, ToneToAp1_2, c);
	c += (tone_mul(ToneExpand0, ToneExpand1, ToneExpand2, c) - c) * tone_expand_amount(c);
	c = max(tone_mul(ToneFwdIn0, ToneFwdIn1, ToneFwdIn2, c), 0.0);
	c = float3(tone_curve(c.x), tone_curve(c.y), tone_curve(c.z));
	return srgb_encode(lerp(tone_mul(ToneFwdOut0, ToneFwdOut1, ToneFwdOut2, c), measured, share));
}

float3 bands(float z)
{
	return lerp(float3(0.1, 0.1, 0.1), float3(0.4, 0.85, 1.0), step(0.5, frac(z))) * saturate(1.5 - z / 100.0);
}

/// The game's fog between the camera and a point z metres away: how much of the point still shows (and its colour).
float fog_transmittance(float z, out float3 colour)
{
	const float4 f = tex2Dfetch(sFogParams, int2(0, 0));
	colour = f.yzw;
	return exp(-max(f.x, 0.0) * FogMatch * z);
}

/// The light's colour around her (luma 1, as her multiplier): the picture's colour there (L, of luma lum), less the cast
/// the whole picture (its mean M) shares where the two agree (LightSceneCast), then limited in how far it may move any
/// of her channels from neutral (LightTintMax). At LightSceneCast 0 and LightTintMax 0.5 it is the tint before both.
float3 light_tint(float3 L, float lum, float3 M)
{
	float3 t = L / max(lum, 1e-3);
	if (LightSceneCast > 0.0)
	{
		const float3 m = max(M / max(luma(M), 1e-3), 0.05);
		// the share of the cast here that is the picture's own: along the mean's cast, never past it, never against
		// it (a grey path in a green park stays grey, not magenta)
		const float3 dt = t - 1.0, dm = m - 1.0;
		const float agree = saturate(dot(dt, dm) / max(dot(dm, dm), 1e-4));
		const float3 n = t / m;
		t = lerp(t, n / max(luma(n), 1e-3), agree * LightSceneCast);
	}
	t = clamp(lerp(1.0, t, LightTint), 0.55, 1.5);
	if (LightTintMax < 0.5) // (the clamp keeps every channel within 0.5 of neutral)
	{
		const float3 d = t - 1.0;
		const float shift = max(max(abs(d.x), abs(d.y)), abs(d.z));
		t = 1.0 + d * min(1.0, LightTintMax / max(shift, 1e-4));
	}
	return t;
}

/// The game's light on her at this point of her (z: her depth there, metres): its picture around and below the point,
/// from the surfaces at about her depth - the ground she stands on, a wall beside her - never what is far behind her.
/// The picture right behind her was taken for her light before: a car passing 10 m behind her darkened her in its own
/// shape (Cyberpunk, 2026-12-06). 5 x 7 taps over 1.2 m across and from 0.4 m above to 1.9 m below the point at her
/// depth (her feet's ground is below every point of her), each weighed by how near its surface is to her (half per
/// metre); where none is (she stands against the sky), the coarse light of the whole picture there.
/// The light is read from the picture WEIGHED by each pixel's nearness to her depth (AstraLightW: rgb * w and w, so its
/// mips average the weighed light, not the colour and the depth apart) at the mip whose texel is about a tap apart -
/// smooth wherever her pixel lies. Taps read at one pixel's worth, ~90 px apart, flipped as a row crossed a thin edge
/// (a platform's dark edge, a branch against the sky) and drew evenly spaced bands across her; a mip of the colour and
/// of the depth apart drew squares, a mean depth over ground and sky being neither. Where no surface is near her
/// depth (against the sky) the light is the picture's coarse one over a few hundred pixels.
float3 light_near(float2 uv, float z)
{
	const float per_m = 1.0 / max(z * 2.0 * AstraWarpTan.x, 1e-3); // uv of the picture's height per metre at her depth
	const float sx = min(0.3 * per_m, 0.05) * BUFFER_HEIGHT * BUFFER_RCP_WIDTH, sy = min(0.383 * per_m, 0.08);
	const float spacing = max(sx * BUFFER_WIDTH, sy * BUFFER_HEIGHT) / 4.0; // in the light picture's texels
	const float lod = clamp(log2(max(spacing, 1.0)), 0.0, 5.0);
	float4 s = 0.0;
	[unroll] for (int y = -1; y <= 5; ++y)
		[unroll] for (int x = -2; x <= 2; ++x)
			s += tex2Dlod(sAstraLightW, float4(uv + float2(x * sx, y * sy), 0, lod));
	const float k = 0.05; // the coarse light's weight: a single tap 4 m off her depth already outweighs it
	return (s.rgb + tex2Dlod(sAstraLightBlur, float4(uv, 0, 3)).rgb * k) / (s.a + k);
}

/// How much of her brightness a very dark scene leaves her (NightKeep). Both must be dark: the light about her (`lum`,
/// from where LightMatch's floor begins, 0.42 x 0.42, down to 0.08) and the picture as a whole (`mean`: Astroneer's
/// night 0.13, its day and Satisfactory's 0.25 and up) - a black floor in a bright room is no night.
float night_keep(float lum, float mean)
{
	const float dark = (1.0 - smoothstep(0.08, 0.176, lum)) * (1.0 - smoothstep(0.16, 0.24, mean));
	return lerp(1.0, NightKeep, dark);
}

/// Her own shading stays; the game's local light darkens and tints her a little (for an engine that does not do it by
/// itself: AstraEngineDark), its grade colours her, its fog too.
float3 relight(float3 c, float2 uv, float z)
{
	const float3 L = light_near(uv, z);
	const float lum = luma(L);
	const float gain = clamp(lum / LightReference, 0.42, max(LightGainMax, 1.0)); // the darkening is never capped
	const float3 M = tex2Dfetch(sAstraLightMean, int2(0, 0)).rgb;
	// (an engine that is told what the picture shows - light.seen - has drawn her so already)
	// going over to it in stops, as it takes it: the two together stay what each is alone
	const float3 dark = lerp(1.0, gain * light_tint(L, lum, M), LightMatch) * night_keep(lum, luma(M));
	c *= pow(max(dark, 1e-3), 1.0 - saturate(AstraEngineDark));
	const float3 grade = clamp(lerp(1.0, M / max(luma(M), 1e-3), 0.6), 0.6, 1.6);
	// before a tonemapper the game's own grade colours her
	c = lerp(c, c * grade, AstraHdr ? 0.0 : GradeMatch);
	float3 fog;
	const float t = fog_transmittance(z, fog);
	return lerp(fog, c, t);
}

/// Her coverage over the game's scene colour, before its tonemapper: blended as her engine drew it - in the shown
/// space her picture's antialiasing was made for, through the curve's model - not in the scene's linear light. Through
/// the curve's steep top her white is ~10x a mid grey: blended linearly, a pixel she covers 5 % of came out of the game
/// at 0.81 where her engine shows 0.53 - a white fringe along her edge, brightest where her coverage is sparsest (an
/// 8-bit alpha of a few hundredths, its colour quantised). Exact at both ends: no cover is the game's colour, full
/// cover hers; between, the model's round trip error at each end is carried along.
float3 cover_scene(float3 game, float3 her, float cover)
{
	if (cover <= 0.0)
		return game;
	if (cover >= 1.0)
		return her;
	const float3 gd = host_display(game), hd = host_display(her);
	return display_to_scene_raw(lerp(gd, hd, cover)) + (game - display_to_scene_raw(gd)) * (1.0 - cover) + (her - display_to_scene_raw(hd)) * cover;
}

/// Her shadow: this game surface point in the engine's view of her from the sun; shadowed where it lies further
/// along the light than her surface there. The view is centred on her pose every frame, so its grid slides under the
/// ground by fractions of a texel as she breathes: point taps with a hard compare made the edge step from texel to
/// texel, a shimmer along the whole outline and worst on her thin legs at the shadow's base (The Witcher 3,
/// 2026-12-07). So the edge is a box ShadowSoftness wide (3 to 9 texels) weighed by how much of each texel it covers -
/// every weight continuous in the point's position - and each compare is a ramp over a few centimetres, not a step: a
/// ground point beside her soles, a hair's breadth further along the light than they, no longer flips frame to frame.
/// A soft edge also hides what is left: the game's depth comes from its jittered temporal-antialiasing frames, so the
/// ground point under a pixel moves by up to half a pixel every frame, and a sharp edge trembled with it.
float her_shadow_map(float3 p)
{
	const float3 d = p - SunVCenter;
	const float2 uv = float2(dot(d, SunVRight), dot(d, SunVUp)) / SunVParams.x;
	if (any(abs(uv) > 1.0))
		return 0.0;
	const float depth = dot(d, SunVDir) + SunVParams.y;
	const float n = SunVParams.z;
	const float2 at = float2(uv.x * 0.5 + 0.5, 0.5 - uv.y * 0.5) * n; // texel space: texel i spans [i, i + 1)
	// the box's half width in texels (the view is 2 * SunVParams.x metres across n texels)
	const float r = clamp(ShadowSoftness * 0.25 * n / max(SunVParams.x, 1e-3), 1.5, 4.5);
	const float2 lo = floor(at - r); // a box 2r <= 9 texels wide touches at most 10 of them per axis
	const int2 hi = int2(n, n) - 1;
	float shadow = 0.0;
	[unroll] for (int y = 0; y < 10; ++y)
	{
		const float ty = lo.y + y;
		const float wy = saturate(min(ty + 1.0, at.y + r) - max(ty, at.y - r));
		[unroll] for (int x = 0; x < 10; ++x)
		{
			const float tx = lo.x + x;
			const float wx = saturate(min(tx + 1.0, at.x + r) - max(tx, at.x - r));
			const float z = tex2Dfetch(sAstraSun, clamp(int2(tx, ty), 0, hi)).r;
			const float s = z > 0.0 ? saturate((depth - z - 0.02) / 0.05) : 0.0;
			shadow += s * wx * wy;
		}
	}
	return shadow / (4.0 * r * r);
}

/// One cell: the game's colour and depth there; its dark channel (darkest channel over a small patch, against last
/// frame's fog colour) bounds the fog's transmittance from below, so -ln(1 - dark) / depth bounds its density above.
void PS_FogCells(float4 pos : SV_Position, float2 uv : TEXCOORD, out float outSigma : SV_Target0, out float4 outColour : SV_Target1)
{
	const float4 prev = tex2Dfetch(sFogPrev, int2(0, 0));
	const float3 A = max(prev.yzw, 0.05);
	float dark = 1.0;
	float3 avg = 0.0;
	[unroll] for (int y = -1; y <= 1; ++y)
		[unroll] for (int x = -1; x <= 1; ++x)
		{
			const float3 c = host_display(tex2Dlod(ReShade::BackBuffer, float4(uv + float2(x, y) * float2(0.33 / FOG_W, 0.33 / FOG_H), 0, 0)).rgb);
			dark = min(dark, min(c.r / A.r, min(c.g / A.g, c.b / A.b)));
			avg += c;
		}
	avg /= 9.0;
	const float d = game_depth(uv);
	// usable: not too near (noise), not the sky (no depth, or the far plane: it is the fog's colour itself)
	const bool sky = d > min(5000.0, HostPlanes.y * 0.9);
	const bool usable = d > 8.0 && d < 2000.0 && !sky;
	outSigma = usable ? -log(max(1.0 - 0.95 * saturate(dark), 0.02)) / d : 1e4;
	// the haziest places show the fog's colour: weight by how washed out they are (the sky counts fully)
	const float w = usable ? pow(saturate(dark), 8.0) : (sky ? 1.0 : 0.0);
	outColour = float4(avg * w, w);
}

/// The frame's fog: density = the mean of the clearest quarter of the blocks' smallest bounds, colour = the weighted mean
/// of the haziest; eased from last frame's. Every cell's bound is at least the fog's density (the dark channel prior), so
/// the tightest bounds are the nearest to it; a quarter of the blocks, not one, so that a single black thing is no
/// "no fog". The mean of ALL the blocks' bounds took in every block without dark detail, and in a bright pastel frame
/// that is most of them: ASTRONEER's ground read as thick fog, and she turned sky-blue and see-through 30 m off while
/// the ground beside her stayed clear.
float4 PS_FogParams(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	// 8 x 6 blocks of 8 x 6 cells; the sizes come from the texture, so no compiler unrolls these (see AstraLoops)
	const int2 cells = tex2Dsize(sFogSigma), block = cells / int2(FOG_W / 8, FOG_H / 6);
	float bound[48];
	int n = 0;
	for (int by = 0; by < 6; ++by)
		for (int bx = 0; bx < 8; ++bx)
		{
			float m = 1e4;
			for (int y = 0; y < block.y; ++y)
				for (int x = 0; x < block.x; ++x)
					m = min(m, tex2Dfetch(sFogSigma, int2(bx * block.x + x, by * block.y + y)).r);
			bound[by * 8 + bx] = m;
			n += m < 1e3 ? 1 : 0;
		}
	const int take = max(n / 4, 1);
	float sum = 0.0;
	for (int k = 0; k < take; ++k)
	{
		float least = 1e4;
		int at = 0;
		for (int i = 0; i < AstraCounts.x; ++i)
			if (bound[i] < least)
			{
				least = bound[i];
				at = i;
			}
		sum += least;
		bound[at] = 1e5;
	}
	const float sigma = n > 0 ? sum / float(take) : 0.0;
	// the haziest colours' weighted mean (a loop, not mipmaps: see the top)
	float4 c = 0.0;
	for (int cy = 0; cy < cells.y; ++cy)
		for (int cx = 0; cx < cells.x; ++cx)
			c += tex2Dfetch(sFogColour, int2(cx, cy));
	const float4 prev = tex2Dfetch(sFogPrev, int2(0, 0));
	const float3 colour = c.a > 1e-5 ? c.rgb / c.a : (prev.w > 0.0 ? prev.yzw : float3(0.6, 0.6, 0.6));
	const float k = prev.w > 0.0 ? 0.08 : 1.0; // ease over ~a dozen frames
	return float4(lerp(prev.x, sigma, k), lerp(prev.yzw, colour, k));
}

float4 PS_FogKeep(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	return tex2Dfetch(sFogParams, int2(0, 0));
}

void PS_Light(float4 pos : SV_Position, float2 uv : TEXCOORD, out float4 light : SV_Target0, out float4 weighed : SV_Target1)
{
	const float3 c = host_display(tex2D(ReShade::BackBuffer, uv).rgb);
	const float d = min(game_depth(uv), 60000.0); // (half float's range)
	light = float4(c, d);
	// weighed by how near this surface is to her (half per metre; her mean depth the frame before - she moves little
	// in a frame, and across her body far less than the metres the weight falls over)
	const float her = tex2Dfetch(sAstraHerDepth, int2(0, 0)).x;
	const float w = her > 0.0 ? exp2(-abs(d - her)) : 0.0;
	weighed = float4(c * w, w);
}

/// The light around her: 8 x 8 cells of the quarter picture per texel (16 bilinear taps of 2 x 2).
float4 PS_LightBlur(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	const float2 texel = 1.0 / float2(BUFFER_WIDTH / 4, BUFFER_HEIGHT / 4);
	float3 sum = 0.0;
	[unroll] for (int y = 0; y < 4; ++y)
		[unroll] for (int x = 0; x < 4; ++x)
			sum += tex2Dlod(sAstraLight, float4(uv + (float2(x, y) * 2.0 - 3.0) * texel, 0, 0)).rgb;
	return float4(sum / 16.0, 1.0);
}

/// The whole picture's mean (its grade): every texel of the light (a loop sized by the texture: see AstraLoops).
float4 PS_LightMean(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	const int2 n = tex2Dsize(sAstraLightBlur);
	float3 sum = 0.0;
	for (int y = 0; y < n.y; ++y)
		for (int x = 0; x < n.x; ++x)
			sum += tex2Dfetch(sAstraLightBlur, int2(x, y)).rgb;
	return float4(sum / max(float(n.x * n.y), 1.0), 1.0);
}

// ---- what a jittered depth makes flicker, steadied over frames ------------------------------------------------------
// A game with temporal antialiasing (TAA, DLAA, DLSS, TSR) draws its depth with a new sub-pixel jitter every frame and
// shows a picture averaged over many: where thin things stand (grass, a fence), its depth flips between the blade and
// what is behind it frame by frame while its picture holds still. Two things of hers come from that depth: how much of
// her a blade in front of her hides, and how much of her shadow lands on the ground or the blade there. Taken fresh
// each frame they flickered wherever she stood in grass, her and her shadow (The Witcher 3 under DLAA, 2026-12-07). So
// they are averaged over frames as the game averages its own picture: each frame's value moves the kept one by
// 1 - Steady, and the kept one is first held within what this frame shows in the 3x3 pixels around - so where nothing
// flickers (she walked off, her shadow moved on) the kept value cannot lag behind, and only the flicker is averaged.
// Where she isn't, her share is kNotHer, never a value: kept as "all of her shows", it was handed to the pixels her
// moving edge came onto and held near 1 there for frames - her outline showed through Geralt and the grass (The Witcher
// 3, 2026-12-07). A pixel she just came onto starts from this frame's value; one she isn't on keeps nothing.
static const float kNotHer = -1.0;
texture AstraHerAtTex { Width = BUFFER_WIDTH; Height = BUFFER_HEIGHT; Format = RGBA32F; };
sampler sAstraHerAt { Texture = AstraHerAtTex; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };
texture AstraMaskNowTex { Width = BUFFER_WIDTH; Height = BUFFER_HEIGHT; Format = RG16F; };
sampler sAstraMaskNow { Texture = AstraMaskNowTex; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };
texture AstraMaskTex { Width = BUFFER_WIDTH; Height = BUFFER_HEIGHT; Format = RG16F; };
sampler sAstraMask { Texture = AstraMaskTex; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };
texture AstraMaskPrevTex { Width = BUFFER_WIDTH; Height = BUFFER_HEIGHT; Format = RG16F; };
sampler sAstraMaskPrev { Texture = AstraMaskPrevTex; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };

/// How much of the depth bias holds at her point `z` metres off here: all of it, and none around what touches her. The
/// bias lets her soles show through the ground they sink into; over a hand laid on her head it drew her hair on top of
/// every part of the hand under 4 cm thick - the fingers and most of the palm - so the hand showed only while it hung in
/// the air over her (V's hand in Cyberpunk).
float bias_share(float2 uv, float z)
{
	const float4 touch = AstraTouch;
	if (touch.w <= 0.0)
		return 1.0;
	const float3 p = float3((uv.x * 2.0 - 1.0) * AstraWarpTan.x * BUFFER_WIDTH * BUFFER_RCP_HEIGHT, (1.0 - uv.y * 2.0) * AstraWarpTan.x, -1.0) * z;
	return smoothstep(touch.w, touch.w * 1.5, distance(p, touch.xyz));
}

/// Where she is under this pixel (her picture's uv, her depth, her coverage) and, this frame: how much of her shows in
/// front of the game's surfaces (kNotHer where she isn't) and how much her shadow darkens the game's surface here.
/// Her mean depth over a 64 x 36 grid of her pixels (AstraHerAt: z, where her alpha is over half): what the next
/// frame's light is weighed by (PS_Light). 0: she is on none of them yet; none of them this frame keeps the last.
/// Pixels of hers nearer than HER_DEPTH_NEAR are left out, and the mean is eased over a few frames: her teleport's star
/// flying past the lens pulled the mean to about a metre for a frame or two. The light was then weighed to the game's
/// surfaces at a metre - the player's own back, or nothing - and came from a few coarse texels that changed every
/// frame: flickering white squares on her (Astroneer). She herself moves little in a frame.
#define HER_DEPTH_NEAR 1.0
#define HER_DEPTH_EASE 0.2
float4 PS_HerDepth(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	float sum = 0.0, n = 0.0;
	for (int y = 0; y < AstraCounts.z; ++y)
		for (int x = 0; x < AstraCounts.y; ++x)
		{
			const float4 at = tex2Dlod(sAstraHerAt, float4((float2(x, y) + 0.5) / float2(64.0, 36.0), 0, 0));
			if (at.w > 0.5 && at.z > HER_DEPTH_NEAR && at.z < 1e8)
			{
				sum += at.z;
				n += 1.0;
			}
		}
	const float prev = tex2Dfetch(sAstraHerDepthPrev, int2(0, 0)).x;
	const float now = n > 0.0 ? sum / n : prev;
	return float4(prev > 0.0 && now > 0.0 ? lerp(prev, now, HER_DEPTH_EASE) : now, 0.0, 0.0, 1.0);
}

float4 PS_HerDepthKeep(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	return tex2Dfetch(sAstraHerDepth, int2(0, 0));
}

/// What her engine is told of the picture (light.seen): the light on her (light_near) at each point where she shows...
float4 PS_SeenAt(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	const float4 at = tex2Dlod(sAstraHerAt, float4(uv, 0, 0));
	if (at.w > 0.5 && at.z > HER_DEPTH_NEAR && at.z < 1e8)
		return float4(light_near(uv, at.z), 1.0);
	return 0.0;
}

/// ... and their mean, beside the whole picture's.
float4 PS_Seen(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	if (pos.x > 1.0)
		return float4(tex2Dfetch(sAstraLightMean, int2(0, 0)).rgb, 1.0);
	float4 sum = 0.0;
	for (int y = 0; y < AstraCounts.z; ++y)
		for (int x = 0; x < AstraCounts.y; ++x)
			sum += tex2Dfetch(sAstraSeenAt, int2(x, y));
	return sum.a > 0.5 ? float4(sum.rgb / sum.a, 1.0) : 0.0;
}

void PS_HerAt(float4 pos : SV_Position, float2 uv : TEXCOORD, out float4 outAt : SV_Target0, out float2 outMask : SV_Target1)
{
	outAt = float4(0.0, 0.0, 1e9, 0.0);
	outMask = float2(kNotHer, 0.0);
	if (!AstraActive)
		return;
	// Into the game's upscaler's input (AstraInput) this pixel is the game's ONE sample of the frame, at its centre moved
	// by the jitter: her picture is taken at that very point (suv) and tested against this pixel's own depth texel - the
	// game's sample there - alone; nothing is kept from frame to frame (PS_MaskSteady). The upscaler averages the samples
	// of the frames, so her edge and a blade of grass in front of her come out as soft as the game's own.
	const bool input = AstraInput;
	int2 t, last;
	const float2 at_sample = game_sample(uv, t, last);
	const float2 suv = input && jitter_known() ? at_sample : uv;
	const float zh = input ? host_linear(game_raw(t, last)) : game_depth(uv);
	const float allow = min(DepthBias + SlopeBias * abs(ddy(zh)), max(MaxBias, DepthBias));
	// her presence and colour here: found in front of the game's surface here - or, at presentation with the game's
	// upscaler known, of the farthest of its surfaces in the 3x3 texels around: a blade of grass or a wire a texel or two
	// wide in front of her no longer cuts her off in the frames its jittered depth covers this pixel (a wall, a plank
	// still do), and what hides her is tested where the game sampled its depth (below)
	const bool sampled = !input && jitter_known();
	float zbound = zh;
	if (sampled)
	{
		[unroll] for (int y = -1; y <= 1; ++y)
			[unroll] for (int x = -1; x <= 1; ++x)
				zbound = max(zbound, host_linear(game_raw(t + int2(x, y), last)));
	}
	float zFar = max(min(zbound + allow, 400.0), 0.5);
	// ... and with it known, her own depth at this pixel bounds the search, not the game's: in thick grass at her feet
	// all nine texels lay in front of her soles and cut her out in square blocks of them, frame by frame, past
	// MaskSteady (The Witcher 3 under DLSS, 2026-12-07) - what hides her is the visibility below, which is steadied
	if (sampled)
	{
		const float zme = her_depth_here(uv);
		if (zme < 1e8)
			zFar = max(zFar, min(zme + ReprojectThickness + 0.5, 400.0));
	}
	float2 auv = 0.0;
	float za = 1e9;
	float4 astra = 0.0;
	if (reproject(suv, zFar, auv, za))
		astra = her_colour(auv);
	// her depth's slope across the screen (metres per pixel; none along her outline, where a neighbour is not her)
	float2 gz = float2(ddx(za), ddy(za));
	if (any(abs(gz) > 0.5))
		gz = 0.0;
	// behind the game's surfaces (and another compositor's, where it drew nearer)
	float visible = 1.0;
	if (astra.a > 0.0)
	{
		const float bias = allow * bias_share(suv, za);
		visible = input ? (za < zh + bias ? 1.0 : 0.0) : sampled ? her_visibility_sampled(uv, za, gz, bias) : her_visibility(uv, za, bias);
	}
#ifdef ASTRA_OCCLUDER_TEX
	if (AstraOccluderActive)
	{
		const float4 o = tex2Dlod(sAstraOccluder, float4(uv, 0, 0));
		if (o.x > 0.5 && o.y > 0.0 && o.y < za - 0.02)
			visible = 0.0;
	}
#endif
	outAt = float4(auv, za, astra.a);
	// her shadow on the game's surfaces around her (where she doesn't cover them herself)
	float shadow = 0.0;
	if (SunVActive && AstraShadow > 0.0 && ShadowStrength > 0.0 && astra.a * visible < 0.999 && zh < 200.0)
	{
		const float3 p = float3((suv.x * 2.0 - 1.0) * AstraWarpTan.x * BUFFER_WIDTH * BUFFER_RCP_HEIGHT, (1.0 - suv.y * 2.0) * AstraWarpTan.x, -1.0) * zh;
		float3 fogc;
		const float tg = fog_transmittance(zh, fogc); // the fog over that ground fills her shadow in
		shadow = ShadowStrength * AstraShadow * tg * her_shadow_map(p);
	}
	outMask = float2(astra.a > 0.0 ? visible : kNotHer, shadow);
}

/// This frame's mask into the kept one: the kept value held within this frame's 3x3 around (her share: within her
/// pixels' there), then moved toward this frame's by 1 - Steady.
float2 PS_MaskSteady(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	const int2 c = int2(pos.xy);
	const int2 last = int2(tex2Dsize(sAstraMaskNow)) - 1;
	const float2 now = tex2Dfetch(sAstraMaskNow, c).xy;
	float2 lo = now, hi = now;
	[unroll] for (int y = -1; y <= 1; ++y)
		[unroll] for (int x = -1; x <= 1; ++x)
		{
			const float2 m = tex2Dfetch(sAstraMaskNow, clamp(c + int2(x, y), int2(0, 0), last)).xy;
			lo.y = min(lo.y, m.y);
			hi.y = max(hi.y, m.y);
			if (m.x >= 0.0)
			{
				lo.x = min(lo.x, m.x);
				hi.x = max(hi.x, m.x);
			}
		}
	const float2 prev = tex2Dfetch(sAstraMaskPrev, c).xy;
	float2 kept = clamp(prev, lo, hi);
	if (prev.x < 0.0)
		kept.x = now.x; // she just came onto this pixel: nothing of hers to keep
	// into the upscaler's input nothing is kept: the upscaler averages the frames' samples itself
	float2 steady = AstraInput ? now : lerp(kept, now, 1.0 - Steady);
	if (now.x < 0.0)
		steady.x = kNotHer;
	return steady;
}

float2 PS_MaskKeep(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	return tex2Dfetch(sAstraMask, int2(pos.xy)).xy;
}

// ---- her motion vectors into the game's upscaler's ----------------------------------------------------------------
// The upscaler (DLSS) builds each pixel from the frames before, fetched where the game's motion vectors say this pixel's
// surface was a frame ago. Where she is drawn into its input, the game's say where the ground BEHIND her was: walking
// beside the player while the camera follows, her history was taken from the ground she had passed - smeared and
// ghosted. Here, where she covers the sample, her own: her surface point at this pixel in the game's camera, put back by
// how far she moved since the frame before (AstraHerMoved), through the game's own matrix to the frame before's clip
// space (Streamline's clipToPrevClip, the one its vectors of the still world are made with). The add-on copies the
// game's vectors in (AstraInputMv) and this texture back into the game's (layer.cpp write_input_mv). Her limbs' own
// motion within her picture is not in it yet: her body moves as one.
texture AstraInputMvTex : ASTRAINPUTMV;
sampler sAstraInputMv { Texture = AstraInputMvTex; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };
texture AstraMotionTex { Width = BUFFER_WIDTH; Height = BUFFER_HEIGHT; Format = RG16F; };
sampler sAstraMotion { Texture = AstraMotionTex; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };

/// The game's depth as stored (reversed Z) of a point `z` metres along its view axis: host_linear's inverse.
float host_raw(float z)
{
	const float n = max(HostPlanes.x, 1e-3), f = max(HostPlanes.y, n + 1.0);
	return n * (f - z) / (max(z, 1e-3) * (f - n));
}

/// A point of this frame's clip space (ndc, the game's depth value) where it was in the frame before, as the game's
/// upscaler takes motion: from this pixel's uv (x right, y down) to there, MotionSign applied.
float2 motion_of(float2 ndc, float raw, float2 uv)
{
	const float4 c = float4(ndc, raw, 1.0);
	const float4 p = float4(dot(AstraPrevClip0, c), dot(AstraPrevClip1, c), dot(AstraPrevClip2, c), dot(AstraPrevClip3, c));
	const float2 n = p.xy / (abs(p.w) > 1e-6 ? p.w : 1e-6);
	return (float2(n.x * 0.5 + 0.5, 0.5 - n.y * 0.5) - uv) * MotionSign;
}

/// This pixel's centre in ndc (y up).
float2 pixel_ndc(float2 uv)
{
	return float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
}

/// The game's vectors here, or hers where she covers its sample (in the game's stored units).
float2 PS_Motion(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	const int2 c = int2(pos.xy);
	const float2 game = AstraInputMv ? tex2Dfetch(sAstraInputMv, c).xy : 0.0;
	if (!AstraInput || !AstraInputMv || !AstraMotionKnown || !AstraActive || !HerMotion || any(AstraMvecScale == 0.0))
		return game;
	const float4 at = tex2Dfetch(sAstraHerAt, c); // her picture's uv, her depth in the game's camera, her coverage
	const float shown = tex2Dfetch(sAstraMask, c).x; // kNotHer where she isn't
	if (at.w * saturate(shown) < 0.5)
		return game; // the game's sample is more of its own than of her: its vector stays
	// her surface point at this pixel's centre (the game's camera: x right, y up, -z ahead) and where it was a frame ago
	const float2 k = float2(AstraWarpTan.x * BUFFER_WIDTH * BUFFER_RCP_HEIGHT, AstraWarpTan.x);
	float3 q = float3(pixel_ndc(uv) * k, -1.0) * at.z;
	if (AstraHerMovedKnown)
		q -= AstraHerMoved;
	const float z = max(-q.z, 0.05);
	return motion_of(q.xy / (z * k), host_raw(z), uv) / AstraMvecScale;
}

// ---- the game's tone curve measured: the passes (the declarations and the tables' use are with the tone functions) ----

/// A cell's centre in the picture's uv: the grid keeps off the picture's edges, where a game's UI and vignette sit.
float2 tone_cell_uv(int2 cell)
{
	return float2(0.08, 0.10) + (float2(cell) + 0.5) / float2(TONE_W, TONE_H) * float2(0.84, 0.80);
}

/// Four taps around a cell's centre, an input pixel apart - of the picture the game presented (`shown`: decoded to linear)
/// or of its scene colour - their mean, and w 1 where they agree: a smooth cell, no edge whose two sides the game's
/// upscaler and curve would mix differently.
float4 tone_cell(bool shown, float2 uv)
{
	const float2 px = float2(BUFFER_RCP_WIDTH, BUFFER_RCP_HEIGHT);
	float3 sum = 0.0;
	float lo = 1e30, hi = 0.0;
	[unroll] for (int i = 0; i < 4; ++i)
	{
		const float2 at = uv + (float2(i & 1, i >> 1) - 0.5) * px;
		const float3 c = shown ? shown_linear(tex2Dlod(sAstraShown, float4(at, 0, 0)).rgb) : tex2Dlod(ReShade::BackBuffer, float4(at, 0, 0)).rgb;
		sum += c;
		const float l = luma(c);
		lo = min(lo, l);
		hi = max(hi, l);
	}
	return float4(sum * 0.25, lo > 0.0 && hi <= lo * 1.25 ? 1.0 : 0.0);
}

/// The picture the game presented of the scene the pass before sampled, per cell.
float4 PS_ToneShown(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	if (!AstraInput || !AstraTonePair)
		return 0.0;
	return tone_cell(true, tone_cell_uv(int2(pos.xy)));
}

/// How far past her own colour (linear luma) one of her cells was shown: 1 white instead of it, 0 as she is.
float tone_past(float shown, float hers)
{
	return clamp((shown - min(hers, 0.97)) / max(1.0 - hers, 0.03), -1.0, 1.0);
}

/// Per bin (x) and row of cells (y): the sum of the shown lumas whose scene luma falls in the bin, and how many.
float4 PS_ToneBins(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	if (!AstraInput || !AstraTonePair)
		return 0.0;
	const int r = int(pos.y);
	const float b = floor(pos.x);
	const bool past = b > TONE_BINS - 0.5;
	float2 sum = 0.0;
	for (int i = 0; i < AstraToneLoops.x; ++i)
	{
		const float4 h = tex2Dfetch(sAstraToneHdr, int2(i, r));
		const float4 s = tex2Dfetch(sAstraToneShown, int2(i, r));
		const float bin = floor((log2(max(luma(h.rgb), 1e-12)) - ToneLo) / ToneStep);
		if (h.w > 0.5 && s.w > 0.5 && !past && abs(bin - b) < 0.5)
			sum += float2(luma(s.rgb), 1.0);
		if (h.w > 1.0 + ToneHerLight && s.w > 0.5 && past)
			sum += float2(tone_past(luma(s.rgb), h.w - 1.0), 1.0);
	}
	return float4(sum, 0.0, 0.0);
}

/// One bin of the kept curve, this frame's pairs folded in: with enough of them it moves by ToneLearn, less for a few
/// (or starts there), else it keeps its value and grows older.
float4 tone_bin(int b, float4 prev)
{
	float2 sum = 0.0;
	for (int r = 0; r < AstraToneLoops.y; ++r)
		sum += tex2Dfetch(sAstraToneSum, int2(b, r)).rg;
	if (sum.y < 4.0)
		return float4(prev.rgb, prev.w + 1.0);
	const float now = sum.x / sum.y;
	const bool had = prev.r > 1e-6 && prev.w <= ToneMaxAge;
	return float4(had ? lerp(prev.r, now, ToneLearn * min(sum.y / 24.0, 1.0)) : now, 0.0, 0.0, 0.0);
}

/// The game's curve as the film curve seen through an exposure and a contrast (tone::Fit): a straight line, least squares,
/// from log2 of the scene value to log2 of the film curve's input for the shown one, over all the bins at once - the
/// fresh ones most, none that is black or white. The contrast is held toward 1 where the bins span little. Eased: the
/// game's own eye moves the exposure, nothing in view moves the contrast. With ToneBendOn the line is fitted to the bins
/// with the bend taken out of them, and the bend to what the line leaves over at the top: as fast as the bins there tell
/// of it, and kept while none is bright.
float4 tone_fit(float4 prev)
{
	float w = 0.0, wx = 0.0, wu = 0.0, wxx = 0.0, wxu = 0.0, n = 0.0, over = 0.0, square = 0.0;
	const float bend = ToneBendOn ? clamp(prev.b - 1.0, 0.0, ToneBendMax) : 0.0;
	for (int b = 0; b < AstraToneLoops.z; ++b)
	{
		const float4 v = tex2Dfetch(sAstraToneCurvePrev, int2(b, 0));
		const float q = v.r > 1e-6 ? exp(-v.w / 40.0) * saturate(v.r / 0.05) * saturate((0.93 - v.r) / 0.08) : 0.0;
		const float x = ToneLo + (b + 0.5) * ToneStep - ToneMid, shown = log2(max(tone_input_for(min(v.r, 0.95)), 1e-9));
		const float u = tone_unbent(shown, bend);
		w += q, wx += q * x, wu += q * u, wxx += q * x * x, wxu += q * x * u;
		n += step(0.05, q);
		const float l = prev.r + prev.g * x, past = max(l - ToneBendFrom, 0.0);
		over += q * (shown - l) * past * past, square += q * past * past * past * past;
	}
	if (w < 0.05 || (prev.b < 0.5 && n < 4.0))
		return prev;
	const float mx = wx / w, mu = wu / w;
	const float k = clamp((wxu - w * mx * mu + ToneHold) / (wxx - w * mx * mx + ToneHold), 0.7, 1.7);
	const float at = mu - k * mx;
	const float bent = ToneBendOn ? lerp(bend, clamp(over / max(square, 1e-3), 0.0, ToneBendMax), 0.05 * square / (square + 1.0)) : 0.0;
	return prev.b < 0.5 ? float4(at, k, 1.0, ToneShownAs > 0 ? 1.0 : 0.0) : float4(lerp(prev.r, at, ToneLearn), lerp(prev.g, k, 0.03), 1.0 + bent, min(prev.a + 1.0 / kShare, 1.0));
}

/// How much of her light is taken back (log2, never above 0), whatever the curve says: she herself, as the game shows her,
/// is held against the colours she was drawn with. Her light ones shown well past those: down, until they are not;
/// darker than those: up again. Too few of them in view: up again too, slowly (she steps into the shade).
float tone_held(float prev)
{
	float2 sum = 0.0;
	for (int r = 0; r < AstraToneLoops.y; ++r)
		sum += tex2Dfetch(sAstraToneSum, int2(TONE_BINS, r)).rg;
	const float past = sum.x / max(sum.y, 1.0);
	const float step_by = sum.y < 4.0 ? 0.01 : past > 0.35 ? -0.02 * min((past - 0.35) / 0.35, 1.0) : 0.02 * saturate(-past);
	return clamp(prev + step_by, -4.0, 0.0);
}

/// The most she asks of the game (r, a scene value): the top of the lowest bin it lately showed as white. More is not seen
/// on her, only in the game's bloom - and that fed itself: her bloom lightened the dark cells around her, the contrast
/// fitted to them fell, and with it she asked for still more. While no bin is white the limit goes up, a stop in some
/// 50 frames, until one is. Where the bin under the lowest white one is empty the limit goes down into it: with all her
/// light colours past white nothing else would tell that less is white too, and she went on glowing.
float4 tone_white(float4 prev)
{
	float at = tone_top();
	for (int b = AstraToneLoops.z - 1; b >= 0; --b)
	{
		const float4 v = tex2Dfetch(sAstraToneCurvePrev, int2(b, 0));
		if (v.r > ToneIsWhite && v.w < ToneWhiteAge)
		{
			const float4 under = tex2Dfetch(sAstraToneCurvePrev, int2(max(b - 1, 0), 0));
			at = ToneLo + (b + (b > 0 && (under.r <= 0.0 || under.w > ToneLowerAge) ? -0.5 : 1.0)) * ToneStep;
		}
	}
	const float had = prev.r > 0.0 ? log2(prev.r) : at;
	return float4(exp2(at < had ? lerp(had, at, ToneLearn) : min(had + 0.02, at)), tone_held(prev.g), 0.0, 0.0);
}

float4 PS_ToneCurve(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	const int b = int(pos.x);
	const float4 prev = tex2Dfetch(sAstraToneCurvePrev, int2(b, 0));
	if (!AstraInput || !AstraTonePair)
		return prev;
	return b < TONE_BINS ? tone_bin(b, prev) : b == TONE_BINS ? tone_fit(prev) : tone_white(prev);
}

float4 PS_ToneCurveKeep(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	return tex2Dfetch(sAstraToneCurve, int2(pos.xy));
}

/// This frame's scene colour per cell, for the next pass to pair with what the game shows of it: sampled AFTER her pass
/// (ReShade's BackBuffer is the target as the passes before left it), her own pixels too: her colours are brighter than
/// anything of a night scene, and the pairs are the game's, whatever this effect wrote into them.
float4 PS_ToneSamples(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	if (!AstraInput)
		return 0.0;
	const float2 c = tone_cell_uv(int2(pos.xy));
	float4 s = tone_cell(false, c);
	// none where DebugView 6's plot is: looking at the curve must not move it (the plot is drawn in the scene, and an
	// earlier sampling before it paired a red line's shown green with a scene green near black, in W3)
	if (DebugView == 6 && all(c >= float2(0.01, 0.50)) && all(c <= float2(0.47, 0.96)))
		s.w = 0.0;
	// nor a saturated cell (a channel 4x another): a game's grade mixes its channels, most of all in a saturated colour,
	// which a curve per channel cannot hold
	if (max(s.r, max(s.g, s.b)) > 4.0 * min(s.r, min(s.g, s.b)))
		s.w = 0.0;
	// all of the cell her: 1 and her colour here as she is drawn (linear luma), for tone_held
	const float4 at = tex2Dlod(sAstraHerAt, float4(c, 0, 0));
	if (s.w > 0.5 && AstraActive && at.w > 0.0 && tex2Dlod(sAstraMask, float4(c, 0, 0)).x > 0.99)
	{
		const float4 her = her_colour(at.xy);
		if (her.a > 0.99)
			s.w = 1.0 + saturate(luma(srgb_decode(relight(her.rgb / her.a, c, at.z))));
	}
	return s;
}

/// What this pass writes where she is not: the game's own colour, its alpha kept (a scene colour may carry one).
float4 PS_Astra(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	const float4 host4 = tex2D(ReShade::BackBuffer, uv);
	const float3 host = host4.rgb; // the game's linear scene colour (AstraHdr), or its presented picture
	if (DebugView == 2) // the game's depth as ReShade gives it (works without her: check it first)
	{
		const float zh = game_depth(uv);
		return float4(to_host(bands(zh)), host4.a);
	}
	if (DebugView == 3) // the jitter check: the game's depth in 25 cm bands with the jitter undone by JitterSign (0, 0: as
	{                   // drawn). Where the ground recedes, the bands' edges shimmer with the jitter as drawn and hold
		                // still with the right sign (she must be linked: the add-on sends the jitter only then)
		const float3 c = bands(4.0 * game_depth_unjittered(uv, jitter_given() * JitterSign));
		return float4(to_host(c), host4.a);
	}
	if (DebugView == 5) // the jitter check that a moving camera does not spoil: how far this frame's depth (the jitter
	{                   // undone by JitterSign) moved along its slope since the frame before, in texels (white: 1). On
		                // smooth ground the jitter moves it about half a texel a frame as drawn (0, 0) and nearly
		                // nothing with the right sign; across edges it means nothing
		// (red: where the depth slopes more across the screen than up it, green: the other way, blue 1 marking the red
		// ones; blue 0.5: not a plane here - an edge, grass - left out)
		float2 g;
		const float d = game_raw_unjittered(uv, jitter_given() * JitterSign, g);
		const float moved = saturate(abs(d - tex2Dlod(sAstraDepthPrev, float4(uv, 0, 0)).x) / max(length(g), 1e-12));
		int2 t, last;
		game_sample(uv, t, last);
		const float lap = abs(game_raw(t + int2(1, 0), last) + game_raw(t - int2(1, 0), last) - 2.0 * game_raw(t, last)) +
						  abs(game_raw(t + int2(0, 1), last) + game_raw(t - int2(0, 1), last) - 2.0 * game_raw(t, last));
		const bool across = abs(g.x) > abs(g.y);
		const float3 c = lap > 0.1 * (abs(g.x) + abs(g.y)) ? float3(0.0, 0.0, 0.5) : across ? float3(moved, 0.0, 1.0) : float3(0.0, moved, 0.0);
		return float4(to_host(c), host4.a);
	}
	if (DebugView == 7 && AstraInput) // the motion vectors as handed to the upscaler: red right, green down (16 px a frame:
	{                                 // full), grey where nothing moves
		const float2 mv = tex2Dfetch(sAstraMotion, int2(pos.xy)).xy * AstraMvecScale * float2(BUFFER_WIDTH, BUFFER_HEIGHT);
		return float4(display_to_scene(saturate(float3(0.5 + mv / 32.0, 0.5))), host4.a);
	}
	if (DebugView == 8 && AstraInput && AstraInputMv && AstraMotionKnown) // the game's vectors against the ones its depth
	{                                                                     // gives through the frame's matrix: red where they
		// are a pixel apart (the world that moves of itself - a person, a leaf in the wind - is red by right), green how far
		// the game's move (16 px a frame: full) where they agree. The still world all green while the camera turns and
		// walks: the matrix, its order and MotionSign are right
		int2 t, last;
		game_sample(uv, t, last);
		const float2 ours = motion_of(pixel_ndc(uv), game_raw(t, last), uv);
		const float2 px = float2(BUFFER_WIDTH, BUFFER_HEIGHT);
		const float2 game = tex2Dfetch(sAstraInputMv, int2(pos.xy)).xy * AstraMvecScale;
		const float apart = length((ours - game) * px);
		const float3 c = apart >= 1.0 ? float3(saturate(apart / 4.0), 0.0, 0.0) : float3(0.0, 0.15 + 0.85 * saturate(length(game * px) / 16.0), 0.0);
		return float4(display_to_scene(c), host4.a);
	}
	if (DebugView == 6 && AstraInput) // the measured tone curve, bottom left: x the scene value (log2, 2^-12 to 2^4), y what
	{                                 // the game shows (sRGB); the line the fitted curve, dots the bins it is fitted to; the
		                              // bar above green when it is in use. Drawn through the inverse: as shown, if right
		const float2 p = (uv - float2(0.03, 0.52)) / float2(0.42, 0.42);
		if (all(p >= 0.0) && all(p <= 1.0))
		{
			const float x = lerp(ToneLo, tone_top(), p.x), y = 1.0 - p.y;
			const float f = srgb_encode(tone_measured_forward(exp2(x).xxx)).x;
			float3 c = 0.08 + 0.04 * step(0.98, frac(p.x * 16.0)); // a stop grid
			c = lerp(c, 0.5, step(abs(f - y), 0.006));
			const int b = int(floor((x - ToneLo) / ToneStep));
			const float4 v = tex2Dfetch(sAstraToneCurve, int2(clamp(b, 0, TONE_BINS - 1), 0));
			const float bin = srgb_encode(v.rrr).x;
			const float near_centre = step(abs(frac((x - ToneLo) / ToneStep) - 0.5), 0.12);
			if (v.w <= ToneMaxAge && v.r > 0.0 && near_centre > 0.0 && abs(bin - y) < 0.012)
				c = 1.0;
			return float4(display_to_scene(c), host4.a);
		}
		if (p.x >= 0.0 && p.x <= 1.0 && p.y < 0.0 && p.y > -0.03)
			return float4(display_to_scene(tone_measured() ? float3(0.1, 0.8, 0.1) : float3(0.8, 0.1, 0.1)), host4.a);
	}
	if (!AstraActive)
		return host4;
	// where she is here (PS_HerAt), and how much of her shows and of her shadow lands, steadied (PS_MaskSteady)
	const float4 at = tex2Dlod(sAstraHerAt, float4(uv, 0, 0));
	const float3 host_shown = host_display(host); // once: it is long to compile
	const float2 auv = at.xy;
	const float za = at.z;
	const float4 astra = at.w > 0.0 ? her_colour(auv) : 0.0;
	if (DebugView == 1)
	{
		const float3 d = astra.a > 0.0 ? bands(za) : host_shown * 0.3;
		return float4(to_host(d), host4.a);
	}
	// Contact (a lab check of a hand laid on her, e.g. V petting her head): where the game draws something in front of
	// her, how far in front along the view, in 2 cm bands - red under 2 cm, orange 4, yellow 6, green 8, cyan 12; past
	// that the game as drawn. Her own pixels grey, the rest dimmed. Seen from above, a hand ON her hair shows its own
	// thickness (orange to yellow, red at its rim); a hand in the air above her shows green and cyan; grey inside the
	// hand's outline is her hair through it (sunk in).
	if (DebugView == 9)
	{
		float3 d = host_shown * 0.3;
		if (astra.a > 0.0)
		{
			const float gap = za - game_depth(uv);
			d = gap <= 0.0 ? 0.55.xxx
				: gap < 0.02 ? float3(1.0, 0.0, 0.0)
				: gap < 0.04 ? float3(1.0, 0.5, 0.0)
				: gap < 0.06 ? float3(1.0, 1.0, 0.0)
				: gap < 0.08 ? float3(0.0, 1.0, 0.0)
				: gap < 0.12 ? float3(0.0, 1.0, 1.0)
				: host_shown;
		}
		return float4(to_host(d), host4.a);
	}
	const float2 mask = tex2Dlod(sAstraMask, float4(uv, 0, 0)).xy;
	const float visible = astra.a > 0.0 ? saturate(mask.x) : 0.0;
	if (DebugView == 4) // how much of her shows, steadied: white all of her, near black hidden; black where she is not
	{
		const float3 d = astra.a > 0.0 ? max(visible, 0.02).xxx : 0.0;
		return float4(to_host(d), host4.a);
	}
	const float cover = astra.a * visible;
	const float3 shaded = host * (1.0 - mask.y);
	// (her colour is premultiplied: relight it as straight colour, then by her coverage again; before the tonemapper,
	// into the scene's light)
	const float3 lit = visible > 0.0 && astra.a > 1e-4 ? relight(astra.rgb / astra.a, uv, za) : 0.0;
	if (AstraHdr)
		return float4(max(cover_scene(shaded, display_to_scene(lit), cover), 0.0), host4.a); // the game's UI comes after, over her
	// over the presented picture: blended as her engine draws her, in sRGB. In HDR (ToneShownAs) that is the part of the
	// picture up to her white; the game's light past it is added back under her, and a pixel she does not touch is left
	if (ToneShownAs > 0 && cover <= 0.0 && mask.y <= 0.0)
		return host4;
	float over = (1.0 - mask.y) * (1.0 - cover);
	float3 c = lit * astra.a * visible + host_shown * (1.0 - mask.y) * (1.0 - cover);
#ifdef ASTRA_GAME_UI
	// the game's UI back over her (the game composited it with its scene before she was drawn over that)
	if (ASTRA_GAME_UI_ACTIVE && cover > 0.001)
	{
		const float4 ui = tex2D(sAstraGameUi, uv);
		const float3 ui_rgb = pow(max(ui.rgb, 0.0), GameUiGamma) * GameUiStrength;
		c = lerp(c, ui_rgb + c * saturate(1.0 - ui.a), saturate(cover));
		over *= lerp(1.0, saturate(1.0 - ui.a), saturate(cover));
	}
#endif
	if (ToneShownAs > 0)
		return float4(shown_store(srgb_decode(c) + max(shown_linear(host) - 1.0, 0.0) * over), host4.a);
	return float4(saturate(c), host4.a);
}

// ---- the game's bloom under her ------------------------------------------------------------------------------------
// The game adds its bloom over the scene colour IN its tonemapper, after her pass: a bright thing behind her glowed
// through her (Astroneer's blue rings, Cyberpunk's neon). The add-on binds a copy of the bloom's image (ASTRABLOOM,
// AstraBloom), this pass dims each texel by how much of what lies behind it she covers - her alpha times the share of
// her that shows, as PS_Astra composites her - and the add-on copies the result back into the game's bloom before its
// tonemapper reads it. Her own light does not bloom (she is not in the game's bloom chain).
// ASTRA_BLOOM_DIV (scene pixels per bloom texel) and ASTRA_BLOOM_FORMAT (the game's bloom format: the copy back needs
// it exact) are set by the add-on for the bloom it found; a new pair compiles the effect once more.
#ifndef ASTRA_BLOOM_DIV
	#define ASTRA_BLOOM_DIV 2
#endif
#ifndef ASTRA_BLOOM_FORMAT
	#define ASTRA_BLOOM_FORMAT R11G11B10F
#endif
texture AstraGameBloomTex : ASTRABLOOM;
sampler sAstraGameBloom { Texture = AstraGameBloomTex; MinFilter = POINT; MagFilter = POINT; AddressU = CLAMP; AddressV = CLAMP; };
#define AstraBloomOutTex ASTRA_SIZED(AstraBloomOut_) // the add-on copies it into the game's bloom by this name
texture AstraBloomOutTex
{
	Width = (BUFFER_WIDTH + ASTRA_BLOOM_DIV - 1) / ASTRA_BLOOM_DIV;
	Height = (BUFFER_HEIGHT + ASTRA_BLOOM_DIV - 1) / ASTRA_BLOOM_DIV;
	Format = ASTRA_BLOOM_FORMAT;
};

static const float2 kBloomTaps[4] = {float2(0.25, 0.25), float2(0.75, 0.25), float2(0.25, 0.75), float2(0.75, 0.75)};

float4 PS_Bloom(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	const int2 c = int2(pos.xy);
	const float4 bloom = tex2Dfetch(sAstraGameBloom, c);
	if (!AstraActive || !AstraBloom || any(float2(c) >= AstraBloomSize))
		return bloom;
	// four pixels of this texel's footprint on the scene colour's image (her pass's target), at their centres
	float cover = 0.0;
	[unroll] for (int i = 0; i < 4; ++i)
	{
		const float2 px = float2(c) * AstraBloomDiv + floor(kBloomTaps[i] * AstraBloomDiv) + 0.5;
		const float2 suv = px / float2(BUFFER_WIDTH, BUFFER_HEIGHT);
		const float4 at = tex2Dlod(sAstraHerAt, float4(suv, 0, 0));
		if (at.w > 0.0)
			cover += her_colour(at.xy).a * saturate(tex2Dlod(sAstraMask, float4(suv, 0, 0)).x);
	}
	return float4(bloom.rgb * saturate(1.0 - 0.25 * cover), bloom.a);
}

technique AstraPassthrough < enabled = true; ui_tooltip = "Astra, drawn by her engine from the game's camera (on while her engine is linked)."; >
{
	// the game's tone curve measured (her pass into its upscaler's input; elsewhere these write nothing used): first, as
	// the light and fog below read the picture through it
	pass ToneShown
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_ToneShown;
		RenderTarget = AstraToneShownTex;
	}
	pass ToneBins
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_ToneBins;
		RenderTarget = AstraToneSumTex;
	}
	pass ToneCurve
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_ToneCurve;
		RenderTarget = AstraToneCurveTex;
	}
	pass ToneCurveKeep
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_ToneCurveKeep;
		RenderTarget = AstraToneCurvePrevTex;
	}
	pass FogCells
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_FogCells;
		RenderTarget0 = FogSigmaTex;
		RenderTarget1 = FogColourTex;
	}
	pass FogParams
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_FogParams;
		RenderTarget = FogParamsTex;
	}
	pass FogKeep
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_FogKeep;
		RenderTarget = FogPrevTex;
	}
	pass Light
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_Light;
		RenderTarget0 = AstraLightTex;
		RenderTarget1 = AstraLightWTex;
	}
	pass LightBlur
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_LightBlur;
		RenderTarget = AstraLightBlurTex;
	}
	pass LightMean
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_LightMean;
		RenderTarget = AstraLightMeanTex;
	}
	pass HerAt
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_HerAt;
		RenderTarget0 = AstraHerAtTex;
		RenderTarget1 = AstraMaskNowTex;
	}
	pass HerDepth // her mean depth, for the next frame's light (PS_Light)
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_HerDepth;
		RenderTarget = AstraHerDepthTex;
	}
	pass HerDepthKeep
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_HerDepthKeep;
		RenderTarget = AstraHerDepthPrevTex;
	}
	pass SeenAt // what the picture shows around her, for her engine
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_SeenAt;
		RenderTarget = AstraSeenAtTex;
	}
	pass Seen
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_Seen;
		RenderTarget = AstraSeenTex;
	}
	pass MaskSteady
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_MaskSteady;
		RenderTarget = AstraMaskTex;
	}
	pass MaskKeep
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_MaskKeep;
		RenderTarget = AstraMaskPrevTex;
	}
	pass Motion // her motion vectors (into the upscaler's input; the add-on copies them into the game's)
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_Motion;
		RenderTarget = AstraMotionTex;
	}
	pass Astra
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_Astra;
	}
	pass Bloom // the game's bloom dimmed under her (before its tonemapper: the add-on copies it back)
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_Bloom;
		RenderTarget = AstraBloomOutTex;
	}
	pass ToneSamples // this frame's scene colour, she in it (the next pass pairs it with what is shown)
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_ToneSamples;
		RenderTarget = AstraToneHdrTex;
	}
	pass DepthKeep
	{
		VertexShader = PostProcessVS;
		PixelShader = PS_DepthKeep;
		RenderTarget = AstraDepthPrevTex;
	}
}
