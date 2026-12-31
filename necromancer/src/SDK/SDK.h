#pragma once

#include <algorithm>
#include <atomic>
#include <cwchar>
#include <unordered_map>
#include <vector>
#include <random>

#include "TF2/IMatSystemSurface.h"
#include "TF2/cdll_int.h"
#include "TF2/icliententitylist.h"
#include "TF2/ivmodelinfo.h"
#include "TF2/ivdebugoverlay.h"
#include "TF2/clientmode_shared.h"
#include "TF2/imaterialsystem.h"
#include "TF2/ivmodelrender.h"
#include "TF2/ienginevgui.h"
#include "TF2/IPanel.h"
#include "TF2/ivrenderview.h"
#include "TF2/globalvars_base.h"
#include "TF2/icvar.h"
#include "TF2/prediction.h"
#include "TF2/igamemovement.h"
#include "TF2/netmessages.h"
#include "TF2/iinputsystem.h"
#include "TF2/iinput.h"
#include "TF2/istudiorender.h"
#include "TF2/igameevents.h"
#include "TF2/c_tf_playerresource.h"
#include "TF2/itoolentity.h"
#include "TF2/random.h"
#include "TF2/client.h"
#include "TF2/demo.h"
#include "TF2/iviewrender.h"
#include "TF2/iviewrender_beams.h"
#include "TF2/vphysics.h"
#include "TF2/renderutils.h"

#include "TF2/keyvalues.h"
#include "TF2/c_baseobject.h"
#include "TF2/imaterialvar.h"
#include "TF2/itexture.h"
#include "TF2/MD5.h"
#include "TF2/c_tf_player.h"
#include "TF2/CTFPartyClient.h"
#include "TF2/CTFGCClientSystem.h"
#include "TF2/glow_outline_effect.h"

#include "TF2/c_tf_flaregun.h"
#include "TF2/collisionproperty.h"
#include "TF2/cpredictioncopy.h"
#include "TF2/tf_gamerules.h"

#include "Helpers/Draw/Draw.h"
#include "Helpers/Entities/Entities.h"
#include "Helpers/Entities/EntityChecks.h"
#include "Helpers/Entities/EntityMotion.h"
#include "Helpers/Fonts/Fonts.h"
#include "Helpers/Input/Input.h"
#include "Helpers/AimUtils/AimUtils.h"

#include "Impl/TraceFilters/TraceFilters.h"

#include "Steam/SteamInterfaces.h"

#define PRINT(...) if (I::CVar) I::CVar->ConsoleColorPrintf({ 20, 220, 55, 255 }, __VA_ARGS__)

//MAKE_INTERFACE_SIGNATURE(int, RandomSeed, "client.dll", "C7 05 ? ? ? ? ? ? ? ? C3 8B 41", 0x2, 1);

MAKE_SIGNATURE(RandomSeed, "client.dll", "0F B6 1D ? ? ? ? 89 9D", 0x0);
MAKE_SIGNATURE(SharedRandomInt, "client.dll", "48 89 5C 24 ? 57 48 83 EC ? 8B FA 41 8B D8", 0x0);
MAKE_SIGNATURE(BInEndOfMatch, "client.dll", "48 83 EC ? 48 8B 05 ? ? ? ? 48 85 C0 74 ? 83 78 ? ? 75", 0x0);
MAKE_SIGNATURE(GetClientInterpAmount, "client.dll", "40 53 48 83 EC ? 8B 05 ? ? ? ? A8 ? 75 ? 48 8B 0D ? ? ? ? 48 8D 15", 0x0);
MAKE_SIGNATURE(LookupSequence, "client.dll", "48 89 5C 24 ? 55 48 83 EC ? 48 8B EA 48 8B D9 48 85 C9", 0x0);
MAKE_SIGNATURE(GlowObjectManager, "client.dll", "48 8D 0D ? ? ? ? 48 8B D3 E8 ? ? ? ? B0", 0x0);
MAKE_SIGNATURE(RenderGlowEffects, "client.dll", "48 89 6C 24 ? 48 89 74 24 ? 57 48 83 EC ? 48 8B E9 41 8B F8 48 8B 0D", 0x0);

