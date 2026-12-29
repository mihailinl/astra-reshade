#include "upscaler.h"
#include "guard.h"
#include "log.h"
#include "pretone.h"
#include <windows.h>
#include <d3d12.h>
#include <reshade.hpp>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

namespace
{
	using upscaler_rules::Jitter;
	using upscaler_rules::Keeper;

	// ---- what is read of the SDKs' structures (x64, their public headers as of 2026-12) ---------------------------
	// Streamline 2.x (sl_struct.h, sl_consts.h, sl_core_types.h): every structure starts with sl::BaseStructure
	// { BaseStructure *next; StructType structType (a GUID, 16 bytes); size_t structVersion; } - 32 bytes.
	constexpr size_t kSlBase = 32;
	constexpr size_t kSlGuidAt = 8;
	// sl::Constants: five float4x4 (cameraViewToClip, clipToCameraView, clipToLensClip, clipToPrevClip, prevClipToClip),
	// then float2 jitterOffset ("pixel space jitter offset").
	constexpr size_t kSlJitter = kSlBase + 5 * 64;
	constexpr size_t kSlViewToClip = kSlBase;
	constexpr size_t kSlClipToPrevClip = kSlBase + 3 * 64;
	// sl::ViewportHandle: BaseStructure, then uint32_t value. {171B6435-9B3C-4FC8-9994-FBE52569AAA4} as it lies in memory.
	constexpr uint8_t kSlViewportGuid[16] = {0x35, 0x64, 0x1b, 0x17, 0x3c, 0x9b, 0xc8, 0x4f, 0x99, 0x94, 0xfb, 0xe5, 0x25, 0x69, 0xaa, 0xa4};
	// sl::FrameToken is polymorphic: its first virtual function is `operator uint32_t() const`, the frame's index.
	// FidelityFX API (ffx_api.h, ffx_upscale.h): ffxDispatchDescUpscale { ffxApiHeader header (uint64_t type, pNext);
	// void *commandList; seven FfxApiResource (void *resource, a description of eight uint32_t, uint32_t state: 48
	// bytes); FfxApiFloatCoords2D jitterOffset; ... }.
	constexpr uint64_t kFfxDispatchUpscale = 0x00010001u; // FFX_API_DISPATCH_DESC_TYPE_UPSCALE
	constexpr size_t kFfxCommandList = 16;
	// the seven resources in order: color, depth, motionVectors, exposure, reactive, transparencyAndComposition, output
	constexpr size_t kFfxRes = 48, kFfxColour = 24, kFfxDepth = kFfxColour + kFfxRes, kFfxMv = kFfxDepth + kFfxRes,
					 kFfxOutput = kFfxColour + 6 * kFfxRes;
	constexpr size_t kFfxResState = 8 + 32; // FfxApiResource: void *resource; 32 bytes of description; uint32_t state
	constexpr size_t kFfxJitter = 16 + 8 + 7 * 48;
	// after the jitter: FfxApiFloatCoords2D motionVectorScale; FfxApiDimensions2D renderSize (two uint32_t)
	constexpr size_t kFfxRenderSize = kFfxJitter + 16;
	// XeSS (xess_d3d12.h): xess_d3d12_execute_params_t { ID3D12Resource *pColorTexture, *pVelocityTexture, *pDepthTexture,
	// *pExposureScaleTexture, *pResponsivePixelMaskTexture, *pOutputTexture; float jitterOffsetX, jitterOffsetY,
	// exposureScale; uint32_t resetHistory, inputWidth, inputHeight; xess_coord_t (two uint32_t) inputColorBase,
	// inputMotionVectorBase, inputDepthBase, ... }.
	constexpr size_t kXessColour = 0, kXessVelocity = 8, kXessDepth = 16, kXessOutput = 40;
	constexpr size_t kXessJitter = 6 * 8;
	constexpr size_t kXessInputSize = kXessJitter + 16;
	constexpr size_t kXessColourBase = kXessInputSize + 8;
	constexpr size_t kXessMvBase = kXessColourBase + 8;
	constexpr size_t kXessDepthBase = kXessMvBase + 8;
	// xess_d3d12_init_params_t { xess_2d_t outputResolution (two uint32_t); xess_quality_settings_t qualitySetting (an
	// enum); uint32_t initFlags; ... }.
	constexpr size_t kXessInitOutput = 0;
	constexpr size_t kXessInitQuality = 8;
	constexpr size_t kXessInitFlags = 12;
	// Streamline, the rest of sl::Constants after the jitter: float2 mvecScale, cameraPinholeOffset; float3 cameraPos,
	// Up, Right, Fwd; float cameraNear, Far, FOV, AspectRatio, motionVectorsInvalidValue; then sl::Boolean (a char:
	// 0 false, 1 true, 2 invalid) depthInverted, cameraMotionIncluded, motionVectors3D, reset, orthographicProjection,
	// motionVectorsDilated, motionVectorsJittered.
	constexpr size_t kSlMvecScale = kSlJitter + 8;
	constexpr size_t kSlNear = kSlJitter + 3 * 8 + 4 * 12;
	constexpr size_t kSlDepthInverted = kSlNear + 5 * 4;
	// sl::ResourceTag: BaseStructure; Resource *resource; BufferType type (uint32_t); ResourceLifecycle lifecycle (an
	// enum); Extent extent {top, left, width, height} - 64 bytes, laid out in arrays. {4C6A5AAD-B445-496C-87FF-1AF3845BE653}.
	constexpr size_t kSlTagSize = kSlBase + 8 + 4 + 4 + 16;
	constexpr uint8_t kSlTagGuid[16] = {0xad, 0x5a, 0x6a, 0x4c, 0x45, 0xb4, 0x6c, 0x49, 0x87, 0xff, 0x1a, 0xf3, 0x84, 0x5b, 0xe6, 0x53};
	// sl::Resource: BaseStructure; ResourceType type (a char, 0: a 2D texture); void *native, *memory, *view; uint32_t
	// state (D3D12_RESOURCE_STATES), width, height, nativeFormat, ...
	constexpr size_t kSlResNative = kSlBase + 8;
	constexpr size_t kSlResState = kSlBase + 32;
	constexpr size_t kSlResWidth = kSlBase + 36;
	constexpr size_t kSlResFormat = kSlBase + 44;

