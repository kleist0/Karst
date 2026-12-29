// Karst - Yuri's Revenge engine extension.
//
// This file owns the DLL entry point and every Syringe hook the project
// installs. Keep the hooks here and put the actual behaviour in Karst.cpp or
// under src\Ext\, so the list of patched addresses stays readable in one place.

#include <Windows.h>

#include <Karst.h>
#include <Core/Log.h>
#include <Core/MemorySafety.h>
#include <Ext/ShowByCountry/ShowByCountry.h>
#include <Ext/CountryArt/CountryArt.h>
#include <Ext/BuildCost/BuildCost.h>
#include <Ext/CursorKill/CursorKill.h>
#include <Ext/UnitSell/UnitSell.h>
#include <Ext/EmptyReloadSound/EmptyReloadSound.h>
#include <Ext/ReloadOverride/ReloadOverride.h>
#include <Ext/BeamWeapon/BeamWeapon.h>
#include <Ext/SimultaneousSpawns/SimultaneousSpawns.h>
#include <Ext/MissileEvade/MissileEvade.h>
#include <Ext/VirtualSeat/VirtualSeat.h>
#include <Ext/DistributeSW/DistributeSW.h>
#include <Version.h>

#include <Helpers/Macro.h>

// The CreateObject hook below needs the concrete engine classes.
// ShowByCountry.h only forward-declares BuildingTypeClass, so the real headers
// are pulled in here instead of in the shared header.
#include <GameClasses.h>
#include <BuildingTypeClass.h>
#include <HouseClass.h>

// ---------------------------------------------------------------------------
// HOOK INVENTORY
// ---------------------------------------------------------------------------
//
// Ext\IniHotReload (INI hot reload) adds NO hook: it runs from
// Karst_MainLoop -> KarstExtension::OnFrame, which is already the per-frame
// game-thread boundary a reload needs. See src\Ext\IniHotReload\IniHotReload.h
// for why no synchronisation hook is required here (the reference
// implementation needed one only because it did the reload from a watcher
// thread).
//
// Ext\BuildCost adds ONE hook, 0x7146B3 - the store that follows the engine's
// read of a type's `Cost=` key. Ext\VirtualSeat adds FOUR: 0x7143BD, the
// `push "OpenTopped"` in that same per-type rules reader; 0x7104C0, the
// passenger-exit step of a dying carrier; and 0x6F3AD0 / 0x6F3D50, the head and
// tail of TechnoClass::GetFLH, where a ghost seat is re-pointed at its own gun
// port (the head captures the object, the tail rewrites the result).
//
// Ext\DistributeSW adds NO hook: Ares and Phobos own the head of both
// SuperClass::Launch and SuperClass::ClickFire, so consumption is detected from
// the engine's own IsCharged transition instead (see the module header). The
// count below is therefore 16 before SimultaneousSpawns. Ext\SimultaneousSpawns
// adds ONE hook, 0x6B73C4 - the SpawnTimer.TimeLeft store inside
// SpawnManagerClass::Update. Ext\MissileEvade adds ONE more, 0x4CF812 - the
// final copy of FlyLocomotionClass::Draw_Matrix's matrix - so the current count
// is 18.

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID /*lpReserved*/)
{
	switch (ul_reason_for_call)
	{
	case DLL_PROCESS_ATTACH:
		// Do not call LoadLibrary, create threads or touch the heap here: the
		// loader lock is held. KarstExtension::OnGameStart() does the real setup.
		::DisableThreadLibraryCalls(hModule);
		KarstExtension::OnProcessAttach(hModule);
		break;

	case DLL_PROCESS_DETACH:
		KarstExtension::OnProcessDetach();
		break;

	case DLL_THREAD_ATTACH:
	case DLL_THREAD_DETACH:
	default:
		break;
	}

	return TRUE;
}

// ---------------------------------------------------------------------------
// Hooks
// ---------------------------------------------------------------------------
//
// NOTE ON THE ADDRESS SYNTAX
// The declhook() macro inside YRpp\Syringe.h already prepends "0x" to the
// address and the size before pasting the tokens together, so the arguments
// below must be written WITHOUT a 0x prefix: writing 0x7CD810 would expand to
// the invalid literal 0x0x7CD810. (Phobos and Kratos use a newer Syringe.h that
// does not prepend 0x, which is why their DEFINE_HOOK lines look different.)
// If you ever update the YRpp copy in this project, re-check this.

// gamemd.exe entry point. By the time this runs, Syringe has already loaded
// every other extension DLL, so the engine is as ready as it will ever be.
DEFINE_HOOK(7CD810, Karst_EntryPoint, 9)
{
	return KarstExtension::OnEntryPointHook(R);
}

// Main loop, executed once per frame. Used here to post the startup message on
// the first frame where the engine can accept it. Remove this hook if you do
// not need per-frame work - every hook costs a little frame time.
DEFINE_HOOK(55D360, Karst_MainLoop, 5)
{
	KarstExtension::OnFrame();

	// A SEPARATE feature (Ext\CountryArt). Inert - no allocation, no engine call -
	// unless some building declares ShowByCountries, and it reads none of the
	// ShowByArt state above.
	Karst::Ext::CountryArt::OnFrame();

	return 0;
}

