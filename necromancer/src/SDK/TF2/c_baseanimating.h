#pragma once
#include "c_baseentity.h"
#include "ivmodelinfo.h"
#include "globalvars_base.h"
#include "studio.h"

MAKE_SIGNATURE(CBaseAnimating_FrameAdvance, "client.dll", "48 89 5C 24 ? 48 89 6C 24 ? 57 48 81 EC ? ? ? ? 44 0F 29 54 24", 0x0);
MAKE_SIGNATURE(CBaseAnimating_GetBonePosition, "client.dll", "48 89 5C 24 ? 48 89 6C 24 ? 48 89 74 24 ? 57 48 83 EC ? 8B DA 49 8B F1", 0x0);
MAKE_SIGNATURE(CBaseAnimating_SequenceDuration, "client.dll", "48 89 5C 24 ? 57 48 83 EC ? 80 B9 ? ? ? ? ? 48 8B D9 8B B9", 0x0);
MAKE_SIGNATURE(CBaseAnimating_SetModelByIndex, "client.dll", "48 89 5C 24 ? 57 48 83 EC ? 66 89 91 CC 00 00 00 48 8B D9", 0x0);
// CTFPlayerModelPanel::SetModelInt - the 3D class panel's own model switch (it
// keeps an MDLCache handle in its render data instead of being an entity)
MAKE_SIGNATURE(CTFPlayerModelPanel_SetModelInt, "client.dll", "48 89 5C 24 18 55 41 56 41 57 48 81 EC 10 01 00 00 48 8B 1D ? ? ? ? 4C 8B F1 48 8B CB 4D 8B F8 0F B7 EA 48 8B 03 FF 90 C8 00 00 00 48 8B 0D ? ? ? ? 0F B7 D5 48 8B 01 FF 50 50 48 85 C0", 0x0);
// CTFPlayerModelPanel::SetToPlayerClass(int iClass, bool bForce, const char
// *pszModelOverride) - the panel's COMPLETE class switch: it looks the class
// model up by name, runs it through SetModelInt (where the hook remaps it) and
// then rebuilds every piece of per-class panel state around that model - pose
// parameters, the render angles, the sequence setup and the hwm variant. A
// bare SetModelInt leaves all of that stale for the model the panel had
// before, which is what blanked the panel (and T-posed it on restore)
MAKE_SIGNATURE(CTFPlayerModelPanel_SetToPlayerClass, "client.dll", "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 44 8B F2 48 8B F9 49 8B D1 48 81 C1 18 14 00 00", 0x0);
// CTFPlayerModelPanel::SetRenderType(int iType) - the second half of every
// class switch the game runs: each owner of a class panel follows its
// SetToPlayerClass with this, passing the type it wants (the HUD and the class
// menu pass the local player's team: 3 on BLU, 2 on RED). SetToPlayerClass on
// its own leaves the panel on type 2 - red skin - while this one stores the
// type and re-derives the body skin and every attached model's skin from it
// (blue is anything but 2). The two sit in one gap of the padding before
// SetToPlayerClass, so the pattern spans both: if a game update ever moves
// them apart it stops resolving instead of landing on a neighbour
MAKE_SIGNATURE(CTFPlayerModelPanel_SetRenderType, "client.dll", "89 91 28 0F 00 00 E9 ? ? ? ? CC CC CC CC CC 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20", 0x0);
// CTFPlayerModelPanel::OnThink - the panel's per-frame vgui think (Panel::Think
// calls it every frame while the panel is visible). The per-frame sight the
// HUD pump needs: the class-update path is a change detector and never re-runs
// SetModelInt after the panel's first model switch, so a panel set up before
// the injection is only ever seen through here
MAKE_SIGNATURE(CTFPlayerModelPanel_OnThink, "client.dll", "40 53 48 83 EC 40 48 8B D9 E8 ? ? ? ? 80 BB 7E 0E 00 00 00 0F 85 ? ? ? ? 80 BB 7C 0E 00 00 00 0F 84", 0x0);
// CTFPlayerModelPanel::AttachItemModel(const char *pszModelName, CEconItemView
// *pItemView) - the one function every item model a class panel holds goes
// through: the weapon the HUD's 3D class panel shows, a hat on a loadout
// panel. It resolves the model NAME through modelinfo GetModelIndex and
// either registers a load callback for the model (which adds it to the
// panel's attached-model list, an MDLCACHE handle each) or, for a name the
// precache does not know, finds the handle itself. A client-side dynamic
// model's path resolves to its registered index here - GetModelIndex falls
// through to GetModelClientSideIndex, the same lookup RegisterDynamicModel
// answers for a known name, and the branch the panel itself takes for its
// "vanilla" items - so a private copy's path can be handed in instead of the
// stock one and the game attaches it natively, reference counting included
MAKE_SIGNATURE(CTFPlayerModelPanel_AttachItemModel, "client.dll", "48 89 5C 24 10 56 57 41 56 48 83 EC 20 48 8B F1 4D 8B F0 49 8B C8 48 8B DA E8 ? ? ? ? 48 8B C8 4C 8B 08 41 FF 51 50 48 8B 0D ? ? ? ? 48 8B D3 84 C0 48 8B 01 74 0B", 0x0);
// CTFPlayerModelPanel::SetItem(CEconItemView *pItemView) - the panel's whole
// "hold this item" switch: the class switch, the attached models cleared and
// the item's model attached afresh (through the hook above). What the HUD's
// own next_weapon command runs on the 3D class panel - followed by
// SetRenderType with the panel's stored type - and what the self-only weapon
// models re-run there when a copy finished streaming after the game's one
// attach
MAKE_SIGNATURE(CTFPlayerModelPanel_SetItem, "client.dll", "40 55 53 56 57 41 55 41 56 41 57 48 8D 6C 24 D9 48 81 EC B0 00 00 00 45 33 F6 48 8B F1 44 89 B1 24 0F 00 00 4C 8B EA 48 8B 89 50 0F 00 00 48 85 C9 74 09", 0x0);