	using SetConstantsFn = int (*)(const void *values, const void *frame, const void *viewport);
	using EvaluateFn = int (*)(uint32_t feature, const void *frame, const void **inputs, uint32_t count, void *cmd);
	using FfxDispatchFn = uint32_t (*)(void *context, const void *desc);
	using XessExecuteFn = int (*)(void *context, void *command_list, const void *params);
	using XessInitFn = int (*)(void *context, const void *params);
	using SetTagFn = int (*)(const void *viewport, const void *tags, uint32_t count, void *cmd);
	using SetTagForFrameFn = int (*)(const void *frame, const void *viewport, const void *tags, uint32_t count, void *cmd);

	enum Which
	{
		kSetConstants,
		kEvaluate,
		kFfxDispatch,
		kXessExecute,
		kSetTag,
		kSetTagForFrame,
		kXessInit,
		kImports
	};

	struct Import
	{
		const char *dll, *name;
		void *hook;
		void **slot = nullptr;   // the game executable's import address table entry, while it is ours
		void *original = nullptr; // what it held: the SDK's function (or another hook's), called on
	};

	int hook_set_constants(const void *values, const void *frame, const void *viewport);
	int hook_evaluate(uint32_t feature, const void *frame, const void **inputs, uint32_t count, void *cmd);
	uint32_t hook_ffx_dispatch(void *context, const void *desc);
	int hook_xess_execute(void *context, void *command_list, const void *params);
	int hook_set_tag(const void *viewport, const void *tags, uint32_t count, void *cmd);
	int hook_set_tag_for_frame(const void *frame, const void *viewport, const void *tags, uint32_t count, void *cmd);
	int hook_xess_init(void *context, const void *params);
	void xess_pass(void *command_list, const void *params);
	void ffx_pass(const void *desc);

	Import g_imports[kImports] = {
		{"sl.interposer.dll", "slSetConstants", reinterpret_cast<void *>(&hook_set_constants)},
		{"sl.interposer.dll", "slEvaluateFeature", reinterpret_cast<void *>(&hook_evaluate)},
		{"amd_fidelityfx_loader_dx12.dll", "ffxDispatch", reinterpret_cast<void *>(&hook_ffx_dispatch)},
		{"libxess.dll", "xessD3D12Execute", reinterpret_cast<void *>(&hook_xess_execute)},
		{"sl.interposer.dll", "slSetTag", reinterpret_cast<void *>(&hook_set_tag)},
		{"sl.interposer.dll", "slSetTagForFrame", reinterpret_cast<void *>(&hook_set_tag_for_frame)},
		// only told, never read on: when the game sets XeSS up (a mode or resolution change). Cyberpunk 2077 sets it up
		// before the first Present, before these hooks are in, and an upscaler chosen in its menu takes effect only at the
		// next start (2026-12-08)
		{"libxess.dll", "xessD3D12Init", reinterpret_cast<void *>(&hook_xess_init)},
	};

	std::mutex g_lock; // the keeper, the trace, the status, the tag book
	Keeper g_keep;
	upscaler_rules::TagBook g_tags;
	// a Direct3D 12 command list was created: the game's resources are ID3D12Resource, its command lists answer
	// GetPrivateData (on_init_command_list)
	std::atomic<bool> g_d3d12{false};
	// ours, on every Direct3D 12 command list at its creation: the add-on's reshade::api::command_list of it. The list
	// a game hands its upscaler may be wrapped by ReShade, by Streamline's interposer, or both, in either order; each
	// wrapper passes private data on to the list it wraps, so this finds ReShade's list behind any of them.
	// {7B3E2A91-5C64-4D1F-9E08-A2B4C6D8E0F1}
	const GUID kListGuid = {0x7b3e2a91, 0x5c64, 0x4d1f, {0x9e, 0x08, 0xa2, 0xb4, 0xc6, 0xd8, 0xe0, 0xf1}};
	int g_listVerdict = -1; // the last logged: 1 the evaluated list is known, 0 it is not
	int g_listLines = 0;
	int g_constLines = 0;
	char g_constLast[160] = "";
	std::atomic<bool> g_off{false}; // a read of a game's call faulted: the hooks only call on from then
	bool g_installed = false;
	bool g_seen[kImports] = {};
	unsigned long long g_evaluations = 0;
	char g_status[160] = "upscaler: not hooked";

	// the first events after the hooks went in, logged once: which frame's constants, which evaluated, where the
	// presents fall between them - whether the jitter picked at a present is its frame's
	constexpr int kTraceEvents = 48;
	char g_trace[kTraceEvents * 28] = "";
	int g_traced = 0;

	void trace(const char *fmt, ...)
	{
		if (g_traced >= kTraceEvents)
			return;
		const size_t used = std::strlen(g_trace);
		va_list args;
		va_start(args, fmt);
		std::vsnprintf(g_trace + used, sizeof g_trace - used, fmt, args);
		va_end(args);
		if (++g_traced == kTraceEvents)
			logf("upscaler: the first %d events (S constants, E evaluated, F FidelityFX, X XeSS: frame [jitter]; P present: "
				 "the jitter given to her effect):%s",
				kTraceEvents, g_trace);
	}

	void first_call(Which w, const char *what)
	{
		if (g_seen[w])
			return;
		g_seen[w] = true;
		logf("upscaler: the game calls %s %s", g_imports[w].name, what);
	}

	/// Once per API (under g_lock): whether its evaluations carry the frame's matrices (her motion vectors written), and
	/// again when that changes (at most 8 lines a run), so a log tells which part of a run had them.
	void motion_seen(int api, bool known)
	{
		static int told[4] = {-1, -1, -1, -1};
		static int lines = 0;
		if (api < 0 || api >= 4 || told[api] == static_cast<int>(known) || lines >= 8)
			return;
		told[api] = static_cast<int>(known);
		++lines;
		logf(known ? "upscaler: %s's evaluations carry the matrices of the game's Streamline constants (their jitter is "
					 "its): her motion vectors are written"
				   : "upscaler: %s's evaluations carry no frame matrices (no Streamline constants of its jitter): her motion "
					 "vectors are not written",
			upscaler_rules::api_name(api));
	}