// ---------------------------------------------------------------------------
// The four BuildingClass allocation sites (0x44FAF8 / 0x44FD6E / 0x45E806 /
// 0x45E883) used to be hooked here, each only writing a "site N reached" line,
// to find out which path creates a deployed construction yard.
//
// REMOVED: that question is settled, and the hooks cost four of Syringe's slots
// plus one log line per BuildingClass the engine ever allocates. ShowByArt does
// not need to know the creation path - it acts on the TYPE, before the engine
// parses its ART section (see the 0x45FE50 hook below).
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// ShowByArt  (Ext\ShowByCountry)
// ---------------------------------------------------------------------------
//
// The feature acts on the type, from the full ART parser's entry (0x45FE50,
// hooked further down). Hooking the partial ART loader 0x45F230 was tried and
// removed: it reads `Image=` and resets ImageFile to the type's default when the
// key is absent, so a value written earlier gets overwritten on the next load -
// the log said "already points at NACNST" while the building still drew
// gacnst_a. Writing ImageFile before the engine READS it is the only point where
// the value cannot be undone.





// ---------------------------------------------------------------------------
// Probes that were tried here and are NOT installed
// ---------------------------------------------------------------------------
//
// Kept as a short list so nobody pays for the same crash twice:
//
//   0x451750  the engine's per-slot "play anim" helper. A hook of size 6 cut
//             into `push esi` (the prologue boundary is 1 + 4 = 5) and the game
//             died with C0000005 at a garbage EIP. Ares/Phobos may also own this
//             address, which would make it unusable regardless.
//   0x44FB27  the first instruction after a BuildingClass constructor returns.
//             Also crashed.
//
// The lesson: this DLL changes exactly one engine decision per hook, and every
// extra hook is a new way to corrupt the game. A question that can be answered
// from the existing main-loop hook (0x55D360) is answered there.

// ---------------------------------------------------------------------------
// ART loaders: which one ShowByArt hooks, and which one it must not
// ---------------------------------------------------------------------------
//
// There are two loaders, and only one of them can redirect a section.
//
//   0x45F230  the PARTIAL loader. It reads only nine keys itself (Image,
//             BibShape, SpecialZOverlay, UnderRoofDoorAnim, Rubble,
//             UnderDoorAnim, DoorAnim, RoofDeployingAnim, DeployingAnim), and
//             the type's full reader binds everything else BEFORE calling it:
//
//               0x0046155A  push 0x81a60c    ; "Buildup"   <- read first
//               0x004615C5  call 0x45F230    ; only now the loader runs
//
//             So a hook here cannot reach ActiveAnim / IdleAnim / Buildup, which
//             is why it is not installed.
//
//   0x45FE50  the FULL parser, hooked further down. It runs before ImageFile is
//             read (0x461608 `lea edi,[ebp+0x1F8]`), which is the only moment at
//             which the section name still decides what the engine parses.

// ---------------------------------------------------------------------------
// REMOVED: the draw-time per-country mechanisms
// ---------------------------------------------------------------------------
//
// Two hooks used to live here - BuildingClass::GetImage (0x4513D0) and
// AnimClass::Draw (0x423AC0) - and both belonged to the per-country appearance
// feature that Ext\CountryArt now implements properly. They are gone because
// they needed per-country type CLONES built as
// `memcpy(source) + ImageFile=<target section>`, which paired the target
// section's art with the SOURCE type's animation names (wrong activity
// animations), and because the draw-time swap duplicated the construction-time
// swap, so one building was redirected twice.
//
// Ext\CountryArt keeps the clones but has the ENGINE parse the target section
// into them, and swaps the type once, at construction. Ext\ShowByCountry does
// it without any clone at all, by renaming the section before the parse.


// ---------------------------------------------------------------------------
// BuildingClass constructor  (0x43B740)  --  NOT hooked here
// ---------------------------------------------------------------------------
//
// A building's Type is written at 0x43B756 (`mov [esi+0x520], ecx`), and
// Ext\CountryArt hooks exactly that instruction to substitute a per-country
// copy - see further down.
//
// Hooking the constructor ENTRY instead (0x43B740, size 5) was tried and is not
// installed: the Type argument has to be read from a stack slot whose position
// depends on how many registers the prologue has already pushed, and every
// attempt logged `type=00000000`. The store instruction hands both operands over
// directly.


