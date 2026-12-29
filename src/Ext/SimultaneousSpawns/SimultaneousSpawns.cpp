#include <Ext/SimultaneousSpawns/SimultaneousSpawns.h>

#include <Karst.h>
#include <Core/Log.h>

#include <GameClasses.h>
#include <TechnoClass.h>
#include <CCINIClass.h>

namespace
{
	const char* const kSection = "SimultaneousSpawns";
	const char* const kEnabledKey = "Enabled";
	const char* const kPerUnitKey = "SimultaneousSpawns";

	// OFF unless the user writes Enabled=yes. This changes gameplay timing for
	// every spawn-using unit, so the stock behaviour remains the default.
	bool g_enabled = false;

	// One diagnostic line the first time the feature actually changes a timer.
	// Proves the hook ran without filling karst.log on every salvo.
	bool g_reportedFirstSalvo = false;
}

namespace Karst
{
	namespace Ext
	{
		namespace SimultaneousSpawns
		{
			void Init()
			{
				g_reportedFirstSalvo = false;

				const Karst::Config& config = KarstExtension::GetConfig();
				g_enabled = config.Reader().GetBool(kSection, kEnabledKey, false);

				if (g_enabled)
				{
					Karst::LogInfo(L"SimultaneousSpawns: enabled - carriers with SimultaneousSpawns=yes launch all ready sub-aircraft together.");
				}
				else
				{
					Karst::LogInfo(L"SimultaneousSpawns: disabled (write [SimultaneousSpawns] Enabled=yes).");
				}
			}

			void OnSpawnTimerWritten(void* pManagerVoid)
			{
				if (!g_enabled || !pManagerVoid)
					return;

				SpawnManagerClass* pManager = static_cast<SpawnManagerClass*>(pManagerVoid);
				const int duration = pManager->SpawnTimer.TimeLeft;

				// The engine has just started a normal launch timer. Zero makes
				// the next Idle node pass the same "expired?" check in the same
				// node loop, so the whole flight is prepared together.
				if (duration <= 0)
					return;

				// Only carriers that opt in from their own rulesmd.ini section
				// get the salvo. Read it by the carrier's type ID from the same
				// rules INI the engine loaded its `Spawns=` from.
				TechnoClass* pOwner = pManager->Owner;
				if (!pOwner)
					return;

				const char* section = pOwner->get_ID();
				if (!section || *section == '\0')
					return;

				CCINIClass* pRules = CCINIClass::INI_Rules;
				if (!pRules || !pRules->ReadBool(section, kPerUnitKey, false))
					return;

				pManager->SpawnTimer.TimeLeft = 0;

				if (!g_reportedFirstSalvo)
				{
					g_reportedFirstSalvo = true;
					Karst::LogInfo(L"SimultaneousSpawns: first salvo forced for [%hs] (SpawnTimer %d -> 0).", section, duration);
				}
			}
		}
	}
}
