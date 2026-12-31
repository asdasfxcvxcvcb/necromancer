#include "CustomWeaponModels.h"

#include "CustomModels.h"
#include "../CFG.h"

#include "../../../SDK/TF2/imdlcache.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <format>
#include <fstream>
#include <utility>

// the private copies never share a path with anything stock
static constexpr const char pszSelfRoot[] = "models/necromancer/self/w/";
// materials\<this>\<pack>\... - a material root only the private models ask for
static constexpr const char pszPrivateMaterials[] = "necromancer_w";
// the game's class order (m_iClass 1..9), for the console lines
static constexpr const char *pszClassNames[] = { "", "scout", "sniper", "soldier", "demoman", "medic", "heavy", "pyro", "spy", "engineer" };
// the loadout slots in PickVar order, for the console lines and the menu
static constexpr const char *pszSlotNames[] = { "primary", "secondary", "melee", "building", "pda", "buildables" };

// the header fields this feature writes, pinned to the layout the game reads
// (client.dll / studiorender.dll walk the same offsets)
static_assert(offsetof(studiohdr_t, version) == 0x4 && offsetof(studiohdr_t, length) == 0x4C
	&& offsetof(studiohdr_t, numtextures) == 0xCC && offsetof(studiohdr_t, textureindex) == 0xD0
	&& offsetof(studiohdr_t, numcdtextures) == 0xD4 && offsetof(studiohdr_t, cdtextureindex) == 0xD8,
	"studio header layout changed");

// the fixed part of the header as the ENGINE reads it from the file: 0x1B8
// bytes, studiohdr2index (0x1B4) being its last field - every table and
// string of a valid model starts after it. Deliberately NOT taken from the
// SDK's studiohdr_t: past the fields pinned above its tail is a different
// layout (studiohdr2index at 0x1A8 on x64). Every field this file reads
// through that struct sits at 0xDC or below, where the two agree
constexpr int32_t nStudioFixedSize = 0x1B8;
// the engine's stride through the texture table (0x40 in studiorender's load
// loop). NOT sizeof(mstudiotexture_t): the SDK's copy declares two spare ints
// too many
constexpr int32_t nStudioTextureSize = 64;

static std::string ToLower(std::string str)
{
	for (char &ch : str)
		ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));

	return str;
}

// lower case, forward slashes: the engine's own spelling of a model path
static std::string NormalizePath(std::string str)
{
	std::replace(str.begin(), str.end(), '\\', '/');

	return ToLower(std::move(str));
}

static std::string StripLeadingSlash(std::string str)
{
	while (!str.empty() && (str.front() == '/' || str.front() == '\\'))
		str.erase(str.begin());

	return str;
}

static bool ReadLocalFile(const std::filesystem::path &path, std::vector<uint8_t> &vecOut)
{
	std::error_code ec;
	const auto uSize = std::filesystem::file_size(path, ec);
	if (ec || uSize == 0 || uSize >= (64u << 20))
		return false;

	std::ifstream in(path, std::ios::binary);
	if (!in)
		return false;

	vecOut.resize(static_cast<size_t>(uSize));
	in.read(reinterpret_cast<char *>(vecOut.data()), static_cast<std::streamsize>(uSize));

	if (in.gcount() != static_cast<std::streamsize>(uSize))
	{
		vecOut.clear();
		return false;
	}

	return true;
}

static bool WriteLocalFile(const std::filesystem::path &path, const void *pData, const size_t uSize)
{
	std::ofstream out(path, std::ios::binary | std::ios::trunc);
	if (!out)
		return false;

	out.write(static_cast<const char *>(pData), static_cast<std::streamsize>(uSize));

	return static_cast<bool>(out);
}

// ---- material paths ------------------------------------------------------------
// the material names a model texture can resolve to, in the order studiorender
// tries them: every $cdmaterials folder in turn, then the bare name (the caller
// appends the empty folder). Both halves lose a leading slash, like the engine
static void MaterialCandidates(const std::string &strName, const std::vector<std::string> &vecCd, std::vector<std::string> &vecOut)
{
	const std::string strBare = StripLeadingSlash(NormalizePath(strName));
	if (strBare.empty())
		return;

	for (const auto &strCd : vecCd)
	{
		std::string strCand = StripLeadingSlash(NormalizePath(strCd)) + strBare;
		if (vecOut.empty() || vecOut.back() != strCand)
			vecOut.push_back(std::move(strCand));
	}
}

// a .vmt value token that could name a file: plain path characters only.
// Numbers, vectors ("[ 1 1 1 ]"), variable references ("$glowcolor") and the
// like are not file names and are left alone by everything below
static bool TextureTokenValue(const std::string &strToken, std::string &strValue)
{
	if (strToken.empty() || strToken.size() > 240 || strToken[0] == '$')
		return false;

	for (const char ch : strToken)
	{
		const bool bOK = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')
			|| ch == '_' || ch == '.' || ch == '-' || ch == '/' || ch == '\\';
		if (!bOK)
			return false;
	}

	strValue = StripLeadingSlash(NormalizePath(strToken));

	return !strValue.empty();
}

// the pack's copy of the texture a .vmt token names, if it ships one. A bare
// name sits next to the .vmt it came from, a pathed one is relative to
// materials\ - both are tried, the neighbouring one first
static bool PackProvidesTexture(const std::string &strValue, const std::string &strVmtDir, const std::set<std::string> &setMaterials, std::string &strRelative)
{
	if (strValue.find('/') == std::string::npos && !strVmtDir.empty())
	{
		std::string strCand = strVmtDir + "/" + strValue;
		if (setMaterials.count("materials/" + strCand + ".vtf"))
		{
			strRelative = std::move(strCand);
			return true;
		}
	}

	if (setMaterials.count("materials/" + strValue + ".vtf"))
	{
		strRelative = strValue;
		return true;
	}

	return false;
}

// the full stock path of a texture a .vmt names by a BARE name (one that
// sits next to the .vmt); empty when there is no such file
static std::string StockNeighbourTexture(const std::string &strValue, const std::string &strVmtDir)
{
	if (strValue.find('/') != std::string::npos || strVmtDir.empty())
		return {};

	const std::string strCand = strVmtDir + "/" + strValue;
	return GameFiles::Exists(("materials/" + strCand + ".vtf").c_str()) ? strCand : std::string();
}

// walks a KeyValues text file (.vmt) and rebuilds it with fn deciding every
// value token: returning true replaces the token by a quoted strOut. Key
// tokens, braces, comments and spacing are copied as they are
template <typename Fn>
static std::string MapVmt(const std::string &strSrc, Fn &&fn)
{
	std::string strOut;
	strOut.reserve(strSrc.size() + 64);

	std::string strKey; // lower case
	bool bWantValue = false;

	const size_t n = strSrc.size();
	size_t i = 0;
	while (i < n)
	{
		const char ch = strSrc[i];

		// comments run to the end of the line, verbatim
		if (ch == '/' && i + 1 < n && strSrc[i + 1] == '/')
		{
			const size_t j = strSrc.find('\n', i);
			const size_t e = j == std::string::npos ? n : j + 1;
			strOut.append(strSrc, i, e - i);
			i = e;
			continue;
		}

		if (ch == '{' || ch == '}')
		{
			// a block opener behind a key: that key has no value
			strOut.push_back(ch);
			bWantValue = false;
			strKey.clear();
			i++;
			continue;
		}

		if (isspace(static_cast<unsigned char>(ch)))
		{
			strOut.push_back(ch);
			i++;
			continue;
		}

		// a token: quoted, or bare up to the next separator
		const bool bQuoted = ch == '"';
		const size_t uStart = i + (bQuoted ? 1 : 0);
		size_t uEnd = uStart;
		if (bQuoted)
		{
			while (uEnd < n && strSrc[uEnd] != '"')
				uEnd++;

			if (uEnd >= n)
			{
				// unterminated quote: the rest stays as it is
				strOut.append(strSrc, i, n - i);
				break;
			}
		}
		else
		{
			while (uEnd < n && !isspace(static_cast<unsigned char>(strSrc[uEnd])) && strSrc[uEnd] != '{' && strSrc[uEnd] != '}' && strSrc[uEnd] != '"')
				uEnd++;
		}

		const size_t uSpan = uEnd - i + (bQuoted ? 1 : 0);

		if (!bWantValue)
		{
			strKey = ToLower(strSrc.substr(uStart, uEnd - uStart));
			bWantValue = true;
			strOut.append(strSrc, i, uSpan);
		}
		else
		{
			bWantValue = false;

			std::string strNew;
			if (!fn(strKey, strSrc.substr(uStart, uEnd - uStart), strNew))
				strOut.append(strSrc, i, uSpan);
			else
			{
				strOut.push_back('"');
				strOut += strNew;
				strOut.push_back('"');
			}
		}

		i += uSpan;
	}

	return strOut;
}

// Rewrites the texture references of a pack .vmt for its new home
// (materials\necromancer_w\<pack>\...). Every texture the pack ships resolves
// to its private copy, everything else to the STOCK file by its full path - so
// a reference the original made relative to its own folder still finds the
// same texture from a different folder. Only material variables ($ / % keys)
// whose value names a texture file are touched; a full stock path is already
// correct from anywhere and keeps its original spelling
static std::string RewriteVmt(const std::string &strSrc, const std::string &strPackKey, const std::set<std::string> &setMaterials, const std::string &strVmtDir)
{
	const std::string strPrivate = std::string(pszPrivateMaterials) + "/" + strPackKey + "/";

	return MapVmt(strSrc, [&](const std::string &strKey, const std::string &strToken, std::string &strOut) {
		std::string strValue;
		if (strKey.empty() || (strKey[0] != '$' && strKey[0] != '%') || !TextureTokenValue(strToken, strValue))
			return false;

		std::string strRelative;
		if (PackProvidesTexture(strValue, strVmtDir, setMaterials, strRelative))
		{
			strOut = strPrivate + strRelative;
			return true;
		}

		// stock by a bare name: spelt out, the private copy does not sit in that folder
		strOut = StockNeighbourTexture(strValue, strVmtDir);
		return !strOut.empty();
	});
}

// A pack that ships only the textures (.vtf) of a stock material: that
// material's own .vmt has to come along. Returns the stock .vmt rewritten for
// the private tree when it references a texture the pack replaces, false when
// nothing of the pack is in it (or there is no such stock material)
static bool CopyStockVmtWithPackTextures(const std::string &strVmtPath, const std::string &strPackKey, const std::set<std::string> &setMaterials, std::string &strTextOut)
{
	strTextOut.clear();

	std::vector<uint8_t> vecData;
	if (!GameFiles::Read(strVmtPath.c_str(), vecData))
		return false;

	// materials\<dir>\<name>.vmt -> <dir>
	const size_t uSlash = strVmtPath.rfind('/');
	const std::string strVmtDir = uSlash > 10 ? strVmtPath.substr(10, uSlash - 10) : std::string();
	const std::string strPrivate = std::string(pszPrivateMaterials) + "/" + strPackKey + "/";

	bool bUses = false;
	std::string strText = MapVmt(std::string(vecData.begin(), vecData.end()), [&](const std::string &strKey, const std::string &strToken, std::string &strOut) {
		std::string strValue;
		if (strKey.empty() || (strKey[0] != '$' && strKey[0] != '%') || !TextureTokenValue(strToken, strValue))
			return false;

		std::string strRelative;
		if (PackProvidesTexture(strValue, strVmtDir, setMaterials, strRelative))
		{
			bUses = true;
			strOut = strPrivate + strRelative;
			return true;
		}

		// the rest of the stock .vmt keeps finding its textures by full path
		strOut = StockNeighbourTexture(strValue, strVmtDir);
		return !strOut.empty();
	});

	if (!bUses)
		return false;

	strTextOut = std::move(strText);
	return true;
}

// hands are the class models feature's (its hands picker), and a class body is
// own_player_model territory - neither belongs in a weapon pack
static bool IsClassFeatureModel(const std::string &strPath)
{
	static constexpr const char *pszClasses[] = { "scout", "sniper", "soldier", "demoman", "medic", "heavy", "pyro", "spy", "engineer" };

	if (strPath.size() > 10 && !strcmp(strPath.c_str() + strPath.size() - 10, "_arms.mdl"))
		return true;

	for (const char *pszClass : pszClasses)
	{
		if (strPath == std::string("models/player/") + pszClass + ".mdl" || strPath == std::string("models/player/hwm/") + pszClass + ".mdl")
			return true;
	}

	return false;
}

