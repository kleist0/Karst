#include <Ext/MissileEvade/MissileEvade.h>

#include <Karst.h>
#include <Core/Log.h>

#include <GameClasses.h>
#include <AircraftClass.h>
#include <BulletClass.h>
#include <BulletTypeClass.h>
#include <CCINIClass.h>
#include <FlyLocomotionClass.h>
#include <HouseClass.h>
#include <ScenarioClass.h>

#include <cmath>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace
{
	const char* const kPerUnitKey = "MissileEvade";
	const double kPi = 3.14159265358979323846;

	// A missile inside 2 cells is treated as "incoming". This is deliberately
	// close to the aircraft: the dodge should start as the missile approaches,
	// not at the moment it is launched.
	const int kTriggerRange = 2 * 256;

	// A small fraction of a cell (1 cell = 256 leptons): visible, but small
	// enough that it reads as a dodge rather than a teleport.
	const int kSidestep = 1;

	// Peak roll (radians; 0.75 rad is about 43 degrees, close to but still below
	// the engine's 45-degree clamp) and duration of the roll-out/roll-back.
	const float kPeakRoll = 0.75f;
	const int kRollFrames = 20;

	// No extra gap after a roll: once the 20-frame roll finishes, the aircraft
	// can roll again immediately if another missile is still incoming. The
	// active-roll check alone prevents overlapping rolls.
	const int kCooldownFrames = 0;

	// The engine only advances AngleRotatedSideways while RockingSidewaysPerFrame
	// is non-zero; it adds the rocking value and then clears the rocking value.
	// Setting angle = target - epsilon and rocking = epsilon therefore makes the
	// engine write exactly `target` into the angle while keeping the roll alive.
	const float kRockingEpsilon = 0.0001f;

	struct EvadeState
	{
		bool active = false;
		int startFrame = 0;
		int endFrame = 0;
		int cooldownUntil = 0;
		int direction = 1;
		float rollAngle = 0.0f;
	};

	int g_frame = 0;
	std::unordered_map<AircraftClass*, EvadeState> g_states;
	std::unordered_map<std::string, bool> g_typeEnabled;
	bool g_reportedFirstEvade = false;
	std::unordered_set<std::string> g_loggedBulletTypes;
	std::unordered_set<std::string> g_loggedMissileTypes;
	std::unordered_set<std::string> g_loggedAircraftTypes;
	bool g_loggedDrawAny = false;
	bool g_loggedDrawActive = false;

	bool IsEnabledFor(AircraftClass* pAircraft)
	{
		if (!pAircraft)
			return false;

		TechnoTypeClass* pType = pAircraft->GetTechnoType();
		const char* id = pType ? pType->get_ID() : nullptr;
		if (!id || *id == '\0')
			return false;

		std::string key(id);
		auto found = g_typeEnabled.find(key);
		if (found != g_typeEnabled.end())
			return found->second;

		bool enabled = false;
		if (CCINIClass* pRules = CCINIClass::INI_Rules)
			enabled = pRules->ReadBool(id, kPerUnitKey, false);

		g_typeEnabled[key] = enabled;

		if (g_loggedAircraftTypes.insert(key).second)
		{
			Karst::LogInfo(L"MissileEvade[diag]: type [%hs] %hs=%d", id, kPerUnitKey, enabled ? 1 : 0);
		}

		return enabled;
	}

	float ApplyRoll(AircraftClass* pAircraft, int direction, int frameOffset)
	{
		const double phase = kPi * static_cast<double>(frameOffset + 1) / static_cast<double>(kRollFrames + 1);
		const float target = static_cast<float>(direction) * kPeakRoll * static_cast<float>(std::sin(phase));

		pAircraft->AngleRotatedSideways = target - kRockingEpsilon;
		pAircraft->RockingSidewaysPerFrame = kRockingEpsilon;
		return target;
	}

	void ClearRoll(AircraftClass* pAircraft)
	{
		pAircraft->AngleRotatedSideways = 0.0f;
		pAircraft->RockingSidewaysPerFrame = 0.0f;
	}

	bool IsIncomingMissile(BulletClass* pBullet, AircraftClass* pAircraft)
	{
		if (!pBullet || !pBullet->Type)
			return false;

		if (pBullet->Type->ROT <= 0)
			return false;

		if (pBullet->Target != pAircraft)
			return false;

		const CoordStruct& a = pAircraft->Location;
		const CoordStruct& b = pBullet->Location;
		const long long dx = static_cast<long long>(a.X) - b.X;
		const long long dy = static_cast<long long>(a.Y) - b.Y;
		const long long dz = static_cast<long long>(a.Z) - b.Z;

		return dx * dx + dy * dy + dz * dz <= static_cast<long long>(kTriggerRange) * kTriggerRange;
	}

	bool IsIncomingSpawnedMissile(AircraftClass* pMissile, AircraftClass* pAircraft)
	{
		if (!pMissile || pMissile == pAircraft || !pMissile->IsAlive || !pMissile->Type)
			return false;

		// V3 rockets and Dreadnought missiles are AircraftClass objects with
		// Spawned=yes / MissileSpawn=yes, not BulletClass objects.
		AircraftTypeClass* pMissileType = static_cast<AircraftTypeClass*>(pMissile->GetTechnoType());
		if (!pMissileType || !pMissileType->MissileSpawn)
			return false;

		AbstractClass* pMissileTarget = pMissile->Target;
		if (!pMissileTarget && pMissile->SpawnOwner && pMissile->SpawnOwner->SpawnManager)
			pMissileTarget = pMissile->SpawnOwner->SpawnManager->Target;

		if (pMissileTarget != pAircraft)
			return false;

		const CoordStruct& a = pAircraft->Location;
		const CoordStruct& b = pMissile->Location;
		const long long dx = static_cast<long long>(a.X) - b.X;
		const long long dy = static_cast<long long>(a.Y) - b.Y;
		const long long dz = static_cast<long long>(a.Z) - b.Z;

		return dx * dx + dy * dy + dz * dz <= static_cast<long long>(kTriggerRange) * kTriggerRange;
	}

	// A homing bullet follows BulletClass::Target. Re-pointing it at a cell far
	// to the side (opposite the aircraft's dodge) makes the missile chase the
	// wrong place and fly past, instead of disappearing as LoseTarget() would
	// for an air target.
	void BreakBulletLocks(AircraftClass* pAircraft, int direction)
	{
		if (!BulletClass::Array || !MapClass::Instance)
			return;

		const DirStruct facing = pAircraft->GetFacing();
		const double rad = facing.radians();
		CoordStruct decoy = pAircraft->Location;
		decoy.X += static_cast<int>(std::lround(-direction * std::sin(rad) * 6.0 * 256.0));
		decoy.Y += static_cast<int>(std::lround(-direction * std::cos(rad) * 6.0 * 256.0));

		CellClass* pDecoyCell = MapClass::Instance->TryGetCellAt(decoy);
		if (!pDecoyCell)
			pDecoyCell = MapClass::Instance->TryGetCellAt(pAircraft->Location);
		if (!pDecoyCell)
			return;

		for (int i = 0; i < BulletClass::Array->Count; ++i)
		{
			BulletClass* pBullet = BulletClass::Array->Items[i];
			if (!pBullet)
				continue;

			if (IsIncomingMissile(pBullet, pAircraft))
				pBullet->SetTarget(pDecoyCell);
		}
	}

	void TriggerEvade(AircraftClass* pAircraft, EvadeState& state)
	{
		int direction = 1;
		if (ScenarioClass::Instance)
			direction = ScenarioClass::Instance->Random.RandomRanged(0, 1) ? 1 : -1;
		else
			direction = (g_frame & 1) ? 1 : -1;

		state.active = true;
		state.startFrame = g_frame;
		state.endFrame = g_frame + kRollFrames;
		state.cooldownUntil = g_frame + kCooldownFrames;
		state.direction = direction;

		// A small sidestep perpendicular to the current heading. In this
		// engine's heading convention a direction rad has world vector
		// (cos(rad), -sin(rad)); rotating it 90 degrees gives
		// (sin(rad), cos(rad)) for the right side.
		const DirStruct facing = pAircraft->GetFacing();
		const double rad = facing.radians();
		const int dx = static_cast<int>(std::lround(direction * std::sin(rad) * kSidestep));
		const int dy = static_cast<int>(std::lround(direction * std::cos(rad) * kSidestep));

		CoordStruct shifted = pAircraft->Location;
		shifted.X += dx;
		shifted.Y += dy;
		pAircraft->SetLocation(shifted);

		BreakBulletLocks(pAircraft, direction);

		state.rollAngle = ApplyRoll(pAircraft, direction, 0);

		TechnoTypeClass* pType = pAircraft->GetTechnoType();
		const char* id = pType ? pType->get_ID() : "?";
		if (!g_reportedFirstEvade)
		{
			g_reportedFirstEvade = true;
			Karst::LogInfo(L"MissileEvade: [%hs] incoming missile -> roll %ls, sidestep %d leptons.",
				id ? id : "?", direction > 0 ? L"right" : L"left", kSidestep);
		}
		else
		{
			Karst::LogDebug(L"MissileEvade: [%hs] incoming missile -> roll %ls, sidestep %d leptons.",
				id ? id : "?", direction > 0 ? L"right" : L"left", kSidestep);
		}
	}
}

