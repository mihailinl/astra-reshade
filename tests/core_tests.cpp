// Native tests of the add-on's portable core: the pipe's line protocol, the provider's seqlocked state, the
// camera math and the frame-ring reader (crop included). Run: tests/run.sh (any Linux/macOS clang++ or g++).
#include "carry.h"
#include "camera_pace.h"
#include "config.h"
#include "config_rules.h"
#include "cue_rules.h"
#include "feet_rules.h"
#include "frame_meta.h"
#include "upscaler_rules.h"
#include "hello_rules.h"
#include "light_rules.h"
#include "lines.h"
#include "outbox.h"
#include "passfind.h"
#include "present_pace.h"
#include "pretone_rules.h"
#include "provider_core.h"
#include "ring.h"
#include "tone.h"
#include "view.h"
#include "wait_rules.h"
#include <random>
#include <array>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

static int g_failed = 0, g_checks = 0;
#define CHECK(x)                                                                                                                                     \
	do                                                                                                                                               \
	{                                                                                                                                                \
		++g_checks;                                                                                                                                  \
		if (!(x))                                                                                                                                    \
		{                                                                                                                                            \
			++g_failed;                                                                                                                              \
			std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x);                                                                                 \
		}                                                                                                                                            \
	} while (0)

static bool near(double a, double b, double eps = 1e-4)
{
	return std::fabs(a - b) <= eps;
}

// ---- lines -------------------------------------------------------------------------------------------------

struct Recorder : lines::Sink
{
	std::vector<std::string> calls;
	double pos[3] = {};
	float fwd[3] = {}, up[3] = {}, vel[3] = {}, fov = 0, aspect = 0, near_m = 0, far_m = -1, speed = 0, scale = 0, value = 0;
	float turn[4] = {};
	unsigned long long frame = 0;
	int horizontal = -1, airborne = -1;
	std::string a, b;
	double clock_s = std::numeric_limits<double>::quiet_NaN();
	void clock(double s) override { clock_s = s; }
	void camera(unsigned long long f, const double p[3], const float fw[3], const float u[3], float fv, int h, float asp, float n, float fa) override
	{
		calls.push_back("camera");
		far_m = fa;
		frame = f;
		std::memcpy(pos, p, sizeof(pos));
		std::memcpy(fwd, fw, sizeof(fwd));
		std::memcpy(up, u, sizeof(up));
		fov = fv;
		horizontal = h;
		aspect = asp;
		near_m = n;
	}
	void avatar(const double p[3], const float fw[3], const float u[3], const float v[3], float s, int air, float sc) override
	{
		calls.push_back("avatar");
		std::memcpy(pos, p, sizeof(pos));
		std::memcpy(fwd, fw, sizeof(fwd));
		std::memcpy(up, u, sizeof(up));
		std::memcpy(vel, v, sizeof(vel));
		speed = s;
		airborne = air;
		scale = sc;
	}
	void anchor(const char *p) override
	{
		calls.push_back("anchor");
		a = p;
	}
	void carried(int on) override { calls.push_back(on ? "carried1" : "carried0"); }
	void rebase(const float *t) override
	{
		calls.push_back(t ? "rebase_turn" : "rebase");
		for (int i = 0; t && i < 4; ++i)
			turn[i] = t[i];
	}
	void look(const double *p) override
	{
		calls.push_back(p ? "look" : "look-none");
		for (int i = 0; p && i < 3; ++i)
			pos[i] = p[i];
	}
	void cut() override { calls.push_back("cut"); }
	void gather_file(const char *p) override
	{
		calls.push_back("gather_file");
		a = p;
	}
	void size_file(const char *p) override
	{
		calls.push_back("size_file");
		a = p;
	}
	void sizes_her(int on) override { calls.push_back(on ? "sizes_her1" : "sizes_her0"); }
	void param(const char *n, float v) override
	{
		calls.push_back("param");
		a = n;
		value = v;
	}
	void time(float s) override
	{
		calls.push_back("time");
		value = s;
	}
	void touch(const double *at, float r) override
	{
		calls.push_back(at ? "touch" : "touch-end");
		value = r;
		if (at)
			for (int i = 0; i < 3; ++i)
				pos[i] = at[i];
	}
	void visible(int on) override { calls.push_back(on ? "visible1" : "visible0"); }
	void light(const float t[3], const float c[3], float i, float v) override
	{
		calls.push_back("light");
		fwd[0] = t[0];
		vel[0] = c[0];
		speed = i;
		scale = v;
	}
	void cue(const char *k, const char *n) override
	{
		calls.push_back("cue");
		a = k;
		b = n;
	}
	void identity(const char *i, const char *g) override
	{
		calls.push_back("identity");
		a = i;
		b = g;
	}
	void engine(const char *e) override
	{
		calls.push_back("engine");
		a = e;
	}
	void message(const char *t) override
	{
		calls.push_back("message");
		a = t;
	}
};

static bool parse(Recorder &r, const char *line)
{
	return lines::parse(line, std::strlen(line), r);
}

/// Where she comes back to a body: the engine's message, the record a provider on the pipe reads, the file it may name.
static void test_gather()
{
	using namespace gather_rules;
	double at[3] = {9, 9, 9};
	CHECK(read("{\"t\":\"gather\",\"pos\":[1.5,-2,3e1]}", at) == Said::at && at[0] == 1.5 && at[1] == -2 && at[2] == 30);
	CHECK(read("{\"t\":\"gather\",\"pos\":null}", at) == Said::over);
	for (const char *no : {"{\"t\":\"gather\"}", "{\"t\":\"gather\",\"pos\":[1,2]}", "{\"t\":\"gather\",\"pos\":[1,2,3,4]}",
			 "{\"t\":\"gather\",\"pos\":[1,x,3]}", "{\"t\":\"gather\",\"pos\":[1,2,nan]}", "{\"t\":\"gather\",\"pos\":[", "{\"t\":\"hello\",\"pos\":[1,2,3]}", ""})
		CHECK(read(no, at) == Said::not_gather && at[0] == 1.5);

	Point p;
	CHECK(record(p).rfind("0 0 ", 0) == 0 && record(p).size() == kRecord && record(p).back() == '\n');
	p = {7, {-1234.5, 2, 30.25}, 499};
	CHECK(record(p).rfind("7 1 -1234.500 2.000 30.250 7 ", 0) == 0 && record(p).size() == kRecord);
	p.age_ms = kLateMs;
	CHECK(record(p).rfind("7 2 ", 0) == 0);
	p.pos[0] = p.pos[1] = p.pos[2] = 1e300; // no world has it: no place, and never a longer record
	CHECK(record(p).rfind("0 0 ", 0) == 0 && record(p).size() == kRecord);

	CHECK(file_ok("C:\\Temp\\astra-gather-Game.txt") && file_ok("Z:/tmp/astra-gather-1.txt"));
	for (const char *no : {"astra-gather-1.txt", "C:\\Temp\\notes.txt", "C:\\Temp\\astra-gather-1.exe", "\\\\host\\share\\astra-gather-1.txt",
			 "C:\\Temp\\astra-gather-1.txt\\x", "C:\\Temp\\astra-gather-1:s.txt", ""})
		CHECK(!file_ok(no));
}

static void test_size()
{
	using namespace size_rules;
	// what her engine says of it
	CHECK(of_reply("{\"t\":\"hello\",\"maxW\":2560,\"caps\":[\"cues\",\"size\"],\"bones_rev\":1,\"size\":1.2}") == 1.2f);
	CHECK(of_reply("{\"t\":\"hello\",\"maxW\":2560,\"caps\":[\"cues\"]}") == 1.0f); // an engine from before the word
	CHECK(is("{\"t\":\"size\",\"k\":0.8}") && of_message("{\"t\":\"size\",\"k\":0.8}") == 0.8f && !is("{\"t\":\"hello\",\"size\":2}"));
	for (const char *no : {"{\"t\":\"size\"}", "{\"t\":\"size\",\"k\":null}", "{\"t\":\"size\",\"k\":0}", "{\"t\":\"size\",\"k\":-2}",
			 "{\"t\":\"size\",\"k\":nan}", "{\"t\":\"size\",\"k\":inf}"})
		CHECK(of_message(no) == 1.0f);

	// one side multiplies, never both: before the provider says that it does, after it, and after it takes it back
	provider::State s;
	CHECK(s.size() == 1.0f && !s.set_size(1, 1));
	for (const float k : {0.5f, 1.0f, 2.0f})
	{
		s.set_size(k, 1);
		CHECK(s.size() == k);
		CHECK(near(sent_scale(1.1f, false, s.size()), 1.1f * k));         // it does not know the word
		CHECK(near(sent_scale(1.1f * s.size(), true, s.size()), 1.1f * k)); // it does
	}
	CHECK(s.set_size(2, 1.5f) && s.size() == 3.0f && !s.set_size(2, 1.5f)); // with the add-on's own
	CHECK(s.set_size(100, 100) && s.size() == kMost && s.set_size(NAN, 1) && s.size() == 1.0f);

	// the file for a provider on the pipe
	CHECK(record(3, 0.5f).rfind("3 0.5000 3 ", 0) == 0 && record(3, 0.5f).size() == kRecord && record(3, 0.5f).back() == '\n');
	CHECK(record(~0u, 4.0f).size() == kRecord && record(~0u, 4.0f).rfind("4294967295 4.0000 4294967295 ", 0) == 0);
	std::string path, first, now;
	const unsigned none = s.size_file(path, first);
	CHECK(path.empty() && !s.set_size_file("C:\\Temp\\astra-gather-1.txt") && !s.set_size_file("astra-size.txt"));
	CHECK(s.set_size_file("C:\\Temp\\astra-size-1.txt") && s.size_file(path, first) != none && path == "C:\\Temp\\astra-size-1.txt");
	const unsigned named = s.size_file(path, first);
	s.set_size(0.5f, 1);
	CHECK(s.size_file(path, now) == named && now != first); // a change: another number
	CHECK(s.set_size_file(nullptr) && s.size_file(path, now) != named && path.empty());

	// a new connection: nothing of her before the reply, nor before the provider has her at another size than it had
	Hold h;
	CHECK(!h.holds(0, 0));
	h.connected(1000);
	CHECK(h.holds(1001, 50));
	h.told(1010, 50, true, true);
	CHECK(h.holds(1011, 51) && h.holds(1030, 52) && !h.holds(1040, 53) && !h.holds(1041, 53));
	h.told(1100, 60, true, true); // the slider while she is there: nothing waits
	CHECK(!h.holds(1101, 60));
	h.connected(2000);
	h.told(2010, 70, false, true); // the size it had
	CHECK(!h.holds(2011, 70));
	h.connected(3000);
	h.told(3010, 80, true, false); // the add-on multiplies: the next placement has it
	CHECK(!h.holds(3011, 80));
	h.connected(4000);
	CHECK(h.holds(4000 + Hold::kMs - 1, 90) && !h.holds(4000 + Hold::kMs, 90)); // no reply at all
	h.connected(5000);
	h.told(5010, 90, true, true);
	CHECK(h.holds(5011, 90) && !h.holds(5010 + Hold::kMs, 90)); // a provider that places her no more
}

static void test_lines()
{
	Recorder r;
	CHECK(parse(r, "C 42 1000.5 2.25 -3 0 0 -1 0 1 0 90 h 1.7778 0.1"));
	CHECK(r.calls.back() == "camera" && r.frame == 42 && near(r.pos[0], 1000.5) && near(r.pos[2], -3) && near(r.fwd[2], -1) && near(r.fov, 90) &&
		r.horizontal == 1 && near(r.aspect, 1.7778) && near(r.near_m, 0.1) && r.far_m == 0.0f); // no far: an infinite projection
	CHECK(parse(r, "C 42 0 0 0 0 0 -1 0 1 0 45 v 0 0.2 4000"));
	CHECK(r.calls.back() == "camera" && near(r.near_m, 0.2) && near(r.far_m, 4000));
	CHECK(std::isnan(r.clock_s));
	CHECK(parse(r, "C 42 0 0 0 0 0 -1 0 1 0 45 v 0 0.2 0 1234.56789") && near(r.clock_s, 1234.56789)); // the game's clock
	CHECK(!parse(r, "C 42 0 0 0 0 0 -1 0 1 0 45 v 0 0.2 4000 1 1")); // a field too many
	CHECK(!parse(r, "C 42 0 0 0 0 0 -1 0 1 0 45 v 0 0.2 far"));
	CHECK(parse(r, "C 43 0 0 0 0 0 -1 0 1 0 60 v 0 0\r"));
	CHECK(r.horizontal == 0 && r.frame == 43);
	CHECK(!parse(r, "C 44 0 0 0 0 0 -1 0 1 0 60 x 0 0"));    // axis
	CHECK(!parse(r, "C 44 0 0 0 0 0 -1 0 1 0 60 v 0"));      // a field short
	CHECK(!parse(r, "C 44 0 0 nan 0 0 -1 0 1 0 60 v 0 0"));  // not finite
	CHECK(!parse(r, "C 44 0 0 1e999 0 0 -1 0 1 0 60 v 0 0")); // overflow
	CHECK(!parse(r, "C -1x 0 0 0 0 0 -1 0 1 0 60 v 0 0"));
	CHECK(parse(r, "A 1 2 3 0 0 1 0 1 0 0.5 0 0 1.4 1 1.2"));
	CHECK(r.calls.back() == "avatar" && near(r.pos[1], 2) && near(r.vel[0], 0.5) && near(r.speed, 1.4) && r.airborne == 1 && near(r.scale, 1.2));
	CHECK(!parse(r, "A 1 2 3 0 0 1 0 1 0 0.5 0 0 1.4 1"));
	CHECK(parse(r, "N hips") && r.calls.back() == "anchor" && r.a == "hips");
	CHECK(!parse(r, "N") && !parse(r, "N hips feet"));
	CHECK(parse(r, "B 1") && r.calls.back() == "carried1");
	CHECK(parse(r, "B 0") && r.calls.back() == "carried0");
	CHECK(!parse(r, "B") && !parse(r, "B 2") && !parse(r, "B 1 1"));
	CHECK(parse(r, "F") && r.calls.back() == "rebase");
	CHECK(!parse(r, "F 1") && !parse(r, "F 0 0 1") && !parse(r, "F 0 0 0 1 0"));
	CHECK(parse(r, "F 0 0.0261769 0 0.9996573") && r.calls.back() == "rebase_turn" && near(r.turn[1], 0.0261769) && near(r.turn[3], 0.9996573));
	CHECK(parse(r, "F 0 0 0 1.004") && near(r.turn[3], 1)); // a hair off unit: normalised
	CHECK(!parse(r, "F 0 0 0 0") && !parse(r, "F 0 0 0 2") && !parse(r, "F 0 0 nan 1")); // no turn at all, or far off one
	CHECK(parse(r, "G 1.5 2 -3") && r.calls.back() == "look" && near(r.pos[0], 1.5) && near(r.pos[2], -3));
	CHECK(parse(r, "G") && r.calls.back() == "look-none");
	CHECK(parse(r, "D") && r.calls.back() == "cut" && !parse(r, "D 1"));
	CHECK(parse(r, "S C:\\Users\\a b\\Temp\\astra-gather-Some Game.txt\r") && r.calls.back() == "gather_file" &&
		r.a == "C:\\Users\\a b\\Temp\\astra-gather-Some Game.txt"); // spaces kept
	CHECK(!parse(r, "S") && !parse(r, ("S " + std::string(600, 'a')).c_str()));
	CHECK(parse(r, "Z C:\\Users\\a b\\Temp\\astra-size-Some Game.txt\r") && r.calls.back() == "size_file" &&
		r.a == "C:\\Users\\a b\\Temp\\astra-size-Some Game.txt");
	CHECK(parse(r, "Z 1") && r.calls.back() == "sizes_her1" && parse(r, "Z 0\r") && r.calls.back() == "sizes_her0" && !parse(r, "Z"));
	CHECK(!parse(r, "G 1 2") && !parse(r, "G 1 2 3 4") && !parse(r, "G 1 nan 3"));
	CHECK(parse(r, "K seated 1") && r.calls.back() == "param" && r.a == "seated" && near(r.value, 1));
	CHECK(parse(r, "K vspeed -2.5") && near(r.value, -2.5));
	CHECK(parse(r, "K vspeed null") && r.value != r.value); // NaN: hand it back to the set's default
	CHECK(!parse(r, "K vspeed") && !parse(r, "K vspeed fast") && !parse(r, "K vspeed inf"));
	CHECK(parse(r, "W 0.3") && r.calls.back() == "time" && near(r.value, 0.3));
	CHECK(parse(r, "W null") && r.calls.back() == "time" && r.value != r.value); // NaN: the world's own rate again
	CHECK(!parse(r, "W") && !parse(r, "W slow") && !parse(r, "W 0.3 1"));
	CHECK(parse(r, "H 1.5 2 -3 0.08") && r.calls.back() == "touch" && near(r.value, 0.08) && r.pos[0] == 1.5 && r.pos[2] == -3.0);
	CHECK(parse(r, "H") && r.calls.back() == "touch-end");
	CHECK(!parse(r, "H 1 2 3") && !parse(r, "H 1 2 3 x") && !parse(r, "H 1 2 3 0.1 9"));
	CHECK(parse(r, "V 0") && r.calls.back() == "visible0");
	CHECK(parse(r, "V 1") && r.calls.back() == "visible1");
	CHECK(parse(r, "L 0 1 0 1 0.9 0.8 1.0 0.5") && r.calls.back() == "light" && near(r.fwd[0], 0) && near(r.vel[0], 1) && near(r.scale, 0.5));
	CHECK(parse(r, "P seat") && r.a == "play" && r.b == "seat");
	CHECK(parse(r, "T unseat") && r.a == "trigger" && r.b == "unseat");
	CHECK(parse(r, "R") && r.a == "resume");
	CHECK(!parse(r, "P"));
	CHECK(parse(r, "I astra.unreal Scarlet Skips") && r.a == "astra.unreal" && r.b == "Scarlet Skips");
	CHECK(parse(r, "I astra.unreal Scarlet Skips\r") && r.b == "Scarlet Skips");
	CHECK(parse(r, "E unreal") && r.calls.back() == "engine" && r.a == "unreal");
	CHECK(!parse(r, "E") && !parse(r, "E unreal 5"));
	CHECK(parse(r, "M hello there  world") && r.a == "hello there  world");
	CHECK(parse(r, "M") && r.a.empty());
	CHECK(!parse(r, "X 1 2"));
	CHECK(!parse(r, "CC 1"));
	CHECK(!parse(r, ""));

	// the splitter: lines across reads, an overlong line dropped whole
	Recorder s;
	lines::Splitter sp;
	const char *part1 = "V 0\nP se", *part2 = "at\nR\n";
	CHECK(sp.feed(part1, std::strlen(part1), s) == 0);
	CHECK(sp.feed(part2, std::strlen(part2), s) == 0);
	CHECK(s.calls.size() == 3 && s.calls[1] == "cue" && s.calls[2] == "cue" && s.a == "resume");
	std::string longline(2000, 'M');
	longline += "\nV 1\n";
	CHECK(sp.feed(longline.data(), longline.size(), s) == 1);
	CHECK(s.calls.back() == "visible1");
	CHECK(sp.feed("Z\n", 2, s) == 1);
}

// ---- provider core -----------------------------------------------------------------------------------------

static void test_provider()
{
	provider::CameraRing ring;
	provider::Camera c;
	CHECK(!ring.get(0, c));
	for (int i = 0; i < 40; ++i)
	{
		provider::Camera w;
		w.frame = 1000 + i;
		ring.push(w);
	}
	CHECK(ring.count() == 40);
	CHECK(ring.get(0, c) && c.frame == 1039 && c.index == 39);
	CHECK(ring.get(1, c) && c.frame == 1038);
	CHECK(ring.get(3, c) && c.frame == 1036);
	CHECK(ring.get(100, c) && c.frame >= 1040 - provider::CameraRing::kSlots + 2); // clamped to the oldest still held

	// get_by_age: camera_pace.h's fix (0.2.5) - pick by wall-clock AGE, never a push-count index. An empty
	// ring: nothing to find.
	{
		provider::CameraRing r2;
		provider::Camera out;
		CHECK(!r2.get_by_age(1000, 50, out));
	}
	// a push every present at 60 Hz (~17 ms apart, Scarlet Skips' validated case): asking for "at least one
	// present's worth old" (~17 ms) lands on the SECOND-newest push, not several pushes back - "delay ~= 1
	// frame" for a game pushing every present
	{
		provider::CameraRing r2;
		int64_t t = 0;
		for (int i = 0; i < 20; ++i)
		{
			t += 17;
			provider::Camera w;
			w.frame = uint64_t(i);
			w.at_ms = t;
			r2.push(w);
		}
		provider::Camera out;
		CHECK(r2.get_by_age(t, 17, out) && out.frame == 18 && t - out.at_ms >= 17 && t - out.at_ms < 2 * 17);
		// no delay asked (age 0): the newest
		CHECK(r2.get_by_age(t, 0, out) && out.frame == 19);
		// every held camera fresher than asked (the ring holds ~14 pushes, 238 ms here): the OLDEST held one,
		// the nearest to the asked age - never the newest (which would be the furthest from it)
		CHECK(r2.get_by_age(t, 1000, out) && out.frame == 6 && t - out.at_ms == 13 * 17);
	}
	// a push every 7th present (~117 ms apart, a sparse provider - not any game measured so far: Poppy Playtime
	// and Mecha Chameleon push on 60-98% of presents): asking for the
	// camera_pace.h ceiling's worth old (100 ms) never walks back MORE than one push, however sparse the
	// provider is - the bug this replaces (a push-count fed a RATE) grew the age with the SQUARE of the ratio
	{
		provider::CameraRing r2;
		int64_t t = 0;
		uint64_t pushed = 0;
		for (int i = 0; i < 140; ++i)
		{
			t += 17;
			if (i % 7 != 6)
				continue;
			provider::Camera w;
			w.frame = pushed;
			w.at_ms = t;
			r2.push(w);
			++pushed;
		}
		provider::Camera out;
		CHECK(r2.get_by_age(t, 100, out));
		// at most one push staler than the newest (never several): the newest held frame is `pushed - 1`
		CHECK(out.frame + 1 >= pushed - 1);
		CHECK(t - out.at_ms < 2 * 117); // bounded by ~one push gap, not several (the old bug: several hundred ms more)
	}

	// a writer hammering one value never shows the reader half of a write
	struct Pair
	{
		uint64_t a, b[8];
	};
	provider::SeqLocked<Pair> v;
	std::atomic<bool> stop{false};
	std::thread writer([&] {
		for (uint64_t i = 1; !stop; ++i)
		{
			Pair p;
			p.a = i;
			for (auto &x : p.b)
				x = i * 3;
			v.write(p);
		}
	});
	int torn = 0, reads = 0;
	// 200000 tries, and on until one read lands (a loaded machine can starve the reader that long)
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	for (int i = 0; i < 200000 || (reads == 0 && std::chrono::steady_clock::now() < until); ++i)
	{
		Pair p;
		if (v.read(p))
		{
			++reads;
			for (auto x : p.b)
				if (x != p.a * 3)
					++torn;
		}
	}
	stop = true;
	writer.join();
	CHECK(torn == 0);
	CHECK(reads > 0);

	CHECK(provider::valid_name("seat") && provider::valid_name("dance_mid") && provider::valid_name("a.b-c"));
	CHECK(!provider::valid_name("") && !provider::valid_name("se\"at") && !provider::valid_name("a b") && !provider::valid_name(std::string(65, 'a').c_str()));
	CHECK(provider::clean_text("Scarlet \"Skips\"\\\x01 ") == "Scarlet Skips");
	provider::State st;
	st.push_cue("play", "seat");
	st.push_cue("play", "bad\"name");
	st.push_cue("fly", "x");
	st.push_cue("resume", "ignored");
	const auto cues = st.take_cues();
	CHECK(cues.size() == 2 && cues[0].name == "seat" && cues[1].kind == "resume" && cues[1].name.empty());
	CHECK(st.refused == 2);
	// her anchor and the provider's own parameters: sticky, validated, a handed-back one sent once as null
	CHECK(st.anchor() == "feet");
	CHECK(st.set_anchor("hips") && st.anchor() == "hips");
	CHECK(!st.set_anchor("hi\"ps") && !st.set_anchor("9lives") && st.anchor() == "hips");
	CHECK(st.set_anchor(nullptr) && st.anchor() == "feet");
	// carried (a car's seat): kept until changed
	CHECK(!st.carried());
	st.set_carried(true);
	CHECK(st.carried());
	st.set_carried(false);
	CHECK(!st.carried());
	// the game's engine, as declared: a name or nothing, kept until changed
	CHECK(st.engine().empty() && st.set_engine("unreal") && st.engine() == "unreal");
	CHECK(!st.set_engine("un\"real") && st.engine() == "unreal" && st.set_engine("") && st.engine().empty());
	CHECK(provider::valid_ident("seated") && provider::valid_ident("_x9") && !provider::valid_ident("a-b") && !provider::valid_ident(std::string(33, 'a').c_str()));
	CHECK(st.set_param("seated", 1.0f) && st.set_param("vspeed", -2.0f) && st.set_param("vspeed", -3.0f));
	CHECK(!st.set_param("speed", 1.0f) && !st.set_param("airborne", 0.0f) && !st.set_param("bad name", 1.0f) && !st.set_param("x", INFINITY));
	auto ps = st.take_params();
	CHECK(ps.size() == 2 && ps[0].name == "seated" && ps[1].name == "vspeed" && ps[1].value == -3.0f && !ps[1].clear);
	CHECK(st.take_params().size() == 2); // sticky: sent with every placement
	CHECK(st.set_param("seated", NAN));
	ps = st.take_params();
	CHECK(ps.size() == 2 && ps[0].name == "seated" && ps[0].clear);
	ps = st.take_params();
	CHECK(ps.size() == 1 && ps[0].name == "vspeed"); // handed back once, then forgotten
	CHECK(st.set_param("never_set", NAN) && st.take_params().size() == 1);
	for (int i = 0; i < 20; ++i)
		st.set_param(("p" + std::to_string(i)).c_str(), float(i));
	CHECK(st.take_params().size() == provider::kMaxParams);
	CHECK(st.refused == 2 + 2 + 1 + 4 + (20 - (provider::kMaxParams - 1))); // cues, anchors, an engine, params, the 17th on
	// how fast the world runs: nothing said is its own rate; a scale is kept until changed, bounded; NaN hands it back;
	// a negative or infinite one is refused and the last kept
	CHECK(st.time() != st.time());
	CHECK(st.set_time(0.3f) && st.time() == 0.3f && st.time() == 0.3f);
	CHECK(!st.set_time(-0.1f) && !st.set_time(INFINITY) && st.time() == 0.3f);
	CHECK(st.set_time(9.0f) && st.time() == provider::State::kMaxTime);
	CHECK(st.set_time(NAN) && st.time() != st.time());
	// a touch: a finite point and a radius within the engine's bound; no point is the end and always taken
	{
		const double at[3] = {1.0, 2.0, 3.0}, bad[3] = {1.0, NAN, 3.0};
		CHECK(provider::touch_ok(at, 0.08f) && provider::touch_ok(at, 0.0f) && provider::touch_ok(nullptr, -1.0f));
		CHECK(!provider::touch_ok(bad, 0.08f) && !provider::touch_ok(at, -0.01f) && !provider::touch_ok(at, 0.6f) && !provider::touch_ok(at, NAN));
	}
	// the present callback: one at a time, the last registration wins, NULL unregisters
	static int called = 0;
	struct Cb
	{
		static void one(void *c) { called += *static_cast<int *>(c); }
		static void two(void *) { called += 100; }
	};
	int ctx = 1;
	CHECK(st.present_callback().fn == nullptr);
	st.set_present_callback(&Cb::one, &ctx);
	provider::PresentCallback pc = st.present_callback();
	pc.fn(pc.context);
	CHECK(called == 1);
	st.set_present_callback(&Cb::two, nullptr);
	CHECK(st.present_callback().fn == &Cb::two);
	st.set_present_callback(nullptr, &ctx);
	CHECK(st.present_callback().fn == nullptr && st.present_callback().context == nullptr);
	const double good[3] = {1, 2, 3}, bad[3] = {1, NAN, 3};
	CHECK(provider::finite3(good) && !provider::finite3(bad));
	// an upright up is no "up" for the engine (it reads any up as a tilt and turns off her stepped turns)
	const float upright[3] = {0, 1, 0}, long_upright[3] = {0, 3, 0}, half_degree[3] = {0.0087f, 1, 0}, leaning[3] = {0.2f, 1, 0},
				zero[3] = {0, 0, 0}, nan_up[3] = {0, NAN, 0};
	CHECK(!provider::tilted(upright) && !provider::tilted(long_upright) && !provider::tilted(half_degree));
	CHECK(provider::tilted(leaning));
	CHECK(!provider::tilted(zero) && !provider::tilted(nan_up) && !provider::tilted(nullptr));

	// the frames' turn: kept as one from the first frame, the link sends the one since the frame it last sent in
	{
		provider::State fs;
		uint64_t epoch = 0;
		float now[4], since[4];
		fs.frame_now(epoch, now);
		CHECK(epoch == 0 && now[3] == 1 && provider::turn_none(now));
		const float h = std::sin(0.5f * 3.0f * 3.14159265f / 180.0f), c = std::cos(0.5f * 3.0f * 3.14159265f / 180.0f);
		const float about_y[4] = {0, h, 0, c}, about_x[4] = {h, 0, 0, c};
		fs.rebase(about_y);
		const float then[4] = {now[0], now[1], now[2], now[3]};
		fs.frame_now(epoch, now);
		provider::turn_since(now, then, since);
		CHECK(epoch == 1 && near(since[1], h) && near(since[3], c) && !provider::turn_none(since));
		fs.rebase(nullptr); // only the origin moved: the same axes, one more epoch
		fs.frame_now(epoch, since);
		CHECK(epoch == 2 && near(since[1], now[1]) && near(since[3], now[3]));
		// two frames between two placements: the turn since is both, the second after the first (about_x * about_y)
		const float before[4] = {now[0], now[1], now[2], now[3]};
		fs.rebase(about_y);
		fs.rebase(about_x);
		fs.frame_now(epoch, now);
		provider::turn_since(now, before, since);
		float both[4];
		provider::quat_mul(about_x, about_y, both);
		CHECK(epoch == 4 && near(since[0], both[0]) && near(since[1], both[1]) && near(since[2], both[2]) && near(since[3], both[3]));
		// the player's head goes with the placements until changed; a new frame forgets it (its numbers are the old one's)
		double head[3] = {};
		CHECK(!fs.look_now(head));
		fs.set_look(good);
		CHECK(fs.look_now(head) && head[0] == 1 && head[2] == 3);
		fs.rebase(about_y);
		CHECK(!fs.look_now(head));
		fs.set_look(good);
		fs.set_look(nullptr);
		CHECK(!fs.look_now(head));
		// where she gathers: one number for each, gone with the end of it and with a new frame
		CHECK(fs.gather_now(0).n == 0);
		fs.set_gather(good, fs.frame_epoch, 1000);
		const gather_rules::Point at = fs.gather_now(1400);
		CHECK(at.n == 1 && at.pos[0] == 1 && at.pos[2] == 3 && at.age_ms == 400 && gather_rules::state_of(at) == gather_rules::kGo);
		CHECK(gather_rules::state_of(fs.gather_now(1500)) == gather_rules::kLate && fs.gather_now(9000).n == 1);
		fs.set_gather(good, fs.frame_epoch, 9000); // no end between them: a new one all the same
		CHECK(fs.gather_now(9000).n == 2 && gather_rules::state_of(fs.gather_now(9000)) == gather_rules::kGo);
		fs.rebase(nullptr);
		CHECK(fs.gather_now(9000).n == 0);
		fs.set_gather(good, fs.frame_epoch, 9000);
		fs.set_gather(nullptr, 0, 9001);
		CHECK(fs.gather_now(9001).n == 0);
		// q and -q are one turn: kept with w >= 0
		const float minus[4] = {0, -h, 0, -c};
		float back[4];
		provider::quat_mul(minus, about_x, back);
		CHECK(back[3] >= 0);
	}
}

// ---- camera math -------------------------------------------------------------------------------------------