// Appends the private material folder to a compiled .mdl. Its $cdmaterials
// list becomes [necromancer_w/<pack>/, "", <originals>] and every texture name
// that is not one already becomes the full material path it resolves to today.
// The engine takes the FIRST folder whose material exists (studiorender's
// load loop), so a texture the pack replaces comes out of the private tree
// and the rest fall through to stock. Data only grows at the end of the file
// and four header fields move - the checksum mdlcache matches against the
// .vvd/.vtx, and everything else, stay put
static bool BuildPrivateModel(std::vector<uint8_t> &vecMdl, const std::string &strPackKey, const std::set<std::string> &setMaterials, std::string &strError)
{
	auto Fail = [&strError](const char *pszError) {
		strError = pszError;
		return false;
	};

	constexpr int32_t nTextureSize = nStudioTextureSize;

	if (vecMdl.size() < static_cast<size_t>(nStudioFixedSize) || memcmp(vecMdl.data(), "IDST", 4))
		return Fail("not a compiled model");

	const auto rd32 = [&vecMdl](size_t uOff) -> int32_t {
		int32_t n = 0;
		memcpy(&n, vecMdl.data() + uOff, sizeof(n));
		return n;
	};

	const int32_t nVersion = rd32(offsetof(studiohdr_t, version));
	if (nVersion < 44 || nVersion > 49)
		return Fail("unsupported model version");

	// anything after the header's length would be landed on by the append
	const int32_t nLength = rd32(offsetof(studiohdr_t, length));
	if (nLength < nStudioFixedSize || nLength != static_cast<int32_t>(vecMdl.size()))
		return Fail("the file carries data past its header length");

	const int32_t nTextures = rd32(offsetof(studiohdr_t, numtextures));
	const int32_t nTextureIndex = rd32(offsetof(studiohdr_t, textureindex));
	const int32_t nCd = rd32(offsetof(studiohdr_t, numcdtextures));
	const int32_t nCdIndex = rd32(offsetof(studiohdr_t, cdtextureindex));
	if (nTextures < 0 || nTextures > 1024 || (nTextures > 0 && (nTextureIndex < nStudioFixedSize || nTextureIndex > nLength - nTextures * nTextureSize)))
		return Fail("bad texture table");
	if (nCd < 0 || nCd > 32 || (nCd > 0 && (nCdIndex < nStudioFixedSize || nCdIndex > nLength - nCd * 4)))
		return Fail("bad material folder table");

	// bounded string read: the terminator has to be inside the original file
	const auto bStrAt = [&vecMdl, nLength](int32_t nOff, std::string &strOut) {
		if (nOff < nStudioFixedSize || nOff >= nLength)
			return false;

		const auto itBegin = vecMdl.begin() + nOff;
		const auto itEnd = std::find(itBegin, vecMdl.begin() + nLength, uint8_t(0));
		if (itEnd == vecMdl.begin() + nLength || itEnd - itBegin > 512)
			return false;

		strOut.assign(reinterpret_cast<const char *>(vecMdl.data()) + nOff, static_cast<size_t>(itEnd - itBegin));
		return true;
	};

	std::vector<std::string> vecCd;
	for (int32_t i = 0; i < nCd; i++)
	{
		std::string strCd;
		if (bStrAt(rd32(static_cast<size_t>(nCdIndex) + 4 * static_cast<size_t>(i)), strCd))
			vecCd.push_back(std::move(strCd));
	}

	// what each texture really resolves to today, with the pack's files
	// counted in exactly like a mounted pack would be
	std::vector<std::string> vecStock = vecCd;
	vecStock.emplace_back("");

	struct NewName_t
	{
		int32_t nEntry;
		std::string m_strName;
	};
	std::vector<NewName_t> vecNewNames;
	std::vector<std::string> vecCandidates;

	for (int32_t i = 0; i < nTextures; i++)
	{
		const int32_t nEntry = nTextureIndex + i * nTextureSize;

		// sznameindex is relative to the texture ENTRY - the same arithmetic the
		// new names are written back with below. Read as a file offset instead,
		// it lands inside the fixed header for every real model, every name came
		// back "unreadable" and stayed short - and a short name resolves to
		// necromancer_w/<pack>/<name>, a file that never exists, so the model
		// rendered untextured
		std::string strName;
		const int64_t nName = static_cast<int64_t>(nEntry) + rd32(static_cast<size_t>(nEntry));
		if (nName < nStudioFixedSize || nName >= nLength || !bStrAt(static_cast<int32_t>(nName), strName))
			continue; // unreadable: left exactly as it was

		vecCandidates.clear();
		MaterialCandidates(strName, vecStock, vecCandidates);

		const std::string strBare = StripLeadingSlash(NormalizePath(strName));
		for (const auto &strCand : vecCandidates)
		{
			const std::string strVmt = "materials/" + strCand + ".vmt";
			if (!setMaterials.count(strVmt) && !GameFiles::Exists(strVmt.c_str()))
				continue;

			// a bare or relative name becomes the full path (the private
			// folder is searched with exactly this name); a full one is
			// already right wherever the copy lives
			if (strCand != strBare)
				vecNewNames.push_back({ nEntry, strCand });

			break;
		}
	}

	const std::vector<std::string> vecNew = { std::string(pszPrivateMaterials) + "/" + strPackKey + "/", "" };

	std::vector<uint8_t> vecOut = vecMdl;
	const size_t uCdArray = vecOut.size();
	vecOut.resize(uCdArray + 4 * (vecNew.size() + vecCd.size()));

	const auto wr32 = [&vecOut](size_t uOff, int32_t n) {
		memcpy(vecOut.data() + uOff, &n, sizeof(n));
	};
	const auto AppendString = [&vecOut](const std::string &str) {
		const auto nOff = static_cast<int32_t>(vecOut.size());
		vecOut.insert(vecOut.end(), str.begin(), str.end());
		vecOut.push_back(0);
		return nOff;
	};

	size_t n = 0;
	for (const auto &strNew : vecNew)
		wr32(uCdArray + 4 * n++, AppendString(strNew));
	for (const auto &strCd : vecCd)
		wr32(uCdArray + 4 * n++, AppendString(strCd));

	for (const auto &tName : vecNewNames)
	{
		const auto nString = AppendString(tName.m_strName);
		// sznameindex is relative to the texture entry itself
		wr32(static_cast<size_t>(tName.nEntry), nString - tName.nEntry);
	}

	wr32(offsetof(studiohdr_t, cdtextureindex), static_cast<int32_t>(uCdArray));
	wr32(offsetof(studiohdr_t, numcdtextures), static_cast<int32_t>(vecNew.size() + vecCd.size()));
	wr32(offsetof(studiohdr_t, length), static_cast<int32_t>(vecOut.size()));

	vecMdl = std::move(vecOut);
	return true;
}

// ---- picks ---------------------------------------------------------------------

std::string *CCustomWeaponModels::PickVar(int nClass, int nSlot)
{
	if (nSlot < 0 || nSlot >= kWeaponSlotCount)
		return nullptr;

	switch (nClass * kWeaponSlotCount + nSlot)
	{
	case 1 * kWeaponSlotCount + kSlotPrimary: return &CFG::CustomWeaponModels_Pack_Scout;
	case 1 * kWeaponSlotCount + kSlotSecondary: return &CFG::CustomWeaponModels_Pack_Scout_Secondary;
	case 1 * kWeaponSlotCount + kSlotMelee: return &CFG::CustomWeaponModels_Pack_Scout_Melee;
	case 2 * kWeaponSlotCount + kSlotPrimary: return &CFG::CustomWeaponModels_Pack_Sniper;
	case 2 * kWeaponSlotCount + kSlotSecondary: return &CFG::CustomWeaponModels_Pack_Sniper_Secondary;
	case 2 * kWeaponSlotCount + kSlotMelee: return &CFG::CustomWeaponModels_Pack_Sniper_Melee;
	case 3 * kWeaponSlotCount + kSlotPrimary: return &CFG::CustomWeaponModels_Pack_Soldier;
	case 3 * kWeaponSlotCount + kSlotSecondary: return &CFG::CustomWeaponModels_Pack_Soldier_Secondary;
	case 3 * kWeaponSlotCount + kSlotMelee: return &CFG::CustomWeaponModels_Pack_Soldier_Melee;
	case 4 * kWeaponSlotCount + kSlotPrimary: return &CFG::CustomWeaponModels_Pack_Demoman;
	case 4 * kWeaponSlotCount + kSlotSecondary: return &CFG::CustomWeaponModels_Pack_Demoman_Secondary;
	case 4 * kWeaponSlotCount + kSlotMelee: return &CFG::CustomWeaponModels_Pack_Demoman_Melee;
	case 5 * kWeaponSlotCount + kSlotPrimary: return &CFG::CustomWeaponModels_Pack_Medic;
	case 5 * kWeaponSlotCount + kSlotSecondary: return &CFG::CustomWeaponModels_Pack_Medic_Secondary;
	case 5 * kWeaponSlotCount + kSlotMelee: return &CFG::CustomWeaponModels_Pack_Medic_Melee;
	case 6 * kWeaponSlotCount + kSlotPrimary: return &CFG::CustomWeaponModels_Pack_Heavy;
	case 6 * kWeaponSlotCount + kSlotSecondary: return &CFG::CustomWeaponModels_Pack_Heavy_Secondary;
	case 6 * kWeaponSlotCount + kSlotMelee: return &CFG::CustomWeaponModels_Pack_Heavy_Melee;
	case 7 * kWeaponSlotCount + kSlotPrimary: return &CFG::CustomWeaponModels_Pack_Pyro;
	case 7 * kWeaponSlotCount + kSlotSecondary: return &CFG::CustomWeaponModels_Pack_Pyro_Secondary;
	case 7 * kWeaponSlotCount + kSlotMelee: return &CFG::CustomWeaponModels_Pack_Pyro_Melee;
	case 8 * kWeaponSlotCount + kSlotPrimary: return &CFG::CustomWeaponModels_Pack_Spy;
	case 8 * kWeaponSlotCount + kSlotMelee: return &CFG::CustomWeaponModels_Pack_Spy_Melee;
	case 8 * kWeaponSlotCount + kSlotBuilding: return &CFG::CustomWeaponModels_Pack_Spy_Building;
	case 8 * kWeaponSlotCount + kSlotPda: return &CFG::CustomWeaponModels_Pack_Spy_Pda;
	case 9 * kWeaponSlotCount + kSlotPrimary: return &CFG::CustomWeaponModels_Pack_Engineer;
	case 9 * kWeaponSlotCount + kSlotSecondary: return &CFG::CustomWeaponModels_Pack_Engineer_Secondary;
	case 9 * kWeaponSlotCount + kSlotMelee: return &CFG::CustomWeaponModels_Pack_Engineer_Melee;
	case 9 * kWeaponSlotCount + kSlotBuilding: return &CFG::CustomWeaponModels_Pack_Engineer_Building;
	case 9 * kWeaponSlotCount + kSlotPda: return &CFG::CustomWeaponModels_Pack_Engineer_Pda;
	case 9 * kWeaponSlotCount + kSlotBuildables: return &CFG::CustomWeaponModels_Pack_Engineer_Buildables;
	}

	return nullptr;
}

bool CCustomWeaponModels::PackWantedForClass(const std::string &strPackKey, int nClass) const
{
	// a class with the pack picked for ANY of its loadout slots keeps the
	// pack's copies built (which single weapon of the class gets one is
	// FindEntryForClass's say, by the slot picks)
	for (int nSlot = 0; nSlot < kWeaponSlotCount; nSlot++)
	{
		const std::string *pstrPick = PickVar(nClass, nSlot);
		if (pstrPick && !IsStockPick(*pstrPick) && *pstrPick == strPackKey)
			return true;
	}

	return false;
}

bool CCustomWeaponModels::PackWantedForSlotPick(const std::string &strPackKey, int nClass, const std::string &strStockPath) const
{
	const int nSlot = SlotForStockPath(strStockPath, nClass);
	const std::string *pstrPick = PickVar(nClass, nSlot == kSlotUnknown ? kSlotPrimary : nSlot);
	if (!pstrPick)
		return false;

	// an empty pick (or "<stock>") is stock: nothing goes on the slot's
	// weapons until a pack is picked; a slot naming a pack gets that one only
	if (IsStockPick(*pstrPick))
		return false;

	return *pstrPick == strPackKey;
}

bool CCustomWeaponModels::PackPickedAnywhere(const std::string &strPackKey) const
{
	for (int nClass = 1; nClass <= 9; nClass++)
	{
		if (PackWantedForClass(strPackKey, nClass))
			return true;
	}

	return false;
}

// the pack a key names, among the built ones and the menu's own scan - a
// pack only the menu has seen (the folder changed since the last build)
// sorts the same way
const CCustomWeaponModels::Pack_t *CCustomWeaponModels::FindPackByKey(const std::string &strPackKey) const
{
	for (auto &pack : m_vecPacks)
	{
		if (pack.m_strKey == strPackKey)
			return &pack;
	}

	for (auto &pack : m_vecScanScratch)
	{
		if (pack.m_strKey == strPackKey)
			return &pack;
	}

	return nullptr;
}

// whether the pack list offers a pack under a class: the pack's files have
// to name weapons of that class. A pack whose files name nothing known
// shows for every class
bool CCustomWeaponModels::PackSupportsClass(const std::string &strPackKey, int nClass) const
{
	if (nClass < 1 || nClass > 9)
		return false;

	const Pack_t *pPack = FindPackByKey(strPackKey);
	if (!pPack)
		return false;

	// nothing recognized: offered to every class
	if (!pPack->m_nClassMask)
		return true;

	return (pPack->m_nClassMask & (1u << (nClass - 1))) != 0;
}

// the same, for one loadout slot of a class: the pack's own files also have
// to cover the slot (a scattergun pack is not offered under Melee). None of
// the pack's files for the class name a known slot - an all-class reskin
// whose folders name no weapon - and it is offered under every slot of that
// class
bool CCustomWeaponModels::PackSupportsSlot(const std::string &strPackKey, int nClass, int nSlot) const
{
	if (nClass < 1 || nClass > 9 || nSlot < 0 || nSlot >= kWeaponSlotCount)
		return false;

	if (!PackSupportsClass(strPackKey, nClass))
		return false;

	const Pack_t *pPack = FindPackByKey(strPackKey);
	if (!pPack)
		return false;

	// nothing recognized for this class: offered under every slot
	if (!pPack->m_nSlotMask[nClass])
		return true;

	return (pPack->m_nSlotMask[nClass] & (1u << nSlot)) != 0;
}

bool CCustomWeaponModels::HasBuiltPack(const std::string &strKey) const
{
	return std::any_of(m_vecPacks.begin(), m_vecPacks.end(), [&strKey](const Pack_t &pack) { return pack.m_strKey == strKey; });
}

bool CCustomWeaponModels::CoversPicks() const
{
	for (int nClass = 1; nClass <= 9; nClass++)
	{
		for (int nSlot = 0; nSlot < kWeaponSlotCount; nSlot++)
		{
			const std::string *pstrPick = PickVar(nClass, nSlot);
			if (!pstrPick)
				continue; // a slot the class does not have (the Spy's no secondary)

			// a slot with no pick (or on stock) needs nothing built
			if (IsStockPick(*pstrPick))
				continue;

			// a pack the last build did not find stays unfound until a Refresh -
			// asking for it again is no reason to rebuild
			if (!HasBuiltPack(*pstrPick) && std::find(m_vecGonePicks.begin(), m_vecGonePicks.end(), *pstrPick) == m_vecGonePicks.end())
				return false;
		}
	}

	return true;
}

std::string CCustomWeaponModels::PickSignature(int nClass) const
{
	std::string strSignature = std::to_string(nClass);

	for (int nClassIt = 1; nClassIt <= 9; nClassIt++)
	{
		for (int nSlot = 0; nSlot < kWeaponSlotCount; nSlot++)
		{
			strSignature += '|';
			if (const std::string *pstrPick = PickVar(nClassIt, nSlot))
				strSignature += *pstrPick;
		}
	}

	// what a dropped weapon shows depends on the drop option the same way
	strSignature += CFG::CustomWeaponModels_Drop ? "|drop" : "|stock";

	return strSignature;
}

// ---- building ------------------------------------------------------------------

// what a pack's files replace, from the names the game itself uses under
// models\weapons. The FIRST name that appears in the pack-relative path
// decides, so order matters where one name contains another (the medic's
// crossbow is checked before the sniper's bow, the base jumper's rocketpack
// before the soldier's rocket). A file no name here covers - all-class melee
// reskins, props, unknown names - adds nothing, and a pack with nothing
// recognized is offered to every class
constexpr uint32_t nMaskScout = 1u << 0;
constexpr uint32_t nMaskSniper = 1u << 1;
constexpr uint32_t nMaskSoldier = 1u << 2;
constexpr uint32_t nMaskDemoman = 1u << 3;
constexpr uint32_t nMaskMedic = 1u << 4;
constexpr uint32_t nMaskHeavy = 1u << 5;
constexpr uint32_t nMaskPyro = 1u << 6;
constexpr uint32_t nMaskSpy = 1u << 7;
constexpr uint32_t nMaskEngineer = 1u << 8;

struct WeaponNameMask_t
{
	const char *m_pszName;
	uint32_t m_nMask;
};

