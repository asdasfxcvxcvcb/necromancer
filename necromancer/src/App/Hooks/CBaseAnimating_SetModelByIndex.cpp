#include "../../SDK/SDK.h"

#include "../Features/CustomModels/CustomModels.h"
#include "../Features/CustomModels/CustomWeaponModels.h"

// C_BaseAnimating::SetModelByIndex( int nIndex ) - non-virtual, and the single
// choke point every client-side model switch goes through (it writes the 16-bit
// m_nModelIndex and runs OnModelChanged + InitModelEffects when the model
// pointer really changed). The signature lives in SDK/TF2/c_baseanimating.h.
//
// Self-only class models: the prediction system restores the local player's
// networked fields all the time, and C_BaseEntity::RestoreData re-runs this
// function with the restored stock index whenever the copy changed it. Without
// intervention that undoes the custom model swap every single tick (a
// stock/custom flip-flop: two full model switches per tick, and the stock one
// is the last thing before the frame is drawn). Let CustomModels translate the
// index instead - it maps the stock class index back to the assigned custom one
// for the local player, so the re-assert resolves to the model the entity
// already has and the original returns at its same-model compare. Every other
// entity and every other index passes through untouched.
MAKE_HOOK(CBaseAnimating_SetModelByIndex, Signatures::CBaseAnimating_SetModelByIndex.Get(), void, __fastcall,
	C_BaseEntity* ecx, int nModelIndex)
{
	// a ghost of a cleared hands assignment must not reach the original at all
	// (see ShouldBlockViewModelSwitch)
	if (F::CustomModels->ShouldBlockViewModelSwitch(ecx, nModelIndex))
		return;

	// Self-only weapon models come second and only for an index the class
	// models left alone (an entity never gets both): they map the stock weapon
	// index onto a private copy for everything the local player owns
	const int nIndex = F::CustomModels->RemapModelIndex(ecx, nModelIndex);
	if (nIndex != nModelIndex)
	{
		CALL_ORIGINAL(ecx, nIndex);
		return;
	}

	// the same ghost, for a weapon swap that ended (the feature off, a pack
	// cleared or picked away): the prediction copy of a swapped entity still
	// holds the private index and would put the model straight back
	if (F::CustomWeaponModels->ShouldBlockSwitch(ecx, nModelIndex))
		return;

	CALL_ORIGINAL(ecx, F::CustomWeaponModels->RemapModelIndex(ecx, nModelIndex));
}