class C_BaseAnimating : public C_BaseEntity
{
public:
	NETVAR(m_nSequence, int, "CBaseAnimating", "m_nSequence");
	NETVAR(m_nForceBone, int, "CBaseAnimating", "m_nForceBone");
	NETVAR(m_vecForce, Vec3, "CBaseAnimating", "m_vecForce");
	NETVAR(m_nSkin, int, "CBaseAnimating", "m_nSkin");
	NETVAR(m_nBody, int, "CBaseAnimating", "m_nBody");
	NETVAR(m_nHitboxSet, int, "CBaseAnimating", "m_nHitboxSet");
	NETVAR(m_flModelScale, float, "CBaseAnimating", "m_flModelScale");
	NETVAR(m_flModelWidthScale, float, "CBaseAnimating", "m_flModelWidthScale");
	NETVAR(m_flPlaybackRate, float, "CBaseAnimating", "m_flPlaybackRate");
	NETVAR(m_flEncodedController, void *, "CBaseAnimating", "m_flEncodedController");
	NETVAR(m_bClientSideAnimation, bool, "CBaseAnimating", "m_bClientSideAnimation");
	NETVAR(m_bClientSideFrameReset, bool, "CBaseAnimating", "m_bClientSideFrameReset");
	NETVAR(m_nNewSequenceParity, int, "CBaseAnimating", "m_nNewSequenceParity");
	NETVAR(m_nResetEventsParity, int, "CBaseAnimating", "m_nResetEventsParity");
	NETVAR(m_nMuzzleFlashParity, int, "CBaseAnimating", "m_nMuzzleFlashParity");
	NETVAR(m_hLightingOrigin, EHANDLE, "CBaseAnimating", "m_hLightingOrigin");
	NETVAR(m_hLightingOriginRelative, EHANDLE, "CBaseAnimating", "m_hLightingOriginRelative");
	NETVAR(m_flCycle, float, "CBaseAnimating", "m_flCycle");
	NETVAR(m_fadeMinDist, float, "CBaseAnimating", "m_fadeMinDist");
	NETVAR(m_fadeMaxDist, float, "CBaseAnimating", "m_fadeMaxDist");
	NETVAR(m_flFadeScale, float, "CBaseAnimating", "m_flFadeScale");

	int GetHitboxGroup(int nHitbox)
	{
		auto pModel = GetModel();

		if (!pModel)
			return -1;

		auto pHDR = I::ModelInfoClient->GetStudiomodel(pModel);

		if (!pHDR)
			return -1;

		auto pSet = pHDR->pHitboxSet(m_nHitboxSet());

		if (!pSet)
			return -1;

		auto pBox = pSet->pHitbox(nHitbox);

		if (!pBox)
			return -1;

		return pBox->group;
	}