static constexpr WeaponNameMask_t aWeaponNameMasks[] = {
	// scout: the bats, the drinks, the scattergun family
	{ "pep_", nMaskScout },
	{ "winger", nMaskScout },
	{ "scattergun", nMaskScout },
	{ "soda_popper", nMaskScout },
	{ "shortstop", nMaskScout },
	{ "bonk_bat", nMaskScout },
	{ "energy_drink", nMaskScout },
	{ "milk", nMaskScout },
	{ "c_bat.", nMaskScout },
	{ "c_bat/", nMaskScout },
	{ "w_bat", nMaskScout },
	{ "baseball", nMaskScout },
	{ "candy_cane", nMaskScout },
	{ "skullbat", nMaskScout },
	{ "wooden_bat", nMaskScout },
	{ "holymackerel", nMaskScout },
	{ "boston_basher", nMaskScout },
	{ "cleaver", nMaskScout },

	// weapons shared out across classes: the one stock shotgun file is
	// soldier, pyro, heavy and engineer's, the pistol is scout and
	// engineer's
	{ "pistol", nMaskScout | nMaskEngineer },
	{ "rocketpack", nMaskSoldier | nMaskDemoman }, // the base jumper
	{ "rocket", nMaskSoldier },
	{ "directhit", nMaskSoldier },
	{ "blackbox", nMaskSoldier },
	{ "liberty_launcher", nMaskSoldier },
	{ "rocketjumper", nMaskSoldier },
	{ "cowmangler", nMaskSoldier },
	{ "shovel", nMaskSoldier },
	{ "pickaxe", nMaskSoldier },
	{ "market_gardener", nMaskSoldier },
	{ "battalion", nMaskSoldier },
	{ "batt_", nMaskSoldier },
	{ "buffbanner", nMaskSoldier },
	{ "buffpack", nMaskSoldier },
	{ "bugle", nMaskSoldier },
	{ "shogun_katana", nMaskSoldier | nMaskDemoman }, // the half-zatoichi
	{ "paintrain", nMaskSoldier | nMaskDemoman },
	{ "reserve_shooter", nMaskSoldier | nMaskPyro },
	{ "double_barrel", nMaskScout | nMaskSoldier | nMaskPyro | nMaskHeavy | nMaskEngineer },
	{ "shotgun", nMaskSoldier | nMaskPyro | nMaskHeavy | nMaskEngineer },

	// demoman
	{ "grenadelauncher", nMaskDemoman },
	{ "lochnload", nMaskDemoman },
	{ "caber", nMaskDemoman },
	{ "bottle", nMaskDemoman },
	{ "stickybomb", nMaskDemoman },
	{ "sticky_jumper", nMaskDemoman },
	{ "cannonball", nMaskDemoman },
	{ "claymore", nMaskDemoman }, // the eyelander family
	{ "claidheamohmor", nMaskDemoman },
	{ "headtaker", nMaskDemoman },
	{ "scimitar", nMaskDemoman },
	{ "persian", nMaskDemoman },
	{ "targe", nMaskDemoman },
	{ "scotland_shard", nMaskDemoman },
	{ "scottish", nMaskDemoman },

	// heavy
	{ "minigun", nMaskHeavy },
	{ "natascha", nMaskHeavy },
	{ "tomislav", nMaskHeavy },
	{ "iron_curtain", nMaskHeavy },
	{ "gatling", nMaskHeavy },
	{ "fist", nMaskHeavy },
	{ "glove", nMaskHeavy },
	{ "sandwich", nMaskHeavy },
	{ "buffalo_steak", nMaskHeavy },
	{ "c_ham", nMaskHeavy },
	{ "chocolate", nMaskHeavy },
	{ "banana", nMaskHeavy },
	{ "c_bread_", nMaskHeavy }, // not c_breadmonster_* - those sort by their own names
	{ "eviction", nMaskHeavy },

	// medic (crossbow before the sniper's bow further down)
	{ "syringe", nMaskMedic },
	{ "medigun", nMaskMedic },
	{ "overhealer", nMaskMedic },
	{ "ubersaw", nMaskMedic },
	{ "bonesaw", nMaskMedic },
	{ "amputator", nMaskMedic },
	{ "crossbow", nMaskMedic },
	{ "ludmila", nMaskMedic }, // the crossbow's first name

	// pyro
	{ "flamethrower", nMaskPyro },
	{ "backburner", nMaskPyro },
	{ "degreaser", nMaskPyro },
	{ "phlogistinator", nMaskPyro },
	{ "rainblower", nMaskPyro },
	{ "powerjack", nMaskPyro },
	{ "axtinguisher", nMaskPyro },
	{ "fireaxe", nMaskPyro },
	{ "fire_axe", nMaskPyro },
	{ "back_scratcher", nMaskPyro },
	{ "thirddegree", nMaskPyro },
	{ "flaregun", nMaskPyro },
	{ "detonator", nMaskPyro },
	{ "scorch_shot", nMaskPyro },
	{ "gascan", nMaskPyro },
	{ "neonsign", nMaskPyro },
	{ "lollichop", nMaskPyro },
	{ "flameball", nMaskPyro },

	// engineer
	{ "wrench", nMaskEngineer },
	{ "c_jag", nMaskEngineer },
	{ "gunslinger", nMaskEngineer },
	{ "frontierjustice", nMaskEngineer },
	{ "wrangler", nMaskEngineer },
	{ "pomson", nMaskEngineer },
	{ "manmelter", nMaskEngineer },
	{ "righteousbison", nMaskEngineer },
	{ "builder", nMaskEngineer },
	{ "toolbox", nMaskEngineer },
	{ "dumpster", nMaskEngineer },
	{ "buildables", nMaskEngineer }, // the buildings (sentry, dispenser, teleporters)
	{ "p2rec", nMaskEngineer },

	// sniper
	{ "sniper", nMaskSniper },
	{ "rifle", nMaskSniper },
	{ "awp", nMaskSniper },
	{ "smg", nMaskSniper },
	{ "c_bow", nMaskSniper },
	{ "arrow", nMaskSniper },
	{ "w_club", nMaskSniper }, // the club weapon's world model (the kukri)
	{ "kukri", nMaskSniper },
	{ "jar", nMaskSniper },
	{ "machete", nMaskSniper },

	// spy
	{ "revolver", nMaskSpy },
	{ "knife", nMaskSpy },
	{ "sapper", nMaskSpy },
	{ "watch", nMaskSpy },
	{ "dead_ringer", nMaskSpy }, // the watches' other names (the cloak and dagger's cloak too)
	{ "cloak", nMaskSpy },
	{ "ambassador", nMaskSpy },
	{ "letranger", nMaskSpy },
	{ "eternal_reward", nMaskSpy },
	{ "switchblade", nMaskSpy },
	{ "kunai", nMaskSpy },
	{ "voodoo_pin", nMaskSpy },

	// the arms and animation models say their class outright
	{ "scout", nMaskScout },
	{ "soldier", nMaskSoldier },
	{ "demo", nMaskDemoman },
	{ "medic", nMaskMedic },
	{ "heavy", nMaskHeavy },
	{ "pyro", nMaskPyro },
	{ "spy", nMaskSpy },
	{ "engineer", nMaskEngineer }
};

uint32_t CCustomWeaponModels::ClassMaskForPath(const std::string &strPath)
{
	for (const auto &name : aWeaponNameMasks)
	{
		if (strstr(strPath.c_str(), name.m_pszName))
			return name.m_nMask;
	}

	return 0;
}

// which LOADOUT SLOT a weapon of the class sits in, from the same file names
// the class mask above reads - a separate table, so the class detection keeps
// its own order and masks untouched. The FIRST name that appears in the path
// AND covers the class decides (the shotgun is the Engineer's primary and
// Soldier, Pyro and Heavy's secondary, so it is listed twice, once per half).
// A path no name here covers for the class - props, unknown names - answers
// kSlotUnknown, and everything unknown follows the class's Primary pick. What
// sits outside the three weapon slots has slots of its own: the Engineer's
// toolbox and the Spy's sapper (building), the Spy's watches and the
// Engineer's demolition pda (pda) and the Engineer's buildings (buildables)
struct WeaponSlotName_t
{
	const char *m_pszName;
	uint32_t m_nMask; // the classes the slot answer is good for
	int m_nSlot;
};

static constexpr WeaponSlotName_t aWeaponSlotNames[] = {
	// scout
	{ "pep_", nMaskScout, CCustomWeaponModels::kSlotPrimary },
	{ "soda_popper", nMaskScout, CCustomWeaponModels::kSlotPrimary },
	{ "shortstop", nMaskScout, CCustomWeaponModels::kSlotPrimary },
	{ "scattergun", nMaskScout, CCustomWeaponModels::kSlotPrimary },
	{ "winger", nMaskScout, CCustomWeaponModels::kSlotSecondary },
	{ "pistol", nMaskScout | nMaskEngineer, CCustomWeaponModels::kSlotSecondary },
	{ "energy_drink", nMaskScout, CCustomWeaponModels::kSlotSecondary },
	{ "milk", nMaskScout, CCustomWeaponModels::kSlotSecondary },
	{ "cleaver", nMaskScout, CCustomWeaponModels::kSlotSecondary },
	{ "bonk_bat", nMaskScout, CCustomWeaponModels::kSlotMelee },
	{ "c_bat.", nMaskScout, CCustomWeaponModels::kSlotMelee },
	{ "c_bat/", nMaskScout, CCustomWeaponModels::kSlotMelee },
	{ "w_bat", nMaskScout, CCustomWeaponModels::kSlotMelee },
	{ "baseball", nMaskScout, CCustomWeaponModels::kSlotMelee },
	{ "candy_cane", nMaskScout, CCustomWeaponModels::kSlotMelee },
	{ "skullbat", nMaskScout, CCustomWeaponModels::kSlotMelee },
	{ "wooden_bat", nMaskScout, CCustomWeaponModels::kSlotMelee },
	{ "holymackerel", nMaskScout, CCustomWeaponModels::kSlotMelee },
	{ "boston_basher", nMaskScout, CCustomWeaponModels::kSlotMelee },

	// weapons shared out across classes
	{ "rocketpack", nMaskSoldier | nMaskDemoman, CCustomWeaponModels::kSlotSecondary }, // the base jumper
	{ "shotgun", nMaskEngineer, CCustomWeaponModels::kSlotPrimary },
	{ "shotgun", nMaskSoldier | nMaskPyro | nMaskHeavy, CCustomWeaponModels::kSlotSecondary },
	{ "double_barrel", nMaskEngineer, CCustomWeaponModels::kSlotPrimary }, // the panic attack
	{ "double_barrel", nMaskScout | nMaskSoldier | nMaskPyro | nMaskHeavy, CCustomWeaponModels::kSlotSecondary },
	{ "reserve_shooter", nMaskSoldier | nMaskPyro, CCustomWeaponModels::kSlotSecondary },
	{ "shogun_katana", nMaskSoldier | nMaskDemoman, CCustomWeaponModels::kSlotMelee }, // the half-zatoichi
	{ "paintrain", nMaskSoldier | nMaskDemoman, CCustomWeaponModels::kSlotMelee },

	// soldier
	{ "rocket", nMaskSoldier, CCustomWeaponModels::kSlotPrimary },
	{ "directhit", nMaskSoldier, CCustomWeaponModels::kSlotPrimary },
	{ "blackbox", nMaskSoldier, CCustomWeaponModels::kSlotPrimary },
	{ "liberty_launcher", nMaskSoldier, CCustomWeaponModels::kSlotPrimary },
	{ "rocketjumper", nMaskSoldier, CCustomWeaponModels::kSlotPrimary },
	{ "cowmangler", nMaskSoldier, CCustomWeaponModels::kSlotPrimary },
	{ "buffbanner", nMaskSoldier, CCustomWeaponModels::kSlotSecondary },
	{ "buffpack", nMaskSoldier, CCustomWeaponModels::kSlotSecondary },
	{ "battalion", nMaskSoldier, CCustomWeaponModels::kSlotSecondary },
	{ "batt_", nMaskSoldier, CCustomWeaponModels::kSlotSecondary },
	{ "bugle", nMaskSoldier, CCustomWeaponModels::kSlotSecondary },
	{ "shovel", nMaskSoldier, CCustomWeaponModels::kSlotMelee },
	{ "pickaxe", nMaskSoldier, CCustomWeaponModels::kSlotMelee },
	{ "market_gardener", nMaskSoldier, CCustomWeaponModels::kSlotMelee },

	// demoman
	{ "grenadelauncher", nMaskDemoman, CCustomWeaponModels::kSlotPrimary },
	{ "lochnload", nMaskDemoman, CCustomWeaponModels::kSlotPrimary },
	{ "cannonball", nMaskDemoman, CCustomWeaponModels::kSlotPrimary },
	{ "stickybomb", nMaskDemoman, CCustomWeaponModels::kSlotSecondary },
	{ "sticky_jumper", nMaskDemoman, CCustomWeaponModels::kSlotSecondary },
	{ "targe", nMaskDemoman, CCustomWeaponModels::kSlotSecondary },
	{ "bottle", nMaskDemoman, CCustomWeaponModels::kSlotMelee },
	{ "caber", nMaskDemoman, CCustomWeaponModels::kSlotMelee },
	{ "claymore", nMaskDemoman, CCustomWeaponModels::kSlotMelee }, // the eyelander family
	{ "claidheamohmor", nMaskDemoman, CCustomWeaponModels::kSlotMelee },
	{ "headtaker", nMaskDemoman, CCustomWeaponModels::kSlotMelee },
	{ "scimitar", nMaskDemoman, CCustomWeaponModels::kSlotMelee },
	{ "persian", nMaskDemoman, CCustomWeaponModels::kSlotMelee },
	{ "scotland_shard", nMaskDemoman, CCustomWeaponModels::kSlotMelee },
	{ "scottish", nMaskDemoman, CCustomWeaponModels::kSlotMelee }, // the scottish handshake

	// heavy
	{ "minigun", nMaskHeavy, CCustomWeaponModels::kSlotPrimary },
	{ "natascha", nMaskHeavy, CCustomWeaponModels::kSlotPrimary },
	{ "tomislav", nMaskHeavy, CCustomWeaponModels::kSlotPrimary },
	{ "iron_curtain", nMaskHeavy, CCustomWeaponModels::kSlotPrimary },
	{ "gatling", nMaskHeavy, CCustomWeaponModels::kSlotPrimary },
	{ "sandwich", nMaskHeavy, CCustomWeaponModels::kSlotSecondary },
	{ "buffalo_steak", nMaskHeavy, CCustomWeaponModels::kSlotSecondary },
	{ "chocolate", nMaskHeavy, CCustomWeaponModels::kSlotSecondary },
	{ "banana", nMaskHeavy, CCustomWeaponModels::kSlotSecondary },
	{ "c_bread_", nMaskHeavy, CCustomWeaponModels::kSlotMelee },
	{ "fist", nMaskHeavy, CCustomWeaponModels::kSlotMelee },
	{ "glove", nMaskHeavy, CCustomWeaponModels::kSlotMelee },
	{ "eviction", nMaskHeavy, CCustomWeaponModels::kSlotMelee },
	{ "c_ham", nMaskHeavy, CCustomWeaponModels::kSlotMelee },

	// medic (crossbow before the sniper's bow further down)
	{ "syringe", nMaskMedic, CCustomWeaponModels::kSlotPrimary },
	{ "crossbow", nMaskMedic, CCustomWeaponModels::kSlotPrimary },
	{ "ludmila", nMaskMedic, CCustomWeaponModels::kSlotPrimary }, // the crossbow's first name
	{ "medigun", nMaskMedic, CCustomWeaponModels::kSlotSecondary },
	{ "overhealer", nMaskMedic, CCustomWeaponModels::kSlotSecondary },
	{ "ubersaw", nMaskMedic, CCustomWeaponModels::kSlotMelee },
	{ "bonesaw", nMaskMedic, CCustomWeaponModels::kSlotMelee },
	{ "amputator", nMaskMedic, CCustomWeaponModels::kSlotMelee },

	// pyro
	{ "flamethrower", nMaskPyro, CCustomWeaponModels::kSlotPrimary },
	{ "backburner", nMaskPyro, CCustomWeaponModels::kSlotPrimary },
	{ "degreaser", nMaskPyro, CCustomWeaponModels::kSlotPrimary },
	{ "phlogistinator", nMaskPyro, CCustomWeaponModels::kSlotPrimary },
	{ "rainblower", nMaskPyro, CCustomWeaponModels::kSlotPrimary },
	{ "flameball", nMaskPyro, CCustomWeaponModels::kSlotPrimary },
	{ "flaregun", nMaskPyro, CCustomWeaponModels::kSlotSecondary },
	{ "detonator", nMaskPyro, CCustomWeaponModels::kSlotSecondary },
	{ "scorch_shot", nMaskPyro, CCustomWeaponModels::kSlotSecondary },
	{ "fireaxe", nMaskPyro, CCustomWeaponModels::kSlotMelee },
	{ "fire_axe", nMaskPyro, CCustomWeaponModels::kSlotMelee },
	{ "axtinguisher", nMaskPyro, CCustomWeaponModels::kSlotMelee },
	{ "powerjack", nMaskPyro, CCustomWeaponModels::kSlotMelee },
	{ "back_scratcher", nMaskPyro, CCustomWeaponModels::kSlotMelee },
	{ "thirddegree", nMaskPyro, CCustomWeaponModels::kSlotMelee },
	{ "neonsign", nMaskPyro, CCustomWeaponModels::kSlotMelee },
	{ "lollichop", nMaskPyro, CCustomWeaponModels::kSlotMelee },
	{ "gascan", nMaskPyro, CCustomWeaponModels::kSlotMelee }, // the gas passer

	// engineer: the toolbox, the demolition pda and the buildings have slots of
	// their own, so the three weapon slots stay free for the actual weapons
	{ "builder", nMaskEngineer, CCustomWeaponModels::kSlotBuilding }, // the toolbox (c_builder)
	{ "toolbox", nMaskEngineer, CCustomWeaponModels::kSlotBuilding },
	{ "dumpster", nMaskEngineer, CCustomWeaponModels::kSlotBuilding },
	{ "buildables", nMaskEngineer, CCustomWeaponModels::kSlotBuildables }, // sentry, dispenser, teleporters
	{ "pda", nMaskEngineer, CCustomWeaponModels::kSlotPda }, // the demolition pda (v_pda_engineer)
	{ "frontierjustice", nMaskEngineer, CCustomWeaponModels::kSlotPrimary },
	{ "pomson", nMaskEngineer, CCustomWeaponModels::kSlotPrimary },
	{ "righteousbison", nMaskEngineer, CCustomWeaponModels::kSlotPrimary },
	{ "wrangler", nMaskEngineer, CCustomWeaponModels::kSlotSecondary },
	{ "manmelter", nMaskEngineer, CCustomWeaponModels::kSlotSecondary },
	{ "wrench", nMaskEngineer, CCustomWeaponModels::kSlotMelee },
	{ "c_jag", nMaskEngineer, CCustomWeaponModels::kSlotMelee },
	{ "gunslinger", nMaskEngineer, CCustomWeaponModels::kSlotMelee },

	// sniper
	{ "sniper", nMaskSniper, CCustomWeaponModels::kSlotPrimary },
	{ "rifle", nMaskSniper, CCustomWeaponModels::kSlotPrimary },
	{ "awp", nMaskSniper, CCustomWeaponModels::kSlotPrimary },
	{ "c_bow", nMaskSniper, CCustomWeaponModels::kSlotPrimary },
	{ "arrow", nMaskSniper, CCustomWeaponModels::kSlotPrimary },
	{ "smg", nMaskSniper, CCustomWeaponModels::kSlotSecondary },
	{ "jar", nMaskSniper, CCustomWeaponModels::kSlotSecondary },
	{ "w_club", nMaskSniper, CCustomWeaponModels::kSlotMelee }, // the club weapon's world model (the kukri)
	{ "kukri", nMaskSniper, CCustomWeaponModels::kSlotMelee },
	{ "machete", nMaskSniper, CCustomWeaponModels::kSlotMelee },

	// spy
	{ "revolver", nMaskSpy, CCustomWeaponModels::kSlotPrimary },
	{ "ambassador", nMaskSpy, CCustomWeaponModels::kSlotPrimary },
	{ "letranger", nMaskSpy, CCustomWeaponModels::kSlotPrimary },
	{ "sapper", nMaskSpy, CCustomWeaponModels::kSlotBuilding }, // a building-slot item, not one of the weapon slots
	{ "knife", nMaskSpy, CCustomWeaponModels::kSlotMelee },
	{ "eternal_reward", nMaskSpy, CCustomWeaponModels::kSlotMelee },
	{ "switchblade", nMaskSpy, CCustomWeaponModels::kSlotMelee },
	{ "kunai", nMaskSpy, CCustomWeaponModels::kSlotMelee },
	{ "voodoo_pin", nMaskSpy, CCustomWeaponModels::kSlotMelee },
	// the watches: the invisibility watch, the dead ringer, the cloak and
	// dagger - and the disguise kit, what little of it a model names
	{ "watch", nMaskSpy, CCustomWeaponModels::kSlotPda },
	{ "dead_ringer", nMaskSpy, CCustomWeaponModels::kSlotPda },
	{ "cloak", nMaskSpy, CCustomWeaponModels::kSlotPda },
	{ "disguise", nMaskSpy, CCustomWeaponModels::kSlotPda },
};