	void fault(const char *what)
	{
		if (!g_off.exchange(true))
			logf("upscaler: reading the game's %s faulted: its jitter is no longer read (the game's calls go on)", what);
	}

	uint32_t frame_index(const void *token)
	{
		using Index = uint32_t (*)(const void *);
		const void *const *vtable = *static_cast<const void *const *const *>(token);
		return reinterpret_cast<Index>(const_cast<void *>(vtable[0]))(token); // clang 21 refuses casting the const away in one step
	}

	float float_at(const void *p, size_t offset)
	{
		float v;
		std::memcpy(&v, static_cast<const uint8_t *>(p) + offset, sizeof v);
		return v;
	}

	uint32_t u32_at(const void *p, size_t offset)
	{
		uint32_t v;
		std::memcpy(&v, static_cast<const uint8_t *>(p) + offset, sizeof v);
		return v;
	}

	// ---- what the game tags for its upscaler: read and logged only, for drawing her before it later ---------------
	// (PRE-TAA-PLAN.md in the lane). Nothing here changes a call: the tags go on to Streamline as they came.
	constexpr uint32_t kTagsAtOnce = 16;

	struct TagRead
	{
		upscaler_rules::Tag tag[kTagsAtOnce];
		uint32_t n = 0;
		bool foreign = false; // a structure that is no sl::ResourceTag (a newer SDK's layout): not read
	};

	/// One sl::ResourceTag at `t`. Under a guard: a pointer of the game's that faults ends the reading, not the game.
	void read_tag(const uint8_t *t, TagRead &out)
	{
		if (std::memcmp(t + kSlGuidAt, kSlTagGuid, sizeof kSlTagGuid) != 0)
		{
			out.foreign = true;
			return;
		}
		upscaler_rules::Tag g;
		g.type = u32_at(t, kSlBase + 8);
		g.lifecycle = u32_at(t, kSlBase + 12);
		g.ey = u32_at(t, kSlBase + 16);
		g.ex = u32_at(t, kSlBase + 20);
		g.ew = u32_at(t, kSlBase + 24);
		g.eh = u32_at(t, kSlBase + 28);
		const uint8_t *res = nullptr;
		std::memcpy(&res, t + kSlBase, sizeof res);
		if (res != nullptr)
		{
			void *native = nullptr;
			std::memcpy(&native, res + kSlResNative, sizeof native);
			g.native = uint64_t(uintptr_t(native));
			g.state = u32_at(res, kSlResState);
			g.width = u32_at(res, kSlResWidth);
			g.height = u32_at(res, kSlResWidth + 4);
			g.format = u32_at(res, kSlResFormat);
			// the game need not fill size and format in Direct3D 12: the resource itself says them
			if (native != nullptr && g_d3d12.load() && res[kSlBase] == 0)
			{
				const D3D12_RESOURCE_DESC d = static_cast<ID3D12Resource *>(native)->GetDesc();
				g.width = uint32_t(d.Width);
				g.height = d.Height;
				g.format = uint32_t(d.Format);
			}
		}
		if (out.n < kTagsAtOnce)
			out.tag[out.n++] = g;
	}

	const char *lifecycle_name(uint32_t l)
	{
		return l == 0 ? "valid only now" : l == 1 ? "valid until present" : l == 2 ? "valid until evaluated" : "lifecycle ?";
	}

	bool g_loggedForeign = false;
	// the newest input colour tagged (Streamline's buffer type 3): what her pass before the upscaler draws into; the newest
	// depth (type 0): what she is tested against there; the newest motion vectors (type 1): hers are written into them
	upscaler_rules::Tag g_colour, g_depthTag, g_mvTag;

	void log_tags(const TagRead &r, const char *via)
	{
		std::lock_guard<std::mutex> hold(g_lock);
		for (uint32_t i = 0; i < r.n; ++i)
		{
			const upscaler_rules::Tag &t = r.tag[i];
			if (t.type == 3)
				g_colour = t;
			else if (t.type == 0)
				g_depthTag = t;
			else if (t.type == 1)
				g_mvTag = t;
			int resources = 0;
			if (!g_tags.seen(t, &resources))
				continue;
			char extent[64] = "";
			if (t.ew != 0 && t.eh != 0)
				std::snprintf(extent, sizeof extent, ", extent %ux%u at %u,%u", t.ew, t.eh, t.ex, t.ey);
			logf("upscaler: tag by %s: %u %s %ux%u, DXGI format %u, state 0x%x, %s%s (%d resource%s so far as this type)", via, t.type,
				upscaler_rules::buffer_name(t.type), t.width, t.height, t.format, t.state, lifecycle_name(t.lifecycle), extent, resources,
				resources == 1 ? "" : "s");
		}
		if (r.foreign && !g_loggedForeign)
		{
			g_loggedForeign = true;
			logf("upscaler: a tag by %s is no sl::ResourceTag of the layout this add-on reads (a newer Streamline?): not read", via);
		}
	}

	/// The tags of one slSetTag / slSetTagForFrame call, read and logged.
	void tags_seen(const void *tags, uint32_t count, Which w, const char *via)
	{
		if (g_off || tags == nullptr || count == 0)
			return;
		TagRead r;
		struct
		{
			const void *tags;
			uint32_t count;
			TagRead *r;
		} a{tags, count, &r};
		if (!guard::run(via, [&a] {
				for (uint32_t i = 0; i < a.count && i < kTagsAtOnce; ++i)
					read_tag(static_cast<const uint8_t *>(a.tags) + i * kSlTagSize, *a.r);
			}))
		{
			fault(via);
			return;
		}
		{
			std::lock_guard<std::mutex> hold(g_lock);
			char what[48];
			std::snprintf(what, sizeof what, "(%u tag%s)", count, count == 1 ? "" : "s");
			first_call(w, what);
		}
		log_tags(r, via);
	}