	int GetNumOfHitboxes()
	{
		auto pModel = GetModel();

		if (!pModel)
			return 0;

		auto pHDR = I::ModelInfoClient->GetStudiomodel(pModel);

		if (!pHDR)
			return 0;

		auto pSet = pHDR->pHitboxSet(m_nHitboxSet());

		if (!pSet)
			return 0;

		return pSet->numhitboxes;
	}

	Vec3 GetHitboxPos(int nHitbox)
	{
		auto pModel = GetModel();

		if (!pModel)
			return {};

		auto pHDR = I::ModelInfoClient->GetStudiomodel(pModel);

		if (!pHDR)
			return {};

		auto pSet = pHDR->pHitboxSet(m_nHitboxSet());

		if (!pSet)
			return {};

		auto pBox = pSet->pHitbox(nHitbox);

		if (!pBox)
			return {};

		matrix3x4_t BoneMatrix[128] = {};

		if (!SetupBones(BoneMatrix, 128, BONE_USED_BY_ANYTHING, I::GlobalVars->curtime))
			return {};

		Vec3 vOut = {};
		Math::VectorTransform((pBox->bbmin + pBox->bbmax) * 0.5f, BoneMatrix[pBox->bone], vOut);
		return vOut;
	}

	void GetHitboxInfo(int nHitbox, Vec3 *pCenter, Vec3 *pMins, Vec3 *pMaxs, matrix3x4_t *pMatrix)
	{
		auto pModel = GetModel();

		if (!pModel)
			return;

		auto pHDR = I::ModelInfoClient->GetStudiomodel(pModel);

		if (!pHDR)
			return;

		auto pSet = pHDR->pHitboxSet(m_nHitboxSet());

		if (!pSet)
			return;

		auto pBox = pSet->pHitbox(nHitbox);

		if (!pBox)
			return;

		matrix3x4_t BoneMatrix[128] = {};

		if (!SetupBones(BoneMatrix, 128, BONE_USED_BY_ANYTHING, I::GlobalVars->curtime))
			return;

		if (pMins)
			*pMins = pBox->bbmin;

		if (pMaxs)
			*pMaxs = pBox->bbmax;

		if (pCenter)
			Math::VectorTransform((pBox->bbmin + pBox->bbmax) * 0.5f, BoneMatrix[pBox->bone], *pCenter);

		if (pMatrix)
			memcpy(*pMatrix, BoneMatrix[pBox->bone], sizeof(matrix3x4_t));
	}

	std::array<float, 24> &m_flPoseParameter() {
		static int nOffset = NetVars::GetNetVar("CBaseAnimating", "m_flPoseParameter");
		return *reinterpret_cast<std::array<float, 24>*>(reinterpret_cast<std::uintptr_t>(this) + nOffset);
	}

	CUtlVector<matrix3x4_t> *GetCachedBoneData() {
		static int nOffset = NetVars::GetNetVar("CBaseAnimating", "m_hLightingOrigin") - 88;
		return reinterpret_cast<CUtlVector<matrix3x4_t> *>(reinterpret_cast<std::uintptr_t>(this) + nOffset);
	}

	CStudioHdr *GetModelPtr() {
		static int nOffset = NetVars::GetNetVar("CBaseAnimating", "m_nMuzzleFlashParity") + 16;
		return *reinterpret_cast<CStudioHdr **>(reinterpret_cast<std::uintptr_t>(this) + nOffset);
	}

	float FrameAdvance(float flInterval) {
		return reinterpret_cast<float(__fastcall *)(void *, float)>(Signatures::CBaseAnimating_FrameAdvance.Get())(this, flInterval);
	}

	void GetBonePosition(int iBone, Vector &origin, QAngle &angles) {
		reinterpret_cast<void(__fastcall *)(void *, int, Vector &, QAngle &)>(Signatures::CBaseAnimating_GetBonePosition.Get())(this, iBone, origin, angles);
	}

	float SequenceDuration(int iSequence) {
		int iOriginalSequence = m_nSequence();
		m_nSequence() = iSequence;
		float flReturn = Signatures::CBaseAnimating_SequenceDuration.Call<float>(this);
		m_nSequence() = iOriginalSequence;
		return flReturn;
	}
};

class C_BaseAnimatingOverlay : public C_BaseAnimating
{
public:

};

class C_CurrencyPack : public C_BaseAnimating
{
public:
	NETVAR(m_bDistributed, bool, "CCurrencyPack", "m_bDistributed");
};