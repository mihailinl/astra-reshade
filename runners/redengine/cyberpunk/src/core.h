// core.h - the entry points of AstraRED4's core (core.cpp): the plugin (plugin.cpp) calls them every frame.
// A release build links the core into the plugin; a dev build (ASTRA_HOT) loads AstraRED4Core.dll and swaps it when
// the file changes, so a running game takes a new core without a restart.
#pragma once

#ifdef ASTRA_CORE_DLL
#define ASTRA_CORE_API extern "C" __declspec(dllexport)
#else
#define ASTRA_CORE_API extern "C"
#endif

ASTRA_CORE_API void astra_core_init(const wchar_t *dir, int runtime_major, int runtime_minor, int runtime_patch);
ASTRA_CORE_API void astra_core_tick();
ASTRA_CORE_API void astra_core_exit();
// A key Codeware told the plugin's listener of (a Handle of its KeyInputEvent, valid for this call only).
ASTRA_CORE_API void astra_core_key(void *event);