int CCustomWeaponModels::SlotForStockPath(const std::string &strPath, int nClass)
{
	if (nClass < 1 || nClass > 9)
		return kSlotUnknown;

	const uint32_t nClassBit = 1u << (nClass - 1);

	for (const auto &name : aWeaponSlotNames)
	{
		if ((name.m_nMask & nClassBit) && strstr(strPath.c_str(), name.m_pszName))
			return name.m_nSlot;
	}

	return kSlotUnknown;
}

// The drop zones' folder layout as one comparable value: every folder
// ScanPacks looks for pack roots in - the two roots, the folders directly
// inside them and one level further down - each with its write time. A
// folder's write time changes whenever something is created, deleted or
// renamed right inside it, so a pack folder showing up or going away, or an
// existing one growing its own models / materials folder, changes the value.
// Files arriving inside folders that are already there do not: those change
// what a pack holds, not which packs there are, and the menu's Refresh
// rescans for them. GetPackNames compares the value between two of its
// checks and walks the files only when it moved
static std::vector<std::pair<std::filesystem::path, std::filesystem::file_time_type>> PackFolderSignature(const std::filesystem::path &fsWork)
{
	std::vector<std::pair<std::filesystem::path, std::filesystem::file_time_type>> vecOut;

	// one folder's write time, by its path. A folder that cannot be read is
	// left out, the way ScanPacks skips what it cannot read
	const auto Take = [&vecOut](const std::filesystem::path &path) {
		std::error_code ec;
		const auto tpWrite = std::filesystem::last_write_time(path, ec);
		if (!ec)
			vecOut.emplace_back(path, tpWrite);
	};

	// the folders directly inside one folder
	const auto Folders = [](const std::filesystem::path &path) {
		std::vector<std::filesystem::path> vecFolders;
		std::error_code ec;
		for (std::filesystem::directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec))
		{
			if (it->is_directory(ec))
				vecFolders.push_back(it->path());
		}

		return vecFolders;
	};

	for (const auto &root : { fsWork / "user_models" / "own_weapon_model", fsWork / "own_weapon_model_src" })
	{
		Take(root);

		for (const auto &fsPack : Folders(root))
		{
			Take(fsPack);

			for (const auto &fsInner : Folders(fsPack))
				Take(fsInner);
		}
	}

	// the order the file system hands the folders out in is no promise
	std::sort(vecOut.begin(), vecOut.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
	return vecOut;
}

void CCustomWeaponModels::ScanPacks(std::vector<Pack_t> &vecOut)
{
	vecOut.clear();

	const auto &workFolder = U::Storage->GetWorkFolder();
	const auto userModels = workFolder / "user_models";
	const auto ownRoot = userModels / "own_weapon_model";
	const auto srcRoot = workFolder / "own_weapon_model_src";

	const auto IsPackRoot = [](const std::filesystem::path &path) {
		std::error_code ec;
		return std::filesystem::exists(path / "models", ec) || std::filesystem::exists(path / "materials", ec);
	};

	// (root folder, key before it is made unique). Sorted by key, so "the
	// first pack wins" comes out the same on every build
	std::vector<std::pair<std::filesystem::path, std::string>> vecRoots;
	if (IsPackRoot(ownRoot))
		vecRoots.emplace_back(ownRoot, "root");

	std::error_code ec;
	for (std::filesystem::directory_iterator it(ownRoot, ec), end; !ec && it != end; it.increment(ec))
	{
		if (!it->is_directory(ec))
			continue;

		// the pack folder itself, or one level down (a zip that extracted
		// into a nested folder)
		if (IsPackRoot(it->path()))
		{
			vecRoots.emplace_back(it->path(), it->path().filename().string());
			continue;
		}

		std::error_code ecInner;
		for (std::filesystem::directory_iterator inner(it->path(), ecInner), innerEnd; !ecInner && inner != innerEnd; inner.increment(ecInner))
		{
			if (inner->is_directory(ecInner) && IsPackRoot(inner->path()))
				vecRoots.emplace_back(inner->path(), it->path().filename().string() + "_" + inner->path().filename().string());
		}
	}

	// .vpk files dropped into the drop zone extract to folders OUTSIDE
	// user_models (their contents must never shadow stock files): one pack
	// per vpk, named after the file - the pack folder itself, or one level
	// down (a vpk whose contents sit wrapped in their own folder)
	std::error_code ecSrc;
	int nVpkFolders = 0;
	for (std::filesystem::directory_iterator it(srcRoot, ecSrc), end; !ecSrc && it != end; it.increment(ecSrc))
	{
		if (!it->is_directory(ecSrc))
			continue;

		if (IsPackRoot(it->path()))
		{
			vecRoots.emplace_back(it->path(), it->path().filename().string());
			nVpkFolders++;
			continue;
		}

		std::error_code ecInner;
		for (std::filesystem::directory_iterator inner(it->path(), ecInner), innerEnd; !ecInner && inner != innerEnd; inner.increment(ecInner))
		{
			if (inner->is_directory(ecInner) && IsPackRoot(inner->path()))
			{
				vecRoots.emplace_back(inner->path(), it->path().filename().string());
				nVpkFolders++;
			}
		}
	}

	// the flat extraction of the builds before per-vpk folders: every vpk
	// melted into one pack called "vpk". Only offered while nothing newer
	// sits beside it, so a re-dropped vpk never shows twice
	if (!nVpkFolders && IsPackRoot(srcRoot))
		vecRoots.emplace_back(srcRoot, "vpk");

	std::sort(vecRoots.begin(), vecRoots.end(), [](const auto &a, const auto &b) {
		return _stricmp(a.second.c_str(), b.second.c_str()) < 0;
	});

	std::set<std::string> setKeys;
	for (auto &[fsRoot, strKey] : vecRoots)
	{
		std::string strSafe;
		for (const char ch : strKey)
		{
			const bool bKeep = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
			strSafe.push_back(bKeep ? static_cast<char>(tolower(static_cast<unsigned char>(ch))) : '_');
			if (strSafe.size() >= 40)
				break;
		}

		while (!strSafe.empty() && strSafe.back() == '_')
			strSafe.pop_back();
		if (strSafe.empty())
			strSafe = "pack";

		std::string strUnique = strSafe;
		for (int nSuffix = 2; setKeys.count(strUnique); nSuffix++)
			strUnique = strSafe + "_" + std::to_string(nSuffix);
		setKeys.insert(strUnique);

		Pack_t pack;
		pack.m_fsRoot = fsRoot;
		pack.m_strKey = strUnique;

		std::error_code ecScan;
		for (std::filesystem::recursive_directory_iterator it(fsRoot, ecScan), end; !ecScan && it != end; it.increment(ecScan))
		{
			if (it->is_directory(ecScan))
			{
				if (it.depth() >= 10)
					it.disable_recursion_pending();
				continue;
			}

			if (!it->is_regular_file(ecScan))
				continue;

			const auto strExt = it->path().extension().string();
			const bool bMaterial = !_stricmp(strExt.c_str(), ".vmt") || !_stricmp(strExt.c_str(), ".vtf");
			if (_stricmp(strExt.c_str(), ".mdl") && !bMaterial)
				continue;

			const auto strRel = it->path().lexically_relative(fsRoot).generic_string();
			if (strRel.empty() || strRel.find("..") != std::string::npos)
				continue;

			std::string strLower = ToLower(strRel);
			const bool bModels = !bMaterial && !_strnicmp(strLower.c_str(), "models/", 7);
			if (bModels || (bMaterial && !_strnicmp(strLower.c_str(), "materials/", 10)))
			{
				const uint32_t nMask = ClassMaskForPath(strLower);
				pack.m_nClassMask |= nMask;

				// which slots of which classes the file names cover, the same
				// mask deciding for which classes it counts at all - a
				// material-only pack's paths name its weapon just the same
				// (the demolition pda's screen sits in
				// materials\models\weapons\v_pda_engineer)
				for (int nClass = 1; nClass <= 9; nClass++)
				{
					if (!(nMask & (1u << (nClass - 1))))
						continue;

					const int nSlot = SlotForStockPath(strLower, nClass);
					if (nSlot != kSlotUnknown)
						pack.m_nSlotMask[nClass] |= 1u << nSlot;
				}

				if (bModels)
					pack.m_vecModels.push_back(it->path());
				else
					pack.m_setMaterials.insert(std::move(strLower));
			}
		}

		if (!pack.m_vecModels.empty() || !pack.m_setMaterials.empty())
			vecOut.push_back(std::move(pack));
	}
}

void CCustomWeaponModels::CollectPacks()
{
	ScanPacks(m_vecPacks);
}

void CCustomWeaponModels::EnsurePackMaterials(Pack_t &pack)
{
	if (pack.m_bMaterialsCopied)
		return;

	pack.m_bMaterialsCopied = true;

	const auto fsSrc = pack.m_fsRoot / "materials";
	std::error_code ecIt;
	if (!std::filesystem::exists(fsSrc, ecIt))
		return;

	const auto fsDest = U::Storage->GetWorkFolder() / "user_models" / "materials" / pszPrivateMaterials / pack.m_strKey;

	int nCopied = 0;
	for (std::filesystem::recursive_directory_iterator it(fsSrc, ecIt), end; !ecIt && it != end; it.increment(ecIt))
	{
		if (!it->is_regular_file(ecIt))
			continue;

		const auto strExt = it->path().extension().string();
		if (_stricmp(strExt.c_str(), ".vmt") && _stricmp(strExt.c_str(), ".vtf"))
			continue;

		const auto fsDestFile = fsDest / it->path().lexically_relative(fsSrc);

		std::error_code ecDir;
		std::filesystem::create_directories(fsDestFile.parent_path(), ecDir);

		std::error_code ecWrite;
		if (!_stricmp(strExt.c_str(), ".vmt"))
		{
			std::vector<uint8_t> vecData;
			if (!ReadLocalFile(it->path(), vecData))
				continue;

			const auto strRel = it->path().lexically_relative(fsSrc).generic_string();
			const std::string strDir = strRel.find('/') == std::string::npos ? std::string() : ToLower(strRel.substr(0, strRel.rfind('/')));
			const std::string strText = RewriteVmt(std::string(vecData.begin(), vecData.end()), pack.m_strKey, pack.m_setMaterials, strDir);
			if (WriteLocalFile(fsDestFile, strText.data(), strText.size()))
				nCopied++;
		}
		else
		{
			std::filesystem::copy_file(it->path(), fsDestFile, std::filesystem::copy_options::overwrite_existing, ecWrite);
			if (!ecWrite)
				nCopied++;
		}
	}

	if (nCopied > 0)
		I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom weapon models: pack '%s' - %i material file(s) taken into materials\\%s\\%s\n", pack.m_strKey.c_str(), nCopied, pszPrivateMaterials, pack.m_strKey.c_str());
}

