#pragma once

// "MissileEvade" - an aircraft spots an incoming homing missile and performs a
// short random left/right roll with a small lateral sidestep.
//
// An aircraft opts in from its own rules section:
//
//     [ORCA]
//     MissileEvade=yes
//
// Each frame the module scans BulletClass::Array for a homing missile
// (BulletTypeClass::ROT > 0), or a spawned aircraft missile (MissileSpawn=yes),
// whose Target is this aircraft and which is within 2 cells of it. On the first
// such frame (and no other roll is currently in progress) it:
//   * picks left or right with ScenarioClass::Random;
//   * shifts the aircraft 128 leptons (half a cell) sideways via SetLocation;
//   * rolls it with a 20-frame sine envelope through AngleRotatedSideways /
//     RockingSidewaysPerFrame, then returns it to level.
//
// The body roll itself is applied to FlyLocomotionClass's draw matrix by a hook
// at 0x4CF812 (the engine's draw matrix does not read AngleRotatedSideways).

namespace Karst
{
	namespace Ext
	{
		namespace MissileEvade
		{
			// Called once from KarstExtension::OnGameStart().
			void Init();

			// Called every frame from KarstExtension::OnFrame().
			void OnFrame();

			// Called from the hook at 0x4CF812 with the FlyLocomotionClass* and the
			// final Matrix3D on the stack. Rotates the matrix around the aircraft's
			// longitudinal axis while a dodge roll is active.
			void OnDrawMatrix(void* pFly, void* pMatrix, void* pKey);
		}
	}
}