// ---------------------------------------------------------------------------
// Sidebar MIX selection -- READ-ONLY probe.
//
// THE ENGINE'S PATH (measured in gamemd 1.001)
//
//   0x0067E74A  mov  eax, [0xa8b230]      ; ScenarioClass::Instance
//   0x0067E75B  mov  ecx, [eax + 0x34B8]  ; PlayerSideIndex  <- SIDE, not country
//   0x0067E761  call 0x534FA0             ; -> "SIDEC%02dMD.MIX"
//
//   0x00534FA0  sub  esp, 0x11c           ; entry                <- probe 1
//   0x00534FAA  mov  esi, ecx             ; esi = side index
//   0x00534FB1  cmp  esi, 2               ; <- Ares hooks HERE (5 bytes)
//   0x00534FB4  jne  0x534FBB
//   0x00534FB6  mov  esi, 1               ; stock: Yuri counts as 1
//   0x00534FBB  mov  ebx, esi
//   ...
//   0x005350D3  lea  esi, [ebx + 1]       ; ★ landing point
//   0x005350D6  lea  eax, [esp + 0x14]
//   0x005350DA  push esi
//   0x005350DB  push 0x827e0c             ; "SIDEC%02dMD.MIX"
//   0x005350E1  call 0x7c8ef4             ; sprintf -> the actual file name
//
// WHY 0x5350D3 AND NOT 0x534FBB
//
// The entry probe fired (`sideIndex(ECX)=0`) while the 0x534FBB probe never did,
// proving the engine DOES call this function and that Ares' hook does not resume
// at 0x534FBB despite its published source saying `return 0x534FBB`. 0x5350D3 is
// the convergence point inside the same function where the side index finally
// becomes the file name, and it is far from Ares' 5-byte site at 0x534FB1.
//
// SIZE MUST COVER 7 BYTES, NOT 3
//
// The first attempt declared size 3, i.e. only `lea esi,[ebx+1]`. Syringe writes
// a 5-byte `jmp`, which then swallowed the first 2 bytes of the following
// `lea eax,[esp+0x14]`; resuming at 0x5350D6 ran a corrupted instruction and the
// stack arguments to sprintf went wrong - crash C0000005 at 0x7CE9F6.
//
// 3 + 4 = 7 covers both `lea`s on their instruction boundary, which is the
// smallest legal size here. Every hook in this file must be >= 5 bytes: that is
// the jmp, and tools/hookcheck.py now enforces it.
//
// Reads only.
DEFINE_HOOK(534FA0, karst_ShowByCountry_SidebarMixEntry, 6)
{
	Karst::Ext::ShowByCountry::ProbeSidebarMixEntry(
		static_cast<unsigned long>(R->ECX()));

	return 0;
}

// ---------------------------------------------------------------------------
// Per-COUNTRY sidebar MIX  (0x5350D3)  -- the actual feature
// ---------------------------------------------------------------------------
//
// 0x5350D3 is where the engine finally turns a side index into a file name:
//
//   0x005350D3  lea  esi, [ebx + 1]    ; side index + 1
//   0x005350D6  lea  eax, [esp+0x14]
//   0x005350DA  push esi
//   0x005350DB  push 0x827e0c          ; "SIDEC%02dMD.MIX"
//   0x005350E1  call 0x7c8ef4          ; sprintf
//
// Ares hooks 0x534FB1 and rewrites ESI from its own per-SIDE setting. Karst hooks
// here instead, far away from Ares' 5 bytes, and rewrites EBX when the player's
// COUNTRY declares `Sidebar.MixFileIndex`. Because `lea esi,[ebx+1]` runs with the
// substituted EBX, the engine builds the country's MIX name itself.
//
// Only the name is changed: loading the MIX, building the sidebar and drawing the
// cameos all remain the engine's own work.
//
// SIZE MUST COVER 7 BYTES (3 + 4), not 3.
//
// Declaring 3 (just `lea esi,[ebx+1]`) let Syringe's 5-byte jmp eat the first two
// bytes of the following `lea eax,[esp+0x14]`; resuming at 0x5350D6 then ran a
// corrupted instruction and sprintf got garbage stack arguments - C0000005 at
// 0x7CE9F6. tools/hookcheck.py now rejects any hook smaller than 5 bytes.
DEFINE_HOOK(5350D3, karst_ShowByCountry_CountrySidebarMix, 7)
{
	int mixIndex = 0;

	if (Karst::Ext::ShowByCountry::CountrySidebarMixIndex(mixIndex))
	{
		// The engine adds 1 back (`lea esi,[ebx+1]`), so subtract it here: a rule
		// of 2 must produce SIDEC02MD.MIX.
		R->EBX(mixIndex - 1);
	}

	return 0;
}

// ---------------------------------------------------------------------------
// Full ART-section parser  (0x45FE50)  --  section redirect, before it reads
// ---------------------------------------------------------------------------
//
// This is the engine's COMPLETE ART reader, and it is where a type's section name
// is finally consumed:
//
//   0x0045FE50  sub esp, 0x358
//   0x0045FE5F  mov ebp, ecx             ; EBP = the BuildingTypeClass
//   0x0045FE80  lea esi, [ebp + 0x24]    ; ID
//   0x00461608  lea edi, [ebp + 0x1F8]   ; ImageFile, read ~6 KB later
//   0x004617C4  push "ActiveAnim"        ; ...and every key is read from it
//
// Setting ImageFile at the entry means the engine parses the target section and
// fills every key itself - Image, Buildup, ActiveAnim, IdleAnim, ... - so the
// building's animation objects are created by the engine from its own data, with
// its own position and palette. Nothing is copied or drawn by this DLL.
//
// Measured reason this timing is required: with the section untouched the engine
// creates the construction yard's activity animation (Anims[] went 0 -> 1 after
// deployment); when the section was rewritten later from the main loop it created
// none, because the names had already been parsed from the old section and the
// partial loader at 0x45F230 never refreshes them.
//
// SIZE 6 == `sub esp, 0x358`.
DEFINE_HOOK(45FE50, karst_ShowByCountry_BeforeArtParse, 6)
{
	Karst::Ext::ShowByCountry::RedirectSectionBeforeFullParse(
		reinterpret_cast<void*>(R->ECX()));

	// A SEPARATE feature, sharing this hook only because Syringe cannot put two
	// hooks on one address. It neither reads nor changes anything ShowByArt owns:
	// it looks at the type and, only when that type declares ShowByCountries, it
	// makes (or remakes, when a new match gave the type a new object) its own
	// per-country copies and parses them with the very same INI the engine is
	// using. The first stack argument is that CCINIClass*.
	Karst::Ext::CountryArt::OnArtParse(
		reinterpret_cast<void*>(R->ECX()),
		reinterpret_cast<void*>(R->Stack32(4)));

	return 0;
}


