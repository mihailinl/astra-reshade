#pragma once
// The values AstraPassthrough.fx must read IN STEP with the frame it draws - her picture's rectangle and planes, the
// camera re-projection, the game's planes, where she is drawn (scene colour or presented picture), her view from the
// sun - as a small texture (ASTRAFRAME: kTexels x 1, RGBA32F) the add-on copies through the same command list as her
// picture, at every run of the effects. Not uniforms: ReShade keeps ONE constant buffer per effect and rewrites it on
// the CPU at every run, while the GPU reads it when it executes that run. Her pass before Unreal's tonemapper is
// recorded into the game's command list, which the GPU executes after the CPU has already written the next frame's
// values: in Scarlet Skips 577 of 600 frames were drawn with the next frame's uniforms. Her picture of frame N drawn
// with frame N+1's crop rectangle is shifted by however far the rectangle moved - it follows her every frame - so
// with the game's camera standing still she jumped 1.3 px and back on 13 of every 100 frames of her idle (0 with
// this texture). A copy in the command stream executes in order with the draw that reads it.
// Portable: tests/core_tests.cpp checks the effect reads each texel at the index this file packs it at.
#include <cstdint>

namespace frame_meta
{
	constexpr int kTexels = 32; // one row of RGBA32F: 512 bytes, a multiple of D3D12's row pitch alignment (256)

	// what each texel holds (x, y, z, w); the effect declares the same indices as `static const int AstraFrame<Name>`
	constexpr int kRect = 0;      // her rectangle of the whole picture in uv: x, y, width, height (0 0 1 1: no crop)
	constexpr int kPlanes = 1;    // her picture: near, far, flags (ring.h kFlag*), 1 = she is drawn this frame
	constexpr int kHost = 2;      // the game: near, far, 1 = into its HDR scene colour (before its tonemapper), 1 = no re-projection
	constexpr int kWarp0 = 3;     // rows of R_her^T R_game (xyz)
	constexpr int kWarp1 = 4;
	constexpr int kWarp2 = 5;
	constexpr int kWarpT = 6;     // the game's camera in her picture camera's space (xyz)
	constexpr int kWarpTan = 7;   // tan(game vertical fov / 2), tan(her picture's / 2), her picture's aspect
	constexpr int kSunCenter = 8; // her view from the sun in the game camera's space: centre (xyz), w = her shadow's strength
	constexpr int kSunRight = 9;  // +u (xyz)
	constexpr int kSunUp = 10;    // +v (xyz)
	constexpr int kSunDir = 11;   // the way the light travels (xyz)
	constexpr int kSunParams = 12; // half width, near, N (texels a side), 1 = her sun view is used this frame
	constexpr int kRun = 13;      // the add-on's run of the effects this was written for (x, low 24 bits): for tests
	// her pass before the tonemapper, measured fresh this run: the tonemapper's viewport / ReShade's own depth add-on's
	// pick, per axis - the depth buffer's uv scale, for a game whose depth is on a padded grid too (phase B). (0, 0):
	// not measured this run (the Present path, or no depth add-on bound one) - the effect falls back to its own knob.
	constexpr int kDepthScale = 14;
	// the game's upscaler (upscaler_rules.h): the sub-pixel jitter its depth was drawn with, in its render pixels as the game
	// gave it to the upscaler, and which upscaler (upscaler_rules::Api; 0: none known - she is tested as with no upscaler).
	// kJitterPrev: the one given at the run before (the effect's JitterFrame picks it: for checking a game's frame order)
	constexpr int kJitter = 15;
	constexpr int kJitterPrev = 16;
	// x = 1: her pass draws into the game's upscaler's INPUT (pretone's Path=upscaler): each pixel is one sample of the
	// frame at its centre moved by kJitter, the upscaler averages them over frames - so the effect takes her picture at that
	// very point, tests her against the game's depth texel of this pixel alone, and keeps nothing from frame to frame.
	// y = 1: the depth the upscaler takes was copied for this pass (ASTRAINPUTDEPTH, layer::copy_input_depth) and is the
	// one to test her against; 0: ReShade's depth add-on's pick.
	// z = 1: ASTRASHOWN holds the picture the game presented of the scene colour the pass before this one sampled
	// (layer::shown_at_present): this pass may add that pair to the game's measured tone curve.
	// w = 1: the motion vectors the upscaler takes were copied for this pass (ASTRAINPUTMV, layer::copy_input_mv).
	constexpr int kInput = 17;
	// her motion vectors into the upscaler's (Streamline's frame constants, upscaler_rules::Motion): the game's matrix from
	// this frame's clip space (its depth values for z) to the frame before's, as rows (prev = dot(row, clip)); then
	// kMotion: the scale from its stored vectors to uv (x, y), 1 = the matrix is known for this pass (z), 1 = the game's
	// vectors include its camera's motion (w); kHerMoved: how far she moved since the pass before, in the game camera's
	// space (xyz; metres), 1 = known (w) - she is taken as standing still in the world otherwise
	constexpr int kPrevClip0 = 18;
	constexpr int kPrevClip1 = 19;
	constexpr int kPrevClip2 = 20;
	constexpr int kPrevClip3 = 21;
	constexpr int kMotion = 22;
	constexpr int kHerMoved = 23;
	// what touches her (astra_provider_touch: the player's hand on her head), in the game camera's space (xyz; metres), and
	// how far around it she is tested with no depth bias (w; provider::touch_reach; 0: nothing touches her)
	constexpr int kTouch = 24;
	// the game's bloom, before its tonemapper (pretone::bloom_read): x = 1, it is bound for this pass (ASTRABLOOM, a copy of
	// its image) and the effect's dimmed one goes back into the game's; y = scene colour pixels per bloom texel; z, w =
	// its image (texels). The game adds its bloom over the scene colour IN its tonemapper, after her pass: a bright thing
	// behind her glowed through her (Astroneer's blue rings) unless its bloom is dimmed where she covers it.
	constexpr int kBloom = 25;
	// x: how far her picture is a light (0 her body, 1 her star - ring.h kFlagLight - eased between: ease_light): not lit by
	// the game's light, and never darkening what is behind it
	constexpr int kLight = 26;