bool CCustomWeaponModels::BuildEntry(const std::string &strStockPath, Pack_t &pack, Entry_t &entry)
{
	// weapons\c_models\c_scattergun.mdl
	const std::string strRel = strStockPath.size() > 7 ? strStockPath.substr(7) : std::string();
	const std::filesystem::path fsRel = std::filesystem::path(strRel).lexically_normal();
	const std::string strStem = fsRel.stem().string();
	if (strRel.empty() || strRel.find("..") != std::string::npos || strStem.empty())
		return false;

	// each pack's copy sits under its own folder: two packs may replace the
	// same stock model, and each of them is a model of its own
	const auto userModels = U::Storage->GetWorkFolder() / "user_models";
	const auto fsSelfDir = userModels / "models" / "necromancer" / "self" / "w" / pack.m_strKey / fsRel.parent_path();
	entry.m_strSelfPath = std::string(pszSelfRoot) + pack.m_strKey + "/" + (fsRel.parent_path() / strStem).generic_string() + ".mdl";

	// the model itself: the pack's own file, or a private copy of the stock one
	const auto fsPackMdl = pack.m_fsRoot / "models" / fsRel;
	std::error_code ec;
	const bool bOwnModel = std::filesystem::is_regular_file(fsPackMdl, ec);

	std::vector<uint8_t> vecMdl;
	if (bOwnModel)
		ReadLocalFile(fsPackMdl, vecMdl);
	else
		GameFiles::Read(strStockPath.c_str(), vecMdl);

	if (vecMdl.empty())
	{
		I::CVar->ConsoleColorPrintf({ 255, 70, 70, 255 }, "[Necromancer] custom weapon models: could not read %s%s\n", strStockPath.c_str(), bOwnModel ? "" : " (not in the game files)");
		return false;
	}

	std::string strError;
	if (!BuildPrivateModel(vecMdl, pack.m_strKey, pack.m_setMaterials, strError))
	{
		I::CVar->ConsoleColorPrintf({ 255, 70, 70, 255 }, "[Necromancer] custom weapon models: %s skipped - %s\n", strStockPath.c_str(), strError.c_str());
		return false;
	}

	// the render sidecars come from the SAME source as the .mdl: mdlcache
	// matches their checksums against the model's, so a stock .vvd under a
	// custom .mdl is refused whole
	static constexpr const char *pszSidecars[] = { ".vvd", ".dx80.vtx", ".dx90.vtx", ".sw.vtx", ".phy", ".ani" };

	struct Sidecar_t
	{
		const char *pszExt;
		std::vector<uint8_t> m_vecData;
	};
	std::vector<Sidecar_t> vecSidecars;
	bool bHasVvd = false;
	bool bHasVtx = false;

	for (const char *pszExt : pszSidecars)
	{
		std::vector<uint8_t> vecData;
		if (bOwnModel)
		{
			const auto fsPackFile = fsPackMdl.parent_path() / (strStem + pszExt);
			std::error_code ecExists;
			if (std::filesystem::is_regular_file(fsPackFile, ecExists))
				ReadLocalFile(fsPackFile, vecData);
		}
		else
		{
			// the stock .mdl path minus its extension, plus the sidecar's
			GameFiles::Read((strStockPath.substr(0, strStockPath.size() - 4) + pszExt).c_str(), vecData);
		}

		if (vecData.empty())
			continue;

		if (!_stricmp(pszExt, ".vvd"))
			bHasVvd = true;
		else if (!_stricmp(pszExt, ".dx90.vtx"))
			bHasVtx = true;

		vecSidecars.push_back({ pszExt, std::move(vecData) });
	}

	// bail before writing anything if the source doesn't carry the minimum
	// render data
	if (!bHasVvd || !bHasVtx)
	{
		I::CVar->ConsoleColorPrintf({ 255, 70, 70, 255 }, "[Necromancer] custom weapon models: %s is missing its %s (needed for rendering)\n", strStockPath.c_str(), bHasVvd ? ".dx90.vtx" : ".vvd");
		return false;
	}

	// everything validated: write the private copy. The path it lands under
	// never shadows the stock file, which is what lets everyone else stay
	// stock while only the local player swaps
	std::filesystem::create_directories(fsSelfDir, ec);
	const auto fsSelfMdl = fsSelfDir / (strStem + ".mdl");

	bool bWritten = WriteLocalFile(fsSelfMdl, vecMdl.data(), vecMdl.size());
	for (const auto &tSidecar : vecSidecars)
	{
		if (!bWritten)
			break;

		const auto fsFile = fsSelfDir / (strStem + tSidecar.pszExt);
		bWritten = WriteLocalFile(fsFile, tSidecar.m_vecData.data(), tSidecar.m_vecData.size());
	}

	if (!bWritten)
	{
		// never leave a half set behind
		std::filesystem::remove(fsSelfMdl, ec);
		for (const auto &tSidecar : vecSidecars)
			std::filesystem::remove(fsSelfDir / (strStem + tSidecar.pszExt), ec);

		I::CVar->ConsoleColorPrintf({ 255, 70, 70, 255 }, "[Necromancer] custom weapon models: could not write the copy of %s\n", strStockPath.c_str());
		return false;
	}

	// a model is only any good with its materials findable
	EnsurePackMaterials(pack);

	entry.m_strStockPath = strStockPath;
	entry.m_strPackKey = pack.m_strKey;
	return true;
}

void CCustomWeaponModels::Rebuild()
{
	m_vecEntries.clear();
	m_vecPendingInfer.clear();
	m_bPackNamesDirty = true; // the picker's own list follows the build on its next ask

	CollectPacks();

	// only the packs some class picked are built from: nothing is swapped
	// until a pack is picked for a class's slot (Skins > Custom Weapon
	// Models), the way the Custom Player Models group assigns a body. A pick
	// that is not in the folder any more builds nothing for its class - said
	// below, slot by slot
	m_vecGonePicks.clear();
	const int nFoundPacks = static_cast<int>(m_vecPacks.size());
	{
		std::vector<Pack_t> vecKept;
		for (auto &pack : m_vecPacks)
		{
			if (PackPickedAnywhere(pack.m_strKey))
				vecKept.push_back(std::move(pack));
		}

		m_vecPacks = std::move(vecKept);
	}

	for (int n = 1; n <= 9; n++)
	{
		for (int nSlot = 0; nSlot < kWeaponSlotCount; nSlot++)
		{
			const std::string *pstrPick = PickVar(n, nSlot);
			if (!pstrPick)
				continue;

			if (!IsStockPick(*pstrPick) && !HasBuiltPack(*pstrPick)
				&& std::find(m_vecGonePicks.begin(), m_vecGonePicks.end(), *pstrPick) == m_vecGonePicks.end())
				m_vecGonePicks.push_back(*pstrPick);
		}
	}

	const auto userModels = U::Storage->GetWorkFolder() / "user_models";

	// both output trees are this feature's own: a pack that went away must
	// not leave a private copy or a material behind
	std::error_code ec;
	std::filesystem::remove_all(userModels / "models" / "necromancer" / "self" / "w", ec);
	std::filesystem::remove_all(userModels / "materials" / pszPrivateMaterials, ec);

	for (auto &pack : m_vecPacks)
	{
		for (const auto &fsMdl : pack.m_vecModels)
		{
			const std::string strStock = "models/" + ToLower(fsMdl.lexically_relative(pack.m_fsRoot / "models").generic_string());

			if (IsClassFeatureModel(strStock))
			{
				I::CVar->ConsoleColorPrintf({ 255, 200, 70, 255 }, "[Necromancer] custom weapon models: %s ignored - class bodies and c_<class>_arms belong in own_player_model (Custom Models picker)\n", strStock.c_str());
				continue;
			}

			// another pack's copy of the same model stays a copy of its own:
			// which one a class gets is its pick's say (FindEntryForClass)
			Entry_t *pFirst = FindEntry(strStock);

			Entry_t entry;
			if (!BuildEntry(strStock, pack, entry))
				continue;

			// nothing in the game answers to that path: the copy can never
			// be asked for (a pack with its own folder layout, mostly)
			if (!GameFiles::Exists(strStock.c_str()))
				I::CVar->ConsoleColorPrintf({ 255, 200, 70, 255 }, "[Necromancer] custom weapon models: %s is not a stock model path - unused\n", strStock.c_str());

			I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom weapon models: %s <- pack '%s'\n", strStock.c_str(), pack.m_strKey.c_str());
			m_vecEntries.push_back(std::move(entry));

			if (pFirst)
				I::CVar->ConsoleColorPrintf({ 255, 200, 70, 255 }, "[Necromancer] custom weapon models: pack '%s' replaces %s as well - each class gets the copy of the pack picked for it\n", pack.m_strKey.c_str(), strStock.c_str());
		}
	}

	m_bBuilt = true;
	m_bSweepNeeded = true;

	// the classes whose pick is not in the folder: nothing is built for them
	// until they pick another pack
	for (const auto &strPick : m_vecGonePicks)
	{
		for (int n = 1; n <= 9; n++)
		{
			for (int nSlot = 0; nSlot < kWeaponSlotCount; nSlot++)
			{
				const std::string *pstrPick = PickVar(n, nSlot);
				if (pstrPick && *pstrPick == strPick)
					I::CVar->ConsoleColorPrintf({ 255, 200, 70, 255 }, "[Necromancer] custom weapon models: pack '%s' (picked for %s %s) is not in user_models\\own_weapon_model - that slot keeps its stock weapons\n", strPick.c_str(), pszClassNames[n], pszSlotNames[nSlot]);
			}
		}
	}

	if (m_vecPacks.empty())
	{
		// the folder itself empty is said as the mistake it is; packs in there
		// but none picked is the feature's idle state - said once per build,
		// so "it does nothing" has an answer in the console
		if (!nFoundPacks)
			I::CVar->ConsoleColorPrintf({ 255, 200, 70, 255 }, "[Necromancer] custom weapon models: no pack in user_models\\own_weapon_model (drop one laid out like tf\\custom: <pack>\\models and/or <pack>\\materials)\n");
		else
			I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom weapon models: %i pack(s) in own_weapon_model, none picked - nothing swaps until a pack is picked for a class (Skins > Custom Weapon Models)\n", nFoundPacks);
	}
	else
		I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom weapon models: %i pack(s), %i private model cop%s - only your own weapons change\n",
			static_cast<int>(m_vecPacks.size()), static_cast<int>(m_vecEntries.size()), m_vecEntries.size() == 1 ? "y" : "ies");
}

CCustomWeaponModels::Entry_t *CCustomWeaponModels::FindEntry(const std::string &strStockPath)
{
	for (auto &entry : m_vecEntries)
	{
		if (entry.m_strStockPath == strStockPath)
			return &entry;
	}

	return nullptr;
}

CCustomWeaponModels::Entry_t *CCustomWeaponModels::FindEntryForClass(const std::string &strStockPath, int nClass)
{
	// entries come out of the build in pack name order; the weapon gets the
	// copy of the pack its class picked for the SLOT the stock model belongs
	// to (one pick per slot, so there is no tie to break)
	for (auto &entry : m_vecEntries)
	{
		if (entry.m_strStockPath == strStockPath && PackWantedForSlotPick(entry.m_strPackKey, nClass, strStockPath))
			return &entry;
	}

	return nullptr;
}

CCustomWeaponModels::Entry_t *CCustomWeaponModels::InferEntry(int nStockIndex, int nClass, bool &bDecided)
{
	bDecided = false;

	const model_t *pModel = I::ModelInfoClient->GetModel(nStockIndex);
	const studiohdr_t *pHdr = pModel ? I::ModelInfoClient->GetStudiomodel(pModel) : nullptr;
	const char *pszName = pModel ? I::ModelInfoClient->GetModelName(pModel) : nullptr;
	if (!pHdr || !pszName || !pszName[0])
		return nullptr; // still streaming in: asked again next tick

	bDecided = true;

	const std::string strPath = NormalizePath(pszName);
	if (Entry_t *pEntry = FindEntryForClass(strPath, nClass))
		return pEntry;
	if (IsClassFeatureModel(strPath))
		return nullptr;

	// bounded reads into the live header, the same limits the file patch takes
	const auto *pBytes = reinterpret_cast<const char *>(pHdr);
	const int nLength = pHdr->length;
	const auto strAt = [pBytes, nLength](int nOff, const char *&pszOut) {
		if (nOff < nStudioFixedSize || nOff >= nLength)
			return false;

		pszOut = pBytes + nOff;
		return memchr(pszOut, 0, static_cast<size_t>(nLength - nOff)) != nullptr;
	};

	std::vector<std::string> vecCd;
	for (int i = 0; i < pHdr->numcdtextures && i < 32; i++)
	{
		int nOff = 0;
		if (pHdr->cdtextureindex < nStudioFixedSize || pHdr->cdtextureindex + 4 * i + 4 > nLength)
			break;
		memcpy(&nOff, pBytes + pHdr->cdtextureindex + 4 * i, sizeof(nOff));

		const char *pszCd = nullptr;
		if (strAt(nOff, pszCd))
			vecCd.emplace_back(pszCd);
	}
	vecCd.emplace_back("");

	const auto userModels = U::Storage->GetWorkFolder() / "user_models";
	std::vector<std::string> vecCandidates;

	for (int i = 0; i < pHdr->numtextures && i < 1024; i++)
	{
		const int nEntry = pHdr->textureindex + i * nStudioTextureSize;
		if (nEntry < nStudioFixedSize || nEntry + 4 > nLength)
			break;

		int nNameIndex = 0;
		memcpy(&nNameIndex, pBytes + nEntry, sizeof(nNameIndex));

		// sznameindex is relative to the texture entry itself
		const char *pszTexture = nullptr;
		if (!strAt(nEntry + nNameIndex, pszTexture))
			continue;

		vecCandidates.clear();
		MaterialCandidates(pszTexture, vecCd, vecCandidates);

		for (const auto &strCand : vecCandidates)
		{
			const std::string strVmt = "materials/" + strCand + ".vmt";

			for (auto &pack : m_vecPacks)
			{
				// only the pack the class picked for the slot this model
				// belongs to can be the one behind it
				if (!PackWantedForSlotPick(pack.m_strKey, nClass, strPath))
					continue;

				if (!pack.m_setMaterials.count(strVmt))
				{
					// textures only: the stock .vmt comes along instead,
					// rewritten onto the pack's textures
					std::string strText;
					if (!CopyStockVmtWithPackTextures(strVmt, pack.m_strKey, pack.m_setMaterials, strText))
						continue;

					EnsurePackMaterials(pack); // the textures have to exist under the private root
					const auto fsVmt = userModels / "materials" / pszPrivateMaterials / pack.m_strKey / (strCand + ".vmt");
					std::error_code ec;
					std::filesystem::create_directories(fsVmt.parent_path(), ec);
					if (!WriteLocalFile(fsVmt, strText.data(), strText.size()))
						continue;
				}

				Entry_t entry;
				if (!BuildEntry(strPath, pack, entry))
					return nullptr;

				I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom weapon models: %s <- pack '%s' (materials only)\n", strPath.c_str(), pack.m_strKey.c_str());
				m_vecEntries.push_back(std::move(entry));
				return &m_vecEntries.back();
			}

			// the material the stock model really uses, and no pack changes it
			if (GameFiles::Exists(strVmt.c_str()))
				break;
		}
	}

	return nullptr;
}

// ---- runtime -------------------------------------------------------------------

void CCustomWeaponModels::Refresh()
{
	if (!I::EngineClient->IsInGame() || G::bLevelTransition)
	{
		// the game's files answer only inside a game: build on the next tick that is one
		ForgetRuntime();
		m_bBuilt = false;
		return;
	}

	RebuildLive();
}

