#include "CustomModels.h"

#include "../CFG.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <utility>

// ---- the game's own file system ------------------------------------------------
// (the stock models are read straight out of the VPKs here, for the picker's
// class test - see FitClasses). The object carries TWO interfaces: the
// search-path half at +0 (the one Models.cpp mounts folders through) and the
// file I/O half of IBaseFileSystem at +8 - a second base sub-object with its
// own vtable, live-verified on the class the engine really instantiates
// (CFileSystem_Stdio; same slots as CBaseFileSystem's). Slots of that second
// vtable used below: Read 0, Open 2, Close 3, Size 7, FileExists 10.
using FileHandleT = void *;

static void *GameFileSystemBase()
{
	static void *pBase = nullptr;
	static bool bChecked = false;
	if (bChecked)
		return pBase;

	bChecked = true;

	void *pFileSystem = Memory::FindInterface("filesystem_stdio.dll", "VFileSystem022");
	if (!pFileSystem || !Memory::IsReadableMemory(pFileSystem, 16))
		return nullptr;

	// both halves carry the module's own vtables, two different ones - any
	// other shape is a layout the slots below were not read off of
	const void *pMainTable = *reinterpret_cast<void *const *>(pFileSystem);
	const void *pBaseTable = *reinterpret_cast<void *const *>(static_cast<char *>(pFileSystem) + 8);
	if (pMainTable == pBaseTable || !Memory::IsInModule("filesystem_stdio.dll", pMainTable) || !Memory::IsInModule("filesystem_stdio.dll", pBaseTable))
	{
		I::CVar->ConsoleColorPrintf({ 255, 70, 70, 255 }, "[Necromancer] custom models: file system layout not recognised, the game's own files cannot be read\n");
		return nullptr;
	}

	pBase = static_cast<char *>(pFileSystem) + 8;
	return pBase;
}

namespace GameFiles
{
	bool Exists(const char *pszPath)
	{
		void *pBase = GameFileSystemBase();
		if (!pBase)
			return false;

		using ExistsFn = bool(__fastcall *)(void *, const char *, const char *);
		const auto fnExists = reinterpret_cast<ExistsFn>(Memory::GetVFunc(pBase, 10));

		return fnExists(pBase, pszPath, "GAME");
	}

	bool Read(const char *pszPath, std::vector<uint8_t> &vecOut)
	{
		void *pBase = GameFileSystemBase();
		if (!pBase)
			return false;

		using OpenFn = FileHandleT(__fastcall *)(void *, const char *, const char *, const char *);
		using ReadFn = int(__fastcall *)(void *, void *, int, FileHandleT);
		using CloseFn = void(__fastcall *)(void *, FileHandleT);
		using SizeFn = unsigned int(__fastcall *)(void *, FileHandleT);

		const auto fnOpen = reinterpret_cast<OpenFn>(Memory::GetVFunc(pBase, 2));
		const auto fnRead = reinterpret_cast<ReadFn>(Memory::GetVFunc(pBase, 0));
		const auto fnClose = reinterpret_cast<CloseFn>(Memory::GetVFunc(pBase, 3));
		const auto fnSize = reinterpret_cast<SizeFn>(Memory::GetVFunc(pBase, 7));

		const FileHandleT hFile = fnOpen(pBase, pszPath, "rb", "GAME");
		if (!hFile)
			return false;

		const unsigned int uSize = fnSize(pBase, hFile);
		bool bOK = uSize > 0 && uSize < (64u << 20);
		if (bOK)
		{
			vecOut.resize(uSize);
			bOK = fnRead(pBase, vecOut.data(), static_cast<int>(uSize), hFile) == static_cast<int>(uSize);
		}

		fnClose(pBase, hFile);

		if (!bOK)
			vecOut.clear();

		return bOK;
	}
}

const char *CCustomModels::GetClassName(int nClass) const
{
	switch (nClass)
	{
	case 1: return "scout";
	case 2: return "sniper";
	case 3: return "soldier";
	case 4: return "demoman";
	case 5: return "medic";
	case 6: return "heavy";
	case 7: return "pyro";
	case 8: return "spy";
	case 9: return "engineer";
	}

	return nullptr;
}

const char *CCustomModels::GetClassStockFile(int nClass) const
{
	return nClass == 4 ? "demo" : GetClassName(nClass);
}

std::string *CCustomModels::GetClassPathVar(int nClass) const
{
	switch (nClass)
	{
	case 1: return &CFG::CustomModels_Path_Scout;
	case 2: return &CFG::CustomModels_Path_Sniper;
	case 3: return &CFG::CustomModels_Path_Soldier;
	case 4: return &CFG::CustomModels_Path_Demoman;
	case 5: return &CFG::CustomModels_Path_Medic;
	case 6: return &CFG::CustomModels_Path_Heavy;
	case 7: return &CFG::CustomModels_Path_Pyro;
	case 8: return &CFG::CustomModels_Path_Spy;
	case 9: return &CFG::CustomModels_Path_Engineer;
	}

	return nullptr;
}

std::string *CCustomModels::GetClassArmsPathVar(int nClass) const
{
	switch (nClass)
	{
	case 1: return &CFG::CustomModels_Arms_Scout;
	case 2: return &CFG::CustomModels_Arms_Sniper;
	case 3: return &CFG::CustomModels_Arms_Soldier;
	case 4: return &CFG::CustomModels_Arms_Demoman;
	case 5: return &CFG::CustomModels_Arms_Medic;
	case 6: return &CFG::CustomModels_Arms_Heavy;
	case 7: return &CFG::CustomModels_Arms_Pyro;
	case 8: return &CFG::CustomModels_Arms_Spy;
	case 9: return &CFG::CustomModels_Arms_Engineer;
	}

	return nullptr;
}

// the stock first-person hand model names, as the engine precaches them
const char *CCustomModels::GetClassArmsStockName(int nClass) const
{
	switch (nClass)
	{
	case 1: return "c_scout_arms.mdl";
	case 2: return "c_sniper_arms.mdl";
	case 3: return "c_soldier_arms.mdl";
	case 4: return "c_demo_arms.mdl";
	case 5: return "c_medic_arms.mdl";
	case 6: return "c_heavy_arms.mdl";
	case 7: return "c_pyro_arms.mdl";
	case 8: return "c_spy_arms.mdl";
	case 9: return "c_engineer_arms.mdl";
	}

	return nullptr;
}

// the engine's model index for a class's stock body model - what the game
// itself resolves for anything that shows the player's own class model by name
// (the HUD class panel dummy, death ragdolls). The game carries TWO models per
// class: the plain models/player/<class>.mdl and the high-detail
// models/player/hwm/<class>.mdl (the demoman's file is demo.mdl - see
// GetClassStockFile). Which one its own panels ask for is decided
// by mp_usehwmmodels (-1 never, 1 always, 0 - its default - by GPU), so the
// answer differs per machine and both are looked up. Looked up, not
// hardcoded: the index is a precache slot that only exists once the level has
// loaded. It is a single string-hash lookup in the model cache, which is fine
// here - model switches are not a per-tick path for anything but the local
// player.
int CCustomModels::GetClassStockModelIndex(int nClass, bool bHwm) const
{
	const char *pszName = GetClassStockFile(nClass);
	if (!pszName || !I::ModelInfoClient)
		return -1;

	char szPath[64] = {};
	std::snprintf(szPath, sizeof(szPath), bHwm ? "models/player/hwm/%s.mdl" : "models/player/%s.mdl", pszName);
	return I::ModelInfoClient->GetModelIndex(szPath);
}

// the file-name half of IsClassBodyModel: a path names a class's body model
// when its file part is <class>.mdl, whichever folder it came from. Our own
// self path (models/necromancer/self/<class>.mdl) is left out on purpose: its
// file part IS the class's, and on the class panel path - where our own
// handle does come back through the hook - a name match alone must never let
// ours pass for the stock model (the hook compares the handle exactly first;
// this is the line behind it)
bool CCustomModels::IsClassBodyName(const char *pszName, int nClass) const
{
	const char *pszClass = GetClassStockFile(nClass);
	if (!pszName || !pszName[0] || !pszClass)
		return false;

	if (!_strnicmp(pszName, "models/necromancer/self/", 24))
		return false;

	// the file name alone decides ("scout.mdl"): the same class model lives in
	// models/player and in its hwm folder, and a custom HUD scheme may name
	// any other path
	const char *pSlash = std::max(strrchr(pszName, '/'), strrchr(pszName, '\\'));
	const char *pszFile = pSlash ? pSlash + 1 : pszName;

	char szFile[32] = {};
	std::snprintf(szFile, sizeof(szFile), "%s.mdl", pszClass);
	return !_stricmp(pszFile, szFile);
}

bool CCustomModels::IsClassBodyModel(const model_t *pModel, int nClass) const
{
	if (!pModel || !I::ModelInfoClient)
		return false;

	return IsClassBodyName(I::ModelInfoClient->GetModelName(pModel), nClass);
}

bool CCustomModels::IsClassPanel(const void *pVTable) const
{
	if (!pVTable)
		return false;

	for (const auto pKnown : m_arrClassPanelVTables)
	{
		if (pKnown == pVTable)
			return true;
	}

	return false;
}

// see the declaration - the object-level half of the class panel proof. The
// listener sub-object's vtable is a fixed client.dll rdata address (the class
// panel's constructor plants it with a plain lea at every one of its ctor
// variants); client.dll's base comes from GetModuleHandle, cached - the module
// is a real OS load, manual map or not
bool CCustomModels::IsClassPanelInstance(const void *pPanel) const
{
	static std::uintptr_t dwClient = 0;
	if (!dwClient)
		dwClient = reinterpret_cast<std::uintptr_t>(GetModuleHandleA("client.dll"));

	if (!dwClient || !pPanel)
		return false;

	const void *pListenerVTable = *reinterpret_cast<void *const *>(reinterpret_cast<std::uintptr_t>(pPanel) + 0xEE0);
	return pListenerVTable == reinterpret_cast<const void *>(dwClient + 0xD43D18);
}

bool CCustomModels::IsClassBodyHandle(int nHandle) const
{
	if (nHandle < 0 || nHandle >= MDLHANDLE_INVALID || !I::MDLCache)
		return false;

	const char *pszName = I::MDLCache->GetModelName(MDLHandle_t(nHandle));
	for (int nClass = 1; nClass <= 9; nClass++)
	{
		if (IsClassBodyName(pszName, nClass))
			return true;
	}

	return false;
}

void CCustomModels::TrackPanel(void *pPanel, void *pVTable)
{
	for (auto &entry : m_aPanelFollowers)
	{
		if (entry.m_pPanel == pPanel && entry.m_pVTable == pVTable)
			return; // already tracked
	}

	for (auto &entry : m_aPanelFollowers)
	{
		if (!entry.m_pPanel)
		{
			entry.m_pPanel = pPanel;
			entry.m_pVTable = pVTable;
			return;
		}
	}

	// all slots held - take over one whose panel is gone (its vtable no
	// longer matches, the same liveness check the pump uses)
	for (auto &entry : m_aPanelFollowers)
	{
		if (*reinterpret_cast<void **>(entry.m_pPanel) != entry.m_pVTable)
		{
			entry = {};
			entry.m_pPanel = pPanel;
			entry.m_pVTable = pVTable;
			return;
		}
	}

	// every slot live: a class panel still gets in, over a follower that is
	// not one and carries nothing of ours (its current handle is the one it
	// arrived on). A follower of ours is never abandoned - nothing would be
	// left to put its stock handle back when the feature turns off
	if (!IsClassPanel(pVTable))
		return;

	for (auto &entry : m_aPanelFollowers)
	{
		if (IsClassPanel(entry.m_pVTable) || entry.m_nStockHandle != entry.m_nCurrentHandle)
			continue;

		entry = {};
		entry.m_pPanel = pPanel;
		entry.m_pVTable = pVTable;
		return;
	}
}