	struct Values
	{
		float rect[4] = {0, 0, 1, 1};
		float near_m = 0.05f, far_m = 300.0f, flags = 0;
		bool active = false;
		float host_near = 0.1f, host_far = 1.0e7f;
		bool hdr = false, identity = false;
		float warp[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
		float warp_t[3] = {};
		float tan_host = 0.42f, tan_from = 0.42f, aspect = 1.7778f;
		float sun_center[3] = {0, 0, -5}, sun_right[3] = {1, 0, 0}, sun_up[3] = {0, 1, 0}, sun_dir[3] = {0, -1, 0};
		float sun_half = 1.0f, sun_near = 0.0f, sun_n = 512.0f, shadow = 0.0f;
		bool sun = false;
		uint64_t run = 0;
		float depth_scale[2] = {0, 0}; // viewport / depth-buffer size this run (hdr only); (0, 0): not measured
		float jitter[2] = {0, 0}, jitter_prev[2] = {0, 0};
		int jitter_api = 0, jitter_prev_api = 0;
		bool input = false;       // into the upscaler's input (hdr only)
		bool input_depth = false; // ... with the depth it takes copied (input only)
		bool tone_pair = false;   // ... with the picture shown of the pass before's scene (input only)
		bool input_mv = false;    // ... with the motion vectors it takes copied (input only)
		float prev_clip[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
		float mvec_scale[2] = {0, 0};
		bool motion = false, camera_motion = false; // the matrix is known (input only); the game's vectors include its camera's motion
		float her_moved[3] = {0, 0, 0};
		bool her_moved_known = false;
		float touch[3] = {0, 0, 0}, touch_reach = 0.0f;
		bool bloom = false;                          // the game's bloom is bound for this pass (hdr only)
		float bloom_div = 0, bloom_w = 0, bloom_h = 0; // scene pixels per bloom texel; its image
		float light = 0.0f;
	};

	constexpr double kLightMs = 250.0; // from her body to her star and back: at once, her brightness jumped as she turned

	/// `was` moved toward what her picture is now, over kLightMs.
	inline float ease_light(float was, bool light, double passed_ms)
	{
		const float step = float((passed_ms > 0.0 ? passed_ms : 0.0) / kLightMs);
		return light ? (was + step < 1.0f ? was + step : 1.0f) : (was - step > 0.0f ? was - step : 0.0f);
	}

	inline void put(float *out, int texel, float x, float y, float z, float w)
	{
		out[texel * 4 + 0] = x;
		out[texel * 4 + 1] = y;
		out[texel * 4 + 2] = z;
		out[texel * 4 + 3] = w;
	}

	/// Two packings draw the same: every texel but kRun (written for tests; it changes at every run and would make every
	/// run an upload). layer.cpp uploads the texture only when the values changed: at Present on D3D12 ReShade's upload
	/// waits for the GPU, and the values of a frame she is not in stay the same.
	inline bool same_drawing(const float *a, const float *b)
	{
		for (int i = 0; i < kTexels * 4; ++i)
			if (i / 4 != kRun && !(a[i] == b[i]))
				return false;
		return true;
	}

	/// The values into kTexels * 4 floats, as the texture holds them.
	inline void pack(const Values &v, float out[kTexels * 4])
	{
		for (int i = 0; i < kTexels * 4; ++i)
			out[i] = 0.0f;
		put(out, kRect, v.rect[0], v.rect[1], v.rect[2], v.rect[3]);
		put(out, kPlanes, v.near_m, v.far_m, v.flags, v.active ? 1.0f : 0.0f);
		put(out, kHost, v.host_near, v.host_far, v.hdr ? 1.0f : 0.0f, v.identity ? 1.0f : 0.0f);
		for (int r = 0; r < 3; ++r)
			put(out, kWarp0 + r, v.warp[r][0], v.warp[r][1], v.warp[r][2], 0.0f);
		put(out, kWarpT, v.warp_t[0], v.warp_t[1], v.warp_t[2], 0.0f);
		put(out, kWarpTan, v.tan_host, v.tan_from, v.aspect, 0.0f);
		put(out, kSunCenter, v.sun_center[0], v.sun_center[1], v.sun_center[2], v.shadow);
		put(out, kSunRight, v.sun_right[0], v.sun_right[1], v.sun_right[2], 0.0f);
		put(out, kSunUp, v.sun_up[0], v.sun_up[1], v.sun_up[2], 0.0f);
		put(out, kSunDir, v.sun_dir[0], v.sun_dir[1], v.sun_dir[2], 0.0f);
		put(out, kSunParams, v.sun_half, v.sun_near, v.sun_n, v.sun ? 1.0f : 0.0f);
		put(out, kRun, float(v.run & 0xFFFFFF), 0.0f, 0.0f, 0.0f);
		put(out, kDepthScale, v.depth_scale[0], v.depth_scale[1], 0.0f, 0.0f);
		put(out, kJitter, v.jitter[0], v.jitter[1], float(v.jitter_api), 0.0f);
		put(out, kJitterPrev, v.jitter_prev[0], v.jitter_prev[1], float(v.jitter_prev_api), 0.0f);
		put(out, kInput, v.input ? 1.0f : 0.0f, v.input && v.input_depth ? 1.0f : 0.0f, v.input && v.tone_pair ? 1.0f : 0.0f,
			v.input && v.input_mv ? 1.0f : 0.0f);
		const bool motion = v.input && v.motion;
		for (int r = 0; r < 4; ++r)
			put(out, kPrevClip0 + r, v.prev_clip[r][0], v.prev_clip[r][1], v.prev_clip[r][2], v.prev_clip[r][3]);
		put(out, kMotion, v.mvec_scale[0], v.mvec_scale[1], motion ? 1.0f : 0.0f, motion && v.camera_motion ? 1.0f : 0.0f);
		put(out, kHerMoved, v.her_moved[0], v.her_moved[1], v.her_moved[2], motion && v.her_moved_known ? 1.0f : 0.0f);
		put(out, kTouch, v.touch[0], v.touch[1], v.touch[2], v.touch_reach);
		const bool bloom = v.hdr && v.bloom;
		put(out, kBloom, bloom ? 1.0f : 0.0f, bloom ? v.bloom_div : 0.0f, bloom ? v.bloom_w : 0.0f, bloom ? v.bloom_h : 0.0f);
		put(out, kLight, v.light, 0.0f, 0.0f, 0.0f);
	}
}
