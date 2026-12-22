// plugin.cpp - AstraRED4's RED4ext entry: it registers a callback on the game's Running state and calls the core
// (core.cpp) once per frame on the game's main thread, inside a fault guard (a fault in the core is logged and that
// frame dropped; the game goes on).
//
// Whether the core runs at all is decided once, at load (loader/start_rules.h, loader/start_win.h): the game folder
// holds RED4ext and this plugin, ReShade and the add-on stay in Astra's profile (the owner's choice, 2026-12-09).
// Astra's own start (-AstraConfig, or the launcher's play-arm.json) loads her ReShade from the profile here, early
// in the game's start, before its renderer; a plain Steam Play registers nothing and the game runs as without her.
// A ReShade with our add-on beside the exe (installed by hand) carries her in any start; the player's own ReShade
// alone keeps her out (two ReShades cannot share a process). What it decided: ${profile}/astra-loader.log, and for
// Astra's start ${profile}/astra-loader-status.json, as the Unreal loader writes them.
//
// ASTRA_HOT (the developer's build): the core is a separate AstraRED4Core.dll beside this plugin. It is loaded from a
// COPY (so the file itself stays writable), and when the file changes the old copy is let go and the new one loaded -
// a running game takes a new core without a restart. A release build links the core in and has none of this.

#define _CRT_SECURE_NO_WARNINGS
#include <RED4ext/RED4ext.hpp>

#include "core.h"
#include "../../../../loader/start_win.h"

#include <windows.h>

#include <string>

namespace
{
std::wstring g_dir;
int g_rt[3] = { 0, 0, 0 };

std::wstring module_dir()
{
	HMODULE self = nullptr;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		reinterpret_cast<LPCWSTR>(&module_dir), &self);
	wchar_t path[MAX_PATH];
	const DWORD n = GetModuleFileNameW(self, path, MAX_PATH);
	std::wstring s(path, n);
	const size_t slash = s.find_last_of(L"\\/");
	return slash == std::wstring::npos ? std::wstring() : s.substr(0, slash + 1);
}

#ifdef ASTRA_HOT
struct Hot
{
	HMODULE mod = nullptr;
	void (*init)(const wchar_t *, int, int, int) = nullptr;
	void (*tick)() = nullptr;
	void (*exit)() = nullptr;
	void (*key)(void *) = nullptr;
	FILETIME stamp{};
	ULONGLONG next_check = 0;
	int generation = 0;
	// the keys come on the game's input thread (core_key): never into a core being swapped out or not yet started
	SRWLOCK lock = SRWLOCK_INIT;

	void unload()
	{
		AcquireSRWLockExclusive(&lock);
		if (mod)
		{
			if (exit)
				exit();
			FreeLibrary(mod);
		}
		mod = nullptr, init = nullptr, tick = nullptr, exit = nullptr, key = nullptr;
		ReleaseSRWLockExclusive(&lock);
	}

	void poll()
	{
		const ULONGLONG now = GetTickCount64();
		if (now < next_check)
			return;
		next_check = now + 1000;
		const std::wstring src = g_dir + L"AstraRED4Core.dll";
		WIN32_FILE_ATTRIBUTE_DATA a{};
		if (!GetFileAttributesExW(src.c_str(), GetFileExInfoStandard, &a))
			return;
		if (mod && CompareFileTime(&a.ftLastWriteTime, &stamp) == 0)
			return;
		unload();
		generation++;
		const std::wstring copy = g_dir + L"AstraRED4Core.loaded-" + std::to_wstring(generation % 2) + L".dll";
		if (!CopyFileW(src.c_str(), copy.c_str(), FALSE))
			return; // still being written: next second
		mod = LoadLibraryW(copy.c_str());
		if (!mod)
			return;
		init = reinterpret_cast<decltype(init)>(GetProcAddress(mod, "astra_core_init"));
		tick = reinterpret_cast<decltype(tick)>(GetProcAddress(mod, "astra_core_tick"));
		exit = reinterpret_cast<decltype(exit)>(GetProcAddress(mod, "astra_core_exit"));
		const auto k = reinterpret_cast<decltype(key)>(GetProcAddress(mod, "astra_core_key"));
		if (!init || !tick || !exit)
		{
			FreeLibrary(mod);
			mod = nullptr;
			return;
		}
		stamp = a.ftLastWriteTime;
		AcquireSRWLockExclusive(&lock);
		init(g_dir.c_str(), g_rt[0], g_rt[1], g_rt[2]);
		key = k; // the keys go to it once it has started
		ReleaseSRWLockExclusive(&lock);
	}
} g_hot;