// the custom model's mdlcache handle. modelinfo GetCacheHandle hands out the
// handle the engine's own model_t carries for the model (its studio field - the
// same lookup the load path validates before an entry counts as loaded), so no
// name lookup is needed on this side; the handle is only ever read through a
// model pointer proven to still be the one the index resolves to
MDLHandle_t CCustomModels::GetCustomHandle(const ModelCache_t &cache) const
{
	// m_nIndex >= -1 means there is no dynamic model (see ResolveCache: success
	// is an odd negative, -3 - 2*slot). This read "< -1" once, which rejected
	// every VALID entry before the game was even asked - the handle came back
	// invalid for the whole session, and the 3D class panel stayed stock
	if (!cache.m_pModel || cache.m_nIndex >= -1 || !I::ModelInfoClient || !I::MDLCache)
		return MDLHANDLE_INVALID;

	// the entry belongs to the level it was loaded in: the engine drops dynamic
	// models on a level change, and the hooks can run before the first OnTick
	// of the new level has cleared the old entry. Reading a handle out of a
	// freed model would hand the panel a stale index, so the model pointer has
	// to still be what the index resolves to (the lookup the original switch
	// is about to do itself, safe here by construction)
	if (I::ModelInfoClient->GetModel(cache.m_nIndex) != cache.m_pModel)
		return MDLHANDLE_INVALID;

	const MDLHandle_t hCustom = I::ModelInfoClient->GetCacheHandle(cache.m_pModel);
	if (hCustom == MDLHANDLE_INVALID || I::MDLCache->IsErrorModel(hCustom))
		return MDLHANDLE_INVALID;

	return hCustom;
}

// ---- which class a model is for ------------------------------------------------
// The header fields the rig reader takes off a model file, pinned to the layout
// the engine reads. Past them the SDK's studiohdr_t and the file drift apart
// (see the weapon models' builder); these sit where the two still agree
static_assert(offsetof(studiohdr_t, numbones) == 0x9C && offsetof(studiohdr_t, boneindex) == 0xA0 && offsetof(studiohdr_t, numflexdesc) == 0x104,
	"studio header layout changed");
// the fixed part of the header as the ENGINE reads it from the file: every
// table of a valid model starts after it
constexpr int32_t nStudioHeaderSize = 0x1B8;
// the engine's stride through the bone table (mstudiobone_t on disk)
constexpr int32_t nStudioBoneSize = 216;

bool CCustomModels::ParseRig(const std::vector<uint8_t> &vecHead, const std::vector<uint8_t> &vecNames, int64_t nNameBase, Rig_t &rigOut)
{
	const size_t uHeader = offsetof(studiohdr_t, numflexdesc) + 4;
	if (vecHead.size() < uHeader || memcmp(vecHead.data(), "IDST", 4))
		return false;

	const auto rd32 = [&vecHead](size_t uOff) {
		int32_t n = 0;
		memcpy(&n, vecHead.data() + uOff, sizeof(n));
		return n;
	};

	// every read below is bounded by its piece: a file that is not what it
	// claims is simply "no rig", never a walk past it
	const int32_t nBones = rd32(offsetof(studiohdr_t, numbones));
	const int32_t nBoneIndex = rd32(offsetof(studiohdr_t, boneindex));
	const int32_t nFlexes = rd32(offsetof(studiohdr_t, numflexdesc));
	if (nBones <= 0 || nBones > 1024 || nBoneIndex < nStudioHeaderSize || nFlexes < 0)
		return false;

	const int64_t nTableEnd = static_cast<int64_t>(nBoneIndex) + nStudioBoneSize * static_cast<int64_t>(nBones);
	if (nTableEnd > static_cast<int64_t>(vecHead.size()))
		return false;

	rigOut.m_nFlexes = nFlexes;
	rigOut.m_vecBones.clear();
	rigOut.m_vecBones.reserve(nBones);

	for (int32_t i = 0; i < nBones; i++)
	{
		const int64_t nBone = static_cast<int64_t>(nBoneIndex) + nStudioBoneSize * static_cast<int64_t>(i);

		// sznameindex counts from the bone itself; the string is in the names piece
		const int64_t nName = nBone + rd32(static_cast<size_t>(nBone));
		if (nName < nStudioHeaderSize || nName < nNameBase || nName - nNameBase >= static_cast<int64_t>(vecNames.size()))
			return false;

		const auto itBegin = vecNames.begin() + (nName - nNameBase);
		const auto itEnd = std::find(itBegin, vecNames.end(), uint8_t(0));
		if (itEnd == vecNames.end() || itEnd - itBegin > 128)
			return false;

		rigOut.m_vecBones.emplace_back(reinterpret_cast<const char *>(&*itBegin), static_cast<size_t>(itEnd - itBegin));
	}

	return true;
}

bool CCustomModels::ReadRig(const std::filesystem::path &path, Rig_t &rigOut)
{
	std::ifstream in(path, std::ios::binary | std::ios::ate);
	if (!in)
		return false;

	const auto nSize = in.tellg();
	const int64_t nHeader = static_cast<int64_t>(offsetof(studiohdr_t, numflexdesc)) + 4;
	if (nSize < nHeader)
		return false;

	std::vector<uint8_t> vecHead(static_cast<size_t>(nHeader));
	in.seekg(0);
	if (!in.read(reinterpret_cast<char *>(vecHead.data()), static_cast<std::streamsize>(vecHead.size())) || memcmp(vecHead.data(), "IDST", 4))
		return false;

	int32_t nBones = 0;
	int32_t nBoneIndex = 0;
	memcpy(&nBones, vecHead.data() + offsetof(studiohdr_t, numbones), sizeof(nBones));
	memcpy(&nBoneIndex, vecHead.data() + offsetof(studiohdr_t, boneindex), sizeof(nBoneIndex));
	if (nBones <= 0 || nBones > 1024 || nBoneIndex < nStudioHeaderSize)
		return false;

	// piece one: the header with the bone table behind it
	const int64_t nTableEnd = static_cast<int64_t>(nBoneIndex) + nStudioBoneSize * static_cast<int64_t>(nBones);
	if (nTableEnd > nSize)
		return false;

	vecHead.resize(static_cast<size_t>(nTableEnd));
	in.seekg(nHeader);
	if (!in.read(reinterpret_cast<char *>(vecHead.data()) + nHeader, static_cast<std::streamsize>(nTableEnd - nHeader)))
		return false;

	// piece two: the bone names. studiomdl writes them in one block near the
	// END of the file - 580 KB behind the table in a stock player model - so
	// where the table's own offsets point is what gets read, nothing guessed
	int64_t nMin = nSize;
	int64_t nMax = 0;
	for (int32_t i = 0; i < nBones; i++)
	{
		int32_t nNameIndex = 0;
		memcpy(&nNameIndex, vecHead.data() + static_cast<size_t>(nBoneIndex) + nStudioBoneSize * static_cast<size_t>(i), sizeof(nNameIndex));

		const int64_t nName = static_cast<int64_t>(nBoneIndex) + nStudioBoneSize * static_cast<int64_t>(i) + nNameIndex;
		nMin = std::min(nMin, nName);
		nMax = std::max(nMax, nName);
	}

	if (nMin < nStudioHeaderSize || nMax >= nSize)
		return false;

	std::vector<uint8_t> vecNames(static_cast<size_t>(std::min<int64_t>(nSize, nMax + 128) - nMin));
	in.seekg(nMin);
	if (!in.read(reinterpret_cast<char *>(vecNames.data()), static_cast<std::streamsize>(vecNames.size())))
		return false;

	return ParseRig(vecHead, vecNames, nMin, rigOut);
}

const CCustomModels::Rig_t *CCustomModels::StockRig(const char *pszPath)
{
	// the game's own files: constant for the session, so each is read once
	struct Cached_t
	{
		std::string m_strPath;
		Rig_t m_Rig;
		bool m_bValid = false;
	};
	static std::vector<Cached_t> vecCache;

	for (const auto &cached : vecCache)
	{
		if (cached.m_strPath == pszPath)
			return cached.m_bValid ? &cached.m_Rig : nullptr;
	}

	Cached_t &cached = vecCache.emplace_back();
	cached.m_strPath = pszPath;

	std::vector<uint8_t> vecData;
	if (GameFiles::Read(pszPath, vecData))
		cached.m_bValid = ParseRig(vecData, vecData, 0, cached.m_Rig);

	return cached.m_bValid ? &cached.m_Rig : nullptr;
}

bool CCustomModels::RigFits(const Rig_t &rigCustom, const Rig_t &rigStock)
{
	if (rigCustom.m_vecBones.size() != rigStock.m_vecBones.size())
		return false;

	for (size_t i = 0; i < rigStock.m_vecBones.size(); i++)
	{
		if (_stricmp(rigStock.m_vecBones[i].c_str(), rigCustom.m_vecBones[i].c_str()))
			return false;
	}

	return rigCustom.m_nFlexes <= rigStock.m_nFlexes;
}

bool CCustomModels::FitClasses(const Rig_t &rig, bool bArms, uint16_t &nMaskOut) const
{
	nMaskOut = 0;

	bool bAnyStock = false;
	for (int nClass = 1; nClass <= 9; nClass++)
	{
		const char *pszClass = GetClassStockFile(nClass);
		if (!pszClass)
			continue;

		// a body replaces models/player/<class>.mdl, hands the class's c_<class>_arms
		char szPath[96] = {};
		if (bArms)
			std::snprintf(szPath, sizeof(szPath), "models/weapons/c_models/%s", GetClassArmsStockName(nClass));
		else
			std::snprintf(szPath, sizeof(szPath), "models/player/%s.mdl", pszClass);

		const Rig_t *pStock = StockRig(szPath);
		if (!pStock)
			continue;

		bAnyStock = true;
		if (RigFits(rig, *pStock))
		{
			nMaskOut |= static_cast<uint16_t>(1u << nClass);
			continue;
		}

		// the player shows a class either as the plain model or as its
		// high-detail variant (mp_usehwmmodels), whichever the game picks: a
		// body built on the variant fits the class too
		if (bArms)
			continue;

		std::snprintf(szPath, sizeof(szPath), "models/player/hwm/%s.mdl", pszClass);
		const Rig_t *pHwm = StockRig(szPath);
		if (pHwm && RigFits(rig, *pHwm))
			nMaskOut |= static_cast<uint16_t>(1u << nClass);
	}

	return bAnyStock;
}

bool CCustomModels::IsAssignedCopy(const ModelEntry_t &entry, const std::string &strPath)
{
	if (strPath.empty())
		return false;

	const auto fsCopy = U::Storage->GetWorkFolder() / "user_models" / std::filesystem::path(strPath);

	std::error_code ecEntry, ecCopy;
	const auto uEntry = std::filesystem::file_size(entry.m_fsPath, ecEntry);
	const auto uCopy = std::filesystem::file_size(fsCopy, ecCopy);
	if (ecEntry || ecCopy || uEntry != uCopy)
		return false;

	// same size, same bytes?
	std::ifstream inEntry(entry.m_fsPath, std::ios::binary);
	std::ifstream inCopy(fsCopy, std::ios::binary);
	if (!inEntry || !inCopy)
		return false;

	char bufEntry[16384];
	char bufCopy[16384];
	for (uintmax_t uLeft = uEntry; uLeft > 0;)
	{
		const auto nChunk = static_cast<std::streamsize>(std::min<uintmax_t>(uLeft, sizeof(bufEntry)));
		inEntry.read(bufEntry, nChunk);
		inCopy.read(bufCopy, nChunk);
		if (inEntry.gcount() != nChunk || inCopy.gcount() != nChunk || memcmp(bufEntry, bufCopy, static_cast<size_t>(nChunk)))
			return false;

		uLeft -= static_cast<uintmax_t>(nChunk);
	}

	return true;
}