static void apply(const view::Pose &p, const float local[3], double world[3])
{
	for (int i = 0; i < 3; ++i)
		world[i] = p.pos[i] + p.col[0][i] * local[0] + p.col[1][i] * local[1] + p.col[2][i] * local[2];
}

static void test_view()
{
	view::Pose a;
	const double pa[3] = {10, 2, -5};
	const float f[3] = {0.3f, -0.2f, -1}, u[3] = {0.1f, 1, 0};
	CHECK(view::make_pose(pa, f, u, 0.5f, a));
	// orthonormal, right-handed: right x up = back
	float c[3];
	view::cross(a.col[0], a.col[1], c);
	CHECK(near(c[0], a.col[2][0]) && near(c[1], a.col[2][1]) && near(c[2], a.col[2][2]));
	for (int i = 0; i < 3; ++i)
		CHECK(near(a.col[i][0] * a.col[i][0] + a.col[i][1] * a.col[i][1] + a.col[i][2] * a.col[i][2], 1.0));
	// looking along f: -back is f normalised
	const float fl = std::sqrt(0.09f + 0.04f + 1.0f);
	CHECK(near(-a.col[2][0], 0.3 / fl) && near(-a.col[2][2], -1.0 / fl));
	const float parallel[3] = {0, 0, -2};
	view::Pose bad;
	CHECK(!view::make_pose(pa, parallel, parallel, 0.5f, bad));

	// warp: a point seen by the host camera, moved into the picture camera, equals that camera's own view of it
	view::Pose b;
	const double pb[3] = {9.5, 2.1, -4.0};
	const float fb[3] = {0.2f, -0.1f, -1}, ub[3] = {0, 1, 0.05f};
	CHECK(view::make_pose(pb, fb, ub, 0.45f, b));
	const view::Warp w = view::warp(a, b);
	CHECK(!w.identity);
	const float local[3] = {0.4f, -0.3f, -6.0f};
	double world[3];
	apply(a, local, world);
	float in_b[3];
	for (int i = 0; i < 3; ++i)
		in_b[i] = w.row[i][0] * local[0] + w.row[i][1] * local[1] + w.row[i][2] * local[2] + w.t[i];
	double back[3];
	apply(b, in_b, back);
	CHECK(near(back[0], world[0], 1e-3) && near(back[1], world[1], 1e-3) && near(back[2], world[2], 1e-3));
	CHECK(view::warp(a, a).identity);
	view::Pose wider = a; // the same camera, her picture's field wider than the screen's: no march through every pixel
	wider.tan_half_v = a.tan_half_v * 1.15f;
	CHECK(view::warp(a, wider).identity);
	carry::Carry moved;
	CHECK(view::warp(a, moved.pose(a)).identity);
	moved.to[0] = 0.5;
	CHECK(!view::warp(a, moved.pose(a)).identity);

	// fov: horizontal 90 at 16:9 -> vertical tan = 1 / 1.7778
	CHECK(near(view::tan_half_vertical(90.0f, true, 16.0f / 9.0f), 9.0 / 16.0));
	CHECK(near(view::tan_half_vertical(90.0f, false, 16.0f / 9.0f), 1.0));
}

// ---- the frame ring ----------------------------------------------------------------------------------------

struct FakeRing
{
	std::vector<uint8_t> mem;
	int slots = 6;
	int64_t stride = 0;
	template <typename T>
	void put(size_t at, T v)
	{
		std::memcpy(mem.data() + at, &v, sizeof(T));
	}
	FakeRing(uint32_t maxw, uint32_t maxh)
	{
		stride = int64_t(maxw) * maxh * 4 * 3 + 65536;
		mem.assign(ring::kHeader + size_t(stride) * slots, 0);
		put<uint32_t>(0, ring::kMagic);
		put<uint32_t>(4, 1);
		put<uint32_t>(8, 4096);
		put<uint32_t>(12, uint32_t(slots));
		put<int64_t>(16, stride);
		put<uint32_t>(24, maxw);
		put<uint32_t>(28, maxh);
		put<int32_t>(40, -1);
	}
	/// Publishes a frame into `slot`: a w x h picture; under crop only the rectangle's planes are written.
	void publish(int slot, int64_t counter, uint64_t host, uint32_t w, uint32_t h, bool crop, uint16_t rx, uint16_t ry, uint16_t rw, uint16_t rh)
	{
		const size_t desc = ring::kDescBase + ring::kDescStride * slot;
		const size_t base = ring::kHeader + size_t(stride) * slot;
		const uint32_t pw = crop ? rw : w, ph = crop ? rh : h;
		put<int64_t>(desc, 2 * counter);
		put<uint64_t>(desc + 16, host);
		put<uint32_t>(desc + 24, w);
		put<uint32_t>(desc + 28, h);
		put<float>(desc + 32, 0.05f);
		put<float>(desc + 36, 300.0f);
		put<float>(desc + 40, 50.0f);
		put<uint32_t>(desc + 44, 8 | 16 | (crop ? 128 : 0));
		put<uint16_t>(desc + 116, crop ? rx : 0);
		put<uint16_t>(desc + 118, crop ? ry : 0);
		put<uint16_t>(desc + 120, crop ? rw : 0);
		put<uint16_t>(desc + 122, crop ? rh : 0);
		for (uint32_t i = 0; i < pw * ph; ++i)
		{
			put<uint32_t>(base + 4 * i, 0xFF000000u | i);          // colour: alpha 255, a pixel index
			put<float>(base + size_t(pw) * ph * 4 + 4 * i, 2.5f); // depth
		}
		put<int32_t>(40, slot);
		put<int64_t>(32, counter);
	}
};

static bool plain_copy(void *d, const void *s, size_t n)
{
	std::memcpy(d, s, n);
	return true;
}

static FakeRing *g_tearing = nullptr;
static bool tearing_copy(void *d, const void *s, size_t n)
{
	std::memcpy(d, s, n);
	g_tearing->put<int64_t>(ring::kDescBase, 99 * 2); // the engine rewrote slot 0 while we copied
	return true;
}

static bool faulting_copy(void *, const void *, size_t)
{
	return false;
}

/// camera_pace::FrameLock: at 100 frames a second, with uneven frames, long ones, and pushes now and then on the other side
/// of her pass, the camera shown is the same one frame back at every present. By its age it is not, on the fine clock either.
static void test_frame_lock()
{
	const auto play = [](int64_t clock_step, double after, int &by_frame_wrong, int &by_age_wrong) {
		provider::CameraRing ring;
		camera_pace::FrameLock lock;
		camera_pace::PushPace pace;
		double t = 5000;
		const auto clock = [&](double at) { return int64_t(at) / clock_step * clock_step; };
		uint64_t seen = ~uint64_t(0);
		by_frame_wrong = by_age_wrong = 0;
		for (int i = 0; i < 3000; ++i)
		{
			const double step = i % 97 == 50 ? 34 : 10 + (i * 7 % 5 - 2) * 1.5; // 7..13 ms, now and then a long one
			const bool late = i % 40 == 7;                                     // this frame's push comes after her pass
			provider::Camera c;
			c.frame = 1000 + i;
			c.at_ms = clock(t);
			if (!late)
				ring.push(c);
			provider::Camera newest, shown;
			const int64_t now = clock(t + after);
			if (ring.get(0, newest))
			{
				pace.tick(newest.index != seen, now);
				seen = newest.index;
				lock.tick(newest.frame);
				uint64_t frame = 0;
				if (i > 100)
				{
					const uint64_t right = 1000 + i - 1;
					by_frame_wrong += !(lock.shown(frame) && ring.get_by_frame(frame, shown) && shown.frame == right);
					by_age_wrong += !(ring.get_by_age(now, pace.target_age_ms(), shown) && shown.frame == right);
				}
			}
			if (late)
				ring.push(c);
			t += step;
		}
	};
	int by_frame = 0, by_age = 0;
	play(16, 4, by_frame, by_age);
	CHECK(by_frame == 0 && by_age > 800); // of 2899: GetTickCount64
	play(1, 1, by_frame, by_age);
	CHECK(by_frame == 0 && by_age > 200); // ...a fine clock, and the pushes come right before her pass

	// a provider that pushes every third present, and a game that presents each frame twice: no usual difference, the age decides
	for (const bool twice : {false, true})
	{
		camera_pace::FrameLock lock;
		int known = 0;
		for (int i = 0; i < 600; ++i)
		{
			lock.tick(uint64_t(1000 + (twice ? i / 2 : i / 3)));
			uint64_t frame;
			known += lock.shown(frame);
		}
		CHECK(known == 0);
	}
	// one present more than frames (a loading screen): the new difference within a quarter of a second, and never none
	{
		camera_pace::FrameLock lock;
		int wrong = 0;
		for (int i = 0; i < 200; ++i)
		{
			const uint64_t newest = uint64_t(1000 + i - (i >= 100 ? 1 : 0));
			lock.tick(newest);
			uint64_t frame = 0;
			wrong += i >= 24 && !(lock.shown(frame) && frame == newest - 1);
		}
		CHECK(wrong > 0 && wrong <= 25);
	}
	// frames the game made and never presented (a hitch): never more than two frames back, and the usual one again soon
	for (const int lost : {1, 2, 5, 12})
	{
		camera_pace::FrameLock lock;
		int by_age = 0, two_back = 0, further = 0;
		for (int i = 0; i < 300; ++i)
		{
			const uint64_t newest = uint64_t(1000 + i + (i >= 200 ? lost : 0));
			lock.tick(newest);
			uint64_t frame = 0;
			if (i < 24)
				continue;
			if (!lock.shown(frame))
				++by_age;
			else if (frame != newest - 1)
				++(frame == newest - 2 ? two_back : further);
		}
		CHECK(further == 0 && by_age + two_back > 0 && by_age + two_back <= 24);
		CHECK((lost == 1) == (two_back > 0));
	}
	// a frame with no camera of its own takes the one before it; one long gone takes none
	{
		provider::CameraRing ring;
		provider::Camera c, out;
		for (const uint64_t f : {10, 11, 13, 14})
			c.frame = f, ring.push(c);
		CHECK(ring.get_by_frame(12, out) && out.frame == 11);
		CHECK(ring.get_by_frame(14, out) && out.frame == 14);
		CHECK(!ring.get_by_frame(9, out) && !ring.get_by_frame(90, out));
	}
}

/// camera_pace::PushPace: the measured camera_delay, in MILLISECONDS (0.2.5's fix of a 0.2.4 bug - "she
/// trails a camera turn by ~500 ms" in Poppy Playtime). 0.2.4's PushPace measured a RATE (presented frames
/// per push) but link.cpp fed it straight into CameraRing::get() as a push-COUNT index, so the wall-clock
/// staleness of the picked camera grew like gap^2/present_fps - quadratic in the push:present ratio, not the
/// intended ~1 present of staleness. PushPace now EMAs the wall-clock gap (ms) between pushes directly, and
/// CameraRing::get_by_age (test_provider, below) walks back by AGE, not count - at most one push staler than
/// asked for, never several, however rarely the provider pushes.
static void test_camera_pace()
{
	// never ticked: the untouched default is a plausible single-present guess (~17 ms at 60 Hz), so a
	// provider nobody has measured yet (or one with no camera at all) is not asked to wait at all really -
	// get_by_age below takes the oldest held camera when nothing is that old yet
	CHECK(camera_pace::PushPace{}.target_age_ms() == camera_pace::kDefaultTargetAgeMs);

	// a push every single presented frame at 60 Hz (today's easy case: the provider's own present callback
	// path, or a game whose engine tick keeps up with its presents) settles at ~one present's gap (~16-17 ms) -
	// matching the OLD default's intended one-ring-slot-back behaviour (Scarlet Skips' validated case)
	{
		camera_pace::PushPace p;
		int64_t t = 0;
		for (int i = 0; i < 200; ++i)
		{
			t += 17;
			p.tick(true, t);
		}
		CHECK(p.target_age_ms() >= 14 && p.target_age_ms() <= 20);
	}
	// a push every 7th presented frame at 60 Hz (~117 ms apart - an engine ticking far slower than the game
	// presents, ordinary for Unreal, the owner's own measured Mecha Chameleon ratio): the gap EMA tracks the
	// true ms apart, clamped to kAgeCeilingMs - never asked to grow past what a live capture already showed
	// is enough (see camera_pace.h), unlike the OLD count-based delay which had no ceiling derivation at all
	{
		camera_pace::PushPace p;
		int64_t t = 0;
		for (int i = 0; i < 1400; ++i)
		{
			t += 17;
			p.tick(i % 7 == 6, t);
		}
		CHECK(p.target_age_ms() == camera_pace::kAgeCeilingMs);
	}
	// mutation rule, confirmed RED against the OLD rate-as-count behaviour this replaces: a provider ticking
	// once every 7 presents must settle on a DIFFERENT (larger) target age than one ticking every present
	{
		camera_pace::PushPace steady, slow;
		int64_t t = 0;
		for (int i = 0; i < 1400; ++i)
		{
			t += 17;
			steady.tick(true, t);
			slow.tick(i % 7 == 6, t);
		}
		CHECK(slow.target_age_ms() > steady.target_age_ms());
	}
	// recovers when the provider speeds back up (a framerate change, a level load settling): the average is
	// not stuck at its worst-ever value
	{
		camera_pace::PushPace p;
		int64_t t = 0;
		for (int i = 0; i < 1400; ++i)
		{
			t += 17;
			p.tick(i % 7 == 6, t);
		}
		CHECK(p.target_age_ms() == camera_pace::kAgeCeilingMs);
		for (int i = 0; i < 200; ++i)
		{
			t += 17;
			p.tick(true, t);
		}
		CHECK(p.target_age_ms() < 30);
	}

	// a pause (a menu, a load) is not the provider's cadence: 200 pushes at 17 ms, a 17 s pause, then pushing again -
	// the measure stays ~17 ms, never the 100 ms ceiling (Poppy Playtime, 2026-10-20: "camera delay 100 ms" after a pause)
	{
		camera_pace::PushPace p;
		int64_t t = 0;
		for (int i = 0; i < 200; ++i)
			p.tick(true, t += 17);
		p.tick(true, t += 17000);
		CHECK(p.target_age_ms() <= 20);
		for (int i = 0; i < 5; ++i)
			p.tick(true, t += 17);
		CHECK(p.target_age_ms() <= 20);
	}
	// a provider that really pushes every 330 ms (a 3 fps game) is measured - to the ceiling - not left on the
	// unmeasured 17 ms default because every gap is over kPauseMs (review of 0.2.8)
	{
		camera_pace::PushPace p;
		int64_t t = 0;
		for (int i = 0; i < 100; ++i)
			p.tick(true, t += 330);
		CHECK(p.target_age_ms() == camera_pace::kAgeCeilingMs);
	}
}

static void test_ring()
{
	FakeRing fr(256, 128);
	ring::Header h;
	CHECK(ring::read_header(fr.mem.data(), fr.mem.size(), h) && h.slots == 6 && h.max_w == 256 && h.bytes() == fr.mem.size());
	std::vector<uint8_t> bad(fr.mem);
	bad[0] = 0;
	CHECK(!ring::read_header(bad.data(), bad.size(), h));
	CHECK(ring::read_header(fr.mem.data(), fr.mem.size(), h));

	ring::Frame f;
	std::vector<uint8_t> colour, depth, sun;
	// nothing published yet
	CHECK(ring::read_latest(fr.mem.data(), h, 0, plain_copy, f, colour, depth, sun) == ring::Result::none);
	CHECK(ring::read_latest(fr.mem.data(), h, -1, plain_copy, f, colour, depth, sun) == ring::Result::busy);

	// a whole picture
	fr.publish(0, 1, 7, 64, 32, false, 0, 0, 0, 0);
	CHECK(ring::read_latest(fr.mem.data(), h, -1, plain_copy, f, colour, depth, sun) == ring::Result::ok);
	CHECK(f.host_frame == 7 && f.w == 64 && f.rw == 64 && f.rh == 32 && !f.empty && colour.size() == 64 * 32 * 4);
	float d;
	std::memcpy(&d, depth.data() + 4 * 100, 4);
	CHECK(near(d, 2.5));
	CHECK(ring::read_latest(fr.mem.data(), h, f.publish, plain_copy, f, colour, depth, sun) == ring::Result::none);
	CHECK(ring::latest_host_frame(fr.mem.data(), h) == 7);

	// cropped: only her rectangle
	fr.publish(1, 2, 8, 256, 128, true, 64, 16, 40, 72);
	CHECK(ring::read_latest(fr.mem.data(), h, 1, plain_copy, f, colour, depth, sun) == ring::Result::ok);
	CHECK(f.host_frame == 8 && f.w == 256 && f.h == 128 && f.rx == 64 && f.ry == 16 && f.rw == 40 && f.rh == 72 && !f.empty);
	CHECK(colour.size() == 40 * 72 * 4 && depth.size() == 40 * 72 * 4);
	uint32_t px;
	std::memcpy(&px, colour.data() + 4 * 41, 4);
	CHECK(px == (0xFF000000u | 41));

	// an empty rectangle: nothing of her
	fr.publish(2, 3, 9, 256, 128, true, 0, 0, 0, 0);
	CHECK(ring::read_latest(fr.mem.data(), h, 2, plain_copy, f, colour, depth, sun) == ring::Result::ok);
	CHECK(f.empty && f.host_frame == 9);

	// a rectangle outside the picture is refused
	fr.publish(3, 4, 10, 256, 128, true, 250, 0, 40, 10);
	CHECK(ring::read_latest(fr.mem.data(), h, 3, plain_copy, f, colour, depth, sun) == ring::Result::bad);

	// being written (odd seq): later
	fr.publish(0, 5, 11, 64, 32, false, 0, 0, 0, 0);
	fr.put<int64_t>(ring::kDescBase, 11);
	CHECK(ring::read_latest(fr.mem.data(), h, 4, plain_copy, f, colour, depth, sun) == ring::Result::busy);
	// rewritten while copied: discarded
	fr.put<int64_t>(ring::kDescBase, 10);
	g_tearing = &fr;
	CHECK(ring::read_latest(fr.mem.data(), h, 4, tearing_copy, f, colour, depth, sun) == ring::Result::busy);
	// the copy faulted
	fr.publish(0, 6, 12, 64, 32, false, 0, 0, 0, 0);
	CHECK(ring::read_latest(fr.mem.data(), h, 5, faulting_copy, f, colour, depth, sun) == ring::Result::fault);
	// a slot index out of range
	fr.put<int32_t>(40, 9);
	fr.put<int64_t>(32, 7);
	CHECK(ring::read_latest(fr.mem.data(), h, 6, plain_copy, f, colour, depth, sun) == ring::Result::busy);

	// her sun view rides in plane 3 (flag 32): read with the rectangle's plane size under crop
	fr.publish(4, 8, 13, 256, 128, true, 10, 10, 32, 32);
	const size_t desc = ring::kDescBase + ring::kDescStride * 4, base = ring::kHeader + size_t(fr.stride) * 4, p3 = base + 2 * 32 * 32 * 4;
	fr.put<uint32_t>(desc + 44, 8 | 32 | 128);
	fr.put<uint32_t>(p3, ring::kSunMagic);
	fr.put<uint32_t>(p3 + 4, 16);
	fr.put<double>(p3 + 8, 1.5);
	fr.put<float>(p3 + 68, 2.0f);
	fr.put<float>(p3 + ring::kSunHeader + 4 * 5, 3.25f);
	CHECK(ring::read_latest(fr.mem.data(), h, 7, plain_copy, f, colour, depth, sun) == ring::Result::ok);
	CHECK(f.sun.valid && f.sun.n == 16 && near(f.sun.center[0], 1.5) && near(f.sun.half, 2.0) && sun.size() == 16 * 16 * 4);
	float sv;
	std::memcpy(&sv, sun.data() + 4 * 5, 4);
	CHECK(near(sv, 3.25));

	// the pose of the bones the hello named (flag 256), from where +124 says - an EMPTY picture carries them too
	const size_t d5 = ring::kDescBase + ring::kDescStride * 5, b5 = ring::kHeader + size_t(fr.stride) * 5 + 4096;
	const auto with_bones = [&](int64_t counter, uint32_t flags) {
		fr.publish(5, counter, 14, 256, 128, true, 0, 0, 0, 0);
		fr.put<uint32_t>(d5 + 44, flags);
		fr.put<uint32_t>(d5 + 124, 4096);
	};
	with_bones(9, 8 | 16 | 128 | 256);
	fr.put<uint32_t>(b5, ring::kBoneMagic);
	fr.put<uint32_t>(b5 + 4, 2);
	fr.put<uint32_t>(b5 + 8, 3); // REV
	fr.put<double>(b5 + 16, 100.0);
	fr.put<double>(b5 + 24, 2.0);
	fr.put<double>(b5 + 32, -50.0);
	fr.put<uint16_t>(b5 + 48, 1); // hello.bones[1], valid
	fr.put<uint16_t>(b5 + 50, 1);
	fr.put<float>(b5 + 48 + 12, 0.2f);
	fr.put<float>(b5 + 48 + 28, 1.0f);
	fr.put<uint16_t>(b5 + 80, 0); // hello.bones[0], her body lacks it
	fr.put<uint16_t>(b5 + 82, 0);
	CHECK(ring::read_latest(fr.mem.data(), h, 8, plain_copy, f, colour, depth, sun) == ring::Result::ok);
	CHECK(f.empty && f.bones.valid && f.bones.rev == 3 && f.bones.n == 2 && near(f.bones.origin[0], 100.0) && near(f.bones.origin[2], -50.0));
	CHECK(f.bones.bone[0].index == 1 && f.bones.bone[0].valid && near(f.bones.bone[0].pos[2], 0.2) && near(f.bones.bone[0].rot[3], 1.0));
	CHECK(f.bones.bone[1].index == 0 && !f.bones.bone[1].valid);
	// no flag 256 (her 2D body, a ring with no room left): none, whatever +124 says
	with_bones(10, 8 | 16 | 128);
	CHECK(ring::read_latest(fr.mem.data(), h, 9, plain_copy, f, colour, depth, sun) == ring::Result::ok && !f.bones.valid);
	// a section that is not one (no magic, more than 8 bones): none - the picture itself still reads
	with_bones(11, 8 | 16 | 128 | 256);
	fr.put<uint32_t>(b5 + 4, 9);
	CHECK(ring::read_latest(fr.mem.data(), h, 10, plain_copy, f, colour, depth, sun) == ring::Result::ok && !f.bones.valid);
	with_bones(12, 8 | 16 | 128 | 256);
	fr.put<uint32_t>(b5 + 4, 2);
	fr.put<uint32_t>(b5, ring::kSunMagic);
	CHECK(ring::read_latest(fr.mem.data(), h, 11, plain_copy, f, colour, depth, sun) == ring::Result::ok && !f.bones.valid);
	// past the slot's end: none
	with_bones(13, 8 | 16 | 128 | 256);
	fr.put<uint32_t>(b5, ring::kBoneMagic);
	fr.put<uint32_t>(d5 + 124, uint32_t(fr.stride - 40));
	CHECK(ring::read_latest(fr.mem.data(), h, 12, plain_copy, f, colour, depth, sun) == ring::Result::ok && !f.bones.valid);
}

/// Where the star is and how it goes (flag 1024), read from plane 3; anything else there is no star.
static void test_ring_star()
{
	FakeRing fr(256, 128);
	ring::Header h;
	CHECK(ring::read_header(fr.mem.data(), fr.mem.size(), h));
	const size_t desc = ring::kDescBase + ring::kDescStride * 2, p3 = ring::kHeader + size_t(fr.stride) * 2 + 2 * 32 * 32 * 4;
	std::vector<uint8_t> colour, depth, sun;
	ring::Frame f;
	int64_t n = 0;
	const auto read = [&](uint32_t flags, uint32_t magic, uint32_t bytes, float vx) {
		fr.publish(2, ++n, 13, 256, 128, true, 10, 10, 32, 32);
		fr.put<uint32_t>(desc + 44, flags);
		fr.put<uint32_t>(p3, magic);
		fr.put<uint32_t>(p3 + 4, bytes);
		fr.put<double>(p3 + 8, 1.5);
		fr.put<double>(p3 + 16, 2.5);
		fr.put<double>(p3 + 24, -3.5);
		fr.put<float>(p3 + 32, vx);
		fr.put<float>(p3 + 36, 0.5f);
		fr.put<float>(p3 + 40, -1.0f);
		CHECK(ring::read_latest(fr.mem.data(), h, n - 1, plain_copy, f, colour, depth, sun) == ring::Result::ok && !f.sun.valid);
		return f.star.valid;
	};
	const uint32_t star = 8 | 16 | 128 | 512 | 1024;
	CHECK(read(star, ring::kStarMagic, 64, 8.0f));
	CHECK(near(f.star.pos[0], 1.5) && near(f.star.pos[1], 2.5) && near(f.star.pos[2], -3.5));
	CHECK(near(f.star.vel[0], 8) && near(f.star.vel[1], 0.5) && near(f.star.vel[2], -1));
	CHECK(read(star, ring::kStarMagic, 96, 8.0f));                                    // a longer block of a later engine
	CHECK(!read(star & ~1024u, ring::kStarMagic, 64, 8.0f));                          // not said: an older engine
	CHECK(!read(star & ~16u, ring::kStarMagic, 64, 8.0f));                            // plane 3 is a sun view's
	CHECK(!read(star, ring::kSunMagic, 64, 8.0f) && !read(star, ring::kStarMagic, 32, 8.0f));
	CHECK(!read(star, ring::kStarMagic, 64, std::numeric_limits<float>::quiet_NaN()));
}

/// A picture she is a star in goes with the star, whatever her hidden body does.
static void test_star_carry()
{
	provider::Avatar av;
	av.pos[0] = 100, av.pos[2] = -30;
	const carry::Seen then = carry::seen(av, 1000);
	const double star[3] = {103, 1.5, -30};
	const float vel[3] = {8, 0, -2};
	double at[3];
	// her body stood, walked the other way, or was put elsewhere: the star goes at its own speed
	for (const double body : {0.0, -0.2, 40.0})
	{
		provider::Avatar b = av;
		b.pos[0] += body;
		const carry::Carry c = carry::flown(then, carry::seen(b, 1016), star, vel, 0.02);
	{ // the step told to the upscaler and to frame generation is the star's, whatever her hidden body does
			const carry::Seen shown = carry::star_seen(then, c, vel);
			CHECK(std::abs(shown.feet[0] - c.to[0]) < 1e-9 && std::abs(shown.feet[1] - c.to[1]) < 1e-9 && std::abs(shown.feet[2] - c.to[2]) < 1e-9);
			CHECK(std::abs(shown.speed - std::sqrt(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2])) < 1e-4 && shown.flight == 0);
		}
		c.point(star, at);
		CHECK(near(at[0], 103.16) && near(at[1], 1.5) && near(at[2], -30.04));
		const float ahead[3] = {0, 0, 1};
		float dir[3];
		c.dir(ahead, dir);
		CHECK(dir[0] == 0 && dir[1] == 0 && dir[2] == 1);
	}
	// the picture of the very camera presented is not moved, one newer than it is moved back, an old one a tenth of a second
	carry::flown(then, then, star, vel, 0).point(star, at);
	CHECK(at[0] == 103 && at[2] == -30);
	carry::flown(then, then, star, vel, -0.01).point(star, at);
	CHECK(near(at[0], 102.92));
	carry::flown(then, then, star, vel, 3).point(star, at);
	CHECK(near(at[0], 103.8));
	// new coordinates, a quarter turn about up: the star is as far from her feet as it was, and its speed turns too
	provider::Avatar now = av;
	now.frame_epoch = av.frame_epoch + 1;
	now.pos[0] = 590, now.pos[2] = 5;
	now.turn[1] = now.turn[3] = std::sqrt(0.5f);
	carry::flown(then, carry::seen(now, 1016), star, vel, 0.02).point(star, at);
	CHECK(near(at[0], 590 - 0.04, 1e-3) && near(at[1], 1.5, 1e-3) && near(at[2], 5 - 3 - 0.16, 1e-3));
}

/// How old a star's picture is goes by the game's own steps. A capsule and the star beside it fall at 80 m/s; the camera
/// comes after each step, 3 ms early or late, and the time between two arrivals is the NEXT step's.
static void test_star_age()
{
	const double none = std::numeric_limits<double>::quiet_NaN();
	CHECK(carry::between(1.0, 1.02, none, none) == 1.02 - 1.0 && carry::between(1.0, 1.02, 5.0, none) == 1.02 - 1.0);
	CHECK(near(carry::between(1.0, 1.02, 7.0, 7.013), 0.013));
	CHECK(near(carry::between(1.0, 1.02, 900.0, 0.5), 0.02) && near(carry::between(1.0, 1.3, 7.0, 7.1), 0.3)); // another world; a cut hitch
	const float vel[3] = {0, -80, 0};
	const double late[4] = {0.003, -0.003, -0.002, 0.003};
	double game = 0, arrives = 0, worst = 0, worst_arrivals = 0;
	double g[64], a[64];
	for (int i = 0; i < 64; ++i)
	{
		g[i] = game, a[i] = arrives + late[i % 4];
		const double step = i % 11 == 5 ? 0.033 : 0.0167; // now and then a long frame
		arrives += i > 0 && (i - 1) % 11 == 5 ? 0.033 : 0.0167;
		game += step;
	}
	const provider::Avatar her;
	for (int i = 1; i < 64; ++i)
	{
		const double star[3] = {2, -80 * g[i - 1], 0};
		double at[3];
		const carry::Seen s = carry::seen(her, 1000);
		carry::flown(s, s, star, vel, carry::between(a[i - 1], a[i], g[i - 1], g[i])).point(star, at);
		worst = std::max(worst, std::abs(at[1] + 80 * g[i]));
		carry::flown(s, s, star, vel, a[i] - a[i - 1]).point(star, at);
		worst_arrivals = std::max(worst_arrivals, std::abs(at[1] + 80 * g[i]));
	}
	CHECK(worst < 0.001 && worst_arrivals > 0.25);
}

/// An older picture of her goes with her (carry.h): at any speed of hers, never over a teleport, and over a change of the
/// provider's coordinates.
static void test_carry()
{
	provider::Avatar av;
	av.pos[0] = 100, av.pos[1] = 50, av.pos[2] = -30;
	av.speed = 4.0f;
	const carry::Seen then = carry::seen(av, 1000);
	const double by_her[3] = {101, 51, -30};
	double at[3];
	const auto one_frame_on = [&](double dx, float speed) {
		provider::Avatar b = av;
		b.pos[0] += dx;
		b.speed = speed;
		return carry::seen(b, 1016);
	};
	// a walk, and a dive at 450 m/s (7.2 m in a frame): what was beside her still is
	for (const auto &[dx, speed] : {std::pair<double, float>{0.06, 4.0f}, {7.2, 450.0f}, {16.0, 450.0f}})
	{
		carry::since(then, one_frame_on(dx, speed)).point(by_her, at);
		CHECK(near(at[0], 101 + dx) && near(at[1], 51) && near(at[2], -30));
	}
	// a camera held up on its way arrives with the next one, a step of the dive apart: still one step
	for (const auto &[dx, speed] : {std::pair<double, float>{6.3, 418.0f}, {7.3, 525.0f}, {6.6, 379.0f}})
		for (const int64_t ms : {1000, 1001, 1003})
		{
			carry::Seen now = one_frame_on(dx, speed);
			now.at_ms = ms;
			carry::since(then, now).point(by_her, at);
			CHECK(near(at[0], 101 + dx));
			now = one_frame_on(dx, 4.0f); // and at a walk it is a teleport, however close they came
			now.at_ms = ms;
			CHECK(!carry::went(then, now, carry::kStrideM));
		}
	// as far at a walk's pace is a teleport: her picture stays where she vanished; so is a kilometre at any speed
	carry::since(then, one_frame_on(7.2, 4.0f)).point(by_her, at);
	CHECK(near(at[0], 101));
	carry::since(then, one_frame_on(1000, 450.0f)).point(by_her, at);
	CHECK(near(at[0], 101));
	// a velocity says how fast as well as a speed does
	av.has_vel = true;
	av.vel[1] = -300;
	CHECK(near(carry::seen(av, 0).speed, 300));

	// new coordinates, 590 m of origin and a quarter turn about up: a camera 2 m before her (-z of then) that looked at
	// her (+z) is 2 m from her still, on the side the turn takes it to, and looks at her
	provider::Avatar now = av;
	now.frame_epoch = av.frame_epoch + 1;
	now.pos[0] = 590, now.pos[1] = 0, now.pos[2] = 5;
	const float r = std::sqrt(0.5f);
	now.turn[1] = r, now.turn[3] = r;
	const carry::Carry c = carry::since(then, carry::seen(now, 1016));
	view::Pose cam;
	const double eye[3] = {100, 51, -32};
	const float fwd[3] = {0, 0, 1}, up[3] = {0, 1, 0};
	CHECK(view::make_pose(eye, fwd, up, 0.5f, cam));
	const view::Pose moved = c.pose(cam);
	CHECK(near(moved.pos[0], 588, 1e-3) && near(moved.pos[1], 1, 1e-3) && near(moved.pos[2], 5, 1e-3));
	CHECK(near(-moved.col[2][0], 1) && near(moved.col[2][2], 0) && near(moved.col[1][1], 1));
	// and her motion between the two is not known
	CHECK(!carry::went(then, carry::seen(now, 1016), 0.75) && carry::went(then, one_frame_on(7.2, 450.0f), 0.75));
}