void core_tick()
{
	g_hot.poll();
	if (g_hot.tick)
		g_hot.tick();
}
void core_exit()
{
	g_hot.unload();
}
void core_key(void *event)
{
	AcquireSRWLockShared(&g_hot.lock);
	if (g_hot.key)
		g_hot.key(event);
	ReleaseSRWLockShared(&g_hot.lock);
}
#else
void core_tick()
{
	static bool started = false;
	if (!started)
	{
		started = true;
		astra_core_init(g_dir.c_str(), g_rt[0], g_rt[1], g_rt[2]);
	}
	astra_core_tick();
}
void core_exit()
{
	astra_core_exit();
}
void core_key(void *event)
{
	astra_core_key(event);
}
#endif

// ---- the player's key for the prompt over her («[F] Погладить») ----
// Codeware's callback system ("Input/Key") tells an object of every key by calling a function of its class, so the
// listener is an object of a class the game knows: this one, with nothing but that function. The game's own way -
// RegisterInputListener and OnAction - is closed to a native class: the game runs the function's script bytecode and
// never a native body (2.5: read in its code, and no call came in the game). The class is registered once,
// with the game's own types as it starts - a type cannot be taken back, so never by the core, which a dev build swaps
// while the game runs. The core makes the listener and registers it; what a key means is the core's.
struct AstraPetInput : RED4ext::IScriptable
{
	RED4ext::CClass *GetNativeType() override;
};
RED4ext::TTypedClass<AstraPetInput> g_input_cls("AstraPetInput");
RED4ext::CClass *AstraPetInput::GetNativeType()
{
	return &g_input_cls;
}

void guarded_key(void *event)
{
	__try
	{
		core_key(event);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		OutputDebugStringW(L"AstraRED4: a fault in the core's key\n");
	}
}

void on_key(RED4ext::IScriptable *, RED4ext::CStackFrame *frame, void *, const RED4ext::rtti::IType *)
{
	RED4ext::Handle<RED4ext::IScriptable> event;
	RED4ext::GetParameter(frame, &event);
	frame->code++; // the parameters' end
	if (event)
		guarded_key(&event);
}

void register_types()
{
	RED4ext::CNamePool::Add("AstraPetInput");
	g_input_cls.flags = { .isNative = true };
	RED4ext::CRTTISystem::Get()->RegisterType(&g_input_cls);
}

void register_function()
{
	g_input_cls.parent = RED4ext::CRTTISystem::Get()->GetClass("IScriptable");
	auto *fn = RED4ext::CClassFunction::Create(&g_input_cls, "OnKey", "OnKey", &on_key, { .isNative = true });
	if (fn && fn->AddParam("handle:IScriptable", "event")) // else the core finds none and offers no prompt
		g_input_cls.RegisterFunction(fn);
}

bool on_enter(RED4ext::CGameApplication *)
{
	return true;
}

bool on_update(RED4ext::CGameApplication *)
{
	static int faults = 0;
	__try
	{
		core_tick();
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		if (faults < 5)
		{
			faults++;
			OutputDebugStringW(L"AstraRED4: a fault in the core's frame\n");
		}
	}
	return false;
}

bool on_exit(RED4ext::CGameApplication *)
{
	__try
	{
		core_exit();
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		OutputDebugStringW(L"AstraRED4: a fault in the core's exit\n");
	}
	return true;
}
} // namespace

RED4EXT_C_EXPORT bool RED4EXT_CALL Main(RED4ext::v1::PluginHandle aHandle, RED4ext::v1::EMainReason aReason,
	const RED4ext::v1::Sdk *aSdk)
{
	switch (aReason)
	{
	case RED4ext::v1::EMainReason::Load:
	{
		g_dir = module_dir();
		g_rt[0] = aSdk->runtime->major, g_rt[1] = aSdk->runtime->minor, g_rt[2] = static_cast<int>(aSdk->runtime->patch);
		if (!start_win::astra_runs("AstraRED4"))
			break; // nothing registered: the core never runs in this start
		static RED4ext::v1::GameState state{ &on_enter, &on_update, &on_exit };
		aSdk->gameStates->Add(aHandle, RED4ext::EGameStateType::Running, &state);
		RED4ext::CRTTISystem::Get()->AddRegisterCallback(&register_types);
		RED4ext::CRTTISystem::Get()->AddPostRegisterCallback(&register_function);
		break;
	}
	case RED4ext::v1::EMainReason::Unload:
		break;
	}
	return true;
}

RED4EXT_C_EXPORT void RED4EXT_CALL Query(RED4ext::v1::PluginInfo *aInfo)
{
	aInfo->name = L"AstraRED4";
	aInfo->author = L"Astra";
	aInfo->version = RED4EXT_V1_SEMVER(0, 1, 0);
	aInfo->runtime = RED4EXT_V1_RUNTIME_VERSION_LATEST;
	aInfo->sdk = RED4EXT_V1_SDK_VERSION_CURRENT;
}

RED4EXT_C_EXPORT uint32_t RED4EXT_CALL Supports()
{
	return RED4EXT_API_VERSION_1;
}
