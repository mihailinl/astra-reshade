#include "upscaler.h"
#include "guard.h"
#include "log.h"
#include <windows.h>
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
	// sl::ViewportHandle: BaseStructure, then uint32_t value. {171B6435-9B3C-4FC8-9994-FBE52569AAA4} as it lies in memory.
	constexpr uint8_t kSlViewportGuid[16] = {0x35, 0x64, 0x1b, 0x17, 0x3c, 0x9b, 0xc8, 0x4f, 0x99, 0x94, 0xfb, 0xe5, 0x25, 0x69, 0xaa, 0xa4};
	// sl::FrameToken is polymorphic: its first virtual function is `operator uint32_t() const`, the frame's index.
	// FidelityFX API (ffx_api.h, ffx_upscale.h): ffxDispatchDescUpscale { ffxApiHeader header (uint64_t type, pNext);
	// void *commandList; seven FfxApiResource (void *resource, a description of eight uint32_t, uint32_t state: 48
	// bytes); FfxApiFloatCoords2D jitterOffset; ... }.
	constexpr uint64_t kFfxDispatchUpscale = 0x00010001u; // FFX_API_DISPATCH_DESC_TYPE_UPSCALE
	constexpr size_t kFfxJitter = 16 + 8 + 7 * 48;
	// XeSS (xess_d3d12.h): xess_d3d12_execute_params_t { six ID3D12Resource *; float jitterOffsetX, jitterOffsetY; ... }.
	constexpr size_t kXessJitter = 6 * 8;

	using SetConstantsFn = int (*)(const void *values, const void *frame, const void *viewport);
	using EvaluateFn = int (*)(uint32_t feature, const void *frame, const void **inputs, uint32_t count, void *cmd);
	using FfxDispatchFn = uint32_t (*)(void *context, const void *desc);
	using XessExecuteFn = int (*)(void *context, void *command_list, const void *params);

	enum Which
	{
		kSetConstants,
		kEvaluate,
		kFfxDispatch,
		kXessExecute,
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

	Import g_imports[kImports] = {
		{"sl.interposer.dll", "slSetConstants", reinterpret_cast<void *>(&hook_set_constants)},
		{"sl.interposer.dll", "slEvaluateFeature", reinterpret_cast<void *>(&hook_evaluate)},
		{"amd_fidelityfx_loader_dx12.dll", "ffxDispatch", reinterpret_cast<void *>(&hook_ffx_dispatch)},
		{"libxess.dll", "xessD3D12Execute", reinterpret_cast<void *>(&hook_xess_execute)},
	};

	std::mutex g_lock; // the keeper, the trace, the status
	Keeper g_keep;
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

	void fault(const char *what)
	{
		if (!g_off.exchange(true))
			logf("upscaler: reading the game's %s faulted: its jitter is no longer read (the game's calls go on)", what);
	}

	uint32_t frame_index(const void *token)
	{
		using Index = uint32_t (*)(const void *);
		const void *const *vtable = *static_cast<const void *const *const *>(token);
		return reinterpret_cast<Index>(vtable[0])(token);
	}

	float float_at(const void *p, size_t offset)
	{
		float v;
		std::memcpy(&v, static_cast<const uint8_t *>(p) + offset, sizeof v);
		return v;
	}

	int hook_set_constants(const void *values, const void *frame, const void *viewport)
	{
		if (!g_off && values != nullptr && frame != nullptr)
		{
			struct
			{
				const void *values, *frame, *viewport;
				float x, y;
				uint32_t index, vp;
			} r{values, frame, viewport, 0.0f, 0.0f, 0, upscaler_rules::kAnyViewport};
			if (guard::run("upscaler: slSetConstants", [&r] {
					r.x = float_at(r.values, kSlJitter);
					r.y = float_at(r.values, kSlJitter + 4);
					r.index = frame_index(r.frame);
					if (r.viewport != nullptr)
						std::memcpy(&r.vp, static_cast<const uint8_t *>(r.viewport) + kSlBase, sizeof r.vp);
				}))
			{
				std::lock_guard<std::mutex> hold(g_lock);
				g_keep.constants(r.vp, r.index, r.x, r.y);
				char what[96];
				std::snprintf(what, sizeof what, "(viewport %u, frame %u, jitter %.3f %.3f)", r.vp, r.index, r.x, r.y);
				first_call(kSetConstants, what);
				trace(" S%u[%.2f,%.2f]", r.index, r.x, r.y);
			}
			else
				fault("slSetConstants");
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
			} r{frame, inputs, count, 0, upscaler_rules::kAnyViewport};
			if (guard::run("upscaler: slEvaluateFeature", [&r] {
					r.index = frame_index(r.frame);
					for (uint32_t i = 0; r.inputs != nullptr && i < r.count; ++i)
					{
						const uint8_t *s = static_cast<const uint8_t *>(r.inputs[i]);
						if (s != nullptr && std::memcmp(s + kSlGuidAt, kSlViewportGuid, sizeof kSlViewportGuid) == 0)
							std::memcpy(&r.vp, s + kSlBase, sizeof r.vp);
					}
				}))
			{
				std::lock_guard<std::mutex> hold(g_lock);
				const bool known = g_keep.evaluated(r.vp, r.index) || (r.vp != upscaler_rules::kAnyViewport && g_keep.evaluated(upscaler_rules::kAnyViewport, r.index));
				g_evaluations += known ? 1 : 0;
				char what[96];
				std::snprintf(what, sizeof what, "(feature %u, viewport %u, frame %u%s)", feature, r.vp, r.index, known ? "" : ": no constants for it");
				first_call(kEvaluate, what);
				trace(" E%u%s", r.index, known ? "" : "?");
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
					std::lock_guard<std::mutex> hold(g_lock);
					g_keep.evaluated_with(upscaler_rules::kFidelityFx, r.x, r.y);
					++g_evaluations;
					char what[64];
					std::snprintf(what, sizeof what, "to upscale (jitter %.3f %.3f)", r.x, r.y);
					first_call(kFfxDispatch, what);
					trace(" F[%.2f,%.2f]", r.x, r.y);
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
				std::lock_guard<std::mutex> hold(g_lock);
				g_keep.evaluated_with(upscaler_rules::kXess, r.x, r.y);
				++g_evaluations;
				char what[64];
				std::snprintf(what, sizeof what, "(jitter %.3f %.3f)", r.x, r.y);
				first_call(kXessExecute, what);
				trace(" X[%.2f,%.2f]", r.x, r.y);
			}
			else
				fault("xessD3D12Execute");
		}
		return reinterpret_cast<XessExecuteFn>(g_imports[kXessExecute].original)(context, command_list, params);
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