/// A hitch of the game in a fast run is no teleport, a jump at a walk's pace is (carry::Track).
static void test_carry_over_a_hitch()
{
	struct Step { double ms, m; };
	const auto run = [](std::initializer_list<Step> before, int frames, std::initializer_list<Step> steps, float told) {
		carry::Track track;
		provider::Avatar av;
		av.speed = told;
		double ms = 1000;
		std::vector<carry::Seen> out;
		const auto step = [&](const Step &s) {
			ms += s.ms, av.pos[1] -= s.m;
			carry::Seen seen = carry::seen(av, int64_t(ms));
			track.next(seen);
			out.push_back(seen);
		};
		for (int i = 0; i < frames; ++i)
			for (const Step &s : before)
				step(s);
		for (const Step &s : steps)
			step(s);
		return out;
	};
	// a dive whose frames were timed, at the speed it had and at a tenth of it told: every picture of it is carried to every
	// later one
	for (const float told : {565.0f, 57.0f})
		for (const auto &steps : {std::initializer_list<Step>{{12.7, 5.9}, {32.3, 20.4}, {6.3, 4.5}, {123.5, 5.6}, {21.7, 76.4}, {18.4, 8.3}, {15.0, 5.3}, {81.8, 57.4}},
				 std::initializer_list<Step>{{16, 6}, {108.5, 6.1}, {32.5, 43.7}, {16, 6}}})
		{
			const auto seen = run({{16, 7.5}}, 40, steps, told);
			const size_t n = seen.size();
			for (size_t a = n - steps.size() - 1; a < n; ++a)
				for (size_t b = a + 1; b < n; ++b)
					CHECK(carry::went(seen[a], seen[b], carry::kStrideM));
		}
	// put elsewhere at a walk, right after a hitch: a teleport
	auto seen = run({{16, 0.06}}, 40, {{123, 0.06}, {22, 76}}, 4.0f);
	CHECK(!carry::went(seen[seen.size() - 2], seen.back(), carry::kStrideM));
	// and in a dive: a kilometre with no hitch before it
	seen = run({{16, 7.5}}, 40, {{16, 1000}}, 57.0f);
	CHECK(!carry::went(seen[seen.size() - 2], seen.back(), carry::kStrideM) && seen.back().flight == 0);
	// she has landed and walks: the run is over, a jump is a teleport again
	seen = run({{16, 7.5}}, 40, {}, 57.0f);
	CHECK(seen.back().flight != 0);
	{
		carry::Track track;
		provider::Avatar av;
		int64_t ms = 1000;
		carry::Seen s, was;
		for (int i = 0; i < 200; ++i)
		{
			ms += 16, av.pos[1] -= i < 40 ? 7.5 : 0.06, av.speed = 4.0f;
			if (i < 40)
				av.speed = 500.0f;
			s = carry::seen(av, ms);
			track.next(s);
		}
		CHECK(s.flight == 0);
		was = s, av.pos[0] += 20, s = carry::seen(av, ms + 16);
		track.next(s);
		CHECK(!carry::went(was, s, carry::kStrideM));
	}
}

/// Her feet out of a frame's bones, and the ground a provider finds under them as her placement says it (feet_rules.h).
static void test_feet_rules()
{
	ring::Bones b;
	b.valid = true;
	b.rev = 3;
	b.n = 3;
	b.origin[0] = 1, b.origin[1] = 2, b.origin[2] = 3;
	b.bone[0] = { hello_rules::kRightFoot, true, { 0.1f, 0.08f, 0.2f }, { 0, 0, 0, 1 } };
	b.bone[1] = { hello_rules::kLeftFoot, true, { -0.1f, 0.09f, -0.2f }, { 0, 0, 0, 1 } };
	b.bone[2] = { 7, true, { 9, 9, 9 }, { 0, 0, 0, 1 } }; // no foot, no head
	const double origin[3] = { 1000, 0, -2000 };
	carry::Carry moved;
	moved.to[0] = 0.5;
	provider::Feet f;
	// absolute: the floating origin + the section's origin + the bone, moved along with her as the picture is
	CHECK(feet_rules::feet_from(b, 3, origin, moved, f) && f.mask == 3);
	CHECK(near(f.right[0], 1001.6) && near(f.right[1], 2.08) && near(f.right[2], -1996.8) && near(f.left[2], -1997.2));
	// a section of another list's revision (frames drawn before the engine took the hello's), or none streamed: not read
	CHECK(!feet_rules::feet_from(b, 4, origin, moved, f) && !feet_rules::feet_from(b, 0, origin, moved, f));
	// a foot her body lacks is not known; neither: none
	b.bone[0].valid = false;
	CHECK(feet_rules::feet_from(b, 3, origin, moved, f) && f.mask == 1);
	b.bone[1].valid = false;
	CHECK(!feet_rules::feet_from(b, 3, origin, moved, f));
	b.valid = false;
	b.bone[0].valid = b.bone[1].valid = true;
	CHECK(!feet_rules::feet_from(b, 3, origin, moved, f));

	// her head, the same way; a section without it, of another revision, or not valid: not known
	provider::Head h;
	b.valid = true;
	CHECK(!feet_rules::head_from(b, 3, origin, moved, h));
	b.bone[2] = { hello_rules::kHead, true, { 0.02f, 1.18f, 0.05f }, { 0, 0, 0, 1 } };
	CHECK(feet_rules::head_from(b, 3, origin, moved, h));
	CHECK(near(h.pos[0], 1001.52) && near(h.pos[1], 3.18) && near(h.pos[2], -1996.95));
	CHECK(feet_rules::feet_from(b, 3, origin, moved, f) && f.mask == 3); // the feet beside it are read as before
	CHECK(!feet_rules::head_from(b, 4, origin, moved, h));
	b.bone[2].valid = false;
	CHECK(!feet_rules::head_from(b, 3, origin, moved, h));
	b.bone[2].pos[1] = std::numeric_limits<float>::infinity();
	b.bone[2].valid = true;
	CHECK(!feet_rules::head_from(b, 3, origin, moved, h));
	b.valid = false;
	CHECK(!feet_rules::head_from(b, 3, origin, moved, h));

	// what a provider gives: its up made a unit vector, a zero or unusable one straight up (the engine refuses a zero up
	// and with it her whole placement); a side whose point is not finite is dropped
	const double l[6] = { 10, 1, 5, 0, 2, 0 }, r[6] = { 10.3, 1.2, 5.1, 0, 0, 0 };
	provider::Ground g;
	CHECK(feet_rules::ground_from(l, r, 3, g) && g.mask == 3 && near(g.left_up[1], 1.0) && near(g.right_up[1], 1.0) && near(g.right_up[0], 0.0));
	const double tilted[6] = { 0, 0, 0, 1, 1, 0 }, nan_up[6] = { 0, 0, 0, NAN, 1, 0 }, bad[6] = { NAN, 0, 0, 0, 1, 0 };
	CHECK(feet_rules::ground_from(tilted, nullptr, 1, g) && g.mask == 1 && near(g.left_up[0], 0.70710678) && near(g.left_up[1], 0.70710678));
	CHECK(feet_rules::ground_from(nullptr, nan_up, 2, g) && g.mask == 2 && near(g.right_up[1], 1.0) && near(g.right_up[0], 0.0));
	CHECK(!feet_rules::ground_from(bad, r, 3, g) && g.mask == 2);
	CHECK(!feet_rules::ground_from(nullptr, r, 3, g) && g.mask == 2);
	CHECK(feet_rules::ground_from(l, r, 0, g) && g.mask == 0);

	// her placement's field: each given side's point in the engine's world (absolute - the floating origin); none: nothing
	const double o[3] = { 10, 0, 5 }, her[3] = { 10.1, 1, 5 };
	feet_rules::ground_from(l, r, 3, g);
	CHECK(feet_rules::ground_json(g, o, her) ==
		",\"ground\":{\"left\":{\"pos\":[0.0000,1.0000,0.0000],\"up\":[0.0000,1.0000,0.0000]},\"right\":{\"pos\":[0.3000,1.2000,0.1000],\"up\":[0.0000,"
		"1.0000,0.0000]}}");
	feet_rules::ground_from(nullptr, r, 2, g);
	CHECK(feet_rules::ground_json(g, o, her) == ",\"ground\":{\"right\":{\"pos\":[0.3000,1.2000,0.1000],\"up\":[0.0000,1.0000,0.0000]}}");
	feet_rules::ground_from(l, r, 0, g);
	CHECK(feet_rules::ground_json(g, o, her).empty());
	// a provider's point a world away (the engine would refuse her whole placement for it) or merely metres off: not under
	// her feet, dropped
	const double far[6] = { 1e30, 1, 5, 0, 1, 0 }, off[6] = { 10, 1, 9, 0, 1, 0 };
	feet_rules::ground_from(far, r, 3, g);
	CHECK(g.mask == 3 && feet_rules::ground_json(g, o, her) == ",\"ground\":{\"right\":{\"pos\":[0.3000,1.2000,0.1000],\"up\":[0.0000,1.0000,0.0000]}}");
	feet_rules::ground_from(far, off, 3, g);
	CHECK(feet_rules::ground_json(g, o, her).empty());
}

/// The world's light her engine is told: always whole, so nothing of her desktop's light is left in a game.
static void test_light_rules()
{
	const std::string even = "\"ambient\":[1.00,1.00,1.00],\"ambientSrc\":\"local\"}";
	CHECK(light_rules::light_json(nullptr) == "{\"t\":\"light\"," + even); // no sun known, or it went stale: no sun, not the last one
	provider::Light l;
	l.toward[0] = 0.0f, l.toward[1] = 0.8f, l.toward[2] = 0.6f;
	l.color[0] = 2.0f, l.color[1] = 1.0f, l.color[2] = 0.5f;
	l.intensity = 0.5f, l.visible = 0.25f;
	CHECK(light_rules::light_json(&l) ==
		"{\"t\":\"light\",\"sun\":{\"dir\":[0.0000,0.8000,0.6000],\"color\":[1.000,0.500,0.250],\"intensity\":1.000,\"visible\":0.25}," + even);
	// a sun under the horizon lights nothing, and it goes there without a step
	CHECK(light_rules::over_horizon(0.5f) == 1.0f && light_rules::over_horizon(-0.5f) == 0.0f);
	CHECK(std::fabs(light_rules::over_horizon(0.0f) - 0.5f) < 1e-6f);
	l.toward[1] = -0.8f;
	CHECK(light_rules::light_json(&l) == light_rules::light_json(nullptr));
	// by the moon the even light is the moon's, as bright as before; in the shade of a tree too, and never by day
	provider::Light moon;
	moon.color[0] = 0.36f, moon.color[1] = 0.70f, moon.color[2] = 1.0f;
	moon.intensity = 0.25f, moon.visible = 1.0f;
	float e[3];
	light_rules::even_colour(&moon, 1.0f, e);
	CHECK(e[2] > 1.3f && e[0] < 0.6f && e[1] > 1.0f && std::fabs(0.2126f * e[0] + 0.7152f * e[1] + 0.0722f * e[2] - 1.0f) < 0.01f);
	const auto white = [&e] { return e[0] == 1.0f && e[1] == 1.0f && e[2] == 1.0f; };
	const float open = e[0];
	moon.visible = 0.0f;
	light_rules::even_colour(&moon, 1.0f, e);
	CHECK(e[0] == open); // behind a tree the night is as blue
	moon.intensity = 0.0f;
	light_rules::even_colour(&moon, 1.0f, e);
	CHECK(white()); // under a roof, or in a city's light
	moon.visible = 1.0f, moon.intensity = 1.0f;
	light_rules::even_colour(&moon, 1.0f, e);
	CHECK(white()); // a cold day
	moon.intensity = 0.25f, moon.color[2] = 0.3f;
	light_rules::even_colour(&moon, 1.0f, e);
	CHECK(white()); // a low, weak sun

	// what the picture shows, to an engine that takes the word: the even light is then no reading of the game's (`none`).
	// Without it the message is, letter for letter, what an older engine always got
	light_rules::Seen seen;
	seen.near_her[0] = 0.05f, seen.near_her[1] = 0.1f, seen.near_her[2] = 0.15f, seen.all[0] = seen.all[1] = seen.all[2] = 0.2f;
	CHECK(light_rules::light_json(nullptr, &seen) ==
		"{\"t\":\"light\",\"ambient\":[1.00,1.00,1.00],\"ambientSrc\":\"none\",\"seen\":{\"near\":[0.050,0.100,0.150],\"all\":[0.200,0.200,0.200]}}");
	l.toward[1] = 0.8f;
	const std::string with_sun = light_rules::light_json(&l, &seen);
	CHECK(with_sun.find("\"sun\"") != std::string::npos && with_sun.back() == '}' && with_sun.find("\"all\":[0.200,0.200,0.200]}}") != std::string::npos);
	// one of the two darkens her, never both and never neither: the effect all of it until the engine is told, over to the
	// engine in its second and back in the same
	const int64_t half = light_rules::kHandOverMs / 2;
	CHECK(light_rules::handed_over(0, false, 5000) == 0.0f && light_rules::handed_over(0, true, 0) == 0.0f);
	CHECK(light_rules::handed_over(0, true, half) == 0.5f && light_rules::handed_over(0.5f, true, 2 * half) == 1.0f);
	CHECK(light_rules::handed_over(1, false, half) == 0.5f && light_rules::handed_over(0.5f, false, half) == 0.0f);
	CHECK(light_rules::handed_over(0.5f, true, -5000) == 0.5f);
}

/// Lines the AstraUE Lua mod really wrote (tests/astraue_tests.lua against a stub of UE4SS): every one must parse.
static void test_lua_lines(const char *path)
{
	FILE *f = std::fopen(path, "rb");
	CHECK(f != nullptr);
	if (f == nullptr)
		return;
	Recorder r;
	lines::Splitter sp;
	char buf[4096];
	size_t n;
	int bad = 0;
	while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
		bad += sp.feed(buf, n, r);
	std::fclose(f);
	CHECK(bad == 0);
	int cams = 0, avatars = 0;
	for (const std::string &c : r.calls)
	{
		cams += c == "camera";
		avatars += c == "avatar";
	}
	CHECK(cams > 0 && cams == avatars);
	std::printf("AstraUE's lines: %zu calls, %d malformed\n", r.calls.size(), bad);
}


// ---- passfind: the tonemapper among a game's draws -------------------------------------------------------------

namespace
{
	constexpr uint32_t kOutW = 1920, kOutH = 1080;
	constexpr uint32_t kRGBA16F = 10, kR11G11B10F = 26, kRGB10A2 = 24, kBGRA8 = 90, kRGBA8 = 27, kR16F = 54, kRG16 = 35, kBC3 = 76, kR32F = 41;

	passfind::Tex tex(uint64_t id, uint32_t w, uint32_t h, uint32_t dxgi, bool written = false)
	{
		return passfind::Tex{id, w, h, passfind::kind_of(dxgi), written, dxgi};
	}

	/// A draw as recorded: its targets, its viewport, its vertices and what it reads.
	struct Draw
	{
		passfind::Tracker t;
		uint32_t vertices = 3, instances = 1;
		std::vector<passfind::Tex> reads;
		Draw(const passfind::Tex &target, uint32_t targets = 1)
		{
			t.targets(targets, target);
			t.viewport(float(target.w), float(target.h));
		}
		/// The scene colour it reads, if it is the tonemapper (id 0: it is not).
		uint64_t scene(uint32_t out_w = kOutW, uint32_t out_h = kOutH, bool *ambiguous = nullptr) const
		{
			if (!passfind::tonemapper_shape(t, vertices, instances, out_w, out_h))
				return 0;
			return passfind::scene_read(t, reads.data(), reads.size(), ambiguous).id;
		}
	};
}

static void test_passfind()
{
	CHECK(passfind::kind_of(kRGBA16F) == passfind::Kind::hdr && passfind::kind_of(kR11G11B10F) == passfind::Kind::hdr);
	CHECK(passfind::kind_of(9) == passfind::Kind::hdr && passfind::typed_hdr(9) == kRGBA16F && passfind::typed_hdr(kR11G11B10F) == kR11G11B10F);
	CHECK(passfind::kind_of(kRGB10A2) == passfind::Kind::ldr && passfind::kind_of(kBGRA8) == passfind::Kind::ldr && passfind::kind_of(29) == passfind::Kind::ldr);
	CHECK(passfind::kind_of(40) == passfind::Kind::other && passfind::kind_of(kRG16) == passfind::Kind::other && passfind::kind_of(kBC3) == passfind::Kind::other);

	// Recorded in Scarlet Skips (Unreal 5.6, D3D12, 2026-10-14): the frame's draws into targets of the presented size.
	const passfind::Tex backbuffer = tex(10, 1920, 1080, kRGB10A2), scene = tex(1, 1920, 1080, kR11G11B10F), bloom = tex(2, 960, 540, kR11G11B10F),
						exposure = tex(3, 60, 34, kR16F), white = tex(4, 1, 1, kRGBA8);
	// the tonemapper: three vertices into the back buffer (and a second target), reading the scene colour, bloom,
	// a 60x34 exposure texture and a 1x1 one
	{
		Draw d(backbuffer, 2);
		d.reads = {white, exposure, bloom, scene};
		bool ambiguous = true;
		CHECK(d.scene(kOutW, kOutH, &ambiguous) == scene.id && !ambiguous);
	}
	// a G-buffer pass of the same shape (three vertices into an 8-bit target) reads no HDR picture: not it
	{
		Draw d(tex(11, 1920, 1080, kBGRA8));
		d.reads = {tex(12, 1920, 1080, kRG16)};
		CHECK(d.scene() == 0);
	}
	// Slate's UI quads over it: six vertices into the back buffer, reading UI textures (and a 1280x720 image)
	{
		Draw a(backbuffer), b(backbuffer);
		a.vertices = b.vertices = 6;
		a.reads = {white};
		b.reads = {tex(13, 1280, 720, kBC3)};
		CHECK(a.scene() == 0 && b.scene() == 0);
	}
	// the deferred lighting into the HDR scene colour itself, and bloom at half size: not 8/10-bit targets
	{
		Draw a(scene), b(tex(14, 960, 540, kR11G11B10F));
		a.reads = {tex(15, 1920, 1080, kBGRA8), tex(16, 1920, 1080, kRGB10A2)};
		b.reads = {bloom};
		CHECK(a.scene() == 0 && b.scene() == 0);
	}
	// a mesh, instancing, a viewport inside a larger target: not full-screen
	{
		Draw a(backbuffer), b(backbuffer), c(backbuffer);
		a.vertices = 36;
		b.instances = 2;
		c.t.viewport(1280, 720);
		a.reads = b.reads = c.reads = {scene};
		CHECK(a.scene() == 0 && b.scene() == 0 && c.scene() == 0);
	}
	// a scene capture (a mirror, a minimap) tonemapped into a small target is not the presented picture
	{
		Draw d(tex(17, 512, 512, kBGRA8));
		d.reads = {tex(18, 512, 512, kRGBA16F)};
		CHECK(d.scene() == 0);
	}
	// a game that tonemaps at its render resolution (same aspect, at least half size) and upscales after is now (phase
	// B) shape-accepted too - the viewport sits exactly at its own target's size (no pool padding) and well past the
	// 1/4-width floor; pretone_rules::Stability (not passfind) decides WHEN that is trusted enough to draw into. Not
	// another aspect.
	{
		Draw a(tex(19, 1280, 720, kBGRA8)), b(tex(20, 1280, 1024, kBGRA8)), c(tex(23, 1920, 1080, kBGRA8));
		a.reads = {tex(21, 1280, 720, kRGBA16F)};
		b.reads = {tex(22, 1280, 1024, kRGBA16F)};
		c.reads = {tex(24, 1920, 1080, kRGBA16F)};
		CHECK(a.scene() == 21 && b.scene() == 0 && c.scene() == 24);
		CHECK(passfind::near_presented_size(1280, 720, kOutW, kOutH) && !passfind::near_presented_size(1280, 1024, kOutW, kOutH));
		CHECK(!passfind::presented_size(1440, 810, kOutW, kOutH) && passfind::presented_size(kOutW, kOutH, kOutW, kOutH));
	}
	// trace_candidate_size: a wider net than near_presented_size, TRACE ONLY - Poppy Playtime (UE4, D3D11) renders at
	// 768x436 of a 2560x1440 presentation (0.3x the width): below near_presented_size's half-width floor, but the
	// same aspect within 2% and at least a quarter of the presented width
	{
		CHECK(!passfind::near_presented_size(768, 436, 2560, 1440));
		CHECK(passfind::trace_candidate_size(768, 436, 2560, 1440));
		CHECK(passfind::trace_candidate_size(640, 360, 2560, 1440)); // exactly 1/4 width, same aspect
		CHECK(!passfind::trace_candidate_size(639, 360, 2560, 1440)); // one pixel under 1/4 width
		CHECK(!passfind::trace_candidate_size(768, 300, 2560, 1440)); // same width, a different aspect
		CHECK(passfind::trace_candidate_size(2560, 1440, 2560, 1440)); // the presented size itself
	}
	// tonemapper_shape itself, sub-resolution (phase B): the viewport - not the (possibly pool-padded) target - must
	// sit at the target's top-left, have the presented aspect within 1%, be at least 1/4 of the presented width, and
	// fit inside the target within a pool's padding (16 px or 3% per axis, whichever is larger)
	{
		// Poppy Playtime (UE4.27, D3D11), presented at 1280x720: a 384x220 target, its image 384x217 (3 px padding)
		Draw a(tex(26, 384, 220, kBGRA8));
		a.t.viewport(384, 217);
		a.reads = {tex(27, 384, 220, kRGBA16F)};
		CHECK(a.scene(1280, 720) == 27);
		// the owner's own run, presented at 2560x1440: a 768x436 target, its image 768x432 (4 px padding)
		Draw b(tex(28, 768, 436, kBGRA8));
		b.t.viewport(768, 432);
		b.reads = {tex(29, 768, 436, kRGBA16F)};
		CHECK(b.scene(2560, 1440) == 29);
		// wrong aspect: a 1:1 image (no padding at all) never matches 1280x720's
		Draw c(tex(30, 384, 384, kBGRA8));
		c.t.viewport(384, 384);
		c.reads = {tex(31, 384, 384, kRGBA16F)};
		CHECK(c.scene(1280, 720) == 0);
		// too small: one pixel under 1/4 of the presented width (320 px), at the right aspect and no padding
		Draw d(tex(32, 319, 179, kBGRA8));
		d.t.viewport(319, 179);
		d.reads = {tex(33, 319, 179, kRGBA16F)};
		CHECK(d.scene(1280, 720) == 0);
		// padding too large: the same 384x217 image sits far inside a much bigger target - not a pool's few px of slack
		Draw e(tex(34, 460, 220, kBGRA8));
		e.t.viewport(384, 217);
		e.reads = {tex(35, 460, 220, kRGBA16F)};
		CHECK(e.scene(1280, 720) == 0);
		// off-origin: the same 384x217 image, shifted off the target's top-left
		Draw f(tex(36, 384, 220, kBGRA8));
		f.t.viewport(4, 0, 384, 217);
		f.reads = {tex(37, 384, 220, kRGBA16F)};
		CHECK(f.scene(1280, 720) == 0);
	}
	// an HDR picture of another size, or one bound for writing, is not its input; two of them are flagged
	{
		Draw a(backbuffer), b(backbuffer), c(backbuffer);
		a.reads = {tex(23, 1280, 720, kRGBA16F)};
		b.reads = {tex(24, 1920, 1080, kRGBA16F, true)};
		c.reads = {scene, tex(25, 1920, 1080, kRGBA16F)};
		bool ambiguous = false;
		CHECK(a.scene() == 0 && b.scene() == 0 && c.scene(kOutW, kOutH, &ambiguous) == scene.id && ambiguous);
	}
	// inside an API render pass nothing can be copied; with no Present seen yet nothing is known
	{
		Draw a(backbuffer), b(backbuffer);
		a.t.in_pass = true;
		a.reads = b.reads = {scene};
		CHECK(a.scene() == 0 && b.scene(0, 0) == 0);
	}
	// a compute tonemapper writes ONE 8/10-bit picture of the presented size from an HDR one; Unreal's compute passes
	// recorded beside it in Scarlet Skips do not qualify (TSR writes several, lighting writes HDR, a pass writing an
	// 8-bit picture and a float one is not a tonemapper)
	{
		const passfind::Tex cs[] = {white, bloom, scene, tex(30, 1920, 1080, kRGBA8, true)};
		const passfind::Tex tsr[] = {tex(31, 1920, 1080, kRGBA8), tex(32, 1920, 1080, kRGBA16F), scene, tex(33, 1920, 1080, kR11G11B10F, true),
			tex(34, 1920, 1080, kRGBA8, true), tex(35, 1920, 1080, kRGBA8, true)};
		const passfind::Tex light[] = {tex(36, 1920, 1080, kBGRA8), tex(37, 1920, 1080, kRGB10A2), tex(38, 1920, 1080, kR11G11B10F, true)};
		const passfind::Tex two[] = {tex(39, 1920, 1080, kBGRA8), tex(40, 1920, 1080, kRGB10A2, true), tex(41, 1920, 1080, kR32F, true), scene};
		CHECK(passfind::compute_scene(cs, 4, kOutW, kOutH).id == scene.id);
		CHECK(passfind::compute_scene(tsr, 6, kOutW, kOutH).id == 0 && passfind::compute_scene(light, 3, kOutW, kOutH).id == 0);
		CHECK(passfind::compute_scene(two, 4, kOutW, kOutH).id == 0);
	}
	// its bloom: the half-size HDR picture beside the scene colour (Scarlet Skips' tonemapper reads); not the exposure,
	// not the 1x1, not the scene colour itself
	{
		const passfind::Tex reads[] = {white, exposure, bloom, scene};
		const passfind::Bloom b = passfind::bloom_read(scene, reads, 4);
		CHECK(b.tex.id == bloom.id && b.div == 2 && b.tex.format == kR11G11B10F);
		// Astroneer (Unreal 4.27, D3D11): its tonemapper reads a full-size RGBA16F (a translucency layer: alpha) and two
		// full-size 8-bit pictures beside the half-size R11G11B10 bloom
		const passfind::Tex as = tex(40, 2560, 1440, kR11G11B10F), as_bloom = tex(41, 1280, 720, kR11G11B10F);
		const passfind::Tex as_reads[] = {as, as_bloom, tex(42, 1, 1, kRGBA8), tex(43, 2560, 1440, 90), tex(44, 2560, 1440, 90),
			tex(45, 1, 1, 90), tex(46, 2560, 1440, kRGBA16F)};
		const passfind::Bloom ab = passfind::bloom_read(as, as_reads, 7);
		CHECK(ab.tex.id == as_bloom.id && ab.div == 2);
		// full size: only with no alpha (a convolution bloom), and only when there is no smaller one
		const passfind::Tex full_alpha[] = {tex(47, 2560, 1440, kRGBA16F)}, full_r11[] = {tex(48, 2560, 1440, kR11G11B10F)};
		CHECK(passfind::bloom_read(as, full_alpha, 1).tex.id == 0);
		CHECK(passfind::bloom_read(as, full_r11, 1).tex.id == 48 && passfind::bloom_read(as, full_r11, 1).div == 1);
		const passfind::Tex full_then_half[] = {tex(48, 2560, 1440, kR11G11B10F), as_bloom};
		CHECK(passfind::bloom_read(as, full_then_half, 2).tex.id == as_bloom.id);
		// a quarter-size one, an odd size rounded up per halving (1366x768 / 4 = 342x192), and the larger of two
		const passfind::Tex odd = tex(20, 1366, 768, kRGBA16F), quarter = tex(21, 342, 192, kRGBA16F), eighth = tex(22, 171, 96, kRGBA16F);
		const passfind::Tex both[] = {eighth, odd, quarter};
		const passfind::Bloom q = passfind::bloom_read(odd, both, 3);
		CHECK(q.tex.id == quarter.id && q.div == 4);
		// none: a picture of another shape, one written (not read), an LDR one, or no scene colour
		const passfind::Tex none[] = {tex(23, 640, 540, kR11G11B10F), tex(24, 960, 540, kR11G11B10F, true), tex(25, 960, 540, kRGBA8),
			tex(26, 1920, 1080, kRGBA16F, true), tex(27, 240, 135, kR11G11B10F)};
		CHECK(passfind::bloom_read(scene, none, 4).tex.id == 0);
		CHECK(passfind::bloom_read(scene, none, 5).tex.id == 27 && passfind::bloom_read(scene, none, 5).div == 8);
		CHECK(passfind::bloom_read(passfind::Tex{}, reads, 4).tex.id == 0);
		// a smaller texture that is no clean fraction of it (1920 / 7) is not bloom
		const passfind::Tex seventh[] = {tex(28, 274, 154, kR11G11B10F)};
		CHECK(passfind::bloom_read(scene, seventh, 1).tex.id == 0);
	}
}

// ---- pretone's rules: where she is drawn, the fallback, what is freed when, what a draw reads ------------------------

