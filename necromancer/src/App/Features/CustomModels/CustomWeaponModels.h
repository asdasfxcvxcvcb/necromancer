#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "../../../SDK/SDK.h"

// Self-only weapon models. A pack dropped into tf/custom (or mounted out of
// user_models) replaces model and material FILES, so every entity using them
// renders the replacement. This feature keeps the pack unmounted and builds a
// private copy of every model it replaces instead:
//
//  - the pack's .mdl - or, for a material-only pack, the game's own stock .mdl
//    read back out of its VPKs - is rewritten so each texture asks for its full
//    material path, with a private folder (necromancer_w/<pack>/) put FIRST in
//    its $cdmaterials list. studiorender takes the first search folder whose
//    material exists, so a texture the pack replaces resolves to the pack's
//    private copy and every other texture falls through to the stock material
//    (the checksum and every other header field stay untouched - mdlcache
//    rejects a .mdl whose checksum differs from its .vvd/.vtx)
//  - the pack's materials are mirrored into materials/necromancer_w/<pack>/,
//    their texture references rewritten to full paths (stock materials are
//    global by NAME, so a pack reusing stock names could never be additive)
//  - the copy is loaded under models/necromancer/self/w/<pack>/<stock path>
//    via RegisterDynamicModel, a path no stock content asks for
//  - the C_BaseAnimating::SetModelByIndex hook maps the stock index to the
//    private one for entities the LOCAL PLAYER owns. A weapon mesh is drawn by
//    a client-created C_ViewmodelAttachmentModel whose m_hOwnerEntity is the
//    weapon (first person AND on the player's back in third person), and the
//    weapon's own owner is the player - so "owned by the local player, up to
//    two links up" covers the viewmodel, the world model, projectiles,
//    buildings and cosmetics, and nothing of anyone else's.
//
// Which pack a swap comes from is decided per class and per LOADOUT SLOT,
// like the class models feature assigns a body: every pack makes its own copy
// of a model it replaces, and the pick saved for the local player's class
// chooses among them. A class picks one pack per loadout slot - the three
// weapon slots (Primary, Secondary, Melee) for every class, plus what sits
// outside them: the Engineer's toolbox, buildings and demolition pda
// (Building, Buildables, Pda) and the Spy's sapper and watches (Building,
// Pda) - one pack each, or none
// (that slot's weapons stay stock until a pack is picked for it) - so a class
// can carry a different custom model on every weapon it has. Which slot a
// weapon belongs to is told by the stock model's own file name (the same
// names the game uses under models\weapons; the shotgun is the Engineer's
// primary and Soldier, Pyro and Heavy's secondary, and whatever no name here
// covers follows the Primary pick). Picking another pack for a slot replaces
// the one it had. Only packs some class picks are built, and the menu's pack
// list for a weapon shows the packs whose files cover it - a pack whose
// files name nothing known counts as covering every one of them
//
// The weapon a death drops is an entity of its own (tf_dropped_weapon). It
// never passes through the hook: the game puts a new entity's model on
// straight from its networked index and switches nothing afterwards. And the
// owner link says nothing about it: the server keeps the dropper to itself
// (CTFDroppedWeapon::InitDroppedWeapon notes it in a field of the weapon's
// own, never in m_hOwnerEntity), so on the client every drop is unowned. So
// the CTFDroppedWeapon::OnDataChanged hook reports every new drop, and while
// Drop Custom Weapon is on the tick pump tells the local player's own by
// WHEN AND WHERE it appeared: the server creates the drop in the very frame
// the player dies in, at the dying player's weapon bone. A drop that shows
// up as the local player dies, within reach of where they fell, gets the
// copy of the weapon it is - found by the drop's own model index, the same
// stock index -> copy decision the held weapon went through (the drop is
// created on the item's model, the c_model the held weapon shows). Anyone
// else's drop falls at another time or another place and stays stock; with
// the option off so does everyone's. Only someone dying in the same instant
// right next to the local player is told apart by nothing the client can
// see. A drop keeps its copy when the player respawns as another class - it
// is what the weapon was at the death - until the option or the feature is
// turned off
//
// The index has to STAY ours for the same reason the class models do: network
// and prediction restores keep re-asserting the stock index, and the hook turns
// each re-assert back into the model the entity already carries. Those same
// restores are also what makes a swap resist being switched OFF: the prediction
// copy of a local-owned entity holds OUR index and re-runs it through
// SetModelByIndex, so a switch to one of our private models that is not wanted
// any more is swallowed whole (ShouldBlockSwitch) - the entity stays on the
// stock model RestoreAll put it on, and the copy re-records stock.
//
// The HUD's 3D class panel (the panel CustomModels swaps the player model of)
// holds a weapon the same way the player does, and no entity hook ever sees
// it: the panel takes the item's model PATH, resolves it through modelinfo,
// references the model and puts its mdlcache handle on its own attached-model
// list, which its painter draws bone-merged to the body's hand. So that path
// is where the copy goes in - a hook on the panel's item attach hands the game
// the private copy's path instead of the stock one, and the engine resolves it
// to the registered dynamic model, the panel references and attaches it like
// any model it shows and unreferences it when it clears the item or dies. The
// game attaches an item once and re-runs it only on a class change or a
// weapon cycle, so the tick pump re-runs the panel's own item switch when a
// copy finished streaming after that one attach, when a pick was made or when
// the 3D HUD Weapon option was switched (Skins > Custom Weapon Models - its
// own switch: the body's player model follows CustomModels_Hud, the weapon
// only this one). Only a panel showing the local player's own class gets it,
// and only while the feature and that option are on
class CCustomWeaponModels
{
private:
	// one pack = one folder holding a models and/or a materials tree
	// (user_models/own_weapon_model/<pack>/...)
	struct Pack_t
	{
		std::filesystem::path m_fsRoot;
		std::string m_strKey; // folder name, made path safe - names the private material root
		std::set<std::string> m_setMaterials; // lower-case "materials/dir/file.vmt" of everything under materials
		std::vector<std::filesystem::path> m_vecModels; // loose .mdl files under models
		uint32_t m_nClassMask = 0; // game-class bits (PickVar order) the file names say; 0 = nothing recognized, offered to every class
		uint32_t m_nSlotMask[10] = {}; // per class (index = m_iClass): bits of the loadout slots (PickVar slot order) the file names cover; 0 = offered under every slot
		bool m_bMaterialsCopied = false;
	};