// ---------------------------------------------------------------------------
// Animation lifecycle tracing
// ---------------------------------------------------------------------------
//
// WHY THERE IS ONLY ONE PROBE
//
// Three extra hooks were added in the previous build (0x451890 entry, 0x451E40
// entry, 0x4509DE) and the game died at load twice with
// `C0000005 at 0x00451898` - the SAME address both times, even after the
// 0x4509DE hook size was corrected from 2 to 6 and tools\hookcheck.py reported
// every hook on an instruction boundary. Hooking in 0x451890's neighbourhood is
// therefore not safe in this install (Ares/Phobos very likely hook the same
// routine; the project notes already warn that a second hook in one function is
// a new crash opportunity). All three were removed.
//
// The question they were meant to answer is still answerable from the ONE hook
// that has been stable for many rounds - the Anims[] store at 0x451A2F, which
// is the only instruction in gamemd that ever puts an animation object into a
// building's slot array. ReportAnimStored now prints the construction yard
// unconditionally, so the log itself says whether slot 3 (ActiveAnim) is ever
// created for it:
//
//   * no `[yardstore] ... slot=3` line, and Anims[3] stays null
//       -> no call site ever requests it; the search moves to the 70 call sites.
//   * `[yardstore] ... slot=3` appears but Anims[3] is null afterwards
//       -> it was created and then destroyed (0x450B93, or its twin 0x450C3D).
//
// Read-only, no new hook, no new crash risk.

// BuildingTypeClass::CreateObject
//
// A hook at this address (0x45E800) was tried in order to swap in a
// country-specific type clone at creation time. It crashed the game on the
// loading screen even with the clone path disabled, so the hook itself - not the
// clone code - was at fault. It is deliberately NOT installed.
//
// The requirement it was meant to serve still stands, and the deploy-timing hook
// above is the better understood point: there the building already exists with
// its Type and Owner set, which CreateObject's first instruction does not offer.

// ---------------------------------------------------------------------------
// Per-COUNTRY building art  (ShowByCountries / ShowBySHP)  --  Ext\CountryArt
// ---------------------------------------------------------------------------
//
// This hook belongs to Ext\CountryArt, which is independent of the ShowByArt
// code above: it has its own state, its own INI keys and its own type copies,
// and it changes nothing ShowByArt owns. It is inert unless a building declares
// ShowByCountries.
//
// The hooked instruction is the single point at which a BuildingTypeClass* is
// put on a live BuildingClass:
//
//   0x0043B750  mov  ecx, [esp + 0x14]     ; the constructor's second argument
//   0x0043B756  mov  [esi + 0x520], ecx    ; <- Type
//
// The constructor is `BuildingClass::BuildingClass(BuildingTypeClass* pType,
// HouseClass* pOwner)` - all four call sites agree: the owner is pushed first,
// the type last. The instance's own Owner field is not written yet at this
// point, so the owning country has to come from that second argument.
//
// ESP at the hook is the entry ESP minus 0x10 (four pushed registers, plus the
// base constructor popping its own argument), so [ESP+0x14] is the type -
// exactly the slot the engine loads into ECX on the line above - and [ESP+0x18]
// is the owner.
//
// SIZE 6 == `mov [esi+0x520], ecx`, and 0x43B75C is the next instruction, so
// both hook rules (>= 5 bytes, whole instructions) hold.
//
// A country that declares nothing, and map scenery (which passes no owner at
// all), leave ECX exactly as the engine set it.
DEFINE_HOOK(43B756, karst_CountryArt_TypeStore, 6)
{
	void* const type = reinterpret_cast<void*>(R->ECX());
	void* const owner = reinterpret_cast<void*>(R->Stack32(0x18));

	void* const chosen = Karst::Ext::CountryArt::TypeForOwner(type, owner);

	if (chosen && chosen != type)
		R->ECX(reinterpret_cast<DWORD>(chosen));

	return 0;
}