namespace SDKUtils
{
	// One pass over the top-level windows of this process, nothing here waits.
	// Returns null while the game window does not exist yet (very early injection).
	inline HWND FindTeamFortressWindow()
	{
		HWND hwFound = nullptr;

		EnumWindows([](HWND hwnd, LPARAM lParam) -> BOOL
		{
			// any other process is not ours - skipped before anything is read
			DWORD dwProcessId = 0;
			GetWindowThreadProcessId(hwnd, &dwProcessId);
			if (dwProcessId != GetCurrentProcessId())
				return TRUE;

			// class names are plain window data, reading one never sends a message
			wchar_t wszClassName[64] = {};
			GetClassNameW(hwnd, wszClassName, 64);

			if (!std::wcscmp(wszClassName, L"Valve001"))
			{
				*reinterpret_cast<HWND *>(lParam) = hwnd;
				return FALSE;
			}

			// fallback for a renamed class: the title. Never GetWindowText here -
			// on a window of our own process it sends WM_GETTEXT to the thread
			// owning the window and waits for it, which deadlocks as soon as that
			// thread is inside this lookup itself. The timed send is a direct
			// call on the owning thread and gives up everywhere else
			wchar_t wszTitle[64] = {};
			DWORD_PTR dwResult = 0;
			if (SendMessageTimeoutW(hwnd, WM_GETTEXT, 64, reinterpret_cast<LPARAM>(wszTitle), SMTO_ABORTIFHUNG | SMTO_BLOCK, 20, &dwResult)
				&& !std::wcsncmp(wszTitle, L"Team Fortress 2", 15))
			{
				*reinterpret_cast<HWND *>(lParam) = hwnd;
				return FALSE;
			}

			return TRUE;
		}, reinterpret_cast<LPARAM>(&hwFound));

		return hwFound;
	}

	// The game's main window, or null until it exists. Must never wait: the
	// previous version slept in a loop until a title starting with
	// "Team Fortress 2 - " showed up, and the 2026-12-24 update renamed the
	// window to a plain "Team Fortress 2" - so every caller spun forever, the
	// first one being the frame hook on the game's main thread, which froze
	// the game on injection without a single error.
	inline HWND GetTeamFortressWindow()
	{
		static std::atomic<HWND> hwWindow = nullptr;
		HWND hwCached = hwWindow.load(std::memory_order_acquire);

		if (!hwCached || !IsWindow(hwCached))
		{
			hwCached = FindTeamFortressWindow();
			hwWindow.store(hwCached, std::memory_order_release);
		}

		return hwCached;
	}

	inline bool IsGameWindowInFocus()
	{
		const auto hwWindow = SDKUtils::GetTeamFortressWindow();
		return hwWindow && GetForegroundWindow() == hwWindow;
	}

	inline int* RandomSeed()
	{
		static auto dest = Memory::RelToAbs(Signatures::RandomSeed.Get());
		return reinterpret_cast<int*>(dest);
	}

	inline CGlowObjectManager* GetGlowObjectManager()
	{
		static auto dest = Memory::RelToAbs(Signatures::GlowObjectManager.Get());
		return reinterpret_cast<CGlowObjectManager*>(dest);
	}

	inline void GetProjectileFireSetupRebuilt(C_TFPlayer *player, Vec3 offset, const Vec3 &ang_in, Vec3 &pos_out, Vec3 &ang_out, bool pipes, Vec3 shoot_pos = {0, 0, -1})
	{
		static auto cl_flipviewmodels{ I::CVar->FindVar("cl_flipviewmodels") };

		if (!cl_flipviewmodels)
		{
			return;
		}

		if (cl_flipviewmodels->GetBool())
		{
			offset.y *= -1.0f;
		}

		Vec3 forward{}, right{}, up{};
		Math::AngleVectors(ang_in, &forward, &right, &up);

		// Sentinel value {0,0,-1} means "use player's current shoot position"
		// (a real shoot position can never have z=-1 since world z is always positive)
		if (shoot_pos.z == -1.f)
			shoot_pos = player->GetShootPos();

		pos_out = shoot_pos + (forward * offset.x) + (right * offset.y) + (up * offset.z);

		if (pipes)
		{
			ang_out = ang_in;
		}
		else
		{
			// Trace to find where the wall is (like Amalgam does)
			// This allows the projectile angle to be adjusted to avoid corners
			// Use CTraceFilterCollideable like Amalgam - traces world/props but skips player checks
			auto end_pos{ shoot_pos + (forward * 2000.0f) };

			CGameTrace trace = {};
			CTraceFilterCollideable filter = {};
			filter.pSkip = player;
			// The redirect runs with SKIP_CHECK + MASK_SOLID: world, props and
			// buildings (and enemy players - the mask carries CONTENTS_MONSTER
			// and the filter falls through to the team check) redirect the
			// flight direction, exactly like Amalgam and the server
			filter.iType = SKIP_CHECK;
			
			Ray_t ray;
			ray.Init(shoot_pos, end_pos);
			I::EngineTrace->TraceRay(ray, MASK_SOLID, &filter, &trace);
			
			if (trace.DidHit() && trace.fraction > 0.1f)
				end_pos = trace.endpos;

			Math::VectorAngles(end_pos - pos_out, ang_out);
		}
	}

