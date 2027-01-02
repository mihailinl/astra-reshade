#include "layer.h"
#include "feet_rules.h"
#include "frame_meta.h"
#include "guard.h"
#include "link.h"
#include "log.h"
#include "pretone_rules.h"
#include "provider.h"
#include "ring.h"
#include "seen.h"
#include "tone.h"
#include "upscaler.h"
#include "wait_rules.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <vector>
#include <reshade.hpp>

using namespace reshade::api;

namespace layer
{
	namespace
	{
		constexpr const char *kEffect = "AstraPassthrough.fx";
		constexpr float kHostFar = 1.0e7f; // a projection with no far plane (Unreal's): reversed Z, infinite

		struct Layer
		{
			resource tex = {0};
			resource_view srv = {0};
			resource_view given = {0}; // what the effect's semantic was last bound to (bind_one), once `told`
			bool told = false;
		};

		std::atomic<bool> g_active{false}, g_hdrPass{false}, g_inputPass{false}; // input: into the upscaler's input (hdr only)
		std::atomic<uint32_t> g_hdrVpW{0}, g_hdrVpH{0}; // the tonemapper's viewport this hdr pass (0, 0: none/Present)
		// the depth buffer ReShade's depth add-on had bound at the last run of the effects (0, 0: none) - read by
		// pretone on a recording thread to tell the main view's tonemapper from a scene capture's (passfind.h)
		std::atomic<uint64_t> g_depthSize{0}; // w << 32 | h: one store, so a reader never sees half a change
		std::atomic<unsigned long long> g_herRuns{0};
		Layer g_toneLut; // tone.h's curve and its inverse (ASTRATONE), for her pass before the game's tonemapper
		bool g_toneFailed = false;
		std::atomic<bool> g_toneWanted{false};
		float g_toneExposure = 1.0f;
		std::mutex g_lock; // host pose, shadow strength (written by the link on the present thread; the effects may run elsewhere)
		view::Pose g_host;
		float g_hostNear = 0.1f, g_hostFar = 0.0f;
		float g_shadow = 0.0f;
		std::atomic<float> g_engineDark{0.0f};

		wchar_t g_name[128] = L"Local\\astra-frame", g_path[260] = L"Z:\\dev\\shm\\astra-frame";
		bool g_named = false; // no hello yet: nothing to map
		HANDLE g_file = INVALID_HANDLE_VALUE, g_mapping = nullptr;
		const uint8_t *g_view = nullptr;
		ring::Header g_header;
		int64_t g_lastPublish = -1;
		ULONGLONG g_nextOpen = 0;

		Layer g_world, g_depth, g_sunMap;
		// her pass into the upscaler's input: what the game hands its upscaler, copied in step through the game's list into
		// the effect's own texture of `semantic` (copy_input): its description, whether it was copied for the pass about to
		// run, the image of it the upscaler reads (the tag's extent), and the game's resource and its state then
		struct InputCopy
		{
			const char *semantic, *what;
			Layer layer;
			resource_desc desc;
			bool copied = false;
			uint32_t w = 0, h = 0;
			bool failSaid = false;
			resource game = {0};
			resource_usage state = resource_usage::undefined;
		};
		InputCopy g_inDepth{"ASTRAINPUTDEPTH", "depth"};       // she is tested against it
		InputCopy g_inMv{"ASTRAINPUTMV", "motion vectors"};     // kept where she is not, hers written where she is
		bool g_motionPass = false;     // the pass about to run makes her motion vectors (write_input_mv copies them back)
		// the game's bloom before its tonemapper (bloom_in, bloom_out): its image copied for the pass (ASTRABLOOM), the
		// effect's dimmed one (AstraBloomOut_<w>_<h>) copied back into it
		InputCopy g_bloom{"ASTRABLOOM", "bloom"};
		bool g_bloomPass = false;                    // the pass about to run dims it (frame_meta::kBloom)
		uint32_t g_bloomDiv = 0;                     // ...scene pixels per bloom texel
		uint32_t g_bloomDefDiv = 2;                  // the effect's ASTRA_BLOOM_DIV / _FORMAT as compiled (its defaults
		char g_bloomDefFx[16] = "R11G11B10F";        // until the add-on reads or sets them)
		bool g_bloomDefRead = false, g_bloomSaid = false, g_bloomOutSaid = false;
		std::atomic<unsigned long long> g_bloomWrites{0};
		bool g_mvWriteSaid = false;    // (the first write, or why none, logged once)
		unsigned long long g_mvWrites = 0;
		// her at the last pass into the input and the present it ran in: how far she moved since
		carry::Seen g_her;
		bool g_herStar = false; // g_her is her star's place, not her body's
		uint64_t g_feetFrame = 0;
		bool g_feetKnown = false;
		// the last touch on her a provider told (its point, absolute world): what touches her hides her exactly
		provider::Touch g_touch;
		constexpr double kStepM = 0.75; // further than her speed takes her in one frame is no step but a teleport: she is taken as standing still
		// ... and the game's tone curve measured (ASTRASHOWN, shown_at_present): the picture it presented, copied at the
		// Present after a pass into the upscaler's input ran - the effect pairs it with the scene colour it sampled in that
		// pass (AstraToneHdr) at the next one. g_inputRan: a pass into the input ran since the last Present; g_shownPair:
		// the copy holds the picture of the frame whose scene colour that pass sampled
		Layer g_shown;
		std::atomic<int> g_shownAs{0}; // how that picture is stored (tone::Shown)
		resource_desc g_shownDesc;
		bool g_inputRan = false, g_shownPair = false, g_shownBind = false, g_shownFailSaid = false;
		std::atomic<unsigned long long> g_tonePairs{0}; // passes the game's tone curve was measured at
		bool g_inPicture = false; // the picture presented now already holds her (set_in_picture)
		// ReShade's update_texture_bindings waits for the graphics queue on Direct3D 12, under the queue's lock - and its
		// Present holds that lock all along, while it waits for a pass on a recording thread to end (pretone's
		// present_begins). A pass that binds is the other half of a deadlock. So on a recording thread nothing is bound:
		// what a pass finds missing is asked for here, and made and bound at the next Present (present_work).
		std::atomic<bool> g_presentWork{false};
		std::atomic<bool> g_whyPicture{false}, g_whySun{false}; // ... asked for by a new size of her picture, of her sun map
		PresentBinds g_binds;									 // the present thread's
		unsigned g_bindCalls = 0;
		std::atomic<bool> g_binding{false};

		/// g_binding, for as long as present_work binds: down again on every way out of it.
		struct Binding
		{
			Binding() { g_binding = true; }
			~Binding() { g_binding = false; }
		};
		std::atomic<DWORD> g_overThread{0}; // the present thread, while its Present goes on over a pass (set_present_over_pass)

		bool over_pass()
		{
			return g_overThread == GetCurrentThreadId();
		}
		pretone_rules::PutOff g_rebind; // every texture bound anew: the effects were reloaded over a pass
		pretone_rules::PutOff g_reopen; // where the engine's frames are ("": let go of), said over a pass that may be reading them

		Layer g_frameMeta; // frame_meta.h: what the effect reads in step with the frame it draws (ASTRAFRAME)
		bool g_frameMetaFailed = false;
		float g_metaHeld[frame_meta::kTexels * 4] = {}; // what the texture holds (once g_metaKnown)
		bool g_metaKnown = false;
		// uploads, for the 30-s line: planes through the staging ring, through ReShade's update_texture_region; the
		// frame's values uploaded and left as they were
		unsigned long long g_upStaged = 0, g_upImmediate = 0, g_metaSent = 0, g_metaSame = 0, g_statRuns = 0, g_statPictures = 0;
		// why a run she is drawn in has no new picture: its camera's picture was waited for in vain (wait_ms), or no camera
		// of its own was sent (the game presented without a new provider camera)
		unsigned long long g_statWaitedOut = 0, g_statNoCamera = 0, g_statDrawn = 0, g_statNotWaited = 0;
		wait_rules::Gate g_waitGate; // whether to wait at all (wait_rules.h)
		bool g_waitSkipSaid = false;
		// where a run's time goes on the present thread, for the 30-s line (ms: sums and the worst): waiting for her
		// picture, reading it out of the ring, uploading it, the whole run. With her out The Witcher 3 presented at
		// 33-38 fps where it made 144 without her (2026-12-07): which of these holds the present?
		struct RunTime
		{
			double sum = 0.0, worst = 0.0;
			void add(double ms)
			{
				sum += ms;
				worst = ms > worst ? ms : worst;
			}
		};
		RunTime g_tWait, g_tFetch, g_tCommit, g_tRun;
		double now_ms()
		{
			LARGE_INTEGER t, f;
			QueryPerformanceCounter(&t);
			QueryPerformanceFrequency(&f);
			return double(t.QuadPart) * 1000.0 / double(f.QuadPart);
		}
		ULONGLONG g_nextStat = 0;
		uint32_t g_texW = 0, g_texH = 0, g_sunN = 0;
		std::vector<uint8_t> g_colourCopy, g_depthCopy, g_sunCopy;
		ring::Frame g_frame;     // the picture shown
		bool g_hasFrame = false; // one was uploaded since the ring was mapped
		std::atomic<unsigned long long> g_frames{0}, g_wantFrame{0}, g_waitTimeouts{0};
		float g_waitMs = 6.0f;
		char g_status[200] = "ring: waiting for the engine's hello";

