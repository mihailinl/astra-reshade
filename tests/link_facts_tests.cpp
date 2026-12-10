// common/link_facts.hpp (what a REDengine provider tells Astra's AI): the context is one flat object of ids, numbers and
// booleans; session_started waits for a session to hear it; a hurt is one event, a death one, a revival only without a
// load between; nothing is said while no session is live (but the start).
#include "../runners/redengine/common/link_facts.hpp"

#include <cstdio>
#include <string>

using namespace astra::link_facts;

static int fails = 0;
static void expect(bool ok, const char *what)
{
	if (!ok)
		++fails, std::printf("FAIL: %s\n", what);
}

static std::string words(const std::vector<Lifecycle::Said> &v)
{
	std::string s;
	for (const auto &x : v)
		s += (s.empty() ? "" : " ") + std::string(x.word) + x.data;
	return s;
}

int main()
{
	// the context's object
	Object o;
	o.set("hour", 21).set("in_vehicle", true).set_id("combat", "sneaking").set("hour", 22);
	expect(o.json() == "{\"hour\":22,\"in_vehicle\":true,\"combat\":\"sneaking\"}", "keys in the order set, a key set again keeps its place");
	Object bad;
	bad.set_id("zone", "Public Safe").set("Health %", 3).set_id("zone2", "").set("ok", false);
	expect(bad.json() == "{\"ok\":false}", "a non-id key or enum value is left out (the schema would refuse it)");
	expect(is_id("a_1") && !is_id("1a") && !is_id("A") && !is_id("abcdefghijklmnopqrstuvwxyz0123456"), "ids: ^[a-z][a-z0-9_]{0,31}$");

	expect(pct(0.0f) == 0 && pct(1.0f) == 100 && pct(0.5f) == 50 && pct(0.33f) == 35, "whole percent in steps of 5");
	expect(pct(0.004f) == 1 && pct(0.998f) == 99, "almost dead is not dead, scratched is not unhurt");
	expect(pct(-2.0f) == 0 && pct(7.0f) == 100 && pct(std::nanf("")) == 0, "clamped, a non-number is 0");

	// the lifecycle
	Lifecycle l;
	expect(l.step(0, false, -1, false, true).empty(), "nothing while V is not in the world");
	expect(words(l.step(100, true, 1.0f, false, false)).empty(), "nothing while no session can hear it");
	expect(words(l.step(350, true, 1.0f, false, true)) == "session_started{}", "session_started once a session is live");
	expect(l.step(600, true, 1.0f, false, true).empty(), "...once");
	expect(words(l.step(850, true, 0.7f, true, true)) == "player_hurt{\"health_pct\":70}", "a hurt with the health left");
	expect(l.step(1100, true, 0.6f, false, true).empty(), "a fall health_rules did not call a hurt is nothing");
	expect(words(l.step(1350, true, 0.0f, true, true)) == "player_died{}", "health at 0 is a death, not a hurt");
	expect(l.step(1600, true, 0.0f, false, true).empty(), "...once");
	expect(words(l.step(1850, true, 0.5f, false, true)) == "player_revived{\"health_pct\":50}", "up again without a load: revived");
	expect(words(l.step(2100, true, 0.0f, true, true)) == "player_died{}", "and down again");
	// a load: a gap in the reads, then a full health from the save
	expect(l.step(2350, false, -1, false, true).empty(), "the load screen");
	expect(l.step(9000, true, 1.0f, false, true).empty(), "a loaded save after a death is no revival");
	expect(words(l.step(9250, true, 0.0f, false, false)).empty(), "a death no session hears is not said");
	expect(l.step(9500, true, 0.6f, false, true).empty(), "nor is its revival");
	expect(l.step(9750, true, -1.0f, true, true).empty(), "no read: nothing");

	// the district: every value of CP 2.x's gamedataDistrict (recon2-s2) has a part of the city but the two that are not
	// in it, and every id is one of context.json's enum
	static const char *const kAll[] = { "ArasakaWaterfront", "ArasakaWaterfront_AbandonedWarehouse", "ArasakaWaterfront_KonpekiPlaza",
		"Arroyo", "Arroyo_Arasaka_Warehouse", "Arroyo_ClairesGarage", "Arroyo_CytechFactory", "Arroyo_Kendachi", "Arroyo_KenmoreCafe",
		"Arroyo_LasPalapas", "Arroyo_Red_Dirt", "Arroyo_TireEmpire", "Badlands", "Badlands_BiotechnicaFlats", "Badlands_DryCreek",
		"Badlands_JacksonPlains", "Badlands_LagunaBend", "Badlands_LasPalapas", "Badlands_NorthSunriseOilField", "Badlands_RattlesnakeCreek",
		"Badlands_RedPeaks", "Badlands_RockyRidge", "Badlands_SantaClara", "Badlands_SierraSonora", "Badlands_SoCalBorderCrossing",
		"Badlands_Spaceport", "Badlands_VasquezPass", "Badlands_Yucca", "Badlands_YuccaGarage", "Badlands_YuccaRadioTower", "CharterHill",
		"CharterHill_AuCabanon", "CharterHill_PowerPlant", "CityCenter", "Coastview", "Coastview_BattysHotel", "Coastview_ButcherShop",
		"Coastview_GrandImperialMall", "Coastview_RundownApartment", "Coastview_VDBChapel", "Coastview_VDBMaglev", "Coastview_q110Cyberspace",
		"CorpoPlaza", "CorpoPlaza_Apartment", "CorpoPlaza_ArasakaTowerAtrium", "CorpoPlaza_ArasakaTowerCEOFloor",
		"CorpoPlaza_ArasakaTowerJenkins", "CorpoPlaza_ArasakaTowerJungle", "CorpoPlaza_ArasakaTowerLobby", "CorpoPlaza_ArasakaTowerNest",
		"CorpoPlaza_ArasakaTowerSaburoOffice", "CorpoPlaza_ArasakaTowerUnlistedFloors", "CorpoPlaza_ArasakaTowerUpperAtrium",
		"CorpoPlaza_q201Cyberspace", "Dogtown", "Dogtown_Akebono", "Dogtown_Brooklyn", "Dogtown_CapitanCaliente", "Dogtown_Cynosure",
		"Dogtown_Expo", "Dogtown_Hideout", "Dogtown_Worldmap_Sub", "Downtown", "Downtown_Jinguji", "Downtown_TheHammer", "Glen",
		"Glen_Apartment", "Glen_Embers", "Glen_MusicStore", "Glen_NCPDLab", "Glen_WichedTires", "Heywood", "JapanTown",
		"JapanTown_Apartment", "JapanTown_Clouds", "JapanTown_DarkMatter", "JapanTown_Fingers", "JapanTown_FourthWallBdStudio",
		"JapanTown_HiromisApartment", "JapanTown_MegabuildingH8", "JapanTown_VR_Tutorial", "JapanTown_Wakakos_Pachinko_Parlor", "Kabuki",
		"Kabuki_JudysApartment", "Kabuki_LizziesBar", "Kabuki_NoTellMotel", "LagunaBend_LakeHut", "Langley_Clinic", "LittleChina",
		"LittleChina_Afterlife", "LittleChina_MistysShop", "LittleChina_Q101Cyberspace", "LittleChina_RiotClub", "LittleChina_TomsDiner",
		"LittleChina_VApartment", "LittleChina_VictorsClinic", "MorroRock", "MorroRock_NCX", "NorthBadlands", "NorthOaks",
		"NorthOaks_Arasaka_Estate", "NorthOaks_Columbarium", "NorthOaks_Denny_Estate", "NorthOaks_Kerry_Estate", "Northside",
		"Northside_All_Foods", "Northside_Apartment", "Northside_CleanCut", "Northside_Totentaz", "Northside_WNS", "Pacifica",
		"RanchoCoronado", "RanchoCoronado_Caliente", "RanchoCoronado_GunORama", "RanchoCoronado_Piez", "RanchoCoronado_Softsys",
		"RanchoCoronado_Stylishly", "SantoDomingo", "SouthBadlands", "SouthBadlands_EdgewoodFarm", "SouthBadlands_PoppyFarm",
		"SouthBadlands_TrailerPark", "SouthBadlands_q201SpaceStation", "VistaDelRey", "Vista_del_Rey_Delamain", "Vista_del_Rey_LaCatrina",
		"Vista_del_rey_Abandoned_Apartment_Building", "Vista_del_rey_ElCoyoteCojo", "Watson", "Wellsprings", "WestWindEstate", "Westbrook" };
	static const char *const kEnum[] = { "watson", "little_china", "kabuki", "northside", "arasaka_waterfront", "westbrook", "japantown",
		"charter_hill", "north_oak", "city_center", "corpo_plaza", "downtown", "heywood", "the_glen", "wellsprings", "vista_del_rey",
		"santo_domingo", "arroyo", "rancho_coronado", "pacifica", "coastview", "west_wind_estate", "dogtown", "badlands", "morro_rock",
		"cyberspace" };
	int named = 0, unnamed = 0;
	bool in_enum = true;
	for (const char *n : kAll)
	{
		const char *id = district_id(n);
		if (!id)
		{
			++unnamed;
			continue;
		}
		++named;
		bool found = false;
		for (const char *e : kEnum)
			found = found || std::string(e) == id;
		in_enum = in_enum && found && is_id(id);
		if (!found)
			std::printf("  %s -> %s is not in context.json's enum\n", n, id);
	}
	expect(named + unnamed == 132 && unnamed == 2, "all of gamedataDistrict but Langley_Clinic and the space station has a part of the city");
	expect(in_enum, "every district id is an id of context.json's enum");
	expect(std::string(district_id("LittleChina_Afterlife")) == "little_china" && std::string(district_id("Vista_del_rey_ElCoyoteCojo")) == "vista_del_rey" &&
			std::string(district_id("NorthBadlands")) == "badlands" && std::string(district_id("CorpoPlaza_q201Cyberspace")) == "cyberspace",
		"a place is its district; cyberspace is cyberspace");
	expect(!district_id("Langley_Clinic") && !district_id("SouthBadlands_q201SpaceStation") && !district_id("") && !district_id(nullptr),
		"no guess");
	expect(wanted(0) == 0 && wanted(5) == 5 && wanted(6) == -1 && wanted(7) == -1 && wanted(-1) == -1, "wanted: 0..5, Size and Invalid are nothing");

	// goal_reached
	{
		std::vector<std::pair<uint32_t, int>> state;
		auto read = [&](uint32_t h) {
			for (auto &s : state)
				if (s.first == h)
					return s.second;
			return -1;
		};
		auto set = [&](uint32_t h, int s) {
			for (auto &x : state)
				if (x.first == h)
					return void(x.second = s);
			state.push_back({ h, s });
		};
		Goals g;
		set(11, Goals::kActive);
		expect(!g.step(0, true, 11, true, read), "an objective tracked and active: nothing");
		set(11, Goals::kSucceeded);
		set(12, Goals::kActive);
		expect(g.step(500, true, 12, true, read), "done, and the next one tracked in the same look: goal_reached");
		expect(!g.step(1000, true, 12, true, read), "...once");
		set(12, Goals::kSucceeded);
		expect(g.step(1500, true, 12, true, read), "done while still tracked: goal_reached");
		set(13, Goals::kSucceeded);
		expect(!g.step(2000, true, 13, true, read), "an entry first seen done was done before: nothing");
		set(14, Goals::kActive);
		g.step(2500, true, 14, true, read);
		set(14, 4); // Failed
		expect(!g.step(3000, true, 14, true, read), "failed is no goal");
		set(15, Goals::kActive);
		g.step(3500, true, 15, true, read);
		expect(!g.step(4000, false, 0, true, read), "the load screen");
		set(15, Goals::kSucceeded);
		expect(!g.step(9000, true, 15, true, read), "a loaded save where it is done is no progress");
		set(16, Goals::kActive);
		g.step(9500, true, 16, false, read);
		set(16, Goals::kSucceeded);
		expect(!g.step(10000, true, 16, false, read), "no session hears it: not said");
		set(17, Goals::kActive);
		g.step(10500, true, 17, true, read);
		for (uint64_t t = 11000; t < 20000; t += 500)
			g.step(t, true, 0, true, read); // V untracks it
		set(17, Goals::kSucceeded);
		expect(g.step(20000, true, 0, true, read), "untracked a moment ago and then done: still his goal");
		set(18, Goals::kActive);
		g.step(20500, true, 18, true, read);
		g.step(21000, true, 0, true, read);
		for (uint64_t t = 21500; t < 40000; t += 500)
			g.step(t, true, 0, true, read);
		set(18, Goals::kSucceeded);
		expect(!g.step(40000, true, 0, true, read), "untracked long before: not his goal any more");
	}

	// "in the world" for the AI only once it has held (the Link run k2: the main menu's world for 478 ms, a load's
	// start for 0.6 s)
	{
		Steady s;
		expect(!s.step(0, true) && !s.step(478, true), "a world just come is not said yet");
		expect(!s.step(600, false) && !s.step(700, true) && !s.step(2699, true), "a flicker starts the wait again");
		expect(s.step(2700, true) && s.step(9000, true), "held kHoldMs: said, and it stays");
		expect(!s.step(9001, false), "its end is said at once");
		expect(!s.step(9500, true) && s.step(11500, true), "a world come again waits again");
	}

	// goal_reached from The Witcher 3 script's count
	{
		Tally t;
		expect(t.step(0, true, 3, true) == 0, "the first look takes the count as it is");
		expect(t.step(500, true, 4, true) == 1, "a rise is one goal");
		expect(t.step(1000, true, 6, true) == 2, "two at once: two");
		expect(t.step(1500, true, 6, true) == 0, "no rise: nothing");
		expect(t.step(2000, true, 0, true) == 0 && t.step(2500, true, 1, true) == 1, "a fall starts it again (a load's new count), then counts");
		expect(t.step(3000, false, 9, true) == 0 && t.step(9000, true, 9, true) == 0, "a gap (the load screen) is no progress");
		expect(t.step(9500, true, 10, false) == 0 && t.step(10000, true, 10, true) == 0, "a goal no session hears is not said later");
		expect(t.step(10500, true, -1, true) == 0 && t.step(11000, true, 11, true) == 1, "no read: nothing, and the count stays");
		expect(t.step(11500, true, 500, true) == 8, "a jump is capped");
	}
	expect(!witcher3_region(0) && std::string(witcher3_region(2)) == "velen" && std::string(witcher3_region(9)) == "toussaint" &&
			!witcher3_region(10) && !witcher3_region(-1),
		"The Witcher 3's regions by the script's code");

	std::printf("link_facts: %s\n", fails ? "FAILED" : "ok");
	return fails ? 1 : 0;
}