	static float GetLerp()
	{
		static ConVar *cl_interp = I::CVar->FindVar("cl_interp");
		static ConVar *cl_interp_ratio = I::CVar->FindVar("cl_interp_ratio");
		static ConVar *cl_updaterate = I::CVar->FindVar("cl_updaterate");

		return (std::max)(cl_interp->GetFloat(), cl_interp_ratio->GetFloat() / cl_updaterate->GetFloat());
	}

	static Vec3 GetHitboxPosFromMatrix(C_BaseAnimating *pAnimating, int nHitbox, matrix3x4_t *pMatrix)
	{
		auto pModel = pAnimating->GetModel();

		if (!pModel)
			return {};
		
		auto pHDR = I::ModelInfoClient->GetStudiomodel(pModel);

		if (!pHDR)
			return {};

		auto pSet = pHDR->pHitboxSet(pAnimating->m_nHitboxSet());

		if (!pSet)
			return {};

		auto pBox = pSet->pHitbox(nHitbox);

		if (!pBox)
			return {};

		Vec3 vOut = {};
		Math::VectorTransform((pBox->bbmin + pBox->bbmax) * 0.5f, pMatrix[pBox->bone], vOut);
		return vOut;
	}

	static void GetHitboxInfoFromMatrix(C_BaseAnimating *pAnimating, int nHitbox, matrix3x4_t *pMatrix, Vec3 *pCenter, Vec3 *pMins, Vec3 *pMaxs)
	{
		auto pModel = pAnimating->GetModel();

		if (!pModel)
			return;

		auto pHDR = I::ModelInfoClient->GetStudiomodel(pModel);

		if (!pHDR)
			return;

		auto pSet = pHDR->pHitboxSet(pAnimating->m_nHitboxSet());

		if (!pSet)
			return;

		auto pBox = pSet->pHitbox(nHitbox);

		if (!pBox)
			return;

		if (pMins)
			*pMins = pBox->bbmin;

		if (pMaxs)
			*pMaxs = pBox->bbmax;

		if (pCenter)
			Math::VectorTransform((pBox->bbmin + pBox->bbmax) * 0.5f, pMatrix[pBox->bone], *pCenter);
	}

	inline float GetLatency()
	{
		if (auto pNet = I::EngineClient->GetNetChannelInfo())
			return pNet->GetLatency(FLOW_INCOMING) + pNet->GetLatency(FLOW_OUTGOING);

		return 0.0f;
	}

	// Get real latency without fake latency (for projectile prediction)
	// Uses GetAvgLatency which gives actual network latency, not affected by fake latency manipulation
	inline float GetRealLatency()
	{
		if (auto pNet = I::EngineClient->GetNetChannelInfo())
		{
			// GetAvgLatency returns the actual network latency (averaged over time)
			// This is NOT affected by the fake latency sequence number manipulation
			return pNet->GetAvgLatency(FLOW_INCOMING) + pNet->GetAvgLatency(FLOW_OUTGOING);
		}
		return 0.0f;
	}

	inline float GetGravity()
	{
		static ConVar *sv_gravity = I::CVar->FindVar("sv_gravity");
		return sv_gravity ? sv_gravity->GetFloat() : 0.0f;
	}

	static float RandomFloat(float min_val, float max_val)
	{
		static auto fn = reinterpret_cast<float(__cdecl *)(float, float)>(GetProcAddress(GetModuleHandleA("vstdlib.dll"), "RandomFloat"));
		return fn(min_val, max_val);
	}

	static int RandomInt(int min_val, int max_val)
	{
		static auto fn = reinterpret_cast<int(__cdecl *)(int, int)>(GetProcAddress(GetModuleHandleA("vstdlib.dll"), "RandomInt"));
		return fn(min_val, max_val);
	}

	static void RandomSeed(unsigned int seed)
	{
		static auto fn = reinterpret_cast<void(__cdecl *)(unsigned int)>(GetProcAddress(GetModuleHandleA("vstdlib.dll"), "RandomSeed"));
		fn(seed);
	}

	static int FindCmdNumWithSeed(int nCommandNumber, int nDesiredSeed)
	{
		int nCmdNum = nCommandNumber, nIter = 0;

		while (nIter++ < 1024)
		{
			int nSeed = MD5_PseudoRandom(++nCmdNum) & (std::numeric_limits<int>::max)();

			if ((nSeed & 255) == nDesiredSeed)
				return nCmdNum;
		}

		return nCommandNumber;
	}

