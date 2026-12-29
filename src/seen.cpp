#include "seen.h"
#include "log.h"
#include "pretone_rules.h"
#include <reshade.hpp>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

using namespace reshade::api;

namespace seen
{
	namespace
	{
		constexpr uint32_t kTexels = 2, kBytes = kTexels * 16; // RGBA32F
		constexpr uint64_t kEvery = 3;                         // presents between two copies: the engine eases, ~20 a second is plenty

		struct Slot
		{
			resource to = {0};
			uint64_t frame = 0;
			bool out = false; // a copy into it is on its way
		};
		Slot g_slots[pretone_rules::kGpuFrames / kEvery + 2];
		bool g_buffers = false; // the slots are buffers (Direct3D 12, Vulkan), or textures the CPU maps (Direct3D 11)
		bool g_off = false;     // this device cannot: said once
		uint64_t g_last = 0;

		std::mutex g_mutex; // the reading: written by the pass's thread, read by the present's
		light_rules::Seen g_seen;
		bool g_nearKnown = false, g_allKnown = false;

		void forget()
		{
			const std::lock_guard<std::mutex> lock(g_mutex);
			g_nearKnown = g_allKnown = false;
		}

		void take(const float *v)
		{
			for (uint32_t i = 0; i < kTexels * 4; ++i)
				if (!std::isfinite(v[i]))
					return;
			const std::lock_guard<std::mutex> lock(g_mutex);
			if (v[3] > 0.5f)
			{
				std::memcpy(g_seen.near_her, v, sizeof g_seen.near_her);
				g_nearKnown = true;
			}
			if (v[7] > 0.5f)
			{
				std::memcpy(g_seen.all, v + 4, sizeof g_seen.all);
				g_allKnown = true;
			}
		}

		void read(device *dev, Slot &s)
		{
			s.out = false;
			if (g_buffers)
			{
				void *p = nullptr;
				if (!dev->map_buffer_region(s.to, 0, kBytes, map_access::read_only, &p) || p == nullptr)
					return;
				take(static_cast<const float *>(p));
				dev->unmap_buffer_region(s.to);
				return;
			}
			subresource_data d = {};
			if (!dev->map_texture_region(s.to, 0, nullptr, map_access::read_only, &d) || d.data == nullptr)
				return;
			take(static_cast<const float *>(d.data));
			dev->unmap_texture_region(s.to, 0);
		}

		bool make(device *dev, Slot &s)
		{
			if (s.to.handle != 0)
				return true;
			const resource_desc desc = g_buffers ? resource_desc(256, memory_heap::readback, resource_usage::copy_dest)
				: resource_desc(kTexels, 1, 1, 1, format::r32g32b32a32_float, 1, memory_heap::readback, resource_usage::copy_dest);
			if (dev->create_resource(desc, nullptr, resource_usage::copy_dest, &s.to))
				return true;
			s.to = {0};
			return false;
		}
	}

	void after_effects(effect_runtime *runtime, command_list *cmd, uint64_t frame)
	{
		if (g_off || runtime == nullptr || cmd == nullptr)
			return;
		device *dev = runtime->get_device();
		Slot *free = nullptr;
		for (Slot &s : g_slots)
		{
			if (s.out && frame < s.frame) // the count started over
				s.frame = frame;
			if (s.out && frame >= s.frame + pretone_rules::kGpuFrames)
				read(dev, s);
			if (!s.out)
				free = &s;
		}
		if (free == nullptr || (frame >= g_last && frame < g_last + kEvery))
			return;
		const effect_texture_variable t = runtime->find_texture_variable("AstraPassthrough.fx", "AstraSeenTex");
		resource_view srv = {0};
		if (t.handle != 0)
			runtime->get_texture_binding(t, &srv, nullptr);
		const resource from = srv.handle != 0 ? dev->get_resource_from_view(srv) : resource{0};
		if (from.handle == 0)
			return; // not loaded yet
		g_buffers = dev->check_capability(device_caps::copy_buffer_to_texture);
		if (!make(dev, *free))
		{
			g_off = true;
			forget();
			logf("seen: what the picture shows around her cannot be read back on this device: the effect goes on darkening her");
			return;
		}
		cmd->barrier(from, resource_usage::shader_resource, resource_usage::copy_source);
		if (g_buffers)
			cmd->copy_texture_to_buffer(from, 0, nullptr, free->to, 0);
		else
			cmd->copy_resource(from, free->to);
		cmd->barrier(from, resource_usage::copy_source, resource_usage::shader_resource);
		free->out = true;
		free->frame = g_last = frame;
	}

	bool latest(light_rules::Seen &out)
	{
		const std::lock_guard<std::mutex> lock(g_mutex);
		if (!g_nearKnown || !g_allKnown)
			return false;
		out = g_seen;
		return true;
	}

	void destroy(device *dev)
	{
		for (Slot &s : g_slots)
		{
			if (s.to.handle != 0)
				dev->destroy_resource(s.to);
			s = Slot();
		}
		g_off = false;
		g_last = 0;
	}
}