		void close_mapping()
		{
			if (g_view != nullptr)
				UnmapViewOfFile(g_view);
			if (g_mapping != nullptr)
				CloseHandle(g_mapping);
			if (g_file != INVALID_HANDLE_VALUE)
				CloseHandle(g_file);
			g_view = nullptr;
			g_mapping = nullptr;
			g_file = INVALID_HANDLE_VALUE;
			g_hasFrame = false;
		}

		/// The engine's frames: a Win32 named mapping (Windows), else Wine's view of the /dev/shm file (Linux).
		bool open_mapping()
		{
			if (g_view != nullptr)
				return true;
			if (!g_named || GetTickCount64() < g_nextOpen)
				return false;
			g_nextOpen = GetTickCount64() + 1000;
			g_mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, g_name);
			if (g_mapping == nullptr)
			{
				g_file = CreateFileW(g_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
					nullptr);
				if (g_file == INVALID_HANDLE_VALUE)
					return false;
				g_mapping = CreateFileMappingW(g_file, nullptr, PAGE_READONLY, 0, 0, nullptr);
			}
			if (g_mapping == nullptr)
			{
				close_mapping();
				return false;
			}
			const auto *head = static_cast<const uint8_t *>(MapViewOfFile(g_mapping, FILE_MAP_READ, 0, 0, ring::kHeader));
			ring::Header h;
			const bool ok = head != nullptr && ring::read_header(head, ring::kHeader, h);
			if (head != nullptr)
				UnmapViewOfFile(head);
			if (!ok)
			{
				close_mapping();
				return false;
			}
			// sized from the header, never from a constant (3 slots before views, 6 since)
			g_view = static_cast<const uint8_t *>(MapViewOfFile(g_mapping, FILE_MAP_READ, 0, 0, h.bytes()));
			if (g_view == nullptr)
			{
				close_mapping();
				return false;
			}
			g_header = h;
			g_lastPublish = -1;
			std::snprintf(g_status, sizeof(g_status), "ring: mapped (%d slots, up to %ux%u)", h.slots, h.max_w, h.max_h);
			logf("layer: connected to the engine's frames (%d slots, up to %ux%u)", h.slots, h.max_w, h.max_h);
			return true;
		}

		/// Copies out of the ring with faults contained: a ring the engine shrank or removed under us must not
		/// take the game down.
		bool guarded_copy(void *dst, const void *src, size_t n)
		{
			return guard::run("reading the engine's frame", [&] { std::memcpy(dst, src, n); });
		}

		void destroy(device *dev, Layer &l)
		{
			if (l.srv.handle != 0)
				dev->destroy_resource_view(l.srv);
			if (l.tex.handle != 0)
				dev->destroy_resource(l.tex);
			l = Layer();
		}

		// A texture replaced (her picture changed size) may still be read by a frame in flight: destroyed kFrames runs
		// of the effects later (one run per frame), never at once.
		uint64_t g_runs = 0;
		pretone_rules::Retired<Layer> g_retiredLayers;

		void retire(Layer &l)
		{
			if (l.tex.handle != 0 || l.srv.handle != 0)
				g_retiredLayers.retire(l, g_runs);
			l = Layer();
		}

		void destroy_staging(device *dev); // her upload buffers (below)

		void destroy_layers(device *dev)
		{
			destroy(dev, g_world);
			destroy(dev, g_depth);
			destroy(dev, g_sunMap);
			destroy(dev, g_toneLut);
			destroy(dev, g_frameMeta);
			for (InputCopy *c : {&g_inDepth, &g_inMv, &g_bloom})
			{
				destroy(dev, c->layer);
				c->desc = resource_desc();
				c->copied = false;
				c->game = {0};
			}
			g_motionPass = false;
			g_bloomPass = false;
			g_bloomDefRead = false; // a new runtime: read what its effect was compiled with again
			g_feetKnown = false;
			destroy(dev, g_shown);
			g_shownDesc = resource_desc();
			g_inputRan = g_shownPair = g_shownBind = false;
			g_presentWork = false;
			g_rebind.done(); // a new runtime's effects are bound when they are loaded
			g_frameMetaFailed = false;
			g_metaKnown = false;
			g_retiredLayers.collect(~uint64_t(0) >> 1, [dev](Layer &l) { destroy(dev, l); }); // the GPU was waited for
			g_toneFailed = false;
			destroy_staging(dev);
			g_texW = g_texH = g_sunN = 0;
			g_hasFrame = false;
		}

		bool create_layer(device *dev, Layer &l, uint32_t w, uint32_t h, format fmt)
		{
			if (!dev->create_resource(resource_desc(w, h, 1, 1, fmt, 1, memory_heap::default_, resource_usage::shader_resource | resource_usage::copy_dest),
					nullptr, resource_usage::shader_resource, &l.tex))
				return false;
			return dev->create_resource_view(l.tex, resource_usage::shader_resource, resource_view_desc(fmt), &l.srv);
		}

		void set_float3(effect_runtime *runtime, const char *name, float x, float y, float z)
		{
			if (const effect_uniform_variable v = runtime->find_uniform_variable(kEffect, name); v.handle != 0)
				runtime->set_uniform_value_float(v, x, y, z);
		}

		void set_float4(effect_runtime *runtime, const char *name, float x, float y, float z, float w)
		{
			if (const effect_uniform_variable v = runtime->find_uniform_variable(kEffect, name); v.handle != 0)
				runtime->set_uniform_value_float(v, x, y, z, w);
		}

		/// ReShade's own generic-depth add-on's pick, exactly as this effect sees it (the texture variable declared
		/// `DepthBufferTex : DEPTH` by ReShade.fxh, which AstraPassthrough.fx includes) - its ACTUAL resource size,
		/// never assumed equal to the game's scene colour: the depth add-on may pick a differently-padded pool, or
		/// (config_rules.h's DEPTH seeds) none of Unreal's aspect-ratio heuristics at all. false (w/h left 0): no
		/// depth add-on has bound one yet.
		bool depth_buffer_size(effect_runtime *runtime, uint32_t &w, uint32_t &h)
		{
			const effect_texture_variable v = runtime->find_texture_variable(kEffect, "DepthBufferTex");
			if (v.handle == 0)
				return false;
			resource_view srv = {0};
			runtime->get_texture_binding(v, &srv, nullptr);
			if (srv.handle == 0)
				return false; // nothing bound to DEPTH: the depth add-on binds one only once a buffer has draws (a menu has none)
			device *dev = runtime->get_device();
			const resource r = dev->get_resource_from_view(srv);
			if (r.handle == 0)
				return false;
			const resource_desc d = dev->get_resource_desc(r);
			w = d.texture.width;
			h = d.texture.height;
			return w != 0 && h != 0;
		}

		bool on_recording_thread(effect_runtime *runtime)
		{
			return g_hdrPass && runtime->get_device()->get_api() == device_api::d3d12;
		}

		/// `l` bound to `semantic`, if it is not already: on Direct3D 12 every binding waits for the GPU. `again`: in any case.
		void bind_one(effect_runtime *runtime, const char *semantic, Layer &l, bool again = false)
		{
			if (l.told && l.given.handle == l.srv.handle && !again)
				return;
			runtime->update_texture_bindings(semantic, l.srv, l.srv);
			l.given = l.srv;
			l.told = true;
			++g_bindCalls;
		}

		/// Every texture that is a new one since it was last bound; `again`: all of them.
		void bind(effect_runtime *runtime, bool again = false)
		{
			bind_one(runtime, "ASTRAWORLD", g_world, again);
			bind_one(runtime, "ASTRADEPTH", g_depth, again);
			bind_one(runtime, "ASTRASUN", g_sunMap, again);
			bind_one(runtime, "ASTRATONE", g_toneLut, again);
			bind_one(runtime, "ASTRAFRAME", g_frameMeta, again);
			for (InputCopy *c : {&g_inDepth, &g_inMv, &g_bloom})
				bind_one(runtime, c->semantic, c->layer, again);
			bind_one(runtime, "ASTRASHOWN", g_shown, again);
			g_shownBind = false;
		}

		/// tone.h's model into the effect's uniforms (only her pass before the tonemapper reads them).
		void set_tone(effect_runtime *runtime)
		{
			static tone::Uniform u[tone::kUniforms];
			static float shape[4];
			static bool made = false;
			if (!made)
			{
				tone::uniforms(u);
				tone::lut_shape(shape);
				made = true;
			}
			for (const tone::Uniform &x : u)
				set_float3(runtime, x.name, x.v[0], x.v[1], x.v[2]);
			set_float4(runtime, "ToneLut", shape[0], shape[1], shape[2], shape[3]);
		}