	static int SharedRandomInt(const char *sharedname, int iMinVal, int iMaxVal, int additionalSeed)
	{
		using fn = int(__fastcall *)(const char *, int, int, int);
		return reinterpret_cast<fn>(Signatures::SharedRandomInt.Get())(sharedname, iMinVal, iMaxVal, additionalSeed);
	}

	static bool BInEndOfMatch() {
		return reinterpret_cast<bool(__cdecl *)()>(Signatures::BInEndOfMatch.Get())();
	}

	static int LookupSequence(CStudioHdr *pstudiohdr, const char *label) {
		return reinterpret_cast<int(__cdecl *)(CStudioHdr *, const char *)>(Signatures::LookupSequence.Get())(pstudiohdr, label);
	};

	static int CreateTextureFromArray(const unsigned char *rgba, int w, int h)
	{
		int nTextureIdOut = I::MatSystemSurface->CreateNewTextureID(true);
		I::MatSystemSurface->DrawSetTextureRGBAEx(nTextureIdOut, rgba, w, h, IMAGE_FORMAT_BGRA8888);
		return nTextureIdOut;
	}

	static void WalkTo(CUserCmd* pCmd, const Vec3& from, const Vec3& to, float scale)
	{
		auto delta = to - from;

		if (delta.Length() == 0.0f)
			return;

		Vec3 deltaDir{};
		Math::VectorAngles({ delta.x, delta.y, 0.0f }, deltaDir);

		const auto yaw{ DEG2RAD(deltaDir.y - pCmd->viewangles.y) };
		pCmd->forwardmove = std::cosf(yaw) * (450.0f * scale);
		pCmd->sidemove = -std::sinf(yaw) * (450.0f * scale);
	}
}

namespace G
{
	inline bool bSilentAngles = false;
	inline bool bPSilentAngles = false;
	inline bool bChoking = false;  // Amalgam: currently choking packets
	inline bool bLevelTransition = false;  // True during level change - prevents entity access
	inline int nTargetIndex = -1;
	inline float flAimbotFOV = 0.0f;
	inline bool bCanPrimaryAttack = false;
	inline bool bCanSecondaryAttack = false;
	inline bool bCanHeadshot = false;
	inline bool bReloading = false;  // Amalgam: true when reloading but have ammo and can't attack yet
	inline int Attacking = 0;  // Amalgam: 0 = not attacking, 1 = attacking this tick
	inline int Throwing = 0;  // Amalgam: 0 = not throwing, 1 = throwing, 2 = throw in progress
	inline int nOldButtons = 0;
	inline Vec3 vUserCmdAngles = {};
	inline CUserCmd* CurrentUserCmd = nullptr;
	inline CUserCmd* LastUserCmd = nullptr;  // Amalgam: previous tick's user cmd
	inline CUserCmd OriginalCmd = {};  // Amalgam: unmodified user cmd for this tick
	inline float Lerp = 0.015f;

	// Smooth aimbot view angles - used to restore view when AA is active
	inline Vec3 vSmoothAimAngles = {};
	inline bool bUseSmoothAimAngles = false;
	
	// True original angles before ANY modification (aimbot, anti-aim, anti-cheat, etc.)
	// Used to restore view after silent aim - AntiCheatCompat should NOT affect this
	inline Vec3 vTrueOriginalAngles = {};
	inline bool bHasTrueOriginalAngles = false;

	struct VelFixRecord_t
	{
		Vec3 m_vecOrigin = {};
		int m_fFlags = 0;
		float m_flSimulationTime = 0.0f;
		bool m_bActive = false;
	};

	static constexpr int MAX_VELFIX_SLOTS = ABSOLUTE_PLAYER_LIMIT + 1;
	inline VelFixRecord_t mapVelFixRecords[MAX_VELFIX_SLOTS] = {};

	inline bool bFiring = false;
	inline bool bAutoScopeWaitActive = false;  // AutoScope wait-after-shot: aimbot should not fire
	inline int nTargetIndexEarly = 0;
	inline int nTicksSinceCanFire = 0;

	inline bool bUpdatingAnims = false;
	inline bool bSimulatingProjectile = false;

	inline bool bStartedFakeTaunt = false;
	inline float flFakeTauntStartYaw = 0.0f;

	// Neckbreaker: flip viewmodels for this shot
	inline bool bNeckbreakerFlip = false;

	// Rejoin on kick - retry immediately after being kicked
	inline bool bRejoinOnKickPending = false;

	// ============================================
	// Amalgam-style path storage for visualization
	// ============================================

	// Path drawing styles
	namespace PathStyle {
		enum {
			Off = 0,
			Line = 1,
			Separators = 2,
			Spaced = 3,
			Arrows = 4,
			Boxes = 5
		};
	}