void CCustomWeaponModels::RebuildLive()
{
	// anything still on a private copy goes back to stock first: the files
	// underneath its model are about to be rewritten
	if (!m_strRuntimeLevel.empty() && m_strRuntimeLevel == I::EngineClient->GetLevelName())
	{
		// the 3D class panels first: the game's own item switch, on the stock
		// model, makes them give their reference on the private models back.
		// A model a panel still referenced would stay registered, and the
		// re-registration below would hand out its OLD data under the new files
		m_bItemPanelsStock = true;
		ReattachItemPanels(false);
		m_bItemPanelsStock = false;

		RestoreAll();

		// RestoreAll only reaches tracked swaps - a mesh whose slot was lost
		// keeps the copy here. The sweep sends anything still showing one of
		// our models back to stock while they are still registered, so no
		// entity is left on files the rebuild below is about to delete
		SweepGhosts();
	}

	ForgetRuntime();
	Rebuild();
}

void CCustomWeaponModels::OnLevelInit()
{
	// the first map after an injection has nothing built yet; later ones keep
	// the copies the menu Refresh made (Refresh rebuilds them)
	if (!m_bBuilt)
		Rebuild();

	m_bSweepNeeded = m_bBuilt;
}

void CCustomWeaponModels::OnLevelShutdown()
{
	// the tracked entities die with the level, and nothing of theirs is ever
	// read again - dropped here, before a same-map reload can hand their
	// memory to new entities. The runtime half is released on the first tick
	// of the next level (ForgetRuntime), the engine's own order for it
	for (auto &swap : m_aSwaps)
		swap = {};

	// the drops waiting for the pump die with it too, and the death they
	// would have been told by was in this level
	for (auto &drop : m_aPendingDrops)
		drop = {};

	m_nPendingDropsNext = 0;
	m_bLocalAlive = false;
	m_bLocalDeath = false;

	// ... which is AFTER the next level already created its entities: the hook
	// runs for those before that first tick. A model of the level that ends
	// must not be handed out to them there - it would be tracked, and then
	// dropped unread by ForgetRuntime, leaving a client-only weapon mesh on
	// a model nobody references any more. Unresolved here = the hook answers
	// stock until the entry is registered anew in the new level
	for (auto &entry : m_vecEntries)
	{
		entry.m_bResolved = false;
		entry.m_pModel = nullptr;
		entry.m_bWanted = false; // what asked for it belonged to this level
		entry.m_nStockIndex = 0; // a precache index of the level that ended
	}

	m_vecPendingInfer.clear();
	m_strRuntimeLevel.clear();

	// the 3D class panels die with the level, and their destructor unreferences
	// the private models it showed (the game's own index vector) - forgotten
	// here, never read again in the next level
	for (auto &panel : m_aItemPanels)
		panel = {};

	m_bItemPanelsOn = false;
	m_bPanelWeaponLine = false;
}

void CCustomWeaponModels::Invalidate()
{
	// the flush frees the private models' cached pointers. Swaps of the level
	// still running go back to stock while their entities are alive; the ones
	// of a level that ended were already dropped unread (OnLevelShutdown)
	if (I::EngineClient->IsInGame() && !G::bLevelTransition && !m_strRuntimeLevel.empty() && m_strRuntimeLevel == I::EngineClient->GetLevelName())
	{
		// the 3D class panels give their copies up first, the same way (see
		// RebuildLive)
		m_bItemPanelsStock = true;
		ReattachItemPanels(false);
		m_bItemPanelsStock = false;

		RestoreAll();
	}

	ForgetRuntime();
	m_bSweepNeeded = m_bBuilt;
}

void CCustomWeaponModels::ForgetRuntime()
{
	for (auto &entry : m_vecEntries)
	{
		// drop our engine reference first - a dynamic model only stays
		// registered while something references it
		if (entry.m_nIndex < -1 && entry.m_bQueued && I::ModelInfoClient)
			I::ModelInfoClient->ReleaseDynamicModel(entry.m_nIndex);

		Entry_t tFresh;
		tFresh.m_strStockPath = std::move(entry.m_strStockPath);
		tFresh.m_strSelfPath = std::move(entry.m_strSelfPath);
		tFresh.m_strPackKey = std::move(entry.m_strPackKey);
		entry = std::move(tFresh);
	}

	for (auto &swap : m_aSwaps)
		swap = {};

	for (auto &drop : m_aPendingDrops)
		drop = {};

	m_nPendingDropsNext = 0;
	m_bLocalAlive = false;
	m_bLocalDeath = false;

	ForgetDecisions();
}

void CCustomWeaponModels::ForgetDecisions()
{
	for (auto &cache : m_aIndexCache)
		cache = {};

	m_nIndexCacheNext = 0;
	m_vecPendingInfer.clear();
	m_setNoCopySaid.clear(); // other picks may ship a copy of a weapon said to have none
}

// true while pEntity is still the object whose vtable was stored with it
static bool IsSameObject(C_BaseEntity *pEntity, const void *pVTable)
{
	return pEntity && pVTable && *reinterpret_cast<void **>(pEntity) == pVTable;
}

void CCustomWeaponModels::RestoreSwap(Swap_t &swap)
{
	if (!IsSameObject(swap.m_pEntity, swap.m_pVTable))
	{
		swap = {}; // gone (deleted) - drop it rather than touch it
		return;
	}

	// only an entity still showing ours is touched: one the game
	// re-pointed meanwhile (another weapon, a respawn) has nothing of ours
	// on it. The field and the model pointer can disagree for a moment -
	// the pointer is what is actually rendered
	const short nCurrent = static_cast<short>(swap.m_pEntity->m_nModelIndex() & 0xFFFF);
	if (nCurrent != static_cast<short>(swap.m_nCustomIndex) && swap.m_pEntity->GetModel() != swap.m_pEntry->m_pModel)
	{
		swap = {};
		return;
	}

	// the game's own switch, straight through the trampoline: the hook
	// is not re-entered, so this stock switch is not translated back.
	// The slot is given up BEFORE the call - the switch runs game code,
	// and anything of the local player's it sends through the hook must
	// not land in the slot being processed
	const Swap_t tSwap = swap;
	swap = {};

	if (Signatures::CBaseAnimating_SetModelByIndex.Get() && tSwap.m_nStockIndex > 0)
		Signatures::CBaseAnimating_SetModelByIndex.Call<void>(tSwap.m_pEntity, tSwap.m_nStockIndex);
}

void CCustomWeaponModels::RestoreAll()
{
	for (auto &swap : m_aSwaps)
	{
		if (swap.m_pEntity)
			RestoreSwap(swap);
	}
}

void CCustomWeaponModels::RestoreUnwanted(int nClass)
{
	for (auto &swap : m_aSwaps)
	{
		if (!swap.m_pEntity)
			continue;

		// a dropped weapon keeps the copy it was dropped with, whatever class
		// the player moves on to; the option off is the one thing that takes
		// it back. The dead-slot check comes first: a stale pointer is never
		// read (RestoreSwap drops the slot itself)
		if (IsSameObject(swap.m_pEntity, swap.m_pVTable) && swap.m_bDrop)
		{
			if (CFG::CustomWeaponModels_Drop)
				continue;

			RestoreSwap(swap);
			continue;
		}

		if (!PackWantedForSlotPick(swap.m_pEntry->m_strPackKey, nClass, swap.m_pEntry->m_strStockPath))
			RestoreSwap(swap);
	}
}

bool CCustomWeaponModels::Track(C_BaseEntity *pEntity, int nStockIndex, Entry_t &entry, bool bDrop)
{
	const auto pVTable = *reinterpret_cast<void **>(pEntity);

	Swap_t *pFree = nullptr;
	for (auto &swap : m_aSwaps)
	{
		if (swap.m_pEntity == pEntity && swap.m_pVTable == pVTable)
		{
			swap.m_nStockIndex = nStockIndex;
			swap.m_nCustomIndex = entry.m_nIndex;
			swap.m_pEntry = &entry;
			swap.m_bDrop = bDrop;
			return true;
		}

		// a freed-and-reused block carries some other object's vtable by now
		if (!pFree && (!swap.m_pEntity || *reinterpret_cast<void **>(swap.m_pEntity) != swap.m_pVTable))
			pFree = &swap;
	}

	if (!pFree)
		return false; // every slot live: the entity keeps the model until the game switches it itself

	*pFree = {};
	pFree->m_pEntity = pEntity;
	pFree->m_pVTable = pVTable;
	pFree->m_nStockIndex = nStockIndex;
	pFree->m_nCustomIndex = entry.m_nIndex;
	pFree->m_pEntry = &entry;
	pFree->m_bDrop = bDrop;
	return true;
}

void CCustomWeaponModels::ApplyEntry(C_BaseEntity *pEntity, int nStockIndex, Entry_t &entry, bool bDrop)
{
	if (!pEntity || entry.m_nIndex >= -1 || !entry.m_pModel || !Signatures::CBaseAnimating_SetModelByIndex.Get())
		return;

	// remembered first: whatever the game last put on it is the model to put back
	if (!Track(pEntity, nStockIndex, entry, bDrop) && bDrop)
		return; // a drop nobody remembers could never be put back on stock

	const short nCurrent = static_cast<short>(pEntity->m_nModelIndex() & 0xFFFF);
	if (nCurrent == static_cast<short>(entry.m_nIndex) && pEntity->GetModel() == entry.m_pModel)
		return;

	Signatures::CBaseAnimating_SetModelByIndex.Call<void>(pEntity, entry.m_nIndex);
}

bool CCustomWeaponModels::ResolveEntry(Entry_t &entry)
{
	if (!I::ModelInfoClient || !I::MDLCache)
		return false;

	if (entry.m_bResolved)
		return entry.m_pModel && I::ModelInfoClient->GetModel(entry.m_nIndex) == entry.m_pModel;
	if (entry.m_bFailed)
		return false;

	auto Fail = [&entry](const char *pszWhy) {
		entry.m_bFailed = true;
		I::CVar->ConsoleColorPrintf({ 255, 70, 70, 255 }, "[Necromancer] custom weapon models: %s - %s (stays stock)\n", entry.m_strSelfPath.c_str(), pszWhy);
	};

	// Register the model as a client-side dynamic model - the engine's own
	// path for models that only exist locally, resolved through the mounted
	// search paths (user_models). Success returns an ODD NEGATIVE index;
	// -1 is the only refusal. Only something the local player owns asked for
	// ever gets registered, so a pack's unused models cost nothing
	if (entry.m_nIndex == -1)
	{
		const int nRegistered = I::ModelInfoClient->RegisterDynamicModel(entry.m_strSelfPath.c_str(), true);
		if (nRegistered >= -1)
		{
			Fail("engine refused to load it");
			return false;
		}

		entry.m_nIndex = nRegistered;
		entry.m_tpStart = std::chrono::steady_clock::now();
	}

	// nothing loads until the model is referenced - AddRefDynamicModel is what
	// queues the actual load, so hold a reference for the life of the entry
	if (!entry.m_bQueued)
	{
		I::ModelInfoClient->AddRefDynamicModel(entry.m_nIndex);
		entry.m_bQueued = true;
	}

	// a model that never finishes is broken - fail it instead of retrying forever
	const bool bTimedOut = std::chrono::steady_clock::now() - entry.m_tpStart > std::chrono::seconds(8);

	if (I::ModelInfoClient->IsDynamicModelLoading(entry.m_nIndex))
	{
		if (bTimedOut)
			Fail("never finished loading (missing .vvd/.vtx next to the .mdl?)");
		else if (!entry.m_bLoggedWaiting)
		{
			entry.m_bLoggedWaiting = true;
			I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom weapon models: loading %s ...\n", entry.m_strSelfPath.c_str());
		}

		return false;
	}

	const auto pModel = I::ModelInfoClient->GetModel(entry.m_nIndex);
	if (!pModel)
	{
		Fail("could not be loaded (not in the mounted folders - Other2 > Custom Models Active?)");
		return false;
	}

	const MDLHandle_t hModel = I::ModelInfoClient->GetCacheHandle(pModel);
	if (hModel == MDLHANDLE_INVALID || I::MDLCache->IsErrorModel(hModel))
	{
		Fail("is not a loadable model");
		return false;
	}

	// hardware data can be briefly unavailable while it streams in: retried
	// next tick without failing permanently
	const auto pHdr = I::ModelInfoClient->GetStudiomodel(pModel);
	const auto pHw = pHdr ? I::MDLCache->GetHardwareData(hModel) : nullptr;
	if (!pHdr || !pHw)
	{
		if (bTimedOut)
			Fail("never finished loading (missing .vvd/.vtx next to the .mdl?)");

		return false;
	}

	entry.m_pModel = pModel;
	entry.m_bResolved = true;

	I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom weapon models: loaded %s\n", entry.m_strSelfPath.c_str());
	return true;
}

CCustomWeaponModels::IndexCache_t *CCustomWeaponModels::FindIndexCache(int nModelIndex, int nClass)
{
	// a decision belongs to the class it was made for: under another class's
	// pick the same stock index may go to another pack's copy
	for (auto &cache : m_aIndexCache)
	{
		if (cache.m_nIndex == nModelIndex && cache.m_nClass == nClass)
			return &cache;
	}

	return nullptr;
}

CCustomWeaponModels::Entry_t *CCustomWeaponModels::EntryForModelIndex(int nModelIndex, int nClass)
{
	if (IndexCache_t *pCache = FindIndexCache(nModelIndex, nClass))
		return pCache->m_pEntry;

	const model_t *pModel = I::ModelInfoClient->GetModel(nModelIndex);
	const char *pszName = pModel ? I::ModelInfoClient->GetModelName(pModel) : nullptr;
	if (!pszName || !pszName[0])
		return nullptr; // not loaded yet: decided at the next sight

	Entry_t *pEntry = nullptr;
	bool bPending = false;

	// ours never map again, whatever copy of a copy it is
	const std::string strPath = NormalizePath(pszName);
	if (strncmp(strPath.c_str(), "models/necromancer/self/", 24))
	{
		pEntry = FindEntryForClass(strPath, nClass);
		if (!pEntry && !m_vecPacks.empty() && !IsClassFeatureModel(strPath))
		{
			// no pack ships this model FILE: it may still ship one of its
			// materials. That needs the stock model's texture table, read
			// once per tick by OnTick rather than inside a model switch
			bPending = true;
			if (std::none_of(m_vecPendingInfer.begin(), m_vecPendingInfer.end(), [nModelIndex](const auto &tPending) { return tPending.first == nModelIndex; }))
				m_vecPendingInfer.emplace_back(nModelIndex, std::chrono::steady_clock::now());
		}
	}

	// remembered: the hook runs for every model switch in the game
	IndexCache_t *pSlot = FindIndexCache(0, 0);
	if (!pSlot)
		pSlot = &m_aIndexCache[m_nIndexCacheNext++ % kMaxIndexCache];

	*pSlot = {};
	pSlot->m_nIndex = nModelIndex;
	pSlot->m_nClass = nClass;
	pSlot->m_pEntry = pEntry;
	pSlot->m_bPending = bPending;
	return pEntry;
}

bool CCustomWeaponModels::IsTrackedDrop(C_BaseEntity *pEntity) const
{
	if (!pEntity)
		return false;

	const auto pVTable = *reinterpret_cast<void *const *>(pEntity);
	for (const auto &swap : m_aSwaps)
	{
		if (swap.m_bDrop && swap.m_pEntity == pEntity && swap.m_pVTable == pVTable)
			return true;
	}

	return false;
}