static void test_pretone_rules()
{
	using pretone_rules::Facts;
	using pretone_rules::Where;
	// before the tonemapper ONLY in a game declared Unreal (by the provider or the launcher's ini): Death Stranding's
	// provider declares nothing (and reads its camera at presentation), a Unity game declares unity - both at Present
	Facts f;
	CHECK(pretone_rules::choose(f).where == Where::present);
	f.declared = "unreal";
	CHECK(pretone_rules::choose(f).where == Where::before);
	Facts ds;
	ds.present_callback = true;
	CHECK(pretone_rules::choose(ds).where == Where::present);
	ds.declared = "unreal";
	CHECK(pretone_rules::choose(ds).where == Where::present); // its camera is read at presentation: too late for the tonemapper
	Facts unity;
	unity.declared = "unity";
	CHECK(pretone_rules::choose(unity).where == Where::present);
	Facts ini;
	ini.ini = "unreal";
	CHECK(pretone_rules::choose(ini).where == Where::before);
	ini.path_present = true;
	CHECK(pretone_rules::choose(ini).where == Where::present);
	Facts hdr;
	hdr.declared = "unreal";
	hdr.hdr_output = true;
	CHECK(pretone_rules::choose(hdr).where == Where::present);
	// before the upscaler only when asked for, and only once an upscaler was evaluated on a list the add-on knows - a
	// provider that writes its camera at presentation (The Witcher 3, Cyberpunk) allowed: the effect reprojects her
	Facts up;
	up.path_upscaler = true;
	up.present_callback = true;
	CHECK(pretone_rules::choose(up).where == Where::present);
	up.upscaler_seen = true;
	CHECK(pretone_rules::choose(up).where == Where::upscaler);
	up.hdr_output = true;
	CHECK(pretone_rules::choose(up).where == Where::present);
	up.hdr_read = true;
	CHECK(pretone_rules::choose(up).where == Where::upscaler);
	up.hdr_output = up.hdr_read = false;
	up.path_present = true;
	CHECK(pretone_rules::choose(up).where == Where::present);
	Facts seen; // an upscaler seen is no reason by itself: Unreal stays at its tonemapper, anything else at Present
	seen.upscaler_seen = true;
	CHECK(pretone_rules::choose(seen).where == Where::present);
	seen.declared = "unreal";
	CHECK(pretone_rules::choose(seen).where == Where::before);
	// The Witcher 3 and Cyberpunk 2077: before the upscaler with nothing asked for, at Present while there is none (DLSS
	// off) or when the ini asks for that
	for (const char *engine : {"redengine3", "redengine4"})
	{
		Facts red;
		red.declared = engine;
		red.present_callback = true;
		CHECK(pretone_rules::choose(red).where == Where::present);
		red.upscaler_seen = true;
		CHECK(pretone_rules::choose(red).where == Where::upscaler);
		red.path_present = true;
		CHECK(pretone_rules::choose(red).where == Where::present);
		red.path_present = false;
		// HDR: into the upscaler's input as well - over the presented picture she is not in the frames the game's frame
		// generation makes, and flickers. An encoding the curve is not measured from (HLG), or no upscaler: at Present
		red.hdr_output = true;
		CHECK(pretone_rules::choose(red).where == Where::present);
		red.hdr_read = true;
		CHECK(pretone_rules::choose(red).where == Where::upscaler);
		red.upscaler_seen = false;
		CHECK(pretone_rules::choose(red).where == Where::present);
	}
	hdr.hdr_read = true; // Unreal's tonemapper: the model of its curve is an SDR one
	hdr.upscaler_seen = true;
	CHECK(pretone_rules::choose(hdr).where == Where::present);

	// frame generation: presents without a pass of hers show a picture that already holds her - never drawn over it again
	{
		pretone_rules::InPicture p;
		const auto up = Where::upscaler;
		CHECK(!p.present(up, false, false, false, 1000)); // no pass yet: drawn at presentation
		CHECK(!p.present(up, true, true, false, 1008));   // her pass ran: nothing of hers is left for presentation there
		CHECK(p.present(up, false, false, false, 1016));  // the generated frame after it
		CHECK(!p.present(up, false, false, true, 1024));  // a frame made without her: presentation draws her...
		CHECK(!p.present(up, false, false, false, 1032)); // ...and in its generated twin
		CHECK(!p.present(up, true, true, false, 1040));   // until her next pass
		CHECK(p.present(up, false, false, false, 1048));
		CHECK(!p.present(up, true, true, true, 1056)); // missed, then run, between two presents: she is in the later one
		CHECK(p.present(up, false, false, false, 1064));
		CHECK(!p.present(up, false, false, false, 1600)); // the game stopped evaluating its upscaler
		CHECK(!p.present(up, true, false, false, 1608));  // a pass that did not draw (the effects compile)
		CHECK(!p.present(up, false, false, false, 1616));
		pretone_rules::InPicture q; // a tonemapper's frame has no such twin
		CHECK(!q.present(Where::before, true, true, false, 1000) && !q.present(Where::before, false, false, false, 1008));
		CHECK(pretone_rules::next_pass(10, 11) && pretone_rules::next_pass(10, 12) && pretone_rules::next_pass(10, 14));
		CHECK(!pretone_rules::next_pass(10, 10) && !pretone_rules::next_pass(10, 30));
	}

	// her pass at the tonemapper that did not draw (ReShade compiling the effects for the scene colour): one frame lost,
	// then the Present path held, longer each time, then given up - never a run of frames without her
	{
		pretone_rules::Fallback fb;
		int lost = 0, tries = 0;
		// 60 frames a second (16 ms), the effects compile for 5 s: every try before that is a miss
		for (uint64_t ms = 0; ms < 33000; ms += 16)
		{
			if (fb.holding(ms))
				continue;
			++tries;
			const bool drawn = ms >= 5000;
			lost += !drawn;
			fb.result(ms, drawn);
		}
		CHECK(lost == 3 && tries > 1500 && !fb.given_up); // misses at 0, 1 s, 3 s - three lost frames in 5 s - drawn from 7 s
		// Poppy Playtime's menu: 700 frames a second (1.4 ms), a 6.3 s compile for its 384x217 scene colour - a hold
		// counted in frames gave up after 5 s; by the clock she is drawn at the tonemapper once it is done
		pretone_rules::Fallback fast;
		uint64_t first_drawn = 0;
		lost = 0;
		for (uint64_t us = 0; us < 30000000 && first_drawn == 0; us += 1400)
		{
			const uint64_t ms = us / 1000;
			if (fast.holding(ms))
				continue;
			const bool drawn = ms >= 6300;
			lost += !drawn;
			fast.result(ms, drawn);
			if (drawn)
				first_drawn = ms;
		}
		CHECK(!fast.given_up && lost == 3 && first_drawn >= 6300 && first_drawn < 8000);
		pretone_rules::Fallback never;
		lost = 0;
		for (uint64_t ms = 0; ms < 1000000; ms += 16)
			if (!never.holding(ms))
			{
				++lost;
				never.result(ms, false);
			}
		CHECK(never.given_up && lost == pretone_rules::Fallback::kGiveUp);
		// Present went on over a pass: held at once for the longest time, and passes that draw between do not wipe the
		// count - the third is the last (each one stood the game still for a second)
		pretone_rules::Fallback over;
		uint64_t t = 0;
		for (int n = 1; n <= pretone_rules::Fallback::kOverruns; ++n)
		{
			over.result(t, true);
			over.overran(t);
			CHECK(over.overruns == n && over.given_up == (n == pretone_rules::Fallback::kOverruns));
			CHECK(over.holding(t + pretone_rules::Fallback::kMaxHold - 1));
			t += pretone_rules::Fallback::kMaxHold;
			CHECK(over.holding(t) == over.given_up);
			over.result(t, true);
		}
	}

	// ReShade's effects switched off by the user: no tries (each would be a miss - 8 gave pretone up for the session);
	// switched on again, her pass is drawn at the tonemapper at once
	{
		pretone_rules::Fallback fb;
		uint64_t first_drawn = 0;
		for (uint64_t ms = 0; ms < 48000 && first_drawn == 0; ms += 16)
		{
			const bool effects_on = ms >= 32000;
			if (pretone_rules::should_try(fb, ms, effects_on))
			{
				fb.result(ms, effects_on); // with the effects off nothing draws
				if (effects_on)
					first_drawn = ms;
			}
		}
		CHECK(!fb.given_up && first_drawn == 32000);
	}

	// below the presented size only the MAIN view's tonemapper is drawn into: its scene colour on the grid of the depth
	// buffer ReShade's depth add-on picked - never a scene capture's own tonemap at the view's aspect
	{
		passfind::Tex main_scene;
		main_scene.w = 384;
		main_scene.h = 220;
		passfind::Tex capture = main_scene;
		capture.w = 640;
		capture.h = 360;
		CHECK(passfind::main_view_grid(main_scene, 384, 220));  // Poppy Playtime: both 384x220 around a 384x217 image
		CHECK(!passfind::main_view_grid(capture, 384, 220));    // an in-game monitor at 640x360: not the main view
		CHECK(!passfind::main_view_grid(main_scene, 0, 0));     // no depth buffer known yet: not drawn into
		CHECK(!passfind::main_view_grid(main_scene, 768, 436)); // a depth buffer of another size: not this view's
	}

	// a sub-resolution tonemapper (passfind.h) is drawn into only once its viewport has held for kStable found frames
	// running; a different size restarts the count; after kMaxChanges changes in a session, dynamic resolution gives
	// up for the rest of it. The presented size itself needs none of this.
	{
		pretone_rules::Stability st;
		int ready_at = -1;
		for (int frame = 1; frame <= 60 && ready_at < 0; ++frame)
			if (st.ready(384, 217, 1280, 720))
				ready_at = frame;
		CHECK(ready_at == int(pretone_rules::Stability::kStable)); // frame 60, not 59

		pretone_rules::Stability exact;
		CHECK(exact.ready(1280, 720, 1280, 720)); // no wait, ever
		CHECK(exact.ready(1280, 720, 1280, 720));

		pretone_rules::Stability flap;
		bool ever_ready = false;
		for (int frame = 0; frame < 200; ++frame)
			ever_ready = ever_ready || flap.ready(frame % 2 == 0 ? 384u : 400u, 217, 1280, 720);
		CHECK(!ever_ready && !flap.given_up); // two sizes every other frame never reach kStable - but are only two sizes

		// a game going back and forth between two FIXED sizes (its menu and its levels): drawn into in every long
		// stretch, never given up - only a size never met before counts towards kMaxChanges
		pretone_rules::Stability menus;
		int stretches_ready = 0;
		for (int stretch = 0; stretch < 8; ++stretch)
		{
			bool ready = false;
			for (int frame = 0; frame < 100; ++frame)
				ready = menus.ready(stretch % 2 == 0 ? 384u : 768u, stretch % 2 == 0 ? 217u : 432u, 2560, 1440) || ready;
			stretches_ready += ready;
		}
		CHECK(stretches_ready == 8 && !menus.given_up);

		pretone_rules::Stability changes;
		for (uint32_t w = 300; w <= 300 + uint32_t(pretone_rules::Stability::kMaxChanges); ++w)
			changes.ready(w, 200, 1280, 720); // 4 distinct sizes: 3 changes
		CHECK(changes.given_up);
		bool any_ready_after_giveup = false;
		for (int frame = 0; frame < int(pretone_rules::Stability::kStable) + 10; ++frame)
			any_ready_after_giveup = any_ready_after_giveup || changes.ready(500, 200, 1280, 720); // held steady from here
		CHECK(!any_ready_after_giveup); // given up means given up - not even a size held for kStable after
	}

	// the upload buffers her pass fills: one pass a frame always finds one, and none is reused (or freed to grow)
	// sooner than the scene colour's copies are freed - kGpuFrames presents after the GPU was given it
	{
		pretone_rules::Staging st;
		std::vector<uint64_t> last(pretone_rules::Staging::kSlots, ~uint64_t(0));
		bool always = true, late = true;
		for (uint64_t frame = 100; frame < 400; ++frame)
		{
			const int i = st.pick(frame);
			always = always && i >= 0;
			if (i < 0)
				continue;
			late = late && (last[i] == ~uint64_t(0) || frame >= last[i] + pretone_rules::Retired<int>::kFrames);
			last[i] = frame;
			st.use(i, frame);
		}
		CHECK(always && late);
	}

	{
		// the effects reloaded while Present goes on over a pass: bound at the first Present over none, all of them, once
		pretone_rules::PutOff rebind;
		int bound = 0;
		const auto present = [&](bool over, bool reloaded) { // as layer.cpp: the reload in ReShade's Present, then present_work
			if (reloaded && rebind.ask(over))
				++bound;
			if (rebind.due(over))
			{
				++bound;
				rebind.done();
			}
		};
		present(true, true);
		present(true, true); // still over it, and reloaded again
		present(true, false);
		CHECK(bound == 0 && rebind.owed);
		present(false, false);
		CHECK(bound == 1);
		present(false, false);
		present(true, false);
		present(false, false);
		CHECK(bound == 1);
		present(false, true); // over no pass: at once, and nothing is left for later
		present(false, false);
		CHECK(bound == 2 && !rebind.owed);
		present(true, true);
		present(false, true);
		CHECK(bound == 3 && !rebind.owed);
		// where the engine's frames are, said over a pass: the last one said holds
		pretone_rules::PutOff reopen;
		CHECK(!reopen.ask(true, "first") && !reopen.ask(true) && !reopen.due(true) && reopen.due(false) && reopen.what.empty());
		CHECK(!reopen.ask(true, "second") && reopen.due(false) && reopen.what == "second");
		CHECK(reopen.ask(false, "third") && !reopen.due(false)); // done at once: the one kept is out of date
	}

	// a copy of the scene colour that is replaced is destroyed only frames later (the GPU may still read it)
	{
		pretone_rules::Retired<int> r;
		std::vector<int> destroyed;
		r.retire(1, 10);
		r.collect(12, [&](int x) { destroyed.push_back(x); });
		CHECK(destroyed.empty());
		r.retire(2, 15);
		r.collect(10 + pretone_rules::Retired<int>::kFrames, [&](int x) { destroyed.push_back(x); });
		CHECK(destroyed.size() == 1 && destroyed[0] == 1 && r.items.size() == 1);
		r.collect(100, [&](int x) { destroyed.push_back(x); });
		CHECK(destroyed.size() == 2 && r.items.empty());
	}

	// what a draw reads: the descriptors copied for it since its list's previous draw - never an older copy, which may
	// name a view of a texture freed since (asking a freed texture its size crashes)
	{
		using pretone_rules::Copy;
		static pretone_rules::CopyRing ring, other; // one per recording thread
		pretone_rules::Mark list;                   // the command list's: set at its reset and at every draw
		list.ring = &ring;
		list.at = ring.next;
		const pretone_rules::Table tables[2] = {{0x100, 64}, {0, 0}};
		pretone_rules::Slot out[64];
		// draw 1: the game copies its two textures (from heap 0x900 slots 7, 8) into slots 64, 65, then draws
		ring.push(Copy{0x100, 64, 2, 0x900, 7});
		size_t n = pretone_rules::resolve(ring, pretone_rules::window(ring, list), tables, 2, out, 64);
		CHECK(n == 2 && out[0].src_off == 7 && out[1].src_off == 8 && out[0].slot == 0);
		list.at = ring.next; // the draw
		// draw 2 reuses the same table without copying (the game's descriptor cache hit): no fresh copy, nothing read
		n = pretone_rules::resolve(ring, pretone_rules::window(ring, list), tables, 2, out, 64);
		CHECK(n == 0);
		// draw 3: a copy into slot 65 only: slot 64's old descriptor is not looked up
		ring.push(Copy{0x100, 65, 1, 0x900, 12});
		n = pretone_rules::resolve(ring, pretone_rules::window(ring, list), tables, 2, out, 64);
		CHECK(n == 1 && out[0].slot == 1 && out[0].src_off == 12);
		list.at = ring.next;
		// a list recorded on another thread than its mark's reads nothing
		other.push(Copy{0x100, 64, 2, 0x900, 7});
		CHECK(pretone_rules::window(other, list) == 0);
		// many copies since: at most kLookBack, the newest win
		for (int i = 0; i < 500; ++i)
			ring.push(Copy{0x100, 64, 1, 0x900, uint32_t(i)});
		CHECK(pretone_rules::window(ring, list) == pretone_rules::kLookBack);
		n = pretone_rules::resolve(ring, pretone_rules::window(ring, list), tables, 2, out, 64);
		CHECK(n == 1 && out[0].src_off == 499);
	}
}

// ---- the link's outbox: a frame never waits for the network ---------------------------------------------------

static void test_outbox()
{
	using clock = std::chrono::steady_clock;
	std::mutex lock;
	std::vector<std::string> got;
	std::atomic<int> generation{1};
	std::atomic<bool> slow{true};
	Outbox box;
	box.start(
		[&](const std::string &m) {
			if (slow)
				std::this_thread::sleep_for(std::chrono::milliseconds(300)); // a peer that takes a while (a send's timeout)
			std::lock_guard<std::mutex> hold(lock);
			got.push_back(m);
			return true;
		},
		[&] { return generation.load(); });
	// three messages from a thread that must not wait (the present thread, a recording thread): queued at once
	const auto t0 = clock::now();
	CHECK(box.push("a", 1) && box.push("b", 1) && box.push("c", 1));
	const auto pushed = std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - t0).count();
	CHECK(pushed < 20);
	for (int i = 0; i < 300 && box.sent() < 3; ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	{
		std::lock_guard<std::mutex> hold(lock);
		CHECK(got.size() == 3 && got[0] == "a" && got[1] == "b" && got[2] == "c"); // in order
	}
	// a message for a connection that is gone is not sent on the next one (a new connection starts with its hello)
	slow = false;
	generation = 2;
	box.push("old", 1);
	box.push("hello", 2);
	for (int i = 0; i < 300 && box.sent() < 4; ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	{
		std::lock_guard<std::mutex> hold(lock);
		CHECK(got.size() == 4 && got[3] == "hello" && box.dropped() == 1);
	}
	// a peer that stopped taking them: the queue is bounded, a push still never waits
	slow = true;
	const auto t1 = clock::now();
	int refused = 0;
	for (size_t i = 0; i < Outbox::kMax + 20; ++i)
		refused += !box.push("x", 2);
	CHECK(refused >= 19 && std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - t1).count() < 50);
	box.stop(); // after the send in flight
	std::printf("outbox: 3 pushes to a slow peer took %lld ms\n", (long long)pushed);
}

/// The link sends every message through its outbox: the one call of the WebSocket's send is the outbox's sink.
static void test_link_sends_through_the_outbox()
{
	std::ifstream f(std::string(ASTRA_SRC) + "/link.cpp");
	CHECK(f.good());
	std::string line;
	int sends = 0, in_sink = 0;
	while (std::getline(f, line))
		if (line.find("g_ws.send(") != std::string::npos)
		{
			++sends;
			in_sink += line.find("g_outbox.start(") != std::string::npos;
		}
	CHECK(sends == 1 && in_sink == 1);
}

// ---- hello: her picture's size, and the ring the engine makes for it ----------------------------------------------

/// The engine's side of `want` (astra-avatar-engine src/platform/bridge/shm/lazy.rs): RingBounds::size_for, step_up, a
/// WGPU_BRIDGE_MAX pin, an engine that predates `want`, and a Windows ring a reader still holds (it cannot grow).
struct FakeEngine
{
	hello_rules::Size ring, cap{ 3840, 2160 }, fallback{ 1920, 1080 };
	bool takes_want = true, made = false;
	int hellos = 0;
	static int side(int have, int size, int cap)
	{
		if (size <= have)
			return have;
		const int even = (std::max(size, have + have / 4) + 1) & ~1;
		return std::min(even, std::max(cap, size));
	}
	hello_rules::Reply hello(hello_rules::Size want, bool reader_holds_ring)
	{
		++hellos;
		hello_rules::Size size = fallback;
		if (takes_want && want.known())
			size = { std::min(std::max(want.w + (want.w & 1), 16), cap.w), std::min(std::max(want.h + (want.h & 1), 16), cap.h) };
		if (!made)
			ring = size, made = true;
		else if (!reader_holds_ring)
			ring = { side(ring.w, size.w, cap.w), side(ring.h, size.h, cap.h) };
		hello_rules::Reply r;
		r.ring = ring;
		r.takes_want = takes_want;
		return r;
	}
};

/// One connection as link.cpp drives it: a first hello, then a frame per back buffer size; the engine answers each
/// hello before the next frame. Returns the hellos sent after the first.
static int drive(FakeEngine &e, const std::vector<hello_rules::Size> &backbuffers, bool let_go_first = true)
{
	hello_rules::Asked asked;
	const hello_rules::Size p0 = hello_rules::picture_for(backbuffers.front().w, backbuffers.front().h);
	asked.answered(e.hello(asked.first(p0), false));
	int again = 0;
	for (const hello_rules::Size &bb : backbuffers)
	{
		const hello_rules::Size more = asked.again(hello_rules::picture_for(bb.w, bb.h));
		if (!more.known())
			continue;
		++again;
		asked.sent(more);
		CHECK(!asked.again(hello_rules::picture_for(bb.w, bb.h)).known()); // one hello in flight
		asked.answered(e.hello(more, !let_go_first));
	}
	return again;
}

static void test_hello_rules()
{
	using hello_rules::Size;
	using hello_rules::picture_for;
	// her picture is the game's own size: 2560x1440 is no longer 1920x1080 scaled up
	CHECK((picture_for(2560, 1440) == Size{ 2560, 1440 }));
	CHECK((picture_for(1920, 1080) == Size{ 1920, 1080 }));
	CHECK((picture_for(3840, 2160) == Size{ 3840, 2160 }));
	CHECK((picture_for(3440, 1440) == Size{ 3440, 1440 }));
	// ...bounded by the engine's largest ring, aspect kept
	CHECK((picture_for(7680, 4320) == Size{ 3840, 2160 }));
	CHECK((picture_for(5120, 1440) == Size{ 3840, 1080 }));
	CHECK((picture_for(1440, 5120) == Size{ 608, 2160 }));
	CHECK((picture_for(4, 4) == Size{ 16, 16 }));
	CHECK(!picture_for(0, 1440).known() && !picture_for(2560, -1).known());
	for (int w = 16; w <= 9000; w += 37)
		for (int h : { 16, 200, 1080, 1440, 2160, 4000, 9000 })
		{
			const Size p = picture_for(w, h);
			CHECK(p.w >= 16 && p.h >= 16 && p.w <= hello_rules::kMaxW && p.h <= hello_rules::kMaxH && p.w <= std::max(w, 16) && p.h <= std::max(h, 16));
		}

	// a provider that puts her where her star is says so, before the token; her size every hello says
	CHECK(hello_rules::hello("G", "0.2.0", "astra.reshade", "t0k", Size{}, true) ==
		"{\"t\":\"hello\",\"v\":1,\"client\":\"astra-reshade/G\",\"game\":\"G\",\"foundation\":\"0.2.0\",\"integration\":\"astra.reshade\","
		"\"crop\":true,\"bones\":[\"leftFoot\",\"rightFoot\",\"head\"],\"caps\":[\"gather\",\"size\"],\"token\":\"t0k\"}");
	// the hello's bytes: her feet's and head's bones and `want` after `crop`, the token last; no `want` before the back buffer
	// is known
	CHECK(hello_rules::hello("ScarletSkips", "0.2.0", "astra.unreal", "", Size{ 2560, 1440 }) ==
		"{\"t\":\"hello\",\"v\":1,\"client\":\"astra-reshade/ScarletSkips\",\"game\":\"ScarletSkips\",\"foundation\":\"0.2.0\",\"integration\":"
		"\"astra.unreal\",\"crop\":true,\"bones\":[\"leftFoot\",\"rightFoot\",\"head\"],\"want\":[2560,1440],\"caps\":[\"size\"]}");
	CHECK(hello_rules::hello("G", "0.2.0", "astra.reshade", "t0k", Size{ 3840, 1080 }) ==
		"{\"t\":\"hello\",\"v\":1,\"client\":\"astra-reshade/G\",\"game\":\"G\",\"foundation\":\"0.2.0\",\"integration\":\"astra.reshade\","
		"\"crop\":true,\"bones\":[\"leftFoot\",\"rightFoot\",\"head\"],\"want\":[3840,1080],\"caps\":[\"size\"],\"token\":\"t0k\"}");
	CHECK(hello_rules::hello("G", "0.2.0", "astra.reshade", "", Size{}) ==
		"{\"t\":\"hello\",\"v\":1,\"client\":\"astra-reshade/G\",\"game\":\"G\",\"foundation\":\"0.2.0\",\"integration\":\"astra.reshade\","
		"\"crop\":true,\"bones\":[\"leftFoot\",\"rightFoot\",\"head\"],\"caps\":[\"size\"]}");

	// the reply (BRIDGE.md's own example), an engine before `want`, and `want` outside caps is not the word
	hello_rules::Reply r = hello_rules::read_reply("{\"t\":\"hello\",\"v\":1,\"engine\":\"astra-avatar-engine\",\"ver\":\"0.2.0\",\"shm\":\"/dev/shm/astra-frame\","
												   "\"maxW\":2560,\"maxH\":1440,\"views\":8,\"caps\":[\"views\",\"caster\",\"crop\",\"capture-live\",\"want\"],"
												   "\"inbox\":\"/home/u/x\"}");
	CHECK((r.ring == Size{ 2560, 1440 }) && r.takes_want && r.bones_rev == 0 && !r.rests);
	CHECK(hello_rules::read_reply("{\"t\":\"hello\",\"caps\":[\"want\",\"rest\"]}").rests);
	CHECK(!hello_rules::read_reply("{\"t\":\"hello\",\"caps\":[\"want\",\"rest\"]}").player_back);
	CHECK(hello_rules::read_reply("{\"t\":\"hello\",\"caps\":[\"rest\",\"player_back\"]}").player_back);
	CHECK(!hello_rules::read_reply("{\"t\":\"hello\",\"caps\":[\"want\"],\"inbox\":\"\"rest\"\"}").rests);
	r = hello_rules::read_reply("{\"t\":\"hello\",\"maxW\":1920,\"maxH\":1080,\"caps\":[\"views\",\"crop\"],\"inbox\":\"/home/u/\\\"want\\\"\"}");
	CHECK((r.ring == Size{ 1920, 1080 }) && !r.takes_want);
	// the bones it streams (her feet): the revision a frame's section must carry to be read
	r = hello_rules::read_reply("{\"t\":\"hello\",\"maxW\":2560,\"maxH\":1440,\"caps\":[\"want\",\"bones\",\"ground\"],\"bones\":[\"leftFoot\","
								"\"rightFoot\"],\"bones_rev\":4711}");
	CHECK((r.ring == Size{ 2560, 1440 }) && r.takes_want && r.bones_rev == 4711);
	r = hello_rules::read_reply("{\"t\":\"hello\",\"shm\":\"/dev/shm/a\"}");
	CHECK(!r.ring.known() && !r.takes_want);
	r = hello_rules::read_reply("{\"t\":\"hello\",\"maxW\":-5,\"maxH\":99999999,\"caps\":[\"want\"]}");
	CHECK(!r.ring.known() && r.takes_want);

	// a 2560x1440 game's first hello gets a 2560x1440 ring: no second hello
	FakeEngine e;
	CHECK(drive(e, std::vector<Size>(100, Size{ 2560, 1440 })) == 0 && (e.ring == Size{ 2560, 1440 }));
	// the window drawn small first, then full screen: one more hello, the ring grown for it
	e = FakeEngine();
	std::vector<Size> bbs(10, Size{ 1280, 720 });
	bbs.insert(bbs.end(), 10, Size{ 2560, 1440 });
	CHECK(drive(e, bbs) == 1 && e.ring.w >= 2560 && e.ring.h >= 1440);
	// a window dragged larger a pixel a frame (2560 frames): a few hellos, never one per frame - the engine grows each side
	// by a quarter, so 3x wider and taller is 5 steps a side, 10 hellos at most
	e = FakeEngine();
	bbs.clear();
	for (int w = 1280; w <= 3840; ++w)
		bbs.push_back(Size{ w, w * 9 / 16 });
	const int dragged = drive(e, bbs);
	std::printf("hello: a window dragged 1280x720 -> 3840x2160 a pixel a frame: %d more hellos, ring %dx%d\n", dragged, e.ring.w, e.ring.h);
	CHECK(dragged >= 2 && dragged <= 10 && (e.ring == Size{ 3840, 2160 }));
	// smaller again: nothing
	CHECK(drive(e, { Size{ 3840, 2160 }, Size{ 1280, 720 }, Size{ 2000, 1000 } }) == 0);
	// the developer's pin (the engine answers 1920x1080 whatever is asked): asked once, never again every frame
	e = FakeEngine();
	e.cap = e.fallback;
	CHECK(drive(e, std::vector<Size>(100, Size{ 2560, 1440 })) == 0);
	e = FakeEngine();
	e.cap = e.fallback;
	bbs.assign(5, Size{ 1280, 720 });
	bbs.insert(bbs.end(), 100, Size{ 2560, 1440 });
	CHECK(drive(e, bbs) == 1 && (e.ring == Size{ 1920, 1080 }));
	// an engine before `want` is never asked again (it would answer the same ring)
	e = FakeEngine();
	e.takes_want = false;
	CHECK(drive(e, bbs) == 0 && (e.ring == Size{ 1920, 1080 }));
	// Windows: a reader that kept the ring mapped keeps the old one, asked once - the link lets go first (below)
	e = FakeEngine();
	bbs.assign(5, Size{ 1280, 720 });
	bbs.insert(bbs.end(), 100, Size{ 2560, 1440 });
	CHECK(drive(e, bbs, false) == 1 && (e.ring == Size{ 1280, 720 }));
	e = FakeEngine();
	CHECK(drive(e, bbs, true) == 1 && (e.ring == Size{ 2560, 1440 }));
	// a first hello before the back buffer is known names no size: the next frame that knows it asks for it
	hello_rules::Asked a;
	CHECK(!a.first(picture_for(0, 0)).known() && !a.again(Size{ 2560, 1440 }).known()); // its reply has not come
	hello_rules::Reply dflt;
	dflt.ring = { 1920, 1080 }, dflt.takes_want = true;
	a.answered(dflt);
	CHECK((a.again(Size{ 2560, 1440 }) == Size{ 2560, 1440 }) && !a.again(Size{ 1920, 1080 }).known());
	// what was asked never shrinks: a wider then a taller picture asks for both
	a.sent(Size{ 2560, 1080 });
	a.answered(dflt);
	CHECK((a.again(Size{ 1920, 1440 }) == Size{ 2560, 1440 }));
	// one hello in flight: a picture that grows again before the reply waits for it
	a.sent(Size{ 2560, 1440 });
	CHECK(!a.again(Size{ 3840, 2160 }).known());
	a.answered(dflt);
	CHECK((a.again(Size{ 3840, 2160 }) == Size{ 3840, 2160 }));
	// a growing side is asked for a quarter more at least (as the engine grows), within the 4K cap; a side that did not
	// grow keeps what was asked
	a = hello_rules::Asked();
	a.first(Size{ 1920, 1080 }, 0);
	a.answered(dflt);
	CHECK((a.again(Size{ 1921, 1080 }) == Size{ 2400, 1080 }));
	CHECK((a.again(Size{ 2600, 1300 }) == Size{ 2600, 1350 }));
	a.sent(Size{ 3600, 2000 }, 0);
	a.answered(dflt);
	CHECK((a.again(Size{ 3601, 2000 }) == Size{ 3840, 2000 }));
	// a window dragged larger against an engine pinned to 1920x1080 (the developer's WGPU_BRIDGE_MAX): a hello at
	// every quarter a side (5 steps a side over 3x), not at every round trip once past the pin (~1900 of them)
	e = FakeEngine();
	e.cap = e.fallback;
	bbs.clear();
	for (int w = 1280; w <= 3840; ++w)
		bbs.push_back(Size{ w, w * 9 / 16 });
	const int pinned_drag = drive(e, bbs);
	std::printf("hello: the same drag against an engine pinned to 1920x1080: %d more hellos\n", pinned_drag);
	CHECK(pinned_drag >= 1 && pinned_drag <= 10 && (e.ring == Size{ 1920, 1080 }));

	// a reply that never comes (the outbox dropped the hello, the connection stalled) is lost after 2 s
	a = hello_rules::Asked();
	a.first(Size{ 1280, 720 }, 1000);
	a.answered(dflt);
	a.sent(Size{ 2560, 1440 }, 5000);
	CHECK(!a.lost(6999) && a.lost(7000) && !a.again(Size{ 2560, 1440 }).known());
	a.unanswered(); // the link reads the ring it had again; asked already: not asked again for the same size
	CHECK(!a.lost(9000) && !a.again(Size{ 2560, 1440 }).known() && (a.reply.ring == Size{ 1920, 1080 }));
	CHECK((a.again(Size{ 3300, 1440 }) == Size{ 3300, 1440 }));

	// an engine that refuses the hello: asked again after 2, 4, 8, 16, 30, 30 s; a reply starts over
	hello_rules::Backoff b;
	CHECK(b.due(0));
	int64_t now = 0;
	const int64_t waits[] = { 2000, 4000, 8000, 16000, 30000, 30000 };
	for (int64_t w : waits)
	{
		b.refused(now);
		CHECK(b.step_ms == w && !b.due(now + w - 1) && b.due(now + w));
		now += w;
	}
	b.answered();
	b.refused(now);
	CHECK(b.step_ms == 2000);
	// a refusing engine closes the socket, and the client reconnects in ~45 ms: one minute of it was ~1300 hellos; now
	int hellos = 0;
	b = hello_rules::Backoff();
	for (int64_t t = 0; t < 60000; t += 45)
		if (b.due(t))
		{
			++hellos;
			b.refused(t);
		}
	std::printf("hello: one minute against an engine that refuses every hello: %d hellos\n", hellos);
	CHECK(hellos >= 4 && hellos <= 6);
}