	// Structure for storing drawable paths
	struct DrawPath_t
	{
		std::vector<Vec3> m_vPath = {};
		float m_flTime = 0.f;           // Time when path expires (or negative for tick-based)
		Color_t m_tColor = { 255, 255, 255, 255 };
		int m_iStyle = PathStyle::Line;
		bool m_bZBuffer = false;        // Whether to use depth testing
	};

	// Structure for storing drawable lines
	struct DrawLine_t
	{
		Vec3 m_vStart = {};
		Vec3 m_vEnd = {};
		float m_flTime = 0.f;
		Color_t m_tColor = { 255, 255, 255, 255 };
		bool m_bZBuffer = false;
	};

	// Structure for storing drawable boxes
	struct DrawBox_t
	{
		Vec3 m_vOrigin = {};
		Vec3 m_vMins = {};
		Vec3 m_vMaxs = {};
		Vec3 m_vAngles = {};
		float m_flTime = 0.f;
		Color_t m_tColorEdge = { 255, 255, 255, 255 };
		Color_t m_tColorFace = { 255, 255, 255, 50 };
		bool m_bZBuffer = false;
	};

	// Global storage for paths/lines/boxes to be rendered
	inline std::vector<DrawPath_t> PathStorage = {};
	inline std::vector<DrawLine_t> LineStorage = {};
	inline std::vector<DrawBox_t> BoxStorage = {};

	// Helper to clear all visual storage
	inline void ClearVisualStorage()
	{
		PathStorage.clear();
		LineStorage.clear();
		BoxStorage.clear();
	}

	// Helper to update timed paths (call from CL_Move or similar)
	inline void UpdatePathStorage()
	{
		// Remove expired paths
		PathStorage.erase(
			std::remove_if(PathStorage.begin(), PathStorage.end(),
				[](const DrawPath_t& path) {
					if (path.m_flTime < 0.f)
						return false; // Tick-based, handled elsewhere
					return path.m_flTime < I::GlobalVars->curtime;
				}),
			PathStorage.end()
		);

		LineStorage.erase(
			std::remove_if(LineStorage.begin(), LineStorage.end(),
				[](const DrawLine_t& line) {
					return line.m_flTime < I::GlobalVars->curtime;
				}),
			LineStorage.end()
		);

		BoxStorage.erase(
			std::remove_if(BoxStorage.begin(), BoxStorage.end(),
				[](const DrawBox_t& box) {
					return box.m_flTime < I::GlobalVars->curtime;
				}),
			BoxStorage.end()
		);
	}
}

namespace SDKUtils
{
	inline void Trace(const Vec3& start, const Vec3& end, int mask, ITraceFilter* filter, CGameTrace* trace)
	{
		Ray_t ray;
		ray.Init(start, end);
		I::EngineTrace->TraceRay(ray, mask, filter, trace);
	}

	inline void TraceHull(const Vec3& start, const Vec3& end, const Vec3& mins, const Vec3& maxs, int mask, ITraceFilter* filter, CGameTrace* trace)
	{
		Ray_t ray;
		ray.Init(start, end, mins, maxs);
		I::EngineTrace->TraceRay(ray, mask, filter, trace);
	}

	inline bool VisPosWorld(C_BaseEntity* pSkip, C_BaseEntity* pTarget, const Vec3& from, const Vec3& to, int mask)
	{
		CGameTrace trace;
		CTraceFilterWorldOnly filter;

		Ray_t ray;
		ray.Init(from, to);
		I::EngineTrace->TraceRay(ray, mask, &filter, &trace);

		return trace.fraction >= 1.0f || trace.m_pEnt == pTarget;
	}

	inline float StdRandomFloat(float min = 0.f, float max = 1.f)
	{
		static std::random_device rd;
		static std::mt19937 gen(rd());
		std::uniform_real_distribution<float> dis(min, max);
		return dis(gen);
	}

	inline int StdRandomInt(int min, int max)
	{
		static std::random_device rd;
		static std::mt19937 gen(rd());
		std::uniform_int_distribution<int> dis(min, max);
		return dis(gen);
	}

	inline bool StdRandomBool()
	{
		return StdRandomInt(0, 1) != 0;
	}