		/// On the present thread: through ReShade's immediate command list (as ReShade uploads its own textures - out of
		/// the shader-resource state and back around the copy). `through`: that list instead - on D3D11/D3D10 the context
		/// her pass before the game's tonemapper is recorded into, on the game's own thread (commit).
		void upload_plane(effect_runtime *runtime, Layer &l, const void *data, uint32_t w, uint32_t h, uint32_t texel_bytes = 4,
			command_list *through = nullptr)
		{
			command_list *imm = through != nullptr ? through : runtime->get_command_queue()->get_immediate_command_list();
			if (imm == nullptr)
				return;
			subresource_data d;
			d.data = const_cast<void *>(data);
			d.row_pitch = w * texel_bytes;
			d.slice_pitch = w * h * texel_bytes;
			imm->barrier(l.tex, resource_usage::shader_resource, resource_usage::copy_dest);
			imm->update_texture_region(d, l.tex, 0);
			imm->barrier(l.tex, resource_usage::copy_dest, resource_usage::shader_resource);
		}

		/// The tone table (tone.h: the inverse of Unreal's default film curve, and the curve), made once per device.
		bool make_tone_lut(effect_runtime *runtime)
		{
			if (g_toneLut.tex.handle != 0)
				return true;
			if (g_toneFailed)
				return false;
			device *dev = runtime->get_device();
			static std::vector<float> table;
			if (table.empty())
			{
				table.resize(2 * tone::kLutN);
				tone::fill_lut(table.data());
			}
			if (!create_layer(dev, g_toneLut, tone::kLutN, 2, format::r32_float))
			{
				destroy(dev, g_toneLut);
				g_toneFailed = true;
				logf("layer: cannot make the tone table: she is not drawn before the game's tonemapper");
				return false;
			}
			upload_plane(runtime, g_toneLut, table.data(), tone::kLutN, 2); // R32F: 4 bytes a texel, as RGBA8
			bind(runtime);
			return true;
		}

		// Her pass before the game's tonemapper runs on a game thread recording a command list. ReShade's
		// update_texture_region goes through its immediate command list, which the game's submitting thread flushes
		// under a lock this thread does not hold - so there her picture is copied by the pass's own command list, from
		// an upload buffer of a small ring, each reused (or freed to grow) only pretone_rules::kGpuFrames presents after
		// the frame the GPU was given it. At Present on D3D12 too: there ReShade's update_texture_region makes an upload
		// buffer and waits for the queue at every call. One run of the effects per present uses one slot.
		// one buffer per slot of pretone_rules::Staging (which says when a slot may be reused)
		pretone_rules::Staging g_slots;
		resource g_stagingBuf[pretone_rules::Staging::kSlots] = {};
		uint64_t g_stagingSize[pretone_rules::Staging::kSlots] = {};
		std::atomic<uint64_t> g_passFrame{0}; // the present the effects run in (pretone's count): the staging ring's clock

		struct Plane
		{
			Layer *layer;
			const uint8_t *data;
			uint32_t w, h;
			uint32_t texel_bytes; // 4: her planes (RGBA8, R32F), 16: the frame's values (RGBA32F)
		};

		uint64_t pitch_of(uint64_t row_bytes)
		{
			return (row_bytes + 255) & ~uint64_t(255); // D3D12_TEXTURE_DATA_PITCH_ALIGNMENT
		}

		/// The planes into their textures through `cmd`. False: no upload buffer free (the GPU still reads them all) or
		/// none could be made - the textures keep what they held.
		bool upload_through(device *dev, command_list *cmd, const Plane *planes, int n)
		{
			const uint64_t frame = g_passFrame;
			uint64_t offsets[4] = {}, total = 0;
			for (int i = 0; i < n; ++i)
			{
				offsets[i] = total;
				total += (pitch_of(uint64_t(planes[i].w) * planes[i].texel_bytes) * planes[i].h + 511) & ~uint64_t(511); // D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT
			}
			const int slot = g_slots.pick(frame);
			if (slot < 0)
				return false;
			resource &buf = g_stagingBuf[slot];
			if (g_stagingSize[slot] < total)
			{
				if (buf.handle != 0)
					dev->destroy_resource(buf); // not in flight: its last use is kGpuFrames presents back
				buf = {0};
				g_stagingSize[slot] = 0;
				if (!dev->create_resource(resource_desc(total, memory_heap::upload, resource_usage::copy_source), nullptr, resource_usage::cpu_access, &buf))
				{
					buf = {0};
					return false;
				}
				g_stagingSize[slot] = total;
			}
			void *mapped = nullptr;
			if (!dev->map_buffer_region(buf, 0, UINT64_MAX, map_access::write_only, &mapped) || mapped == nullptr)
				return false;
			for (int i = 0; i < n; ++i)
			{
				const Plane &p = planes[i];
				const size_t row = size_t(p.w) * p.texel_bytes;
				const uint64_t pitch = pitch_of(row);
				for (uint32_t y = 0; y < p.h; ++y)
					std::memcpy(static_cast<uint8_t *>(mapped) + offsets[i] + y * pitch, p.data + size_t(y) * row, row);
			}
			dev->unmap_buffer_region(buf);
			for (int i = 0; i < n; ++i)
			{
				cmd->barrier(planes[i].layer->tex, resource_usage::shader_resource, resource_usage::copy_dest);
				cmd->copy_buffer_to_texture(buf, offsets[i], 0, 0, planes[i].layer->tex, 0, nullptr);
				cmd->barrier(planes[i].layer->tex, resource_usage::copy_dest, resource_usage::shader_resource);
			}
			g_slots.use(slot, frame);
			return true;
		}

		void destroy_staging(device *dev)
		{
			for (int i = 0; i < pretone_rules::Staging::kSlots; ++i)
			{
				if (g_stagingBuf[i].handle != 0)
					dev->destroy_resource(g_stagingBuf[i]);
				g_stagingBuf[i] = {0};
				g_stagingSize[i] = 0;
			}
			g_slots = pretone_rules::Staging();
		}

		/// A picture read from the ring this run, not in its textures yet (commit puts it there).
		struct Fetched
		{
			bool ok = false;
			bool sun = false; // its sun view goes into ASTRASUN
			ring::Frame frame;
		};

		/// The newest published frame, if not shown yet, out of the ring into the copies (its textures made at its size).
		void fetch(effect_runtime *runtime, Fetched &out)
		{
			if (*reinterpret_cast<const volatile uint32_t *>(g_view) != ring::kMagic)
			{
				close_mapping(); // the engine made a new one
				g_nextOpen = 0;
				return;
			}
			ring::Frame f;
			const ring::Result r = ring::read_latest(g_view, g_header, g_lastPublish, guarded_copy, f, g_colourCopy, g_depthCopy, g_sunCopy);
			if (r == ring::Result::fault)
			{
				logf("layer: the engine's ring faulted while read: mapping it again");
				close_mapping();
				return;
			}
			if (r != ring::Result::ok)
				return;
			device *dev = runtime->get_device();
			if (!f.empty)
			{
				const bool resized = f.rw != g_texW || f.rh != g_texH;
				if (on_recording_thread(runtime) && (resized || (f.sun.valid && f.sun.n != g_sunN)))
				{
					// the picture before stays for this pass; the next Present makes the textures and takes this one
					(resized ? g_whyPicture : g_whySun) = true;
					g_presentWork = true;
					return;
				}
				if (resized)
				{
					retire(g_world);
					retire(g_depth);
					g_texW = g_texH = 0;
					if (!create_layer(dev, g_world, f.rw, f.rh, format::r8g8b8a8_unorm) || !create_layer(dev, g_depth, f.rw, f.rh, format::r32_float))
					{
						destroy(dev, g_world); // never used by the GPU
						destroy(dev, g_depth);
						return;
					}
					g_texW = f.rw;
					g_texH = f.rh;
					bind(runtime);
				}
				if (f.sun.valid && f.sun.n != g_sunN)
				{
					retire(g_sunMap);
					g_sunN = create_layer(dev, g_sunMap, f.sun.n, f.sun.n, format::r32_float) ? f.sun.n : 0;
					bind(runtime);
				}
				out.sun = f.sun.valid && g_sunN == f.sun.n;
			}
			out.frame = f;
			out.ok = true;
		}

		/// Her feet and head as the picture just taken shows them (its bone section), absolute world and moved along with her
		/// as the picture is, for the provider's rays down (astra_provider_feet) and its player's touch (astra_provider_head).
		/// A frame without them leaves the last ones to age out (provider::kFeetStaleMs).
		void publish_bones(const ring::Frame &f)
		{
			view::Pose pose;
			float aspect = 1.0f;
			double origin[3] = {};
			carry::Carry moved;
			if (!f.bones.valid || !enginelink::pose_of(f.host_frame, pose, aspect, origin))
				return;
			enginelink::carried_since(f.host_frame, moved);
			provider::Feet feet;
			if (feet_rules::feet_from(f.bones, enginelink::bones_rev(), origin, moved, feet))
			{
				feet.at_ms = provider::now_ms();
				provider::state().feet.write(feet);
			}
			provider::Head head;
			if (feet_rules::head_from(f.bones, enginelink::bones_rev(), origin, moved, head))
			{
				head.at_ms = provider::now_ms();
				provider::state().head.write(head);
			}
		}