	// one private copy per pack per replaced stock model path (two packs may
	// replace the same model). The runtime half (index, model pointer, wanted
	// flag) belongs to the level it was loaded in. Kept in a deque: swaps and
	// index decisions hold pointers into it while material-only matches append
	// to it
	struct Entry_t
	{
		std::string m_strStockPath = {}; // "models/weapons/c_models/c_scattergun.mdl" (lower case, '/')
		std::string m_strSelfPath = {}; // "models/necromancer/self/w/<pack>/weapons/c_models/c_scattergun.mdl"
		std::string m_strPackKey = {};
		int m_nIndex = -1; // client-side dynamic model index (odd negative; -1 = unregistered)
		int m_nStockIndex = 0; // precache index of m_strStockPath, filled on first use (precache indexes die with the level)
		std::chrono::steady_clock::time_point m_tpStart = std::chrono::steady_clock::now(); // streaming timeout
		const model_t *m_pModel = nullptr;
		bool m_bQueued = false; // we hold an engine reference and the load was queued
		bool m_bResolved = false; // the model finished loading and is usable
		bool m_bWanted = false; // something the local player owns asked for it (only those ever load)
		bool m_bLoggedWaiting = false;
		bool m_bFailed = false;
	};

	// an entity we pointed at a private model, so it can be put back on the
	// model it arrived on. The vtable stored with the pointer tells a live
	// object from a freed-and-reused block and is checked before the pointer
	// is ever dereferenced; a level change drops the whole table unread
	static constexpr int kMaxSwaps = 128;
	struct Swap_t
	{
		C_BaseEntity *m_pEntity = nullptr;
		void *m_pVTable = nullptr;
		int m_nStockIndex = 0;
		int m_nCustomIndex = 0;
		Entry_t *m_pEntry = nullptr;
		bool m_bDrop = false; // a dropped weapon: keeps its copy across classes, for as long as the drop option is on
	};
	Swap_t m_aSwaps[kMaxSwaps] = {};