	int hook_set_tag(const void *viewport, const void *tags, uint32_t count, void *cmd)
	{
		tags_seen(tags, count, kSetTag, "slSetTag");
		return reinterpret_cast<SetTagFn>(g_imports[kSetTag].original)(viewport, tags, count, cmd);
	}

	int hook_set_tag_for_frame(const void *frame, const void *viewport, const void *tags, uint32_t count, void *cmd)
	{
		tags_seen(tags, count, kSetTagForFrame, "slSetTagForFrame");
		return reinterpret_cast<SetTagForFrameFn>(g_imports[kSetTagForFrame].original)(frame, viewport, tags, count, cmd);
	}

	/// The frame constants beside the jitter that drawing her into the frame needs (her motion vectors, her depth),
	/// logged at the first call and whenever one changes (`reset`, a camera cut, is left out: it changes on its own).
	void log_constants(const void *values)
	{
		struct
		{
			const void *values;
			float mx, my, nearz, farz, fov;
			uint8_t b[7];
		} r{values, 0, 0, 0, 0, 0, {}};
		if (!guard::run("upscaler: slSetConstants (the rest)", [&r] {
				r.mx = float_at(r.values, kSlMvecScale);
				r.my = float_at(r.values, kSlMvecScale + 4);
				r.nearz = float_at(r.values, kSlNear);
				r.farz = float_at(r.values, kSlNear + 4);
				r.fov = float_at(r.values, kSlNear + 8);
				std::memcpy(r.b, static_cast<const uint8_t *>(r.values) + kSlDepthInverted, sizeof r.b);
			}))
			return;
		auto yn = [](uint8_t b) { return b == 0 ? "no" : b == 1 ? "yes" : "?"; };
		char line[160];
		std::snprintf(line, sizeof line, "mvecScale %.5f %.5f, depth inverted %s, camera motion in the vectors %s, 3D vectors %s, dilated %s, jittered %s",
			r.mx, r.my, yn(r.b[0]), yn(r.b[1]), yn(r.b[2]), yn(r.b[5]), yn(r.b[6]));
		std::lock_guard<std::mutex> hold(g_lock);
		if (g_constLines >= 8 || std::strcmp(line, g_constLast) == 0)
			return;
		++g_constLines;
		std::memcpy(g_constLast, line, sizeof line);
		logf("upscaler: frame constants: %s; near %.3f far %.1f fov %.3f", line, r.nearz, r.farz, r.fov);
	}

	/// The first frame's matrices, once: what her motion vectors are made with (matrix_order's verdict, the projection
	/// and the clip-to-previous-clip as the game stored them) - and again whenever the verdict changes.
	int g_orderLogged = 2; // none yet
	void log_matrices(const float to_clip[4][4], const float to_prev[4][4], const upscaler_rules::Motion &m)
	{
		const int order = upscaler_rules::matrix_order(to_clip);
		{
			std::lock_guard<std::mutex> hold(g_lock);
			if (order == g_orderLogged)
				return;
			g_orderLogged = order;
		}
		auto rows = [](const float a[4][4], char *out, size_t n) {
			std::snprintf(out, n, "[%.4g %.4g %.4g %.4g | %.4g %.4g %.4g %.4g | %.4g %.4g %.4g %.4g | %.4g %.4g %.4g %.4g]", a[0][0], a[0][1], a[0][2],
				a[0][3], a[1][0], a[1][1], a[1][2], a[1][3], a[2][0], a[2][1], a[2][2], a[2][3], a[3][0], a[3][1], a[3][2], a[3][3]);
		};
		char p[256], q[256];
		rows(to_clip, p, sizeof p);
		rows(to_prev, q, sizeof q);
		logf("upscaler: frame matrices %s (view to clip %s, clip to previous clip %s): her motion vectors %s",
			order > 0 ? "row vector times matrix" : order < 0 ? "matrix times column vector" : "of no order told", p, q,
			m.known ? "can be made" : "are not made (the order or a value is not usable)");
	}

	/// The command list the game evaluates its upscaler on: is it one of ReShade's this add-on can draw her pass on
	/// (kListGuid)? Logged at the first evaluation and whenever the answer changes. Returns ReShade's list, or null.
	reshade::api::command_list *check_list(void *cmd)
	{
		if (!g_d3d12.load() || cmd == nullptr)
			return nullptr;
		struct
		{
			void *cmd;
			void *found;
			HRESULT hr;
		} r{cmd, nullptr, E_FAIL};
		if (!guard::run("upscaler: the evaluated command list", [&r] {
				UINT size = sizeof r.found;
				r.hr = static_cast<ID3D12Object *>(r.cmd)->GetPrivateData(kListGuid, &size, &r.found);
			}))
			return nullptr;
		const int verdict = SUCCEEDED(r.hr) && r.found != nullptr ? 1 : 0;
		auto *const list = verdict ? static_cast<reshade::api::command_list *>(r.found) : nullptr;
		std::lock_guard<std::mutex> hold(g_lock);
		if (verdict == g_listVerdict || g_listLines >= 8)
			return list;
		g_listVerdict = verdict;
		++g_listLines;
		if (verdict)
			logf("upscaler: the game evaluates its upscaler on a command list this add-on knows (ReShade's %p, the game's %p): her pass "
				 "can be drawn there",
				r.found, r.cmd);
		else
			logf("upscaler: the game evaluates its upscaler on a command list this add-on does not know (%p, GetPrivateData 0x%08lx)", r.cmd,
				(unsigned long)r.hr);
		return list;
	}

	void on_init_command_list(reshade::api::command_list *cmd)
	{
		if (cmd->get_device()->get_api() != reshade::api::device_api::d3d12)
			return;
		g_d3d12 = true;
		auto *native = reinterpret_cast<ID3D12GraphicsCommandList *>(cmd->get_native());
		if (native != nullptr)
			native->SetPrivateData(kListGuid, sizeof cmd, &cmd);
	}

