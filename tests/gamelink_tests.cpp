// src/gamelink_rules.h (Astra Link, the game's side): the link file is taken only as link-v1.md §2 writes it; the first
// hello spends the file's token and a dropped session resumes, back to the file after refused resumes; `end` stops it
// for good; the context, events and quiet go only as granted, at their rates, and again at every new session.
#include "../src/gamelink_rules.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace gamelink_rules;

static int fails = 0, checks = 0;
static void expect(bool ok, const char *what)
{
	++checks;
	if (!ok)
		++fails, std::printf("FAIL: %s\n", what);
}

static bool has(const std::vector<std::string> &v, const std::string &part)
{
	for (const auto &s : v)
		if (s.find(part) != std::string::npos)
			return true;
	return false;
}

static int count(const std::vector<std::string> &v, const std::string &part)
{
	int n = 0;
	for (const auto &s : v)
		n += s.find(part) != std::string::npos;
	return n;
}

static const int64_t kNowUnix = 1765200000000;

static std::string file_text(const std::string &url, const std::string &token = "tok-1", const std::string &integration = "astra.cyberpunk2077",
	int64_t expires = kNowUnix + 600000)
{
	return "{\"schema\":1,\"url\":\"" + url + "\",\"token\":\"" + token + "\",\"integration\":\"" + integration +
		"\",\"game\":\"1091500\",\"issued_unix_ms\":" + std::to_string(kNowUnix) + ",\"expires_unix_ms\":" + std::to_string(expires) + "}";
}

static LinkFile file_of(const std::string &token)
{
	LinkFile f;
	std::string why;
	read_link_file(file_text("ws://127.0.0.1:4242/link", token), "astra.cyberpunk2077", kNowUnix, f, why);
	return f;
}

static std::string welcome(const std::string &resume, const std::string &granted)
{
	return "{\"t\":\"welcome\",\"resume\":\"" + resume + "\",\"granted\":" + granted + ",\"limits\":{\"max_message_bytes\":65536}}";
}

static const char *kAll = "{\"tools\":[],\"triggers\":[],\"events\":[\"session_started\",\"player_died\",\"player_hurt\"],\"context\":true,"
						  "\"skill\":true,\"speaks\":true}";

static void test_json()
{
	Json v;
	expect(parse("{\"a\":[1,2.5,-3e2],\"b\":{\"c\":\"x\\\"y\\\\z\\n\"},\"d\":true,\"e\":null}", v) && v.kind == Json::Object, "an object parses");
	const Json *a = v.get("a");
	expect(a != nullptr && a->items.size() == 3 && a->items[1].n == 2.5 && a->items[2].n == -300, "numbers parse whatever the locale (from_chars)");
	expect(v.get("b")->str("c") != nullptr && *v.get("b")->str("c") == "x\"y\\z\n", "escapes are read");
	expect(v.flag("d") && !v.flag("e") && !v.flag("missing"), "flag is true only for true");
	expect(parse("\"\\u0416\\ud83d\\ude00\"", v) && v.s == "\xD0\x96\xF0\x9F\x98\x80", "\\u escapes and a surrogate pair become UTF-8");
	expect(!parse("\"\\ud83d\"", v), "a lone high surrogate is refused");
	expect(!parse("{\"a\":1} x", v), "something after the value is refused");
	expect(!parse("{\"a\":1,}", v), "a trailing comma is refused");
	expect(!parse("\"a\nb\"", v), "a raw control character in a string is refused");
	expect(!parse("1e999", v), "an infinite number is refused");
	std::string deep;
	for (int i = 0; i < 40; ++i)
		deep += "[";
	expect(!parse(deep, v), "nesting past the bound is refused (no stack overflow)");
	const std::string odd = std::string("q\"b\\s\x01\n\xD0\x96");
	expect(parse(quote(odd), v) && v.s == odd, "quote() reads back as the same string");
}

static void test_flat_object()
{
	expect(flat_object("{\"district\":\"watson\",\"hour\":21,\"combat\":false,\"health_pct\":87.5}"), "a flat object of plain values");
	expect(flat_object("") && flat_object("{}"), "nothing is {}");
	expect(!flat_object("{\"a\":{\"b\":1}}"), "a nested object is not flat");
	expect(!flat_object("{\"a\":[1]}"), "an array is not flat");
	expect(!flat_object("{\"a\":null}"), "null is no value of the profile");
	expect(!flat_object("{\"a\":1,\"a\":2}"), "a key twice is refused");
	expect(!flat_object("[1]") && !flat_object("{\"a\":"), "not an object, or not JSON");
}