	// the drops the hook reported since the last tick, waiting for the pump
	// (a model is never switched inside the network code the hook runs in).
	// The entity index is taken there, while the object is certainly alive,
	// and the entity list is asked about it before the pointer is ever read:
	// a freed block can keep its vtable until it is reused. A level change
	// drops them unread
	static constexpr int kMaxPendingDrops = 8;
	struct PendingDrop_t
	{
		C_BaseEntity *m_pEntity = nullptr;
		std::chrono::steady_clock::time_point m_tpReported = {};
		int m_nEntIndex = -1;
		int m_nClass = 0; // the class whose copy is put on: the one the player died as
		bool m_bConfirmed = false; // told for the local player's death drop: only its copy is waited for now
	};
	PendingDrop_t m_aPendingDrops[kMaxPendingDrops] = {};
	int m_nPendingDropsNext = 0;

	// the local player's last death: when it happened and where they fell.
	// What their death drop is told by (see the top of this file). Marked on
	// the tick the player is first seen dead, and forgotten with the level
	bool m_bLocalAlive = false;
	bool m_bLocalDeath = false;
	std::chrono::steady_clock::time_point m_tpLocalDeath = {};
	Vec3 m_vecLocalDeathOrigin = {};

	// stock index -> entry decisions of the current pack set and class.
	// Precache slots only exist within a level, so the table is dropped with
	// the level
	static constexpr int kMaxIndexCache = 96;
	struct IndexCache_t
	{
		int m_nIndex = 0;
		int m_nClass = 0; // the class the decision was made for
		Entry_t *m_pEntry = nullptr; // null with m_bPending clear = decided "no assignment"
		bool m_bPending = false; // a material-only match is being worked out by OnTick
	};
	IndexCache_t m_aIndexCache[kMaxIndexCache] = {};
	int m_nIndexCacheNext = 0;

	std::vector<Pack_t> m_vecPacks;
	std::vector<Pack_t> m_vecScanScratch; // GetPackNames' scan target, so reading the pack names never clobbers the set the copies were built from
	std::vector<std::string> m_vecPackNames; // the keys GetPackNames hands the menu
	std::chrono::steady_clock::time_point m_tpPackScan = std::chrono::steady_clock::now(); // when the drop zones' folders were last looked at for the list
	bool m_bPackNamesRan = false; // m_vecPackNames is current for the folder
	// the drop zones' folder layout as the last pack scan found it (see
	// PackFolderSignature): while it reads the same, the list cannot have
	// changed and the scan is skipped
	std::vector<std::pair<std::filesystem::path, std::filesystem::file_time_type>> m_vecPackSignature;
	bool m_bPackNamesDirty = false; // the list is scanned again on its next ask, whatever the folders say (every build: the menu's Refresh, a map's first tick)
	std::vector<std::string> m_vecGonePicks; // picks naming a pack the last build did not find
	std::string m_strPickSignature; // the picks and the class the swaps were last brought in line with
	std::deque<Entry_t> m_vecEntries;
	std::vector<std::pair<int, std::chrono::steady_clock::time_point>> m_vecPendingInfer; // indexes waiting for their stock header
	std::set<int> m_setNoCopySaid; // dropped weapon indexes already reported to have no copy - said once per weapon and picks
	std::string m_strRuntimeLevel; // the level the swaps, the index cache and the model refs belong to
	bool m_bBuilt = false; // the pack scan + private copies are current for the folder contents
	bool m_bSweepNeeded = false; // entities that never passed the hook since the last build get a one-shot sweep
	bool m_bWasActive = false; // rising edge of the checkbox -> sweep