bool CCustomWeaponModels::IsOwnedByLocal(C_BaseEntity *pEntity, C_BaseEntity *pLocal)
{
	// a weapon mesh attachment -> its weapon -> the player; a weapon,
	// building, projectile or cosmetic -> the player directly
	C_BaseEntity *pEntityWalk = pEntity;
	for (int n = 0; n < 2 && pEntityWalk; n++)
	{
		C_BaseEntity *pOwner = pEntityWalk->m_hOwnerEntity().Get();
		if (!pOwner)
			return false;

		if (pOwner == pLocal)
			return true;

		pEntityWalk = pOwner;
	}

	return false;
}

void CCustomWeaponModels::HandleDroppedWeapons(int nClass)
{
	if (!I::ClientEntityList)
		return;

	// A drop is handled on the tick after its report, outside the network
	// code the hook runs in. Whose it is cannot be looked up: the server
	// keeps the dropper to itself, so on the client every drop is unowned.
	// What tells the local player's own is when and where it appeared - the
	// server creates the drop in the very frame the player dies in, at the
	// dying player's weapon bone. So: the player died just now, and the drop
	// lies within reach of where they fell
	const auto now = std::chrono::steady_clock::now();
	const bool bDeathRecent = m_bLocalDeath && now - m_tpLocalDeath <= std::chrono::milliseconds(750);

	for (auto &drop : m_aPendingDrops)
	{
		if (!drop.m_pEntity)
			continue;

		// removed from the list, or its slot handed to something else: the
		// engine's word, not the block's. And nothing is waited for forever
		const auto pListed = I::ClientEntityList->GetClientEntity(drop.m_nEntIndex);
		const auto pEntity = pListed ? pListed->As<C_BaseEntity>() : nullptr;
		if (!pEntity || pEntity != drop.m_pEntity || now - drop.m_tpReported > std::chrono::seconds(10))
		{
			drop = {};
			continue;
		}

		bool bKeep = false;

		if (!drop.m_bConfirmed)
		{
			// decided once, on the tick after the report: a drop that is not
			// the local player's then never is (one lying about from an
			// earlier death does not become theirs because they die next to
			// it later). The option may have been turned off since the
			// report; anyone else's falls at another time, or another place.
			// The distance is from the player's feet to their weapon bone,
			// which is where the drop starts out
			const bool bTheirs = CFG::CustomWeaponModels_Drop && bDeathRecent && pEntity->m_vecOrigin().DistToSqr(m_vecLocalDeathOrigin) <= 150.0f * 150.0f;
			if (!bTheirs)
			{
				drop = {};
				continue;
			}

			drop.m_bConfirmed = true;
			drop.m_nClass = nClass;
		}

		// m_nModelIndex is a networked short - compare the low 16 bits only
		const int nIndex = pEntity->m_nModelIndex() & 0xFFFF;
		if (nIndex <= 0)
			continue;

		// the copy the drop's own model has for the class: the same stock
		// index -> copy decision the held weapon went through
		Entry_t *pEntry = EntryForModelIndex(nIndex, drop.m_nClass);
		const IndexCache_t *pCache = FindIndexCache(nIndex, drop.m_nClass);

		// no entry while nothing was decided (the model is not loaded yet),
		// or while a material-only pack is still being matched: asked again
		// next tick, within the report's time
		if (!pEntry && (!pCache || pCache->m_bPending))
			bKeep = true;
		else if (!pEntry)
		{
			// decided: this pack ships no copy of the weapon - said once per
			// weapon and picks, in the feature's usual way
			if (m_setNoCopySaid.insert(nIndex).second)
			{
				const model_t *pModel = I::ModelInfoClient->GetModel(nIndex);
				const char *pszName = pModel ? I::ModelInfoClient->GetModelName(pModel) : nullptr;
				I::CVar->ConsoleColorPrintf({ 255, 200, 70, 255 }, "[Necromancer] custom weapon models: the weapon you dropped (%s) has no copy in the picked pack - it stays stock\n", pszName && pszName[0] ? pszName : "unknown model");
			}
		}
		else
		{
			pEntry->m_bWanted = true;

			// streaming in: put on by a later tick that finds it loaded
			if (pEntry->m_bResolved)
				ApplyEntry(pEntity, nIndex, *pEntry, true);
			else
				bKeep = !pEntry->m_bFailed;
		}

		if (!bKeep)
			drop = {};
	}
}

void CCustomWeaponModels::SweepEntities()
{
	m_bSweepNeeded = false;

	if (!I::ClientEntityList)
		return;

	const auto pLocal = H::Entities->GetLocal();
	if (!pLocal)
		return;

	// the sweep is for the class the local player is playing now
	const int nClass = pLocal->m_iClass();
	if (nClass < 1 || nClass > 9)
		return;

	// the whole list, networked and client-created alike: the weapon meshes
	// are client-created entities above the networked range. Only what the
	// local player owns is looked at closer, so this costs a handle walk
	for (int n = 0; n < 8192; n++)
	{
		const auto pClientEntity = I::ClientEntityList->GetClientEntity(n);
		if (!pClientEntity)
			continue;

		const auto pEntity = pClientEntity->As<C_BaseEntity>();
		if (!pEntity || pEntity == pLocal)
			continue;

		const auto nClassId = pEntity->GetClassId();
		if (nClassId == static_cast<ETFClassIds>(0) || nClassId == ETFClassIds::CTFViewModel)
			continue;

		if (!IsOwnedByLocal(pEntity, pLocal))
			continue;

		// m_nModelIndex is a networked short - compare the low 16 bits only
		const int nIndex = pEntity->m_nModelIndex() & 0xFFFF;
		if (nIndex <= 0)
			continue;

		Entry_t *pEntry = EntryForModelIndex(nIndex, nClass);
		if (!pEntry)
			continue;

		pEntry->m_bWanted = true;
		if (pEntry->m_bResolved)
			ApplyEntry(pEntity, nIndex, *pEntry);
	}
}

// One pass over the entity list after a swap ended (the feature off, a pick
// or the class changed): anything still RENDERING one of our private models
// goes back to stock, tracked or not - a swap whose slot was lost (the table
// full) would otherwise sit on the pack model until the game switches it
// itself. Found by the model pointer, which is what actually renders: the
// index field can disagree with it, because a network restore puts the stock
// index back without a switch, and an entity handed the model pointer
// directly never had ours in its field at all. No class-id gate either: a
// client-created mesh can carry no client class at all (class id 0), which
// is exactly what the hook and SweepEntities skip. Our pointers only ever
// land on the local player's things (the hook hands them out to nothing
// else), so no ownership walk is needed here. The blocked ghosts keep a
// restored one from coming back
void CCustomWeaponModels::SweepGhosts()
{
	if (!I::ClientEntityList || !I::ModelInfoClient || !Signatures::CBaseAnimating_SetModelByIndex.Get())
		return;

	const auto pLocal = H::Entities->GetLocal();
	if (!pLocal)
		return;

	const int nClass = pLocal->m_iClass();
	const bool bWantsPacks = CFG::CustomWeaponModels_Active && CFG::Models_Active && nClass >= 1 && nClass <= 9;

	for (int n = 0; n < 8192; n++)
	{
		const auto pClientEntity = I::ClientEntityList->GetClientEntity(n);
		if (!pClientEntity)
			continue;

		const auto pEntity = pClientEntity->As<C_BaseEntity>();
		if (!pEntity || pEntity == pLocal)
			continue;

		// no class-id gate here: a client-created mesh can carry no client
		// class (class id 0), which the hook and SweepEntities skip. The
		// pointer match below is the whole filter - it only ever hits things
		// actually rendering one of our private models
		const model_t *pRenderModel = pEntity->GetModel();
		if (!pRenderModel)
			continue;

		for (auto &entry : m_vecEntries)
		{
			if (!entry.m_pModel || entry.m_pModel != pRenderModel)
				continue;

			// legitimately ours - its tracked swap keeps it there: a dropped
			// weapon keeping the copy it was dropped with (only while the
			// drop option is on - a drop never counts under the class's pack,
			// it shows a pack the class may not pick any more), or the pack
			// the class picked for the slot this weapon belongs to
			if (bWantsPacks && (IsTrackedDrop(pEntity) ? CFG::CustomWeaponModels_Drop : PackWantedForSlotPick(entry.m_strPackKey, nClass, entry.m_strStockPath)))
				break;

			// back to the stock model the copy was made of. Not in the
			// precache (never spawned this level?): the game's own switch
			// sorts it out
			int nStockIndex = entry.m_nStockIndex;
			if (nStockIndex <= 0)
			{
				nStockIndex = I::ModelInfoClient->GetModelIndex(entry.m_strStockPath.c_str());
				if (nStockIndex > 0)
					entry.m_nStockIndex = nStockIndex;
			}
			if (nStockIndex <= 0)
				break;

			// the game's own switch may skip itself when the entity already
			// looks like the model it is asked for - the state of an entity
			// whose field says stock while its pointer is ours. Point the
			// field back at ours first: the switch then really runs whichever
			// way the original compares, and it writes the stock index over
			// ours on its way
			pEntity->m_nModelIndex() = entry.m_nIndex;
			Signatures::CBaseAnimating_SetModelByIndex.Call<void>(pEntity, nStockIndex);
			break;
		}
	}
}

bool CCustomWeaponModels::ShouldBlockSwitch(C_BaseEntity *pEntity, int nModelIndex)
{
	// real models are positive; ours are the odd negative indexes the engine
	// hands out for client-side dynamic models
	if (!pEntity || nModelIndex >= -1 || !I::ModelInfoClient)
		return false;

	if (G::bLevelTransition || !I::EngineClient->IsInGame())
		return false;

	const auto pLocal = H::Entities->GetLocal();
	const model_t *pModel = I::ModelInfoClient->GetModel(nModelIndex);
	const char *pszName = pModel ? I::ModelInfoClient->GetModelName(pModel) : nullptr;

	// the copy the index is: the entry registered under it, or - a ghost
	// from before a Refresh released that registration - the path it names
	std::string strPackKey;
	std::string strStockPath;
	bool bOurs = false;
	for (auto &entry : m_vecEntries)
	{
		if (entry.m_nIndex < -1 && entry.m_nIndex == nModelIndex)
		{
			strPackKey = entry.m_strPackKey;
			strStockPath = entry.m_strStockPath;
			bOurs = true;
			break;
		}
	}

	if (!bOurs)
	{
		if (!pszName)
		{
			// a dynamic index that resolves to nothing is a released model's
			// ghost on one of the local player's own entities. Nothing legit
			// ever sets one, and the original would leave it with no model
			return pLocal && pLocal != pEntity && IsOwnedByLocal(pEntity, pLocal);
		}

		// the name comes back the way it was registered; this feature only
		// ever registers lower case with forward slashes
		const std::string strOurs = NormalizePath(pszName);

		// another feature's dynamic model (the class models' bodies and hands)
		if (strncmp(strOurs.c_str(), pszSelfRoot, sizeof(pszSelfRoot) - 1))
			return false;

		// models/necromancer/self/w/<pack>/<stock path>
		const char *pszPack = strOurs.c_str() + sizeof(pszSelfRoot) - 1;
		const char *pszSlash = strchr(pszPack, '/');
		strPackKey.assign(pszPack, pszSlash ? static_cast<size_t>(pszSlash - pszPack) : strlen(pszPack));

		// the stock model behind it: "models/" + what follows the pack folder
		if (pszSlash)
			strStockPath = "models/" + std::string(pszSlash + 1);
	}

	// wanted only while the feature is on and the pack is the one the local
	// player's class picked for the slot this weapon belongs to; anything
	// else is the prediction copy of an entity that was swapped, putting the
	// model back after RestoreAll. A copy whose stock path is not known (a
	// ghost of a released registration with nothing behind the pack folder)
	// goes by the class's picks as a whole, like before the slots
	if (!CFG::CustomWeaponModels_Active || !CFG::Models_Active)
		return true;

	if (!pLocal)
		return true;

	return strStockPath.empty() ? !PackWantedForClass(strPackKey, pLocal->m_iClass()) : !PackWantedForSlotPick(strPackKey, pLocal->m_iClass(), strStockPath);
}

int CCustomWeaponModels::RemapModelIndex(C_BaseEntity *pEntity, int nModelIndex)
{
	// cheap outs first: this runs for every model switch in the game, map
	// loads included. Real models are positive; our own dynamic indexes are
	// negative and only ever arrive here as re-asserts of a swap already in
	// place (prediction re-running a copy) and pass untouched
	if (nModelIndex <= 0 || !pEntity || !m_bBuilt || m_vecPacks.empty())
		return nModelIndex;

	if (!CFG::CustomWeaponModels_Active || !CFG::Models_Active)
		return nModelIndex;

	if (G::bLevelTransition || !I::EngineClient->IsInGame())
		return nModelIndex;

	const auto pLocal = H::Entities->GetLocal();
	if (!pLocal || pEntity == pLocal)
		return nModelIndex;

	// what gets swapped is decided for the class the local player is playing
	const int nClass = pLocal->m_iClass();
	if (nClass < 1 || nClass > 9)
		return nModelIndex;

	// panel dummies carry no class (0) and no owner chain; hands belong to the class models feature
	const auto nClassId = pEntity->GetClassId();
	if (nClassId == static_cast<ETFClassIds>(0) || nClassId == ETFClassIds::CTFViewModel)
		return nModelIndex;

	const bool bOwned = IsOwnedByLocal(pEntity, pLocal);

	// a decision already made for this index never depends on the entity
	IndexCache_t *pCache = FindIndexCache(nModelIndex, nClass);
	if (!pCache && !bOwned)
		return nModelIndex; // anyone else's: not worth a decision

	// unowned means no copy: a death drop is unowned on the client, and it
	// gets its copy from the tick pump (HandleDroppedWeapons) instead
	Entry_t *pEntry = pCache ? pCache->m_pEntry : EntryForModelIndex(nModelIndex, nClass);
	if (!pEntry || !bOwned)
		return nModelIndex;

	pEntry->m_bWanted = true;

	// not loaded (yet), or gone with its level: the entity stays on stock
	// until the tick pump switches it outside any model switch
	if (!pEntry->m_bResolved || pEntry->m_nIndex >= -1 || !pEntry->m_pModel || I::ModelInfoClient->GetModel(pEntry->m_nIndex) != pEntry->m_pModel)
		return nModelIndex;

	Track(pEntity, nModelIndex, *pEntry, false);
	return pEntry->m_nIndex;
}

// ---- the 3D class panel's weapon ------------------------------------------------
//
// The HUD's 3D class panel holds a weapon the way the player model does, and
// no entity hook ever sees it. CTFPlayerModelPanel::AttachItemModel takes the
// item's model PATH, resolves it through modelinfo (GetModelIndex), references
// the model and registers a load callback that puts the model's MDLCACHE
// handle on an entry of the panel's attached-model list (+0xC58, 0x688 bytes
// each) - which the painter draws at the body's r_hand_grip attachment. That
// is not a C_BaseAnimating::SetModelByIndex (so RemapModelIndex above never
// runs for it) and not the body's own switch either (RemapPanelModelIndex in
// CustomModels only ever carries the class model). What the game and the
// feature both know is the stock PATH, so that is where the copy goes in:
// handed the private copy's path, the engine answers the registered dynamic
// model's index (GetModelIndex falls through to GetModelClientSideIndex for a
// name the precache does not know - the lookup RegisterDynamicModel itself
// returns for a known name, and the branch the panel takes for its own
// "vanilla" items), the panel references it like any model it shows
// (RefModelIndex), the callback fires at once for a loaded dynamic model
// (engine CModelRender::AddModelLoadCallback), and the panel's own listener
// adds the handle with every per-item setting applied as for the stock model.
// The reference is given back by the game too: the index vector's destructor
// unreferences every model it holds when the panel clears the item or dies.
//
// client.dll CTFPlayerModelPanel layout read here: +0xEEC the class index the
// panel shows the body of, +0xF28 the render type, +0xF30 the item view shown
// (SetItem's argument, and what the HUD's own next_weapon command hands back
// to it). The listener sub-object at +0xEE0 is the identity proof
// CustomModels keeps for these panels (IsClassPanelInstance)