// ---------------------------------------------------------------------------
// Side-bar icon  (TechnoTypeClass::GetCameo, 0x712040)  --  Ext\CountryArt
// ---------------------------------------------------------------------------
//
// WHY THE ICON NEEDS A SECOND HOOK
//
// The side bar lists what the player can build straight out of
// BuildingTypeClass::Array, and what it stores per entry is a TYPE INDEX, not a
// pointer to the copy a building will eventually use. The icon of a listed
// building is therefore read from the SOURCE type object - the one every
// country shares - and copying the cameo fields onto a per-country copy cannot
// reach it: the player kept seeing the source building's icon next to a
// building that already drew the target section's art (measured).
//
// The engine's cameo lookup is where that reading happens:
//
//   0x712040  mov  eax,[0xa83d4c]   ; HouseClass::Player (the LOCAL player)
//   0x712045  push esi
//   0x712048  mov  esi,ecx          ; this = the type being asked about
//   ...
//   0x7120BF  mov  eax,[esi+0x6f0]  ; Cameo
//   0x7120C5  pop  esi / ret
//
// This hook replaces ECX - the type the lookup is about to answer for - with
// the copy belonging to the LOCAL player's country before the body runs.
// Everything after that already works through `esi`, so the whole lookup,
// including the AltCameo branch at +0x710, answers from the copy's own fields -
// and the engine keeps drawing: this DLL still draws nothing.
//
// Only types this module configured are touched, only when the local player's
// country is known, and only when the copy actually carries an icon; every
// other caller - menu screens, other houses, other buildings - keeps the
// engine's own answer.
//
// SIZE MUST BE EXACTLY 5, i.e. `mov eax,[0xa83d4c]` and nothing more.
//
// Ares.dll hooks this same function at 0x712045 ("TechnoTypeClass_GetCameo",
// size 5), so covering one byte further overlaps Ares' trampoline. Measured with
// size 6: `C0000005 at 0x71204D` - the middle of the following instruction - the
// moment a construction yard was deployed, because the two hooks resumed inside
// one another's code. tools\hookconflict.py now checks every hook here against
// Ares, Phobos and Kratos before a build is deployed.
//
// 0x712045 happens to be `push esi`, so the two hooks are adjacent rather than
// overlapping and still chain: this one runs first and replaces ECX, Ares' runs
// next with the replaced value already in place, and the `mov esi,ecx` that Ares
// restores then loads the copy.
DEFINE_HOOK(712040, karst_CountryArt_Cameo, 5)
{
	void* const chosen = Karst::Ext::CountryArt::TypeForCameo(
		reinterpret_cast<void*>(R->ECX()));

	if (chosen)
		R->ECX(reinterpret_cast<DWORD>(chosen));

	return 0;
}

// ---------------------------------------------------------------------------
// Global build cost  (0x7146B3)  --  Ext\BuildCost
// ---------------------------------------------------------------------------
//
// THE ENGINE'S PATH (measured in gamemd 1.001)
//
// A TechnoTypeClass' cost is read in exactly ONE place in the whole binary:
// the string "Cost" (0x825470) has a single reference that stores into a
// type's cost field. That reader is shared by every type class, which is what
// makes one hook cover infantry, units, aircraft and buildings alike:
//
//   0x0071469F  mov  ecx, [ebp + 0x610]   ; the type's current Cost (default)
//   0x007146A5  push ecx
//   0x007146A6  push 0x825470             ; "Cost"
//   0x007146AB  push ebx                  ; section name = the type's ID
//   0x007146AC  mov  ecx, esi             ; CCINIClass* (the rules INI)
//   0x007146AE  call 0x5276D0             ; CCINIClass::ReadInteger
//   0x007146B3  mov  [ebp + 0x610], eax   ; <- hook here
//
// WHY THIS IS THE RIGHT POINT
//
// The hook runs BEFORE the engine stores the value, so putting our number back
// into EAX makes the engine's own instruction write it. Nothing has to be
// copied afterwards and no sweep over the type arrays is needed - and a hot
// reload that refeeds the type objects (Ext\IniHotReload) re-applies the value
// by itself, because this hook fires again for every type it rereads.
//
// The value comes from the same CCINIClass the engine is reading (ESI), section
// [General]. Reading it through that object rather than through the
// CCINIClass::INI_Rules singleton is deliberate: a reload builds a TEMPORARY
// INIClass, and the singleton would keep answering with the startup copy.
//
// SIZE IS EXACTLY 6, and it covers one whole instruction:
//
//   0x7146B3  mov dword ptr [ebp+0x610], eax    89 85 10 06 00 00
//   0x7146B9  mov edx, dword ptr [ebp+0x614]    <- the next instruction
//
// Every hook here must be >= 5 bytes (Syringe writes a 5-byte jmp) and must end
// on an instruction boundary; tools\hookcheck.py enforces both, and
// tools\hookconflict.py checks this address against Ares, Phobos and Kratos.
//
// WHAT THE FEATURE DOES, AND WHAT IT DRAGS ALONG
//
// `[General] BuildCost=<int>` replaces every type's Cost. Because Cost is the
// engine's single source of truth for price, the sidebar price, the money
// actually paid, the refund and the AI's estimates all follow it - and so does
// the build TIME, because 0x711EE0 computes `(int)(Cost * BuildSpeed * 0.9)`.
// That coupling is the engine's own arithmetic, not something this DLL does;
// see src\Ext\BuildCost\BuildCost.h and docs\已有功能0.1.0.md.
//
// No key, an unreadable INI or a negative value leave the engine's answer
// completely untouched.
DEFINE_HOOK(7146B3, karst_BuildCost_CostOverride, 6)
{
	int cost = 0;

	if (Karst::Ext::BuildCost::QueryOverride(
		reinterpret_cast<void*>(R->ESI()),
		reinterpret_cast<const char*>(R->EBX()),
		cost))
	{
		R->EAX(cost);
	}

	return 0;
}