	inline int SeedFileLineHash(int nSeed, const char* szFile, int nLine)
	{
		unsigned int uCRC = 0xFFFFFFFFu;
		auto fProcessByte = [&](unsigned char uByte)
		{
			uCRC ^= uByte;
			for (int i = 0; i < 8; ++i)
				uCRC = (uCRC >> 1) ^ (0xEDB88320u & (0u - (uCRC & 1u)));
		};
		auto fProcess = [&](const void* pBuffer, int iLength)
		{
			const unsigned char* pb = static_cast<const unsigned char*>(pBuffer);
			for (int i = 0; i < iLength; ++i)
				fProcessByte(pb[i]);
		};
		fProcess(&nSeed, sizeof(int));
		fProcess(&nLine, sizeof(int));
		for (const char* p = szFile; *p; ++p)
			fProcessByte(static_cast<unsigned char>(*p));
		return static_cast<int>(uCRC ^ 0xFFFFFFFFu);
	}

	inline bool CanHeadshot(C_TFProjectile_Arrow* pArrow)
	{
		if (!pArrow)
			return false;
		return pArrow->m_iProjectileType() != TF_PROJECTILE_BUILDING_REPAIR_BOLT;
	}

	inline int IsAttacking(C_TFPlayer* pLocal, C_TFWeaponBase* pWeapon, CUserCmd* pCmd, bool bTickBase = false)
	{
		if (!pLocal || !pWeapon || pCmd->weaponselect)
			return 0;

		int iTickBase = bTickBase ? I::GlobalVars->tickcount : pLocal->m_nTickBase();
		float flTickBase = bTickBase ? I::GlobalVars->curtime : TICKS_TO_TIME(iTickBase);

		if (pWeapon->GetSlot() == WEAPON_SLOT_MELEE)
		{
			switch (pWeapon->GetWeaponID())
			{
			case TF_WEAPON_KNIFE:
				return G::bCanPrimaryAttack && (pCmd->buttons & IN_ATTACK) ? 1 : 0;

			case TF_WEAPON_BAT_WOOD:
			case TF_WEAPON_BAT_GIFTWRAP:
			{
				static int iThrowTick = -5;
				{
					static int iLastTickBase = iTickBase;
					if (iTickBase != iLastTickBase)
						iThrowTick = std::max(iThrowTick - 1, -5);
					iLastTickBase = iTickBase;
				}

				if (G::bCanPrimaryAttack && pWeapon->HasPrimaryAmmoForShot() && (pCmd->buttons & IN_ATTACK2) && iThrowTick == -5)
					iThrowTick = 12;
				if (iThrowTick > -5)
					G::Throwing = G::bCanSecondaryAttack = true;
				if (iThrowTick > 1)
					G::Throwing = 2;
				if (iThrowTick == 1)
					return 1;
			}
			}

			return TIME_TO_TICKS(pWeapon->m_flSmackTime()) == iTickBase - 1 ? 1 : 0;
		}

		switch (pWeapon->GetWeaponID())
		{
		case TF_WEAPON_COMPOUND_BOW:
			return !(pCmd->buttons & IN_ATTACK) && pWeapon->As<C_TFPipebombLauncher>()->m_flChargeBeginTime() > 0.f;

		case TF_WEAPON_PIPEBOMBLAUNCHER:
		{
			float flCharge = pWeapon->As<C_TFPipebombLauncher>()->m_flChargeBeginTime() > 0.f
				? flTickBase - pWeapon->As<C_TFPipebombLauncher>()->m_flChargeBeginTime() : 0.f;
			const float flAmount = Math::RemapVal(flCharge, 0.f, SDKUtils::AttribHookValue(4.f, "stickybomb_charge_rate", pWeapon), 0.f, 1.f);
			return (!(pCmd->buttons & IN_ATTACK) && flAmount > 0.f) || flAmount >= 1.f;
		}

		case TF_WEAPON_CANNON:
		{
			float flMortar = SDKUtils::AttribHookValue(0.f, "grenade_launcher_mortar_mode", pWeapon);
			if (!flMortar)
				return G::bCanPrimaryAttack && (pCmd->buttons & IN_ATTACK) ? 1 : (G::bReloading && (pCmd->buttons & IN_ATTACK) ? 2 : 0);

			float flCharge = pWeapon->As<C_TFGrenadeLauncher>()->m_flDetonateTime() > 0.f
				? flMortar - (pWeapon->As<C_TFGrenadeLauncher>()->m_flDetonateTime() - flTickBase) : 0.f;
			const float flAmount = Math::RemapVal(flCharge, 0.f, flMortar, 0.f, 1.f);
			return (!(pCmd->buttons & IN_ATTACK) && flAmount > 0.f) || flAmount >= 1.f;
		}

		case TF_WEAPON_MINIGUN:
		{
			switch (pWeapon->As<C_TFMinigun>()->m_iWeaponState())
			{
			case AC_STATE_FIRING:
			case AC_STATE_SPINNING:
				if (pWeapon->HasPrimaryAmmoForShot())
					return G::bCanPrimaryAttack && (pCmd->buttons & IN_ATTACK) ? 1 : (G::bReloading && (pCmd->buttons & IN_ATTACK) ? 2 : 0);
			}
			return 0;
		}

		default:
			if (pCmd->buttons & IN_ATTACK)
				return G::bCanPrimaryAttack ? 1 : (G::bReloading ? 2 : 0);
			return 0;
		}
	}