static void test_link_file()
{
	LinkFile f;
	std::string why;
	expect(read_link_file(file_text("ws://127.0.0.1:4242/link"), "astra.cyberpunk2077", kNowUnix, f, why) && f.port == 4242 && f.path == "/link" &&
			   f.token == "tok-1" && f.game == "1091500" && f.expires_unix_ms == kNowUnix + 600000,
		"a good file is read");
	expect(read_link_file(file_text("ws://127.0.0.1:4242"), "astra.cyberpunk2077", kNowUnix, f, why) && f.path == "/", "no path is /");
	expect(!read_link_file(file_text("ws://localhost:4242/link"), "astra.cyberpunk2077", kNowUnix, f, why), "another host is refused");
	expect(!read_link_file(file_text("wss://127.0.0.1:4242/link"), "astra.cyberpunk2077", kNowUnix, f, why), "another scheme is refused");
	expect(!read_link_file(file_text("ws://127.0.0.1:0/link"), "astra.cyberpunk2077", kNowUnix, f, why), "port 0 is refused");
	expect(!read_link_file(file_text("ws://127.0.0.1:70000/link"), "astra.cyberpunk2077", kNowUnix, f, why), "a port past 65535 is refused");
	expect(!read_link_file(file_text("ws://127.0.0.1:42x/link"), "astra.cyberpunk2077", kNowUnix, f, why), "a port with a letter is refused");
	expect(!read_link_file(file_text("ws://127.0.0.1:4242/link?a=1"), "astra.cyberpunk2077", kNowUnix, f, why), "a query is refused");
	expect(!read_link_file(file_text("ws://127.0.0.1:4242/li nk"), "astra.cyberpunk2077", kNowUnix, f, why), "a space in the path is refused");
	expect(!read_link_file(file_text("ws://127.0.0.1:4242/link", "a b"), "astra.cyberpunk2077", kNowUnix, f, why), "a token with a space is refused");
	expect(!read_link_file(file_text("ws://127.0.0.1:4242/link", ""), "astra.cyberpunk2077", kNowUnix, f, why), "an empty token is refused");
	expect(!read_link_file(file_text("ws://127.0.0.1:4242/link", std::string(513, 'a')), "astra.cyberpunk2077", kNowUnix, f, why),
		"a token past 512 characters is refused");
	expect(!read_link_file(file_text("ws://127.0.0.1:4242/link", "t", "astra.witcher3"), "astra.cyberpunk2077", kNowUnix, f, why) &&
			   why.find("astra.witcher3") != std::string::npos,
		"a file for another integration is refused, and the log says which");
	expect(!read_link_file(file_text("ws://127.0.0.1:4242/link", "t", "astra.cyberpunk2077", kNowUnix), "astra.cyberpunk2077", kNowUnix, f, why),
		"an expired file is refused (left from an earlier Play)");
	expect(!read_link_file("{\"schema\":2,\"url\":\"ws://127.0.0.1:1/\",\"token\":\"t\",\"integration\":\"x\",\"expires_unix_ms\":9e15}", "x", kNowUnix,
			   f, why),
		"another schema is refused");
	expect(!read_link_file("{\"schema\":1,\"url\":\"ws://127.0.0.1:1/\",\"token\":\"t\",\"integration\":\"x\"}", "x", kNowUnix, f, why),
		"a file that does not say when it expires is refused");
	expect(!read_link_file(file_text("ws://127.0.0.1:4242/link") + std::string(5000, ' '), "astra.cyberpunk2077", kNowUnix, f, why),
		"a file past 4 KiB is refused");
}