/// Her picture with room past the screen's edges: under a still camera pixel for pixel the screen's.
static void test_edge_room()
{
	using hello_rules::roomy_for;
	using hello_rules::Size;
	CHECK((roomy_for(2560, 1440, 1.15).size == Size{ 2944, 1656 }) && near(roomy_for(2560, 1440, 1.15).field, 1.15, 1e-9));
	CHECK((roomy_for(2560, 1440, 1.0).size == Size{ 2560, 1440 }) && roomy_for(2560, 1440, 1.0).field == 1.0);
	CHECK((roomy_for(3840, 2160, 1.15).size == Size{ 3840, 2160 }) && near(roomy_for(3840, 2160, 1.15).field, 1.15, 1e-9));
	CHECK(!roomy_for(0, 1440, 1.15).size.known() && (roomy_for(8, 8, 1.15).size == Size{ 16, 16 }) && roomy_for(8, 8, 1.15).field == 1.0);
	for (const Size s : { Size{ 1280, 720 }, Size{ 1366, 768 }, Size{ 1920, 1080 }, Size{ 1920, 1200 }, Size{ 2560, 1440 }, Size{ 2561, 1441 }, Size{ 2560, 1080 } })
		for (const double room : { 1.05, 1.1, 1.15, 1.2 })
		{
			const hello_rules::Roomy r = roomy_for(s.w, s.h, room);
			CHECK(near(r.field, room, 1.5 / s.h) && (r.size.w - s.w) % 2 == 0 && (r.size.h - s.h) % 2 == 0);
			// the shader's own sum for a still camera (reproject's first branch): the screen's pixel -> her picture's
			const double tan_host = 0.477, tan_from = tan_host * r.field, aspect = double(r.size.w) / r.size.h;
			for (const double part : { 0.0, 0.31, 0.5, 0.77, 1.0 })
			{
				const double px = std::floor(part * (s.w - 1)) + 0.5, py = std::floor(part * (s.h - 1)) + 0.5;
				const double nx = (px / s.w * 2 - 1) * tan_host * s.w / s.h / (tan_from * aspect), ny = (py / s.h * 2 - 1) * tan_host / tan_from;
				CHECK(near((nx * 0.5 + 0.5) * r.size.w, px + (r.size.w - s.w) / 2, 1e-6) && near((ny * 0.5 + 0.5) * r.size.h, py + (r.size.h - s.h) / 2, 1e-6));
			}
		}
	for (int w = 16; w <= 9000; w += 37)
		for (int h : { 16, 200, 1080, 1440, 2160, 4000, 9000 })
		{
			const hello_rules::Roomy r = roomy_for(w, h, hello_rules::kEdgeRoom);
			CHECK(r.size.w >= 16 && r.size.h >= 16 && r.size.w <= hello_rules::kMaxW && r.size.h <= hello_rules::kMaxH && r.field >= 1.0);
		}
}

/// link.cpp's re-hello lets go of the ring BEFORE the hello (a Windows ring a reader holds cannot grow), and the link
/// says hello in exactly two places: a new connection's first, and that one.
static void test_link_lets_go_before_hello_again()
{
	std::ifstream f(std::string(ASTRA_SRC) + "/link.cpp");
	CHECK(f.good());
	std::stringstream ss;
	ss << f.rdbuf();
	const std::string src = ss.str();
	const size_t at = src.find("void hello_again(");
	CHECK(at != std::string::npos);
	const std::string body = src.substr(at, src.find("\n\t\t}\n", at) - at);
	const size_t let_go = body.find("layer::let_go_of_frames();"), hello = body.find("say_hello(");
	CHECK(let_go != std::string::npos && hello != std::string::npos && let_go < hello);
	size_t calls = 0;
	for (size_t i = src.find("say_hello("); i != std::string::npos; i = src.find("say_hello(", i + 1))
		++calls;
	CHECK(calls == 3); // its definition, the first hello, hello_again's
	CHECK(src.find("hello_again(more, now)") != std::string::npos);
	CHECK(src.find("kMaxPixels") == std::string::npos && src.find("hello_rules::roomy_for(bw, bh,") != std::string::npos);
}

/// A hello claims her (WGPU_GAME_SWITCH takes her off the desktop on it): a runner whose picture needs a provider
/// camera (every runner this add-on serves - the pipe or an in-process export call, both push into ps.cameras) must
/// not say one until a camera has arrived, or she flickers off the desktop for a game whose provider is dead (UE4SS
/// crashed) or never runs. frame() must check have_cam and return before the first hello, and before the re-hello
/// path (both share the one return above the whole hello block).
static void test_link_waits_for_a_provider_camera_before_hello()
{
	std::ifstream f(std::string(ASTRA_SRC) + "/link.cpp");
	CHECK(f.good());
	std::stringstream ss;
	ss << f.rdbuf();
	const std::string src = ss.str();
	const size_t fn = src.find("void frame(int bw, int bh)");
	CHECK(fn != std::string::npos);
	const size_t connected_return = src.find("if (!g_ws.connected())", fn);
	// the SOCKET's own earlier camera gate (test_link_waits_for_a_provider_camera_before_opening_the_socket)
	// sits before this one - skip past the connected-check to find the hello gate that follows it
	const size_t have_cam_gate = connected_return == std::string::npos ? std::string::npos : src.find("if (!have_cam)", connected_return);
	const size_t gate_return = have_cam_gate == std::string::npos ? std::string::npos : src.find("return;", have_cam_gate);
	const size_t first_hello = src.find("g_asked.first(picture, now)", fn);
	const size_t re_hello = src.find("hello_again(more, now)", fn);
	CHECK(connected_return != std::string::npos && have_cam_gate != std::string::npos && gate_return != std::string::npos);
	CHECK(first_hello != std::string::npos && re_hello != std::string::npos);
	// the gate sits after the connected-check's own return and before BOTH hello sites (one return covers both)
	CHECK(connected_return < have_cam_gate && have_cam_gate < gate_return && gate_return < first_hello && gate_return < re_hello);
}

/// The gate above only withholds the HELLO; the SOCKET itself must not open before a camera either (0.2.3,
/// BRIDGE.md and the owner's 2026-10-19 GTA III DE live evidence) - an engine that accepts a TCP connection and
/// gets no authorised hello in time closes it as refused, growing enginelink's own back-off for OUR silence
/// while a provider (AstraUE, any other) has not sent a camera yet. start() must not open the WsClient itself
/// (only the outbox: sends before the camera gate opens are harmless, outbox.push just queues); frame() must
/// gate `g_ws.start(` on have_cam, before the g_parked block and the connected-check above.
static void test_link_waits_for_a_provider_camera_before_opening_the_socket()
{
	std::ifstream f(std::string(ASTRA_SRC) + "/link.cpp");
	CHECK(f.good());
	std::stringstream ss;
	ss << f.rdbuf();
	const std::string src = ss.str();
	const size_t start_fn = src.find("void start(int port, const std::string &token)");
	CHECK(start_fn != std::string::npos);
	const size_t start_end = src.find("\n\t}\n", start_fn);
	CHECK(start_end != std::string::npos);
	CHECK(src.find("g_ws.start(", start_fn) == std::string::npos || src.find("g_ws.start(", start_fn) > start_end);
	const size_t fn = src.find("void frame(int bw, int bh)");
	CHECK(fn != std::string::npos);
	const size_t opened_gate = src.find("if (!g_opened)", fn);
	const size_t opened_return = opened_gate == std::string::npos ? std::string::npos : src.find("return;", opened_gate);
	const size_t opened_start = opened_gate == std::string::npos ? std::string::npos : src.find("g_ws.start(", opened_gate);
	const size_t parked = src.find("if (g_parked)", fn);
	const size_t connected_return = src.find("if (!g_ws.connected())", fn);
	CHECK(opened_gate != std::string::npos && opened_return != std::string::npos && opened_start != std::string::npos);
	CHECK(parked != std::string::npos && connected_return != std::string::npos);
	// the gate (its return, then its own g_ws.start()) sits before g_parked and before the connected-check
	CHECK(opened_gate < opened_return && opened_return < opened_start && opened_start < parked && opened_start < connected_return);
	// stop() re-arms it, so a device recreate (device A's socket opened, stop(), device B's start()) does not
	// wait out the gate again for nothing - a camera already seen keeps have_cam true forever (the ring is
	// never emptied), so the very next frame reopens it
	const size_t stop_fn = src.find("void stop()");
	CHECK(stop_fn != std::string::npos && src.find("g_opened = false;", stop_fn) != std::string::npos);
}

// ---- tone: her picture into the scene's light -----------------------------------------------------------------

/// The largest channel difference.
static double off3(const double a[3], const float b[3])
{
	return std::max({std::fabs(a[0] - b[0]), std::fabs(a[1] - b[1]), std::fabs(a[2] - b[2])});
}

/// Her shown colour through the model's inverse, then through the port of Unreal's whole default tonemapping: what the
/// game will show of her.
static void through_unreal(const float *lut, const tone::Matrices &m, const float d[3], double shown[3], float exposure = 1.0f)
{
	float s[3];
	tone::display_to_scene(lut, m, d, exposure, s);
	const double sd[3] = {s[0], s[1], s[2]};
	tone::ue_reference(sd, shown);
}

static void test_tone()
{
	// Unreal's film curve with its defaults: 0.18 -> 0.18, 0 -> 0, rising to 1 + WhiteClip; the inverse inverts it
	CHECK(near(tone::film_curve(0.18), 0.18, 1e-6) && tone::film_curve(0.0) == 0.0 && near(tone::film_curve(1e4), 1.04, 1e-3));
	bool monotonic = true, inverse = true;
	double prev = -1.0;
	for (int i = 0; i <= 2200; ++i)
	{
		const double x = std::pow(10.0, -8.0 + 11.0 * i / 2200.0), y = tone::film_curve(x);
		monotonic = monotonic && y > prev;
		prev = y;
		inverse = inverse && (y < 1e-9 || y > 1.035 || near(std::log10(tone::film_curve_inverse(y)), std::log10(x), 1e-6));
	}
	CHECK(monotonic && inverse);
	// the matrices: sRGB -> AP1 is ACEScg's (Bradford D65 -> D60), and each inverse is one
	const tone::Matrices m = tone::matrices();
	CHECK(near(m.to_ap1.m[0][0], 0.6131, 1e-3) && near(m.to_ap1.m[1][1], 0.9164, 1e-3) && near(m.to_ap1.m[2][2], 0.8698, 1e-3));
	const tone::M3 one = tone::mul(m.fwd_in, m.inv_out), two = tone::mul(m.fwd_out, m.inv_in);
	bool identity = true;
	for (int i = 0; i < 3; ++i)
		for (int j = 0; j < 3; ++j)
			identity = identity && near(one.m[i][j], i == j, 1e-9) && near(two.m[i][j], i == j, 1e-9);
	CHECK(identity);

	std::vector<float> lut(2 * tone::kLutN);
	tone::fill_lut(lut.data());
	// the table's curve is the curve; its inverse the inverse (log10 within 0.003) from the darkest value an 8-bit
	// picture holds (sRGB 1/255: linear 0.0003) to the table's top (kYMax: past it the inverse is clamped)
	bool table = true;
	for (int i = 1; i < 400; ++i)
	{
		const float x = std::pow(10.0f, -4.0f + 6.0f * float(i) / 400.0f);
		const float y = float(tone::film_curve(x));
		table = table && near(tone::curve_from_lut(lut.data(), x), y, 2e-4) &&
				(y < 3e-4f || y > 1.03f || near(std::log10(tone::curve_inverse_from_lut(lut.data(), y)), std::log10(x), 3e-3));
	}
	CHECK(table);

	// Unreal shows her as her engine drew her. Greys: exact (the review's: sRGB 0.50 came out 0.558 with the old
	// curve - Narkowicz's ACES fit, per channel in sRGB)
	bool greys = true;
	for (int i = 1; i <= 20; ++i)
	{
		const float g = float(i) / 20.0f, d[3] = {g, g, g};
		double shown[3];
		through_unreal(lut.data(), m, d, shown);
		greys = greys && off3(shown, d) < 0.004;
	}
	CHECK(greys);
	// skin and hair within about a hundredth, cloth (a saturated red, the review's cyan) within a few: what is left is
	// ACES's red modifier, not inverted (the old curve: skin 1.0 0.885 0.838, cyan 0.459 0.853 0.922)
	const float skin[][3] = {{0.98f, 0.85f, 0.78f}, {0.6f, 0.45f, 0.35f}, {0.35f, 0.2f, 0.15f}, {0.95f, 0.8f, 0.85f}, {0.55f, 0.35f, 0.25f}};
	const float cloth[][3] = {{0.2f, 0.25f, 0.45f}, {0.8f, 0.7f, 0.9f}, {0.9f, 0.3f, 0.3f}, {0.3f, 0.8f, 0.9f}};
	double worst_skin = 0.0, worst_cloth = 0.0;
	for (const auto &d : skin)
	{
		double shown[3];
		through_unreal(lut.data(), m, d, shown);
		worst_skin = std::max(worst_skin, off3(shown, d));
	}
	for (const auto &d : cloth)
	{
		double shown[3];
		through_unreal(lut.data(), m, d, shown);
		worst_cloth = std::max(worst_cloth, off3(shown, d));
	}
	std::printf("tone: through Unreal's default tonemapping, skin and hair off by %.4f at worst, cloth %.4f\n", worst_skin, worst_cloth);
	CHECK(worst_skin < 0.02 && worst_cloth < 0.05);
	// a grid of every colour up to 0.9 and saturation 0.6 (saturated: (max - min) / max): the mean within a hundredth;
	// the worst - bright saturated colours near the curve's top, which the game itself can only show lighter - bounded
	double sum = 0.0, grid_worst = 0.0;
	int n = 0;
	for (int r = 0; r <= 18; ++r)
		for (int g = 0; g <= 18; ++g)
			for (int b = 0; b <= 18; ++b)
			{
				const float d[3] = {r * 0.05f, g * 0.05f, b * 0.05f};
				const float hi = std::max({d[0], d[1], d[2]}), lo = std::min({d[0], d[1], d[2]});
				if (hi <= 0.0f || (hi - lo) / hi > 0.6f + 1e-4f)
					continue;
				double shown[3];
				through_unreal(lut.data(), m, d, shown);
				const double e = off3(shown, d);
				sum += e;
				grid_worst = std::max(grid_worst, e);
				++n;
			}
	std::printf("tone: %d grid colours through Unreal's default tonemapping: mean %.4f, worst %.4f\n", n, sum / n, grid_worst);
	CHECK(sum / n < 0.01 && grid_worst < 0.08);

	// the model both ways (what the effect computes): shown -> scene -> shown is itself over the same grid
	double back = 0.0;
	for (int r = 0; r <= 18; r += 2)
		for (int g = 0; g <= 18; g += 2)
			for (int b = 0; b <= 18; b += 2)
			{
				const float d[3] = {r * 0.05f, g * 0.05f, b * 0.05f};
				const float hi = std::max({d[0], d[1], d[2]}), lo = std::min({d[0], d[1], d[2]});
				if (hi <= 0.0f || (hi - lo) / hi > 0.6f + 1e-4f)
					continue;
				float s[3], again[3];
				tone::display_to_scene(lut.data(), m, d, 1.0f, s);
				tone::scene_to_display(lut.data(), m, s, again);
				const double dd[3] = {d[0], d[1], d[2]};
				back = std::max(back, off3(dd, again));
			}
	CHECK(back < 0.05);

	// her exposure trim scales HER scene colour; the world's light is measured without it (it used to be divided by it,
	// so raising her trim made the world measure darker and the light match cancelled the trim)
	const float d[3] = {0.6f, 0.5f, 0.4f};
	float s1[3], s2[3];
	tone::display_to_scene(lut.data(), m, d, 1.0f, s1);
	tone::display_to_scene(lut.data(), m, d, 2.0f, s2);
	CHECK(near(s2[0], 2.0 * s1[0], 1e-5) && near(s2[1], 2.0 * s1[1], 1e-5) && near(s2[2], 2.0 * s1[2], 1e-5));
	// her whitest white stays finite (the curve's top is cut at kYMax), black stays black
	const float white[3] = {1, 1, 1}, black[3] = {0, 0, 0};
	float sw[3], sb[3];
	tone::display_to_scene(lut.data(), m, white, 1.0f, sw);
	tone::display_to_scene(lut.data(), m, black, 1.0f, sb);
	CHECK(std::isfinite(sw[0]) && sw[1] > 2.0f && sw[1] < 100.0f && sb[0] == 0.0f && sb[1] == 0.0f && sb[2] == 0.0f);
}

/// A game's curve measured from what it shows (tone::Fit, the effect's tone_fit): her white keeps its place while the
/// view turns from the shade to the sun, a car's paint, the sky; no bin's noise and no thing's colour moves it.
static void test_tone_fit()
{
	std::vector<float> lut(size_t(tone::kLutN) * 2);
	tone::fill_lut(lut.data());
	std::mt19937 rng(7);
	std::normal_distribution<double> gauss;
	double exposure = 1.3;
	const double contrast = 1.15;
	const auto shows = [&](double x) { return double(tone::curve_from_lut(lut.data(), float(std::exp2(tone::Fit::kMid + std::log2(exposure) + contrast * (std::log2(x) - tone::Fit::kMid))))); };
	tone::Fit f;
	const double white = 0.88;
	double worst = 0, jump = 0, last = 0, before = 0;
	int eased = 0;
	for (int frame = 0; frame < 1500; ++frame)
	{
		const int view = frame / 300;                                           // 5 s each
		const double middle[5] = {-6.5, -3.0, -6.5, -1.5, -7.0}, wide[5] = {1.2, 1.4, 1.0, 0.8, 0.8};
		exposure += ((view % 2 != 0 ? 0.9 : 1.6) - exposure) * 0.02;            // the game's eye
		double pairs[500][2];
		for (int i = 0; i < 500; ++i)
		{
			const double x = i < 40 && f.known ? f.inverse(lut.data(), white) * (0.8 + 0.005 * i) : std::exp2(middle[view] + wide[view] * gauss(rng));
			pairs[i][0] = x;
			pairs[i][1] = std::clamp(shows(x) * std::exp(0.25 * gauss(rng)), 0.0, 1.0); // antialiasing, grain, a wall's colour
		}
		f.frame(lut.data(), pairs, 500);
		// she goes over to it from the model little by little, from nothing
		CHECK(f.share >= before && f.share - before < 0.03);
		eased += f.known && f.share < 1.0, before = f.share;
		const double shown = std::sqrt(shows(f.inverse(lut.data(), white)));
		if (frame > 60)
		{
			worst = std::max(worst, std::abs(shown - std::sqrt(white)));
			jump = std::max(jump, std::abs(shown - last));
		}
		last = shown;
	}
	printf("tone: her white through a measured curve, off by %.3f at worst, %.4f from one frame to the next\n", worst, jump);
	CHECK(f.known && worst < 0.06 && jump < 0.008);
	CHECK(f.share == 1.0 && eased > 30 && eased < 60);

	// out of a house into the sun and back: the exposure moves three stops at once, which no game's eye does
	for (const double times : {0.125, 8.0})
	{
		exposure *= times;
		int caught = 0;
		double over = 0;
		for (int frame = 1; frame <= 240; ++frame)
		{
			double pairs[500][2];
			for (int i = 0; i < 500; ++i)
			{
				const double x = i < 40 ? f.inverse(lut.data(), white) * (0.8 + 0.005 * i) : std::exp2(-4.0 + 1.5 * gauss(rng));
				pairs[i][0] = x;
				pairs[i][1] = std::clamp(shows(x) * std::exp(0.25 * gauss(rng)), 0.0, 1.0);
			}
			f.frame(lut.data(), pairs, 500);
			const double off = std::sqrt(shows(f.inverse(lut.data(), white))) - std::sqrt(white);
			if (std::abs(off) > 0.06)
				caught = frame;
			if (frame > 5)
				over = std::max(over, times < 1 ? off : -off); // past the mark, to the other side
		}
		printf("tone: the exposure x%.3g at once: her white right again after %d frames, past it by %.3f\n", times, caught, over);
		CHECK(caught < 60 && over < 0.06);
	}
}

/// A game whose own curve is steeper at its top than the film curve (The Witcher 3's, as measured at two places of it: log2
/// of the scene value from -4.25 in half stops, the shown sRGB). A straight fit asks for so much light there that her
/// skin is shown white; with the bend she is shown as her engine drew her.
static void test_tone_bend()
{
	std::vector<float> lut(size_t(tone::kLutN) * 2);
	tone::fill_lut(lut.data());
	const double measured[2][17] = {{0.05, 0.05, 0.06, 0.07, 0.10, 0.15, 0.17, 0.21, 0.26, 0.33, 0.42, 0.52, 0.62, 0.75, 0.83, 0.97, 0.99},
		{0.05, 0.05, 0.06, 0.08, 0.11, 0.13, 0.16, 0.20, 0.26, 0.37, 0.48, 0.59, 0.71, 0.85, 0.94, 0.985, 0.995}};
	for (int place = 0; place < 2; ++place)
		for (const bool bends : {false, true})
		{
			const auto shows = [&](double x) {
				const double at = std::clamp((std::log2(std::max(x, 1e-12)) + 4.25) / 0.5, 0.0, 16.0);
				const int i = std::min(int(at), 15);
				return tone::srgb_decode(measured[place][i] + (measured[place][i + 1] - measured[place][i]) * (at - i));
			};
			std::mt19937 rng(11);
			std::normal_distribution<double> gauss;
			tone::Fit f;
			f.bends = bends;
			double worst = 0, dark = 0, jump = 0, last[4] = {};
			double enough = 0, asked = 0; // the scene value the game shows plain white from; the most asked for her white
			while (shows(std::exp2(enough)) < 0.97)
				enough += 0.05;
			for (int frame = 0; frame < 2400; ++frame)
			{
				// the sun, a shaded wood with nothing bright in it, the sun again, the sky; she is in view, but for the wood
				const int view = frame / 600;
				const double middle[4] = {0.0, -2.5, 0.5, 2.0}, wide[4] = {1.6, 0.8, 1.5, 0.9};
				const double hers[4] = {0.93, 0.80, 0.60, 0.40}; // her skin's red, green and blue, her hair; sRGB 0.97, 0.91, 0.80, 0.67
				double pairs[500][2];
				for (int i = 0; i < 500; ++i)
				{
					const bool her = i < 40 && f.known && view != 1;
					pairs[i][0] = her ? f.inverse(lut.data(), hers[i % 4]) : std::exp2(middle[view] + wide[view] * gauss(rng));
					pairs[i][1] = std::clamp(shows(pairs[i][0]) * std::exp(0.15 * gauss(rng)), 0.0, 1.0);
				}
				f.frame(lut.data(), pairs, 500);
				for (int c = 0; c < 4; ++c)
				{
					const double now = tone::srgb_encode(shows(f.inverse(lut.data(), hers[c])));
					if (frame > 300)
						worst = std::max(worst, now - tone::srgb_encode(hers[c])), dark = std::max(dark, tone::srgb_encode(hers[c]) - now), jump = std::max(jump, std::abs(now - last[c]));
					last[c] = now;
				}
				if (frame > 300)
					asked = std::max(asked, std::log2(f.inverse(lut.data(), 1.0)) - enough);
			}
			printf("tone: a curve steep at its top, place %d, the bend %s: she is too bright by %.3f at worst, too dark by %.3f, %.4f from one frame to the next; her white asks for %.2f stops more light than plain white needs; bend %.2f\n", place, bends ? "on" : "off", worst, dark, jump, asked, f.bend);
			CHECK(bends ? worst < 0.065 && dark < 0.05 && jump < 0.012 : worst > 0.12);
			CHECK(asked < 1.0); // light past plain white is only bloom: she would glow (tone_white)
		}
}

/// A game that presents HDR: her colours come out at an ordinary picture's brightness (her white at kHdrWhite), whatever the
/// game's peak, its contrast and how it stores the picture. Read as an SDR picture, as it was, they do not.
static void test_tone_hdr()
{
	std::vector<float> lut(size_t(tone::kLutN) * 2);
	tone::fill_lut(lut.data());
	const auto near_to = [](double a, double b, double by) { return std::abs(a - b) <= by; };
	// the encodings: known points of ST 2084, and white keeps its colour through the primaries
	CHECK(near_to(tone::pq_nits(0.5081), 100, 0.5) && near_to(tone::pq_nits(0.7518), 1000, 3) && near_to(tone::pq_nits(1.0), 10000, 1) && tone::pq_nits(0) == 0);
	const auto pq = [](double nits) {
		const double y = std::pow(std::clamp(nits / 10000, 0.0, 1.0), 0.1593017578125);
		return std::pow((0.8359375 + 18.8515625 * y) / (1 + 18.6875 * y), 78.84375);
	};
	for (const tone::Shown as : {tone::Shown::pq, tone::Shown::scrgb})
	{
		const double v = as == tone::Shown::pq ? pq(tone::kHdrWhite) : tone::kHdrWhite / 80, stored[3] = {v, v, v};
		double out[3];
		tone::shown_linear(as, stored, out);
		CHECK(near_to(out[0], 1, 1e-3) && near_to(out[1], 1, 1e-3) && near_to(out[2], 1, 1e-3));
	}
	// her colours over a picture in HDR (shown_store): back as they were, a pure red, green and blue too, and past her white
	for (const tone::Shown as : {tone::Shown::pq, tone::Shown::scrgb})
		for (const auto &c : {std::array<double, 3>{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.9, 0.4, 0.05}, {4, 3, 2}})
		{
			double stored[3], back[3];
			tone::shown_store(as, c.data(), stored);
			tone::shown_linear(as, stored, back);
			CHECK(near_to(back[0], c[0], 2e-3) && near_to(back[1], c[1], 2e-3) && near_to(back[2], c[2], 2e-3));
		}
	for (const bool read : {true, false}) // the picture decoded, or its stored PQ values taken for sRGB ones
	{
		double worst = 0, jump = 0;
		for (const double peak : {600.0, 1000.0, 4000.0})
			for (const double contrast : {1.0, 1.2, 1.55})
				for (const bool bends : {false, true})
				{
					double exposure = 300;
					const auto nits = [&](double x) { const double v = exposure * std::pow(x, contrast); return v * peak / (v + peak); };
					std::mt19937 rng(5);
					std::normal_distribution<double> gauss;
					tone::Fit f;
					f.hdr = read;
					f.bends = bends;
					double last[4] = {};
					const double hers[4] = {0.93, 0.80, 0.60, 0.40};
					for (int frame = 0; frame < 1200; ++frame)
					{
						const int view = frame / 300; // the street, a neon night, the street, the sky
						const double middle[4] = {-2.5, -5.0, -2.5, 0.5}, wide[4] = {1.6, 2.0, 1.4, 1.2};
						exposure += ((view == 1 ? 500 : 300) - exposure) * 0.02; // the game's eye
						double pairs[500][2];
						for (int i = 0; i < 500; ++i)
						{
							const bool her = i < 40 && f.known;
							pairs[i][0] = her ? f.inverse(lut.data(), hers[i % 4]) : std::exp2(middle[view] + wide[view] * gauss(rng));
							const double v = pq(nits(pairs[i][0]) * std::exp(0.1 * gauss(rng))), stored[3] = {v, v, v};
							double out[3];
							tone::shown_linear(read ? tone::Shown::pq : tone::Shown::srgb, stored, out);
							pairs[i][1] = out[0];
						}
						f.frame(lut.data(), pairs, 500);
						CHECK(!read || !f.known || f.share == 1.0); // the model is an SDR one: never mixed in
						for (int c = 0; c < 4; ++c)
						{
							const double now = std::log2(nits(f.inverse(lut.data(), hers[c])) / (hers[c] * tone::kHdrWhite));
							if (frame > 120)
								worst = std::max(worst, std::abs(now)), jump = std::max(jump, std::abs(now - last[c]));
							last[c] = now;
						}
					}
				}
		printf("tone: a game in HDR, its picture %s: her colours are off by %.2f stops at worst, %.3f from one frame to the next\n", read ? "decoded" : "taken for an SDR one", worst, jump);
		CHECK(read ? worst < 0.5 && jump < 0.06 : worst > 1.0);
	}
}

/// Her own bloom does not lead the measured curve astray. What she asks for past white is seen only as the game's bloom;
/// it lightens the dark cells around her, the contrast fitted to them falls, and she asked for still more: she stood white
/// and glowing (Cyberpunk 2077, its graphics high, the low sun on her). Two limits hold her: the game's white where the
/// curve knows it (tone_white), and she herself, as shown, against the colours she was drawn with (tone_held). From a cold
/// start and out of a glow, and whatever the picture around her does not tell: no dark in it, no grey, no light, one
/// point, nothing. Either limit alone lets some of these glow by 2.7 stops and more.
static void test_tone_own_bloom()
{
	std::vector<float> lut(size_t(tone::kLutN) * 2);
	tone::fill_lut(lut.data());
	// what a game shows from 2^-5.25 on, by half stops (sRGB)
	const double curve[16] = {0.066, 0.083, 0.125, 0.156, 0.16, 0.213, 0.248, 0.397, 0.487, 0.522, 0.743, 0.877, 0.93, 0.97, 0.99, 1.0};
	const auto shows = [&](double x) {
		const double at = std::clamp((std::log2(std::max(x, 1e-12)) + 5.25) / 0.5, 0.0, 15.0);
		const int i = std::min(int(at), 14);
		return tone::srgb_decode(curve[i] + (curve[i + 1] - curve[i]) * (at - i));
	};
	double enough = -6; // plain white
	while (shows(std::exp2(enough)) < 0.94)
		enough += 0.02;
	enum { all, no_dark, no_grey, no_light, one, none };
	const char *const names[] = {"all of it", "no dark", "no grey", "no light", "one point", "nothing"};
	for (int view = all; view <= none; ++view)
	{
		double most = -100, darkest = 1;
		for (const int from : {0, 1500})					 // frames of the look before first: she glows already
			for (const bool flat : {false, true})			 // her light colours all of one kind
				for (const double bloom : {0.03, 0.06, 0.1})
				{
					std::mt19937 rng(7);
					std::normal_distribution<double> gauss;
					tone::Fit f;
					tone::Held held;
					double haze = 0;
					for (int frame = 0; frame < from + 1500; ++frame)
					{
						const bool on = frame >= from;
						f.bends = f.limits = on;
						const double hers[6] = {0.95, flat ? 0.95 : 0.88, flat ? 0.95 : 0.80, flat ? 0.30 : 0.60, flat ? 0.10 : 0.40, 0.02};
						const double gain = on ? held.gain() : 1.0;
						double pairs[500][2], light = 0, past = 0, lit = 0, white = 0;
						int n = 0;
						const auto put = [&](double x) {
							pairs[n][0] = x;
							return pairs[n++][1] = std::clamp(shows(x + haze) * std::exp(0.05 * gauss(rng)), 0.0, 1.0);
						};
						for (int i = 0; i < 90; ++i)
						{
							const double d = hers[i % 6];
							const double x = (f.known ? f.inverse(lut.data(), d) : 0.6 * tone::curve_inverse_from_lut(lut.data(), float(d))) * gain;
							light += x / 90;
							const double shown = put(x);
							if (d > tone::Held::kHerLight)
								past += tone::Held::past(shown, d), lit += 1;
							white += i % 6 == 0 ? shown / 15 : 0;
						}
						for (int i = 0; i < (view == none ? 0 : view == one ? 1 : 400); ++i)
						{
							const double x = i % 2 ? -4.2 + 0.7 * gauss(rng) : -1.4 + 0.5 * gauss(rng); // a shade, a sunlit ground
							if ((view == no_dark && x < -3) || (view == no_grey && x > -3.6 && x < -1.2) || (view == no_light && x > -2))
								continue;
							put(std::exp2(x));
						}
						haze += (bloom * light - haze) / 12; // the game's bloom, a few frames wide
						if (on)
							held.frame(past, lit);
						f.frame(lut.data(), pairs, n);
						if (frame > from + (from ? 500 : 900))
						{
							most = std::max(most, std::log2((f.known ? f.inverse(lut.data(), 1.0) : 0.6 * tone::curve_inverse_from_lut(lut.data(), 0.985f)) * held.gain()) - enough);
							darkest = std::min(darkest, white);
						}
					}
				}
		printf("tone: her own bloom, the picture around her: %s: she asks for %.2f stops past plain white at most, her white is shown at %.2f at least\n", names[view], most, darkest);
		CHECK(most < 1.0 && darkest > 0.8);
	}
}

