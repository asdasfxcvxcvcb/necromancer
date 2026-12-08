#include "Binds.h"

#include "../Menu/Menu.h"

#include <chrono>

// name -> registered config var. All CFGVARs register during static init,
// long before the first frame, so building this on first use is safe.
static const std::unordered_map<std::string, const Config::ConfigVarInitializer *> &VarMap()
{
	static const std::unordered_map<std::string, const Config::ConfigVarInitializer *> mapVars = []()
	{
		std::unordered_map<std::string, const Config::ConfigVarInitializer *> map;
		for (const auto &var : Config::vars)
			map[var.m_name] = &var;
		return map;
	}();
	return mapVars;
}

// var address -> registered config var, used by the menu's edit capture
static const std::unordered_map<const void *, const Config::ConfigVarInitializer *> &PtrMap()
{
	static const std::unordered_map<const void *, const Config::ConfigVarInitializer *> mapPtrs = []()
	{
		std::unordered_map<const void *, const Config::ConfigVarInitializer *> map;
		for (const auto &var : Config::vars)
			map[var.m_ptr] = &var;
		return map;
	}();
	return mapPtrs;
}

static double NowSecs()
{
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

CBinds::CBinds()
{
	Config::fnRestoreOverrides = [this]() { RestoreForSave(); };
	Config::fnOnConfigLoaded = [this]() { OnConfigLoaded(); };
}

const Config::ConfigVarInitializer *CBinds::FindVar(const char *pszName)
{
	const auto &mapVars = VarMap();
	const auto it = mapVars.find(pszName);
	return it != mapVars.end() ? it->second : nullptr;
}

const Config::ConfigVarInitializer *CBinds::FindVarByPtr(const void *pPtr)
{
	const auto &mapPtrs = PtrMap();
	const auto it = mapPtrs.find(pPtr);
	return it != mapPtrs.end() ? it->second : nullptr;
}

bool CBinds::IsBindType(size_t iHash)
{
	return iHash == typeid(bool).hash_code() || iHash == typeid(int).hash_code()
		|| iHash == typeid(float).hash_code() || iHash == typeid(Color_t).hash_code()
		|| iHash == typeid(std::string).hash_code();
}

// menu internals and the bind window itself make no sense as bind targets
bool CBinds::BindableName(const char *pszName)
{
	return _strnicmp(pszName, "Menu_", 5) != 0 && _strnicmp(pszName, "Binds_Window", 12) != 0;
}

CBinds::VarSnapshot_t CBinds::ReadVar(const Config::ConfigVarInitializer *pEntry)
{
	VarSnapshot_t tOut;
	tOut.m_iHash = pEntry->m_type_hash;
	const size_t h = pEntry->m_type_hash;

	if (h == typeid(bool).hash_code())
		tOut.m_b = *static_cast<bool *>(pEntry->m_ptr);
	else if (h == typeid(int).hash_code())
		tOut.m_i = *static_cast<int *>(pEntry->m_ptr);
	else if (h == typeid(float).hash_code())
		tOut.m_fl = *static_cast<float *>(pEntry->m_ptr);
	else if (h == typeid(Color_t).hash_code())
		tOut.m_c = *static_cast<Color_t *>(pEntry->m_ptr);
	else if (h == typeid(std::string).hash_code())
		tOut.m_s = *static_cast<std::string *>(pEntry->m_ptr);

	return tOut;
}

void CBinds::WriteSnapshot(void *pPtr, const VarSnapshot_t &tVal)
{
	const size_t h = tVal.m_iHash;

	if (h == typeid(bool).hash_code())
		*static_cast<bool *>(pPtr) = tVal.m_b;
	else if (h == typeid(int).hash_code())
		*static_cast<int *>(pPtr) = tVal.m_i;
	else if (h == typeid(float).hash_code())
		*static_cast<float *>(pPtr) = tVal.m_fl;
	else if (h == typeid(Color_t).hash_code())
		*static_cast<Color_t *>(pPtr) = tVal.m_c;
	else if (h == typeid(std::string).hash_code())
		*static_cast<std::string *>(pPtr) = tVal.m_s;
}

void CBinds::WriteOverride(const Config::ConfigVarInitializer *pEntry, const BindVar_t &tVal)
{
	const size_t h = tVal.m_iHash;

	if (h == typeid(bool).hash_code())
		*static_cast<bool *>(pEntry->m_ptr) = tVal.m_bValue;
	else if (h == typeid(int).hash_code())
		*static_cast<int *>(pEntry->m_ptr) = tVal.m_iValue;
	else if (h == typeid(float).hash_code())
		*static_cast<float *>(pEntry->m_ptr) = tVal.m_flValue;
	else if (h == typeid(Color_t).hash_code())
		*static_cast<Color_t *>(pEntry->m_ptr) = tVal.m_cValue;
	else if (h == typeid(std::string).hash_code())
		*static_cast<std::string *>(pEntry->m_ptr) = tVal.m_sValue;
}

bool CBinds::SnapshotEquals(const VarSnapshot_t &tA, const VarSnapshot_t &tB)
{
	if (tA.m_iHash != tB.m_iHash)
		return false;

	const size_t h = tA.m_iHash;

	if (h == typeid(bool).hash_code())
		return tA.m_b == tB.m_b;
	if (h == typeid(int).hash_code())
		return tA.m_i == tB.m_i;
	if (h == typeid(float).hash_code())
		return tA.m_fl == tB.m_fl;
	if (h == typeid(Color_t).hash_code())
		return tA.m_c.r == tB.m_c.r && tA.m_c.g == tB.m_c.g && tA.m_c.b == tB.m_c.b && tA.m_c.a == tB.m_c.a;
	if (h == typeid(std::string).hash_code())
		return tA.m_s == tB.m_s;

	return false;
}

bool CBinds::EditBegin(void *pVal, size_t iHash, VarSnapshot_t &tBaseOut)
{
	if (!Editing())
		return false;

	const auto pEntry = FindVarByPtr(pVal);
	if (!pEntry || pEntry->m_no_save || pEntry->m_type_hash != iHash || !IsBindType(iHash) || !BindableName(pEntry->m_name))
		return false;

	const auto pBind = GetBind(m_iEditing);
	if (!pBind)
		return false;

	// base = the var's value without this bind: an active bind already
	// snapshotted it this frame, otherwise the var holds the base right now
	const auto itSnap = m_mOverrides.find(pVal);
	tBaseOut = itSnap != m_mOverrides.end() ? itSnap->second : ReadVar(pEntry);

	// show the bind's override while editing so the slider sits where the
	// bind will put it
	for (const auto &tVar : pBind->m_vVars)
	{
		if (tVar.m_sName == pEntry->m_name)
		{
			WriteOverride(pEntry, tVar);
			break;
		}
	}
	return true;
}

void CBinds::EditEnd(void *pVal, size_t iHash, const VarSnapshot_t &tBase)
{
	// read what the widget wrote
	VarSnapshot_t tNew;
	tNew.m_iHash = iHash;

	if (iHash == typeid(bool).hash_code())
		tNew.m_b = *static_cast<bool *>(pVal);
	else if (iHash == typeid(int).hash_code())
		tNew.m_i = *static_cast<int *>(pVal);
	else if (iHash == typeid(float).hash_code())
		tNew.m_fl = *static_cast<float *>(pVal);
	else if (iHash == typeid(Color_t).hash_code())
		tNew.m_c = *static_cast<Color_t *>(pVal);
	else if (iHash == typeid(std::string).hash_code())
		tNew.m_s = *static_cast<std::string *>(pVal);
	else
		return;

	// the widget drew with the override swapped in - the base value goes back
	// no matter what; active binds re-apply their overrides next frame
	WriteSnapshot(pVal, tBase);

	const auto pBind = GetBind(m_iEditing);
	const auto pEntry = FindVarByPtr(pVal);
	if (!pBind || !pEntry)
		return;

	// changing the widget records the var in the bind; putting it back to the
	// base value removes it again
	size_t nSlot = pBind->m_vVars.size();
	for (size_t n = 0; n < pBind->m_vVars.size(); n++)
	{
		if (pBind->m_vVars[n].m_sName == pEntry->m_name)
		{
			nSlot = n;
			break;
		}
	}

	if (SnapshotEquals(tNew, tBase))
	{
		if (nSlot < pBind->m_vVars.size())
			pBind->m_vVars.erase(pBind->m_vVars.begin() + static_cast<long>(nSlot));
	}
	else if (nSlot < pBind->m_vVars.size())
	{
		auto &tVar = pBind->m_vVars[nSlot];
		tVar.m_iHash = iHash;
		tVar.m_bValue = tNew.m_b;
		tVar.m_iValue = tNew.m_i;
		tVar.m_flValue = tNew.m_fl;
		tVar.m_cValue = tNew.m_c;
		tVar.m_sValue = tNew.m_s;
	}
	else
	{
		BindVar_t tVar;
		tVar.m_sName = pEntry->m_name;
		tVar.m_iHash = iHash;
		tVar.m_bValue = tNew.m_b;
		tVar.m_iValue = tNew.m_i;
		tVar.m_flValue = tNew.m_fl;
		tVar.m_cValue = tNew.m_c;
		tVar.m_sValue = tNew.m_s;
		pBind->m_vVars.push_back(std::move(tVar));
	}
}

void CBinds::Run()
{
	// put the user's own values back first: this frame's snapshot must be the
	// real base value, and edits made in the menu while unbound survive
	for (const auto &pair : m_mOverrides)
		WriteSnapshot(pair.first, pair.second);
	m_mOverrides.clear();

	if (m_vBinds.empty())
		return;

	const bool bMenuOpen = F::Menu->IsOpen();
	const bool bMenuBusy = bMenuOpen && (F::Menu->m_bWantTextInput || F::Menu->m_bInKeybind);

	// a bind key stays inert while the menu needs it: during key capture or
	// text input, and for mouse keys while the cursor is over the menu window
	auto bKeyUsable = [&](int iKey) -> bool
	{
		if (!iKey || bMenuBusy)
			return false;
		if (bMenuOpen && iKey >= VK_LBUTTON && iKey <= VK_XBUTTON2 && F::Menu->IsMenuWindowHovered())
			return false;
		return true;
	};

	const double dNow = NowSecs();

	for (auto &tBind : m_vBinds)
	{
		if (!tBind.m_bEnabled)
		{
			tBind.m_bActive = false;
			continue;
		}

		switch (tBind.m_iMode)
		{
		case BINDMODE_HOLD:
			tBind.m_bActive = bKeyUsable(tBind.m_iKey) && H::Input->IsDown(tBind.m_iKey);
			break;
		case BINDMODE_TOGGLE:
			if (bKeyUsable(tBind.m_iKey) && H::Input->IsPressed(tBind.m_iKey))
				tBind.m_bActive = !tBind.m_bActive;
			break;
		case BINDMODE_DOUBLECLICK:
			if (bKeyUsable(tBind.m_iKey) && H::Input->IsPressed(tBind.m_iKey))
			{
				if (tBind.m_flLastPress && dNow - tBind.m_flLastPress < 0.35)
				{
					tBind.m_bActive = !tBind.m_bActive;
					tBind.m_flLastPress = 0.0;
				}
				else
					tBind.m_flLastPress = dNow;
			}
			break;
		}
	}

	// apply the overrides; a var inside several active binds ends up on the last one
	for (auto &tBind : m_vBinds)
	{
		if (!tBind.m_bActive)
			continue;

		for (const auto &tVar : tBind.m_vVars)
		{
			const auto pEntry = FindVar(tVar.m_sName.c_str());
			if (!pEntry || !pEntry->m_ptr || pEntry->m_type_hash != tVar.m_iHash)
				continue;

			if (!m_mOverrides.contains(pEntry->m_ptr))
				m_mOverrides.emplace(pEntry->m_ptr, ReadVar(pEntry));

			WriteOverride(pEntry, tVar);
		}
	}
}

Bind_t *CBinds::GetBind(int nSlot)
{
	if (nSlot < 0 || nSlot >= static_cast<int>(m_vBinds.size()))
		return nullptr;
	return &m_vBinds[static_cast<size_t>(nSlot)];
}

int CBinds::AddBind()
{
	Bind_t tBind;
	tBind.m_sName = "Bind " + std::to_string(m_vBinds.size() + 1);
	m_vBinds.push_back(std::move(tBind));
	return static_cast<int>(m_vBinds.size()) - 1;
}

void CBinds::RemoveBind(int nSlot)
{
	auto pBind = GetBind(nSlot);
	if (!pBind)
		return;

	m_vBinds.erase(m_vBinds.begin() + nSlot);
	// keep m_mOverrides: the snapshots hold the base values that still have to
	// come back once the erased bind's overrides stop applying

	// the slots shift, so the edit pointer and the cancel backup would land on
	// another bind - end the editing whenever a bind is removed
	StopEditing();
}

void CBinds::StartEditing(int nSlot)
{
	// remember the bind's vars so the edit can be canceled
	m_vEditBackup.clear();
	m_iEditing = nSlot;
	if (const auto pBind = GetBind(nSlot))
		m_vEditBackup = pBind->m_vVars;
}

void CBinds::CancelEditing()
{
	// put the vars back to how they were when editing started
	if (const auto pBind = GetBind(m_iEditing))
		pBind->m_vVars = m_vEditBackup;
	StopEditing(); // also drops the backup
}

void CBinds::RestoreForSave()
{
	for (const auto &pair : m_mOverrides)
		WriteSnapshot(pair.first, pair.second);
	m_mOverrides.clear();
}

void CBinds::OnConfigLoaded()
{
	// the loaded values are the new base - snapshots taken before are stale,
	// and the bind list the edit pointer points into was replaced
	StopEditing();
	m_mOverrides.clear();
}

nlohmann::json CBinds::SaveJson() const
{
	nlohmann::json j = nlohmann::json::array();

	for (const auto &tBind : m_vBinds)
	{
		nlohmann::json jBind = {};
		jBind["name"] = tBind.m_sName;
		jBind["key"] = tBind.m_iKey;
		jBind["mode"] = tBind.m_iMode;
		jBind["enabled"] = tBind.m_bEnabled;
		jBind["window"] = tBind.m_bShowInWindow;

		nlohmann::json jVars = nlohmann::json::array();
		for (const auto &tVar : tBind.m_vVars)
		{
			nlohmann::json jVar = {};
			jVar["name"] = tVar.m_sName;

			const size_t h = tVar.m_iHash;
			if (h == typeid(bool).hash_code())
				jVar["value"] = tVar.m_bValue;
			else if (h == typeid(int).hash_code())
				jVar["value"] = tVar.m_iValue;
			else if (h == typeid(float).hash_code())
				jVar["value"] = tVar.m_flValue;
			else if (h == typeid(Color_t).hash_code())
				jVar["value"] = { tVar.m_cValue.r, tVar.m_cValue.g, tVar.m_cValue.b, tVar.m_cValue.a };
			else if (h == typeid(std::string).hash_code())
				jVar["value"] = tVar.m_sValue;

			jVars.push_back(jVar);
		}
		jBind["vars"] = jVars;
		j.push_back(jBind);
	}

	return j;
}

void CBinds::LoadJson(const nlohmann::json &jConfig)
{
	m_vBinds.clear();
	m_mOverrides.clear();
	StopEditing();

	if (!jConfig.contains("Binds"))
		return;

	const auto &jBinds = jConfig["Binds"];
	if (!jBinds.is_array())
		return;

	for (const auto &jBind : jBinds)
	{
		Bind_t tBind;
		tBind.m_sName = jBind.value("name", "");
		tBind.m_iKey = jBind.value("key", 0);
		tBind.m_iMode = jBind.value("mode", static_cast<int>(BINDMODE_HOLD));
		tBind.m_bEnabled = jBind.value("enabled", true);
		tBind.m_bShowInWindow = jBind.value("window", true);

		if (jBind.contains("vars") && jBind["vars"].is_array())
		{
			for (const auto &jVar : jBind["vars"])
			{
				const std::string sName = jVar.value("name", "");
				const auto pEntry = FindVar(sName.c_str());
				if (!pEntry || !IsBindType(pEntry->m_type_hash))
					continue; // the var no longer exists

				BindVar_t tVar;
				tVar.m_sName = sName;
				tVar.m_iHash = pEntry->m_type_hash;

				const auto tDef = ReadVar(pEntry);
				tVar.m_bValue = tDef.m_b;
				tVar.m_iValue = tDef.m_i;
				tVar.m_flValue = tDef.m_fl;
				tVar.m_cValue = tDef.m_c;
				tVar.m_sValue = tDef.m_s;

				if (jVar.contains("value"))
				{
					const auto &jVal = jVar["value"];
					const size_t h = tVar.m_iHash;

					if (h == typeid(bool).hash_code() && jVal.is_boolean())
						tVar.m_bValue = jVal.get<bool>();
					else if (h == typeid(int).hash_code() && jVal.is_number_integer())
						tVar.m_iValue = jVal.get<int>();
					else if (h == typeid(float).hash_code() && jVal.is_number())
						tVar.m_flValue = jVal.get<float>();
					else if (h == typeid(Color_t).hash_code() && jVal.is_array() && jVal.size() >= 4)
						tVar.m_cValue = { jVal[0], jVal[1], jVal[2], jVal[3] };
					else if (h == typeid(std::string).hash_code() && jVal.is_string())
						tVar.m_sValue = jVal.get<std::string>();
				}

				tBind.m_vVars.push_back(std::move(tVar));
			}
		}

		m_vBinds.push_back(std::move(tBind));
	}
}
