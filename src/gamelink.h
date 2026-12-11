#pragma once
// Astra Link (AstraPlugins spec/games/link-v1.md): the game's socket to Astra's DAEMON, through which a native provider
// tells her AI what happens in the game - the context (a few facts, the newest wins), events at the moment they happen,
// and "quiet" while a menu or a cutscene is up. Not the link to her engine (link.h), which only draws her.
//
// Off unless Astra says otherwise: it runs only from a link file (astra-link.json) that Astra's launcher writes at
// every Play of a game integration from the signed catalogue, for the integration the provider names
// (astra_provider_identity). Without one, nothing here does anything. Its rules are gamelink_rules.h (portable, tested);
// this file is the thread, the file and the socket.
#include <string>

namespace gamelink
{
	/// With the device (main.cpp, like the engine's link): looks for the link file once the provider has named its
	/// integration, and keeps a session with the daemon. `profile_dirs`: where the launcher may have written the file
	/// (Astra's profile for this game, each with its trailing separator; "" skipped). ASTRA_LINK_FILE comes first.
	void start(const std::wstring &profile_dir, const std::wstring &settings_dir);
	/// The thread stops; the session (its resume) is kept for a later device.
	void stop();

	// The provider API (include/astra_provider.h, version 7), from any thread.
	void context(const char *json);
	void event(const char *word, const char *json);
	void quiet(int on);
	/// 0: no Link (no file yet, none at all, or ended), 1: connecting, 2: live.
	int state();

	// Version 8: the tools (link-v1.md §4-5), and whether the player is alone in the world.
	/// The tools the provider runs, by their declared names, parted by commas or blanks.
	void tools(const char *names);
	/// The oldest call waiting for the provider into its buffers (`*_size` bytes each, the NUL included): 1, or 0
	/// when none waits. A call that does not fit is answered `failed` for it.
	int take_call(char *id, int id_size, char *tool, int tool_size, char *args, int args_size);
	/// The answer to a call taken: `ok` with `json` its data, or a refusal with `json` its code.
	void result(const char *id, int ok, const char *json);
	void world(int alone);

	/// One line for the overlay.
	std::string status();
}
