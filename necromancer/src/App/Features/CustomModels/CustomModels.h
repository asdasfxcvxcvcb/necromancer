#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "../../../SDK/SDK.h"
#include "../../../SDK/TF2/imdlcache.h"

// The game's own file system (filesystem_stdio.dll, VFileSystem022): stock
// files straight out of the VPKs and the mounted search paths. For code that
// only LOOKS at a file - it must not depend on what the engine happens to have
// loaded, so it goes to the files instead of modelinfo / mdlcache
namespace GameFiles
{
	// "materials/...", "models/..." - lower case, forward slashes
	bool Exists(const char *pszPath);
	bool Read(const char *pszPath, std::vector<uint8_t> &vecOut);
}

struct ModelEntry_t
{
	std::filesystem::path m_fsPath;
	std::string m_strName;
	bool m_bArms = false; // a viewmodel hands model (c_*_arms.mdl) - body picker skips it, hands picker lists it
	// the file name alone ("c_scout_arms.mdl") and the same without its
	// extension - what the picker labels the entry with and what it matches
	// the assigned hands by. Filled by the scan (GetModelEntries): read off
	// the path per frame instead, they cost a path conversion and an
	// allocation per entry per frame for as long as a picker list is open
	std::string m_strFile;
	std::string m_strStem;
	// the classes whose stock skeleton this model fits - bit n set = class n -
	// by the test the load runs (ResolveCache: same bones in the same order,
	// no more flexes). A body built on the Scout rig is a Scout body, whatever
	// class it is picked for: the picker lists the entry under these classes
	// only, every other class's list leaves it out. m_bFitKnown is false when
	// no stock model could be read (outside the game's files) - nothing is
	// claimed then, and the entry is listed for every class
	uint16_t m_nFitClasses = 0;
	bool m_bFitKnown = false;
	// the classes that currently show a copy of this file - bit n set = class
	// n - bodies and hands apart. What the picker highlights: the copies under
	// models/necromancer/self carry the class's name, never the source's
	uint16_t m_nBodyClasses = 0;
	uint16_t m_nArmsClasses = 0;
};

// Self-only class models. The tf/custom folder (and the mounted user_models
// packs) replace a model by file path, so EVERY entity using it renders the
// replacement. This feature loads a model from its own non-shadowing path
// (models/necromancer/self/<class>.mdl) via RegisterDynamicModel and then
// points the LOCAL PLAYER's entity at it through the game's own
// C_BaseAnimating::SetModelByIndex, so bones, attachments, bone-merged
// cosmetics and every render pass use the custom rig natively.
//
// The index has to STAY custom: the prediction system restores the local
// player's networked fields all the time (C_BaseEntity::RestoreData), and that
// function re-runs SetModelByIndex with the restored stock index whenever the
// copy changed it. So the SetModelByIndex hook (Hooks/CBaseAnimating_SetModelByIndex)
// routes its index through RemapModelIndex, which turns the stock class index
// back into ours for the local player - the re-assert then resolves to the
// model the entity already has and SetModelByIndex returns at its same-model
// check without freeing or rebuilding anything. Every other player still
// renders the stock model the server keeps sending (and so do their ragdolls) -
// the mapping also covers the local player's own death ragdoll and any generic
// CModelPanel dummy, which both come through the same choke point with the
// stock class index (see RemapModelIndex). The in-game 3D class panel is no
// entity at all and never touches that choke point - it gets its model handle
// translated by its own hook (see PanelFollower_t / RemapPanelModelIndex).
class CCustomModels
{
private:
	// One loaded model per class slot (index 1-9). The pointers belong to the
	// level they were loaded in - the engine flushes its model cache between
	// maps (and on r_flushlod), so each entry is re-resolved when the level
	// name changes or the flush pending flag invalidates them.
	struct ModelCache_t
	{
		std::string m_strLevel;
		std::string m_strPath;
		int m_nIndex = -1; // client-side dynamic model index (odd negative, -3 - 2*slot; -1 = unregistered)
		int m_nStockIndex = -1; // the entity's model index before we swapped it in
		std::chrono::steady_clock::time_point m_tpStart = std::chrono::steady_clock::now(); // streaming timeout
		const model_t *m_pModel = nullptr;
		studiohdr_t *m_pStudioHdr = nullptr;
		studiohwdata_t *m_pStudioHWData = nullptr;
		bool m_bQueued = false; // we hold an engine reference and the load was queued
		bool m_bApplied = false; // an entity was pointed at this model
		bool m_bLoggedWaiting = false; // the "loading ..." line printed once
		bool m_bFailed = false;
	};