		/// The fetched picture (if any) and the frame's values (when they changed) into their textures, in the command
		/// stream the effects are drawn in: through `cmd` from the staging ring (upload_through) before the game's
		/// tonemapper and at Present on D3D12 - ReShade's update_texture_region there makes an upload buffer and WAITS for
		/// the GPU at every call, which once ran every frame for the values even while she was not out - elsewhere through
		/// ReShade's upload. False: nothing went (no upload buffer free) - the textures keep the last picture and values,
		/// which belong together, and the fetched picture is read again next time.
		bool commit(effect_runtime *runtime, command_list *cmd, const Fetched &next, const float *values)
		{
			Plane planes[4];
			int n = 0;
			if (next.ok && !next.frame.empty)
			{
				const ring::Frame &f = next.frame;
				planes[n++] = {&g_world, g_colourCopy.data(), f.rw, f.rh, 4};
				planes[n++] = {&g_depth, g_depthCopy.data(), f.rw, f.rh, 4};
				if (next.sun)
					planes[n++] = {&g_sunMap, g_sunCopy.data(), f.sun.n, f.sun.n, 4};
			}
			const bool values_changed = !g_metaKnown || !frame_meta::same_drawing(values, g_metaHeld);
			if (values_changed)
				planes[n++] = {&g_frameMeta, reinterpret_cast<const uint8_t *>(values), frame_meta::kTexels, 1, 16};
			device *dev = runtime->get_device();
			// D3D11 before the tonemapper: update_texture_region (UpdateSubresource) of the very context the effects are drawn
			// in, the game's, on its own thread. Astroneer (UE 4.27) through the staging ring: 0 pictures in a whole session.
			const device_api a = dev->get_api();
			const pretone_rules::Upload path = pretone_rules::upload_path(a == device_api::d3d10 ? pretone_rules::Api::d3d10
				: a == device_api::d3d11 ? pretone_rules::Api::d3d11 : a == device_api::d3d12 ? pretone_rules::Api::d3d12
				: pretone_rules::Api::other, g_hdrPass);
			if (n > 0 && path == pretone_rules::Upload::staging)
			{
				if (!upload_through(dev, cmd, planes, n))
					return false;
				g_upStaged += unsigned(n);
			}
			else if (n > 0)
			{
				command_list *through = path == pretone_rules::Upload::drawing_list ? cmd : nullptr;
				for (int i = 0; i < n; ++i)
					upload_plane(runtime, *planes[i].layer, planes[i].data, planes[i].w, planes[i].h, planes[i].texel_bytes, through);
				g_upImmediate += unsigned(n);
			}
			if (values_changed)
			{
				std::memcpy(g_metaHeld, values, sizeof(g_metaHeld));
				g_metaKnown = true;
				++g_metaSent;
			}
			else
				++g_metaSame;
			if (next.ok)
			{
				g_lastPublish = next.frame.publish;
				g_frame = next.frame;
				publish_bones(next.frame);
				g_hasFrame = true;
				++g_frames;
				++g_statPictures;
			}
			return true;
		}

		/// Every 30 s, what the runs uploaded (a live check: no upload while she is not out and nothing changes).
		void log_uploads()
		{
			++g_statRuns;
			const ULONGLONG now = GetTickCount64();
			if (g_nextStat == 0)
				g_nextStat = now + 30000;
			if (now < g_nextStat)
				return;
			g_nextStat = now + 30000;
			logf("layer: last 30 s: %llu runs, %llu with her (%llu new pictures; %llu waited for in vain, %llu not waited for, %llu without a camera of "
				 "their own); planes uploaded %llu from the staging ring, %llu through ReShade's upload; the frame's values uploaded %llu times, "
				 "unchanged %llu",
				g_statRuns, g_statDrawn, g_statPictures, g_statWaitedOut, g_statNotWaited, g_statNoCamera, g_upStaged, g_upImmediate, g_metaSent,
				g_metaSame);
			if (g_statRuns > 0)
			{
				const double n = double(g_statRuns), d = double(g_statDrawn > 0 ? g_statDrawn : 1);
				logf("layer: per run, ms mean / worst: waited for her picture %.2f / %.1f, read it %.2f / %.1f (runs with her), "
					 "uploaded %.2f / %.1f, the whole run %.2f / %.1f",
					g_tWait.sum / d, g_tWait.worst, g_tFetch.sum / d, g_tFetch.worst, g_tCommit.sum / n, g_tCommit.worst, g_tRun.sum / n,
					g_tRun.worst);
			}
			g_tWait = g_tFetch = g_tCommit = g_tRun = RunTime();
			g_statRuns = g_statPictures = g_upStaged = g_upImmediate = g_metaSent = g_metaSame = 0;
			g_statWaitedOut = g_statNoCamera = g_statDrawn = g_statNotWaited = 0;
		}

		/// ASTRAFRAME, made once per device; false: it cannot be made (she is not drawn: the effect reads zeros).
		bool make_frame_meta(effect_runtime *runtime)
		{
			if (g_frameMeta.tex.handle != 0)
				return true;
			if (g_frameMetaFailed)
				return false;
			if (on_recording_thread(runtime))
			{
				g_presentWork = true;
				return false;
			}
			if (!create_layer(runtime->get_device(), g_frameMeta, frame_meta::kTexels, 1, format::r32g32b32a32_float))
			{
				destroy(runtime->get_device(), g_frameMeta);
				g_frameMetaFailed = true;
				logf("layer: cannot make the texture of the frame's values: she is not drawn");
				return false;
			}
			g_metaKnown = false; // a new texture holds zeros
			bind(runtime);
			return true;
		}

		/// Her picture for the camera being presented is usually a millisecond or two away: wait for it (bounded)
		/// instead of re-projecting an older one, so she sits exactly on this frame.
		void wait_for_frame()
		{
			const unsigned long long want = g_wantFrame;
			const float budget = g_waitMs;
			g_statNoCamera += want == 0;
			if (want == 0 || budget <= 0.0f || g_view == nullptr)
				return;
			if (g_waitGate.skipping() != g_waitSkipSaid)
			{
				g_waitSkipSaid = g_waitGate.skipping();
				logf(g_waitSkipSaid ? "layer: her pictures come later than %.1f ms after the camera: not waited for (one run in %d tries)"
									: "layer: her pictures come within %.1f ms again: waited for",
					wait_rules::Gate::kCheapMs, wait_rules::Gate::kProbeEvery);
			}
			if (!g_waitGate.wait())
			{
				++g_statNotWaited;
				return;
			}
			LARGE_INTEGER f, t0, t;
			QueryPerformanceFrequency(&f);
			QueryPerformanceCounter(&t0);
			for (;;)
			{
				const bool arrived = ring::latest_host_frame(g_view, g_header) >= want;
				QueryPerformanceCounter(&t);
				const double ms = double(t.QuadPart - t0.QuadPart) * 1000.0 / double(f.QuadPart);
				if (arrived)
				{
					g_waitGate.waited(true, ms);
					break;
				}
				if (ms > budget)
				{
					++g_waitTimeouts;
					++g_statWaitedOut;
					g_waitGate.waited(false, ms);
					break;
				}
				YieldProcessor();
				SwitchToThread();
			}
		}

		/// world vector -> camera space of `p` (the transpose of its camera -> world columns)
		void to_camera(const view::Pose &p, const float v[3], float out[3])
		{
			for (int i = 0; i < 3; ++i)
				out[i] = p.col[i][0] * v[0] + p.col[i][1] * v[1] + p.col[i][2] * v[2];
		}