static void test_tokens_and_resume()
{
	std::vector<std::string> log;
	Session s("astra.cyberpunk2077", "astra-reshade", [&](const std::string &l) { log.push_back(l); });
	expect(s.needs_new_file(), "no file yet: a file is needed");
	s.set_file(file_of("tok-1"));
	expect(!s.needs_new_file(), "a fresh token is enough");

	std::string h = s.on_open(0, kNowUnix);
	Json v;
	expect(parse(h, v) && *v.str("t") == "hello" && *v.str("token") == "tok-1" && v.get("resume") == nullptr && *v.str("integration") == "astra.cyberpunk2077" &&
			   v.get("v")->n == 1 && *v.str("client") == "astra-reshade",
		"the first hello carries the file's token, the integration, v 1 and the client");
	s.on_text("{\"t\":\"welcome\",\"granted\":{}}", 10);
	expect(!s.live(), "a welcome without resume is no welcome");
	s.on_text(welcome("r-1", kAll), 20);
	expect(s.live() && s.sessions() == 1, "a welcome makes the session live");
	expect(s.grants().has_event("player_died") && s.grants().context && s.grants().speaks, "the grants are read");

	s.on_close();
	expect(!s.live() && !s.needs_new_file(), "a drop: not live, and the resume is enough");
	h = s.on_open(1000, kNowUnix);
	expect(parse(h, v) && v.str("token") == nullptr && *v.str("resume") == "r-1", "the next hello resumes, never spends the file's token again");
	s.on_text(welcome("r-2", kAll), 1100);
	expect(s.live() && s.sessions() == 2, "a resume is a new session");

	// the daemon restarted: it knows no resume, closes without a welcome; three times, then back to the file
	for (int i = 0; i < 3; ++i)
	{
		s.on_close();
		h = s.on_open(2000 + i, kNowUnix);
		expect(h.find("\"resume\":\"r-2\"") != std::string::npos, "resumes are tried first");
	}
	s.on_close();
	expect(s.needs_new_file(), "after three refused resumes, with the token spent, the file is read again");
	h = s.on_open(3000, kNowUnix);
	expect(h.empty() && s.over(), "no new token in the file: the session is over until the next Play");

	Session t("astra.cyberpunk2077", "astra-reshade", nullptr);
	t.set_file(file_of("tok-1"));
	t.on_open(0, kNowUnix);
	t.on_text("{\"t\":\"error\",\"code\":\"not_granted\"}", 5);
	t.on_close();
	expect(t.needs_new_file(), "a hello refused not_granted spends the token");
	t.set_file(file_of("tok-2"));
	expect(t.on_open(100, kNowUnix).find("\"token\":\"tok-2\"") != std::string::npos, "a new Play's token is used");

	Session e("astra.cyberpunk2077", "astra-reshade", nullptr);
	e.set_file(file_of("tok-1"));
	expect(e.on_open(0, kNowUnix + 700000).empty() && e.over(), "a file that expired before the hello ends the session");

	Session w("astra.cyberpunk2077", "astra-reshade", nullptr);
	w.set_file(file_of("tok-1"));
	w.on_open(0, kNowUnix);
	expect(!w.should_drop(4000) && w.should_drop(5001), "no welcome within 5 s: the connection is dropped");
	w.on_text(welcome("r", kAll), 5002);
	expect(!w.should_drop(60000), "a live session is never dropped for that");
	w.on_text("{\"t\":\"end\",\"reason\":\"game_exited\"}", 6000);
	expect(w.over() && !w.live() && w.state().find("game_exited") != std::string::npos, "end stops for good, with its reason");
	expect(w.on_open(7000, kNowUnix).empty(), "and nothing says hello again");
}

static void test_context()
{
	Session s("astra.cyberpunk2077", "c", nullptr);
	s.set_file(file_of("tok"));
	expect(s.context("{\"district\":\"watson\",\"hour\":21}"), "a flat context is taken before any session");
	expect(!s.context("{\"a\":{\"b\":1}}"), "a nested context is refused");
	expect(!s.context("{\"a\":\"" + std::string(2100, 'x') + "\"}"), "a context past 2 KiB is refused");
	s.on_open(0, kNowUnix);
	expect(s.take_outgoing(10).empty(), "nothing goes before the welcome");
	s.on_text(welcome("r", kAll), 100);
	auto out = s.take_outgoing(100);
	expect(count(out, "\"t\":\"context\"") == 1 && has(out, "\"district\":\"watson\""), "the context goes once the session is live");
	expect(s.take_outgoing(200).empty(), "and once");
	s.context("{\"district\":\"watson\",\"hour\":21}");
	expect(s.take_outgoing(300).empty(), "the same value again is nothing new");
	s.context("{\"district\":\"watson\",\"hour\":22}");
	s.context("{\"district\":\"kabuki\",\"hour\":22}");
	out = s.take_outgoing(500);
	expect(out.empty(), "a new value waits for the rate (1.25 s)");
	out = s.take_outgoing(1500);
	expect(count(out, "\"t\":\"context\"") == 1 && has(out, "kabuki"), "then the newest waiting value goes, the older never");
	s.on_close();
	s.on_open(2000, kNowUnix);
	s.on_text(welcome("r2", kAll), 2100);
	out = s.take_outgoing(4000);
	expect(has(out, "kabuki"), "a new session hears the context again");

	Session n("astra.cyberpunk2077", "c", nullptr);
	n.set_file(file_of("tok"));
	n.context("{\"hour\":1}");
	n.on_open(0, kNowUnix);
	n.on_text(welcome("r", "{\"events\":[],\"context\":false}"), 10);
	expect(n.take_outgoing(5000).empty(), "a context the person did not switch on never goes");
	n.on_text("{\"t\":\"grants\",\"granted\":{\"context\":true}}", 6000);
	expect(has(n.take_outgoing(6000), "\"hour\":1"), "switched on, it goes at once");
}

