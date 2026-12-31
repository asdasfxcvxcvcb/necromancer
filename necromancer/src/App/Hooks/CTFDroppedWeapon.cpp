#include "../../SDK/SDK.h"

#include "../Features/CFG.h"
#include "../Features/CustomModels/CustomWeaponModels.h"

MAKE_SIGNATURE(CTFDroppedWeapon_OnDataChanged, "client.dll", "40 55 53 41 57 48 8D 6C 24", 0x0);
MAKE_SIGNATURE(CTFDroppedWeapon_ClientThink, "client.dll", "48 89 5C 24 ? 48 89 6C 24 ? 56 57 41 56 48 83 EC ? 4C 89 7C 24", 0x0);
MAKE_SIGNATURE(CTFDroppedWeapon_OnInternalDrawModel, "client.dll", "40 55 56 57 48 8D 6C 24 ? 48 81 EC ? ? ? ? 48 8B F2", 0x0);

MAKE_HOOK(CTFDroppedWeapon_OnDataChanged, Signatures::CTFDroppedWeapon_OnDataChanged.Get(), void, __fastcall,
	void* ecx, DataUpdateType_t updateType)
{
	if (CFG::Visuals_Disable_Dropped_Weapons)
		return;

	CALL_ORIGINAL(ecx, updateType);

	// a drop that has just come into being never passes the SetModelByIndex
	// hook (the game puts a new entity's model on by the pointer, in
	// C_BaseAnimating::OnDataChanged, and switches nothing afterwards), so
	// the custom weapon models feature is told about it here. It only notes
	// the drop: whose it is - the local player's own death drop or anyone
	// else's - is decided by the feature's tick pump, outside the network
	// code this runs in, and the copy goes on there.
	// OnDataChanged is an IClientNetworkable method: ecx is that interface
	// inside the entity, two pointers above the entity pointer every netvar
	// is measured from (the function itself addresses the entity as
	// this - 0x10 throughout)
	if (updateType == DATA_UPDATE_CREATED)
		F::CustomWeaponModels->OnDroppedWeaponCreated(reinterpret_cast<C_BaseEntity *>(reinterpret_cast<uintptr_t>(ecx) - 2 * sizeof(uintptr_t)));
}

MAKE_HOOK(CTFDroppedWeapon_ClientThink, Signatures::CTFDroppedWeapon_ClientThink.Get(), void, __fastcall,
	void* ecx)
{
	if (CFG::Visuals_Disable_Dropped_Weapons)
		return;

	CALL_ORIGINAL(ecx);
}

MAKE_HOOK(CTFDroppedWeapon_OnInternalDrawModel, Signatures::CTFDroppedWeapon_OnInternalDrawModel.Get(), bool, __fastcall,
	void* ecx, void* pInfo)
{
	if (CFG::Visuals_Disable_Dropped_Weapons)
		return false;

	return CALL_ORIGINAL(ecx, pInfo);
}