/// AstraPassthrough.fx takes tone.h's model from the add-on: it must declare every uniform tone.h sets, the curve's
/// table, the same number of fixed-point steps - and its measure of the world must not use her exposure trim.
static void test_tone_in_effect()
{
	std::ifstream f(ASTRA_FX);
	CHECK(f.good());
	std::stringstream ss;
	ss << f.rdbuf();
	const std::string fx = ss.str();
	tone::Uniform u[tone::kUniforms];
	tone::uniforms(u);
	bool all = true;
	for (const tone::Uniform &x : u)
		all = all && std::regex_search(fx, std::regex(std::string(R"(uniform\s+float3\s+)") + x.name + R"(\b)"));
	CHECK(all);
	CHECK(std::regex_search(fx, std::regex(R"(uniform\s+float4\s+ToneLut\b)")) && std::regex_search(fx, std::regex(R"(texture\s+AstraToneTex\s*:\s*ASTRATONE\s*;)")));
	std::smatch m;
	CHECK(std::regex_search(fx, std::regex(R"(uniform bool ToneBendOn <[^>]*> = ASTRA_TONE_BEND;)"))); // only a game that asks for it gets the bend
	CHECK(std::regex_search(fx, std::regex(R"(#ifndef ASTRA_TONE_BEND\s+#define ASTRA_TONE_BEND false\s+#endif)")));
	CHECK(std::regex_search(fx, m, std::regex(R"(ToneBendFrom = (-?[0-9.]+);)")) && near(std::stod(m[1].str()), tone::Fit::kBendFrom, 1e-6));
	CHECK(std::regex_search(fx, m, std::regex(R"(ToneIsWhite = ([0-9.]+), ToneWhiteAge = ([0-9.]+);)")) && near(std::stod(m[1].str()), tone::Fit::kIsWhite, 1e-6) && near(std::stod(m[2].str()), tone::Fit::kWhiteAge, 1e-6));
	CHECK(std::regex_search(fx, m, std::regex(R"(ToneHerLight = ([0-9.]+);)")) && near(std::stod(m[1].str()), tone::Held::kHerLight, 1e-6));
	CHECK(std::regex_search(fx, m, std::regex(R"(ToneLowerAge = ([0-9.]+);)")) && near(std::stod(m[1].str()), tone::Fit::kLowerAge, 1e-6));
	CHECK(std::regex_search(fx, m, std::regex(R"(static const int ToneUnexpand\s*=\s*([0-9]+)\s*;)")) && std::stoi(m[1].str()) == tone::kUnexpand);
	CHECK(std::regex_search(fx, std::regex(R"(uniform int ToneShownAs <[^>]*> = 0;)")) && fx.find("shown ? shown_linear(") != std::string::npos);
	CHECK(std::regex_search(fx, m, std::regex(R"(ToneHdrWhite = ([0-9.]+);)")) && near(std::stod(m[1].str()), tone::kHdrWhite, 1e-6));
	const auto body_of = [](const std::string &s, const char *head) { const size_t a = s.find(head); return a == std::string::npos ? std::string() : s.substr(a, s.find("\n}\n", a) - a); };
	{
		// the same numbers in the effect's decoding and encoding as in tone.h's, which the tests above run
		std::ifstream tf(ASTRA_SRC "/tone.h"), lf(ASTRA_SRC "/layer.cpp");
		std::stringstream ts, ls;
		ts << tf.rdbuf();
		ls << lf.rdbuf();
		const std::string twin = ts.str(), layer = ls.str();
		for (const char *head : {"float3 shown_linear(float3 c)", "float3 shown_store(float3 c)"})
		{
			const std::string body = body_of(fx, head);
			CHECK(!body.empty() && body.find("ToneShownAs == 1") < body.find("80.0") && body.find("80.0") < body.find("ToneShownAs == 2"));
			const std::regex number(R"([0-9]+\.[0-9]{4,})");
			int n = 0;
			for (std::sregex_iterator it(body.begin(), body.end(), number), end; it != end; ++it, ++n)
				CHECK(twin.find(it->str()) != std::string::npos);
			CHECK(n >= 14);
		}
		CHECK(body_of(fx, "float tone_input_for(float shown)").find("ToneShownAs > 0 ? shown :") != std::string::npos);
		CHECK(body_of(fx, "float tone_shown_for(float input)").find("ToneShownAs > 0 ? input :") != std::string::npos);
		CHECK(fx.find("1.0, ToneShownAs > 0 ? 1.0 : 0.0)") != std::string::npos);
		CHECK(layer.find("cs == color_space::scrgb ? tone::Shown::scrgb : cs == color_space::hdr10_pq ? tone::Shown::pq : tone::Shown::srgb") != std::string::npos);
		CHECK(layer.find("set_uniform_value_int(v, g_shownAs)") != std::string::npos);
		// over the presented picture in HDR: in its encoding, and never cut at 1
		CHECK(body_of(fx, "float3 host_display(float3 c)").find("srgb_encode(shown_linear(c))") != std::string::npos);
		CHECK(fx.find("return float4(shown_store(srgb_decode(c) + max(shown_linear(host) - 1.0, 0.0)") != std::string::npos);
	}
	const size_t at = fx.find("float3 host_display(float3 c)");
	CHECK(at != std::string::npos);
	if (at != std::string::npos)
	{
		const std::string body = fx.substr(at, fx.find("\n}\n", at) - at);
		CHECK(body.find("ToneExposure") == std::string::npos && body.find("tone_curve(") != std::string::npos);
	}
	// no curve constant of its own (the old Narkowicz fit's)
	CHECK(fx.find("ToneA") == std::string::npos && fx.find("TonePre") == std::string::npos);
}

// ---- her edge over the game's scene colour, and her feet against its jittered depth -----------------------------

/// Her partly covered edge is blended as her engine drew it (in the shown space), not in the scene's linear light: a
/// 5 % covered pixel of her white over a mid grey showed 0.81 where her engine shows 0.53 - the white fringe of
/// Scarlet Skips. And the effect does it that way: through cover_scene, her depth found over the colour's bilinear
/// footprint, her visibility a share of nine depth texels.
static void test_her_edge()
{
	std::vector<float> lut(2 * tone::kLutN);
	tone::fill_lut(lut.data());
	const tone::Matrices m = tone::matrices();
	const float grey_d[3] = {0.5f, 0.5f, 0.5f}, white_d[3] = {1.0f, 1.0f, 1.0f};
	float grey[3], white[3], out[3], shown[3];
	tone::display_to_scene(lut.data(), m, grey_d, 1.0f, grey);
	tone::display_to_scene(lut.data(), m, white_d, 1.0f, white);
	// the ends are exact
	tone::cover_scene(lut.data(), m, grey, white, 0.0f, out);
	CHECK(out[0] == grey[0] && out[2] == grey[2]);
	tone::cover_scene(lut.data(), m, grey, white, 1.0f, out);
	CHECK(out[0] == white[0] && out[1] == white[1]);
	// 5 % of her white over a mid grey shows as her engine's blend would (0.525), not 0.81
	tone::cover_scene(lut.data(), m, grey, white, 0.05f, out);
	tone::scene_to_display(lut.data(), m, out, shown);
	CHECK(near(shown[0], 0.525, 0.01) && near(shown[1], 0.525, 0.01));
	float linear[3] = {grey[0] * 0.95f + white[0] * 0.05f, grey[1] * 0.95f + white[1] * 0.05f, grey[2] * 0.95f + white[2] * 0.05f};
	tone::scene_to_display(lut.data(), m, linear, shown);
	CHECK(shown[0] > 0.75f); // what the linear blend did
	// rising with her coverage, and a bright game colour (past the curve's range) kept where she barely covers it
	float prev = -1.0f;
	bool rising = true;
	for (int k = 0; k <= 20; ++k)
	{
		tone::cover_scene(lut.data(), m, grey, white, float(k) / 20.0f, out);
		tone::scene_to_display(lut.data(), m, out, shown);
		rising = rising && shown[0] >= prev - 1e-4f;
		prev = shown[0];
	}
	CHECK(rising);
	const float sun[3] = {80.0f, 70.0f, 60.0f};
	tone::cover_scene(lut.data(), m, sun, grey, 0.001f, out);
	CHECK(near(out[0], 80.0, 0.5) && near(out[2], 60.0, 0.5));

	std::ifstream f(ASTRA_FX);
	std::stringstream ss;
	ss << f.rdbuf();
	const std::string fx = ss.str();
	CHECK(std::regex_search(fx, std::regex(R"(if \(AstraHdr\)\s*return float4\(max\(cover_scene\(shaded, display_to_scene\(lit\), cover\))")));
	CHECK(std::regex_search(fx, std::regex(R"(zs = her_depth_footprint\(suv\);)")));
	// the filtered test at presentation and before a tonemapper; the one hard test only into the upscaler's input, where each
	// pixel is one sample and the upscaler averages them (a hard test of a pixel's centre cut her feet into blocks in
	// Scarlet Skips)
	CHECK(std::regex_search(fx, std::regex(R"(visible = input \? \(za < zh \+ bias \? 1\.0 : 0\.0\) : sampled \? her_visibility_sampled\(uv, za, gz, bias\) : her_visibility\(uv, za, bias\);)")));
	CHECK(fx.find("za < zh + bias ?") == fx.rfind("za < zh + bias ?"));
	// the effect's cover_scene is tone::cover_scene: both ends exact, the mix in display space, each end's round trip error
	// carried by its own weight
	const auto body = [&fx](const char *head) {
		const size_t at = fx.find(head);
		return at == std::string::npos ? std::string() : fx.substr(at, fx.find("\n}\n", at) - at);
	};
	const std::string cover = body("float3 cover_scene(float3 game, float3 her, float cover)");
	CHECK(std::regex_search(cover, std::regex(R"(if \(cover <= 0\.0\)\s*return game;\s*if \(cover >= 1\.0\)\s*return her;)")));
	CHECK(std::regex_search(cover, std::regex(R"(const float3 gd = host_display\(game\), hd = host_display\(her\);)")));
	CHECK(std::regex_search(cover, std::regex(R"(return display_to_scene_raw\(lerp\(gd, hd, cover\)\) \+ \(game - display_to_scene_raw\(gd\)\) \* \(1\.0 - cover\) \+ )"
											  R"(\(her - display_to_scene_raw\(hd\)\) \* cover;)")));
	// her visibility: the four depth texels around the sample point, bilinear weights, inside the part the game drew
	const std::string vis = body("float her_visibility(float2 uv, float za, float allow)");
	CHECK(std::regex_search(vis, std::regex(R"(const float2 duv = EffectiveDepthUvScale\(\);)")));
	CHECK(std::regex_search(vis, std::regex(R"(const int2 last = max\(int2\(duv \* float2\(size\) \+ 0\.5\) - 1, int2\(0, 0\)\);)")));
	CHECK(std::regex_search(vis, std::regex(R"(const float2 p = uv \* duv \* float2\(size\) - 0\.5;)")));
	CHECK(std::regex_search(vis, std::regex(R"(clamp\(c \+ int2\(i & 1, i >> 1\), int2\(0, 0\), last\))")));
	CHECK(std::regex_search(vis, std::regex(R"(return lerp\(lerp\(seen\.x, seen\.y, f\.x\), lerp\(seen\.z, seen\.w, f\.x\), f\.y\);)")));
	CHECK(vis.find("/ 9.0") == std::string::npos && vis.find("size - 1") == std::string::npos);
	// the depth scale measured before the tonemapper (frame_meta's kDepthScale) replaces the user's own knob only when
	// AstraHdr is on and it was actually measured this run (0, 0): everywhere else (Present) the knob alone decides
	const std::string eff = body("float2 EffectiveDepthUvScale()");
	CHECK(std::regex_search(eff, std::regex(R"(const float2 auto_scale = AstraDepthScaleAuto;)")));
	CHECK(std::regex_search(eff, std::regex(R"(return \(AstraHdr && auto_scale\.x > 0\.0 && auto_scale\.y > 0\.0\) \? min\(auto_scale, 1\.0\) : DepthUvScale;)")));
	const std::string gd = body("float game_depth(float2 uv)");
	CHECK(std::regex_search(gd, std::regex(R"(uv \* EffectiveDepthUvScale\(\))")));
}

/// The jitter given to her effect at a present is the one of the frame the upscaler evaluated - with several frames in
/// flight, never simply the newest constants set - and none once the upscaler stops (the player turned it off).
static void test_present_pace()
{
	using namespace present_pace;
	Window w(1.0);
	Report r;
	double t = 0.0;
	CHECK(!w.present(t, r));
	// 99 even frames of 10 ms and one of 60 ms: a window of a second
	int closed = 0;
	for (int i = 1; i <= 100 && !closed; ++i)
	{
		t += i == 50 ? 0.060 : 0.010;
		closed += w.present(t, r);
	}
	CHECK(closed == 1);
	CHECK(r.frames >= 95 && r.worst_ms > 59.0 && r.worst_ms < 61.0);
	CHECK(r.over20 == 1 && r.over33 == 1 && r.over50 == 1);
	CHECK(r.low1_fps > 15.0 && r.low1_fps < 18.0); // the slowest 1% is the 60 ms frame
	// a pause of seconds restarts the window instead of counting as a stutter
	CHECK(!w.present(t + 5.0, r));
	t += 5.0;
	for (int i = 0; i < 99; ++i)
		CHECK(!w.present(t += 0.010, r));
	CHECK(w.present(t += 0.015, r) && r.worst_ms < 16.0 && r.over20 == 0);
}

/// The provider's cues (cue_rules.h): a "play" is a level said again on every connection - Cyberpunk said "play seat"
/// once while the game was reconnecting at its load, the engine dropped it before its first camera, and she stood in
/// the car with her hips on the seat (2026-12-08). A trigger is passed once; a resume ends the level.
static void test_cue_gate()
{
	cue_rules::Gate g;
	// the first connection: the seat, then a moment
	g.connected();
	auto out = g.pass({{"play", "seat"}});
	CHECK(out.size() == 1 && out[0].kind == "play" && out[0].name == "seat" && g.playing() == "seat");
	out = g.pass({{"trigger", "teleport_out"}});
	CHECK(out.size() == 1 && out[0].kind == "trigger");
	CHECK(g.pass({}).empty()); // said once on a connection, not at every frame
	// a new connection (the game reconnects while it loads): the seat is said again before anything new, the moment is not
	g.connected();
	out = g.pass({{"trigger", "wave"}});
	CHECK(out.size() == 2 && out[0].kind == "play" && out[0].name == "seat" && out[1].kind == "trigger" && out[1].name == "wave");
	// out of the car: the level ends, and a later connection says nothing
	out = g.pass({{"resume", ""}});
	CHECK(out.size() == 1 && out[0].kind == "resume" && g.playing().empty());
	g.connected();
	CHECK(g.pass({}).empty());
	// an engine that takes no cues: none goes out, but the level is followed for the next engine that does
	g.follow({{"play", "seat"}});
	g.connected();
	out = g.pass({});
	CHECK(out.size() == 1 && out[0].name == "seat");
	// a play while one is held replaces it, said in order
	out = g.pass({{"play", "combat"}, {"play", "seat"}});
	CHECK(out.size() == 2 && out[1].name == "seat" && g.playing() == "seat");
}

static void test_wait_gate()
{
	using wait_rules::Gate;
	Gate g;
	// an engine that answers in time: every run waits
	for (int i = 0; i < 100; ++i)
	{
		CHECK(g.wait());
		g.waited(true, 0.5);
	}
	// misses below the run that stops it still wait; a hit in between starts the count over
	for (int i = 0; i < Gate::kMisses - 1; ++i)
		g.waited(false, 6.0);
	g.waited(true, 0.5);
	for (int i = 0; i < Gate::kMisses - 1; ++i)
	{
		CHECK(g.wait());
		g.waited(false, 6.0);
	}
	CHECK(!g.skipping());
	// kMisses in a row: runs stop waiting, all but one in kProbeEvery
	g.waited(false, 6.0);
	CHECK(g.skipping());
	int waits = 0;
	for (int i = 0; i < Gate::kProbeEvery * 3; ++i)
		if (g.wait())
		{
			++waits;
			g.waited(false, 6.0); // the probe came to nothing too
		}
	CHECK(waits == 3);
	// one probe that arrives is luck, kResume in a row a faster engine: waiting again at every run
	for (int i = 0; i < Gate::kResume; ++i)
	{
		CHECK(g.skipping());
		while (!g.wait())
		{
		}
		g.waited(true, 0.5);
	}
	CHECK(!g.skipping() && g.wait() && g.wait());
	// a miss between the probes that arrive starts their count over
	for (int i = 0; i < Gate::kMisses; ++i)
		g.waited(false, 6.0);
	for (int i = 0; i < Gate::kResume - 1; ++i)
		g.waited(true, 0.5);
	g.waited(false, 6.0);
	g.waited(true, 0.5);
	CHECK(g.skipping());
	// a picture that came late is no reason to wait: it counts as one that did not come
	Gate late;
	for (int i = 0; i < Gate::kMisses; ++i)
	{
		CHECK(late.wait());
		late.waited(true, Gate::kCheapMs + 1.0);
	}
	CHECK(late.skipping());
}

static void test_tag_book()
{
	using upscaler_rules::Tag;
	using upscaler_rules::TagBook;
	TagBook book;
	Tag colour;
	colour.type = 3, colour.native = 0x1000, colour.format = 10, colour.width = 1920, colour.height = 1080, colour.state = 0x80;
	int resources = 0;
	// the first tag of a type is logged; the same again every frame is not
	CHECK(book.seen(colour, &resources) && resources == 1);
	for (int i = 0; i < 100; ++i)
		CHECK(!book.seen(colour));
	// a history pair: a second resource of the same description is counted, not logged - alternating every frame
	Tag other = colour;
	other.native = 0x2000;
	CHECK(!book.seen(other, &resources) && resources == 2);
	for (int i = 0; i < 50; ++i)
		CHECK(!book.seen(i % 2 ? colour : other));
	// a new size (the render resolution changed) is logged once; so is a new extent or state
	Tag bigger = colour;
	bigger.width = 2560, bigger.height = 1440;
	CHECK(book.seen(bigger) && !book.seen(bigger));
	Tag cut = colour;
	cut.ew = 1280, cut.eh = 720;
	CHECK(book.seen(cut) && !book.seen(cut));
	// types are kept apart: depth of the same size is a first of its own type
	Tag depth = colour;
	depth.type = 0, depth.format = 40;
	CHECK(book.seen(depth) && book.knows(0, 0x1000) && !book.knows(1, 0x1000));
	// a type out of range is ignored, never written past the book
	Tag odd = colour;
	odd.type = TagBook::kTypes + 5;
	CHECK(!book.seen(odd) && !book.knows(odd.type, odd.native));
	// a game that flips a description endlessly runs out of lines, never floods the log
	int lines = 0;
	for (uint32_t i = 0; i < 1000; ++i)
	{
		Tag t = colour;
		t.width = 100 + i;
		lines += book.seen(t) ? 1 : 0;
	}
	CHECK(lines > 0 && lines <= TagBook::kLines);
	CHECK(std::string(upscaler_rules::buffer_name(3)) == "input colour" && std::string(upscaler_rules::buffer_name(999)) == "other");
}

/// Her pass before XeSS (Cyberpunk 2077 2.x, 2026-12-08: under XeSS ReShade's depth pick is an empty buffer, so she was
/// hidden by nothing): what of xessD3D12Execute's inputs it uses, and which barrier state counts as the one XeSS reads in.
static void test_xess_inputs()
{
	using namespace upscaler_rules;
	Inputs x;
	x.in_w = 1506, x.in_h = 847;
	x.colour_w = 1506, x.colour_h = 847, x.mv_w = 1506, x.mv_h = 847, x.depth_w = 1506, x.depth_h = 847, x.out_w = 2560, x.out_h = 1440;
	InputUse u = use_inputs(x);
	CHECK(u.colour && u.depth && u.mv);
	// a pooled texture bigger than the image at its corner is used
	Inputs pooled = x;
	pooled.colour_w = 2560, pooled.colour_h = 1440, pooled.depth_w = 2560, pooled.depth_h = 1440;
	u = use_inputs(pooled);
	CHECK(u.colour && u.depth);
	// high-resolution motion vectors (the output's size) are not written into; the pass still is drawn
	Inputs high = x;
	high.mv_w = 2560, high.mv_h = 1440;
	u = use_inputs(high);
	CHECK(u.colour && u.depth && !u.mv);
	// no depth given: not tested against it
	Inputs nodepth = x;
	nodepth.depth_w = nodepth.depth_h = 0;
	u = use_inputs(nodepth);
	CHECK(u.colour && !u.depth);
	// an input size outside the colour texture: params of another layout - no pass
	Inputs foreign = x;
	foreign.in_w = 0x3f800000u; // a float's bits where a size was expected
	u = use_inputs(foreign);
	CHECK(!u.colour && !u.depth && !u.mv && std::string(u.why).find("layout") != std::string::npos);
	// the colour off its texture's corner: no pass
	Inputs off = x;
	off.colour_base[0] = 8;
	CHECK(!use_inputs(off).colour);
	// read states: a shader resource and no write; a barrier back to drawing into it does not count
	CHECK(read_state(0x40) && read_state(0x80) && read_state(0xc0) && read_state(0x40 | 0x20) && read_state(0xac3));
	CHECK(!read_state(0x4) && !read_state(0x8) && !read_state(0x10) && !read_state(0x400) && !read_state(0x800) && !read_state(0));
	CHECK(!read_state(0x40 | 0x8) && !read_state(0x80000000u | 0xc0));
	// FidelityFX's states: the read ones as D3D12's, every other refused
	CHECK(d3d12_state_of_ffx(1u << 2) == 0x40 && d3d12_state_of_ffx(1u << 3) == 0x80 && d3d12_state_of_ffx((1u << 2) | (1u << 3)) == 0xc0);
	CHECK(d3d12_state_of_ffx((1u << 4) | (1u << 2)) == 0xac3 && read_state(d3d12_state_of_ffx((1u << 4) | (1u << 2))));
	CHECK(d3d12_state_of_ffx(1u << 1) == 0 && d3d12_state_of_ffx(1u << 8) == 0 && d3d12_state_of_ffx(1u << 0) == 0);
}

static void test_upscaler_jitter()
{
	using namespace upscaler_rules;
	Keeper k;
	CHECK(k.present().api == kNone); // nothing evaluated yet
	// Streamline: frames 10 and 11 set, 10 evaluated: 10's jitter
	k.constants(0, 10, 0.25f, -0.125f);
	k.constants(0, 11, -0.375f, 0.0625f);
	CHECK(k.evaluated(0, 10));
	Jitter before;
	Jitter j = k.present(&before);
	CHECK(j.api == kStreamline && j.x == 0.25f && j.y == -0.125f && before.api == kNone);
	// another viewport's constants of a frame are not this viewport's; an evaluation naming no viewport takes the frame's
	k.constants(1, 12, 0.5f, 0.5f);
	CHECK(!k.evaluated(0, 12));
	CHECK(k.evaluated(kAnyViewport, 12));
	CHECK(k.evaluated(0, 11));
	j = k.present(&before);
	CHECK(j.x == -0.375f && j.y == 0.0625f && before.x == 0.25f);
	// constants set again for a frame replace its jitter
	k.constants(0, 13, 0.1f, 0.1f);
	k.constants(0, 13, 0.2f, 0.2f);
	CHECK(k.evaluated(0, 13) && k.present().x == 0.2f);
	{ // the matrices of the evaluation under way: known until her pass has taken them, then a picture old
		Keeper now;
		Motion m;
		m.known = true, m.prev_clip[0][3] = 0.5f;
		now.constants(0, 20, 0.1f, 0.1f, m);
		CHECK(!now.motion_now().known);
		CHECK(now.evaluated(0, 20) && now.motion_now().known && now.motion_now().prev_clip[0][3] == 0.5f);
		now.present();
		CHECK(!now.motion_now().known && now.motion().known);
		// no upscaler takes them: those of the picture being presented, when set once for it
		CHECK(!now.motion_shown().known); // none since
		m.prev_clip[0][3] = 0.25f;
		now.constants(0, 21, 0.1f, 0.1f, m);
		CHECK(now.motion_shown().known && now.motion_shown().prev_clip[0][3] == 0.25f && !now.motion_now().known);
		now.present();
		CHECK(!now.motion_shown().known); // the picture after it was told nothing of
		now.constants(0, 22, 0.1f, 0.1f, m);
		now.constants(0, 23, 0.1f, 0.1f, m);
		CHECK(!now.motion_shown().known); // two pictures' (or two views'): which is this one's is not known
		now.present();
		now.constants(0, 24, 0.1f, 0.1f, m);
		CHECK(now.evaluated(0, 24) && !now.motion_shown().known && now.motion_now().known); // an upscaler took them: its own way
		now.present();
		now.constants(0, 25, 0.1f, 0.1f);
		CHECK(!now.motion_shown().known); // set, without matrices she can use
		// a menu: presents that nothing is set for, then the first picture of the game again
		for (int i = 0; i < 10; ++i)
			{
				now.present();
				CHECK(!now.motion_shown().known);
			}
		now.constants(0, 26, 0.1f, 0.1f, m);
		CHECK(now.motion_shown().known);
		// a menu her effect does not run in (present() not called), the game setting them all the while: not known at first
		now.constants(0, 27, 0.1f, 0.1f, m);
		now.constants(0, 28, 0.1f, 0.1f, m);
		CHECK(!now.motion_shown().known);
		now.present();
		now.constants(0, 29, 0.1f, 0.1f, m);
		CHECK(now.motion_shown().known);
		// an upscaler took a picture's, and the next one's are set already before its present: they are not this one's
		now.present();
		CHECK(now.evaluated(0, 29));
		now.constants(0, 30, 0.1f, 0.1f, m);
		CHECK(!now.motion_shown().known);
	}
	// FidelityFX, XeSS: the evaluation carries it
	k.evaluated_with(kXess, 0.3f, -0.3f);
	j = k.present();
	CHECK(j.api == kXess && j.y == -0.3f);
	// kStale presents in all after the last evaluation, then none
	for (int i = 1; i < Keeper::kStale; ++i)
		CHECK(k.present().api == kXess);
	CHECK(k.present().api == kNone);
	// kSlots frames' constants are kept: the oldest goes
	for (uint32_t f = 100; f < 100 + Keeper::kSlots + 1; ++f)
		k.constants(0, f, float(f), 0.0f);
	CHECK(!k.evaluated(0, 100) && k.evaluated(0, 101) && k.present().x == 101.0f);
}

/// Her motion vectors are made with the game's clip-to-previous-clip matrix (Streamline's sl::Constants): kept per frame
/// with the jitter, its storage order told from the projection, turned into rows the effect dots with a clip point.
static void test_upscaler_motion()
{
	using namespace upscaler_rules;
	auto mul = [](const float a[4][4], const float b[4][4], float out[4][4]) {
		for (int i = 0; i < 4; ++i)
			for (int j = 0; j < 4; ++j)
			{
				out[i][j] = 0.0f;
				for (int k = 0; k < 4; ++k)
					out[i][j] += a[i][k] * b[k][j];
			}
	};
	auto transpose = [](const float a[4][4], float out[4][4]) {
		for (int i = 0; i < 4; ++i)
			for (int j = 0; j < 4; ++j)
				out[i][j] = a[j][i];
	};
	// a reversed-Z projection with no far plane, as a row vector times it (DirectXMath's order): clip = (a x, b y, n, z)
	const float a = 1.2f, b = 2.1f, n = 0.2f;
	const float proj[4][4] = {{a, 0, 0, 0}, {0, b, 0, 0}, {0, 0, 0, 1}, {0, 0, n, 0}};
	const float unproj[4][4] = {{1 / a, 0, 0, 0}, {0, 1 / b, 0, 0}, {0, 0, 0, 1 / n}, {0, 0, 1, 0}};
	// the camera moved by -d since the frame before (a point's view position then: now + d), and turned 0 (enough here)
	const float d[3] = {0.5f, -0.25f, 1.5f};
	const float move[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {d[0], d[1], d[2], 1}};
	float tmp[4][4], to_prev[4][4];
	mul(unproj, move, tmp);
	mul(tmp, proj, to_prev); // v * unproj * move * proj
	CHECK(matrix_order(proj) == 1);
	float proj_t[4][4], to_prev_t[4][4];
	transpose(proj, proj_t);
	transpose(to_prev, to_prev_t);
	CHECK(matrix_order(proj_t) == -1); // the same, stored for "the matrix times a column vector"
	const float ortho[4][4] = {{a, 0, 0, 0}, {0, b, 0, 0}, {0, 0, 0.01f, 0}, {0, 0, 0.5f, 1}};
	CHECK(matrix_order(ortho) == 0);
	const float near_one[4][4] = {{a, 0, 0, 0}, {0, b, 0, 0}, {0, 0, 0, 1}, {0, 0, 1, 0}};
	CHECK(matrix_order(near_one) == 0); // a near plane at exactly 1: either order - not guessed
	// a point at view (1, -0.5, 4): its clip now, and the frame before's from its view position then
	const float view[3] = {1.0f, -0.5f, 4.0f};
	const float clip[4] = {a * view[0], b * view[1], n, view[2]};
	const float then[4] = {a * (view[0] + d[0]), b * (view[1] + d[1]), n, view[2] + d[2]};
	const float scale[2] = {1.0f, 1.0f};
	for (int order = 0; order < 2; ++order)
	{
		const Motion m = order == 0 ? motion_from(proj, to_prev, scale, 1, 0) : motion_from(proj_t, to_prev_t, scale, 1, 0);
		CHECK(m.known && m.camera_motion == 1 && m.jittered == 0);
		float p[4];
		for (int i = 0; i < 4; ++i)
			p[i] = m.prev_clip[i][0] * clip[0] + m.prev_clip[i][1] * clip[1] + m.prev_clip[i][2] * clip[2] + m.prev_clip[i][3] * clip[3];
		for (int i = 0; i < 2; ++i)
			CHECK(std::fabs(p[i] / p[3] - then[i] / then[3]) < 1e-5f);
		CHECK(std::fabs(p[2] / p[3] - then[2] / then[3]) < 1e-5f);
	}
	// not made: no order told, a NaN in the matrix, no vector scale
	CHECK(!motion_from(ortho, to_prev, scale, 1, 0).known);
	float bad[4][4];
	std::memcpy(bad, to_prev, sizeof bad);
	bad[3][1] = std::nanf("");
	CHECK(!motion_from(proj, bad, scale, 1, 0).known);
	const float none[2] = {0.0f, 1.0f};
	CHECK(!motion_from(proj, to_prev, none, 1, 0).known);

	// kept per frame with the jitter: the evaluated frame's, latched at the present
	Keeper k;
	const Motion m10 = motion_from(proj, to_prev, scale, 1, 0);
	Motion m11 = m10;
	m11.prev_clip[0][3] = 7.0f;
	k.constants(0, 10, 0.1f, 0.1f, m10);
	k.constants(0, 11, 0.2f, 0.2f, m11);
	CHECK(!k.motion().known); // nothing presented yet
	CHECK(k.evaluated(0, 11));
	k.present();
	CHECK(k.motion().known && k.motion().prev_clip[0][3] == 7.0f);
	CHECK(k.evaluated(0, 10));
	k.present();
	CHECK(k.motion().known && k.motion().prev_clip[0][3] == m10.prev_clip[0][3]);
	// FidelityFX / XeSS with no Streamline constants set since the last evaluation: none known with their jitter
	CHECK(!k.evaluated_with(kFidelityFx, 0.3f, 0.3f));
	k.present();
	CHECK(!k.motion().known);
	// ... with constants of their jitter set just before (Cyberpunk with XeSS): those matrices, up to each axis' sign
	k.constants(0, 12, 0.245f, -0.43f, m11);
	CHECK(k.evaluated_with(kXess, -0.245f, 0.43f));
	k.present();
	CHECK(k.motion().known && k.motion().prev_clip[0][3] == 7.0f);
	// claimed once: the next evaluation with no new constants has none
	CHECK(!k.evaluated_with(kXess, -0.245f, 0.43f));
	// constants of another jitter (another frame's): none
	k.constants(0, 13, 0.1f, 0.2f, m10);
	CHECK(!k.evaluated_with(kXess, 0.3f, 0.2f));
	k.present();
	CHECK(!k.motion().known);
	// constants claimed by a Streamline evaluation are not an XeSS one's
	k.constants(0, 14, 0.1f, 0.2f, m10);
	CHECK(k.evaluated(0, 14));
	CHECK(!k.evaluated_with(kXess, 0.1f, 0.2f));
	// gone with the jitter when no evaluation came for kStale presents
	CHECK(k.evaluated(0, 11));
	for (int i = 0; i < Keeper::kStale; ++i)
		k.present();
	CHECK(k.motion().known);
	k.present();
	CHECK(!k.motion().known);

	// the effect's texture the add-on copies her vectors from is found by its size's name (ASTRA_SIZED: name##w##_##h)
	std::ifstream fx_file(ASTRA_FX), layer_file(std::string(ASTRA_SRC) + "/layer.cpp");
	std::stringstream fx, layer;
	fx << fx_file.rdbuf();
	layer << layer_file.rdbuf();
	CHECK(std::regex_search(fx.str(), std::regex(R"(#define\s+ASTRA_SIZED_\(name,\s*w,\s*h\)\s+name\s*##\s*w\s*##\s*_\s*##\s*h)")));
	CHECK(std::regex_search(fx.str(), std::regex(R"(#define\s+AstraMotionTex\s+ASTRA_SIZED\(AstraMotion_\))")));
	CHECK(std::regex_search(fx.str(), std::regex(R"(texture\s+AstraMotionTex\s*\{\s*Width\s*=\s*BUFFER_WIDTH;\s*Height\s*=\s*BUFFER_HEIGHT;\s*Format\s*=\s*RG16F;)")));
	CHECK(layer.str().find("\"AstraMotion_%u_%u\"") != std::string::npos);
}