namespace Karst
{
	namespace Ext
	{
		namespace MissileEvade
		{
			void Init()
			{
				g_frame = 0;
				g_states.clear();
				g_typeEnabled.clear();
				g_reportedFirstEvade = false;
				g_loggedBulletTypes.clear();
				g_loggedMissileTypes.clear();
				g_loggedAircraftTypes.clear();
				g_loggedDrawAny = false;
				g_loggedDrawActive = false;

				Karst::LogInfo(L"MissileEvade: active for aircraft whose rules section sets MissileEvade=yes.");
			}

			void OnFrame()
			{
				++g_frame;

				if (!AircraftClass::Array)
					return;

				// Drop state for aircraft that have left the world (and may have
				// been freed). The map never holds a pointer beyond its lifetime in
				// AircraftClass::Array.
				std::unordered_set<AircraftClass*> current;
				for (int i = 0; i < AircraftClass::Array->Count; ++i)
				{
					if (AircraftClass* pAircraft = AircraftClass::Array->Items[i])
						current.insert(pAircraft);
				}

				for (auto it = g_states.begin(); it != g_states.end();)
				{
					if (current.count(it->first) == 0)
						it = g_states.erase(it);
					else
						++it;
				}

				// Find aircraft that have a hostile homing missile within range.
				std::unordered_set<AircraftClass*> threatened;
				int bulletCount = 0;
				int bulletTargetAircraft = 0;
				if (BulletClass::Array)
				{
					for (int i = 0; i < BulletClass::Array->Count; ++i)
					{
						BulletClass* pBullet = BulletClass::Array->Items[i];
						if (!pBullet || !pBullet->Target)
							continue;

						++bulletCount;

						if (pBullet->Target->WhatAmI() != AbstractType::Aircraft)
							continue;

						++bulletTargetAircraft;
						AircraftClass* pAircraft = static_cast<AircraftClass*>(pBullet->Target);
						if (!pAircraft->IsAlive || !pAircraft->IsInAir())
							continue;

						if (pBullet->Type)
						{
							const char* bid = pBullet->Type->get_ID();
							const std::string bkey = bid ? bid : "?";
							if (g_loggedBulletTypes.insert(bkey).second)
							{
								TechnoTypeClass* pAircraftType = pAircraft->GetTechnoType();
								const char* aid = pAircraftType ? pAircraftType->get_ID() : "?";
								TechnoTypeClass* pOwnerType = pBullet->Owner ? pBullet->Owner->GetTechnoType() : nullptr;
								const char* oid = pOwnerType ? pOwnerType->get_ID() : "?";
								const long long dx = static_cast<long long>(pAircraft->Location.X) - pBullet->Location.X;
								const long long dy = static_cast<long long>(pAircraft->Location.Y) - pBullet->Location.Y;
								const long long dz = static_cast<long long>(pAircraft->Location.Z) - pBullet->Location.Z;
								long long d2 = dx * dx + dy * dy + dz * dz;
								int d = 0;
								while (d2 > 0) { d2 >>= 1; ++d; }
								const bool allied = (pBullet->Owner && pBullet->Owner->Owner && pAircraft->Owner)
									? pAircraft->Owner->IsAlliedWith(pBullet->Owner->Owner) : false;
								Karst::LogInfo(L"MissileEvade[diag]: bullet [%hs] ROT=%d target=[%hs] targetTypeRaw=%p owner=[%hs] owner=%p attackerHouse=%p targetHouse=%p allied=%d approxDistShift=%d",
									bid ? bid : "?", pBullet->Type->ROT, aid ? aid : "?", pAircraft->Type,
									oid ? oid : "?",
									pBullet->Owner,
									pBullet->Owner ? pBullet->Owner->Owner : nullptr,
									pAircraft->Owner, allied ? 1 : 0, d);
							}
						}

						if (IsIncomingMissile(pBullet, pAircraft))
							threatened.insert(pAircraft);
					}
				}

				for (int i = 0; i < AircraftClass::Array->Count; ++i)
				{
					AircraftClass* pMissile = AircraftClass::Array->Items[i];
					if (!pMissile || !pMissile->IsAlive)
						continue;

					AircraftTypeClass* pMissileType = static_cast<AircraftTypeClass*>(pMissile->GetTechnoType());
					if (!pMissileType || !pMissileType->MissileSpawn)
						continue;

					AbstractClass* pMissileTarget = pMissile->Target;
					if (!pMissileTarget && pMissile->SpawnOwner && pMissile->SpawnOwner->SpawnManager)
						pMissileTarget = pMissile->SpawnOwner->SpawnManager->Target;

					if (!pMissileTarget || pMissileTarget->WhatAmI() != AbstractType::Aircraft)
						continue;

					AircraftClass* pAircraft = static_cast<AircraftClass*>(pMissileTarget);
					if (!pAircraft->IsAlive || !pAircraft->IsInAir())
						continue;

					const char* mid = pMissileType->get_ID();
					const std::string mkey = mid ? mid : "?";
					if (g_loggedMissileTypes.insert(mkey).second)
					{
						TechnoTypeClass* pAircraftType = pAircraft->GetTechnoType();
						const char* aid = pAircraftType ? pAircraftType->get_ID() : "?";
						Karst::LogInfo(L"MissileEvade[diag]: aircraft-missile [%hs] target=[%hs] owner=%p targetHouse=%p",
							mid ? mid : "?", aid ? aid : "?", pMissile->Owner, pAircraft->Owner);
					}

					if (IsIncomingSpawnedMissile(pMissile, pAircraft))
						threatened.insert(pAircraft);
				}

				if (g_frame == 120 || g_frame == 300)
				{
					Karst::LogInfo(L"MissileEvade[diag]: frame=%d aircraft=%d bullets=%d bulletTargetAircraft=%d threatened=%d states=%d",
						g_frame, AircraftClass::Array->Count, bulletCount, bulletTargetAircraft,
						static_cast<int>(threatened.size()), static_cast<int>(g_states.size()));
				}

				for (int i = 0; i < AircraftClass::Array->Count; ++i)
				{
					AircraftClass* pAircraft = AircraftClass::Array->Items[i];
					if (!pAircraft || !pAircraft->IsAlive)
						continue;

					EvadeState& state = g_states[pAircraft];

					if (state.active)
					{
						if (!pAircraft->IsInAir())
						{
							ClearRoll(pAircraft);
							state.active = false;
							state.rollAngle = 0.0f;
							continue;
						}

						if (g_frame >= state.endFrame)
						{
							ClearRoll(pAircraft);
							state.active = false;
							state.rollAngle = 0.0f;
						}
						else
						{
							state.rollAngle = ApplyRoll(pAircraft, state.direction, g_frame - state.startFrame);
						}
					}

					if (threatened.count(pAircraft) == 0)
						continue;

					if (!IsEnabledFor(pAircraft))
						continue;

					if (!state.active && g_frame >= state.cooldownUntil)
					{
						TriggerEvade(pAircraft, state);
					}
					else
					{
						// The roll cooldown must not stop a later missile from losing
						// its lock: break every new incoming bullet even while the
						// aircraft is still in cooldown or mid-roll.
						BreakBulletLocks(pAircraft, state.direction);
					}
				}
			}