CCustomModels::Assigned_t CCustomModels::GetAssigned(int nClass, bool bArms)
{
	Assigned_t assigned;
	if (nClass < 1 || nClass > 9)
		return assigned;

	const std::string *pstrPath = bArms ? GetClassArmsPathVar(nClass) : GetClassPathVar(nClass);
	if (!pstrPath || pstrPath->empty())
		return assigned; // stock

	assigned.m_strSource = bArms ? m_astrArmsSource[nClass] : m_astrBodySource[nClass];

	// the names come from the list scan, which only runs for an open picker
	// list. A path the last scan did not see - the config's own after a
	// restart, a reloaded config - gets its scan here, and only once: the scan
	// records the paths it resolved, so this is not a per-frame rescan
	std::string &strScanned = bArms ? m_astrArmsScanned[nClass] : m_astrBodyScanned[nClass];
	if (strScanned != *pstrPath)
	{
		m_bEntriesDirty = true; // past the two-second throttle: this call must scan
		GetModelEntries();
		assigned.m_strSource = bArms ? m_astrArmsSource[nClass] : m_astrBodySource[nClass];
	}

	// the copy's rig is read off its file, and again only when the file changed
	const auto fsCopy = U::Storage->GetWorkFolder() / "user_models" / std::filesystem::path(*pstrPath);
	std::error_code ec;
	const auto uSize = std::filesystem::file_size(fsCopy, ec);
	std::filesystem::file_time_type tpWrite = {};
	if (!ec)
		tpWrite = std::filesystem::last_write_time(fsCopy, ec);

	CopyRig_t &rig = bArms ? m_aArmsRig[nClass] : m_aBodyRig[nClass];
	if (ec)
	{
		rig = {}; // no file: nothing to claim about it
	}
	else if (uSize != rig.m_uSize || tpWrite != rig.m_tpWrite)
	{
		rig = {};
		rig.m_uSize = uSize;
		rig.m_tpWrite = tpWrite;

		Rig_t rigCopy;
		if (ReadRig(fsCopy, rigCopy))
			rig.m_bFitKnown = FitClasses(rigCopy, bArms, rig.m_nFitClasses);
	}

	assigned.m_nFitClasses = rig.m_nFitClasses;
	assigned.m_bFitKnown = rig.m_bFitKnown;
	return assigned;
}

const std::vector<ModelEntry_t> &CCustomModels::GetModelEntries()
{
	// Re-scan at most every two seconds; the folders are user content and can
	// change while the game runs. The menu only asks for the list while one of
	// its picker lists is expanded, so a tab that merely sits open runs no
	// scan at all.
	const auto now = std::chrono::steady_clock::now();
	if (!m_bEntriesDirty && now < m_tpNextRescan)
		return m_vecEntries;

	m_bEntriesDirty = false;
	m_tpNextRescan = now + std::chrono::seconds(2);

	m_vecEntries.clear();

	// the picker only reads user_models\own_player_model (loose files dropped
	// there) plus its private VPK extraction folder outside user_models - the
	// rest of user_models is pack content that shadows models for everyone
	const auto &workFolder = U::Storage->GetWorkFolder();
	const auto ownRoot = workFolder / "user_models" / "own_player_model";
	const auto srcRoot = workFolder / "own_player_model_src";

	std::error_code ec;
	for (const auto &root : { ownRoot, srcRoot })
	{
		for (std::filesystem::recursive_directory_iterator it(root, ec), end; it != end && !ec; it.increment(ec))
		{
			if (!it->is_regular_file(ec))
				continue;

			if (_stricmp(it->path().extension().string().c_str(), ".mdl"))
				continue;

			// viewmodel arms (c_*_arms.mdl) only carry the hands/forearm rig and can
			// never pass the full-body skeleton check, so keep them out of the list -
			// they are picked up automatically from the pack when a body is assigned
			const auto strRel = it->path().lexically_relative(root).generic_string();
			if (strRel.empty())
				continue;

			// viewmodel arms (c_*_arms.mdl) only carry the hands/forearm rig and
			// can never pass the full-body skeleton check, so the body picker
			// skips them - they are what the hands picker is for
			const auto strStem = it->path().stem().string();
			const bool bArms = strStem.size() >= 5 && !_stricmp(strStem.c_str() + strStem.size() - 5, "_arms");

			m_vecEntries.push_back({ it->path(), strRel, bArms, it->path().filename().string(), strStem });
		}

		ec.clear(); // a missing folder must not break the other root
	}

	std::sort(m_vecEntries.begin(), m_vecEntries.end(), [](const ModelEntry_t &a, const ModelEntry_t &b) {
		return _stricmp(a.m_strName.c_str(), b.m_strName.c_str()) < 0;
	});

	// what each entry is for, and which classes show it - the picker's filter
	// and highlights. Runs with the scan, so only while a picker list is open
	// (plus the one scan a changed path asks for, see GetAssigned). The source
	// names are rebuilt from scratch with it: a copy whose source file is gone
	// from the folder must not keep naming the model it used to be
	for (int nClass = 1; nClass <= 9; nClass++)
	{
		m_astrBodySource[nClass].clear();
		m_astrArmsSource[nClass].clear();
		m_astrBodyScanned[nClass] = GetClassPath(nClass);
		m_astrArmsScanned[nClass] = GetClassArmsPath(nClass);
	}

	// The files answer by their size and write time: what the last scan read
	// out of a listed .mdl stands while both are the same, so an open list
	// costs two metadata queries per file and reads a model only when it
	// changed. The records of this scan replace the old ones below, so a file
	// that left the folder takes its record with it
	std::vector<ListedRig_t> vecRigs;
	std::vector<ListedCopy_t> vecCopies;

	// the assigned copies' files as they are now, looked at once per scan
	struct CopyFile_t
	{
		std::string m_strPath;
		uintmax_t m_uSize = static_cast<uintmax_t>(-1);
		std::filesystem::file_time_type m_tpWrite = {};
		bool m_bReadable = false;
	};
	std::vector<CopyFile_t> vecCopyFiles;
	const auto CopyFileFacts = [&vecCopyFiles](const std::string &strPath) -> const CopyFile_t & {
		for (const auto &facts : vecCopyFiles)
		{
			if (facts.m_strPath == strPath)
				return facts;
		}

		CopyFile_t &facts = vecCopyFiles.emplace_back();
		facts.m_strPath = strPath;

		std::error_code ec;
		const auto fsCopy = U::Storage->GetWorkFolder() / "user_models" / std::filesystem::path(strPath);
		facts.m_uSize = std::filesystem::file_size(fsCopy, ec);
		if (!ec)
			facts.m_tpWrite = std::filesystem::last_write_time(fsCopy, ec);
		facts.m_bReadable = !ec;
		return facts;
	};

	for (auto &entry : m_vecEntries)
	{
		std::error_code ecSize, ecTime;
		const auto uSize = std::filesystem::file_size(entry.m_fsPath, ecSize);
		std::filesystem::file_time_type tpWrite = {};
		if (!ecSize)
			tpWrite = std::filesystem::last_write_time(entry.m_fsPath, ecTime);

		// the rig, read again only when the file changed since it was last read
		const ListedRig_t *pKnownRig = nullptr;
		if (!ecSize && !ecTime)
		{
			for (const auto &known : m_vecListedRigs)
			{
				if (known.m_fsPath == entry.m_fsPath && known.m_uSize == uSize && known.m_tpWrite == tpWrite)
				{
					pKnownRig = &known;
					break;
				}
			}
		}

		ListedRig_t &rig = vecRigs.emplace_back();
		rig.m_fsPath = entry.m_fsPath;
		rig.m_uSize = uSize;
		rig.m_tpWrite = tpWrite;

		if (pKnownRig)
		{
			entry.m_bFitKnown = pKnownRig->m_bFitKnown;
			entry.m_nFitClasses = pKnownRig->m_nFitClasses;
		}
		else
		{
			Rig_t rigFile;
			if (ReadRig(entry.m_fsPath, rigFile))
				entry.m_bFitKnown = FitClasses(rigFile, entry.m_bArms, entry.m_nFitClasses);

			rig.m_bFitKnown = entry.m_bFitKnown;
			rig.m_nFitClasses = entry.m_nFitClasses;
		}

		for (int nClass = 1; nClass <= 9; nClass++)
		{
			const std::string &strPath = entry.m_bArms ? GetClassArmsPath(nClass) : GetClassPath(nClass);
			if (strPath.empty())
				continue; // stock: nothing to be the source of

			// IsAssignedCopy's first test: different sizes are never the same
			// bytes, and the only pairs that go on to the bytes are a copy's
			// own source (and a duplicate of it)
			const CopyFile_t &copy = CopyFileFacts(strPath);
			if (ecSize || ecTime || !copy.m_bReadable || copy.m_uSize != uSize)
				continue;

			bool bIsCopy = false;

			const ListedCopy_t *pKnownCopy = nullptr;
			for (const auto &known : m_vecListedCopies)
			{
				if (known.m_fsPath == entry.m_fsPath && known.m_strCopy == strPath)
				{
					pKnownCopy = &known;
					break;
				}
			}

			// compared at an earlier scan, and neither file moved since: the answer stands
			if (pKnownCopy && pKnownCopy->m_uSize == uSize && pKnownCopy->m_tpWrite == tpWrite
				&& pKnownCopy->m_uCopySize == copy.m_uSize && pKnownCopy->m_tpCopyWrite == copy.m_tpWrite)
				bIsCopy = pKnownCopy->m_bIsCopy;
			else
			{
				bIsCopy = IsAssignedCopy(entry, strPath);

				ListedCopy_t &record = vecCopies.emplace_back();
				record.m_fsPath = entry.m_fsPath;
				record.m_strCopy = strPath;
				record.m_uSize = uSize;
				record.m_tpWrite = tpWrite;
				record.m_uCopySize = copy.m_uSize;
				record.m_tpCopyWrite = copy.m_tpWrite;
				record.m_bIsCopy = bIsCopy;
			}

			if (!bIsCopy)
				continue;

			(entry.m_bArms ? entry.m_nArmsClasses : entry.m_nBodyClasses) |= static_cast<uint16_t>(1u << nClass);
			(entry.m_bArms ? m_astrArmsSource[nClass] : m_astrBodySource[nClass]) = entry.m_strName;
		}
	}

	m_vecListedRigs = std::move(vecRigs);
	m_vecListedCopies = std::move(vecCopies);

	return m_vecEntries;
}

const std::string &CCustomModels::GetClassPath(int nClass) const
{
	static const std::string strEmpty;
	if (const std::string *pstrPath = GetClassPathVar(nClass))
		return *pstrPath;
	return strEmpty;
}

const std::string &CCustomModels::GetClassArmsPath(int nClass) const
{
	static const std::string strEmpty;
	if (const std::string *pstrPath = GetClassArmsPathVar(nClass))
		return *pstrPath;
	return strEmpty;
}