	ModelCache_t m_Cache[10] = {}; // body models
	ModelCache_t m_ArmsCache[10] = {}; // first-person hands (c_<class>_arms)

	std::vector<ModelEntry_t> m_vecEntries;
	bool m_bEntriesDirty = true;
	std::chrono::steady_clock::time_point m_tpNextRescan = std::chrono::steady_clock::now();

	// ---- which class a model is for, and which classes show it (the picker) ----
	// a compiled model's rig: its bones by name, in order, and its flex count -
	// what ResolveCache holds a custom model against the class's stock one
	struct Rig_t
	{
		std::vector<std::string> m_vecBones;
		int m_nFlexes = 0;
	};
	// the rig of the copy a class is assigned to, re-read only when its file changed
	struct CopyRig_t
	{
		uintmax_t m_uSize = static_cast<uintmax_t>(-1);
		std::filesystem::file_time_type m_tpWrite = {};
		uint16_t m_nFitClasses = 0;
		bool m_bFitKnown = false;
	};
	CopyRig_t m_aBodyRig[10] = {};
	CopyRig_t m_aArmsRig[10] = {};
	// the same idea for the picker's list (GetModelEntries): what the last
	// scan read off the .mdl files it listed, kept by file and read again
	// only when the file's size or write time changed. A listed model is
	// asked about at every scan while the list is open, reading its rig is
	// three reads out of a megabyte file, and comparing it against a class's
	// assigned copy reads both files whole
	struct ListedRig_t
	{
		std::filesystem::path m_fsPath;
		uintmax_t m_uSize = static_cast<uintmax_t>(-1);
		std::filesystem::file_time_type m_tpWrite = {};
		uint16_t m_nFitClasses = 0;
		bool m_bFitKnown = false;
	};
	std::vector<ListedRig_t> m_vecListedRigs;
	// a listed .mdl against the bytes of a class's assigned copy: the answer
	// stands while both files keep their size and write time
	struct ListedCopy_t
	{
		std::filesystem::path m_fsPath; // the listed .mdl
		std::string m_strCopy; // the assigned copy's engine path
		uintmax_t m_uSize = static_cast<uintmax_t>(-1);
		std::filesystem::file_time_type m_tpWrite = {};
		uintmax_t m_uCopySize = static_cast<uintmax_t>(-1);
		std::filesystem::file_time_type m_tpCopyWrite = {};
		bool m_bIsCopy = false;
	};
	std::vector<ListedCopy_t> m_vecListedCopies;
	// the file under own_player_model each class's copy was made from ("" = not known):
	// set by the assignment and by the picker's scan, so a state line can name
	// the model instead of the class-named copy under models/necromancer/self
	std::string m_astrBodySource[10] = {};
	std::string m_astrArmsSource[10] = {};
	// the paths the last list scan resolved those names for. A class whose path
	// differs from it - the config's own after a restart, a reloaded config -
	// gets ONE scan before its name is read (GetAssigned), so the scan still
	// never runs for a tab that merely sits open
	std::string m_astrBodyScanned[10] = {};
	std::string m_astrArmsScanned[10] = {};
	// the rig of a compiled model, read off its file: the header, the bone
	// table and the block of bone names - a player model's file is a megabyte
	// and more, far more than the picker needs from it
	static bool ReadRig(const std::filesystem::path &path, Rig_t &rigOut);
	// a model's bytes in the two pieces a file read brings them in: the header
	// with the bone table behind it, and the block the bone names live in
	// (starting at nNameBase in the file). The whole file passes for both
	static bool ParseRig(const std::vector<uint8_t> &vecHead, const std::vector<uint8_t> &vecNames, int64_t nNameBase, Rig_t &rigOut);
	// the stock rig of a model path, read out of the game's files once per session
	static const Rig_t *StockRig(const char *pszPath);
	// ResolveCache's test of a custom model against a stock one: same bones in
	// the same order, no more flexes
	static bool RigFits(const Rig_t &rigCustom, const Rig_t &rigStock);
	// the classes whose stock rig a model fits (bit n set = class n), by
	// ResolveCache's test. False when no stock model could be read
	bool FitClasses(const Rig_t &rig, bool bArms, uint16_t &nMaskOut) const;
	// true when the file a class is assigned to is this entry's bytes: the
	// assignments are private copies, so content is what ties them together
	static bool IsAssignedCopy(const ModelEntry_t &entry, const std::string &strPath);
	// a generic CModelPanel's dummy (a plain-new'd CModelPanelModel - the
	// commentary / menu model displays; never in the entity list, its
	// ClientClass is an unchained stub so GetClassId() reads 0 for it). The
	// IN-GAME 3D class panel is a different class entirely (CTFPlayerModelPanel,
	// see PanelFollower_t below) - this dummy tracking covers the generic
	// panels: they resolve a class model NAME through C_BaseEntity::SetModel,
	// which ends in the same hooked SetModelByIndex everything else uses, so
	// RemapModelIndex sees the dummy together with the index it arrives on.
	// Which name the game handed it depends on mp_usehwmmodels (-1 never, 1
	// always, 0 - its default - by GPU): on capable hardware the high-detail
	// models/player/hwm/<class>.mdl, otherwise models/player/<class>.mdl - the
	// demoman's file is demo.mdl, see GetClassStockFile - so the dummy is
	// identified by the model's FILE name (<class>.mdl, whichever folder it
	// came from), never by one fixed engine index, and the index it
	// arrived on is the one it is restored to. The vtable stored with the
	// pointer tells a still-alive object from a freed-and-reused block, and is
	// checked before the pointer is ever dereferenced
	C_BaseEntity *m_pPendingFollower = nullptr; // caught on its last stock switch, waiting for the next OnTick to swap it
	void *m_pPendingFollowerVTable = nullptr;
	int m_nPendingFollowerStock = 0; // the stock index the pending dummy arrived on (its restore target)
	C_BaseEntity *m_pAppliedFollower = nullptr; // the dummy currently on the custom model (gets its stock model back when the feature goes off)
	void *m_pAppliedFollowerVTable = nullptr;
	int m_nAppliedFollowerStock = 0; // the stock index the swapped dummy arrived on (its restore target)
	const model_t *m_pClassStockModel = nullptr; // the class's stock body models for this level (plain and hwm),
	const model_t *m_pClassStockModelHwm = nullptr; // resolved once per tick - pointer compares for the draw-time catch
	// the in-game 3D class panel (CTFPlayerModelPanel, the "classmodelpanel" of
	// HudPlayerClass.res) is not an entity: it keeps an MDLCache HANDLE in its
	// own render data (an unsigned 16-bit holder its painter resolves through
	// mdlcache every frame) and draws it itself, so it never passes through
	// SetModelByIndex and has no renderable for the draw hook. Its model switch
	// is hooked instead (Hooks/CTFPlayerModelPanel_SetModelInt - SetModelInt
	// receives the handle the game resolved from the model NAME through mdlcache
	// FindMDL, NOT a networked model index): the stock class handle it is
	// handed maps to the custom model's handle there, and every panel seen is
	// remembered below so OnTick can push the swap in once the model finishes
	// loading and put the stock handle back when the feature (or its HUD
	// option) turns off. The push has to work without another SetModelInt: the
	// class-update path is a change detector that never re-runs after the
	// panel's first model switch, so the panel is also sighted every frame by
	// its OnThink hook and at every class switch by its SetToPlayerClass hook
	// (SightClassPanel), and the pump reads the live handle straight out of the
	// holder. The vtable stored with each pointer tells a live panel from a
	// freed one, checked before the pointer is ever dereferenced
	struct PanelFollower_t
	{
		void *m_pPanel = nullptr;
		void *m_pVTable = nullptr;
		int m_nStockHandle = MDLHANDLE_INVALID; // the stock class model's mdlcache handle the panel was last handed (its restore target)
		int m_nCurrentHandle = MDLHANDLE_INVALID; // the mdlcache handle the panel was last given (ours while swapped)
	};
	// what gets in is NOT everything that passes the hooked switch. SetModelInt
	// is one CModelPanel function shared by every model panel in the game: the
	// in-game class panel, the scoreboard's and the class menu's, but also the
	// weapon selection cells, the backpack's item cells, the main menu's ad
	// icons and the competitive rank badges. Taken in blindly they filled the
	// table before the class panel was ever sighted - SightPanel then silently
	// dropped everything that came later - and the pump pushed the player model
	// into empty weapon cells and ad icons while the class panel went without
	// (live-verified: twelve slots held eight weapon selection cells, two ad
	// icons and two rank badges, and not one class panel; the HUD class panel
	// itself sat on its stock handle, untracked). So a panel is taken in only
	// when it is KNOWN to be a class panel (its vtable came through one of the
	// class panel's own hooks) or when the model going on it is a class body
	// model. With that, sixty-four slots leave room for every class panel the
	// game builds at once (thirteen were alive in the session above)
	static constexpr int kMaxPanelFollowers = 64;
	PanelFollower_t m_aPanelFollowers[kMaxPanelFollowers] = {};
	bool m_bPanelSwappedLine = false; // the one-shot "swapped onto the 3D class panel" status line (per level)
	// the vgui vtables seen through hooks that only ever run on a
	// CTFPlayerModelPanel (its SetToPlayerClass; OnThink is gated, see below).
	// A tracked panel carrying one is a class panel for certain, and only such
	// a panel is given the game's own class switch: SetToPlayerClass writes
	// CTFPlayerModelPanel fields (the class index, pose parameters, a model
	// name string) that an item panel sharing the model switch does not have -
	// on one of those it would write past the object. Several are kept in case
	// a derived class brings its own vtable to the same hooks. Registration is
	// gated on IsClassPanelInstance, not on the hook alone: the OnThink
	// implementation is one shared function for the class panels AND the rank
	// badge panels (both build their slot-134 OnThink from the same client.dll
	// code), so a vtable seen through the OnThink hook says nothing on its own
	static constexpr int kMaxClassPanelVTables = 4;
	void *m_arrClassPanelVTables[kMaxClassPanelVTables] = {};
	bool IsClassPanel(const void *pVTable) const;
	// the object-level identity proof behind IsClassPanel: only the class
	// panel's constructor plants its model-load listener sub-object at +0xEE0,
	// and that sub-object's vtable is a fixed client.dll rdata address. The
	// rank badge and item panels that share the hooked OnThink / SetModelInt
	// never write the field - it holds whatever the allocation did - so it
	// separates a real CTFPlayerModelPanel from every other CModelPanel-family
	// panel that merely shares its hooks. Running the game's SetToPlayerClass
	// on one of those was live-proven fatal: its chain hands &panel->field_0xEE0
	// to modelinfo's RegisterModelLoadListener, which virtual-calls the object -
	// on a rank badge panel that call went through uninitialized memory
	bool IsClassPanelInstance(const void *pPanel) const;

