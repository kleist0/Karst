#include <Karst.h>

#include <Core/Log.h>
#include <Core/MemorySafety.h>
#include <Ext/IniHotReload/IniHotReload.h>
#include <Ext/ShowByCountry/ShowByCountry.h>
#include <Ext/BuildCost/BuildCost.h>
#include <Ext/VirtualSeat/VirtualSeat.h>
#include <Ext/DistributeSW/DistributeSW.h>
#include <Ext/Cinematic/Cinematic.h>
#include <Ext/CursorKill/CursorKill.h>
#include <Ext/UnitTakeover/UnitTakeover.h>
#include <Ext/UnitSell/UnitSell.h>
#include <Ext/EmptyReloadSound/EmptyReloadSound.h>
#include <Ext/ReloadOverride/ReloadOverride.h>
#include <Ext/BeamWeapon/BeamWeapon.h>
#include <Ext/SimultaneousSpawns/SimultaneousSpawns.h>
#include <Ext/MissileEvade/MissileEvade.h>
#include <Script/ClrHost.h>
#include <Version.h>

#include <string>
#include <vector>

#include <BuildingClass.h>
#include <BuildingTypeClass.h>
#include <ColorScheme.h>
#include <HouseClass.h>
#include <MessageListClass.h>

HMODULE KarstExtension::ModuleHandle = nullptr;
bool KarstExtension::Attached = false;
bool KarstExtension::GameStarted = false;

namespace
{
	// Starts the C# script host for the first time. Runs on the game thread from
	// OnGameStart, i.e. after the loader lock is gone, so file I/O here is safe.
	void InitScriptHost()
	{
		wchar_t path[MAX_PATH] = { 0 };
		if (::GetModuleFileNameW(nullptr, path, _countof(path)) == 0)
			return;

		std::wstring directory(path);
		const size_t slash = directory.find_last_of(L"\\/");
		if (slash == std::wstring::npos)
			return;

		directory = directory.substr(0, slash + 1);

		// The C# script system: start the .NET runtime and load the three
		// assemblies in <game>\dyrinpr\. Done here rather than in DllMain
		// because starting the CLR under the loader lock is how a process
		// deadlocks itself.
		//
		// Both steps only log and return false on failure - a machine without
		// the assemblies keeps every other Karst feature.
		if (Karst::Script::InitClr(directory.c_str()))
			Karst::Script::LoadScriptSystem();
	}
}

Karst::Config& KarstExtension::GetConfig()
{
	// Function-local static: constructed on first use, so there is no static
	// initialisation-order problem with other translation units.
	static Karst::Config instance;
	return instance;
}

void KarstExtension::OnProcessAttach(HMODULE module)
{
	KarstExtension::ModuleHandle = module;
	KarstExtension::Attached = true;

	// At this point the loader lock is held: only touch memory and primitives.
	// File I/O and the logger are set up in OnGameStart().
}

void KarstExtension::OnProcessDetach()
{
	if (!KarstExtension::Attached)
		return;

	// Drop per-building state before the engine goes away, so nothing points at
	// a BuildingClass that is about to be freed.
	Karst::Ext::ShowByCountry::ResetForNewMatch();

	// Same for the seat plan and every object created from it: the engine is
	// about to free all of them.
	Karst::Ext::VirtualSeat::ResetForNewMatch();


	// Stop the INI watcher thread before the process tears down.
	Karst::Ext::IniHotReload::Shutdown();

	Karst::Log::Shutdown();

	KarstExtension::Attached = false;
	KarstExtension::GameStarted = false;
	KarstExtension::ModuleHandle = nullptr;
}