// reads the $cdmaterials search folders out of a compiled .mdl (fixed header
// offsets, each entry a header-relative string offset)
static std::vector<std::string> ReadCdmaterials(const std::filesystem::path &path)
{
	std::vector<std::string> vecOut;

	std::ifstream in(path, std::ios::binary);
	if (!in)
		return vecOut;

	const std::vector<char> buf((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	if (buf.size() < 224 || memcmp(buf.data(), "IDST", 4))
		return vecOut;

	const auto rd = [&buf](int nOff) {
		int n = 0;
		if (nOff >= 0 && nOff + 4 <= static_cast<int>(buf.size()))
			memcpy(&n, buf.data() + nOff, 4);
		return n;
	};

	const int nCount = rd(212);
	const int nIndex = rd(216);
	for (int n = 0; n < nCount && n < 8; n++)
	{
		const int nStr = rd(nIndex + 4 * n);
		if (nStr <= 0 || nStr >= static_cast<int>(buf.size()))
			continue;

		vecOut.emplace_back(buf.data() + nStr);
	}

	return vecOut;
}

// a model pack root is the folder that holds the "models" tree
// (own_player_model\Ghost\models\player\scout.mdl -> own_player_model\Ghost)
static std::filesystem::path FindPackRoot(const std::filesystem::path &mdlPath)
{
	auto cur = mdlPath.parent_path();
	for (int i = 0; i < 8 && !cur.empty(); i++, cur = cur.parent_path())
	{
		if (!_stricmp(cur.filename().string().c_str(), "models"))
			return cur.parent_path();
	}

	return {};
}

// A re-compiled player model asks for its own material names (the texture
// table names them relative to the model's $cdmaterials folders). own_player_model
// is deliberately never mounted as a search path, so those materials would be
// unfindable and the model would render untextured. Copy the pack's material
// folders (the ones the .mdl itself lists) into the mounted user_models tree -
// it only ever adds files (never overwrites), so stock materials stay untouched
// and every other player keeps rendering the stock models.
static int CopyEntryMaterials(const ModelEntry_t &entry, const std::filesystem::path &userModels, const char *pszLabel)
{
	const auto packRoot = FindPackRoot(entry.m_fsPath);
	if (packRoot.empty())
		return 0;

	const auto dirMaterials = packRoot / "materials";
	std::error_code ecExists;
	if (!std::filesystem::exists(dirMaterials, ecExists))
		return 0;

	int nCopied = 0;
	for (const auto &strCd : ReadCdmaterials(entry.m_fsPath))
	{
		// normalize the search folder ("models\player\scout\") into a relative
		// path; an empty root would copy the whole materials tree, so it is skipped
		std::string strSub = strCd;
		std::replace(strSub.begin(), strSub.end(), '\\', '/');
		while (!strSub.empty() && (strSub.front() == '/' || strSub.front() == ' '))
			strSub.erase(strSub.begin());
		while (!strSub.empty() && (strSub.back() == '/' || strSub.back() == ' '))
			strSub.pop_back();
		if (strSub.empty() || strSub.find("..") != std::string::npos)
			continue;

		const auto srcRoot = dirMaterials / std::filesystem::path(strSub);
		const auto destRoot = userModels / "materials" / std::filesystem::path(strSub);

		std::error_code ec;
		for (std::filesystem::recursive_directory_iterator it(srcRoot, ec), end; it != end && !ec; it.increment(ec))
		{
			if (!it->is_regular_file(ec))
				continue;

			const auto strExt = it->path().extension().string();
			if (_stricmp(strExt.c_str(), ".vmt") && _stricmp(strExt.c_str(), ".vtf"))
				continue;

			const auto destFile = destRoot / it->path().lexically_relative(srcRoot);
			std::filesystem::create_directories(destFile.parent_path(), ec);

			std::error_code ecCopy;
			// skip_existing: never replace anything already in user_models - this
			// copy must stay purely additive
			std::filesystem::copy_file(it->path(), destFile, std::filesystem::copy_options::skip_existing, ecCopy);
			if (!ecCopy)
				nCopied++;
		}
	}

	if (nCopied > 0)
		I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom models: copied %i material file(s) for %s\n", nCopied, pszLabel);

	return nCopied;
}

// copies the .mdl plus the render sidecars that sit next to it (.vvd/.vtx/.phy/
// .ani) to <selfDir>/<pszDestStem><ext>, and validates the minimum set first
static bool CopyModelFiles(const ModelEntry_t &entry, const std::filesystem::path &selfDir, const char *pszDestStem)
{
	static constexpr const char *pszSidecars[] = { ".vvd", ".dx80.vtx", ".dx90.vtx", ".sw.vtx", ".phy", ".ani" };

	std::vector<std::pair<std::filesystem::path, std::filesystem::path>> vecSidecars;
	bool bHasVvd = false;
	bool bHasVtx = false;

	for (const char *pszExt : pszSidecars)
	{
		const auto srcSidecar = entry.m_fsPath.parent_path() / (entry.m_fsPath.stem().string() + pszExt);
		const auto destSidecar = selfDir / (std::string(pszDestStem) + pszExt);

		std::error_code ecExists;
		if (!std::filesystem::exists(srcSidecar, ecExists) || srcSidecar == destSidecar)
			continue;

		if (!_stricmp(pszExt, ".vvd"))
			bHasVvd = true;
		else if (!_stricmp(pszExt, ".dx90.vtx"))
			bHasVtx = true;

		vecSidecars.push_back({ srcSidecar, destSidecar });
	}

	// bail before copying anything if the source doesn't carry the minimum
	// render data
	if (!bHasVvd || !bHasVtx)
	{
		I::CVar->ConsoleColorPrintf({ 255, 70, 70, 255 }, "[Necromancer] custom models: %s is missing its %s (needed for rendering)\n",
			entry.m_strName.c_str(), bHasVvd ? ".dx90.vtx" : ".vvd");
		return false;
	}

	std::error_code ec;
	std::filesystem::create_directories(selfDir, ec);

	// The self copy keeps the assignment working even if the source pack gets
	// reorganized, and - more importantly - the custom path never shadows the
	// stock models/player/*.mdl files, which is what lets everyone else stay
	// stock while only the local player swaps.
	const auto destMdl = selfDir / (std::string(pszDestStem) + ".mdl");
	std::filesystem::copy_file(entry.m_fsPath, destMdl, std::filesystem::copy_options::overwrite_existing, ec);
	if (ec)
	{
		I::CVar->ConsoleColorPrintf({ 255, 70, 70, 255 }, "[Necromancer] custom models: could not copy %s (%s)\n", entry.m_strName.c_str(), ec.message().c_str());
		return false;
	}

	for (const auto &tSidecar : vecSidecars)
	{
		std::error_code ecSidecar;
		std::filesystem::copy_file(tSidecar.first, tSidecar.second, std::filesystem::copy_options::overwrite_existing, ecSidecar);
		if (ecSidecar)
		{
			I::CVar->ConsoleColorPrintf({ 255, 70, 70, 255 }, "[Necromancer] custom models: could not copy %s (%s)\n", tSidecar.second.filename().string().c_str(), ecSidecar.message().c_str());
			return false;
		}
	}

	return true;
}

void CCustomModels::AssignPackArms(int nClass, const ModelEntry_t &entry)
{
	const char *pszClass = GetClassName(nClass);
	const char *pszArmsStock = GetClassArmsStockName(nClass);
	std::string *pstrArmsPath = GetClassArmsPathVar(nClass);
	if (!pszClass || !pszArmsStock || !pstrArmsPath)
		return;

	// hands picked explicitly live under a reserved hands_<class>_ name - a
	// re-assigned body must never clobber or clear them
	if (!pstrArmsPath->empty() && pstrArmsPath->rfind("models/necromancer/self/hands_", 0) == 0)
		return;

	// first-person hands live somewhere under the pack's models tree under
	// their stock name; hands are optional, a pack without them keeps stock
	const auto packRoot = FindPackRoot(entry.m_fsPath);
	std::filesystem::path srcArms;
	if (!packRoot.empty())
	{
		std::error_code ec;
		for (std::filesystem::recursive_directory_iterator it(packRoot / "models", ec), end; it != end && !ec; it.increment(ec))
		{
			if (it->is_directory(ec))
			{
				if (it.depth() >= 6)
					it.disable_recursion_pending();
				continue;
			}

			if (!it->is_regular_file(ec))
				continue;

			if (!_stricmp(it->path().filename().string().c_str(), pszArmsStock))
			{
				srcArms = it->path();
				break;
			}
		}
	}

	if (srcArms.empty())
	{
		pstrArmsPath->clear();
		return;
	}

	const ModelEntry_t entryArms { srcArms, srcArms.filename().string() };
	const auto userModels = U::Storage->GetWorkFolder() / "user_models";

	if (!CopyModelFiles(entryArms, userModels / "models" / "necromancer" / "self", entryArms.m_fsPath.stem().string().c_str()))
	{
		pstrArmsPath->clear();
		return;
	}

	// the hands' textures usually sit in the same pack folders as the body's
	CopyEntryMaterials(entryArms, userModels, pszClass);

		*pstrArmsPath = "models/necromancer/self/" + entryArms.m_fsPath.stem().string() + ".mdl";
		m_astrArmsSource[nClass] = entryArms.m_strName;
		I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom models: %s assigned (from %s)\n", pszArmsStock, entryArms.m_strName.c_str());
}

bool CCustomModels::AssignToClass(int nClass, const ModelEntry_t &entry)
{
	const char *pszClass = GetClassName(nClass);
	if (!pszClass)
		return false;

	std::string *pstrPath = GetClassPathVar(nClass);
	if (!pstrPath)
		return false;

	const auto &workFolder = U::Storage->GetWorkFolder();
	const auto userModels = workFolder / "user_models";
	const auto selfDir = userModels / "models" / "necromancer" / "self";
	const auto destMdl = selfDir / (std::string(pszClass) + ".mdl");
	const bool bIsSelfCopy = entry.m_fsPath == destMdl;

	if (!bIsSelfCopy && !CopyModelFiles(entry, selfDir, pszClass))
		return false;

	// drop any swap that is still on the entity so the next apply starts from
	// the stock model again
	if (const auto pLocal = H::Entities->GetLocal())
		RestoreEntity(pLocal, m_Cache[nClass]);

	*pstrPath = std::string("models/necromancer/self/") + pszClass + ".mdl";
	ResetCacheEntry(m_Cache[nClass]);
	m_astrBodySource[nClass] = entry.m_strName;

	// bring the pack's own materials along, untextured otherwise
	CopyEntryMaterials(entry, userModels, pszClass);

	// a pack that ships the class's first-person hands gets them swapped in
	// too, hands stay stock otherwise
	AssignPackArms(nClass, entry);

	// the picker's highlight follows at once, not at its next timed scan
	m_bEntriesDirty = true;

	// assigning something is an explicit request - switch the feature on so a
	// fresh install renders right away instead of needing a second checkbox
	if (!CFG::CustomModels_Active)
	{
		CFG::CustomModels_Active = true;
		I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom models: enabled (was off in the menu)\n");
	}

	I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom models: %s assigned (from %s)\n", pszClass, entry.m_strName.c_str());
	return true;
}

bool CCustomModels::AssignHandsToClass(int nClass, const ModelEntry_t &entry)
{
	const char *pszClass = GetClassName(nClass);
	std::string *pstrArmsPath = GetClassArmsPathVar(nClass);
	if (!pszClass || !pstrArmsPath)
		return false;

	// the copy gets a reserved name so an explicit pick can be told apart from
	// the pack's automatic arms later on (a re-assigned body must not clobber
	// or clear an explicit pick)
	const auto userModels = U::Storage->GetWorkFolder() / "user_models";
	const std::string strDestStem = std::string("hands_") + pszClass + "_" + entry.m_fsPath.stem().string();

	if (!CopyModelFiles(entry, userModels / "models" / "necromancer" / "self", strDestStem.c_str()))
		return false;

	// the hands' textures usually sit in the same pack folders as the model's
	CopyEntryMaterials(entry, userModels, pszClass);

	// drop any swap that is still on the hands so the next apply starts from
	// the stock model again
	if (const auto pLocal = H::Entities->GetLocal())
		if (const auto pArms = FindArmsEntity(pLocal, nClass, GetClassArmsStockName(nClass)))
			RestoreEntity(pArms, m_ArmsCache[nClass]);

	*pstrArmsPath = "models/necromancer/self/" + strDestStem + ".mdl";
	ResetCacheEntry(m_ArmsCache[nClass]);
	m_astrArmsSource[nClass] = entry.m_strName;

	// assigning something is an explicit request - switch the feature on so a
	// fresh install renders right away instead of needing a second checkbox
	if (!CFG::CustomModels_Active)
	{
		CFG::CustomModels_Active = true;
		I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom models: enabled (was off in the menu)\n");
	}

	// the picker's highlight follows at once, not at its next timed scan
	m_bEntriesDirty = true;

	I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom models: hands for %s assigned (from %s)\n", pszClass, entry.m_strName.c_str());
	return true;
}

void CCustomModels::ClearClass(int nClass)
{
	if (std::string *pstrPath = GetClassPathVar(nClass))
	{
		pstrPath->clear();
		m_astrBodySource[nClass].clear();
		if (const auto pLocal = H::Entities->GetLocal())
			RestoreEntity(pLocal, m_Cache[nClass]);
		ResetCacheEntry(m_Cache[nClass]);
	}

	// clearing a class is explicit removal - the hands go with it, whoever
	// assigned them (the pack's automatic arms or an explicit pick). With only
	// the body cleared, a still-set arms path kept re-applying the custom hands
	// on every tick, which looked exactly like a clear that did nothing
	ClearHands(nClass);

	m_bEntriesDirty = true; // the picker's highlight follows at once
}

void CCustomModels::ClearHands(int nClass)
{
	if (std::string *pstrArms = GetClassArmsPathVar(nClass))
	{
		pstrArms->clear();
		m_astrArmsSource[nClass].clear();

		if (const auto pLocal = H::Entities->GetLocal())
			if (const auto pArms = FindArmsEntity(pLocal, nClass, GetClassArmsStockName(nClass)))
				RestoreEntity(pArms, m_ArmsCache[nClass]);

		ResetCacheEntry(m_ArmsCache[nClass]);
		m_bEntriesDirty = true; // the picker's highlight follows at once
	}
}

void CCustomModels::Invalidate()
{
	const auto pLocal = H::Entities->GetLocal();

	// only the current class's swap can be live on the hands - find it once
	// before the caches are reset
	C_BaseEntity *pArmsBase = nullptr;
	if (pLocal)
	{
		const int nClass = pLocal->m_iClass();
		if (nClass >= 1 && nClass <= 9)
			pArmsBase = FindArmsEntity(pLocal, nClass, GetClassArmsStockName(nClass));
	}

	for (int n = 1; n <= 9; n++)
	{
		if (pLocal)
			RestoreEntity(pLocal, m_Cache[n]);
		if (pArmsBase)
			RestoreEntity(pArmsBase, m_ArmsCache[n]);

		ResetCacheEntry(m_Cache[n]);
		ResetCacheEntry(m_ArmsCache[n]);
	}

	// the HUD dummy belongs to the HUD element, which is torn down and rebuilt
	// around level changes - never reuse the pointers across one. The stock
	// model pointers belong to the level that just ended
	m_pPendingFollower = nullptr;
	m_pPendingFollowerVTable = nullptr;
	m_nPendingFollowerStock = 0;
	m_pAppliedFollower = nullptr;
	m_pAppliedFollowerVTable = nullptr;
	m_nAppliedFollowerStock = 0;
	m_pClassStockModel = nullptr;
	m_pClassStockModelHwm = nullptr;

	// panels: put their stock handle back before the level's models die (the
	// engine flushes dynamic models here - r_flushlod included - and a panel
	// still pointing at ours would hold a freed model), then forget them: they
	// are torn down and rebuilt around level changes just like the dummy, and
	// the status line belongs to the level too. Only a panel whose holder still
	// reads ours is touched - one the game re-pointed meanwhile (a disguise)
	// has nothing of ours on it
	for (auto &entry : m_aPanelFollowers)
	{
		if (entry.m_pPanel && entry.m_nStockHandle != entry.m_nCurrentHandle
			&& *reinterpret_cast<void **>(entry.m_pPanel) == entry.m_pVTable
			&& *reinterpret_cast<const uint16_t *>(reinterpret_cast<uintptr_t>(entry.m_pPanel) + 0x5D0) == entry.m_nCurrentHandle)
		{
			// while the feature is off or the cache is already empty the hook
			// lets the stock handle straight through
			Signatures::CTFPlayerModelPanel_SetModelInt.Call<void>(entry.m_pPanel, entry.m_nStockHandle, nullptr);
		}

		entry = {};
	}

	m_bPanelSwappedLine = false;
}

void CCustomModels::ResetCacheEntry(ModelCache_t &cache)
{
	// drop our engine reference first - the entry index only stays valid while
	// the dynamic model is referenced, and an unreferenced one never loads
	if (cache.m_nIndex < -1 && cache.m_bQueued && I::ModelInfoClient)
		I::ModelInfoClient->ReleaseDynamicModel(cache.m_nIndex);

	// the stock model index survives the reset: a re-assign resets the entry
	// mid-swap, and the new model streams in while the entity is still on the
	// OLD custom model - it never visits stock in between, so the next apply
	// cannot recapture, and a clear after that would have had no restore
	// target (the hands would have stuck on the custom model for good). The
	// capture re-freshens on the next apply that starts from stock, so a stale
	// one after a level change heals itself
	const int nStockIndex = cache.m_nStockIndex;

	cache = {};
	cache.m_nStockIndex = nStockIndex;
}

// the game's own C_BaseAnimating::SetModelByIndex: writes m_nModelIndex and,
// when the model pointer really changed, runs the full engine switch - it
// re-resolves the dynamic model reference, rebuilds the cached CStudioHdr and
// bone arrays and resets the attached effects. With the model pointer already
// equal it returns right at its compare, before any of that (client.dll: the
// je straight after "cmp GetModel(index), m_pModel"), which is what makes the
// repeated network re-asserts free once RemapModelIndex keeps the index ours.
void CCustomModels::ApplyEntityModel(C_BaseEntity *pEntity, ModelCache_t &cache)
{
	// m_nIndex >= -1 means there is no dynamic handle to apply - RegisterDynamicModel
	// refuses -1 and up, success is an odd negative (-3 - 2*slot, see ResolveCache)
	if (!pEntity || cache.m_nIndex >= -1 || !cache.m_pModel || !Signatures::CBaseAnimating_SetModelByIndex.Get())
		return;

	// m_nModelIndex is a networked short - compare the low 16 bits only
	const short nCurrent = static_cast<short>(pEntity->m_nModelIndex() & 0xFFFF);
	const bool bOnOurModel = pEntity->GetModel() == cache.m_pModel;

	// whatever the game itself last put on the entity is the stock model to map
	// from (and to fall back to on unassign) - the model pointer decides, since
	// the prediction copy rewrites the raw index every tick
	if (!bOnOurModel && nCurrent > 0)
		cache.m_nStockIndex = nCurrent;

	if (nCurrent == static_cast<short>(cache.m_nIndex) && bOnOurModel)
		return;

	// the flag has to be up before the call: this goes through the hook, which
	// must pass our own index through untouched
	const bool bFirstApply = !cache.m_bApplied;
	cache.m_bApplied = true;
	Signatures::CBaseAnimating_SetModelByIndex.Call<void>(pEntity, cache.m_nIndex);

	// one status line per applied swap - which entity actually took the model
	// (entity 0 = the HUD's class panel dummy, it is not in the entity list)
	// is the first thing to check when something on screen stays stock
	if (bFirstApply)
		I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom models: model swapped onto entity %i\n", pEntity->entindex());
}

void CCustomModels::RestoreEntity(C_BaseEntity *pEntity, ModelCache_t &cache)
{
	// drop the mapping first - this stock switch goes through the same hook
	// and must not be translated back into the custom index
	cache.m_bApplied = false;

	if (!pEntity || cache.m_nIndex >= -1 || cache.m_nStockIndex <= 0 || !Signatures::CBaseAnimating_SetModelByIndex.Get())
		return;

	const short nCurrent = static_cast<short>(pEntity->m_nModelIndex() & 0xFFFF);

	// the networked field and the model pointer can disagree for a moment
	// (prediction restores the field before the re-assert through the hook has
	// run) - the pointer is what is actually rendered, so it counts as ours
	// too. Keyed on the field alone, a clear landing in that window would skip
	// the restore and leave the custom model stuck on the entity
	if (nCurrent != static_cast<short>(cache.m_nIndex) && pEntity->GetModel() != cache.m_pModel)
		return; // already switched away (network, respawn or another class)

	Signatures::CBaseAnimating_SetModelByIndex.Call<void>(pEntity, cache.m_nStockIndex);
}

bool CCustomModels::ApplyFollowerModel(C_BaseEntity *pEntity, ModelCache_t &cache)
{
	if (!pEntity || cache.m_nIndex >= -1 || !cache.m_pModel || !Signatures::CBaseAnimating_SetModelByIndex.Get())
		return false;

	const short nCurrent = static_cast<short>(pEntity->m_nModelIndex() & 0xFFFF);
	const bool bOnOurModel = pEntity->GetModel() == cache.m_pModel;

	if (nCurrent == static_cast<short>(cache.m_nIndex) && bOnOurModel)
		return false;

	// no stock index is captured and m_bApplied is not touched here on purpose:
	// both belong to the local player entity (the stock capture holds the
	// disguise model while a spy is disguised, the flag IS the body's mapping on
	// this shared cache slot). The switch itself goes through the hook, which
	// lets a dynamic index through untouched, and the dummy's own later
	// switches are remapped through the applied-follower tracking.
	Signatures::CBaseAnimating_SetModelByIndex.Call<void>(pEntity, cache.m_nIndex);
	return true;
}

void CCustomModels::RestoreFollower(C_BaseEntity *pEntity, int nStock)
{
	// NOT RestoreEntity: that one drops m_bApplied, which is the local player
	// body's mapping too (same cache slot) - dropping it here would let the
	// prediction system's next re-assert flip the body back to stock. The dummy
	// is simply put back on the model it arrived on when it was caught - the
	// plain or the hwm class model, whichever the panel had asked for.
	// RemapModelIndex does not translate that switch, since the feature (or
	// its HUD option) is off or the body unassigned.
	if (nStock <= 0 || !Signatures::CBaseAnimating_SetModelByIndex.Get())
		return;

	Signatures::CBaseAnimating_SetModelByIndex.Call<void>(pEntity, nStock);
}

// true while pEntity is still the object whose vtable was stored with it
static bool IsSameObject(C_BaseEntity *pEntity, const void *pVTable)
{
	return pEntity && pVTable && *reinterpret_cast<void **>(pEntity) == pVTable;
}

void CCustomModels::CatchFollower(int nClass, const ModelRenderInfo_t &pInfo)
{
	// Fallback for a panel whose one model switch happened while nothing was
	// catching (feature off at the time, or assigned mid-game): anything drawn
	// with the local player's stock class model that is NOT a listed entity is
	// a panel dummy showing the class. Cheap outs first - this runs for every
	// model draw in the frame - and the model compare is a pointer compare
	// against the class's two stock body models resolved once per tick
	// (OnTick): the plain one and the hwm one (see GetClassStockModelIndex)
	if (!CFG::CustomModels_Hud || m_pAppliedFollower || !pInfo.pRenderable)
		return;

	if (!((m_pClassStockModel && pInfo.pModel == m_pClassStockModel) || (m_pClassStockModelHwm && pInfo.pModel == m_pClassStockModelHwm)))
		return;

	// only worth a look once the body is actually on the custom model
	const ModelCache_t &cache = m_Cache[nClass];
	if (!cache.m_bApplied || cache.m_nIndex >= -1 || !cache.m_pModel)
		return;

	// the object is mid-draw, so the interface walk and the class query are
	// safe here (only draws on the local class's stock models get this far:
	// the dummy and players on the same class). A real entity has a client
	// class, the plain-new'd panel model was never registered and has none
	const auto pEntity = pInfo.pRenderable->GetIClientUnknown()->GetBaseEntity();
	if (!pEntity || pEntity->GetClassId() != static_cast<ETFClassIds>(0))
		return;

	m_pPendingFollower = pEntity;
	m_pPendingFollowerVTable = *reinterpret_cast<void **>(pEntity);

	// it is mid-draw on its stock model, so the index it carries now is the one
	// to put back on it later
	m_nPendingFollowerStock = static_cast<short>(pEntity->m_nModelIndex() & 0xFFFF);
}

void CCustomModels::ApplyPendingFollower()
{
	const auto pLocal = H::Entities->GetLocal();
	if (!pLocal)
		return;

	ModelCache_t &cache = m_Cache[pLocal->m_iClass()];

	// the dummy we swapped before has to follow the feature and its HUD option
	// being unchecked and the body being unassigned, even while the HUD is not
	// drawing it (the panel is hidden by cl_hud_playerclass_use_playermodel 0
	// and the HUD toggles)
	if (m_pAppliedFollower)
	{
		if (!IsSameObject(m_pAppliedFollower, m_pAppliedFollowerVTable))
		{
			// gone (HUD rebuilt, level change) - drop it rather than touch it
			m_pAppliedFollower = nullptr;
			m_pAppliedFollowerVTable = nullptr;
		}
		else if (!CFG::CustomModels_Active || !CFG::CustomModels_Hud || !cache.m_pModel || cache.m_nIndex >= -1)
		{
			RestoreFollower(m_pAppliedFollower, m_nAppliedFollowerStock);
			m_pAppliedFollower = nullptr;
			m_pAppliedFollowerVTable = nullptr;
		}
	}

	// the dummy caught at its last stock switch (RemapModelIndex) or draw
	// (CatchFollower). It STAYS pending until the model is in: the panel only
	// points it at the class model on class changes, which usually happen
	// while the custom model is still streaming - so the catch is normally
	// made before there is anything to swap in
	C_BaseEntity *pEntity = m_pPendingFollower;
	if (!pEntity)
		return;

	// a freed-and-reused block would carry some other object's vtable by now,
	// so the stored vtable is checked before the pointer is ever dereferenced
	if (!IsSameObject(pEntity, m_pPendingFollowerVTable))
	{
		m_pPendingFollower = nullptr;
		m_pPendingFollowerVTable = nullptr;
		return;
	}

	// not ready yet (model still loading, feature or its HUD option just
	// unchecked) - keep it pending: the body apply raises the flag the next
	// tick at the earliest
	if (!CFG::CustomModels_Active || !CFG::CustomModels_Hud || !cache.m_bApplied || cache.m_nIndex >= -1 || !cache.m_pModel)
		return;

	m_pPendingFollower = nullptr;
	m_pPendingFollowerVTable = nullptr;

	// once swapped, the dummy stays known so it gets its stock model back when
	// the feature is unchecked (its later switches are remapped by
	// RemapModelIndex on its class model name either way)
	if (ApplyFollowerModel(pEntity, cache))
		I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom models: model swapped onto the HUD class panel\n");

	m_pAppliedFollower = pEntity;
	m_pAppliedFollowerVTable = *reinterpret_cast<void **>(pEntity);
	m_nAppliedFollowerStock = m_nPendingFollowerStock;
}

// the class panel's own model switch (the hooked CTFPlayerModelPanel::
// SetModelInt): the stock class model it is handed - plain or hwm - maps to
// the assigned custom one while the HUD option is on. The panel is tracked
// from the moment it is seen on a stock class model, whatever the order of the
// model load, the option toggles and the class changes - the tick pump needs
// the pointer in every one of those states
int CCustomModels::RemapPanelModelIndex(void *pPanel, int nModelIndex)
{
	// the panel speaks MDLCACHE HANDLES, not networked model indexes: its
	// SetModel resolves the model NAME through mdlcache FindMDL and hands the
	// 16-bit handle here, the holder stores it and its painter resolves it
	// back through mdlcache every frame. A handle is a dense little index into
	// the cache's own table (0 is a real one; only 0xFFFF - never set - is
	// invalid), and it has nothing to do with a modelinfo precache index:
	// reading one through GetModel looks up an unrelated model, which is why
	// the panel never matched by index. Negatives never arrive (the game
	// zero-extends); our own handle does, through the pump's pushes
	if (nModelIndex < 0 || nModelIndex >= MDLHANDLE_INVALID || !pPanel || !I::MDLCache)
		return nModelIndex;

	if (G::bLevelTransition || !I::EngineClient->IsInGame())
		return nModelIndex;

	const auto pLocal = H::Entities->GetLocal();
	if (!pLocal)
		return nModelIndex;

	const int nClass = pLocal->m_iClass();
	if (nClass < 1 || nClass > 9)
		return nModelIndex;

	// ours: the tick pump switches the panel onto the custom handle through
	// this same function, and that push must pass untouched - tracked as a
	// stock switch it would overwrite the panel's restore target. The handle is
	// compared exactly, so nothing depends on how the cache spells the path
	if (nModelIndex == GetCustomHandle(m_Cache[nClass]))
		return nModelIndex;

	// the class's stock body model - plain or hwm - is identified by the
	// model's FILE name (IsClassBodyName), read out of the handle through
	// mdlcache's own name table. The file name covers both stock variants and
	// whatever path a custom HUD scheme names; our own self path fails the
	// check, and so does every other class's model
	if (!IsClassBodyName(I::MDLCache->GetModelName(MDLHandle_t(nModelIndex)), nClass))
		return nModelIndex; // another class's model (a menu preview, a disguise) - the panel keeps it

	// remember the panel - a class body model is going on it, which is exactly
	// what a follower is taken in for (see kMaxPanelFollowers) - together with
	// the stock handle it arrives on, the one to put back when the feature (or
	// its HUD option) goes off. The stored vtable is matched before an entry
	// is used: a freed-and-reused block would carry some other object's vtable
	const auto pVTable = *reinterpret_cast<void **>(pPanel);
	TrackPanel(pPanel, pVTable);

	PanelFollower_t *pEntry = nullptr;
	for (auto &entry : m_aPanelFollowers)
	{
		if (entry.m_pPanel == pPanel && entry.m_pVTable == pVTable)
		{
			pEntry = &entry;
			break;
		}
	}

	if (pEntry)
	{
		pEntry->m_nStockHandle = nModelIndex;
		pEntry->m_nCurrentHandle = nModelIndex; // nothing translated (yet)
	}

	if (!CFG::CustomModels_Active || !CFG::CustomModels_Hud)
		return nModelIndex;

	const MDLHandle_t hCustom = GetCustomHandle(m_Cache[nClass]);
	if (hCustom == MDLHANDLE_INVALID)
		return nModelIndex; // not loaded (yet), or gone with its level - the pump pushes it once it is in

	if (pEntry)
		pEntry->m_nCurrentHandle = hCustom;

	// one status line per level - the fingerprint that the panel swap engaged
	if (!m_bPanelSwappedLine)
	{
		m_bPanelSwappedLine = true;
		I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom models: model swapped onto the 3D class panel\n");
	}

	return hCustom;
}

// called from the CTFPlayerModelPanel::OnThink hook every frame the panel is
// visible and from its SetToPlayerClass hook at every class switch (both in
// Hooks/CTFPlayerModelPanel_SetModelInt.cpp). The SetToPlayerClass hook runs
// on a CTFPlayerModelPanel for certain; the OnThink one does NOT - its
// implementation is shared with the rank badge panels, so the vtable is only
// remembered after the object itself is proven (IsClassPanelInstance) - which
// is what later lets the pump tell a class panel from an item panel that
// merely shares the model switch - and the panel goes into the tracker
// whatever it currently shows.
// The class-update path is a change detector (CTFHudPlayerStatus's OnThink
// re-runs SetToPlayerClass - the only thing that drives SetModelInt - solely
// when the local player's class, disguise state or the panel's visibility
// actually changed, and the only other trigger is the HudSpyDisguiseFadeIn/Out
// message). A panel whose one SetModelInt ran before the injection, or while
// nothing was tracking, therefore never reaches RemapPanelModelIndex at all;
// remembering it here is what lets the tick pump find (and later swap) it
void CCustomModels::SightClassPanel(void *pPanel)
{
	if (!pPanel)
		return;

	const auto pVTable = *reinterpret_cast<void **>(pPanel);

	// only a panel PROVEN to be a CTFPlayerModelPanel plants its vtable here.
	// The OnThink hook also fires on the rank badge panels - their OnThink is
	// the very same function (see IsClassPanelInstance) - and registering
	// theirs would let the pump run the class panel's SetToPlayerClass on
	// them, which is what crashed: its chain hands the object's +0xEE0 to
	// modelinfo as a model load listener, and on a rank badge panel that field
	// is uninitialized memory
	if (!IsClassPanel(pVTable) && IsClassPanelInstance(pPanel))
	{
		for (auto &pKnown : m_arrClassPanelVTables)
		{
			if (!pKnown)
			{
				pKnown = pVTable;
				break;
			}
		}
	}

	TrackPanel(pPanel, pVTable);
}

// called from the CTFPlayerModelPanel::SetModelInt hook before anything else.
// RemapPanelModelIndex bails out before its own tracking while the level is
// still coming up (no local player yet, level transition, not in game) - and
// the in-game class panel's one and only model switch happens exactly there:
// its spawn-time SetToPlayerClass runs during the map load. So the panel has
// to be taken in here. But NOT everything passing through is taken in: the
// hooked switch is CModelPanel::SetModelInt, one function for every model
// panel in the game (weapon selection cells, backpack items, menu ads, rank
// badges - see kMaxPanelFollowers). The handle the game is about to put on
// the panel decides: a class panel is always taken, anything else only when
// a class body model is going on it. Item switches cost nothing more
void CCustomModels::SightPanel(void *pPanel, int nHandle)
{
	if (!pPanel)
		return;

	const auto pVTable = *reinterpret_cast<void **>(pPanel);
	if (!IsClassPanel(pVTable) && !IsClassBodyHandle(nHandle))
		return;

	TrackPanel(pPanel, pVTable);
}

void CCustomModels::ApplyPanelFollowers()
{
	// nothing moves until a class panel has identified itself through one of
	// its own hooks (SightClassPanel): a class panel given the bare handle
	// swap draws nothing and the pump would then keep it there ("already on
	// ours") - and nothing of ours can be on any panel yet, the pushes are
	// what put it there
	if (!m_arrClassPanelVTables[0])
		return;

	const auto pLocal = H::Entities->GetLocal();

	int nClass = 0;
	bool bShowCustom = false;
	ModelCache_t *pCache = nullptr;
	if (pLocal)
	{
		nClass = pLocal->m_iClass();
		if (CFG::CustomModels_Active && CFG::CustomModels_Hud && nClass >= 1 && nClass <= 9)
		{
			pCache = &m_Cache[nClass];
			bShowCustom = pCache->m_pModel && pCache->m_nIndex < -1;
		}
	}

	// the custom model's mdlcache handle - the space the panel's holder speaks
	// (entities use the networked model index, the panel does not)
	MDLHandle_t hCustom = MDLHANDLE_INVALID;
	if (bShowCustom)
	{
		hCustom = GetCustomHandle(*pCache);
		bShowCustom = hCustom != MDLHANDLE_INVALID;
	}

	// the one kind of panel that gets the game's own class switch: one PROVEN
	// to be a CTFPlayerModelPanel twice over - its vtable came through the
	// class panel's own hooks (see m_arrClassPanelVTables) and the object
	// carries the constructor-planted listener sub-object
	// (IsClassPanelInstance - the OnThink hook alone proves nothing, the rank
	// badge panels share that hook). SetToPlayerClass re-runs the
	// whole class switch on the panel: the model name lookup lands in
	// SetModelInt (our hook remaps it onto the custom handle) and the pose
	// parameters, render angles, sequence setup and hwm variant are rebuilt
	// around the new model. A bare SetModelInt rebuilds only the studio
	// wrapper - every other piece of per-class state stayed sized for the
	// stock model, and the panel drew nothing (a T-posed scout on the way
	// back). On a panel of any other class sharing the switch (an item panel
	// showing a class body) the class switch must never run: it writes
	// CTFPlayerModelPanel fields such an object does not have - those keep the
	// raw handle swap. Whether a class panel should be switched at all (it
	// might be showing another class's body - a disguise) was decided before,
	// from the handle it holds
	const auto bUsesClassSwitch = [&](const PanelFollower_t &entry)
	{
		return IsClassPanel(entry.m_pVTable)
			&& IsClassPanelInstance(entry.m_pPanel)
			&& nClass >= 1 && nClass <= 9
			&& Signatures::CTFPlayerModelPanel_SetToPlayerClass.Get();
	};

	// the game's own class switch, in full. SetToPlayerClass on its own leaves
	// the panel on its RED state: it stores render type 2 and applies the skin
	// that goes with it (red 0, blue 1). Every owner of a class panel follows
	// it with SetRenderType(the type it wants) - the HUD and the class menu
	// pass the local player's team, 3 on BLU and 2 on RED - and that follow-up
	// is the only thing that turns a panel blue. The pump calls the switch on
	// its own, so it has to bring the owner's half along: without it a custom
	// body came up red on BLU (live-proven - the panel sat on type 2 / skin 0
	// right after the pump's switch, and on type 3 / skin 1 once the game's
	// own owner flow had re-run it). SetRenderType stores the type and
	// re-derives the body skin and every attached model's skin from it, so
	// the panel ends in exactly the state the game would have left it
	const auto SwitchPanelToClass = [&](const PanelFollower_t &entry)
	{
		Signatures::CTFPlayerModelPanel_SetToPlayerClass.Call<void>(entry.m_pPanel, nClass, true, nullptr);

		// no local player (between levels, on a menu) - no team to color by
		if (pLocal && Signatures::CTFPlayerModelPanel_SetRenderType.Get())
			Signatures::CTFPlayerModelPanel_SetRenderType.Call<void>(entry.m_pPanel, pLocal->m_iTeamNum() == TF_TEAM_BLUE ? 3 : 2);
	};

	for (auto &entry : m_aPanelFollowers)
	{
		if (!entry.m_pPanel)
			continue;

		// a freed panel carries some other object's vtable - drop those
		if (*reinterpret_cast<void **>(entry.m_pPanel) != entry.m_pVTable)
		{
			entry = {};
			continue;
		}

		// the panel's live handle, read straight out of the same 16-bit holder
		// the game's own painter resolves through mdlcache every frame (the
		// field SetModelInt writes, client.dll CTFPlayerModelPanel layout).
		// Reading it instead of remembering what we last pushed keeps the pump
		// honest about panels the game re-pointed behind our back - including
		// panels whose one and only SetModelInt ran before the hook even existed
		const int nLive = *reinterpret_cast<const uint16_t *>(reinterpret_cast<uintptr_t>(entry.m_pPanel) + 0x5D0);

		// ours by bookkeeping: the holder reads what we last gave this panel,
		// and that is not what it arrived on. It covers a stale custom handle
		// too - one from before the body was re-assigned - which no check
		// against the current model would recognize
		const bool bOurs = nLive == entry.m_nCurrentHandle && nLive != entry.m_nStockHandle;

		if (!bShowCustom)
		{
			// feature off, HUD option off, class invalid or model gone - a
			// panel still holding ours gets the handle it arrived on back. The
			// call goes through the hook, which lets the stock handle pass
			// untouched in this state
			if (bOurs)
			{
				// a real class panel gets the game's own SetToPlayerClass (it
				// lands on the stock model: the hook passes the switch through
				// while the feature or its HUD option is off); panels that are
				// not proven to be one, or never carried a class body, keep the
				// raw handle swap - see bUsesClassSwitch
				if (bUsesClassSwitch(entry))
					SwitchPanelToClass(entry);
				else
					Signatures::CTFPlayerModelPanel_SetModelInt.Call<void>(entry.m_pPanel, entry.m_nStockHandle, nullptr);

				entry.m_nCurrentHandle = entry.m_nStockHandle;
			}

			continue;
		}

		// already on ours (the push happened, or the hook remapped the switch)
		if (nLive == hCustom)
		{
			entry.m_nCurrentHandle = nLive;
			continue;
		}

		if (!bOurs)
		{
			// the panel is on the current class's stock body model - the usual
			// state, since its one SetModelInt happened at spawn or on a class
			// change, typically before our model had finished loading - identified
			// by the model's file name through mdlcache's own name table
			// (<class>.mdl, plain or hwm, whichever path the scheme used); every
			// other model (an item, another class's body - a menu preview, a
			// disguise) is left alone. A class panel holding 0xFFFF is never-set,
			// or a switch that resolved to nothing - ours goes on it all the
			// same. On any other panel an empty holder is an empty cell, not
			// "our class", and it stays empty. Whatever it held is what it goes
			// back to
			if (nLive != MDLHANDLE_INVALID)
			{
				if (!IsClassBodyName(I::MDLCache->GetModelName(MDLHandle_t(nLive)), nClass))
					continue;
			}
			else if (!IsClassPanel(entry.m_pVTable))
				continue;

			entry.m_nStockHandle = nLive; // the handle to put back when the feature goes off
		}

		if (bUsesClassSwitch(entry))
			SwitchPanelToClass(entry);
		else
		{
			// through the hook as well: our own handle passes it untouched (the
			// exact-handle check), the holder setter AddRefs it into the panel, and
			// the painter resolves it back through mdlcache every frame
			Signatures::CTFPlayerModelPanel_SetModelInt.Call<void>(entry.m_pPanel, hCustom, nullptr);
		}

		entry.m_nCurrentHandle = hCustom;

		if (!m_bPanelSwappedLine)
		{
			m_bPanelSwappedLine = true;
			I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom models: model swapped onto the 3D class panel\n");
		}
	}
}

int CCustomModels::RemapModelIndex(C_BaseEntity *pEntity, int nModelIndex)
{
	// cheap outs first: this runs for every model switch in the game, map
	// loads included, and only ever rewrites one very specific index
	if (!CFG::CustomModels_Active || nModelIndex <= 0 || !pEntity)
		return nModelIndex;

	if (G::bLevelTransition || !I::EngineClient->IsInGame())
		return nModelIndex;

	const auto pLocal = H::Entities->GetLocal();
	if (!pLocal)
		return nModelIndex;

	const int nClass = pLocal->m_iClass();
	if (nClass < 1 || nClass > 9)
		return nModelIndex;

	// only the local player's own stuff, keyed to the class they are actually
	// playing (a spy disguised as another class keeps that class's stock model,
	// since the server sends that one)
	const ModelCache_t *pCache = nullptr;
	int nStockIndex = -1; // the index the mapping is keyed on for this entity
	bool bHudDummy = false; // remembered for the tracking below
	if (pEntity == pLocal)
	{
		pCache = &m_Cache[nClass];
		nStockIndex = pCache->m_nStockIndex;
	}
	else
	{
		const auto nClassId = pEntity->GetClassId();

		// the local player's first-person hands: the server-created tf_viewmodel
		// entity m_hViewModel[0] points at. Its model IS the class's
		// c_<class>_arms rig (the first-person weapon c_model bone-merges on top
		// of it), so the class's stock arms index arrives here on every network
		// restore and weapon switch. Other players' viewmodels keep the stock
		// model.
		const bool bArms = nClassId == ETFClassIds::CTFViewModel
			&& (pEntity == pLocal->m_hViewModel().Get() || pEntity->m_hOwnerEntity().Get() == pLocal);

		// Everything else that shows the player's own class model: the local
		// player's death ragdoll (C_TFRagdoll::CreateTFRagdoll) and any generic
		// CModelPanel's dummy (CModelPanelModel::SetModel - the commentary /
		// menu model displays; the IN-GAME 3D class panel is a CTFPlayerModelPanel,
		// not an entity, and is handled by its own hook) both resolve the
		// REAL class model and switch through here. The ragdoll is keyed on the
		// class's stock index rather than the body's captured one, since that
		// one holds the disguise model while the local spy is disguised. Every
		// real player keeps whatever model the server sent them.
		//
		// The dummy is a plain-new'd CModelPanelModel with no real client class
		// (GetClassId() reads 0 for it) that is not in the entity list: the
		// panel builds a class model NAME and switches through
		// C_BaseEntity::SetModel, which resolves the index and ends in this same
		// hooked SetModelByIndex. Which name the game handed it depends on
		// mp_usehwmmodels (-1 never, 1 always, 0 - its default - by GPU): on
		// capable hardware the high-detail models/player/hwm/<class>.mdl,
		// otherwise models/player/<class>.mdl - keying it on one fixed index
		// missed the hwm case, so an unlisted object is recognized by the
		// model's FILE name instead
		// (IsClassBodyModel: <class>.mdl from any folder), and the index it
		// arrives on is kept as its own stock index. Only unlisted objects get
		// as far as the name lookup. No pointer capture is needed for the
		// switch itself, only for the tick pump to push the swap when the model
		// loads later and to put the stock model back when the feature is
		// unchecked.
		const bool bOwnRagdoll = nClassId == ETFClassIds::CTFRagdoll && pEntity->As<C_TFRagdoll>()->m_hPlayer() == pLocal;
		bHudDummy = nClassId == static_cast<ETFClassIds>(0) && CFG::CustomModels_Hud
			&& IsClassBodyModel(I::ModelInfoClient->GetModel(nModelIndex), nClass);

		if (bArms)
		{
			pCache = &m_ArmsCache[nClass];
			nStockIndex = pCache->m_nStockIndex;
		}
		else if (bOwnRagdoll)
		{
			pCache = &m_Cache[nClass];
			nStockIndex = GetClassStockModelIndex(nClass);
		}
		else if (bHudDummy)
		{
			pCache = &m_Cache[nClass];
			nStockIndex = nModelIndex; // whichever stock model the panel asked for - see above
		}
	}

	// nStockIndex <= 0 means the entity is not on the model this mapping is keyed on
	if (!pCache || !pCache->m_bApplied || pCache->m_nIndex >= -1 || nStockIndex <= 0 || nStockIndex != nModelIndex)
	{
		// the panel only points its dummy at the class model on class changes,
		// which usually happen before the custom model has finished loading -
		// remember the dummy here so the tick pump can swap it once the model
		// is in (ApplyPendingFollower re-checks everything before it touches it)
		if (bHudDummy)
		{
			// the panel has just moved this dummy onto a stock class model (a
			// new class, a HUD rebuild), so whatever swap it carried is over:
			// it is no longer the applied one and there is nothing of ours to
			// put back on it - its restore index belongs to the class it showed
			// before
			if (m_pAppliedFollower == pEntity)
			{
				m_pAppliedFollower = nullptr;
				m_pAppliedFollowerVTable = nullptr;
			}

			m_pPendingFollower = pEntity;
			m_pPendingFollowerVTable = *reinterpret_cast<void **>(pEntity);
			m_nPendingFollowerStock = nModelIndex;
		}

		return nModelIndex;
	}

	// an entry belongs to the level it was loaded in - the engine drops dynamic
	// models on a level change, and the hook can run before the first OnTick of
	// the new level has cleared the old entry. Only map while the index still
	// resolves to the model we actually loaded (the same lookup the original
	// function is about to do, so it is safe here by construction)
	if (!pCache->m_pModel || I::ModelInfoClient->GetModel(pCache->m_nIndex) != pCache->m_pModel)
		return nModelIndex;

	// the dummy is on the custom model from this switch on: keep it known so
	// its later switches keep being remapped and it gets its stock model back
	// when the feature is unchecked
	if (bHudDummy)
	{
		m_pAppliedFollower = pEntity;
		m_pAppliedFollowerVTable = *reinterpret_cast<void **>(pEntity);
		m_nAppliedFollowerStock = nModelIndex;
	}

	return pCache->m_nIndex;
}

bool CCustomModels::ShouldBlockViewModelSwitch(C_BaseEntity *pEntity, int nModelIndex)
{
	// real models are positive, engine placeholders are -1 - only our dynamic
	// registrations arrive negative (see ResolveCache)
	if (nModelIndex >= -1 || !pEntity)
		return false;

	const auto pLocal = H::Entities->GetLocal();
	if (!pLocal || pLocal->m_hViewModel().Get() != pEntity)
		return false;

	const int nClass = pLocal->m_iClass();
	if (nClass < 1 || nClass > 9)
		return true;

	// hands assigned: our own tick pump applies the arms through this very
	// call, and the prediction restores of the assigned swap are legitimate -
	// let everything through while the path exists
	const std::string *pstrArms = GetClassArmsPathVar(nClass);
	if (pstrArms && !pstrArms->empty())
		return false;

	// no hands for this class - a dynamic model on the viewmodel is a ghost
	// from a cleared assignment (see the header comment)
	return true;
}

C_BaseEntity *CCustomModels::FindArmsEntity(C_TFPlayer *pLocal, int nClass, const char *pszStockName)
{
	// the hands are the entity the local player's m_hViewModel[0] networked
	// handle points at: the server creates a tf_viewmodel per player, sets its
	// model to the class's c_<class>_arms rig and networks the handle. A name
	// scan CANNOT stand in for this - several entities carry the same arms
	// model (the off-hand viewmodel slot, every other player's viewmodels) and
	// swapping one of those leaves the visible hands stock - and the viewmodel
	// entity does not answer the owner-chain check either, so the old scan
	// never reliably landed on the rendered hands. The viewmodel is recreated
	// on weapon switches and respawns, so the entity behind the handle is
	// re-validated every tick, and a handle that now holds something else (or
	// nothing) simply finds nothing to swap.
	if (!pLocal || !pszStockName || nClass < 1 || nClass > 9)
		return nullptr;

	const auto pEntity = pLocal->m_hViewModel().Get();
	if (!pEntity || pEntity == pLocal)
		return nullptr;

	const auto isStockArms = [&](C_BaseEntity *pEntity) {
		const auto pModel = pEntity->GetModel();
		if (!pModel)
			return false;

		const char *pszName = I::ModelInfoClient->GetModelName(pModel);
		if (!pszName)
			return false;

		// our own copies live under models/necromancer/self/ and their reserved
		// names can END in the stock file name ("hands_scout_c_scout_arms.mdl"
		// ends in "c_scout_arms.mdl") - they are never the stock rig, and a
		// match on one would find hands that nothing can restore (the cache
		// does not hold them)
		if (!_strnicmp(pszName, "models/necromancer/self/", 24))
			return false;

		const size_t nName = strlen(pszName);
		const size_t nSuffix = strlen(pszStockName);
		return nName >= nSuffix && !_stricmp(pszName + nName - nSuffix, pszStockName);
	};

	const ModelCache_t &cache = m_ArmsCache[nClass];

	// either state is the hands: still on the stock arms rig, or already on
	// ours (the swap happened). The stock-name half is also what keeps the
	// stock index capture in ApplyEntityModel honest - the viewmodel carries
	// its weapon's c_model for a moment around switches, and that index must
	// never be captured as the class's stock arms index. A revert to stock
	// (level restore, a mapping that stopped matching) still names the stock
	// rig here, so the next apply just puts ours back on.
	const bool bIsHands = (cache.m_pModel && pEntity->GetModel() == cache.m_pModel) || isStockArms(pEntity);
	if (bIsHands)
		return pEntity;

	return nullptr;
}

bool CCustomModels::ResolveCache(int nClass, const char *pszLevel, const studiohdr_t *pStockHdr, ModelCache_t **ppOut, bool bArms)
{
	std::string *pstrPath = bArms ? GetClassArmsPathVar(nClass) : GetClassPathVar(nClass);
	if (!pstrPath || pstrPath->empty())
		return false;

	ModelCache_t &cache = bArms ? m_ArmsCache[nClass] : m_Cache[nClass];

	// already loaded for this level and path
	if (cache.m_pModel && cache.m_strPath == *pstrPath && cache.m_strLevel == pszLevel)
	{
		*ppOut = &cache;
		return true;
	}

	// a definitive failure sticks until the path or level changes
	if (cache.m_bFailed && cache.m_strPath == *pstrPath && cache.m_strLevel == pszLevel)
		return false;

	if (cache.m_strPath != *pstrPath || cache.m_strLevel != pszLevel)
		ResetCacheEntry(cache);

	cache.m_strPath = *pstrPath;
	cache.m_strLevel = pszLevel;

	// datacache.dll always exposes MDLCache004 in TF2; guard anyway so a
	// missing interface disables the feature instead of crashing later
	if (!I::MDLCache)
	{
		cache.m_bFailed = true;
		I::CVar->ConsoleColorPrintf({ 255, 70, 70, 255 }, "[Necromancer] custom models: MDLCache interface missing, feature unavailable\n");
		return false;
	}

	// Register the model as a client-side dynamic model - the engine's own
	// path for models that only exist locally, resolved through the mounted
	// search paths (user_models). Success returns an ODD NEGATIVE index
	// (-3 - 2*slot); -1 is the only refusal. Verified against engine.dll.
	if (cache.m_nIndex == -1)
	{
		const int nRegistered = I::ModelInfoClient->RegisterDynamicModel(pstrPath->c_str(), true);
		if (nRegistered >= -1)
		{
			cache.m_bFailed = true;
			I::CVar->ConsoleColorPrintf({ 255, 70, 70, 255 }, "[Necromancer] custom models: engine refused to load %s\n", pstrPath->c_str());
			return false;
		}

		cache.m_nIndex = nRegistered;
		cache.m_tpStart = std::chrono::steady_clock::now();
	}

	// Nothing loads until the model is referenced - AddRefDynamicModel is what
	// queues the actual load (and IsDynamicModelLoading reports false for
	// unreferenced models), so hold a reference for the life of the cache entry.
	if (!cache.m_bQueued)
	{
		I::ModelInfoClient->AddRefDynamicModel(cache.m_nIndex);
		cache.m_bQueued = true;
		I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom models: queued %s for %s\n", pstrPath->c_str(), GetClassName(nClass));
	}

	// give the model a few seconds to stream in; one that never finishes is
	// broken (missing .vvd/.vtx/.ani next to the .mdl) - fail it with a
	// message instead of retrying forever
	const auto bTimedOut = std::chrono::steady_clock::now() - cache.m_tpStart > std::chrono::seconds(8);

	auto FailLoad = [&]()
	{
		cache.m_bFailed = true;
		I::CVar->ConsoleColorPrintf({ 255, 70, 70, 255 }, "[Necromancer] custom models: %s never finished loading (missing .vvd/.vtx/.ani next to the .mdl?)\n", pstrPath->c_str());
	};

	// still streaming in - retry next frame without failing permanently
	if (I::ModelInfoClient->IsDynamicModelLoading(cache.m_nIndex))
	{
		if (bTimedOut)
			FailLoad();
		else if (!cache.m_bLoggedWaiting)
		{
			cache.m_bLoggedWaiting = true;
			I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom models: loading %s ...\n", pstrPath->c_str());
		}

		return false;
	}

	const auto pModel = I::ModelInfoClient->GetModel(cache.m_nIndex);
	if (!pModel)
	{
		cache.m_bFailed = true;
		I::CVar->ConsoleColorPrintf({ 255, 70, 70, 255 }, "[Necromancer] custom models: could not load %s (not in the mounted folders)\n", pstrPath->c_str());
		return false;
	}

	const MDLHandle_t hModel = I::ModelInfoClient->GetCacheHandle(pModel);
	if (hModel == MDLHANDLE_INVALID || I::MDLCache->IsErrorModel(hModel))
	{
		cache.m_bFailed = true;
		I::CVar->ConsoleColorPrintf({ 255, 70, 70, 255 }, "[Necromancer] custom models: %s is not a loadable model\n", pstrPath->c_str());
		return false;
	}

	auto pHdr = I::ModelInfoClient->GetStudiomodel(pModel);
	// hardware data can be briefly unavailable while it streams in; retry next
	// frame without failing permanently
	auto pHw = pHdr ? I::MDLCache->GetHardwareData(hModel) : nullptr;
	if (!pHdr || !pHw)
	{
		if (bTimedOut)
			FailLoad();

		return false;
	}

	// The custom model fully replaces the class model on the local entity, so
	// the rigs have to match: same bone count, same names in the same order.
	// A mismatch falls back to stock instead of rendering a mangled model.
	if (pStockHdr && pStockHdr->numbones != pHdr->numbones)
	{
		cache.m_bFailed = true;
		I::CVar->ConsoleColorPrintf({ 255, 70, 70, 255 }, "[Necromancer] custom models: %s has %i bones, the class needs %i (not built on the class skeleton)\n", pstrPath->c_str(), pHdr->numbones, pStockHdr->numbones);
		return false;
	}

	if (pStockHdr)
	{
		for (int n = 0; n < pStockHdr->numbones; n++)
		{
			if (_stricmp(pStockHdr->pBone(n)->pszName(), pHdr->pBone(n)->pszName()))
			{
				cache.m_bFailed = true;
				I::CVar->ConsoleColorPrintf({ 255, 70, 70, 255 }, "[Necromancer] custom models: %s bone %i does not match the class skeleton\n", pstrPath->c_str(), n);
				return false;
			}
		}

		// The engine sizes the entity's flex-weight array from the model it
		// precached (stock), so a custom header asking for more flexes than
		// stock would read past it. Fewer is fine - the loop just runs fewer
		// times.
		if (pHdr->numflexdesc > pStockHdr->numflexdesc)
		{
			cache.m_bFailed = true;
			I::CVar->ConsoleColorPrintf({ 255, 70, 70, 255 }, "[Necromancer] custom models: %s has %i flexes, the class needs %i (face rig too different)\n", pstrPath->c_str(), pHdr->numflexdesc, pStockHdr->numflexdesc);
			return false;
		}
	}

	cache.m_pModel = pModel;
	cache.m_pStudioHdr = pHdr;
	cache.m_pStudioHWData = pHw;

	I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom models: loaded %s for %s\n", pstrPath->c_str(), GetClassName(nClass));

	*ppOut = &cache;
	return true;
}

void CCustomModels::OnTick()
{
	if (G::bLevelTransition || !I::EngineClient->IsInGame())
		return;

	const auto pLocal = H::Entities->GetLocal();
	if (!pLocal)
		return;

	// the HUD dummy captured at its last stock switch or draw (also on the
	// inactive path: it has to get its stock model back when the feature gets
	// unchecked)
	ApplyPendingFollower();

	// the class panels likewise: push the swap in when the model is ready and
	// put the stock index back when it is not (both paths)
	ApplyPanelFollowers();

	// unchecked: put the stock models back on the local entity (the caches
	// stay warm, ticking the box again switches back without a reload)
	if (!CFG::CustomModels_Active)
	{
		m_pClassStockModel = nullptr;
		m_pClassStockModelHwm = nullptr;

		for (int n = 1; n <= 9; n++)
			RestoreEntity(pLocal, m_Cache[n]);

		const int nClassOff = pLocal->m_iClass();
		if (const auto pArms = FindArmsEntity(pLocal, nClassOff, GetClassArmsStockName(nClassOff)))
			for (int n = 1; n <= 9; n++)
				RestoreEntity(pArms, m_ArmsCache[n]);

		return;
	}

	const auto pszLevel = I::EngineClient->GetLevelName();

	const int nClass = pLocal->m_iClass();
	if (nClass < 1 || nClass > 9)
		return;

	// the class's stock body models for this level, fresh every tick: the
	// draw-time catch compares against them on every model draw, which a name
	// lookup per draw would make needlessly expensive. Both variants, plain
	// and hwm - which one the game's panels show is the mp_usehwmmodels
	// setting, not ours
	if (CFG::CustomModels_Hud)
	{
		m_pClassStockModel = I::ModelInfoClient->GetModel(GetClassStockModelIndex(nClass));
		m_pClassStockModelHwm = I::ModelInfoClient->GetModel(GetClassStockModelIndex(nClass, true));
	}
	else
	{
		m_pClassStockModel = nullptr;
		m_pClassStockModelHwm = nullptr;
	}

	// body: point the local player entity at the assigned model through the
	// game's own switch, so bones, attachments, bone-merged cosmetics, shadows
	// and every render pass follow natively
	{
		const studiohdr_t *pStockHdr = nullptr;
		if (const auto pModel = pLocal->GetModel())
			pStockHdr = I::ModelInfoClient->GetStudiomodel(pModel);

		ModelCache_t *pCache = nullptr;
		if (ResolveCache(nClass, pszLevel, pStockHdr, &pCache) && pCache && pCache->m_pModel)
			ApplyEntityModel(pLocal, *pCache);
	}

	// first-person hands, when the class has a hands model assigned
	if (const std::string *pstrArms = GetClassArmsPathVar(nClass); pstrArms && !pstrArms->empty())
	{
		if (const auto pArms = FindArmsEntity(pLocal, nClass, GetClassArmsStockName(nClass)))
		{
			const studiohdr_t *pStockHdr = nullptr;
			if (const auto pModel = pArms->GetModel())
				pStockHdr = I::ModelInfoClient->GetStudiomodel(pModel);

			ModelCache_t *pCache = nullptr;
			if (ResolveCache(nClass, pszLevel, pStockHdr, &pCache, true) && pCache && pCache->m_pModel)
				ApplyEntityModel(pArms, *pCache);
		}
	}
}

bool CCustomModels::OnDraw(const DrawModelState_t &state, ModelRenderInfo_t &pInfo)
{
	// The swaps themselves happen in OnTick (SetModelByIndex frees the old
	// studio header, which would pull the rug from under a draw in progress).
	// This hook only keeps the streaming pump alive - e.g. while the game is
	// paused and CL_Move stops ticking - and runs the draw-time catch of the
	// HUD's 3D class panel dummy, which only ever records a pointer.
	if (!CFG::CustomModels_Active)
		return false;

	const auto pLocal = H::Entities->GetLocal();
	if (!pLocal)
		return false;

	const int nClass = pLocal->m_iClass();
	if (nClass < 1 || nClass > 9)
		return false;

	CatchFollower(nClass, pInfo);

	if (pInfo.entity_index != pLocal->entindex())
		return false;

	ModelCache_t *pCache = nullptr;
	return ResolveCache(nClass, I::EngineClient->GetLevelName(), state.m_pStudioHdr, &pCache) && pCache && pCache->m_pModel;
}
