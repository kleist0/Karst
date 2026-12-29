#pragma once

// "SimultaneousSpawns" - every ready sub-aircraft of a `Spawns=` carrier leaves
// together instead of waiting for the engine's per-aircraft launch timer.
//
// The engine creates one SpawnManager per carrier. Its SpawnedNodes list holds
// one node per aircraft (V3 rocket, Carrier hornet, Dreadnought missile, or any
// other `Spawns=` aircraft). In SpawnManagerClass::Update (0x6B7230), an Idle
// node is prepared only when the manager's SpawnTimer has expired; beginning one
// launch stores a fresh 9/20-frame duration into SpawnTimer.TimeLeft (0x6B73C4)
// and that stops every later node in the same update. The aircraft therefore
// leave one after another.
//
// This module hooks that one store and writes 0 instead. The next node in the
// same node loop then also sees an expired timer, so all Idle nodes are prepared
// in one update and the engine's Launching state moves them to TakeOff together.
// No aircraft, target, damage or state value is created or changed here; the
// engine still owns the whole spawn state machine.
//
// CONFIGURATION
//
// karst.ini is the master switch:
//
//     [SimultaneousSpawns]
//     Enabled=yes
//
// A carrier opts in from its OWN rulesmd.ini section:
//
//     [V3]
//     SimultaneousSpawns=yes
//
// The same key can be written on any unit whose section has `Spawns=`
// (Aircraft Carrier, Dreadnought, or a custom spawn carrier). Without that
// per-unit key the engine keeps its stock one-at-a-time behaviour, even when
// the karst.ini master switch is on.

namespace Karst
{
	namespace Ext
	{
		namespace SimultaneousSpawns
		{
			// Called once from KarstExtension::OnGameStart().
			void Init();

			// Called from the hook at 0x6B73C4, immediately after the engine has
			// stored a new SpawnTimer duration. ESI is the SpawnManagerClass*.
			void OnSpawnTimerWritten(void* pManager);
		}
	}
}