// ---------------------------------------------------------------------------
// Virtual seats  (0x7143BD)  --  Ext\VirtualSeat
// ---------------------------------------------------------------------------
//
// THE ENGINE'S PATH (measured in gamemd 1.001)
//
// 0x7143BD is the `push "OpenTopped"` inside the shared per-type rules reader,
// i.e. the instruction right after the engine collected that key's default from
// the type:
//
//   0x007143B6  mov  dl, [ebp + 0x5E4]   ; the type's current OpenTopped
//   0x007143BC  push edx                 ; ...passed as the default
//   0x007143BD  push 0x843CCC            ; "OpenTopped"        <- hook here
//   0x007143C2  push ebx                 ; section = the type's ID
//   0x007143C3  mov  ecx, esi            ; CCINIClass* (the rules INI)
//   0x007143C5  call 0x5295F0            ; CCINIClass::ReadBool
//   0x007143CA  mov  [ebp + 0x5E4], al   ; OpenTopped <- stored
//
// So at the hook EBP is the TechnoTypeClass being read, EBX its section name and
// ESI the CCINIClass the engine is reading from. That reader is shared by every
// TechnoTypeClass, which is what makes ONE hook cover infantry, units, aircraft
// and buildings alike.
//
// Reading our own key from that live INIClass - rather than from the
// CCINIClass::INI_Rules singleton - is what makes a hot reload work: a reload
// builds a temporary INIClass, and the singleton would keep answering with the
// startup copy. Same reasoning as the BuildCost hook above.
//
// SIZE IS EXACTLY 5, and it covers one whole instruction:
//
//   0x7143BD  push 0x843CCC    68 CC 3C 84 00
//   0x7143C2  push ebx         <- the next instruction
//
// Measured before installing it: Ares, Phobos and Kratos hook neither this
// address nor anything within 24 bytes of it, so nothing has to be chained.
//
// This hook only reads and records. Nothing is created here: seats are built
// later, from OnFrame, and only when [VirtualSeat] DryRun=no.
DEFINE_HOOK(7143BD, karst_VirtualSeat_ReadSeats, 5)
{
	Karst::Ext::VirtualSeat::OnTypeRulesRead(
		reinterpret_cast<void*>(R->EBP()),
		reinterpret_cast<void*>(R->ESI()),
		reinterpret_cast<const char*>(R->EBX()));

	return 0;
}

// ---------------------------------------------------------------------------
// A dying carrier's ghost seats  (0x7104C0)  --  Ext\VirtualSeat
// ---------------------------------------------------------------------------
//
// TechnoClass::MarkPassengersAsExited runs while a carrier is being destroyed,
// and BEFORE the engine unlimbos its passengers onto the ground:
//
//   0x00737F80  mov  eax, [esi + 0x6C4]   ; the carrier's Type
//   0x00737F86  mov  cl, [eax + 0x5E4]    ; Type->OpenTopped
//   0x00737F8E  je   0x737F97
//   0x00737F92  call 0x7104C0             ; <- hook here (6 bytes)
//   0x00737FC4  mov  eax, [esi + 0x118]   ; Passengers.FirstPassenger
//   0x00737FD4  call 0x4DE710             ; RemoveFirstPassenger -> unlimbo
//
// The routine itself only clears InOpenToppedTransport on each passenger; it
// moves nothing. That is what makes this the last moment at which a ghost seat
// can still be taken off the list - which is exactly what Ext\VirtualSeat does
// here, because a virtual seat must not pop out as a free unit when its carrier
// dies. Measured before this hook existed: all of them did.
//
// SIZE 6 covers `add ecx, 0x114`; 0x7104C6 is the next instruction.
// Measured: Ares, Phobos and Kratos do not hook this address or its
// neighbourhood.
DEFINE_HOOK(7104C0, karst_VirtualSeat_CarrierDying, 6)
{
	Karst::Ext::VirtualSeat::OnCarrierPassengersExiting(
		reinterpret_cast<void*>(R->ECX()));

	return 0;
}