	const char *GetClassName(int nClass) const;
	// the file name of a class's stock body model under models/player: the
	// demoman's is demo.mdl, every other class's is its own name
	const char *GetClassStockFile(int nClass) const;
	std::string *GetClassPathVar(int nClass) const;
	std::string *GetClassArmsPathVar(int nClass) const;
	const char *GetClassArmsStockName(int nClass) const;
	// engine model index of a class's stock body model: models/player/<class>.mdl,
	// or the high-detail models/player/hwm/<class>.mdl variant (mp_usehwmmodels);
	// -1 if not precached
	int GetClassStockModelIndex(int nClass, bool bHwm = false) const;
	// true when the model is a class's stock body model - its file name is
	// <class>.mdl, whichever folder it was loaded from (never our own self
	// path, see IsClassBodyName). The entity path only ever asks about
	// positive precache indexes - ours are negative and rejected before
	bool IsClassBodyModel(const model_t *pModel, int nClass) const;
	// the file-name half of IsClassBodyModel - and the check the 3D class
	// panel path runs on (mdlcache GetModelName of a handle): true when the
	// path's file part is <class>.mdl, whichever folder it came from. Our own
	// self path is excluded so it can never pass for the stock model
	bool IsClassBodyName(const char *pszName, int nClass) const;
	// true when the mdlcache handle's model is ANY class's stock body model -
	// the admission test for a panel that is not known to be a class panel
	// (see kMaxPanelFollowers). No local player is needed, so it also answers
	// during the map load, where the in-game class panel gets its one switch
	bool IsClassBodyHandle(int nHandle) const;
	// puts a panel into the tracker: deduped, into the first empty slot, or
	// over a follower whose panel is gone (over one that is neither a class
	// panel nor carrying anything of ours, when the newcomer is a class panel).
	// Does not touch the handles - the callers know what the panel shows
	void TrackPanel(void *pPanel, void *pVTable);
	// the custom model's MDLCACHE HANDLE - the space the 3D class panel speaks
	// (modelinfo GetCacheHandle: the handle the engine's own model_t carries for
	// it, the same lookup the load path validates). MDLHANDLE_INVALID when the
	// entry holds no usable model, or one the engine already dropped (the
	// pointers belong to their level)
	MDLHandle_t GetCustomHandle(const ModelCache_t &cache) const;
	bool ResolveCache(int nClass, const char *pszLevel, const studiohdr_t *pStockHdr, ModelCache_t **ppOut, bool bArms = false);
	// releases the engine model reference (if any) and zeroes the entry
	void ResetCacheEntry(ModelCache_t &cache);
	// points an entity at the cached model through the game's own switch
	void ApplyEntityModel(C_BaseEntity *pEntity, ModelCache_t &cache);
	// puts the pre-swap model back on an entity that still uses ours (and
	// drops the index mapping, so this stock switch is not translated back)
	void RestoreEntity(C_BaseEntity *pEntity, ModelCache_t &cache);
	// points the HUD's 3D class panel dummy at the cached model through the
	// game's own switch, without touching the cache's captured stock index -
	// that capture belongs to the local player entity and the dummy must not
	// overwrite it. Returns true when the model really changed
	bool ApplyFollowerModel(C_BaseEntity *pEntity, ModelCache_t &cache);
	// puts the model a swapped dummy arrived on back on it - NOT through
	// RestoreEntity, whose m_bApplied drop is the local player body's mapping
	// (same cache slot) and would let the next prediction re-assert flip the
	// body back to stock
	void RestoreFollower(C_BaseEntity *pEntity, int nStock);
	// swaps the dummy caught by RemapModelIndex / CatchFollower onto the cached
	// model, and puts the stock model back on a swapped dummy after the feature
	// (or its HUD option) got unchecked or the body unassigned
	void ApplyPendingFollower();
	// per-tick pump for the class panels: pushes the swap onto panels that
	// went stock before the model was in, and puts their stock handle back
	// after the feature (or its HUD option) turns off or the model goes away
	void ApplyPanelFollowers();
	// called from OnDraw as the fallback catch: takes the pointer of a panel
	// dummy that draws one of the class's stock models while nothing registered
	// it through the hook (its one model switch happened before the feature was
	// catching), while it is valid mid-render, for the next OnTick to swap it
	void CatchFollower(int nClass, const ModelRenderInfo_t &pInfo);
	// the local player's first-person hands: the server-created tf_viewmodel
	// entity m_hViewModel[0] points at - its model IS the class's c_<class>_arms
	// rig (the weapon c_model bone-merges on top of it), so the networked handle
	// is the deterministic way to it; anything found by name scan instead can
	// be one of the several other entities that carry the same arms model
	C_BaseEntity *FindArmsEntity(C_TFPlayer *pLocal, int nClass, const char *pszStockName);
	// copies + assigns the pack's c_<class>_arms.mdl when it ships one; hands
	// picked explicitly (hands_<class>_ prefix) are never overwritten
	void AssignPackArms(int nClass, const ModelEntry_t &entry);

public:
	// what a class is assigned to, for the picker's state line: the file under
	// own_player_model its copy was made from ("" when that is not known, or
	// stock) and the classes whose rig that copy fits - the load refuses it for
	// every other class, whatever was picked
	struct Assigned_t
	{
		std::string m_strSource;
		uint16_t m_nFitClasses = 0;
		bool m_bFitKnown = false;
	};
	Assigned_t GetAssigned(int nClass, bool bArms);
	// loose .mdl files under user_models, for the picker. A scan at most every
	// two seconds while a picker list is open (at once after an assignment);
	// what a scan reads off the files stands while their size and write time
	// do (m_vecListedRigs, m_vecListedCopies)
	const std::vector<ModelEntry_t> &GetModelEntries();
	// current engine path assigned to a class (empty = stock)
	const std::string &GetClassPath(int nClass) const;
	// current engine path assigned to a class's first-person hands (empty = stock)
	const std::string &GetClassArmsPath(int nClass) const;
	// copies the picked .mdl (+.vvd) to a non-shadowing self path and assigns it
	bool AssignToClass(int nClass, const ModelEntry_t &entry);
	// copies the picked .mdl as the class's first-person hands (reserved
	// hands_<class>_ file name, so the pack's automatic arms never clobber it)
	bool AssignHandsToClass(int nClass, const ModelEntry_t &entry);
	void ClearClass(int nClass);
	void ClearHands(int nClass);
	// drops cached model pointers (after a model cache flush)
	void Invalidate();
	// called from the C_BaseAnimating::SetModelByIndex hook: returns the index
	// the switch should really use. While a swap is applied, the stock class
	// model index maps to the assigned custom one for the local player, their
	// hands, their own death ragdoll and generic CModelPanel dummies - that
	// keeps the prediction system's constant "put the networked model back" from
	// undoing the swap, and makes everything that shows the player's own class
	// model follow it (the dummy only while CustomModels_Hud is on).
	// Everything else passes through.
	int RemapModelIndex(C_BaseEntity *pEntity, int nModelIndex);
	// called from the C_BaseAnimating::SetModelByIndex hook BEFORE the original:
	// answers whether the call must be swallowed entirely. After a hands clear,
	// the viewmodel entity's prediction copy still holds the custom arms index
	// and re-runs it through SetModelByIndex on every prediction restore - and
	// the copy saves whatever it restored, so the ghost re-applies itself
	// forever and a cleared hands swap resurrects within a tick. While no hands
	// are assigned, a dynamic index (odd negative; real models are positive)
	// arriving for the local viewmodel is exactly that ghost - blocking the
	// call leaves the entity on stock, the next prediction save re-records
	// stock and the loop dies
	bool ShouldBlockViewModelSwitch(C_BaseEntity *pEntity, int nModelIndex);
	// called from the CTFPlayerModelPanel::SetModelInt hook (the in-game 3D
	// class panel's own model switch): returns the MDLCACHE HANDLE the panel
	// should really use. The stock class model arrives as a 16-bit mdlcache
	// handle - NOT a networked model index; the panel resolves model names
	// through mdlcache - and while the custom model is applied it maps to the
	// custom model's own handle. Remembers the panel for the tick pump either
	// way. The panel's holder takes its own reference on whatever handle the
	// switch stores, so nothing here needs pairing
	int RemapPanelModelIndex(void *pPanel, int nModelIndex);
	// called from the CTFPlayerModelPanel::SetModelInt hook before anything
	// else, with the handle the game is about to put on the panel: takes the
	// panel into the tracker when it is a known class panel or the handle names
	// a class body model, whatever the game state. The in-game class panel's
	// one and only switch runs during the map load, where RemapPanelModelIndex
	// bails out before its own tracking (no local player yet, level
	// transition, not in game) - and the class-update path never re-runs it
	// afterwards. Every other panel passing through the shared switch (a
	// weapon, a hat, an empty cell) is left alone
	void SightPanel(void *pPanel, int nHandle);
	// called from the CTFPlayerModelPanel::OnThink hook every frame the panel
	// is visible and from its SetToPlayerClass hook at every class switch. The
	// panel goes into the tracker unconditionally - this is what makes a panel
	// set up before the injection visible to the pump at all, nothing of the
	// game's re-calls SetModelInt on it (see the PanelFollower_t comment). The
	// vtable, however, is only remembered as a class panel's when the object
	// passes IsClassPanelInstance: OnThink is one shared implementation for the
	// class panels AND the rank badge panels (both slot-134 OnThinks are the
	// same client.dll function), so the hook alone proves nothing - and only a
	// proven class panel may later be given the game's SetToPlayerClass
	void SightClassPanel(void *pPanel);
	// per-tick pump from the CL_Move hook: resolves streaming models and runs
	// the entity model switch outside of any draw (the switch frees the studio
	// header a render in progress could still be using)
	void OnTick();
	// called from the DrawModelExecute hook; keeps the streaming pump alive
	// (e.g. while the game is paused and CL_Move stops ticking) and runs the
	// draw-time catch of the HUD's 3D class panel dummy
	bool OnDraw(const DrawModelState_t &state, ModelRenderInfo_t &pInfo);
};

MAKE_SINGLETON_SCOPED(CCustomModels, CustomModels, F);