/// layer.cpp commits the frame's values with every run (removing the commit drew her with stale values and stayed
/// green): on_begin_effects packs and commits them; commit uploads the values only when they draw differently.
static void test_layer_commits_values()
{
	std::ifstream f(std::string(ASTRA_SRC) + "/layer.cpp");
	CHECK(f.good());
	std::stringstream ss;
	ss << f.rdbuf();
	const std::string src = ss.str();
	const auto body = [&src](const char *head) {
		const size_t at = src.find(head);
		return at == std::string::npos ? std::string() : src.substr(at, src.find("\n\t\t}\n", at) - at);
	};
	const std::string begin = body("void on_begin_effects(");
	const size_t pack = begin.find("frame_meta::pack(v, values);"), commit = begin.find("commit(runtime, cmd, next, values);");
	CHECK(pack != std::string::npos && commit != std::string::npos && pack < commit);
	const std::string c = body("bool commit(effect_runtime *runtime, command_list *cmd, const Fetched &next, const float *values)");
	const size_t changed = c.find("const bool values_changed = !g_metaKnown || !frame_meta::same_drawing(values, g_metaHeld);");
	const size_t meta = c.find("planes[n++] = {&g_frameMeta");
	const size_t through = c.find("upload_through(dev, cmd, planes, n)"), held = c.find("std::memcpy(g_metaHeld, values, sizeof(g_metaHeld));");
	CHECK(changed != std::string::npos && meta != std::string::npos && changed < meta);
	CHECK(through != std::string::npos && meta < through && through < held);
	CHECK(body("bool make_frame_meta(").find("g_metaKnown = false;") != std::string::npos);
	CHECK(body("void destroy_layers(").find("g_metaKnown = false;") != std::string::npos);
}

/// Where her planes go: never through the staging ring on D3D10/D3D11, where a buffer copy reaches no texture (she was
/// drawn there from empty textures), and always through it on D3D12, where ReShade's own upload waits for the GPU.
static void test_upload_path()
{
	using pretone_rules::Api;
	using pretone_rules::Upload;
	const struct { Api api; Upload before, present; } table[] = {
		{Api::d3d10, Upload::drawing_list, Upload::immediate},
		{Api::d3d11, Upload::drawing_list, Upload::immediate},
		{Api::d3d12, Upload::staging, Upload::staging},
		{Api::other, Upload::staging, Upload::immediate},
	};
	for (const auto &t : table)
	{
		CHECK(pretone_rules::upload_path(t.api, true) == t.before);
		CHECK(pretone_rules::upload_path(t.api, false) == t.present);
	}
}

/// D3D12: a texture last seen in a compute shader's read state (0x40) is not in the state this pixel draw reads it in.
static void test_pixel_read()
{
	using pretone_rules::pixel_read;
	CHECK(pixel_read(0x80) && pixel_read(0xc0) && pixel_read(0xac3));
	CHECK(!pixel_read(0) && !pixel_read(0x40) && !pixel_read(0x40 | 0x800));
}

/// Two full-screen draws read the scene colour, the later one with a bloom: the first is taken until that is seen, then
/// the later one; when it stops coming the first is taken again, and the next look is further off.
static void test_bloom_pick()
{
	pretone_rules::BloomPick p;
	CHECK(p.take(false) && p.take(true)); // nothing seen yet: the first draw, whatever it reads
	CHECK(p.look(0) && !p.look(1) && !p.look(31) && p.look(32));
	CHECK(!p.end(false) && !p.end(false) && !p.end(false) && !p.end(false) && p.take(false)); // no tonemapper at all: not its business
	CHECK(p.later() && !p.later());
	CHECK(!p.take(false) && p.take(true) && !p.look(32));
	for (int i = 0; i < 100; ++i)
		CHECK(!p.end(true));
	CHECK(!p.end(false) && !p.end(false) && !p.end(true) && !p.take(false)); // two frames without one, then it is back
	CHECK(!p.end(false) && !p.end(false) && p.end(false));
	CHECK(p.take(false) && !p.look(32) && p.look(64));
	for (int i = 0; i < 20; ++i)
	{
		p.later();
		while (!p.end(false)) {}
	}
	CHECK(p.look(uint64_t(32) << 6) && !p.look(32 * 32)); // the wait doubles, up to a point

	// Satisfactory's frame as the add-on traced it, 1920x1080 upscaled to a 2560x1440 present
	const auto tex = [](uint64_t id, uint32_t format, uint32_t w, uint32_t h) {
		passfind::Tex t;
		t.id = id;
		t.format = format;
		t.w = w;
		t.h = h;
		t.kind = passfind::kind_of(format);
		return t;
	};
	const auto draw = [&](passfind::Tex target) {
		passfind::Tracker t;
		t.target = target;
		t.vp_w = target.w;
		t.vp_h = target.h;
		return t;
	};
	const passfind::Tracker copy = draw(tex(1, 90, 1920, 1080)), tonemap = draw(tex(2, 24, 2560, 1440));
	const passfind::Tex copy_reads[] = {tex(3, 10, 1920, 1080)};
	const passfind::Tex tonemap_reads[] = {tex(4, 70, 2048, 1024), tex(5, 26, 1280, 720), tex(6, 10, 2560, 1440)};
	CHECK(passfind::tonemapper_shape(copy, 3, 1, 2560, 1440) && passfind::tonemapper_shape(tonemap, 3, 1, 2560, 1440));
	const passfind::Tex first = passfind::scene_read(copy, copy_reads, 1), last = passfind::scene_read(tonemap, tonemap_reads, 3);
	CHECK(first.id == 3 && passfind::bloom_read(first, copy_reads, 1).tex.id == 0);
	CHECK(last.id == 6 && passfind::bloom_read(last, tonemap_reads, 3).tex.id == 5);
	const uint64_t taken = uint64_t(first.w) << 32 | first.h;
	CHECK(pretone_rules::BloomPick::upscaled_or_same(taken, last.w, last.h) && pretone_rules::BloomPick::upscaled_or_same(taken, 1920, 1080));
	CHECK(!pretone_rules::BloomPick::upscaled_or_same(taken, 960, 540) && !pretone_rules::BloomPick::upscaled_or_same(0, 2560, 1440));
}

/// One version: what the add-on tells the engine is the runner's (astra-gi.toml), so a release cannot carry two.
static void test_one_version()
{
	const auto read = [](const std::string &path) {
		std::ifstream f(path);
		std::stringstream ss;
		ss << f.rdbuf();
		return ss.str();
	};
	std::smatch a, b;
	const std::string link = read(std::string(ASTRA_SRC) + "/link.cpp"), toml = read(std::string(ASTRA_SRC) + "/../runners/unreal/astra-gi.toml");
	CHECK(std::regex_search(link, a, std::regex(R"re(kFoundation = "([0-9.]+)")re")));
	CHECK(std::regex_search(toml, b, std::regex(R"re(\[integration\][^\[]*?\nversion = "([0-9.]+)")re")));
	CHECK(a.size() > 1 && b.size() > 1 && a[1].str() == b[1].str());
}

/// link.cpp: an engine that refuses the hello is not asked again at every reconnect - its socket is stopped (off the
/// present thread) and started when hello_rules::Backoff says; a refused connection's other messages are dropped; an
/// error answering the hello that asked for a larger ring gives the old ring back.
static void test_link_backs_off()
{
	std::ifstream f(std::string(ASTRA_SRC) + "/link.cpp");
	std::stringstream ss;
	ss << f.rdbuf();
	const std::string src = ss.str();
	CHECK(src.find("else if (error && !g_answered)\n\t\t\t\t\trefused(m);") != std::string::npos);
	CHECK(src.find("else if (error && g_asked.waiting)\n\t\t\t\t\tmap_again(") != std::string::npos);
	CHECK(src.find("g_backoff.refused(provider::now_ms());") != std::string::npos && src.find("g_stopper = std::thread([] { g_ws.stop(); });") != std::string::npos);
	CHECK(src.find("if (!g_backoff.due(now))\n\t\t\t\treturn;") != std::string::npos && src.find("g_backoff.answered();") != std::string::npos);
	CHECK(src.find("else if (g_answered && g_asked.lost(now))\n\t\t\tmap_again(") != std::string::npos);
	// ...and a connection that ENDS with its hello unanswered is a refusal too: the refusing engine closes the socket at
	// once and its error is usually lost with it (live, 2026-10-16: 351 hellos in 10 s through the first version)
	const size_t closed = src.find("if (g_ws.generation() != g_generation && g_helloUnanswered)");
	const size_t hello = src.find("if (g_ws.generation() != g_generation)\n");
	CHECK(closed != std::string::npos && hello != std::string::npos && closed < hello);
	CHECK(src.find("refused(\"{\\\"t\\\":\\\"closed\\\"", closed) != std::string::npos);
	CHECK(src.find("if (say_hello(g_asked.first(picture, now)))\n\t\t\t\tg_helloUnanswered = true;") != std::string::npos);
}

// ---- frame_meta: what the effect reads in step with the frame it draws ----------------------------------------------

/// The values land at the texels the effect reads them from, and the effect reads every per-frame value from that
/// texture - never from a uniform (ReShade's one constant buffer per effect is rewritten by the next frame before the
/// GPU draws this one: in Scarlet Skips 577 of 600 frames were drawn with the next frame's uniforms).
static void test_frame_meta()
{
	frame_meta::Values v;
	v.rect[0] = 0.25f;
	v.rect[3] = 0.5f;
	v.active = true;
	v.near_m = 0.1f;
	v.flags = 136.0f;
	v.host_near = 0.2f;
	v.host_far = 1.0e7f;
	v.hdr = true;
	v.identity = true;
	v.warp[1][2] = -0.5f;
	v.warp_t[2] = 3.0f;
	v.tan_host = 0.3f;
	v.aspect = 1.6f;
	v.sun_center[0] = 7.0f;
	v.shadow = 0.6f;
	v.sun_dir[1] = -0.9f;
	v.sun_n = 256.0f;
	v.sun = true;
	v.run = (uint64_t(1) << 40) + 77;
	v.depth_scale[0] = 0.875f;
	v.depth_scale[1] = 0.6f;
	float t[frame_meta::kTexels * 4];
	frame_meta::pack(v, t);
	auto at = [&](int texel, int c) { return t[texel * 4 + c]; };
	CHECK(at(frame_meta::kRect, 0) == 0.25f && at(frame_meta::kRect, 2) == 1.0f && at(frame_meta::kRect, 3) == 0.5f);
	CHECK(at(frame_meta::kPlanes, 0) == 0.1f && at(frame_meta::kPlanes, 2) == 136.0f && at(frame_meta::kPlanes, 3) == 1.0f);
	CHECK(at(frame_meta::kHost, 0) == 0.2f && at(frame_meta::kHost, 1) == 1.0e7f && at(frame_meta::kHost, 2) == 1.0f && at(frame_meta::kHost, 3) == 1.0f);
	CHECK(at(frame_meta::kWarp1, 2) == -0.5f && at(frame_meta::kWarp0, 0) == 1.0f && at(frame_meta::kWarpT, 2) == 3.0f);
	CHECK(at(frame_meta::kWarpTan, 0) == 0.3f && at(frame_meta::kWarpTan, 2) == 1.6f);
	CHECK(at(frame_meta::kSunCenter, 0) == 7.0f && at(frame_meta::kSunCenter, 3) == 0.6f && at(frame_meta::kSunDir, 1) == -0.9f);
	CHECK(at(frame_meta::kSunParams, 2) == 256.0f && at(frame_meta::kSunParams, 3) == 1.0f);
	CHECK(at(frame_meta::kRun, 0) == 77.0f); // 24 bits: exact in a float
	CHECK(at(frame_meta::kDepthScale, 0) == 0.875f && at(frame_meta::kDepthScale, 1) == 0.6f);
	frame_meta::Values off;
	frame_meta::pack(off, t);
	CHECK(at(frame_meta::kPlanes, 3) == 0.0f && at(frame_meta::kHost, 2) == 0.0f && at(frame_meta::kSunParams, 3) == 0.0f);
	CHECK(at(frame_meta::kDepthScale, 0) == 0.0f && at(frame_meta::kDepthScale, 1) == 0.0f); // (0, 0): not measured
	CHECK(at(frame_meta::kJitter, 2) == 0.0f && at(frame_meta::kJitterPrev, 2) == 0.0f); // no upscaler known: she is tested as before
	frame_meta::Values jv;
	jv.jitter[0] = 0.25f, jv.jitter[1] = -0.375f, jv.jitter_api = upscaler_rules::kStreamline;
	jv.jitter_prev[0] = -0.125f, jv.jitter_prev_api = upscaler_rules::kXess;
	frame_meta::pack(jv, t);
	CHECK(at(frame_meta::kJitter, 0) == 0.25f && at(frame_meta::kJitter, 1) == -0.375f && at(frame_meta::kJitter, 2) == 1.0f);
	CHECK(at(frame_meta::kJitterPrev, 0) == -0.125f && at(frame_meta::kJitterPrev, 2) == 3.0f);
	CHECK(at(frame_meta::kInput, 0) == 0.0f); // at presentation, or before a tonemapper
	jv.input = true;
	frame_meta::pack(jv, t);
	CHECK(at(frame_meta::kInput, 0) == 1.0f); // into the upscaler's input
	CHECK(at(frame_meta::kInput, 1) == 0.0f); // its depth not copied: the depth add-on's pick
	jv.input_depth = true;
	frame_meta::pack(jv, t);
	CHECK(at(frame_meta::kInput, 1) == 1.0f);
	jv.input = false;
	frame_meta::pack(jv, t);
	CHECK(at(frame_meta::kInput, 1) == 0.0f); // a copied depth is read only by her pass into the input
	jv.input = true, jv.tone_pair = true;
	frame_meta::pack(jv, t);
	CHECK(at(frame_meta::kInput, 2) == 1.0f); // the picture shown of the pass before's scene: its tone curve measured
	jv.input = false;
	frame_meta::pack(jv, t);
	CHECK(at(frame_meta::kInput, 2) == 0.0f);
	// her motion vectors: the frame's matrix rows, the vectors' scale and flags - made only into the upscaler's input
	frame_meta::Values mv;
	mv.input = true, mv.input_mv = true, mv.motion = true, mv.camera_motion = true;
	mv.prev_clip[0][3] = 0.5f, mv.prev_clip[3][2] = -2.0f;
	mv.mvec_scale[0] = 1.0f / 1707.0f, mv.mvec_scale[1] = 0.25f;
	mv.her_moved[2] = -0.03f, mv.her_moved_known = true;
	frame_meta::pack(mv, t);
	CHECK(at(frame_meta::kInput, 3) == 1.0f);
	CHECK(at(frame_meta::kPrevClip0, 3) == 0.5f && at(frame_meta::kPrevClip3, 2) == -2.0f && at(frame_meta::kPrevClip1, 1) == 1.0f);
	CHECK(at(frame_meta::kMotion, 0) == 1.0f / 1707.0f && at(frame_meta::kMotion, 1) == 0.25f && at(frame_meta::kMotion, 2) == 1.0f &&
		  at(frame_meta::kMotion, 3) == 1.0f);
	CHECK(at(frame_meta::kHerMoved, 2) == -0.03f && at(frame_meta::kHerMoved, 3) == 1.0f);
	mv.input = false; // at presentation, or before a tonemapper: no vectors of hers
	frame_meta::pack(mv, t);
	CHECK(at(frame_meta::kInput, 3) == 0.0f && at(frame_meta::kMotion, 2) == 0.0f && at(frame_meta::kMotion, 3) == 0.0f &&
		  at(frame_meta::kHerMoved, 3) == 0.0f);
	mv.input = true, mv.motion = false; // no matrix known: neither her vectors nor her step
	frame_meta::pack(mv, t);
	CHECK(at(frame_meta::kMotion, 2) == 0.0f && at(frame_meta::kHerMoved, 3) == 0.0f);
	// what touches her: nothing by default; then its place and how far around it the depth bias is off
	CHECK(at(frame_meta::kTouch, 3) == 0.0f);
	mv.touch[1] = -0.4f, mv.touch[2] = -0.7f, mv.touch_reach = 0.27f;
	frame_meta::pack(mv, t);
	CHECK(at(frame_meta::kTouch, 1) == -0.4f && at(frame_meta::kTouch, 2) == -0.7f && at(frame_meta::kTouch, 3) == 0.27f);
	// ...whole while the touch is told and a little after, then down to nothing with no step
	CHECK(provider::touch_reach(0.12f, 0) == 0.12f + provider::kTouchReach);
	CHECK(provider::touch_reach(0.12f, provider::kTouchHoldMs) == 0.12f + provider::kTouchReach);
	CHECK(provider::touch_reach(0.12f, 2 * provider::kTouchHoldMs) == 0.0f && provider::touch_reach(0.12f, 1000000) == 0.0f);
	for (int64_t ms = 0; ms < 2 * provider::kTouchHoldMs; ms += 10)
		CHECK(provider::touch_reach(0.12f, ms) >= provider::touch_reach(0.12f, ms + 10) &&
			  provider::touch_reach(0.12f, ms) - provider::touch_reach(0.12f, ms + 10) < 0.02f);

	std::ifstream f(ASTRA_FX);
	CHECK(f.good());
	std::stringstream ss;
	ss << f.rdbuf();
	const std::string fx = ss.str();
	CHECK(std::regex_search(fx, std::regex(R"(texture\s+AstraFrameTex\s*:\s*ASTRAFRAME\s*;)")));
	const struct
	{
		const char *name;
		int texel;
	} texels[] = {{"Rect", frame_meta::kRect}, {"Planes", frame_meta::kPlanes}, {"Host", frame_meta::kHost}, {"Warp0", frame_meta::kWarp0},
		{"Warp1", frame_meta::kWarp1}, {"Warp2", frame_meta::kWarp2}, {"WarpT", frame_meta::kWarpT}, {"WarpTan", frame_meta::kWarpTan},
		{"SunCenter", frame_meta::kSunCenter}, {"SunRight", frame_meta::kSunRight}, {"SunUp", frame_meta::kSunUp}, {"SunDir", frame_meta::kSunDir},
		{"SunParams", frame_meta::kSunParams}, {"DepthScale", frame_meta::kDepthScale}, {"Jitter", frame_meta::kJitter},
		{"JitterPrev", frame_meta::kJitterPrev}, {"Input", frame_meta::kInput}, {"PrevClip0", frame_meta::kPrevClip0},
		{"PrevClip1", frame_meta::kPrevClip1}, {"PrevClip2", frame_meta::kPrevClip2}, {"PrevClip3", frame_meta::kPrevClip3},
		{"Motion", frame_meta::kMotion}, {"HerMoved", frame_meta::kHerMoved}, {"Touch", frame_meta::kTouch}, {"Bloom", frame_meta::kBloom}, {"Seen", frame_meta::kSeen}};
	for (const auto &x : texels)
	{
		std::smatch m;
		const bool found = std::regex_search(fx, m, std::regex(std::string(R"(static const int AstraFrame)") + x.name + R"(\s*=\s*([0-9]+)\s*;)"));
		CHECK(found && std::stoi(m[1].str()) == x.texel);
		if (!found || std::stoi(m[1].str()) != x.texel)
			std::printf("  AstraFrame%s: not at texel %d in the effect\n", x.name, x.texel);
	}
	// each value the effect reads: the texel AND the component pack() writes it to (AstraHdr reading .w - the identity
	// flag - drew a picture of her before the tonemapper as if at Present)
	const struct
	{
		const char *macro, *texel, *component;
	} reads[] = {{"AstraActive", "Planes", "w"}, {"AstraHdr", "Host", "z"}, {"AstraPlanes", "Planes", "xyz"}, {"HostPlanes", "Host", "xy"},
		{"AstraRect", "Rect", ""}, {"AstraWarpRow0", "Warp0", "xyz"}, {"AstraWarpRow1", "Warp1", "xyz"}, {"AstraWarpRow2", "Warp2", "xyz"},
		{"AstraWarpT", "WarpT", "xyz"}, {"AstraWarpIdentity", "Host", "w"}, {"AstraWarpTan", "WarpTan", "xyz"}, {"SunVActive", "SunParams", "w"},
		{"SunVCenter", "SunCenter", "xyz"}, {"SunVRight", "SunRight", "xyz"}, {"SunVUp", "SunUp", "xyz"}, {"SunVDir", "SunDir", "xyz"},
		{"SunVParams", "SunParams", "xyz"}, {"AstraShadow", "SunCenter", "w"}, {"AstraDepthScaleAuto", "DepthScale", "xy"},
		{"AstraJitter", "Jitter", "xy"}, {"AstraJitterApi", "Jitter", "z"}, {"AstraJitterPrev", "JitterPrev", "xy"}, {"AstraJitterPrevApi", "JitterPrev", "z"},
		{"AstraInput", "Input", "x"}, {"AstraInputDepth", "Input", "y"}, {"AstraTonePair", "Input", "z"}, {"AstraInputMv", "Input", "w"},
		{"AstraPrevClip0", "PrevClip0", ""}, {"AstraPrevClip1", "PrevClip1", ""}, {"AstraPrevClip2", "PrevClip2", ""},
		{"AstraPrevClip3", "PrevClip3", ""}, {"AstraMvecScale", "Motion", "xy"}, {"AstraMotionKnown", "Motion", "z"},
		{"AstraCameraMotion", "Motion", "w"}, {"AstraHerMoved", "HerMoved", "xyz"}, {"AstraHerMovedKnown", "HerMoved", "w"},
		{"AstraTouch", "Touch", ""}, {"AstraBloom", "Bloom", "x"}, {"AstraBloomDiv", "Bloom", "y"}, {"AstraBloomSize", "Bloom", "zw"}, {"AstraEngineDark", "Seen", "x"}};
	for (const auto &r : reads)
	{
		const std::string want = std::string(R"(#define )") + r.macro + R"(\s+\(?ASTRA_FRAME\(AstraFrame)" + r.texel + R"(\))" +
			(*r.component ? std::string(R"(\.)") + r.component + R"(\b)" : std::string(R"((?![.\w]))"));
		const bool ok = std::regex_search(fx, std::regex(want));
		CHECK(ok);
		if (!ok)
			std::printf("  %s: not read from AstraFrame%s.%s\n", r.macro, r.texel, r.component);
	}
	// ...and pack() writes those components: active .w and her planes .xyz of Planes; game near/far .xy, hdr .z,
	// identity .w of Host; shadow .w of SunCenter; the sun view's use .w of SunParams
	frame_meta::Values marks;
	marks.near_m = 11, marks.far_m = 12, marks.flags = 13, marks.active = true, marks.host_near = 21, marks.host_far = 22, marks.hdr = true;
	marks.shadow = 0.25f, marks.sun_half = 31, marks.sun_near = 32, marks.sun_n = 33, marks.sun = true;
	frame_meta::pack(marks, t);
	CHECK(at(frame_meta::kPlanes, 0) == 11 && at(frame_meta::kPlanes, 1) == 12 && at(frame_meta::kPlanes, 2) == 13 && at(frame_meta::kPlanes, 3) == 1);
	CHECK(at(frame_meta::kHost, 0) == 21 && at(frame_meta::kHost, 1) == 22 && at(frame_meta::kHost, 2) == 1 && at(frame_meta::kHost, 3) == 0);
	CHECK(at(frame_meta::kSunCenter, 3) == 0.25f && at(frame_meta::kSunParams, 2) == 33 && at(frame_meta::kSunParams, 3) == 1);
	// the bloom: on only before the tonemapper, with its divisor and size
	CHECK(at(frame_meta::kBloom, 0) == 0.0f);
	marks.bloom = true, marks.bloom_div = 2, marks.bloom_w = 960, marks.bloom_h = 540;
	frame_meta::pack(marks, t);
	CHECK(at(frame_meta::kBloom, 0) == 1.0f && at(frame_meta::kBloom, 1) == 2.0f && at(frame_meta::kBloom, 2) == 960.0f && at(frame_meta::kBloom, 3) == 540.0f);
	marks.hdr = false; // at presentation the bloom is in the picture already: nothing to dim
	frame_meta::pack(marks, t);
	CHECK(at(frame_meta::kBloom, 0) == 0.0f && at(frame_meta::kBloom, 2) == 0.0f);
	marks.hdr = true, marks.bloom = false;

	// the add-on uploads the values only when they draw differently: the run alone is no change; anything else is
	float a1[frame_meta::kTexels * 4], a2[frame_meta::kTexels * 4];
	frame_meta::Values w1;
	frame_meta::pack(w1, a1);
	w1.run = 99;
	frame_meta::pack(w1, a2);
	CHECK(frame_meta::same_drawing(a1, a2));
	for (int i = 0; i < frame_meta::kTexels * 4; ++i)
	{
		frame_meta::pack(frame_meta::Values(), a2);
		a2[i] = a2[i] + 1.0f + std::fabs(a2[i]); // changed (+0.5 would vanish into 1e7, x2+1 keeps -1)
		CHECK(frame_meta::same_drawing(a1, a2) == (i / 4 == frame_meta::kRun));
	}
	frame_meta::pack(frame_meta::Values(), a2);
	a2[frame_meta::kRect * 4] = std::nanf("");
	CHECK(!frame_meta::same_drawing(a2, a2)); // a NaN never passes for "unchanged"

	// a value that changes every frame declared as a uniform again would be read a frame late
	CHECK(!std::regex_search(fx, std::regex(
		R"(uniform\s+\w+\s+(AstraActive|AstraHdr|AstraPlanes|HostPlanes|AstraRect|AstraWarp\w*|SunV\w*|AstraShadow)\b)")));
}

// ---- config_rules: where the add-on is pointed, and ReShade.ini without a shipped one ------------------------------