// ---------------------------------------------------------------------------
// Ghost seats pick their own gun port  (0x6F3AD0 / 0x6F3D50)  --  Ext\VirtualSeat
// ---------------------------------------------------------------------------
//
// Two hooks, because the object identity has to be captured at one end and used
// at the other.
//
// 0x6F3AD0 is the HEAD of TechnoClass::GetFLH, entered as `sub esp, 0xC8`. ECX
// is `this` there and nothing has had a chance to touch it.
//
// 0x6F3D50 is the TAIL - the four register pops, the stack teardown and
// `ret 0x14`:
//
//   0x006F3D50  pop  edi
//   0x006F3D51  pop  esi
//   0x006F3D52  pop  ebp
//   0x006F3D53  pop  ebx
//   0x006F3D54  add  esp, 0xC8
//   0x006F3D5A  ret  0x14              ; 5 arguments
//
// Hooking the TAIL rather than the function head is what keeps this compatible
// with Phobos. Phobos replaces GetFLH from 0x6F3AEB and jumps to 0x6F3D50 (that
// is its SkipGameCode), so the engine's own implementation and Phobos'
// replacement BOTH converge here. A ghost seat is re-pointed at its own port;
// everything else is left exactly as computed, so Phobos' work on real
// passengers and normal weapons is untouched.
//
// The object is NOT taken from EBX at the tail. EBX does hold `this` in the
// engine's implementation, but Phobos' replacement is free to reuse it - and it
// does, which is why an earlier version of this hook silently did nothing while
// the VirtualFLH values were being read correctly. Hence the head hook: it
// remembers the object, the tail hook consumes it.
//
// The stack frame has NOT been torn down at the tail, so the arguments sit where
// the body left them - the same place Phobos reads them from, i.e.
// STACK_OFFSET(0xD8, 0x4):
//
//   [esp + 0xDC] = CoordStruct* pDest     (argument 1)
//   [esp + 0xE0] = int          idxWeapon (argument 2)
//
// SIZES: 6 covers `sub esp, 0xC8` at the head. At the tail, 10 covers the four
// pops plus `add esp, 0xC8`; a 5-byte hook would end in the middle of `add esp`,
// which tools/hookcheck.py rejects as unsafe.
// Measured: Ares, Phobos and Kratos hook neither address.
DEFINE_HOOK(6F3AD0, karst_VirtualSeat_GhostFLH_Enter, 6)
{
	Karst::Ext::VirtualSeat::PushFLHCall(reinterpret_cast<void*>(R->ECX()));

	return 0;
}

DEFINE_HOOK(6F3D50, karst_VirtualSeat_GhostFLH_Exit, 10)
{
	CoordStruct* pDest = reinterpret_cast<CoordStruct*>(R->Stack32(0xDC));
	const int idxWeapon = static_cast<int>(R->Stack32(0xE0));

	Karst::Ext::VirtualSeat::PopAndFixFLH(idxWeapon, pDest);

	return 0;
}

// ---------------------------------------------------------------------------
// Hover-kill  (0x692610)  --  Ext\CursorKill
// ---------------------------------------------------------------------------
//
// DisplayClass::DecideAction is where the engine works out what the cursor is
// over; its second argument is that object, already resolved through the
// engine's own layer/height rules:
//
//   0x00692610  sub  esp, 0x10          ; <-- hook here (8 bytes = sub + mov)
//   0x00692613  mov  eax, [0xA8ECC8]    ; CurrentObjects.Count
//   0x00692628  mov  esi, [esp + 0x28]  ; the 2nd argument (pObject)
//
// Thiscall: ECX is the DisplayClass*, [esp+4] is &cell, [esp+8] is the object.
// Only the pointer is recorded; the damage is applied from OnFrame, because
// deleting an object while the engine is still deciding the cursor action is
// not safe.
DEFINE_HOOK(692610, karst_CursorKill_DecideAction, 8)
{
	const DWORD esp = R->ESP();
	const void* pCell = *reinterpret_cast<void**>(esp + 4);
	void* pObject = *reinterpret_cast<void**>(esp + 8);

	Karst::Ext::CursorKill::OnHoverObject(pObject);
	Karst::Ext::UnitSell::OnCursorCell(pCell);

	return 0;
}

// ---------------------------------------------------------------------------
// Empty-reload sound  (0x6FB0C9)  --  Ext\EmptyReloadSound
// ---------------------------------------------------------------------------
//
// Inside the routine that starts a TechnoClass' reload timer:
//
//   0x006FB0A2  test ecx, ecx            ; ammo left?
//   0x006FB0A4  jne  0x6FB0E6            ; not empty
//   0x006FB0B0  cmp  [Type+0x69C], -1    ; EmptyReload configured?
//   0x006FB0B7  je   0x6FB0E6
//   0x006FB0C9  mov  eax, [eax+0x69C]    ; <-- hook here (6 bytes)
//
// ESI is the TechnoClass*. The module debounces, because the engine calls this
// routine repeatedly while a unit is reloading.
DEFINE_HOOK(6FB0C9, karst_EmptyReloadSound_Play, 6)
{
	Karst::Ext::EmptyReloadSound::OnEmptyReload(reinterpret_cast<void*>(R->ESI()));

	return 0;
}