// true while pPanel is still the object whose vtable was stored with it
static bool IsSamePanel(void *pPanel, const void *pVTable)
{
	return pPanel && pVTable && *reinterpret_cast<void **>(pPanel) == pVTable;
}

void CCustomWeaponModels::TrackItemPanel(void *pPanel)
{
	const auto pVTable = *reinterpret_cast<void **>(pPanel);

	for (const auto &entry : m_aItemPanels)
	{
		if (entry.m_pPanel == pPanel && entry.m_pVTable == pVTable)
			return; // already tracked
	}

	for (auto &entry : m_aItemPanels)
	{
		// a free slot, or one whose panel is gone (its vtable no longer
		// matches - the same liveness check the pump makes)
		if (!entry.m_pPanel || !IsSamePanel(entry.m_pPanel, entry.m_pVTable))
		{
			entry = {};
			entry.m_pPanel = pPanel;
			entry.m_pVTable = pVTable;
			return;
		}
	}

	// every slot live: the panel is left out. The HUD's panel attaches at
	// every class change, so it is back at the next one
}

void CCustomWeaponModels::ReattachItemPanels(bool bPendingOnly)
{
	if (!Signatures::CTFPlayerModelPanel_SetItem.Get() || !Signatures::CTFPlayerModelPanel_SetRenderType.Get())
		return;

	for (auto &entry : m_aItemPanels)
	{
		if (!entry.m_pPanel)
			continue;

		// a freed panel carries some other object's vtable - drop those
		if (!IsSamePanel(entry.m_pPanel, entry.m_pVTable))
		{
			entry = {};
			continue;
		}

		if (bPendingOnly && !entry.m_bPending)
			continue;

		entry.m_bPending = false; // the attach hook sets it again while the copy is still not in

		// the type is read first: SetItem runs the class switch, which leaves
		// the panel on its red state - the HUD's next_weapon command brings
		// the owner's half along the same way
		const int nRenderType = *reinterpret_cast<const int *>(static_cast<const unsigned char *>(entry.m_pPanel) + 0xF28);

		// the game's own item switch, on the item the panel shows now (nothing
		// to switch when it shows none). Inside it the attach hook answers by
		// the current picks, the copy's state and the options
		const auto pView = *reinterpret_cast<void **>(static_cast<unsigned char *>(entry.m_pPanel) + 0xF30);
		if (!pView)
			continue;

		Signatures::CTFPlayerModelPanel_SetItem.Call<void>(entry.m_pPanel, pView);
		Signatures::CTFPlayerModelPanel_SetRenderType.Call<void>(entry.m_pPanel, nRenderType);
	}
}

const char *CCustomWeaponModels::RemapPanelItemModel(void *pPanel, const char *pszModelName)
{
	if (!pPanel || !pszModelName || !pszModelName[0] || m_bItemPanelsStock)
		return nullptr;

	// the class whose body the panel shows (0 = nothing set up yet)
	const int nClass = *reinterpret_cast<const int *>(static_cast<const unsigned char *>(pPanel) + 0xEEC);
	if (nClass < 1 || nClass > 9)
		return nullptr;

	if (G::bLevelTransition || !I::EngineClient->IsInGame())
	{
		// a level still coming up keeps the panel all the same: its one attach
		// may be this one, before there is a local player to answer for it
		// (the body switch's own case - see the SetModelInt hook), and the
		// pump finds it on its first tick in game. Outside a game there is
		// nothing to find it for
		if (I::EngineClient->IsInGame())
			TrackItemPanel(pPanel);

		return nullptr;
	}

	const auto pLocal = H::Entities->GetLocal();
	if (!pLocal || pLocal->m_iClass() != nClass)
		return nullptr; // another class's body (a menu preview, a disguise): the picks are the local player's own, nothing of theirs goes on it

	// remembered whatever follows: the game attaches an item once and re-runs
	// it only on a class change or a weapon cycle, so the pump has to find the
	// panel again when a copy finishes streaming after that one attach, when a
	// pick is made or when the 3D HUD Weapon option is switched
	TrackItemPanel(pPanel);

	ItemPanel_t *pRecord = nullptr;
	for (auto &entry : m_aItemPanels)
	{
		if (entry.m_pPanel == pPanel && entry.m_pVTable == *reinterpret_cast<void **>(pPanel))
		{
			pRecord = &entry;
			break;
		}
	}

	// the 3D class panel's weapon follows its own 3D HUD Weapon option, on
	// whatever body the panel shows (the body follows CustomModels_Hud) - and
	// the feature's own switches
	if (!CFG::CustomWeaponModels_Active || !CFG::Models_Active || !CFG::CustomWeaponModels_Hud || !m_bBuilt || m_vecPacks.empty())
		return nullptr;

	const std::string strPath = NormalizePath(pszModelName);
	if (!strncmp(strPath.c_str(), "models/necromancer/self/", 24))
		return nullptr; // ours never map again

	Entry_t *pEntry = FindEntryForClass(strPath, nClass);
	if (!pEntry)
	{
		// no pack ships this model FILE: one may still ship one of its
		// MATERIALS. Whether so is worked out from the stock model's texture
		// table once per tick by OnTick (InferEntry) and remembered per stock
		// index and class - EntryForModelIndex, the entity path's own decision
		// table, queues that lookup on the first sight and answers "decided:
		// no copy" on every later one, so a weapon no pack covers is never
		// looked into twice. The panel stays pending only while the lookup runs
		const int nStockIndex = I::ModelInfoClient->GetModelIndex(pszModelName);
		if (nStockIndex > 0)
		{
			pEntry = EntryForModelIndex(nStockIndex, nClass);

			const IndexCache_t *pCache = FindIndexCache(nStockIndex, nClass);
			if (pRecord && !pEntry && pCache && pCache->m_bPending)
				pRecord->m_bPending = true;
		}

		if (!pEntry)
			return nullptr;
	}

	pEntry->m_bWanted = true;

	// still streaming: the panel keeps the stock model for now, and the pump
	// re-attaches the item once the copy is in
	if (!pEntry->m_bResolved || pEntry->m_nIndex >= -1 || !pEntry->m_pModel || I::ModelInfoClient->GetModel(pEntry->m_nIndex) != pEntry->m_pModel)
	{
		if (pRecord)
			pRecord->m_bPending = true;
		return nullptr;
	}

	// one status line per level - the fingerprint that the panel's weapon
	// follows the pick (what to look for when the HUD stays stock)
	if (!m_bPanelWeaponLine)
	{
		m_bPanelWeaponLine = true;
		I::CVar->ConsoleColorPrintf({ 197, 108, 240, 255 }, "[Necromancer] custom weapon models: %s put in the 3D class panel's hand\n", pEntry->m_strSelfPath.c_str());
	}

	return pEntry->m_strSelfPath.c_str();
}

void CCustomWeaponModels::OnTick()
{
	if (G::bLevelTransition || !I::EngineClient->IsInGame())
		return;

	const char *pszLevel = I::EngineClient->GetLevelName();
	if (!pszLevel || !pszLevel[0])
		return;

	if (m_strRuntimeLevel != pszLevel)
	{
		// another level: the swaps and the index decisions of the old one are
		// gone with its entities - dropped unread, never dereferenced
		ForgetRuntime();
		m_strRuntimeLevel = pszLevel;
		m_bSweepNeeded = m_bBuilt;
	}

	// nothing built yet (the menu Refresh ran outside a game): the game's
	// files answer only inside one
	if (!m_bBuilt)
		Rebuild();

	const auto pLocal = H::Entities->GetLocal();
	if (!pLocal)
		return;

	const int nClass = pLocal->m_iClass();
	const bool bActive = CFG::CustomWeaponModels_Active && CFG::Models_Active && nClass >= 1 && nClass <= 9;

	// a pick, the class or the drop option changed since the last tick (a
	// click in the group, a loaded config, a respawn as another class): what
	// the picks ask for now goes on, what they no longer ask for goes back
	const std::string strSignature = PickSignature(nClass);
	if (strSignature != m_strPickSignature)
	{
		if (CoversPicks())
		{
			// the copies built are still the right ones - only which of them
			// this class gets changed
			RestoreUnwanted(nClass);
			SweepGhosts();
			ForgetDecisions();
			m_bSweepNeeded = true;
		}
		else
			RebuildLive(); // a pick names a pack nothing was built from

		m_strPickSignature = std::move(strSignature);

		// the 3D class panels' weapons follow: the game re-attaches an item
		// only on a class change or a weapon cycle, and a pick made - or a
		// pack cleared - under the one it did is neither
		if (m_bItemPanelsOn)
			ReattachItemPanels(false);
	}

	if (!bActive)
	{
		const bool bWasActive = m_bWasActive;
		m_bWasActive = false;

		// no drop is put a copy on while the feature is off, and the death
		// the pump would tell it by is not kept either
		for (auto &drop : m_aPendingDrops)
			drop = {};

		m_bLocalAlive = pLocal->IsAlive();
		m_bLocalDeath = false;

		RestoreAll(); // nothing to do once every swap is back

		if (bWasActive)
			SweepGhosts(); // one pass, in case a swap outlived its slot

		// the panels showing a copy go back to the stock weapon with the
		// rest: the attach hook answers stock while the feature is off
		if (m_bItemPanelsOn)
		{
			m_bItemPanelsOn = false;
			ReattachItemPanels(false);
		}

		return;
	}

	if (!m_bWasActive)
	{
		// switched on mid-game: nothing passes the hook until the game
		// switches a model, so the entities that already exist get a sweep
		m_bWasActive = true;
		m_bSweepNeeded = true;
	}

	// the 3D class panel's weapon follows its own 3D HUD Weapon option: either
	// edge re-attaches the panels - onto the copy, or back on the stock model
	const bool bPanelsOn = CFG::CustomWeaponModels_Hud;
	if (bPanelsOn != m_bItemPanelsOn)
	{
		m_bItemPanelsOn = bPanelsOn;
		ReattachItemPanels(false);
	}

	// the local player's death, marked on the tick it is first seen: the
	// server creates their death drop in the very frame it happens in, so it
	// is among the drops the hook reported since the last tick. A death
	// longer ago than any drop of theirs can still show up for is forgotten
	const auto now = std::chrono::steady_clock::now();
	if (pLocal->IsAlive())
	{
		m_bLocalAlive = true;
		m_bLocalDeath = false;
	}
	else
	{
		if (m_bLocalAlive)
		{
			m_bLocalAlive = false;
			m_bLocalDeath = true;
			m_tpLocalDeath = now;
			m_vecLocalDeathOrigin = pLocal->m_vecOrigin();
		}
		else if (m_bLocalDeath && now - m_tpLocalDeath > std::chrono::milliseconds(750))
		{
			m_bLocalDeath = false;
		}
	}

	// material-only packs: match the stock models seen so far against them
	bool bAnyInferred = false;
	for (auto it = m_vecPendingInfer.begin(); it != m_vecPendingInfer.end();)
	{
		bool bDecided = false;
		Entry_t *pEntry = InferEntry(it->first, nClass, bDecided);
		if (!bDecided && std::chrono::steady_clock::now() - it->second < std::chrono::seconds(8))
		{
			++it;
			continue;
		}

		bAnyInferred = true;

		if (IndexCache_t *pCache = FindIndexCache(it->first, nClass))
		{
			pCache->m_pEntry = pEntry;
			pCache->m_bPending = false;
		}

		if (pEntry)
			m_bSweepNeeded = true;

		it = m_vecPendingInfer.erase(it);
	}

	// a 3D class panel left on stock over such a match asks again: the copy
	// is built now and loads from here - or the match came to nothing, and
	// the panel is let go
	if (bAnyInferred)
		ReattachItemPanels(true);

	// the models something of the local player's asked for
	bool bAnyResolved = false;
	for (auto &entry : m_vecEntries)
	{
		if (!entry.m_bWanted || entry.m_bResolved || entry.m_bFailed)
			continue;

		if (ResolveEntry(entry))
			bAnyResolved = true;
	}

	// a model that just came in goes onto the entities that were left on
	// stock while it streamed
	if (bAnyResolved || m_bSweepNeeded)
		SweepEntities();

	// ... and into the hand of the 3D class panels left on stock over it
	if (bAnyResolved)
		ReattachItemPanels(true);

	// last: the drops the hook reported since the last tick, so that a copy
	// decided or loaded above goes straight on
	HandleDroppedWeapons(nClass);
}

void CCustomWeaponModels::OnDroppedWeaponCreated(C_BaseEntity *pEntity)
{
	// the same conditions the pump handles drops under
	if (!CFG::CustomWeaponModels_Drop || !CFG::CustomWeaponModels_Active || !CFG::Models_Active || !m_bBuilt || m_vecPacks.empty())
		return;

	// only noted, never handled, here: whose drop it is - the local player's
	// own death drop or anyone else's - is worked out by the tick pump, when
	// the death it belongs to is seen, and outside the network code this
	// runs in
	if (!pEntity)
		return;

	const int nEntIndex = pEntity->entindex(); // taken while the object is certainly alive

	PendingDrop_t *pSlot = nullptr;
	for (auto &drop : m_aPendingDrops)
	{
		// created anew at this address: whatever was noted there before is of an object that is gone
		if (drop.m_pEntity == pEntity)
			drop = {};

		if (!drop.m_pEntity && !pSlot)
			pSlot = &drop;
	}

	if (!pSlot)
		pSlot = &m_aPendingDrops[m_nPendingDropsNext++ % kMaxPendingDrops];

	*pSlot = {};
	pSlot->m_pEntity = pEntity;
	pSlot->m_tpReported = std::chrono::steady_clock::now();
	pSlot->m_nEntIndex = nEntIndex;
}

const std::vector<std::string> &CCustomWeaponModels::GetPackNames()
{
	// the picker asks every frame while its group is on screen, so the
	// folders are looked at at most every two seconds - and the scan behind
	// the list, which walks every file of every pack, runs only when they
	// changed since the last one (PackFolderSignature says so), on the first
	// ask and after a build. It reads into a scratch set, so the set the
	// private copies were built from is never clobbered
	const auto now = std::chrono::steady_clock::now();
	if (!m_bPackNamesDirty && m_bPackNamesRan && now - m_tpPackScan < std::chrono::seconds(2))
		return m_vecPackNames;

	m_bPackNamesRan = true;
	m_tpPackScan = now;

	const auto vecSignature = PackFolderSignature(U::Storage->GetWorkFolder());

	// the folders read the same as after the last scan: which packs there are
	// cannot have moved
	if (!m_bPackNamesDirty && vecSignature == m_vecPackSignature)
		return m_vecPackNames;

	m_vecPackSignature = vecSignature;
	m_bPackNamesDirty = false;

	ScanPacks(m_vecScanScratch);
	m_vecPackNames.clear();
	for (const auto &pack : m_vecScanScratch)
		m_vecPackNames.push_back(pack.m_strKey);

	return m_vecPackNames;
}