static void test_events()
{
	std::vector<std::string> log;
	Session s("astra.cyberpunk2077", "c", [&](const std::string &l) { log.push_back(l); });
	s.set_file(file_of("tok"));
	expect(!s.event("player_died", "", 0), "no session: no event");
	s.on_open(0, kNowUnix);
	s.on_text(welcome("r", kAll), 10);
	s.take_outgoing(10);
	expect(!s.event("boss_spawned", "", 20) && has(log, "not an Astra Link v1 event word"), "a word outside v1's list is refused, and logged");
	expect(!s.event("goal_reached", "", 20), "an event the person did not grant is not sent");
	expect(!s.event("player_hurt", "{\"a\":[1]}", 20), "nested data is refused");
	expect(s.event("player_died", "{\"cause\":\"ncpd\"}", 20), "a granted event is taken");
	auto out = s.take_outgoing(30);
	expect(out.size() == 1 && out[0] == "{\"t\":\"event\",\"name\":\"player_died\",\"data\":{\"cause\":\"ncpd\"}}", "it goes as event{name,data}");
	expect(s.event("player_hurt", "", 40) && has(s.take_outgoing(40), "\"data\":{}"), "no data is {}");
	int taken = 0;
	for (int i = 0; i < 10; ++i)
		taken += s.event("player_hurt", "", 100);
	expect(taken == 3, "a burst is cut at the bucket (5, two spent just before)");
	expect(s.event("player_hurt", "", 700), "the rate refills (under 2 a second)");
	s.take_outgoing(700);
	expect(!s.event("player_hurt", "{\"x\":\"" + std::string(5000, 'y') + "\"}", 5000), "an event past 4 KiB is refused");
}

static void test_quiet_and_calls()
{
	Session s("astra.cyberpunk2077", "c", nullptr);
	s.set_file(file_of("tok"));
	s.quiet(true);
	s.on_open(0, kNowUnix);
	s.on_text(welcome("r", "{\"speaks\":false}"), 10);
	expect(s.take_outgoing(10).empty(), "quiet goes only while speaks is granted");
	s.on_text("{\"t\":\"grants\",\"granted\":{\"speaks\":true}}", 20);
	auto out = s.take_outgoing(20);
	expect(out.size() == 1 && out[0] == "{\"t\":\"quiet\",\"on\":true}", "a standing quiet is said");
	s.quiet(true);
	expect(s.take_outgoing(3000).empty(), "the same quiet again is nothing new");
	s.quiet(false);
	expect(has(s.take_outgoing(3100), "\"on\":false"), "play resumed is said");
	s.on_text("{\"t\":\"error\",\"code\":\"rate_limited\"}", 3200);
	expect(has(s.take_outgoing(5000), "\"on\":false"), "refused for its rate, a quiet already said is said again");
	s.quiet(true);
	s.on_close();
	s.on_open(6000, kNowUnix);
	s.on_text(welcome("r2", "{\"speaks\":true}"), 6100);
	expect(has(s.take_outgoing(6100), "\"on\":true"), "a new session hears a standing quiet");

	s.on_text("{\"t\":\"call\",\"id\":\"c-7\",\"tool\":\"game_0123abcd_where\",\"args\":{}}", 7000);
	out = s.take_outgoing(7000);
	expect(out.size() == 1 && out[0] == "{\"t\":\"result\",\"id\":\"c-7\",\"ok\":false,\"error\":\"unknown_tool\"}",
		"a call is answered unknown_tool at once (the provider runs no tools)");
	s.on_text("{\"t\":\"call\",\"tool\":\"x\"}", 7100);
	s.on_text("{\"t\":\"frobnicate\",\"x\":1}", 7100);
	s.on_text("not json", 7100);
	expect(s.take_outgoing(7100).empty() && s.live(), "a call without id, an unknown kind and garbage are ignored");
}