		void on_begin_effects(effect_runtime *runtime, command_list *cmd, resource_view, resource_view)
		{
			if (over_pass())
				return; // ReShade itself skips the effects here once the pass has begun them (one run a frame)
			const double run_began = now_ms();
			++g_runs;
			{
				device *dev = runtime->get_device();
				g_retiredLayers.collect(g_runs, [dev](Layer &l) { destroy(dev, l); });
			}
			{
				uint32_t dw = 0, dh = 0;
				if (!depth_buffer_size(runtime, dw, dh))
					dw = dh = 0;
				const uint64_t size = (uint64_t(dw) << 32) | dh;
				if (g_depthSize.exchange(size) != size)
					logf("layer: the depth buffer ReShade's depth add-on binds is %ux%u%s", dw, dh,
						dw == 0 ? " (none: no 3D drawn yet - a menu - or none it would pick)" : "");
			}
			// into the game's HDR scene colour (before its tonemapper), or onto the presented picture
			const bool hdr = g_hdrPass;
			if (const effect_uniform_variable v = runtime->find_uniform_variable(kEffect, "ToneExposure"); v.handle != 0)
				runtime->set_uniform_value_float(v, g_toneExposure);
			if (const effect_uniform_variable v = runtime->find_uniform_variable(kEffect, "ToneShownAs"); v.handle != 0)
				runtime->set_uniform_value_int(v, g_shownAs); // at Present too: she is drawn in the picture's own encoding
			if (!hdr && g_toneWanted)
				make_tone_lut(runtime); // on the present thread only (an upload): pretone waits for it (tone_ready)
			if (!make_frame_meta(runtime))
				return; // the effect reads zeros: she is not drawn, the game passes through
			if (g_shownBind && !on_recording_thread(runtime))
			{
				bind_one(runtime, "ASTRASHOWN", g_shown); // made at a Present (no runtime there)
				g_shownBind = false;
			}
			bool on = g_active && (hdr || !g_inPicture) && (!hdr || g_toneLut.tex.handle != 0) && open_mapping();
			if (hdr && on)
				set_tone(runtime);
			Fetched next;
			if (on)
			{
				++g_statDrawn;
				const double t0 = now_ms();
				wait_for_frame();
				const double t1 = now_ms();
				fetch(runtime, next);
				g_tWait.add(t1 - t0);
				g_tFetch.add(now_ms() - t1);
			}
			const ring::Frame &shown = next.ok ? next.frame : g_frame; // the picture this frame draws, once committed

			frame_meta::Values v;
			v.run = g_runs;
			v.hdr = hdr;
			v.input = hdr && g_inputPass;
			v.input_depth = v.input && g_inDepth.copied;
			v.tone_pair = v.input && g_shownPair; // the picture shown after the pass before, of the scene it sampled
			if (v.tone_pair)
			{
				g_shownPair = false; // folded in once
				++g_tonePairs;
			}
			v.bloom = hdr && g_bloomPass && g_bloom.copied;
			v.bloom_div = float(g_bloomDiv);
			v.bloom_w = float(g_bloom.w);
			v.bloom_h = float(g_bloom.h);
			view::Pose host;
			float shadow;
			{
				std::lock_guard<std::mutex> lock(g_lock);
				host = g_host;
				v.host_near = g_hostNear;
				v.host_far = g_hostFar > g_hostNear ? g_hostFar : kHostFar;
				shadow = g_shadow;
			}
			// the camera her picture was drawn with (the link remembers the cameras it sent)
			view::Pose from;
			float aspect = 1.0f;
			double origin[3] = {};
			v.active = on && (next.ok || g_hasFrame) && !shown.empty && g_texW != 0 && enginelink::pose_of(shown.host_frame, from, aspect, origin);
			carry::Carry flown;
			bool star = false; // her picture is her star's, shown at flown.to
			if (v.active)
			{
				if (!host.valid)
					host = from;
				from.tan_half_v = std::tan(shown.vfov_deg * 3.14159265f / 360.0f); // what it was drawn at
				// she moved on since her picture (running, riding): as if its camera had moved along with her
				carry::Carry moved;
				if (shown.star.valid) // her body is hidden and goes its own way
					star = enginelink::flown_since(shown.host_frame, shown.star.pos, shown.star.vel, moved), flown = moved;
				else
					enginelink::carried_since(shown.host_frame, moved);
				const view::Warp w = view::warp(host, moved.pose(from));

				v.near_m = shown.near_m;
				v.far_m = shown.far_m;
				v.flags = float(shown.flags);
				// the planes hold her rectangle of the whole picture (flag 128), or all of it
				v.rect[0] = float(shown.rx) / float(shown.w);
				v.rect[1] = float(shown.ry) / float(shown.h);
				v.rect[2] = float(shown.rw) / float(shown.w);
				v.rect[3] = float(shown.rh) / float(shown.h);
				v.identity = w.identity;
				for (int i = 0; i < 3; ++i)
				{
					for (int j = 0; j < 3; ++j)
						v.warp[i][j] = w.row[i][j];
					v.warp_t[i] = w.t[i];
				}
				v.tan_host = host.tan_half_v;
				v.tan_from = from.tan_half_v;
				v.aspect = aspect;

				// her shadow on the game's ground: her view from the sun, in the presented camera's space
				const bool sun_map = shown.sun.valid && g_sunN != 0 && shadow > 0.0f;
				if (sun_map)
				{
					const ring::SunView &s = shown.sun;
					// the engine's world in that frame is absolute - origin; moved along with her like her picture
					double center[3] = {s.center[0] + origin[0], s.center[1] + origin[1], s.center[2] + origin[2]};
					moved.point(center, center);
					const float cd[3] = {float(center[0] - host.pos[0]), float(center[1] - host.pos[1]), float(center[2] - host.pos[2])};
					float right[3], up[3], dir[3];
					moved.dir(s.right, right), moved.dir(s.up, up), moved.dir(s.dir, dir);
					to_camera(host, cd, v.sun_center);
					to_camera(host, right, v.sun_right);
					to_camera(host, up, v.sun_up);
					to_camera(host, dir, v.sun_dir);
					v.sun_half = s.half;
					v.sun_near = s.near_dist;
					v.sun_n = float(g_sunN);
					v.shadow = shadow;
				}
				v.sun = sun_map;

				// what touches her: its place in the presented camera's space, and how far around it the bias is off
				provider::Touch touch;
				if (provider::state().touch.read(touch) && touch.on)
					g_touch = touch;
				if (g_touch.on)
				{
					const float d[3] = {float(g_touch.pos[0] - host.pos[0]), float(g_touch.pos[1] - host.pos[1]), float(g_touch.pos[2] - host.pos[2])};
					to_camera(host, d, v.touch);
					v.touch_reach = provider::touch_reach(g_touch.r, provider::now_ms() - g_touch.at_ms);
					if (v.touch_reach <= 0.0f)
						g_touch.on = false;
				}
			}
			// the game's upscaler's jitter: where in each pixel its depth was sampled this frame (asked at every run: it ages there)
			{
				upscaler_rules::Jitter before;
				const upscaler_rules::Jitter j = upscaler::at_present(&before);
				if (v.active)
				{
					v.jitter[0] = j.x, v.jitter[1] = j.y, v.jitter_api = j.api;
					v.jitter_prev[0] = before.x, v.jitter_prev[1] = before.y, v.jitter_prev_api = before.api;
				}
			}
			// her motion vectors into the upscaler's: the frame's matrices (latched with the jitter above) and how far she
			// moved since the pass before, in the game camera's space
			g_motionPass = false;
			if (v.input)
			{
				const upscaler_rules::Motion m = upscaler::motion();
				v.input_mv = g_inMv.copied;
				v.motion = m.known;
				std::memcpy(v.prev_clip, m.prev_clip, sizeof v.prev_clip);
				v.mvec_scale[0] = m.mvec_scale[0], v.mvec_scale[1] = m.mvec_scale[1];
				v.camera_motion = m.camera_motion == 1;
				carry::Seen her;
				if (v.active && enginelink::shown_her(her))
				{
					const uint64_t frame = g_passFrame;
					if (star)
						her = carry::star_seen(her, flown, shown.star.vel);
					const float d[3] = {float(her.feet[0] - g_her.feet[0]), float(her.feet[1] - g_her.feet[1]), float(her.feet[2] - g_her.feet[2])};
					if (g_feetKnown && g_herStar == star && pretone_rules::next_pass(g_feetFrame, frame) && carry::went(g_her, her, kStepM))
					{
						to_camera(host, d, v.her_moved);
						v.her_moved_known = true;
					}
					g_her = her;
					g_herStar = star;
					g_feetFrame = frame;
					g_feetKnown = true;
				}
				g_motionPass = v.active && v.input_mv && v.motion;
			}
			if (v.input_depth)
			{
				// the depth the upscaler takes: the part of it the game drew is the tag's extent
				v.depth_scale[0] = float(g_inDepth.w) / float(g_inDepth.desc.texture.width);
				v.depth_scale[1] = float(g_inDepth.h) / float(g_inDepth.desc.texture.height);
			}
			else if (hdr)
			{
				// the depth buffer may be on its own padded grid, never assumed the same as the scene colour's: measured
				// fresh this run (at its top), against whatever size ReShade's own depth add-on actually picked
				// (config_rules.h). One smaller than her copy is not this view's (a candidate the depth add-on has not
				// settled on yet): the user's own DepthUvScale then, never a scale above 1
				const uint64_t size = g_depthSize;
				const uint32_t dw = uint32_t(size >> 32), dh = uint32_t(size);
				const uint32_t vp_w = g_hdrVpW, vp_h = g_hdrVpH;
				if (vp_w != 0 && vp_h != 0 && dw >= vp_w && dh >= vp_h)
				{
					v.depth_scale[0] = float(vp_w) / float(dw);
					v.depth_scale[1] = float(vp_h) / float(dh);
				}
			}
			float values[frame_meta::kTexels * 4];
			v.engine_dark = g_engineDark;
			frame_meta::pack(v, values);
			const double t2 = now_ms();
			commit(runtime, cmd, next, values);
			g_tCommit.add(now_ms() - t2);
			g_tRun.add(now_ms() - run_began);
			log_uploads();
		}