	/// Her pass runs inside the game's call of its upscaler: the newest matrices are this picture's there, and only there.
	thread_local bool t_evaluating = false;
	struct Evaluating
	{
		Evaluating() { t_evaluating = true; }
		~Evaluating() { t_evaluating = false; }
	};

	int hook_set_constants(const void *values, const void *frame, const void *viewport)
	{
		if (!g_off && values != nullptr && frame != nullptr)
		{
			struct
			{
				const void *values, *frame, *viewport;
				float x, y;
				uint32_t index, vp;
				float to_clip[4][4], to_prev[4][4], mvec[2];
				uint8_t b[7];
			} r{values, frame, viewport, 0.0f, 0.0f, 0, upscaler_rules::kAnyViewport, {}, {}, {}, {}};
			if (guard::run("upscaler: slSetConstants", [&r] {
					r.x = float_at(r.values, kSlJitter);
					r.y = float_at(r.values, kSlJitter + 4);
					const uint8_t *v = static_cast<const uint8_t *>(r.values);
					std::memcpy(r.to_clip, v + kSlViewToClip, sizeof r.to_clip);
					std::memcpy(r.to_prev, v + kSlClipToPrevClip, sizeof r.to_prev);
					std::memcpy(r.mvec, v + kSlMvecScale, sizeof r.mvec);
					std::memcpy(r.b, v + kSlDepthInverted, sizeof r.b);
					r.index = frame_index(r.frame);
					if (r.viewport != nullptr)
						std::memcpy(&r.vp, static_cast<const uint8_t *>(r.viewport) + kSlBase, sizeof r.vp);
				}))
			{
				const upscaler_rules::Motion motion = upscaler_rules::motion_from(r.to_clip, r.to_prev, r.mvec, r.b[1], r.b[6]);
				log_matrices(r.to_clip, r.to_prev, motion);
				std::lock_guard<std::mutex> hold(g_lock);
				g_keep.constants(r.vp, r.index, r.x, r.y, motion);
				char what[96];
				std::snprintf(what, sizeof what, "(viewport %u, frame %u, jitter %.3f %.3f)", r.vp, r.index, r.x, r.y);
				first_call(kSetConstants, what);
				trace(" S%u[%.2f,%.2f]", r.index, r.x, r.y);
			}
			else
				fault("slSetConstants");
			if (!g_off)
				log_constants(values);
		}
		return reinterpret_cast<SetConstantsFn>(g_imports[kSetConstants].original)(values, frame, viewport);
	}

	int hook_evaluate(uint32_t feature, const void *frame, const void **inputs, uint32_t count, void *cmd)
	{
		if (!g_off && frame != nullptr)
		{
			struct
			{
				const void *frame;
				const void **inputs;
				uint32_t count, index, vp;
				TagRead *tags;
				uint32_t kinds[8]; // the inputs' structure types (their GUIDs' first 32 bits), for the first call's line
			} r{frame, inputs, count, 0, upscaler_rules::kAnyViewport, nullptr, {}};
			TagRead local; // tags handed with the evaluation itself
			r.tags = &local;
			if (guard::run("upscaler: slEvaluateFeature", [&r] {
					r.index = frame_index(r.frame);
					for (uint32_t i = 0; r.inputs != nullptr && i < r.count; ++i)
					{
						const uint8_t *s = static_cast<const uint8_t *>(r.inputs[i]);
						if (s == nullptr)
							continue;
						if (i < 8)
							r.kinds[i] = u32_at(s, kSlGuidAt);
						if (std::memcmp(s + kSlGuidAt, kSlViewportGuid, sizeof kSlViewportGuid) == 0)
							std::memcpy(&r.vp, s + kSlBase, sizeof r.vp);
						else if (std::memcmp(s + kSlGuidAt, kSlTagGuid, sizeof kSlTagGuid) == 0)
							read_tag(s, *r.tags);
					}
				}))
			{
				{
					std::lock_guard<std::mutex> hold(g_lock);
					const bool known = g_keep.evaluated(r.vp, r.index) || (r.vp != upscaler_rules::kAnyViewport && g_keep.evaluated(upscaler_rules::kAnyViewport, r.index));
					g_evaluations += known ? 1 : 0;
					char what[200];
					int used = std::snprintf(what, sizeof what, "(feature %u, viewport %u, frame %u%s; %u input%s:", feature, r.vp, r.index,
						known ? "" : ": no constants for it", count, count == 1 ? "" : "s");
					for (uint32_t i = 0; i < count && i < 8 && used > 0 && size_t(used) + 12 < sizeof what; ++i)
						used += std::snprintf(what + used, sizeof what - size_t(used), " %08x", r.kinds[i]);
					if (used > 0 && size_t(used) + 2 < sizeof what)
						std::snprintf(what + used, sizeof what - size_t(used), ")");
					first_call(kEvaluate, what);
					trace(" E%u%s", r.index, known ? "" : "?");
				}
				log_tags(local, "slEvaluateFeature");
				// her pass into the input colour, before the upscaler runs ([tone] Path=upscaler; pretone decides)
				if (reshade::api::command_list *list = check_list(cmd))
				{
					upscaler_rules::Tag colour, depth, mv;
					{
						std::lock_guard<std::mutex> hold(g_lock);
						colour = g_colour;
						depth = g_depthTag;
						mv = g_mvTag;
					}
					pretone::upscaler_seen();
					// an image off the resource's corner is not drawn into (pretone draws at the corner), nor tested against,
					// nor written her motion into
					if (colour.native != 0 && colour.ex == 0 && colour.ey == 0)
					{
						auto tagged = [](const upscaler_rules::Tag &t) {
							pretone::Tagged x;
							if (t.native != 0 && t.ex == 0 && t.ey == 0)
								x.native = t.native, x.state = t.state, x.w = t.ew, x.h = t.eh;
							return x;
						};
						const Evaluating now;
						pretone::at_upscaler(list, tagged(colour), tagged(depth), tagged(mv));
					}
				}
			}
			else
				fault("slEvaluateFeature");
		}
		return reinterpret_cast<EvaluateFn>(g_imports[kEvaluate].original)(feature, frame, inputs, count, cmd);
	}