	inline void FixMovement(CUserCmd* pCmd, const Vec3& vTargetAngles)
	{
		Vec3 vMove = { pCmd->forwardmove, pCmd->sidemove, pCmd->upmove };
		Vec3 vMoveAng = {};
		Math::VectorAngles(vMove, vMoveAng);

		float flSpeed = vMove.Length();
		float flYaw = DEG2RAD(vTargetAngles.y - pCmd->viewangles.y + vMoveAng.y);

		pCmd->forwardmove = cosf(flYaw) * flSpeed;
		pCmd->sidemove = sinf(flYaw) * flSpeed;
	}

	inline void FixMovement(CUserCmd* pCmd, const Vec3& vOldAngles, const Vec3& vNewAngles)
	{
		Vec3 vMove = { pCmd->forwardmove, pCmd->sidemove, pCmd->upmove };
		Vec3 vMoveAng = {};
		Math::VectorAngles(vMove, vMoveAng);

		float flSpeed = vMove.Length();
		float flYaw = DEG2RAD(vNewAngles.y - vOldAngles.y + vMoveAng.y);

		pCmd->forwardmove = cosf(flYaw) * flSpeed;
		pCmd->sidemove = sinf(flYaw) * flSpeed;
	}

	inline float MaxSpeed(C_TFPlayer* pPlayer, bool bIgnoreCrouch = false, bool bIgnoreSpecialAbility = false)
	{
		if (!pPlayer)
			return 0.f;

		float flSpeed = pPlayer->TeamFortress_CalculateMaxSpeed(bIgnoreSpecialAbility);

		if (pPlayer->InCond(TF_COND_SPEED_BOOST) || pPlayer->InCond(TF_COND_HALLOWEEN_SPEED_BOOST))
			flSpeed *= 1.35f;

		if (!bIgnoreCrouch && pPlayer->m_bDucked() && IsOnGround(pPlayer))
			flSpeed /= 3.f;

		return flSpeed;
	}

	inline Vec3 GetPredictedShootPos(C_TFPlayer* pPlayer, const CUserCmd* pCmd = nullptr)
	{
		if (!pPlayer)
			return {};

		Vec3 vShootPos = pPlayer->GetShootPos();

		const CUserCmd* cmd = pCmd ? pCmd : G::CurrentUserCmd;
		if (cmd)
		{
			const bool bCurrentlyDucking = (pPlayer->m_fFlags() & FL_DUCKING) != 0;
			const bool bWantsToDuck = (cmd->buttons & IN_DUCK) != 0;
			const bool bOnGround = (pPlayer->m_fFlags() & FL_ONGROUND) != 0;

			if (bWantsToDuck && !bCurrentlyDucking && !bOnGround)
			{
				const float flScale = pPlayer->m_flModelScale();
				const float flCurrentViewZ = pPlayer->m_vecViewOffset().z;
				vShootPos.z += (20.0f * flScale + 45.0f * flScale) - flCurrentViewZ;
			}
		}

		return vShootPos;
	}

	inline void GetProjectileFireSetup(C_TFPlayer* pPlayer, const Vec3& vAngles, const Vec3& vOffset, Vec3& vPosOut, Vec3& vAngOut, bool bPipes = false, bool bQuick = false, bool bAllowFlip = true)
	{
		const Vec3 vShootPos = GetPredictedShootPos(pPlayer);
		SDKUtils::GetProjectileFireSetupRebuilt(pPlayer, vOffset, vAngles, vPosOut, vAngOut, bPipes, vShootPos);
	}
}

namespace Shifting
{
	inline int nAvailableTicks = 0;
	inline bool bRecharging = false;
	inline bool bShifting = false;
	inline bool bRapidFireWantShift = false;
	inline bool bStickyDTWantShift = false;   // Sticky DT wants to shift (uses all available ticks)
	inline bool bFastRevWantShift = false;   // Fast Rev wants to shift (the rev's wind-up command anchored into the batch)
	inline int nStickyDTTicksToUse = 0;       // How many ticks to use for sticky DT (set by RapidFire)
	inline int nStickyRechargeTarget = 0;     // When > 0, stop recharging at this count instead of global max
	inline bool bShiftingWarp = false;
	inline float flLastWarp = 0.f;
	inline int nCurrentShiftTick = 0;        // Current tick index during rapid fire shift (0-indexed)
	inline int nTotalShiftTicks = 0;         // Total ticks being shifted
	inline bool bTickbaseFixRecorded = false;
	inline int nShiftCooldownTicks = 0;