		void on_finish_effects(effect_runtime *runtime, command_list *cmd, resource_view, resource_view)
		{
			if (!over_pass() && g_active && (g_hdrPass || !g_inPicture))
				seen::after_effects(runtime, cmd, g_passFrame);
		}

		void on_reloaded_effects(effect_runtime *runtime)
		{
			if (!g_rebind.ask(over_pass()))
			{
				g_presentWork = true; // binding waits for the queue, and so may that pass: the next Present over none binds
				return;
			}
			bind(runtime, true);
		}

		void on_render_technique(effect_runtime *runtime, effect_technique technique, command_list *, resource_view, resource_view)
		{
			char name[64] = "";
			runtime->get_technique_effect_name(technique, name);
			if (std::strcmp(name, kEffect) == 0)
			{
				++g_herRuns;
				if (g_inputPass)
					g_inputRan = true; // its scene colour sampled (AstraToneHdr): the coming Present copies what the game shows of it
			}
		}

		void on_destroy_effect_runtime(effect_runtime *runtime)
		{
			runtime->get_command_queue()->wait_idle(); // her textures and upload buffers may be in a frame in flight
			destroy_layers(runtime->get_device());
			seen::destroy(runtime->get_device());
		}
	}

	void install()
	{
		reshade::register_event<reshade::addon_event::reshade_begin_effects>(on_begin_effects);
		reshade::register_event<reshade::addon_event::reshade_finish_effects>(on_finish_effects);
		reshade::register_event<reshade::addon_event::reshade_reloaded_effects>(on_reloaded_effects);
		reshade::register_event<reshade::addon_event::reshade_render_technique>(on_render_technique);
		reshade::register_event<reshade::addon_event::destroy_effect_runtime>(on_destroy_effect_runtime);
	}

	void set_present_over_pass(bool over)
	{
		g_overThread = over ? GetCurrentThreadId() : 0;
		if (!g_reopen.due(over))
			return;
		g_reopen.done();
		const std::string where = g_reopen.what;
		if (where.empty())
			let_go_of_frames();
		else
			set_frames_at(where.c_str());
	}

	void present_work(effect_runtime *runtime)
	{
		if (over_pass() || !present_work_due())
			return;
		const Binding now;
		const double began = now_ms();
		const unsigned calls = g_bindCalls;
		const bool meta = make_frame_meta(runtime); // false: nothing to upload into, and she is not drawn
		Fetched next; // the picture whose size the textures are not made for: they are, here, and it goes into them at once
		if (meta && g_active && open_mapping())
			fetch(runtime, next);
		if (next.ok)
			commit(runtime, runtime->get_command_queue()->get_immediate_command_list(), next, g_metaHeld);
		bind(runtime, g_rebind.due(false));
		g_rebind.done();
		g_presentWork = false;
		++g_binds.times;
		g_binds.bindings += g_bindCalls - calls;
		const bool picture = g_whyPicture.exchange(false), sun = g_whySun.exchange(false);
		++(picture ? g_binds.picture : sun ? g_binds.sun : g_binds.other);
		g_binds.worst_ms = std::max(g_binds.worst_ms, now_ms() - began);
	}

	bool present_work_due()
	{
		return g_presentWork || g_shownBind;
	}

	bool binding()
	{
		return g_binding;
	}

	PresentBinds present_binds()
	{
		const PresentBinds b = g_binds;
		g_binds = PresentBinds();
		return b;
	}

	void set_active(bool active)
	{
		g_active = active;
	}

	bool active()
	{
		return g_active;
	}

	void set_hdr_pass(bool hdr, unsigned long long frame, uint32_t vp_w, uint32_t vp_h, bool input)
	{
		g_passFrame = frame;
		g_hdrPass = hdr;
		g_inputPass = hdr && input;
		g_hdrVpW = vp_w;
		g_hdrVpH = vp_h;
		if (!hdr || !input)
		{
			g_inDepth.copied = g_inMv.copied = false; // copied for one pass only
			g_motionPass = false;
		}
		if (!hdr)
			g_bloom.copied = g_bloomPass = false; // the bloom too: one pass
	}

	namespace
	{
		/// What the game hands its upscaler (`native`, in `state`), copied through `cmd` into `c`'s texture: made (and bound
		/// to its semantic) when there is none of its size and format yet. False: nothing copied (not D3D12, the state
		/// unknown, no plain 2D texture with a view format this add-on knows).
		bool copy_input(effect_runtime *runtime, command_list *cmd, InputCopy &c, uint64_t native, uint32_t state, uint32_t w, uint32_t h)
		{
			c.copied = false;
			// D3D12_RESOURCE_STATES has no bit this high: Streamline's "state unknown" (a menu's tag)
			if (runtime == nullptr || cmd == nullptr || native == 0 || state >= 0x80000000u)
				return false;
			device *dev = cmd->get_device();
			if (dev->get_api() != device_api::d3d12 || runtime->get_device() != dev)
				return false;
			const resource game = {native};
			const resource_desc d = dev->get_resource_desc(game);
			const format typeless = format_to_typeless(d.texture.format);
			const format typed = format_to_default_typed(typeless);
			if (d.type != resource_type::texture_2d || d.texture.samples != 1 || d.texture.depth_or_layers != 1 || typed == typeless)
			{
				if (!c.failSaid)
				{
					c.failSaid = true;
					logf("layer: the %s the game's upscaler takes is no plain 2D texture with a view format this add-on knows (format %u, %u "
						 "samples): not copied",
						c.what, uint32_t(d.texture.format), uint32_t(d.texture.samples));
				}
				return false;
			}
			if (c.layer.tex.handle == 0 || c.desc.texture.width != d.texture.width || c.desc.texture.height != d.texture.height ||
				c.desc.texture.levels != d.texture.levels || c.desc.texture.format != typeless)
			{
				retire(c.layer); // a frame in flight may still read it
				c.desc = resource_desc(d.texture.width, d.texture.height, 1, d.texture.levels, typeless, 1, memory_heap::default_,
					resource_usage::shader_resource | resource_usage::copy_dest);
				if (!dev->create_resource(c.desc, nullptr, resource_usage::shader_resource, &c.layer.tex))
				{
					c.layer = Layer();
					c.desc = resource_desc();
					return false;
				}
				char name[96];
				std::snprintf(name, sizeof name, "Astra: the %s the game's upscaler takes", c.what);
				dev->set_resource_name(c.layer.tex, name);
				if (!dev->create_resource_view(c.layer.tex, resource_usage::shader_resource, resource_view_desc(typed), &c.layer.srv))
				{
					dev->destroy_resource(c.layer.tex); // never used by the GPU
					c.layer = Layer();
					c.desc = resource_desc();
					return false;
				}
				g_presentWork = true; // a new texture: bound once, at the next Present
				logf("layer: the %s the game's upscaler takes (%ux%u, format %u) is copied for her pass before it", c.what, d.texture.width,
					d.texture.height, uint32_t(d.texture.format));
			}
			if (g_presentWork)
				return false; // not bound yet: this pass goes without it
			const resource_usage was = resource_usage(state);
			if (was != resource_usage::copy_source)
				cmd->barrier(game, was, resource_usage::copy_source);
			cmd->barrier(c.layer.tex, resource_usage::shader_resource, resource_usage::copy_dest);
			cmd->copy_resource(game, c.layer.tex);
			cmd->barrier(c.layer.tex, resource_usage::copy_dest, resource_usage::shader_resource);
			if (was != resource_usage::copy_source)
				cmd->barrier(game, resource_usage::copy_source, was);
			c.w = w != 0 && w <= d.texture.width ? w : d.texture.width;
			c.h = h != 0 && h <= d.texture.height ? h : d.texture.height;
			c.game = game;
			c.state = was;
			c.copied = true;
			return true;
		}

		void say_mv_once(const char *fmt, ...)
		{
			if (g_mvWriteSaid)
				return;
			g_mvWriteSaid = true;
			char line[256];
			va_list args;
			va_start(args, fmt);
			std::vsnprintf(line, sizeof line, fmt, args);
			va_end(args);
			logf("%s", line);
		}
	}

	bool copy_input_depth(effect_runtime *runtime, command_list *cmd, uint64_t depth, uint32_t state, uint32_t w, uint32_t h)
	{
		return copy_input(runtime, cmd, g_inDepth, depth, state, w, h);
	}

	bool copy_input_mv(effect_runtime *runtime, command_list *cmd, uint64_t mv, uint32_t state, uint32_t w, uint32_t h)
	{
		return copy_input(runtime, cmd, g_inMv, mv, state, w, h);
	}

	bool write_input_mv(effect_runtime *runtime, command_list *cmd, uint32_t vp_w, uint32_t vp_h)
	{
		if (!g_motionPass || !g_inMv.copied || runtime == nullptr || cmd == nullptr)
			return false;
		bool on = true; // the effect's switch (the overlay, livetune)
		if (const effect_uniform_variable u = runtime->find_uniform_variable(kEffect, "HerMotion"); u.handle != 0)
			runtime->get_uniform_value_bool(u, &on, 1);
		if (!on)
			return false;
		// the effect's ASTRA_SIZED(AstraMotion_) of this pass's target size: ReShade makes a permutation per size
		char name[48];
		std::snprintf(name, sizeof name, "AstraMotion_%u_%u", vp_w, vp_h);
		resource_view srv = {0};
		if (const effect_texture_variable t = runtime->find_texture_variable(kEffect, name); t.handle != 0)
			runtime->get_texture_binding(t, &srv, nullptr);
		device *dev = cmd->get_device();
		const resource ours = srv.handle != 0 ? dev->get_resource_from_view(srv) : resource{0};
		if (ours.handle == 0)
		{
			say_mv_once("layer: the effect's %s is not found: her motion vectors are not written into the game's", name);
			return false;
		}
		const resource_desc o = dev->get_resource_desc(ours), g = dev->get_resource_desc(g_inMv.game);
		const uint32_t w = std::min({g_inMv.w, o.texture.width, g.texture.width}), h = std::min({g_inMv.h, o.texture.height, g.texture.height});
		if (format_to_typeless(o.texture.format) != format_to_typeless(g.texture.format) || w == 0 || h == 0)
		{
			say_mv_once("layer: the game's motion vectors (format %u) are not of the effect's format (%u): hers are not written into them",
				uint32_t(g.texture.format), uint32_t(o.texture.format));
			return false;
		}
		const subresource_box box{0, 0, 0, w, h, 1};
		const resource r[2] = {ours, g_inMv.game};
		const resource_usage from[2] = {resource_usage::shader_resource, g_inMv.state}, to[2] = {resource_usage::copy_source, resource_usage::copy_dest};
		cmd->barrier(2, r, from, to);
		cmd->copy_texture_region(ours, 0, &box, g_inMv.game, 0, &box);
		cmd->barrier(2, r, to, from);
		++g_mvWrites;
		say_mv_once("layer: her motion vectors are written into the game's (%ux%u, format %u) before its upscaler", w, h, uint32_t(g.texture.format));
		return true;
	}

	namespace
	{
		/// ReShade FX's name of a bloom format the effect can write back exactly (the copy back needs the same format).
		const char *fx_format(format f)
		{
			switch (format_to_typeless(f))
			{
			case format::r11g11b10_float: return "R11G11B10F";
			case format::r16g16b16a16_typeless: return "RGBA16F";
			case format::r32g32b32a32_typeless: return "RGBA32F";
			default: return nullptr;
			}
		}

		void say_bloom_once(bool &said, const char *fmt, ...)
		{
			if (said)
				return;
			said = true;
			char line[320];
			va_list args;
			va_start(args, fmt);
			std::vsnprintf(line, sizeof line, fmt, args);
			va_end(args);
			logf("%s", line);
		}
	}

	bool bloom_in(effect_runtime *runtime, command_list *cmd, uint64_t native, uint32_t state, uint32_t w, uint32_t h, uint32_t div)
	{
		g_bloomPass = false;
		g_bloom.copied = false;
		if (runtime == nullptr || cmd == nullptr || native == 0 || w == 0 || h == 0 || div == 0)
			return false;
		device *dev = cmd->get_device();
		if (runtime->get_device() != dev)
			return false;
		const resource game = {native};
		const resource_desc d = dev->get_resource_desc(game);
		const format typeless = format_to_typeless(d.texture.format);
		const format typed = format_to_default_typed(typeless);
		const char *fx = fx_format(d.texture.format);
		if (d.type != resource_type::texture_2d || d.texture.samples != 1 || d.texture.depth_or_layers != 1 || fx == nullptr ||
			w > d.texture.width || h > d.texture.height)
		{
			say_bloom_once(g_bloomSaid, "layer: the game's bloom (format %u, %ux%u) is no texture her effect can write back: it is not dimmed "
				"under her", uint32_t(d.texture.format), d.texture.width, d.texture.height);
			return false;
		}
		// D3D12: the barriers here are for the whole texture, and one with mips may have each in a state of its own
		if (dev->get_api() == device_api::d3d12 && d.texture.levels != 1)
		{
			say_bloom_once(g_bloomSaid, "layer: the game's bloom (format %u, %ux%u) has %u mip levels: it is not dimmed under her",
				uint32_t(d.texture.format), d.texture.width, d.texture.height, uint32_t(d.texture.levels));
			return false;
		}
		// the effect's own bloom texture is made for one divisor and one format: read what it was compiled with once (a
		// preset keeps them), and a new pair compiles it once more - nothing is dimmed until it has
		if (!g_bloomDefRead)
		{
			g_bloomDefRead = true;
			char v[16] = "";
			if (runtime->get_preprocessor_definition_for_effect(kEffect, "ASTRA_BLOOM_DIV", v))
				g_bloomDefDiv = uint32_t(std::strtoul(v, nullptr, 10));
			char f[16] = "";
			if (runtime->get_preprocessor_definition_for_effect(kEffect, "ASTRA_BLOOM_FORMAT", f) && f[0] != 0)
				std::snprintf(g_bloomDefFx, sizeof g_bloomDefFx, "%s", f);
		}
		if (div != g_bloomDefDiv || std::strcmp(fx, g_bloomDefFx) != 0)
		{
			char v[16];
			std::snprintf(v, sizeof v, "%u", div);
			runtime->set_preprocessor_definition_for_effect(kEffect, "ASTRA_BLOOM_DIV", v);
			runtime->set_preprocessor_definition_for_effect(kEffect, "ASTRA_BLOOM_FORMAT", fx);
			runtime->reload_effect_next_frame(kEffect);
			g_bloomDefDiv = div;
			std::snprintf(g_bloomDefFx, sizeof g_bloomDefFx, "%s", fx);
			logf("layer: the game's bloom is %ux%u (1/%u of the scene colour, format %u): her effect compiles once more for it", w, h, div,
				uint32_t(d.texture.format));
			return false;
		}
		InputCopy &c = g_bloom;
		if (c.layer.tex.handle == 0 || c.desc.texture.width != w || c.desc.texture.height != h || c.desc.texture.format != typeless)
		{
			retire(c.layer); // a frame in flight may still read it
			c.desc = resource_desc(w, h, 1, 1, typeless, 1, memory_heap::default_, resource_usage::shader_resource | resource_usage::copy_dest);
			if (!dev->create_resource(c.desc, nullptr, resource_usage::shader_resource, &c.layer.tex))
			{
				c.layer = Layer();
				c.desc = resource_desc();
				return false;
			}
			dev->set_resource_name(c.layer.tex, "Astra: the game's bloom, for her pass to dim");
			if (!dev->create_resource_view(c.layer.tex, resource_usage::shader_resource, resource_view_desc(typed), &c.layer.srv))
			{
				dev->destroy_resource(c.layer.tex); // never used by the GPU
				c.layer = Layer();
				c.desc = resource_desc();
				return false;
			}
			if (dev->get_api() == device_api::d3d12)
				g_presentWork = true;
			else
				bind_one(runtime, c.semantic, c.layer);
			logf("layer: the game's bloom (%ux%u of %ux%u, 1/%u of the scene colour, format %u) is dimmed under her before its tonemapper", w, h,
				d.texture.width, d.texture.height, div, uint32_t(d.texture.format));
		}
		const bool d3d12 = dev->get_api() == device_api::d3d12; // D3D11 has no transitions
		if (d3d12 && g_presentWork)
			return false; // not bound yet: this pass goes without it
		const resource_usage was = resource_usage(state);
		const subresource_box box{0, 0, 0, w, h, 1};
		if (d3d12)
		{
			const resource r[2] = {game, c.layer.tex};
			const resource_usage from[2] = {was, resource_usage::shader_resource}, to[2] = {resource_usage::copy_source, resource_usage::copy_dest};
			cmd->barrier(2, r, from, to);
		}
		cmd->copy_texture_region(game, 0, &box, c.layer.tex, 0, nullptr);
		if (d3d12)
		{
			const resource r[2] = {game, c.layer.tex};
			const resource_usage from[2] = {resource_usage::copy_source, resource_usage::copy_dest}, to[2] = {was, resource_usage::shader_resource};
			cmd->barrier(2, r, from, to);
		}
		c.game = game;
		c.state = was;
		c.w = w;
		c.h = h;
		c.copied = true;
		g_bloomDiv = div;
		g_bloomPass = true;
		return true;
	}

	bool bloom_out(effect_runtime *runtime, command_list *cmd, uint32_t vp_w, uint32_t vp_h)
	{
		const bool was_on = g_bloomPass && g_bloom.copied;
		g_bloomPass = false;
		if (!was_on || runtime == nullptr || cmd == nullptr)
			return false;
		// the effect's AstraBloomOut of this pass's target size (ASTRA_SIZED: ReShade makes a permutation per size)
		char name[48];
		std::snprintf(name, sizeof name, "AstraBloomOut_%u_%u", vp_w, vp_h);
		resource_view srv = {0};
		if (const effect_texture_variable t = runtime->find_texture_variable(kEffect, name); t.handle != 0)
			runtime->get_texture_binding(t, &srv, nullptr);
		device *dev = cmd->get_device();
		const resource ours = srv.handle != 0 ? dev->get_resource_from_view(srv) : resource{0};
		if (ours.handle == 0)
		{
			say_bloom_once(g_bloomOutSaid, "layer: the effect's %s is not found: the game's bloom is not dimmed under her", name);
			return false;
		}
		const resource_desc o = dev->get_resource_desc(ours), g = dev->get_resource_desc(g_bloom.game);
		if (format_to_typeless(o.texture.format) != format_to_typeless(g.texture.format) || o.texture.width < g_bloom.w ||
			o.texture.height < g_bloom.h || g.texture.width < g_bloom.w || g.texture.height < g_bloom.h)
		{
			say_bloom_once(g_bloomOutSaid, "layer: the effect's %s (%ux%u, format %u) does not fit the game's bloom (%ux%u, format %u): it is not "
				"dimmed under her", name, o.texture.width, o.texture.height, uint32_t(o.texture.format), g_bloom.w, g_bloom.h,
				uint32_t(g.texture.format));
			return false;
		}
		const bool d3d12 = dev->get_api() == device_api::d3d12;
		const subresource_box box{0, 0, 0, g_bloom.w, g_bloom.h, 1};
		const resource r[2] = {ours, g_bloom.game};
		const resource_usage from[2] = {resource_usage::shader_resource, g_bloom.state}, to[2] = {resource_usage::copy_source, resource_usage::copy_dest};
		if (d3d12)
			cmd->barrier(2, r, from, to);
		cmd->copy_texture_region(ours, 0, &box, g_bloom.game, 0, &box);
		if (d3d12)
			cmd->barrier(2, r, to, from);
		++g_bloomWrites;
		return true;
	}

	unsigned long long bloom_writes()
	{
		return g_bloomWrites;
	}

	void shown_at_present(command_queue *queue, swapchain *swap)
	{
		if (over_pass())
			return;
		if (swap != nullptr) // every Present, before its effects run
		{
			const color_space cs = swap->get_color_space();
			g_shownAs = int(cs == color_space::scrgb ? tone::Shown::scrgb : cs == color_space::hdr10_pq ? tone::Shown::pq : tone::Shown::srgb);
			static std::atomic<int> said{-1}, times{0};
			if (said.exchange(int(cs)) != int(cs) && times++ < 20)
				logf("layer: the game presents in colour space %u (1 sRGB, 2 scRGB, 3 HDR10, 4 HLG), format %u", uint32_t(cs),
					swap->get_current_back_buffer().handle != 0 ? uint32_t(swap->get_device()->get_resource_desc(swap->get_current_back_buffer()).texture.format) : 0u);
		}
		const bool ran = g_inputRan;
		g_inputRan = false;
		// no pass into the upscaler's input since the present before: nothing to pair the picture with - and the pair made
		// then stands (frame generation presents twice and more per pass: dropped here, the curve was never measured, and
		// she came dark and brown through the model's)
		if (!ran)
			return;
		g_shownPair = false;
		if (queue == nullptr || swap == nullptr)
			return;
		device *dev = swap->get_device();
		if (dev == nullptr || dev->get_api() != device_api::d3d12)
			return;
		const resource bb = swap->get_current_back_buffer();
		if (bb.handle == 0)
			return;
		const resource_desc d = dev->get_resource_desc(bb);
		const format typeless = format_to_typeless(d.texture.format);
		const format typed = format_to_default_typed(typeless, 0); // the values as stored (an sRGB picture stays encoded)
		if (d.type != resource_type::texture_2d || d.texture.samples != 1 || typed == typeless)
		{
			if (!g_shownFailSaid)
			{
				g_shownFailSaid = true;
				logf("layer: the presented picture (format %u, %u samples) cannot be copied: the game's tone curve is not measured",
					uint32_t(d.texture.format), uint32_t(d.texture.samples));
			}
			return;
		}
		if (g_shown.tex.handle == 0 || g_shownDesc.texture.width != d.texture.width || g_shownDesc.texture.height != d.texture.height ||
			g_shownDesc.texture.levels != d.texture.levels || g_shownDesc.texture.depth_or_layers != d.texture.depth_or_layers ||
			g_shownDesc.texture.format != typeless)
		{
			retire(g_shown); // a frame in flight may still read it
			g_shownDesc = resource_desc(d.texture.width, d.texture.height, d.texture.depth_or_layers, d.texture.levels, typeless, 1,
				memory_heap::default_, resource_usage::shader_resource | resource_usage::copy_dest);
			if (!dev->create_resource(g_shownDesc, nullptr, resource_usage::shader_resource, &g_shown.tex))
			{
				g_shown = Layer();
				g_shownDesc = resource_desc();
				return;
			}
			dev->set_resource_name(g_shown.tex, "Astra: the picture the game presented, for its tone curve");
			if (!dev->create_resource_view(g_shown.tex, resource_usage::shader_resource, resource_view_desc(typed), &g_shown.srv))
			{
				dev->destroy_resource(g_shown.tex); // never used by the GPU
				g_shown = Layer();
				g_shownDesc = resource_desc();
				return;
			}
			g_shownBind = true; // bound at the next run of the effects
			logf("layer: the presented picture (%ux%u, format %u) is copied after her passes into the upscaler's input: the game's tone "
				 "curve is measured from it",
				d.texture.width, d.texture.height, uint32_t(d.texture.format));
		}
		command_list *cmd = queue->get_immediate_command_list();
		if (cmd == nullptr)
			return;
		const resource r[2] = {bb, g_shown.tex};
		const resource_usage from[2] = {resource_usage::present, resource_usage::shader_resource};
		const resource_usage to[2] = {resource_usage::copy_source, resource_usage::copy_dest};
		cmd->barrier(2, r, from, to);
		cmd->copy_resource(bb, g_shown.tex);
		cmd->barrier(2, r, to, from);
		g_shownPair = !g_shownBind; // a texture made just now is bound at the next run: paired from the one after
	}

	unsigned long long tone_pairs()
	{
		return g_tonePairs;
	}

	void set_in_picture(bool held)
	{
		g_inPicture = held;
	}

	void set_tone_wanted(bool wanted)
	{
		g_toneWanted = wanted;
	}

	bool depth_size(uint32_t &w, uint32_t &h)
	{
		const uint64_t size = g_depthSize;
		w = uint32_t(size >> 32);
		h = uint32_t(size);
		return w != 0 && h != 0;
	}

	bool tone_ready()
	{
		return g_toneLut.tex.handle != 0;
	}

	float &tone_exposure()
	{
		return g_toneExposure;
	}

	unsigned long long her_runs()
	{
		return g_herRuns;
	}

	void set_frames_at(const char *where)
	{
		if (!g_reopen.ask(over_pass(), where))
			return;
		// "/dev/shm/name" (Linux: the file, seen by Wine under Z:) or a Win32 mapping name ("Local\\name")
		wchar_t name[128] = L"", path[260] = L"";
		if (where[0] == '/')
		{
			const int n = std::swprintf(path, 260, L"Z:%hs", where);
			for (int i = 0; i < n; ++i)
				if (path[i] == L'/')
					path[i] = L'\\';
			std::swprintf(name, 128, L"Local\\%hs", std::strrchr(where, '/') + 1);
		}
		else
			std::swprintf(name, 128, L"%hs", where);
		wcscpy_s(g_name, name);
		wcscpy_s(g_path, path);
		g_named = true;
		close_mapping(); // at every hello, even the same name: a restarted engine's ring is a new file
		g_nextOpen = 0;
		std::snprintf(g_status, sizeof(g_status), "ring: %s (not mapped yet)", where);
		logf("layer: the engine's frames are at %s", where);
	}

	void let_go_of_frames()
	{
		if (!g_reopen.ask(over_pass()))
			return;
		g_named = false; // nothing is mapped until the reply names the ring again
		close_mapping();
		std::snprintf(g_status, sizeof(g_status), "ring: let go, a larger one asked for");
		logf("layer: let go of the engine's frames (a larger ring asked for)");
	}

	void set_host(const view::Pose &host, float near_m, float far_m)
	{
		std::lock_guard<std::mutex> lock(g_lock);
		g_host = host;
		g_hostNear = near_m > 0.0f ? near_m : 0.1f;
		g_hostFar = far_m;
	}

	void set_engine_dark(float share)
	{
		g_engineDark = share;
	}

	void set_shadow(float strength)
	{
		std::lock_guard<std::mutex> lock(g_lock);
		g_shadow = strength;
	}

	void expect_frame(unsigned long long cam_id)
	{
		g_wantFrame = cam_id;
	}

	float &wait_ms()
	{
		return g_waitMs;
	}

	unsigned long long wait_timeouts()
	{
		return g_waitTimeouts;
	}

	unsigned long long frames()
	{
		return g_frames;
	}

	const char *status()
	{
		return g_status;
	}
}