	uint32_t hook_ffx_dispatch(void *context, const void *desc)
	{
		if (!g_off && desc != nullptr)
		{
			struct
			{
				const void *desc;
				uint64_t type;
				float x, y;
			} r{desc, 0, 0.0f, 0.0f};
			if (guard::run("upscaler: ffxDispatch", [&r] {
					std::memcpy(&r.type, r.desc, sizeof r.type);
					if (r.type == kFfxDispatchUpscale)
					{
						r.x = float_at(r.desc, kFfxJitter);
						r.y = float_at(r.desc, kFfxJitter + 4);
					}
				}))
			{
				if (r.type == kFfxDispatchUpscale)
				{
					{
						std::lock_guard<std::mutex> hold(g_lock);
						motion_seen(upscaler_rules::kFidelityFx, g_keep.evaluated_with(upscaler_rules::kFidelityFx, r.x, r.y));
						++g_evaluations;
						char what[64];
						std::snprintf(what, sizeof what, "to upscale (jitter %.3f %.3f)", r.x, r.y);
						first_call(kFfxDispatch, what);
						trace(" F[%.2f,%.2f]", r.x, r.y);
					}
					ffx_pass(desc);
				}
			}
			else
				fault("ffxDispatch");
		}
		return reinterpret_cast<FfxDispatchFn>(g_imports[kFfxDispatch].original)(context, desc);
	}

	int hook_xess_execute(void *context, void *command_list, const void *params)
	{
		if (!g_off && params != nullptr)
		{
			struct
			{
				const void *params;
				float x, y;
			} r{params, 0.0f, 0.0f};
			if (guard::run("upscaler: xessD3D12Execute", [&r] {
					r.x = float_at(r.params, kXessJitter);
					r.y = float_at(r.params, kXessJitter + 4);
				}))
			{
				{
					std::lock_guard<std::mutex> hold(g_lock);
					motion_seen(upscaler_rules::kXess, g_keep.evaluated_with(upscaler_rules::kXess, r.x, r.y));
					++g_evaluations;
					char what[64];
					std::snprintf(what, sizeof what, "(jitter %.3f %.3f)", r.x, r.y);
					first_call(kXessExecute, what);
					trace(" X[%.2f,%.2f]", r.x, r.y);
				}
				xess_pass(command_list, params);
			}
			else
				fault("xessD3D12Execute");
		}
		return reinterpret_cast<XessExecuteFn>(g_imports[kXessExecute].original)(context, command_list, params);
	}

	// ---- her pass before XeSS or FidelityFX ([tone] Path=upscaler) -------------------------------------------------
	// As at slEvaluateFeature, from the upscaler's own call: its input colour, motion vectors and depth (and the states
	// they are in) read off its params, her pass drawn on the command list it is recorded on. XeSS's params do not say the
	// states: each is the one the game's last barrier put that texture in for reading (upscaler_rules::read_state),
	// watched for the textures XeSS was last given. FidelityFX's params say them.
	struct Watched
	{
		std::atomic<uint64_t> handle{0};
		std::atomic<uint32_t> state{0};
	};
	enum Input
	{
		kInColour,
		kInMv,
		kInDepth,
		kInputs
	};
	Watched g_xessIn[kInputs];

	void on_barrier(reshade::api::command_list *, uint32_t count, const reshade::api::resource *resources, const reshade::api::resource_usage *,
		const reshade::api::resource_usage *new_states)
	{
		if (g_xessIn[kInColour].handle.load(std::memory_order_relaxed) == 0)
			return; // no XeSS: one load per barrier call
		for (uint32_t i = 0; i < count; ++i)
		{
			const uint64_t h = resources[i].handle;
			const uint32_t s = uint32_t(new_states[i]);
			if (h == 0 || !upscaler_rules::read_state(s))
				continue;
			for (Watched &w : g_xessIn)
				if (w.handle.load(std::memory_order_relaxed) == h)
					w.state.store(s, std::memory_order_relaxed);
		}
	}

	/// The texture XeSS is given as `which` this frame: watched from now on (another one than before: its state is not
	/// known until a barrier of the game's says it). Returns its state, 0: not known yet.
	uint32_t watch(Input which, uint64_t handle)
	{
		Watched &w = g_xessIn[which];
		if (w.handle.exchange(handle, std::memory_order_relaxed) != handle)
			w.state.store(0, std::memory_order_relaxed);
		return w.state.load(std::memory_order_relaxed);
	}

	/// An upscaler's inputs as its call names them, their textures' sizes asked of the textures themselves.
	struct Given
	{
		ID3D12Resource *tex[kInputs] = {};
		ID3D12Resource *output = nullptr;
		upscaler_rules::Inputs x;
		uint32_t colour_format = 0;
	};

	/// Under a guard (the caller's): the sizes of `in`'s textures, from their D3D12 descriptions.
	void describe(Given &in)
	{
		auto size = [](ID3D12Resource *t, uint32_t &w, uint32_t &h) {
			if (t == nullptr)
				return;
			const D3D12_RESOURCE_DESC d = t->GetDesc();
			w = uint32_t(d.Width), h = d.Height;
		};
		size(in.tex[kInColour], in.x.colour_w, in.x.colour_h);
		size(in.tex[kInMv], in.x.mv_w, in.x.mv_h);
		size(in.tex[kInDepth], in.x.depth_w, in.x.depth_h);
		size(in.output, in.x.out_w, in.x.out_h);
		if (in.tex[kInColour] != nullptr)
			in.colour_format = uint32_t(in.tex[kInColour]->GetDesc().Format);
	}

	/// What was logged of one upscaler's pass, once each.
	struct PassLog
	{
		const char *api;
		bool inputs = false, refused = false, states = false;
	};
	PassLog g_xessLog{"XeSS"}, g_ffxLog{"FidelityFX"};