// What the other end says reaches the log only as a word of the spec's lists (the stage B security review): a stranger
// on the port cannot write a line break into the log, nor a new say_once key per message.
static void test_words_from_outside()
{
	std::vector<std::string> log;
	Session s("astra.cyberpunk2077", "c", [&](const std::string &l) { log.push_back(l); });
	s.set_file(file_of("tok"));
	s.on_open(0, kNowUnix);
	s.on_text(welcome("r", kAll), 10);
	for (int i = 0; i < 50; ++i)
		s.on_text("{\"t\":\"error\",\"code\":\"made_up_" + std::to_string(i) + "\\r\\nforged line\"}", 20 + i);
	expect(count(log, "Astra refused a message (unknown)") == 1, "fifty made-up codes: one line, as 'unknown'");
	s.on_text("{\"t\":\"error\",\"code\":\"too_large\"}", 80);
	expect(has(log, "Astra refused a message (too_large)"), "a code of the list is named");
	s.on_text("{\"t\":\"end\",\"reason\":\"x\\r\\nforged line\"}", 90);
	expect(has(log, "Astra ended the session (unknown)"), "a made-up end reason is logged as 'unknown'");
	bool clean = true;
	for (const std::string &l : log)
		clean = clean && l.find('\r') == std::string::npos && l.find('\n') == std::string::npos && l.find("forged") == std::string::npos;
	expect(clean, "no line break and none of their text in the log");
}

static std::string call_msg(const std::string &id, const std::string &tool, const std::string &args)
{
	return "{\"t\":\"call\",\"id\":\"" + id + "\",\"tool\":\"" + tool + "\",\"args\":" + args + "}";
}