	// the class panels that attached an item of the local player's class - the
	// HUD's 3D class panel among them. The game attaches an item once and
	// re-runs it only on a class change or a weapon cycle, so the tick pump has
	// to find such a panel again when a copy finished streaming after that one
	// attach, when a pick was made or when the 3D HUD Weapon option was
	// switched (see the top of this file). The vtable stored with the pointer is matched
	// before an entry is used: a freed-and-reused block carries some other
	// object's vtable by then. Dropped with the level - the panels die with it
	static constexpr int kMaxItemPanels = 8;
	struct ItemPanel_t
	{
		void *m_pPanel = nullptr;
		void *m_pVTable = nullptr;
		bool m_bPending = false; // left on the stock model while its copy was wanted: re-attached once a copy is in
	};
	ItemPanel_t m_aItemPanels[kMaxItemPanels] = {};
	bool m_bItemPanelsOn = false; // the state (feature, 3D HUD Weapon option, class) the panels were last brought in line with
	bool m_bItemPanelsStock = false; // set while the pump re-attaches on the stock model: the hook answers nothing then
	bool m_bPanelWeaponLine = false; // the one-shot "put in the 3D class panel's hand" status line (per level)
	// takes a panel into that table: deduped, into a free slot or over one
	// whose panel is gone
	void TrackItemPanel(void *pPanel);
	// runs the game's own item switch (SetItem, then SetRenderType with the
	// panel's stored type - the HUD's next_weapon command, on the item the
	// panel shows now) on the tracked panels: only those left pending, or all
	// of them. The attach hook inside answers by the current picks, the copy's
	// state and the options - stock while the feature or the 3D HUD Weapon
	// option is off
	void ReattachItemPanels(bool bPendingOnly);

	// the pack a key names, among the built packs and the menu's own scan - a
	// pack only the menu has seen (the folder changed since the last build)
	// sorts the same way
	const Pack_t *FindPackByKey(const std::string &strPackKey) const;
	// ---- picks ----
	// whether a pack's copies go on the local player's own weapons of a class
	// at all: no pick (the default) or stock gets none, a class naming a pack
	// for ANY of its loadout slots gets that pack built
	bool PackWantedForClass(const std::string &strPackKey, int nClass) const;
	// whether the pack is the one a class picked for the slot the stock model
	// belongs to (an unknown slot follows the Primary pick) - what decides a
	// single weapon's copy, everywhere a stock path meets a class
	bool PackWantedForSlotPick(const std::string &strPackKey, int nClass, const std::string &strStockPath) const;
	// true when some class picked the pack for any of its slots (Rebuild's
	// keep decision)
	bool PackPickedAnywhere(const std::string &strPackKey) const;
	// true when the copies built cover every pick there is (false = Rebuild)
	bool CoversPicks() const;
	// what the swaps have to be brought in line with: the 27 picks, the
	// class and the drop option
	std::string PickSignature(int nClass) const;

	// ---- building ----
	// the game-class bits (PickVar order) a pack-relative file path names: the
	// stock weapon names the game itself uses decide which classes the menu
	// offers the pack under. 0 = nothing recognized (every class)
	static uint32_t ClassMaskForPath(const std::string &strPath);
	// the pack scan proper; CollectPacks and GetPackNames point it at
	// different outputs
	void ScanPacks(std::vector<Pack_t> &vecOut);
	void CollectPacks();
	// rescans the drop zone and rebuilds both output trees from scratch
	void Rebuild();
	// the menu Refresh inside a game: what is swapped goes back to stock
	// first, then the models are released and everything is built anew
	void RebuildLive();
	// the first copy of a stock model path, whatever pack it is from (the
	// build's own "replaced too" notice)
	Entry_t *FindEntry(const std::string &strStockPath);
	// the copy of a stock model path that goes on the given class's weapons:
	// the pack the class picked for the slot the stock model belongs to
	// (unknown slots follow the Primary pick)
	Entry_t *FindEntryForClass(const std::string &strStockPath, int nClass);
	// writes the private copy of one stock model (model + sidecars) and takes
	// the pack's materials along; false = the stock model stays
	bool BuildEntry(const std::string &strStockPath, Pack_t &pack, Entry_t &entry);
	// copies + rewrites a pack's materials into materials/necromancer_w/<pack>/ (once per build)
	void EnsurePackMaterials(Pack_t &pack);
	// a pack that ships materials only: works out, from the STOCK model's
	// texture table, whether any of its materials belong to that model and
	// builds the private copy from the stock .mdl if so. bDecided is false
	// while the stock model is still streaming in
	Entry_t *InferEntry(int nStockIndex, int nClass, bool &bDecided);