	/// Which of `in` her pass uses, logged the first time. False: none (she is drawn at presentation).
	upscaler_rules::InputUse uses(const Given &in, PassLog &log)
	{
		const upscaler_rules::InputUse use = upscaler_rules::use_inputs(in.x);
		if (!log.inputs)
		{
			log.inputs = true;
			logf("upscaler: %s's inputs: colour %ux%u of a %ux%u texture (format %u), motion vectors %ux%u%s, depth %ux%u%s, output %ux%u", log.api,
				in.x.in_w, in.x.in_h, in.x.colour_w, in.x.colour_h, in.colour_format, in.x.mv_w, in.x.mv_h, use.mv ? "" : " (not written into)",
				in.x.depth_w, in.x.depth_h, use.depth ? "" : " (not tested against)", in.x.out_w, in.x.out_h);
		}
		if (!use.colour && !log.refused)
		{
			log.refused = true;
			logf("upscaler: her pass is not drawn before %s: %s", log.api, use.why);
		}
		return use;
	}

	/// The upscaler is about to run on `command_list`: her pass into its input colour (pretone decides whether it is drawn:
	/// [tone] Path=upscaler). `state`: each input's state, 0 not known.
	void pass_before(void *command_list, const Given &in, const upscaler_rules::InputUse &use, const uint32_t (&state)[kInputs], PassLog &log)
	{
		reshade::api::command_list *list = check_list(command_list);
		if (list == nullptr)
			return;
		pretone::upscaler_seen();
		// an input whose state is not known: at presentation this frame (a depth left out would fall back to ReShade's
		// pick, an empty one under XeSS in Cyberpunk 2077 2.x, 2026-12-08)
		if (state[kInColour] == 0 || (use.mv && state[kInMv] == 0) || (use.depth && state[kInDepth] == 0))
			return;
		if (!log.states)
		{
			log.states = true;
			logf("upscaler: %s's inputs are taken out of and put back in the states colour 0x%x, motion vectors 0x%x, depth 0x%x", log.api,
				state[kInColour], state[kInMv], state[kInDepth]);
		}
		auto tagged = [&in, &state](Input i, bool used) {
			pretone::Tagged t;
			if (used && in.tex[i] != nullptr)
				t.native = uint64_t(uintptr_t(in.tex[i])), t.state = state[i], t.w = in.x.in_w, t.h = in.x.in_h;
			return t;
		};
		const Evaluating now;
		pretone::at_upscaler(list, tagged(kInColour, true), tagged(kInDepth, use.depth), tagged(kInMv, use.mv));
	}

	/// xessD3D12Execute is about to run: its inputs read (under a guard: a fault stops the reads, not the game), their
	/// states watched, her pass before it.
	void xess_pass(void *command_list, const void *params)
	{
		struct
		{
			const void *params;
			Given in;
		} r{params, {}};
		if (!guard::run("upscaler: xessD3D12Execute's inputs", [&r] {
				const auto *p = static_cast<const uint8_t *>(r.params);
				std::memcpy(&r.in.tex[kInColour], p + kXessColour, sizeof(void *));
				std::memcpy(&r.in.tex[kInMv], p + kXessVelocity, sizeof(void *));
				std::memcpy(&r.in.tex[kInDepth], p + kXessDepth, sizeof(void *));
				std::memcpy(&r.in.output, p + kXessOutput, sizeof(void *));
				r.in.x.in_w = u32_at(p, kXessInputSize);
				r.in.x.in_h = u32_at(p, kXessInputSize + 4);
				std::memcpy(r.in.x.colour_base, p + kXessColourBase, sizeof r.in.x.colour_base);
				std::memcpy(r.in.x.mv_base, p + kXessMvBase, sizeof r.in.x.mv_base);
				std::memcpy(r.in.x.depth_base, p + kXessDepthBase, sizeof r.in.x.depth_base);
				describe(r.in);
			}))
		{
			fault("xessD3D12Execute's inputs");
			return;
		}
		const upscaler_rules::InputUse use = uses(r.in, g_xessLog);
		if (!use.colour)
			return;
		uint32_t state[kInputs] = {};
		state[kInColour] = watch(kInColour, uint64_t(uintptr_t(r.in.tex[kInColour])));
		if (use.mv)
			state[kInMv] = watch(kInMv, uint64_t(uintptr_t(r.in.tex[kInMv])));
		if (use.depth)
			state[kInDepth] = watch(kInDepth, uint64_t(uintptr_t(r.in.tex[kInDepth])));
		pass_before(command_list, r.in, use, state, g_xessLog);
	}

	/// ffxDispatch is about to upscale (FSR 3.1 / 4 through AMD's loader): its inputs and their states read off
	/// ffxDispatchDescUpscale (under a guard), her pass before it. Not seen live yet: Cyberpunk 2077 offers FSR 3/4 on AMD
	/// cards only (2026-12-08).
	void ffx_pass(const void *desc)
	{
		struct
		{
			const void *desc;
			void *command_list;
			Given in;
			uint32_t ffx_state[kInputs];
		} r{desc, nullptr, {}, {}};
		if (!guard::run("upscaler: ffxDispatch's inputs", [&r] {
				const auto *p = static_cast<const uint8_t *>(r.desc);
				std::memcpy(&r.command_list, p + kFfxCommandList, sizeof(void *));
				const size_t at[kInputs] = {kFfxColour, kFfxMv, kFfxDepth};
				for (int i = 0; i < kInputs; ++i)
				{
					std::memcpy(&r.in.tex[i], p + at[i], sizeof(void *));
					r.ffx_state[i] = u32_at(p, at[i] + kFfxResState);
				}
				std::memcpy(&r.in.output, p + kFfxOutput, sizeof(void *));
				r.in.x.in_w = u32_at(p, kFfxRenderSize);
				r.in.x.in_h = u32_at(p, kFfxRenderSize + 4);
				describe(r.in);
			}))
		{
			fault("ffxDispatch's inputs");
			return;
		}
		const upscaler_rules::InputUse use = uses(r.in, g_ffxLog);
		if (!use.colour)
			return;
		uint32_t state[kInputs];
		for (int i = 0; i < kInputs; ++i)
			state[i] = upscaler_rules::d3d12_state_of_ffx(r.ffx_state[i]);
		pass_before(r.command_list, r.in, use, state, g_ffxLog);
	}