			void OnDrawMatrix(void* pFlyVoid, void* pMatrixVoid, void* pKeyVoid)
			{
				if (!pFlyVoid || !pMatrixVoid)
					return;

				FlyLocomotionClass* pFly = static_cast<FlyLocomotionClass*>(pFlyVoid);
				FootClass* pLinked = pFly->LinkedTo;
				if (!pLinked || pLinked->WhatAmI() != AbstractType::Aircraft)
					return;

				AircraftClass* pAircraft = static_cast<AircraftClass*>(pLinked);
				auto found = g_states.find(pAircraft);
				const bool active = found != g_states.end() && found->second.active;
				const float roll = active ? found->second.rollAngle : 0.0f;

				if (!g_loggedDrawAny)
				{
					g_loggedDrawAny = true;
					TechnoTypeClass* pType = pAircraft->GetTechnoType();
					const char* id = pType ? pType->get_ID() : "?";
					Karst::LogInfo(L"MissileEvade[diag]: draw-matrix hook aircraft=[%hs] active=%d roll=%.3f",
						id ? id : "?", active ? 1 : 0, roll);
				}

				if (!active)
					return;

				if (std::abs(roll) > 0.001f)
				{
					// The voxel renderer reuses its cached image when the key is
					// unchanged; the angle alone would not force a redraw. Invalidate
					// the key exactly like Phobos does for a nonzero roll/pitch.
					if (pKeyVoid)
						*static_cast<int*>(pKeyVoid) = -1;

					if (!g_loggedDrawActive)
					{
						g_loggedDrawActive = true;
						TechnoTypeClass* pType = pAircraft->GetTechnoType();
						const char* id = pType ? pType->get_ID() : "?";
						Karst::LogInfo(L"MissileEvade[diag]: draw-matrix roll applied [%hs] roll=%.3f key=%p",
							id ? id : "?", roll, pKeyVoid);
					}

					// Matrix3D::RotateX (0x5AEF60). Calling it directly avoids pulling
					// in a second copy of Matrix3D.h (it is already included through
					// GameClasses.h, and the duplicate Quaternion definition would not
					// compile).
					using RotateXFn = void(__thiscall*)(void*, float);
					reinterpret_cast<RotateXFn>(0x5AEF60)(pMatrixVoid, roll);
				}
			}
		}
	}
}