// The tools (link-v1.md §4-5): a call waits for the provider to take it on the game's thread, its answer goes once,
// as data or a code of the closed list; a call not answered in time is answered for the provider.
static void test_calls()
{
	expect(local_tool_name("game_0123abcd_call_car") == "call_car" && local_tool_name("money") == "money",
		"the declared name from Astra's game_<hash8>_<name>, a plain name as it is");
	expect(local_tool_name("game_0123ABCD_x") == "game_0123ABCD_x" && local_tool_name("game_0123abcd_") == "game_0123abcd_",
		"not that shape: as it is");
	Json j;
	expect(parse("{\"a\":[1,2.5,-0.125,1e21,true,null,\"x\\\"y\"],\"b\":{}}", j) &&
			dump(j) == "{\"a\":[1,2.5,-0.125,1e+21,true,null,\"x\\\"y\"],\"b\":{}}",
		"dump writes back what was read, numbers in their shortest form");

	std::vector<std::string> log;
	Session s("astra.cyberpunk2077", "c", [&](const std::string &l) { log.push_back(l); });
	s.set_file(file_of("tok"));
	s.on_open(0, kNowUnix);
	s.on_text(welcome("r", "{\"tools\":[\"game_0123abcd_money\",\"game_0123abcd_radio\"]}"), 10);
	s.take_outgoing(10);

	s.on_text(call_msg("c1", "game_0123abcd_money", "{}"), 100);
	auto out = s.take_outgoing(100);
	expect(out.size() == 1 && out[0] == "{\"t\":\"result\",\"id\":\"c1\",\"ok\":false,\"error\":\"unknown_tool\"}",
		"while the provider names no tool, a call is answered unknown_tool at once");
	s.tools({"money", "radio", "Bad-Name", "money"});
	expect(has(log, "the provider runs the tools [money, radio]") && has(log, "not 1-32 characters"), "its tools, a bad name skipped");

	s.on_text(call_msg("c2", "game_0123abcd_money", "{}"), 200);
	expect(s.take_outgoing(200).empty(), "a call for its tool waits for the provider");
	Call c;
	expect(s.take_call(c, 210) && c.id == "c2" && c.tool == "money" && c.args == "{}", "taken: its id, the declared name, its args");
	expect(!s.take_call(c, 220), "a call is taken once");
	expect(s.result("c2", true, "{\"eddies\":1234}", 230), "answered");
	out = s.take_outgoing(230);
	expect(out.size() == 1 && out[0] == "{\"t\":\"result\",\"id\":\"c2\",\"ok\":true,\"data\":{\"eddies\":1234}}", "its data goes");
	expect(!s.result("c2", true, "{}", 240), "a call is answered once");

	s.on_text(call_msg("c3", "game_0123abcd_radio", "{\"do\":\"next\",\"n\":2.5,\"k\":-3,\"on\":true}"), 300);
	expect(s.take_call(c, 300) && c.args == "{\"do\":\"next\",\"n\":2.5,\"k\":-3,\"on\":true}", "its args written back for the provider");
	s.result("c3", false, "not_in_world", 310);
	expect(has(s.take_outgoing(310), "\"id\":\"c3\",\"ok\":false,\"error\":\"not_in_world\""), "a code of the list goes as it is");
	s.on_text(call_msg("c4", "game_0123abcd_radio", "{}"), 400);
	s.take_call(c, 400);
	s.result("c4", false, "made_up\r\nforged", 410);
	expect(has(s.take_outgoing(410), "\"id\":\"c4\",\"ok\":false,\"error\":\"failed\""), "any other code goes as failed");
	s.on_text(call_msg("c5", "game_0123abcd_radio", "{}"), 500);
	s.take_call(c, 500);
	s.result("c5", true, "[1,2]", 510);
	expect(has(s.take_outgoing(510), "\"id\":\"c5\",\"ok\":false,\"error\":\"failed\""), "data that is not one object goes as failed");
	s.on_text(call_msg("c6", "game_0123abcd_radio", "{}"), 600);
	s.take_call(c, 600);
	s.result("c6", true, "{\"x\":\"" + std::string(17000, 'y') + "\"}", 610);
	expect(has(s.take_outgoing(610), "\"id\":\"c6\",\"ok\":false,\"error\":\"too_large\""), "a result over 16 KiB goes as too_large");
	bool clean = true;
	for (const std::string &l : log)
		clean = clean && l.find('\r') == std::string::npos && l.find("forged") == std::string::npos;
	expect(clean, "nothing of a provider's made-up code reaches the log");

	s.on_text(call_msg("c7", "game_0123abcd_money", "{}"), 1000);
	expect(s.take_outgoing(1000 + Session::kCallWithinMs).empty(), "a call waits its 9 s");
	expect(has(s.take_outgoing(1001 + Session::kCallWithinMs), "\"id\":\"c7\",\"ok\":false,\"error\":\"busy\""), "untaken past them: busy");
	s.on_text(call_msg("c8", "game_0123abcd_money", "{}"), 20000);
	s.take_call(c, 20100);
	expect(has(s.take_outgoing(20001 + Session::kCallWithinMs), "\"id\":\"c8\",\"ok\":false,\"error\":\"failed\""),
		"taken and not answered past them: failed");
	expect(!s.result("c8", true, "{}", 30000) && s.take_outgoing(30000).empty(), "a late answer is dropped");

	s.on_text(call_msg("c9", "game_0123abcd_money", "[1]"), 31000);
	expect(has(s.take_outgoing(31000), "\"id\":\"c9\",\"ok\":false,\"error\":\"bad_args\""), "args that are not an object: bad_args");
	s.on_text(call_msg("c10", "money", "{}"), 31100);
	s.on_text(call_msg("c10", "money", "{}"), 31100);
	expect(s.take_call(c, 31100) && c.id == "c10" && !s.take_call(c, 31100), "a plain name is taken too; the same id twice is one call");
	s.result("c10", true, "", 31200);
	expect(has(s.take_outgoing(31200), "\"id\":\"c10\",\"ok\":true,\"data\":{}"), "\"\" is {}");

	for (int i = 0; i <= int(Session::kMaxWaitingCalls); ++i)
		s.on_text(call_msg("q" + std::to_string(i), "game_0123abcd_money", "{}"), 32000);
	out = s.take_outgoing(32000);
	expect(out.size() == 1 && has(out, "\"id\":\"q16\",\"ok\":false,\"error\":\"busy\""), "past 16 waiting, a call is answered busy");
	s.on_close();
	s.on_open(33000, kNowUnix);
	s.on_text(welcome("r2", "{\"tools\":[\"game_0123abcd_money\"]}"), 33100);
	expect(!s.take_call(c, 33100) && !s.result("q0", true, "{}", 33100), "a dropped connection forgets its calls");

	// only what the person granted (#8's review): the daemon leaves a `game` tool out of the list while "She may act in
	// the game" is off, so a call for one all the same never reaches the provider; a `grants` that takes a tool away
	// answers its calls not taken yet
	s.on_text(call_msg("g1", "game_0123abcd_radio", "{\"do\":\"next\"}"), 33200);
	expect(has(s.take_outgoing(33200), "\"id\":\"g1\",\"ok\":false,\"error\":\"unknown_tool\"") && !s.take_call(c, 33200),
		"a tool the provider runs but the person did not grant: unknown_tool at once, never the provider's");
	s.on_text(call_msg("g2", "game_0123abcd_money", "{}"), 33300);
	s.on_text(call_msg("g3", "game_0123abcd_money", "{}"), 33300);
	expect(s.take_call(c, 33300) && c.id == "g2", "a granted one is taken");
	s.on_text("{\"t\":\"grants\",\"granted\":{\"tools\":[\"game_0123abcd_radio\"]}}", 33400);
	out = s.take_outgoing(33400);
	expect(has(out, "\"id\":\"g3\",\"ok\":false,\"error\":\"unknown_tool\"") && !has(out, "\"id\":\"g2\"") && !s.take_call(c, 33400),
		"switched off: its call not taken is answered unknown_tool; the taken one stays the provider's");
	expect(s.result("g2", true, "{\"eddies\":1}", 33500), "and the provider still answers it");
	s.on_text(call_msg("g4", "game_0123abcd_radio", "{\"do\":\"off\"}"), 33600);
	expect(s.take_call(c, 33600) && c.id == "g4" && c.tool == "radio", "a tool granted by a later grants is taken");
}