	// ---- runtime ----
	// releases the dynamic model references, drops the swaps (unread) and the
	// index decisions - everything tied to the level that just ended
	void ForgetRuntime();
	// drops the stock index -> entry decisions: they were made for other
	// picks, or another class
	void ForgetDecisions();
	// puts every swapped entity that is still alive back on its stock model
	void RestoreAll();
	// the same, for only the entities showing a pack the class no longer
	// gets (a dropped weapon keeps its copy until the drop option is off)
	void RestoreUnwanted(int nClass);
	// puts one swapped entity back and gives its slot up
	void RestoreSwap(Swap_t &swap);
	// remembers an entity we pointed at a private model (deduped; dead and
	// empty slots are reused). False when every slot is live
	bool Track(C_BaseEntity *pEntity, int nStockIndex, Entry_t &entry, bool bDrop);
	// the game's own model switch, through the trampoline (the hook is not
	// re-entered). A drop that cannot be remembered is left on stock: nothing
	// else would ever take the copy off it again
	void ApplyEntry(C_BaseEntity *pEntity, int nStockIndex, Entry_t &entry, bool bDrop = false);
	// registers (once), then resolves a wanted entry's model; true once usable
	bool ResolveEntry(Entry_t &entry);
	// stock index -> entry for a class, deciding and caching on the first
	// sight of an index under that class
	Entry_t *EntryForModelIndex(int nModelIndex, int nClass);
	IndexCache_t *FindIndexCache(int nModelIndex, int nClass);
	// one sweep of the entity list: local-owned entities sitting on a stock
	// index that has an assignment are switched once the model is in. A
	// death drop has no owner link and is none of this - HandleDroppedWeapons
	// is what handles it
	void SweepEntities();
	// one pass after a swap ended (the feature off, a pick, the class or the
	// drop option changed): anything still RENDERING one of our private models
	// goes back to stock, tracked or not. Found by the model pointer - what
	// actually renders - because the index field can disagree with it: a
	// network restore puts the stock index back without a switch, and an
	// entity handed the model pointer directly never had ours in its field at
	// all. No class-id gate: a client-created mesh can carry no client class
	// (class id 0), which the hook and SweepEntities skip. The blocked ghosts
	// keep a restored one from coming back
	void SweepGhosts();
	// true for a dropped weapon carrying one of our copies, known by its
	// tracked swap and by nothing else: the drop's owner link says nothing
	// (see the top of this file). Such an entity keeps the copy it was
	// dropped with when the player respawns as another class or edits the
	// picks - it is what the weapon was at the death, unlike the player's
	// own things, which follow the class's pick. Only while the drop option
	// is on: turning it off puts these back on stock like any other swap
	bool IsTrackedDrop(C_BaseEntity *pEntity) const;
	// true when the entity, or its owner, or its owner's owner, is the local player
	static bool IsOwnedByLocal(C_BaseEntity *pEntity, C_BaseEntity *pLocal);
	// the drops reported by the hook since the last tick: the one that is the
	// local player's death drop (it appeared as they died, within reach of
	// where they fell) gets the copy of its model. One that is still waiting
	// for its copy to be decided or to stream in stays reported; every other
	// is dropped here
	void HandleDroppedWeapons(int nClass);

public:
	// the loadout slots a class's weapons sit in, in PickVar slot order: a
	// class picks one pack per slot, so it can carry a different custom model
	// on every weapon. A weapon whose stock model no slot name here covers
	// follows the Primary pick. The three weapon slots every class has, plus
	// what sits outside them: the Engineer's toolbox and the Spy's sapper
	// (building), the Spy's watches (pda) and the Engineer's buildings
	// (buildables) - the slots a class does not have have no config var
	static constexpr int kSlotPrimary = 0;
	static constexpr int kSlotSecondary = 1;
	static constexpr int kSlotMelee = 2;
	static constexpr int kSlotBuilding = 3;
	static constexpr int kSlotPda = 4;
	static constexpr int kSlotBuildables = 5;
	static constexpr int kWeaponSlotCount = 6;
	static constexpr int kSlotUnknown = kWeaponSlotCount; // what SlotForStockPath answers for a model no name covers
	// the config string a class's pick lives in (nClass 1..9 in the game's
	// class order, nSlot a loadout slot the class has; null for anything
	// else). The primary slot's vars are the ones the builds before the
	// per-slot picks wrote
	static std::string *PickVar(int nClass, int nSlot = kSlotPrimary);
	// which loadout slot a class's weapon of this stock model path sits in
	// ("models/weapons/c_models/c_scattergun.mdl" - the file names the game
	// itself uses decide): a kSlot* value, or kSlotUnknown when no name here
	// covers the path for that class
	static int SlotForStockPath(const std::string &strStockPath, int nClass);
	// a class's pick as saved in the config: empty = stock (the default -
	// nothing is applied until a pack is picked), a pack key = that pack
	// only, pszPackStock = the same, left by builds before the empty pick
	// meant stock
	static constexpr const char pszPackStock[] = "<stock>";
	static bool IsStockPick(const std::string &strPick) { return strPick.empty() || strPick == pszPackStock; }
	// whether the pack list offers a pack under a class: the pack's files
	// have to name weapons of that class. A pack whose files name nothing
	// known - all-class melee reskins and the like - shows for every class
	bool PackSupportsClass(const std::string &strPackKey, int nClass) const;
	// the same, for one loadout slot of a class: the pack's files also have
	// to cover that slot (SlotForStockPath's say over the pack's own files).
	// None of the pack's files for the class name a known slot - an all-class
	// reskin, a material pack whose folders name no weapon - and it is offered
	// under every slot of that class
	bool PackSupportsSlot(const std::string &strPackKey, int nClass, int nSlot) const;
	// true once the packs were read for this game (a key pick can only be
	// "gone" once they were)
	bool IsBuilt() const { return m_bBuilt; }
	// whether the last build found that pack (what the group's gone-pack
	// notice tells a picked pack that is no longer in the folder by)
	bool HasBuiltPack(const std::string &strKey) const;

