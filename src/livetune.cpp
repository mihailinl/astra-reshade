#include "livetune.h"
#include "hello_rules.h"
#include "link.h"
#include "log.h"
#include "upscaler.h"
#include <windows.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <vector>
#include <reshade.hpp>

using namespace reshade::api;

namespace
{
	constexpr const char *kEffect = "AstraPassthrough.fx";
	std::wstring g_tune, g_fx;
	ULONGLONG g_nextCheck = 0;
	uint64_t g_tuneStamp = 0, g_fxStamp = 0;
	std::map<std::string, std::string> g_values; // name -> value text, as the file has them
	std::string g_retrace;
	std::string g_room;

	/// The file's last write time; 0: no such file.
	uint64_t stamp(const std::wstring &path)
	{
		WIN32_FILE_ATTRIBUTE_DATA a;
		if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a))
			return 0;
		return (uint64_t(a.ftLastWriteTime.dwHighDateTime) << 32) | a.ftLastWriteTime.dwLowDateTime;
	}

	std::string trim(const std::string &s)
	{
		const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
		return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
	}

	std::map<std::string, std::string> read_tune()
	{
		std::map<std::string, std::string> out;
		std::ifstream f(g_tune);
		std::string line;
		while (std::getline(f, line))
		{
			line = trim(line);
			if (line.empty() || line[0] == ';' || line[0] == '#' || line[0] == '[')
				continue;
			const size_t eq = line.find('=');
			if (eq != std::string::npos)
				out[trim(line.substr(0, eq))] = trim(line.substr(eq + 1));
		}
		return out;
	}

	void apply(effect_runtime *runtime, const std::string &name, const std::string &value)
	{
		const effect_uniform_variable v = runtime->find_uniform_variable(kEffect, name.c_str());
		if (v.handle == 0)
		{
			logf("tune: %s has no uniform %s", kEffect, name.c_str());
			return;
		}
		std::vector<double> n;
		std::stringstream ss(value);
		std::string part;
		while (std::getline(ss, part, ','))
			n.push_back(std::strtod(trim(part).c_str(), nullptr));
		if (n.empty() || n.size() > 4)
		{
			logf("tune: %s = \"%s\": one to four numbers", name.c_str(), value.c_str());
			return;
		}
		format base = format::unknown;
		runtime->get_uniform_variable_type(v, &base);
		if (base == format::r32_float)
		{
			float f[4] = {};
			for (size_t i = 0; i < n.size(); ++i)
				f[i] = float(n[i]);
			runtime->set_uniform_value_float(v, f, n.size());
		}
		else if (base == format::r32_sint || base == format::r32_uint)
		{
			int32_t x[4] = {};
			for (size_t i = 0; i < n.size(); ++i)
				x[i] = int32_t(n[i]);
			runtime->set_uniform_value_int(v, x, n.size());
		}
		else
		{
			bool b[4] = {};
			for (size_t i = 0; i < n.size(); ++i)
				b[i] = n[i] != 0.0;
			runtime->set_uniform_value_bool(v, b, n.size());
		}
		logf("tune: %s = %s", name.c_str(), value.c_str());
	}

	void apply_all(effect_runtime *runtime)
	{
		for (const auto &kv : g_values)
			apply(runtime, kv.first, kv.second);
	}

	void on_begin_effects(effect_runtime *runtime, command_list *, resource_view, resource_view)
	{
		const ULONGLONG now = GetTickCount64();
		if (now < g_nextCheck)
			return;
		g_nextCheck = now + 250;
		const uint64_t t = stamp(g_tune);
		if (t == 0)
		{
			g_tuneStamp = 0;
			return; // no tune file: nothing is tuned, nothing is watched
		}
		if (t != g_tuneStamp)
		{
			g_tuneStamp = t;
			std::map<std::string, std::string> v = read_tune();
			if (const auto it = v.find("retrace"); it != v.end())
			{
				if (it->second != g_retrace)
				{
					g_retrace = it->second;
					upscaler::retrace();
					logf("tune: the upscaler's next events are logged again");
				}
				v.erase(it);
			}
			const auto room = v.find("EdgeRoom");
			if (const std::string said = room != v.end() ? room->second : ""; said != g_room)
			{
				g_room = said;
				const double r = said.empty() ? hello_rules::kEdgeRoom : std::strtod(said.c_str(), nullptr);
				enginelink::set_edge_room(r);
				logf("tune: she is drawn %.2f times as wide as the screen", r);
			}
			if (room != v.end())
				v.erase(room);
			for (const auto &kv : v)
				if (g_values[kv.first] != kv.second)
					apply(runtime, kv.first, kv.second);
			g_values = v;
		}
		const uint64_t f = stamp(g_fx);
		if (g_fxStamp == 0)
			g_fxStamp = f; // the effect as ReShade loaded it
		else if (f != 0 && f != g_fxStamp)
		{
			g_fxStamp = f;
			runtime->reload_effect_next_frame(kEffect);
			logf("tune: %s changed on disk: reloaded", kEffect);
		}
	}

	void on_reloaded_effects(effect_runtime *runtime)
	{
		if (g_tuneStamp != 0)
			apply_all(runtime); // the preset set its own values back
	}
}

namespace livetune
{
	void install(const std::wstring &dir)
	{
		g_tune = dir + L"astra-tune.ini";
		g_fx = dir + L"astra-reshade\\Shaders\\" + std::wstring(kEffect, kEffect + std::strlen(kEffect));
		reshade::register_event<reshade::addon_event::reshade_begin_effects>(on_begin_effects);
		reshade::register_event<reshade::addon_event::reshade_reloaded_effects>(on_reloaded_effects);
	}
}