// `world` (link-v1.md §4): whether the player is alone, while "She may act in the game" is granted; "not alone" never
// waits and goes first, "alone" once a second; a new session hears a standing "alone"; said again after a refusal.
static void test_world()
{
	Session s("astra.cyberpunk2077", "c", nullptr);
	s.set_file(file_of("tok"));
	s.world(true);
	s.on_open(0, kNowUnix);
	s.on_text(welcome("r", "{\"acts\":false}"), 10);
	expect(!has(s.take_outgoing(10), "world"), "world goes only while acts is granted");
	s.on_text("{\"t\":\"grants\",\"granted\":{\"acts\":true}}", 20);
	auto out = s.take_outgoing(20);
	expect(out.size() == 1 && out[0] == "{\"t\":\"world\",\"alone\":true}", "granted: alone goes");
	s.world(true);
	expect(s.take_outgoing(3000).empty(), "the same again is nothing new");
	s.world(false);
	s.on_text(call_msg("c1", "game_0123abcd_x", "{}"), 3100);
	out = s.take_outgoing(3100);
	expect(out.size() == 2 && out[0] == "{\"t\":\"world\",\"alone\":false}", "not alone goes first, at once");
	s.world(true);
	expect(has(s.take_outgoing(3200), "\"alone\":true"), "alone again, its rate refilled");
	s.world(false);
	expect(has(s.take_outgoing(3300), "\"alone\":false"), "not alone never waits for a rate");
	s.world(true);
	expect(s.take_outgoing(3400).empty() && has(s.take_outgoing(4500), "\"alone\":true"), "alone waits for its rate (once a second)");
	s.on_text("{\"t\":\"error\",\"code\":\"rate_limited\"}", 4600);
	expect(has(s.take_outgoing(6000), "\"alone\":true"), "refused for the rate: a standing alone is said again");
	s.on_close();
	s.on_open(7000, kNowUnix);
	s.on_text(welcome("r2", "{\"acts\":true}"), 7100);
	expect(has(s.take_outgoing(7300), "\"alone\":true"), "a new session hears a standing alone");
	s.on_close();
	s.world(false);
	s.on_open(8000, kNowUnix);
	s.on_text(welcome("r3", "{\"acts\":true}"), 8100);
	expect(!has(s.take_outgoing(8100), "world"), "not alone is not said to a session that never heard alone");
}

int main()
{
	test_json();
	test_flat_object();
	test_link_file();
	test_tokens_and_resume();
	test_context();
	test_events();
	test_quiet_and_calls();
	test_words_from_outside();
	test_calls();
	test_world();
	std::printf("gamelink: %d checks, %s\n", checks, fails ? "FAILED" : "ok");
	return fails ? 1 : 0;
}