	// Saved command state (from Amalgam)
	inline CUserCmd SavedCmd = {};
	inline bool bSavedAngles = false;
	inline bool bHasSavedCmd = false;

	// Shift start tracking for anti-warp (from Amalgam)
	inline Vec3 vShiftStartPos = {};
	inline bool bStartedOnGround = false;

	// Target tracking for rapid fire aimbot
	inline int nRapidFireTargetIndex = -1;
	inline float flRapidFireSimTime = 0.0f;

	// Server process budget — just sv_maxusrcmdprocessticks minus reserved ticks.
	// No deficit tracking, no tick-ahead tracking, no latency prediction.
	// That stuff was causing more harm than good by artificially limiting DT.
	inline int nMaxUsrCmdProcessTicks = 24;   // sv_maxusrcmdprocessticks (cached)
	inline int nServerBudgetEstimate = 24;

	inline int GetServerProcessBudget(int nReservedTicks = 0)
	{
		// Cache sv_maxusrcmdprocessticks
		static auto sv_maxusrcmdprocessticks = I::CVar->FindVar("sv_maxusrcmdprocessticks");
		if (sv_maxusrcmdprocessticks)
			nMaxUsrCmdProcessTicks = sv_maxusrcmdprocessticks->GetInt();

		const int nServerMax = std::clamp(nServerBudgetEstimate, 0, (std::max)(nMaxUsrCmdProcessTicks, 1));
		return std::clamp(nServerMax - (std::max)(nReservedTicks, 0), 0, nServerMax);
	}

	inline int GetProcessableTicks(int nReservedTicks = 0)
	{
		return std::clamp(nAvailableTicks, 0, GetServerProcessBudget(nReservedTicks));
	}

	inline void Reset()
	{
		nAvailableTicks = 0;
		bRecharging = false;
		bShifting = false;
		bRapidFireWantShift = false;
		bShiftingWarp = false;
		nCurrentShiftTick = 0;
		nTotalShiftTicks = 0;
		bTickbaseFixRecorded = false;
		nShiftCooldownTicks = 0;
		nServerBudgetEstimate = 24;
		// Reset saved command state
		bHasSavedCmd = false;
		bSavedAngles = false;
		// Reset shift start tracking
		bStartedOnGround = false;
		// Reset rapid fire target tracking
		nRapidFireTargetIndex = -1;
		flRapidFireSimTime = 0.0f;
	}
}

#define GET_ENT_FROM_USER_ID(userid) I::ClientEntityList->GetClientEntity(I::EngineClient->GetPlayerForUserID(userid))

struct ShaderStencilState_t
{
	bool m_bEnable = false;
	StencilOperation_t m_FailOp = {};
	StencilOperation_t m_ZFailOp = {};
	StencilOperation_t m_PassOp = {};
	StencilComparisonFunction_t m_CompareFunc = {};
	int m_nReferenceValue = 0;
	uint32 m_nTestMask = 0;
	uint32 m_nWriteMask = 0;

	ShaderStencilState_t()
	{
		m_bEnable = false;
		m_PassOp = m_FailOp = m_ZFailOp = STENCILOPERATION_KEEP;
		m_CompareFunc = STENCILCOMPARISONFUNCTION_ALWAYS;
		m_nReferenceValue = 0;
		m_nTestMask = m_nWriteMask = 0xFFFFFFFF;
	}

	void SetStencilState(IMatRenderContext *pRenderContext)
	{
		pRenderContext->SetStencilEnable(m_bEnable);
		pRenderContext->SetStencilFailOperation(m_FailOp);
		pRenderContext->SetStencilZFailOperation(m_ZFailOp);
		pRenderContext->SetStencilPassOperation(m_PassOp);
		pRenderContext->SetStencilCompareFunction(m_CompareFunc);
		pRenderContext->SetStencilReferenceValue(m_nReferenceValue);
		pRenderContext->SetStencilTestMask(m_nTestMask);
		pRenderContext->SetStencilWriteMask(m_nWriteMask);
	}
};

inline float GetClientInterpAmount()
{
	return reinterpret_cast<float(__cdecl *)()>(Signatures::GetClientInterpAmount.Get())();
}

inline double Plat_FloatTime()
{
	static auto fn{ reinterpret_cast<double(__cdecl *)()>(GetProcAddress(GetModuleHandleA("tier0.dll"), "Plat_FloatTime")) };

	return fn();
}