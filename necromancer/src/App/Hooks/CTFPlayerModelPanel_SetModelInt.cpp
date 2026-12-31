#include "../../SDK/SDK.h"

#include "../Features/CFG.h"
#include "../Features/CustomModels/CustomModels.h"
#include "../Features/CustomModels/CustomWeaponModels.h"

// CTFPlayerModelPanel::SetModelInt( MDLHandle_t hModel, const char *pszHwmModel ) - the
// model switch of the in-game 3D class panel (the "classmodelpanel" of
// resource/UI/HudPlayerClass.res). The panel is a plain vgui element, not a
// client entity: it resolves the class model NAME through mdlcache (FindMDL)
// and keeps the resulting 16-bit MDLCACHE HANDLE in its own render data,
// drawing through mdlcache without ever touching C_BaseAnimating::
// SetModelByIndex - so neither the SetModelByIndex hook nor the DrawModelExecute
// renderable walk can see it. A handle is a dense index into the model cache's
// own table and is NOT a modelinfo precache index (reading one through
// GetModel looks up an unrelated model - which is why the panel never matched
// by index). Every model the panel shows funnels through this one function,
// whatever asked for it (CHudPlayerClass's SetToPlayerClass on class changes,
// the .res modelname, the menu previews sharing the class, and our own tick
// pump).
//
// It is also, being CModelPanel::SetModelInt, the model switch of EVERY model
// panel in the game: the scoreboard's and the class menu's class panels, but
// just as much the weapon selection cells, the backpack's item cells, the main
// menu's ad icons and the competitive rank badges. That is why a panel is not
// simply remembered on its way through here - CustomModels decides what is
// worth following (SightPanel: a class panel, or a class body model going on
// the panel).
//
// Self-only class models: while the custom model is applied, the stock class
// handle the panel is handed maps to the custom model's own mdlcache handle
// (modelinfo GetCacheHandle), so the panel renders the custom rig natively -
// the panel's own resolution of the handle (studio header, flex mapping) and
// its reference counting all run on it unchanged. Let CustomModels decide
// (RemapPanelModelIndex); everything else passes through untouched.
MAKE_HOOK(CTFPlayerModelPanel_SetModelInt, Signatures::CTFPlayerModelPanel_SetModelInt.Get(), void, __fastcall,
	void* ecx, int nModelIndex, const char* pszHwmModel)
{
	// sight the panel BEFORE anything else. RemapPanelModelIndex bails out
	// before its own tracking while the level is still coming up (no local
	// player yet, level transition, not in game) - and the in-game class
	// panel's one and only model switch happens exactly there: its spawn-time
	// SetToPlayerClass runs during the map load, and CHudPlayerClass's change
	// detector never re-runs it afterwards. Recording the panel here is what
	// lets the tick pump find it once the custom model finished loading. The
	// handle goes along so that only a class panel, or a panel a class body
	// model is going on, is taken in - live-verified: with every panel admitted,
	// the tracker was full of weapon selection cells, menu ad icons and rank
	// badges before the class panel's first switch, and the class panel stayed
	// on its stock model for the whole session
	F::CustomModels->SightPanel(ecx, nModelIndex);

	const int nRemapped = F::CustomModels->RemapPanelModelIndex(ecx, nModelIndex);

	CALL_ORIGINAL(ecx, nRemapped, pszHwmModel);
}

// CTFPlayerModelPanel::OnThink( ) - the panel's per-frame vgui think (Panel::
// Think calls it every frame while the panel is visible). It runs whether or
// not anything changed, which the class-update path does not: CHudPlayerClass's
// OnThink is a change detector that re-runs SetToPlayerClass - the only thing
// that drives SetModelInt - solely when the local player's class, disguise
// state or the panel's visibility actually changed (the only other trigger is
// the HudSpyDisguiseFadeIn/Out message). A panel whose one SetModelInt ran
// before the injection would therefore never reach the hook above at all;
// remembering the panel here every frame is what lets the tick pump find (and
// later swap) it. See CustomModels::SightClassPanel
MAKE_HOOK(CTFPlayerModelPanel_OnThink, Signatures::CTFPlayerModelPanel_OnThink.Get(), void, __fastcall,
	void* ecx)
{
	F::CustomModels->SightClassPanel(ecx);
	CALL_ORIGINAL(ecx);
}

// CTFPlayerModelPanel::SetToPlayerClass( int iClass, bool bForce, const char
// *pszModelOverride ) - the panel's COMPLETE class switch, and the only thing
// that ever drives its model: the HUD's class element calls it on the local
// player's class changes and at the panel's spawn (during the map load), the
// scoreboard and the class menus on theirs. Nothing but a CTFPlayerModelPanel
// ever runs through here, so the panel arriving is a class panel for certain:
// its vtable is remembered as such, which is what tells the tick pump that
// the game's own class switch is safe to run on it (an item panel sharing the
// bare model switch has none of the fields SetToPlayerClass writes). The
// pump's own class switches come back through here too - the sight is a
// dedupe for those
MAKE_HOOK(CTFPlayerModelPanel_SetToPlayerClass, Signatures::CTFPlayerModelPanel_SetToPlayerClass.Get(), void, __fastcall,
	void* ecx, int iClass, bool bForce, const char* pszModelOverride)
{
	F::CustomModels->SightClassPanel(ecx);
	CALL_ORIGINAL(ecx, iClass, bForce, pszModelOverride);
}

// CTFPlayerModelPanel::AttachItemModel(const char *pszModelName, CEconItemView
// *pItemView) - the one function every item model a class panel holds goes
// through: the weapon the HUD's 3D class panel shows (the panel CustomModels
// swaps the player model of), a hat on a loadout panel.
// The panel never switches an entity's model for it: it resolves the PATH
// through modelinfo, references the model and - through its own load callback
// - puts the model's MDLCACHE handle on an entry of its attached-model list,
// which its painter draws bone-merged to the body's hand. Nothing of that is
// a C_BaseAnimating::SetModelByIndex, so the entity hook the self-only weapon
// models map through never sees the weapon - and the body's own switch
// (RemapPanelModelIndex above) only ever carries the class model. What both
// the game and the feature know is the stock PATH, so that is where the
// private copy goes in: the feature answers the path of the copy the local
// player's class picked for that weapon, or null for "no copy" (no pick,
// another class's body, the feature or the 3D HUD Weapon option off, the copy
// still streaming - the panel is remembered for the tick pump then) and the
// stock name goes on. The engine resolves a registered dynamic model's path to
// its index (GetModelClientSideIndex), the panel references and attaches it
// like any model it shows, and unreferences it when it clears the item or
// dies. Let CustomWeaponModels decide; everything else passes through
// untouched
MAKE_HOOK(CTFPlayerModelPanel_AttachItemModel, Signatures::CTFPlayerModelPanel_AttachItemModel.Get(), void, __fastcall,
	void* ecx, const char* pszModelName, void* pItemView)
{
	const char* pszRemapped = F::CustomWeaponModels->RemapPanelItemModel(ecx, pszModelName);

	// a null answer must NOT go down as the name: the stock function is not
	// null-safe. modelinfo answers -1 for a null path and the function runs
	// straight on into mdlcache FindMDL with it, whose strncpy of the "path"
	// reads address 0 - the first build of this hook crashed exactly there,
	// on the HUD's first weapon attach of the map (every attach without a
	// copy would have)
	CALL_ORIGINAL(ecx, pszRemapped ? pszRemapped : pszModelName, pItemView);
}