void KarstExtension::OnGameStart()
{
	if (KarstExtension::GameStarted)
		return;

	KarstExtension::GameStarted = true;

	KarstExtension::ApplyConfig();

	Karst::LogInfo(L"%s started (build %s).", KARST_NAME_WSTR, KARST_VERSION_FULL_WSTR);

	// A SEPARATE feature (Ext\IniHotReload). Reads its own list file and starts a
	// watcher thread; it makes no engine call until a watched INI actually
	// changes, and adds no hook of its own - the reload rides on OnFrame below.
	Karst::Ext::IniHotReload::Init();

	// A SEPARATE feature (Ext\BuildCost). Nothing to prepare here: its value can
	// only be read from the rules INI while the engine reads that INI, which is
	// what its hook at 0x7146B3 does. This call only logs that it is installed.
	Karst::Ext::BuildCost::Init();

	// A SEPARATE feature (Ext\VirtualSeat). Same shape as BuildCost: the seat
	// lists can only be read while the engine reads a type's own rules section,
	// which is what its hook at 0x7143BD is for. DryRun defaults to ON, so this
	// reports what would be built and creates nothing.
	Karst::Ext::VirtualSeat::Init();

	// A SEPARATE feature (Ext\DistributeSW). Nothing to prepare: the key lives in
	// a superweapon type's own rules section and is read on first use, and the
	// per-building charges are rebuilt from the live building list every frame.
	Karst::Ext::DistributeSW::Init();


	// A SEPARATE feature (Ext\Cinematic). Two byte writes per frame while a
	// mission's LockInput is in effect, so the mouse keeps working during a
	// cinematic; see src\Ext\Cinematic\Cinematic.h.
	Karst::Ext::Cinematic::Init();

	// A SEPARATE feature (Ext\CursorKill). Hovering the mouse over an enemy unit
	// destroys it; the object is recorded by the DecideAction hook and damaged
	// from here on the next frame.
	Karst::Ext::CursorKill::Init();

	// A SEPARATE feature (Ext\UnitTakeover). Select any unit and press Alt+X to
	// transfer it to the local player; edge-triggered, no hook of its own.
	Karst::Ext::UnitTakeover::Init();

	// A SEPARATE feature (Ext\UnitSell). Hold Alt+L and box-select: everything
	// selected is sold and the money goes to the local player.
	Karst::Ext::UnitSell::Init();

	// A SEPARATE feature (Ext\EmptyReloadSound). Plays a configured sound when a
	// unit starts its empty-ammo reload timer.
	Karst::Ext::EmptyReloadSound::Init();

	// A SEPARATE feature (Ext\ReloadOverride). Redefines Reload=-1 / EmptyReload=-1
	// as 'never reload' instead of the stock fall-back.
	Karst::Ext::ReloadOverride::Init();

	// A SEPARATE feature (Ext\BeamWeapon). Weapons with Beam=yes fire a muzzle->target
	// beam that damages its target every frame while the beam is visible.
	Karst::Ext::BeamWeapon::Init();

	// A SEPARATE feature (Ext\SimultaneousSpawns). A carrier whose rules section
	// has Spawns= releases every ready sub-aircraft together instead of one at a
	// time; see src\Ext\SimultaneousSpawns\SimultaneousSpawns.h.
	Karst::Ext::SimultaneousSpawns::Init();

	// A SEPARATE feature (Ext\MissileEvade). Aircraft whose rules section sets
	// MissileEvade=yes roll left/right and sidestep when a homing missile is
	// incoming; see src\Ext\MissileEvade\MissileEvade.h.
	Karst::Ext::MissileEvade::Init();

	// C# scripts. The host is started here so any problem with the assemblies is
	// reported before the game gets far; the scripts themselves act later, at the
	// points where the engine already decides a unit's behaviour.
	InitScriptHost();

	// Register your own features here, e.g.
	//   Ext::MyFeature::Init();
	// Each feature should read its own keys from KarstExtension::GetConfig().
	//
	// See src\Ext\README.md for the intended layout.
	//
	// Note: features that need the engine's INI data cannot run yet. This hook
	// fires at the executable entry point, before the type lists and ART INI are
	// loaded. Such features retry from OnFrame instead - see ShowByCountry there.
}

void KarstExtension::ApplyConfig()
{
	Karst::Config& config = KarstExtension::GetConfig();
	const bool enabled = config.Load();

	Karst::Log::Init(config);

	if (!config.Loaded())
	{
		Karst::LogInfo(L"karst.ini not found, using defaults.");
	}
	else
	{
		Karst::LogInfo(L"Loaded %ls", config.Path().c_str());
	}

	if (!enabled)
	{
		// Enabled=no. Keep the DLL resident but do nothing: every feature is
		// gated behind this flag, and the log level has already been applied so
		// the reason stays visible in the debug output.
		Karst::LogInfo(L"Karst is disabled by karst.ini (Enabled=no).");
	}

	Karst::LogDebug(L"Config: Enabled=%d LogLevel=%hs DebugLog=%d ShowActiveMessage=%d IniValidationDialog=%d",
		config.Enabled() ? 1 : 0,
		Karst::Config::LogLevelName(config.GetLogLevel()),
		config.DebugLog() ? 1 : 0,
		config.ShowActiveMessage() ? 1 : 0,
		config.ShowIniValidationDialog() ? 1 : 0);
}

DWORD __cdecl KarstExtension::OnEntryPointHook(void* /*registers*/)
{
	// The hook fires on the game's main thread, so this is the safe moment to
	// touch the file system, the CRT heap and the logger.
	KarstExtension::OnGameStart();

	// 0 means "continue": Syringe restores the original instructions and the
	// game proceeds normally. Return a non-zero value only if you intend to
	// replace the hooked code entirely.
	return 0;
}