static void test_config_rules()
{
	using config_rules::option_value;
	const wchar_t *k = L"-AstraConfig";
	// Astra's launcher: two arguments, the path a Windows one (Z:\ under Proton) - after UE4SS's own option
	CHECK(option_value(L"\"C:\\G\\Game-Win64-Shipping.exe\" --ue4ss-path Z:\\p\\ue4ss\\UE4SS.dll -AstraConfig Z:\\p\\astra-reshade.ini", k) ==
		L"Z:\\p\\astra-reshade.ini");
	CHECK(option_value(L"x.exe -AstraConfig Z:\\p\\a.ini -windowed", k) == L"Z:\\p\\a.ini");
	CHECK(option_value(L"x.exe -astraconfig\tZ:\\p\\a.ini", k) == L"Z:\\p\\a.ini"); // letter case, a tab
	// the older single-argument form and both quotings
	CHECK(option_value(L"x.exe -AstraConfig=C:\\p\\a.ini -windowed", k) == L"C:\\p\\a.ini");
	CHECK(option_value(L"x.exe \"-AstraConfig=C:\\a b\\x.ini\" -windowed", k) == L"C:\\a b\\x.ini");
	CHECK(option_value(L"x.exe -AstraConfig=\"C:\\a b\\x.ini\" -windowed", k) == L"C:\\a b\\x.ini");
	CHECK(option_value(L"x.exe -AstraConfig \"C:\\Users\\A B\\x.ini\" -windowed", k) == L"C:\\Users\\A B\\x.ini");
	CHECK(option_value(L"x.exe \"-AstraConfig\" \"C:\\a b\\x.ini\"", k) == L"C:\\a b\\x.ini");
	// only a drive's path is taken: a share would pick the folder a loader loads a DLL from, and its look-up alone sends
	// the player's Windows login to the share's host (the stage B review)
	using config_rules::local_path;
	CHECK(local_path(L"C:\\Users\\A B\\x.ini") && local_path(L"Z:\\p\\a.ini") && local_path(L"e:/p/a.ini"));
	CHECK(!local_path(L"\\\\host\\s\\x.ini") && !local_path(L"//host/s/x.ini") && !local_path(L"\\\\?\\UNC\\host\\s\\x.ini"));
	CHECK(!local_path(L"\\\\?\\C:\\p\\x.ini") && !local_path(L"\\\\.\\pipe\\x") && !local_path(L"p\\x.ini") && !local_path(L"C:x.ini"));
	CHECK(!local_path(L"") && !local_path(L"C:") && !local_path(L"1:\\x"));
	// a path with blanks whose quotes a launch dropped: up to the .ini that ends a word, never into the next option
	CHECK(option_value(L"x.exe -AstraConfig C:\\Users\\A B\\astra.ini -windowed", k) == L"C:\\Users\\A B\\astra.ini");
	CHECK(option_value(L"x.exe -AstraConfig C:\\Users\\A B\\astra.ini", k) == L"C:\\Users\\A B\\astra.ini");
	CHECK(option_value(L"x.exe -AstraConfig C:\\x.cfg -other C:\\y.ini", k) == L"C:\\x.cfg");
	CHECK(option_value(L"x.exe -AstraConfig C:\\a.ini.bak\\b.ini", k) == L"C:\\a.ini.bak\\b.ini");
	// absent, empty, another option that starts the same, the key inside a value, the first one wins
	CHECK(option_value(L"x.exe -windowed", k).empty());
	CHECK(option_value(L"x.exe -AstraConfig", k).empty());
	CHECK(option_value(L"x.exe -AstraConfig ", k).empty());
	CHECK(option_value(L"x.exe -AstraConfig= -windowed", k).empty());
	CHECK(option_value(L"x.exe -AstraConfig -windowed", k).empty());
	CHECK(option_value(L"x.exe -AstraConfigX C:\\a.ini", k).empty());
	CHECK(option_value(L"x.exe --ue4ss-path C:\\-AstraConfig\\u.dll", k).empty());
	CHECK(option_value(L"x.exe -AstraConfig C:\\1.ini -AstraConfig C:\\2.ini", k) == L"C:\\1.ini");

	// steam_app_id(): SteamAppId wins over SteamGameId; a `_<modid>` suffix is stripped; non-digits mean absent
	using config_rules::steam_app_id;
	CHECK(steam_app_id(L"1721470", L"") == L"1721470");
	CHECK(steam_app_id(L"1721470", L"1546970") == L"1721470"); // SteamAppId wins when both are set
	CHECK(steam_app_id(L"", L"1546970") == L"1546970");
	CHECK(steam_app_id(L"", L"1546970_4000") == L"1546970"); // workshop content: strip the `_<modid>` suffix
	CHECK(steam_app_id(L"", L"").empty());                   // neither set: no SteamAppId at all
	CHECK(steam_app_id(L"abc", L"1546970") == L"1546970");    // SteamAppId present but not digits: skip it
	CHECK(steam_app_id(L"172x", L"").empty());
	CHECK(steam_app_id(L"17214700", L"").size() == 8);        // no digit limit (unlike parse_port)

	// steam_profile_ini(): <astra games root>/<appid>/astra-reshade.ini, with no argv at all
	using config_rules::steam_profile_ini;
	const wchar_t *id = L"1721470";
	// native Windows: %APPDATA%\astra\astra\data\games\<appid>\astra-reshade.ini (ROAMING, never %LOCALAPPDATA%)
	CHECK(steam_profile_ini(false, id, L"", L"", L"C:\\Users\\A\\AppData\\Roaming") ==
		L"C:\\Users\\A\\AppData\\Roaming\\astra\\astra\\data\\games\\1721470\\astra-reshade.ini");
	CHECK(steam_profile_ini(false, id, L"", L"", L"C:\\Users\\A\\AppData\\Roaming\\") == // a trailing backslash: no double one
		L"C:\\Users\\A\\AppData\\Roaming\\astra\\astra\\data\\games\\1721470\\astra-reshade.ini");
	CHECK(steam_profile_ini(false, id, L"/home/a", L"/home/a/.local/share", L"").empty()); // native but no %APPDATA%: no path
	// Proton/Wine: Z: + WINE_HOST_XDG_DATA_HOME/astra/games/<appid>, when set (NOT $XDG_DATA_HOME itself - Wine
	// clears that from the Windows env; config.cpp reads the WINE_HOST_ name instead, confirmed live)
	CHECK(steam_profile_ini(true, id, L"/home/a", L"/home/a/.local/share", L"") == L"Z:/home/a/.local/share/astra/games/1721470/astra-reshade.ini");
	CHECK(steam_profile_ini(true, id, L"/home/a", L"/home/a/.local/share/", L"") == // a trailing slash: no double one
		L"Z:/home/a/.local/share/astra/games/1721470/astra-reshade.ini");
	// Proton/Wine, no WINE_HOST_XDG_DATA_HOME: built from WINE_HOST_HOME + /.local/share
	CHECK(steam_profile_ini(true, id, L"/home/a", L"", L"") == L"Z:/home/a/.local/share/astra/games/1721470/astra-reshade.ini");
	CHECK(steam_profile_ini(true, id, L"/home/a/", L"", L"") == L"Z:/home/a/.local/share/astra/games/1721470/astra-reshade.ini");
	CHECK(steam_profile_ini(true, id, L"", L"", L"C:\\Users\\A\\AppData\\Roaming").empty()); // Wine: %APPDATA% is never asked
	CHECK(steam_profile_ini(true, id, L"", L"", L"").empty());                               // Wine, neither WINE_HOST_HOME nor _XDG_DATA_HOME
	CHECK(steam_profile_ini(false, L"", L"/home/a", L"", L"C:\\Users\\A\\AppData\\Roaming").empty()); // a missing SteamAppId: no path, on either OS
	CHECK(steam_profile_ini(true, L"", L"/home/a", L"", L"").empty());
	// steam_profile_dir(): the same folder, with its trailing separator (the loader's play-arm.json and log live there)
	using config_rules::steam_profile_dir;
	CHECK(steam_profile_dir(true, id, L"/home/a", L"", L"") == L"Z:/home/a/.local/share/astra/games/1721470/");
	CHECK(steam_profile_dir(false, id, L"", L"", L"C:\\R") == L"C:\\R\\astra\\astra\\data\\games\\1721470\\");
	CHECK(steam_profile_dir(true, L"", L"/home/a", L"", L"").empty());
	CHECK(config_rules::file_in(L"Z:/p/", L"play-arm.json") == L"Z:/p/play-arm.json");
	CHECK(config_rules::file_in(L"", L"play-arm.json").empty()); // no profile: no path, never a bare name in the CWD
	// astra_games_root() + inside(): an -AstraConfig is taken only below Astra's games root (the stage B security
	// review: any other folder - a Workshop item's - could hold a reshade\ folder a loader would load)
	using config_rules::astra_games_root;
	using config_rules::inside;
	const std::wstring win_root = astra_games_root(false, L"", L"", L"C:\\Users\\A\\AppData\\Roaming\\");
	CHECK(win_root == L"C:\\Users\\A\\AppData\\Roaming\\astra\\astra\\data\\games\\");
	CHECK(astra_games_root(true, L"/home/a", L"", L"") == L"Z:/home/a/.local/share/astra/games/");
	CHECK(astra_games_root(true, L"/home/a", L"/x/data", L"") == L"Z:/x/data/astra/games/");
	CHECK(astra_games_root(true, L"/home/a", L"x/data", L"") == L"Z:/home/a/.local/share/astra/games/"); // relative: ignored
	CHECK(astra_games_root(false, L"/home/a", L"", L"").empty() && astra_games_root(true, L"", L"", L"C:\\R").empty());
	CHECK(steam_profile_dir(false, id, L"", L"", L"C:\\R") == astra_games_root(false, L"", L"", L"C:\\R") + id + L"\\");
	CHECK(inside(L"C:\\Users\\A\\AppData\\Roaming\\astra\\astra\\data\\games\\1091500\\astra-reshade.ini", win_root));
	CHECK(inside(L"c:\\users\\a\\appdata\\roaming\\ASTRA\\astra\\data\\games\\1091500\\x.ini", win_root)); // any case
	CHECK(inside(L"Z:\\home\\a\\.local\\share\\astra\\games\\1091500\\a.ini", L"Z:/home/a/.local/share/astra/games/"));
	CHECK(!inside(L"C:\\Users\\A\\AppData\\Roaming\\astra\\astra\\data\\games\\", win_root)); // the root itself
	CHECK(!inside(L"C:\\Users\\A\\AppData\\Roaming\\astra\\astra\\data\\games", win_root));
	CHECK(!inside(L"C:\\Users\\A\\AppData\\Roaming\\astra\\astra\\data\\games2\\x\\a.ini", win_root)); // a sibling's name
	CHECK(!inside(L"C:\\Program Files (x86)\\Steam\\steamapps\\workshop\\content\\1\\2\\a.ini", win_root));
	CHECK(!inside(L"C:\\Users\\A\\AppData\\Roaming\\astra\\astra\\data\\games\\1\\a.ini", L"")); // no root: nothing
	// profile_file(): exactly <root>\<profile>\<file>, the launcher's ${profile}/astra-reshade.ini - never a file in
	// the root itself (the whole games root as a profile), nor deeper down
	using config_rules::profile_file;
	CHECK(profile_file(L"C:\\Users\\A\\AppData\\Roaming\\astra\\astra\\data\\games\\1091500\\astra-reshade.ini", win_root));
	CHECK(profile_file(L"Z:\\home\\a\\.local\\share\\astra\\games\\1091500\\a.ini", L"Z:/home/a/.local/share/astra/games/"));
	CHECK(profile_file(L"C:\\R\\astra\\astra\\data\\games\\4242\\a.ini", L"C:\\R\\astra\\astra\\data\\games")); // a root without its slash
	CHECK(!profile_file(L"C:\\Users\\A\\AppData\\Roaming\\astra\\astra\\data\\games\\x.ini", win_root));
	CHECK(!profile_file(L"C:\\Users\\A\\AppData\\Roaming\\astra\\astra\\data\\games\\1091500\\ue4ss\\a.ini", win_root));
	CHECK(!profile_file(L"C:\\Users\\A\\AppData\\Roaming\\astra\\astra\\data\\games\\1091500\\", win_root)); // no file
	CHECK(!profile_file(L"C:\\Users\\A\\AppData\\Roaming\\astra\\astra\\data\\games\\\\a.ini", win_root)); // no folder
	CHECK(!profile_file(L"C:\\Users\\A\\AppData\\Roaming\\astra\\astra\\data\\games2\\1\\a.ini", win_root));
	// profile_dir_of(): the root as spelled and the one folder - the same profile an argv start and a play-arm start
	// see (steam_profile_dir), whatever the full path's slashes and case (the stage B security review, S3)
	using config_rules::profile_dir_of;
	CHECK(profile_dir_of(L"C:\\Users\\A\\AppData\\Roaming\\astra\\astra\\data\\games\\1091500\\astra-reshade.ini", win_root) ==
		steam_profile_dir(false, L"1091500", L"", L"", L"C:\\Users\\A\\AppData\\Roaming"));
	CHECK(profile_dir_of(L"c:\\users\\a\\appdata\\roaming\\astra\\astra\\data\\games\\1091500\\x.ini", win_root) == win_root + L"1091500\\");
	CHECK(profile_dir_of(L"Z:\\home\\a\\.local\\share\\astra\\games\\1091500\\astra-reshade.ini", L"Z:/home/a/.local/share/astra/games/") ==
		steam_profile_dir(true, L"1091500", L"/home/a", L"", L""));
	CHECK(profile_dir_of(L"C:\\R\\astra\\astra\\data\\games\\4242\\a.ini", L"C:\\R\\astra\\astra\\data\\games") == L"C:\\R\\astra\\astra\\data\\games\\4242\\");
	CHECK(profile_dir_of(L"C:\\Users\\A\\AppData\\Roaming\\astra\\astra\\data\\games\\1091500\\x\\a.ini", win_root).empty()); // deeper
	CHECK(profile_dir_of(L"C:\\Users\\A\\AppData\\Roaming\\astra\\astra\\data\\games\\a.ini", win_root).empty());           // the root
	CHECK(profile_dir_of(L"C:\\elsewhere\\1091500\\a.ini", win_root).empty() && profile_dir_of(L"", win_root).empty());
	// names_a_file(): the given string's last part, before Windows resolves `.`/`..` away
	using config_rules::names_a_file;
	CHECK(names_a_file(L"C:\\R\\games\\4242\\astra-reshade.ini") && names_a_file(L"Z:/x/4242/a.ini") && names_a_file(L"a.ini"));
	CHECK(!names_a_file(L"C:\\R\\games\\4242\\x\\y\\..") && !names_a_file(L"C:\\R\\games\\4242\\a.ini\\."));
	CHECK(!names_a_file(L"C:\\R\\games\\4242\\") && !names_a_file(L"Z:/x/4242/") && !names_a_file(L"C:\\R\\games\\4242\\..."));
	// wine_dirs() / wine_home_dir(): the Unix $HOME/$XDG_DATA_HOME by any Wine's names - Wine 11+'s WINE_HOST_ ones,
	// else Wine 10's own (XDG_DATA_HOME as it is, HOME only as WINEHOMEDIR). With the WINE_HOST_ names alone, Proton 9
	// and 10 (Wine 10 and older) found no root at all: every Astra start ran the game without mods
	using config_rules::wine_dirs;
	using config_rules::wine_home_dir;
	const auto root_of = [](const config_rules::WineDirs &w) { return astra_games_root(true, w.home, w.xdg_data_home, L""); };
	// Wine 11+: its WINE_HOST_ names, taken at their word (XDG_DATA_HOME and WINEHOMEDIR not asked)
	CHECK(root_of(wine_dirs(L"/home/a", L"", L"/x/data", L"\\??\\Z:\\home\\b")) == L"Z:/home/a/.local/share/astra/games/");
	CHECK(root_of(wine_dirs(L"/home/a", L"/a/data", L"/x/data", L"\\??\\Z:\\home\\b")) == L"Z:/a/data/astra/games/");
	CHECK(root_of(wine_dirs(L"", L"/a/data", L"", L"")) == L"Z:/a/data/astra/games/");
	// Wine 10 and older: XDG_DATA_HOME first, then WINEHOMEDIR's home - the same root Wine 11's names give
	CHECK(root_of(wine_dirs(L"", L"", L"/a/data", L"\\??\\Z:\\home\\a")) == L"Z:/a/data/astra/games/");
	CHECK(root_of(wine_dirs(L"", L"", L"", L"\\??\\Z:\\home\\a")) == root_of(wine_dirs(L"/home/a", L"", L"", L"")));
	CHECK(root_of(wine_dirs(L"", L"", L"x/data", L"\\??\\Z:\\home\\a")) == L"Z:/home/a/.local/share/astra/games/"); // relative: ignored
	const config_rules::WineDirs w10 = wine_dirs(L"", L"", L"", L"\\??\\Z:\\home\\a");
	CHECK(steam_profile_dir(true, L"1091500", w10.home, w10.xdg_data_home, L"") == L"Z:/home/a/.local/share/astra/games/1091500/");
	CHECK(profile_file(L"Z:\\home\\a\\.local\\share\\astra\\games\\1091500\\astra-reshade.ini", root_of(w10)));
	CHECK(profile_dir_of(L"Z:\\home\\a\\.local\\share\\astra\\games\\1091500\\astra-reshade.ini", root_of(w10)) ==
		steam_profile_dir(true, L"1091500", w10.home, w10.xdg_data_home, L""));
	// none of them (or a WINEHOMEDIR off Z:): no root, so every -AstraConfig is refused and no play-arm start found
	CHECK(root_of(wine_dirs(L"", L"", L"", L"")).empty());
	CHECK(root_of(wine_dirs(L"", L"", L"", L"\\??\\C:\\users\\a")).empty());
	CHECK(!profile_file(L"Z:\\home\\a\\.local\\share\\astra\\games\\1091500\\a.ini", root_of(wine_dirs(L"", L"", L"", L""))));
	// wine_home_dir(): a path on Z: only, `\??\` or not, either slash, Z in either case
	CHECK(wine_home_dir(L"\\??\\Z:\\home\\a") == L"/home/a" && wine_home_dir(L"Z:\\home\\a") == L"/home/a");
	CHECK(wine_home_dir(L"\\??\\z:/home/a/") == L"/home/a/" && wine_home_dir(L"\\??\\Z:\\") == L"/");
	CHECK(wine_home_dir(L"\\??\\unix\\home\\a").empty() && wine_home_dir(L"\\??\\C:\\users\\a").empty());
	CHECK(wine_home_dir(L"\\??\\Z:").empty() && wine_home_dir(L"Z:home").empty() && wine_home_dir(L"").empty());
	CHECK(!names_a_file(L"C:\\R\\games\\4242\\.. ") && !names_a_file(L""));
	// the #5 review, S3: a root only from a USABLE value - absolute, no `.`, `..` or empty part, either slash a
	// separator - and a branch chosen by usability, not by a value being set; the raw Wine 10 names only where ntdll
	// itself is Wine's. Before, a $HOME with `..` (Wine 11+ passes it on as it is, WINE_HOST_HOME) spelled the root with it:
	// every -AstraConfig (a full path) was refused while a start with no argv found the profile through the `..`
	using config_rules::plain_parts;
	using config_rules::usable_unix_dir;
	CHECK(plain_parts(L"C:\\R\\games\\4242\\a.ini") && plain_parts(L"Z:/home/a/.local/share/") && plain_parts(L"/") && plain_parts(L"C:\\"));
	CHECK(!plain_parts(L"/home/a/../b") && !plain_parts(L"/home/./a") && !plain_parts(L"/home//a") && !plain_parts(L"//home/a"));
	CHECK(!plain_parts(L"/home/a\\..\\b") && !plain_parts(L"C:\\R\\...\\x") && !plain_parts(L"C:\\R\\ \\x") && !plain_parts(L"\\\\host\\share"));
	CHECK(usable_unix_dir(L"/home/a") == L"/home/a" && usable_unix_dir(L"/") == L"/" && usable_unix_dir(L"/home/a/") == L"/home/a/");
	CHECK(usable_unix_dir(L"x/data").empty() && usable_unix_dir(L"C:\\x").empty() && usable_unix_dir(L"").empty() && usable_unix_dir(L"~/x").empty());
	// WINEHOMEDIR with `..`, `.` or a doubled separator, and the prefixes that are no Z: path: no home
	CHECK(wine_home_dir(L"\\??\\Z:\\home\\a\\..\\..\\tmp").empty() && wine_home_dir(L"\\??\\Z:\\home\\.\\a").empty());
	CHECK(wine_home_dir(L"\\??\\Z:\\home\\\\a").empty() && wine_home_dir(L"\\??\\Z:\\\\home\\a").empty());
	CHECK(wine_home_dir(L"\\\\?\\Z:\\home\\a").empty() && wine_home_dir(L"\\??\\UNC\\host\\share\\a").empty());
	// ...so neither start finds a root there, the one without argv included; a WINE_HOST_HOME with `..` leaves the root
	// to WINEHOMEDIR, which Wine resolves
	CHECK(root_of(wine_dirs(L"", L"", L"", L"\\??\\Z:\\home\\a\\..\\..\\tmp")).empty());
	CHECK(root_of(wine_dirs(L"/home/x/../a", L"", L"", L"\\??\\Z:\\home\\a")) == L"Z:/home/a/.local/share/astra/games/");
	CHECK(steam_profile_dir(true, L"1091500", L"/home/a/../../tmp", L"", L"").empty());
	CHECK(astra_games_root(true, L"/home//a", L"", L"").empty() && astra_games_root(true, L"", L"/x/../y", L"").empty());
	// an XDG_DATA_HOME that is a Windows path or has `..`: no value, the home stands; `/` is one (the daemon's /astra/games)
	CHECK(root_of(wine_dirs(L"", L"", L"C:\\x", L"\\??\\Z:\\home\\a")) == L"Z:/home/a/.local/share/astra/games/");
	CHECK(root_of(wine_dirs(L"", L"", L"/a/../../tmp", L"\\??\\Z:\\home\\a")) == L"Z:/home/a/.local/share/astra/games/");
	CHECK(root_of(wine_dirs(L"", L"", L"/", L"\\??\\Z:\\home\\a")) == L"Z:/astra/games/");
	// a relative WINE_HOST_XDG_DATA_HOME (or WINE_HOST_HOME) no longer shuts WINEHOMEDIR out
	CHECK(root_of(wine_dirs(L"", L"rel/data", L"", L"\\??\\Z:\\home\\a")) == L"Z:/home/a/.local/share/astra/games/");
	CHECK(root_of(wine_dirs(L"home/a", L"", L"", L"\\??\\Z:\\home\\b")) == L"Z:/home/b/.local/share/astra/games/");
	CHECK(root_of(wine_dirs(L"/home/a", L"rel/data", L"/x/data", L"\\??\\Z:\\home\\b")) == L"Z:/home/a/.local/share/astra/games/");
	// profile_file(): no `.`, `..` or empty part in the path, nor in the root
	CHECK(!profile_file(win_root + L"..\\a.ini", win_root) && !profile_file(win_root + L".\\a.ini", win_root));
	CHECK(!profile_file(L"Z:\\home\\a\\..\\..\\tmp\\1\\a.ini", L"Z:/home/a/../../tmp/"));
	// the raw XDG_DATA_HOME and WINEHOMEDIR only where ntdll exports wine_get_version: a native Windows process that
	// STEAM_COMPAT_DATA_PATH alone made look like Wine reads neither
	config_rules::WineEnv wenv;
	wenv.xdg_data_home = L"/a/data";
	wenv.winehomedir = L"\\??\\Z:\\home\\a";
	CHECK(root_of(config_rules::wine_dirs(wenv)).empty());
	wenv.ntdll_is_wine = true;
	CHECK(root_of(config_rules::wine_dirs(wenv)) == L"Z:/a/data/astra/games/");
	// wine_no_root_why(): "" with a root; with none, every name asked and why it was not taken (the loaders' one WARN)
	using config_rules::wine_no_root_why;
	CHECK(wine_no_root_why(wenv).empty());
	config_rules::WineEnv off_z;
	off_z.ntdll_is_wine = true;
	off_z.winehomedir = L"\\??\\unix\\home\\a";
	const std::wstring why_off_z = wine_no_root_why(off_z);
	CHECK(why_off_z.find(L"\\??\\unix\\home\\a") != std::wstring::npos && why_off_z.find(L"not on Z:") != std::wstring::npos);
	CHECK(why_off_z.find(L"WINE_HOST_HOME") != std::wstring::npos && why_off_z.find(L"XDG_DATA_HOME") != std::wstring::npos);
	off_z.winehomedir = L"\\??\\Z:\\home\\a\n..\\..";
	CHECK(!wine_no_root_why(off_z).empty() && wine_no_root_why(off_z).find(L'\n') == std::wstring::npos);
	wenv.ntdll_is_wine = false;
	CHECK(wine_no_root_why(wenv).find(L"wine_get_version") != std::wstring::npos);
	// the #6 review, S3: a part ending in a dot or a space is no part Windows keeps (it drops them), so HOME=/home/a.
	// gave the root Z:/home/a./..., an -AstraConfig was refused while a start with no argv opened /home/a/...; one rule
	// (windows_stable_part) for a root's parts and an -AstraConfig's last part
	using config_rules::windows_stable_part;
	CHECK(windows_stable_part(L"a") && windows_stable_part(L".local") && windows_stable_part(L"a.ini") && windows_stable_part(L" a"));
	CHECK(!windows_stable_part(L"a.") && !windows_stable_part(L"a ") && !windows_stable_part(L".") && !windows_stable_part(L"..") &&
		!windows_stable_part(L"...") && !windows_stable_part(L""));
	CHECK(!plain_parts(L"/home/a.") && !plain_parts(L"/home/a./x") && !plain_parts(L"Z:/home/a /x") && plain_parts(L"/home/a.b/x"));
	CHECK(astra_games_root(true, L"/home/a.", L"", L"").empty() && astra_games_root(true, L"", L"/data./x", L"").empty());
	CHECK(root_of(wine_dirs(L"/home/a.", L"", L"", L"\\??\\Z:\\home\\a.")).empty());
	CHECK(!names_a_file(L"C:\\R\\games\\4242\\astra-reshade.ini.") && !names_a_file(L"C:\\R\\games\\4242\\astra-reshade.ini "));
	CHECK(!profile_file(win_root + L"4242.\\a.ini", win_root) && !profile_file(win_root + L"4242\\a.ini.", win_root));
	// DirFault: one verdict for the root and the WARN's reason
	using config_rules::DirFault;
	CHECK(config_rules::unix_dir_fault(L"") == DirFault::unset && config_rules::unix_dir_fault(L"x/y") == DirFault::relative);
	CHECK(config_rules::unix_dir_fault(L"/home/a.") == DirFault::odd_part && config_rules::unix_dir_fault(L"/home/a") == DirFault::none);
	CHECK(config_rules::wine_home_fault(L"") == DirFault::unset && config_rules::wine_home_fault(L"\\??\\unix\\home\\a") == DirFault::off_z);
	CHECK(config_rules::wine_home_fault(L"\\??\\Z:\\home\\a.") == DirFault::odd_part && config_rules::wine_home_fault(L"\\??\\Z:\\home\\a") == DirFault::none);
	config_rules::WineEnv dot_home;
	dot_home.ntdll_is_wine = true;
	dot_home.host_home = L"/home/a.";
	dot_home.winehomedir = L"\\??\\Z:\\home\\a.";
	CHECK(wine_no_root_why(dot_home).find(L"trailing dot") != std::wstring::npos);

	// the port and token: the first source present decides BOTH, never a mix
	using config_rules::BridgeSource;
	const auto src = [](const wchar_t *name, bool present, const wchar_t *port, const wchar_t *token) {
		BridgeSource s;
		s.name = name, s.present = present, s.port = port, s.token = token;
		return s;
	};
	config_rules::Bridge b = config_rules::pick_bridge({ src(L"Z:\\p\\a.ini", true, L"25601", L"tok-1"), src(L"environment", true, L"9", L"env"),
		src(L"ReShade.ini [ASTRA]", true, L"7", L"old") });
	CHECK(b.port == 25601 && b.token == "tok-1" && b.source == L"Z:\\p\\a.ini");
	// every rung of config.cpp's real 4-source chain: -AstraConfig, the SteamAppId-found profile ini, the
	// environment, ReShade.ini [ASTRA] - each rung wins when the ones above it are absent, never a mix
	b = config_rules::pick_bridge({ src(L"Z:\\p\\a.ini", false, L"", L""), src(L"Z:\\games\\1721470\\astra-reshade.ini", true, L"25610", L"tok-profile"),
		src(L"environment", true, L"25611", L"tok-env"), src(L"ReShade.ini [ASTRA]", true, L"25612", L"tok-rs") });
	CHECK(b.port == 25610 && b.token == "tok-profile" && b.source == L"Z:\\games\\1721470\\astra-reshade.ini");
	b = config_rules::pick_bridge({ src(L"Z:\\p\\a.ini", false, L"", L""), src(L"profile (no SteamAppId)", false, L"", L""),
		src(L"environment", true, L"25611", L"tok-env"), src(L"ReShade.ini [ASTRA]", true, L"25612", L"tok-rs") });
	CHECK(b.port == 25611 && b.token == "tok-env" && b.source == L"environment");
	b = config_rules::pick_bridge({ src(L"Z:\\p\\a.ini", true, L" 25602 ", L""), src(L"ReShade.ini [ASTRA]", true, L"7", L"old") });
	CHECK(b.port == 25602 && b.token.empty()); // the launcher's empty token lets no stale one through
	b = config_rules::pick_bridge({ src(L"Z:\\p\\a.ini", false, L"", L""), src(L"environment", false, L"", L""),
		src(L"ReShade.ini [ASTRA]", true, L"25603", L"rs") });
	CHECK(b.port == 25603 && b.token == "rs" && b.source == L"ReShade.ini [ASTRA]");
	b = config_rules::pick_bridge({ src(L"a", false, L"1", L"x") });
	CHECK(b.port == config_rules::kDefaultPort && b.token.empty() && b.source == L"defaults");
	for (const wchar_t *bad : { L"", L"0", L"65536", L"-5", L"80x", L"1234567", L"8 0" })
		CHECK(config_rules::pick_bridge({ src(L"a", true, bad, L"") }).port == config_rules::kDefaultPort);
	CHECK(config_rules::pick_bridge({ src(L"a", true, L"65535", L"") }).port == 65535);
	CHECK(config_rules::clean_token(L" a\"b\\c\x01" L"d\x7f" L"e ") == "abcde");
	CHECK(config_rules::clean_token(std::wstring(400, L'z')).size() == 256);
	// [tone] Path's word: present and upscaler in any case, anything else is the default
	for (const wchar_t *word : { L"present", L"Present", L"PRESENT" })
		CHECK(config::tone_path_of(word) == 1);
	CHECK(config::tone_path_of(L"upscaler") == 2 && config::tone_path_of(L"Upscaler") == 2);
	for (const wchar_t *word : { L"", L"auto", L"presents", L"presen", L"1", L"\x43f\x440\x435" })
		CHECK(config::tone_path_of(word) == 0);
	CHECK(config::Settings().tone_path == 0);

	// ReShade.ini's lists through its API: elements each ended by '\0'
	const char raw[] = ".\\a\\**\0.\\b\0";
	CHECK((config_rules::split_list(raw, sizeof(raw) - 1) == std::vector<std::string> { ".\\a\\**", ".\\b" }));
	CHECK(config_rules::split_list("", 0).empty());
	CHECK((config_rules::split_list(raw, sizeof(raw) - 1) == config_rules::split_list(config_rules::join_list({ ".\\a\\**", ".\\b" }).data(),
		config_rules::join_list({ ".\\a\\**", ".\\b" }).size())));
	// her shaders' folder: added once, at the end, a person's own paths kept; compared as Windows compares paths
	std::vector<std::string> paths;
	CHECK(config_rules::add_search_path(paths, config_rules::kEffectSearchPath) && paths == std::vector<std::string> { ".\\astra-reshade\\Shaders\\**" });
	CHECK(!config_rules::add_search_path(paths, config_rules::kEffectSearchPath) && paths.size() == 1);
	paths = { ".\\reshade-shaders\\Shaders\\**" };
	CHECK(config_rules::add_search_path(paths, config_rules::kEffectSearchPath) && paths.size() == 2 && paths[0] == ".\\reshade-shaders\\Shaders\\**");
	paths = { "./Astra-ReShade/shaders/**" };
	CHECK(!config_rules::add_search_path(paths, config_rules::kEffectSearchPath));
	// the seeds name what the manual install's ReShade.ini set and ReShade's defaults lack
	bool preset = false, tutorial = false, any_size = false, d32s8 = false;
	for (const config_rules::Seed &s : config_rules::kSeeds)
	{
		preset |= std::string(s.section) == "GENERAL" && std::string(s.key) == "PresetPath" && std::string(s.value) == ".\\astra-reshade\\AstraPreset.ini";
		tutorial |= std::string(s.section) == "OVERLAY" && std::string(s.key) == "TutorialProgress" && std::string(s.value) == "4";
		// the game's depth: any size (Unreal draws below the screen's resolution), Unreal's scene format only (D32S8 = 6
		// in ReShade's generic-depth add-on's FilterFormat; its shadow maps are D16)
		any_size |= std::string(s.section) == "DEPTH" && std::string(s.key) == "UseAspectRatioHeuristics" && std::string(s.value) == "0";
		d32s8 |= std::string(s.section) == "DEPTH" && std::string(s.key) == "FilterFormat" && std::string(s.value) == "6";
	}
	CHECK(preset && tutorial);
	CHECK(any_size && d32s8);
}

/// A game's profile's [reshade] lines (Cyberpunk 2077 under FSR 2.1 needs DEPTH.DepthCopyBeforeClears=1, 2026-12-08):
/// SECTION.Key=value read with the spaces around its parts dropped; anything else left out.
static void test_reshade_keys()
{
	using config_rules::ReShadeKey;
	using config_rules::parse_reshade_key;
	ReShadeKey k;
	CHECK(parse_reshade_key("DEPTH.DepthCopyBeforeClears=1", k) && k.section == "DEPTH" && k.key == "DepthCopyBeforeClears" && k.value == "1");
	CHECK(parse_reshade_key("  DEPTH . DepthCopyAtClearIndex = 0 ", k) == false); // spaces inside a name: not a name
	CHECK(parse_reshade_key(" DEPTH.DepthCopyAtClearIndex = 0 ", k) && k.key == "DepthCopyAtClearIndex" && k.value == "0");
	CHECK(parse_reshade_key("DEPTH.FilterFormat=", k) && k.value.empty()); // an empty value is ReShade's to read
	CHECK(parse_reshade_key("DEPTH.Heuristics=1, 0.5,-2", k) && k.value == "1, 0.5,-2");
	// only DEPTH (the stage B security review, S3): the sections whose keys name folders ReShade loads from or writes
	// into are never set from a profile's ini, and no value is a path
	CHECK(!parse_reshade_key("GENERAL.PresetPath=.\\astra-reshade\\Other.ini", k));
	CHECK(!parse_reshade_key("GENERAL.EffectSearchPaths=\\\\host\\x\\Shaders", k));
	CHECK(!parse_reshade_key("ADDON.AddonPath=\\\\host\\x", k));
	CHECK(!parse_reshade_key("SCREENSHOT.SavePath=C:\\x", k));
	CHECK(!parse_reshade_key("depth.DepthCopyBeforeClears=1", k)); // spelled as ReShade spells it
	CHECK(!parse_reshade_key("DEPTH.DepthCopyBeforeClears=\\\\host\\x", k) && !parse_reshade_key("DEPTH.Key=C:/x", k));
	CHECK(!parse_reshade_key("DepthCopyBeforeClears=1", k));   // no section
	CHECK(!parse_reshade_key("DEPTH.=1", k) && !parse_reshade_key(".Key=1", k));
	CHECK(!parse_reshade_key("DEPTH.DepthCopyBeforeClears", k)); // no value
	CHECK(!parse_reshade_key("DEPTH.Key=a\x01" "b", k));         // a control character (a non-ASCII one, as config.cpp reads it)
	CHECK(!parse_reshade_key("DEP-TH.Key=1", k));
}

int main(int argc, char **argv)
{
	test_size();
	test_lines();
	test_gather();
	test_provider();
	test_view();
	test_camera_pace();
	test_frame_lock();
	test_ring();
	test_carry();
	test_ring_star();
	test_star_carry();
	test_star_age();
	test_carry_over_a_hitch();
	test_feet_rules();
	test_light_rules();
	test_passfind();
	test_pretone_rules();
	test_outbox();
	test_link_sends_through_the_outbox();
	test_hello_rules();
	test_edge_room();
	test_link_lets_go_before_hello_again();
	test_link_waits_for_a_provider_camera_before_hello();
	test_link_waits_for_a_provider_camera_before_opening_the_socket();
	test_link_backs_off();
	test_layer_commits_values();
	test_upload_path();
	test_pixel_read();
	test_bloom_pick();
	test_one_version();
	test_tone();
	test_tone_in_effect();
	test_tone_fit();
	test_tone_bend();
	test_tone_hdr();
	test_tone_own_bloom();
	test_frame_meta();
	test_upscaler_jitter();
	test_upscaler_motion();
	test_tag_book();
	test_xess_inputs();
	test_present_pace();
	test_wait_gate();
	test_cue_gate();
	test_her_edge();
	test_config_rules();
	test_reshade_keys();
	if (argc > 1)
		test_lua_lines(argv[1]);
	std::printf("%d checks, %d failed\n", g_checks, g_failed);
	return g_failed == 0 ? 0 : 1;
}