	// rescans user_models\own_weapon_model and rebuilds every private copy
	// (menu Refresh)
	void Refresh();
	// first map after an injection: builds the private copies
	void OnLevelInit();
	// called while the level's entities are still being torn down: forgets the
	// tracked entities without touching them, and grounds the models of that
	// level (nothing hands them out to the next level's entities before its
	// first tick released them)
	void OnLevelShutdown();
	// called after a model cache flush (r_flushlod): live swaps go back to
	// stock, then the same as ForgetRuntime
	void Invalidate();
	// called from the C_BaseAnimating::SetModelByIndex hook before the
	// original: answers whether the switch must be swallowed whole. True for
	// a switch onto one of OUR private models that the local player's class
	// is not getting now - the feature off, a pack cleared or picked away -
	// which only ever comes from the prediction copy of an entity that was
	// swapped and re-applies the model until the copy is re-recorded stock
	bool ShouldBlockSwitch(C_BaseEntity *pEntity, int nModelIndex);
	// called from the C_BaseAnimating::SetModelByIndex hook with an index the
	// class models left untouched: returns the private model's index for
	// entities the local player owns, the stock one for everything else
	int RemapModelIndex(C_BaseEntity *pEntity, int nModelIndex);
	// called from the CTFPlayerModelPanel item-attach hook before the original,
	// with the model path a class panel is about to put in its model's hand -
	// the weapon the HUD's 3D class panel holds. While the feature and the 3D
	// HUD Weapon option (CustomWeaponModels_Hud) are on, and the panel shows the local
	// player's own class, the path answered names the private copy the class
	// picked for that weapon; null = the stock path stands (no pick, another
	// class's body, the copy still streaming). The game resolves the private
	// path to its registered dynamic model and attaches it natively, reference
	// counting included. The panel is remembered for the tick pump either way
	const char *RemapPanelItemModel(void *pPanel, const char *pszModelName);
	// per-tick pump from the CL_Move hook: brings the swaps in line with a
	// changed pick or class, works out material-only matches, resolves
	// streaming models and runs the entity switches outside any draw
	void OnTick();
	// called from the CTFDroppedWeapon::OnDataChanged hook for a drop that has
	// just been created: only notes it for the tick pump (never a model
	// switch inside the network code the hook runs in), which tells the local
	// player's own death drop from anyone else's. Nothing is noted with the
	// feature off or with Drop Custom Weapon off
	void OnDroppedWeaponCreated(C_BaseEntity *pEntity);
	// the pack keys for the Skins > Custom Weapon Models picker. Asked every
	// frame while the group is on screen: the drop zones' folders are looked
	// at at most every two seconds, and the scan behind the list - every file
	// of every pack - runs only when they changed since the last one, on the
	// first ask and after a build
	const std::vector<std::string> &GetPackNames();
};

MAKE_SINGLETON_SCOPED(CCustomWeaponModels, CustomWeaponModels, F);