void KarstExtension::OnFrame()
{
	// Runs every frame from the main loop hook in dllmain.cpp.
	//
	// This skeleton deliberately does NOT touch any engine object here.
	//
	// The reason is worth knowing before you add one: YRpp globals such as
	// MessageListClass::Instance are bound to fixed addresses, and "the address
	// is readable" is NOT the same as "the pointer is a live engine object".
	// Outside gamemd.exe - or before the engine publishes a global - that fixed
	// address can hold unrelated mapped memory, so VirtualQuery says readable,
	// the pointer survives validation, and the first virtual call through it
	// crashes. Karst::MemorySafety filters the obvious cases; it cannot make a
	// stale pointer safe.
	//
	// So a message posted from here would be a real crash risk. Keep per-frame
	// work limited to the DLL's own state, or gate engine calls behind a signal
	// the engine itself sets, e.g. the player object appearing in
	// HouseClass::Array (read via MemorySafety) or a scenario flag.
	//
	// When you are ready to post the banner, this is the shape to use - note
	// that it belongs behind a real "engine is up" signal, not merely a
	// readability check:
	//
	//     MessageListClass* messageList =
	//         Karst::MemorySafety::SafeValidate(MessageListClass::Instance);
	//     if (messageList)
	//         messageList->PrintMessage(L"[" KARST_NAME_WSTR L"]", 0,
	//             KARST_ACTIVE_MESSAGE, ColorScheme::Yellow, true);
	//
	static bool announced = false;
	if (!announced)
	{
		announced = true;

		const Karst::Config& config = KarstExtension::GetConfig();
		Karst::LogDebug(L"First frame reached (main loop hook is live, enabled=%d).",
			config.Enabled() ? 1 : 0);
	}

	// Deferred configuration parsing.
	//
	// ShowByCountries/ShowBySHP read the engine's ART INI and its building type
	// Deferred readiness check.
	//
	// ShowByArt reads the engine's rules INI, which does not exist at the entry
	// point. Retry here until the feature reports that the engine is ready.
	if (!Karst::Ext::ShowByCountry::IsInitialized() &&
		KarstExtension::GetConfig().Enabled())
	{
		Karst::Ext::ShowByCountry::Init();
	}

	if (Karst::Ext::ShowByCountry::IsInitialized())
	{
		// Marks the feature active, and re-applies the footprint copy whenever the
		// engine publishes a new building-type list (once per match). The ART
		// redirect itself happens earlier, in the engine's ART parser hook - that
		// is the only moment at which changing a type's section name can still
		// influence what gets parsed.
		//
		// There is no per-frame sweep any more. The sweep existed to walk every
		// building and apply a per-country rule to the ones whose owner matched;
		// with the per-country feature removed, nothing needs to be examined per
		// building - one type-list comparison per frame is all that is left.
		Karst::Ext::ShowByCountry::MarkGameRunning();
	}

	// A SEPARATE feature (Ext\IniHotReload). Does nothing at all - one atomic
	// read - until a file listed in karst.hotreload.ini is saved while the game
	// runs; then it refeeds the engine's type objects from the new INI data.
	// This frame boundary IS the feature's synchronisation point, which is why
	// it needs no hook of its own.
	Karst::Ext::IniHotReload::OnFrame();

	// A SEPARATE feature (Ext\BuildCost). Its work is done inside the hook at
	// 0x7146B3; this only reports, once per change, how many type sections were
	// priced - a few integer comparisons per frame the rest of the time.
	Karst::Ext::BuildCost::OnFrame();

	// A SEPARATE feature (Ext\VirtualSeat). The declarations came from the hook
	// at 0x7143BD; this finds carriers that are actually on the map and, once
	// DryRun=no, attaches their seat objects. With no type declaring
	// VirtualSeat= it is one map lookup and a dictionary miss per object.
	Karst::Ext::VirtualSeat::OnFrame();

	// A SEPARATE feature (Ext\DistributeSW). Rebuilds the per-building charge
	// table from the live building list and drives the engine's single cameo for
	// each superweapon type whose section says DistributeBuild=yes. With no such
	// type it is one pass over the building list that finds nothing.
	Karst::Ext::DistributeSW::OnFrame();


	// A SEPARATE feature (Ext\Cinematic). Keeps the pointer usable while a
	// cinematic has the engine's input locked.
	Karst::Ext::Cinematic::OnFrame();

	Karst::Ext::CursorKill::OnFrame();

	Karst::Ext::UnitTakeover::OnFrame();

	Karst::Ext::UnitSell::OnFrame();

	Karst::Ext::BeamWeapon::OnFrame();

	// A SEPARATE feature (Ext\MissileEvade). Scans BulletClass::Array for homing
	// missiles targeting opted-in aircraft and drives their dodge roll.
	Karst::Ext::MissileEvade::OnFrame();

	// C# scripts: drive their per-frame callback.
	//
	// The reference sources have NO caller for OnUpdate (verified by searching
	// both assemblies), so scripts compiled, loaded and were attached to units
	// yet never ran. This frame boundary is the driver: it calls the managed
	// Program.DoTick(), which raises the event ScriptManager subscribes to.
	//
	// No-op until the script system is loaded; managed exceptions are caught on
	// the managed side so a faulting script cannot reach the engine loop.
	Karst::Script::TickScripts();
}