	/// Every XeSS set-up the game makes (a mode or a resolution change: rare), logged with what it asked for.
	int hook_xess_init(void *context, const void *params)
	{
		if (!g_off && params != nullptr)
		{
			struct
			{
				const void *params;
				uint32_t w, h, quality, flags;
			} r{params, 0, 0, 0, 0};
			if (guard::run("upscaler: xessD3D12Init", [&r] {
					const auto *p = static_cast<const uint8_t *>(r.params);
					std::memcpy(&r.w, p + kXessInitOutput, 4);
					std::memcpy(&r.h, p + kXessInitOutput + 4, 4);
					std::memcpy(&r.quality, p + kXessInitQuality, 4);
					std::memcpy(&r.flags, p + kXessInitFlags, 4);
				}))
				logf("upscaler: the game sets XeSS up: output %ux%u, quality %u, flags 0x%x", r.w, r.h, r.quality, r.flags);
			else
				fault("xessD3D12Init");
		}
		return reinterpret_cast<XessInitFn>(g_imports[kXessInit].original)(context, params);
	}

	/// The game executable's import address table entry of `im`, by name (an import by ordinal, or a table bound
	/// without its names, is not found).
	void **find_slot(const Import &im)
	{
		uint8_t *const base = reinterpret_cast<uint8_t *>(GetModuleHandleW(nullptr));
		if (base == nullptr)
			return nullptr;
		const auto *dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
		if (dos->e_magic != IMAGE_DOS_SIGNATURE)
			return nullptr;
		const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(base + dos->e_lfanew);
		if (nt->Signature != IMAGE_NT_SIGNATURE)
			return nullptr;
		const IMAGE_DATA_DIRECTORY &dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
		if (dir.VirtualAddress == 0)
			return nullptr;
		for (const auto *d = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR *>(base + dir.VirtualAddress); d->Name != 0; ++d)
		{
			if (_stricmp(reinterpret_cast<const char *>(base + d->Name), im.dll) != 0 || d->OriginalFirstThunk == 0)
				continue;
			const auto *names = reinterpret_cast<const IMAGE_THUNK_DATA *>(base + d->OriginalFirstThunk);
			auto *iat = reinterpret_cast<IMAGE_THUNK_DATA *>(base + d->FirstThunk);
			for (; names->u1.AddressOfData != 0; ++names, ++iat)
			{
				if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal))
					continue;
				const auto *by_name = reinterpret_cast<const IMAGE_IMPORT_BY_NAME *>(base + names->u1.AddressOfData);
				if (std::strcmp(reinterpret_cast<const char *>(by_name->Name), im.name) == 0)
					return reinterpret_cast<void **>(&iat->u1.Function);
			}
		}
		return nullptr;
	}

	bool write_slot(void **slot, void *want, void *expect)
	{
		DWORD old = 0;
		if (!VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &old))
			return false;
		const bool swapped = InterlockedCompareExchangePointer(slot, want, expect) == expect;
		VirtualProtect(slot, sizeof(void *), old, &old);
		return swapped;
	}
}

namespace upscaler
{
	void register_events()
	{
		reshade::register_event<reshade::addon_event::init_command_list>(on_init_command_list);
		reshade::register_event<reshade::addon_event::barrier>(on_barrier);
	}

	void install()
	{
		if (g_installed)
			return;
		g_installed = true;
		std::string hooked;
		for (Import &im : g_imports)
		{
			void **slot = find_slot(im);
			if (slot == nullptr)
				continue;
			im.original = *slot; // before the entry is ours: a game thread may call through it at once
			if (im.original == nullptr || !write_slot(slot, im.hook, im.original))
			{
				logf("upscaler: could not take the game's import of %s", im.name);
				continue;
			}
			im.slot = slot;
			hooked += hooked.empty() ? "" : ", ";
			hooked += im.name;
		}
		logf("upscaler: %s", hooked.empty() ? "the game imports none of slSetConstants, ffxDispatch, xessD3D12Execute: no jitter is known"
										   : ("hooked the game's imports of " + hooked).c_str());
		std::lock_guard<std::mutex> hold(g_lock);
		std::snprintf(g_status, sizeof g_status, "upscaler: %s", hooked.empty() ? "none imported" : "hooked, no evaluation yet");
	}

	void uninstall()
	{
		for (Import &im : g_imports)
		{
			if (im.slot == nullptr)
				continue;
			if (!write_slot(im.slot, im.original, im.hook))
				logf("upscaler: the game's import of %s was taken over after ours: left as it is", im.name);
			im.slot = nullptr;
		}
		g_installed = false;
	}

	upscaler_rules::Motion motion()
	{
		std::lock_guard<std::mutex> hold(g_lock);
		return g_keep.motion();
	}

	upscaler_rules::Motion motion_now()
	{
		std::lock_guard<std::mutex> hold(g_lock);
		return t_evaluating ? g_keep.motion_now() : upscaler_rules::Motion();
	}

	upscaler_rules::Motion motion_shown()
	{
		std::lock_guard<std::mutex> hold(g_lock);
		return g_keep.motion_shown();
	}

	Jitter at_present(Jitter *previous)
	{
		std::lock_guard<std::mutex> hold(g_lock);
		const Jitter j = g_keep.present(previous);
		if (g_installed && g_traced < kTraceEvents && (g_seen[kSetConstants] || g_seen[kFfxDispatch] || g_seen[kXessExecute]))
			trace(" P[%.2f,%.2f]", j.x, j.y);
		if (g_installed)
			std::snprintf(g_status, sizeof g_status, "upscaler: %s%s, jitter %.3f %.3f, %llu evaluations", upscaler_rules::api_name(j.api),
				g_off ? " (reads stopped after a fault)" : "", j.x, j.y, g_evaluations);
		return j;
	}

	void retrace()
	{
		std::lock_guard<std::mutex> hold(g_lock);
		g_trace[0] = 0;
		g_traced = 0;
	}

	const char *status()
	{
		return g_status; // (a line being rewritten may tear for one frame of the overlay: it is only shown)
	}
}