// ---------------------------------------------------------------------------
// Reload=-1 / EmptyReload=-1  (0x6FB160)  --  Ext\ReloadOverride
// ---------------------------------------------------------------------------
//
// Common return of the reload routine (0x6FB080): both the "nothing to reload"
// path and the normal-reload path end here, with the timer already started.
// The configured EmptyReload path returns at 0x6FB0E1 and is not touched.
//
//   0x006FB160  pop  esi     ; <-- hook here (5 bytes = pop esi/add esp,0xC/ret)
//
// The type fields are never written: swapping EmptyReload to a sentinel made
// Phobos' 0x6FB0CF hook (TechnoClass_StartReloading_EmptyReload_Veterancy) read
// that huge value and crash with 0xC0000005. Here only the timer's TimeLeft is
// replaced, and only when the applicable value is negative.
DEFINE_HOOK(6FB160, karst_ReloadOverride_Return, 5)
{
	// ESI is NOT the TechnoClass here: 0x6FB0CF did dd esi, 0x1FC, so it
	// points at the reload timer. Put the object pointer back before the handler
	// touches any TechnoClass field (this offset mistake read this+0x4F8 and
	// crashed with 0xC0000005).
	Karst::Ext::ReloadOverride::OnReloadReturn(
		reinterpret_cast<void*>(static_cast<char*>(reinterpret_cast<void*>(R->ESI())) - 0x1FC));

	return 0;
}

// ---------------------------------------------------------------------------
// Beam weapon  (0x6FDD73)  --  Ext\BeamWeapon
// ---------------------------------------------------------------------------
//
// TechnoClass::Fire (0x6FDD50) resolves the weapon early:
//
//   0x006FDD50  push ebp / mov ebp, esp / and esp, -8 / sub esp, 0xA4
//   0x006FDD61  mov  ecx, [ebp+0xC]     ; weapon index
//   0x006FDD69  call [eax+0x3F8]        ; -> WeaponStruct*
//   0x006FDD6F  mov  ebx, [eax]         ; EBX = WeaponTypeClass*
//   0x006FDD71  test ebx, ebx            ; <-- hook here (6 bytes)
//
// So at the hook EBX is the WeaponType, ESI the TechnoClass, [ebp+8] the target
// and [ebp+0xC] the weapon index. The module draws the muzzle->target laser and
// registers a per-frame damage beam; it never blocks the engine's own fire.
DEFINE_HOOK(6FDD71, karst_BeamWeapon_Fire, 6)
{
	TechnoClass* pOwner = reinterpret_cast<TechnoClass*>(R->ESI());
	WeaponTypeClass* pWeapon = reinterpret_cast<WeaponTypeClass*>(R->EBX());
	AbstractClass* pTarget = *reinterpret_cast<AbstractClass**>(R->EBP() + 8);
	const int weaponIndex = *reinterpret_cast<int*>(R->EBP() + 0xC);

	Karst::Ext::BeamWeapon::OnFire(pOwner, pWeapon, pTarget, weaponIndex);

	return 0;
}

// ---------------------------------------------------------------------------
// All sub-aircraft launch together  (0x6B73C4)  --  Ext\SimultaneousSpawns
// ---------------------------------------------------------------------------
//
// SpawnManagerClass::Update (0x6B7230) prepares one Idle spawn node when its
// SpawnTimer has expired. The same path then starts the next launch timer:
//
//   0x006B73C1  mov [esi+0x64], ecx   ; SpawnTimer.TimeLeft = 9 or 20
//   0x006B73C4  mov ecx, [esi+0x3c]   ; <-- hook here (two 3-byte instructions,
//   0x006B73C7  mov edx, [ecx+ebx*4]  ;     next instruction at 0x6B73CA)
//
// For a carrier whose own rules section sets SimultaneousSpawns=yes, zeroing
// TimeLeft here makes every following Idle node in the same node loop pass the
// "timer expired?" test at 0x6B72B3, so the whole flight is prepared in one
// update and enters TakeOff together. Carriers without that key are untouched.
// Phobos owns 0x6B73A8/0x6B73B9
// (the duration stores), not this address; Ares and Kratos do not hook here.
// ESI is the SpawnManagerClass* throughout this function.
DEFINE_HOOK(6B73C4, karst_SimultaneousSpawns_SpawnTimer, 6)
{
	Karst::Ext::SimultaneousSpawns::OnSpawnTimerWritten(
		reinterpret_cast<void*>(R->ESI()));

	return 0;
}

// ---------------------------------------------------------------------------
// Missile-evade roll  (0x4CF812)  --  Ext\MissileEvade
// ---------------------------------------------------------------------------
//
// FlyLocomotionClass::Draw_Matrix does not read TechnoClass::AngleRotatedSideways
// for the aircraft body, so a field write alone does not show a roll. At
// 0x4CF812 the final Matrix3D is in the stack frame at [esp+8] and is about to
// be copied to the output by `rep movsd`. Kratos owns 0x4CF80D (pitch) and ends
// at 0x4CF812; this hook starts there, applies the roll with Matrix3D::RotateX,
// and lets the original `lea esi,[esp+8]` / `mov edi,eax` instructions run.
DEFINE_HOOK(4CF812, karst_MissileEvade_DrawMatrixRoll, 6)
{
	Karst::Ext::MissileEvade::OnDrawMatrix(
		reinterpret_cast<void*>(R->ESI() - 4),
		reinterpret_cast<void*>(R->ESP() + 8),
		reinterpret_cast<void*>(R->EDI()));

	return 0;
}
