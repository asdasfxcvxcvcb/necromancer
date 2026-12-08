#pragma once

#include "../../../SDK/SDK.h"
#include "../../../Utils/Config/Config.h"

#include <unordered_map>

// Amalgam-style variable binds: a bind holds a key and a mode (hold / toggle /
// double click) plus a list of config vars with an override value each. While
// the bind is active it writes the override straight into the CFG globals, so
// every feature that reads the var sees it; when the bind goes inactive the
// user's own value comes back.
//
// Editing works like Amalgam: pressing edit on a bind puts the whole menu in
// edit mode (m_iEditing). While it is on, every menu widget that changes a
// bindable config var records the new value into the bind instead (the
// widgets wrap their body in EditBegin/EditEnd). Setting a widget back to its
// original value removes the var from the bind again. Keybind widgets stay
// out of this on purpose - a bind never captures other binds' keys.
enum EBindMode
{
	BINDMODE_HOLD = 0,
	BINDMODE_TOGGLE = 1,
	BINDMODE_DOUBLECLICK = 2
};

// One config var attached to a bind. m_iHash is the registered type of the
// config var (typeid(...).hash_code() from Config::vars); only the matching
// value field is valid.
struct BindVar_t
{
	std::string m_sName;
	size_t m_iHash = 0;
	bool m_bValue = false;
	int m_iValue = 0;
	float m_flValue = 0.f;
	Color_t m_cValue = {};
	std::string m_sValue;
};

struct Bind_t
{
	std::string m_sName;
	int m_iKey = 0;
	int m_iMode = BINDMODE_HOLD;
	bool m_bEnabled = true;
	bool m_bShowInWindow = true; // shown in the draggable binds window
	bool m_bActive = false; // runtime only, not saved
	double m_flLastPress = 0.0; // double click timer
	std::vector<BindVar_t> m_vVars;
};

class CBinds
{
public:
	CBinds();
	void Run();

	std::vector<Bind_t> m_vBinds;

	// the bind currently being edited through the menu, -1 = off
	int m_iEditing = -1;
	bool Editing() const { return m_iEditing >= 0 && m_iEditing < static_cast<int>(m_vBinds.size()); }
	void StopEditing() { m_iEditing = -1; m_vEditBackup.clear(); }

	// edit mode with cancel support: StartEditing remembers the bind's vars so
	// CancelEditing can put them back; plain StopEditing keeps the changes
	void StartEditing(int nSlot);
	void CancelEditing();

	// is this var already recorded in the bind being edited - Amalgam grays
	// out every widget that is not part of the bind yet, and a widget lights
	// up normal again as soon as a change puts it into the bind
	bool VarInBind(const void *pPtr)
	{
		const auto pEntry = FindVarByPtr(pPtr);
		const auto pBind = GetBind(m_iEditing);
		if (!pEntry || !pBind)
			return false;
		for (const auto &tVar : pBind->m_vVars)
		{
			if (tVar.m_sName == pEntry->m_name)
				return true;
		}
		return false;
	}

	// The value of one config var, stored by type. Used for the menu's edit
	// capture and for the restore that keeps the user's own values safe.
	struct VarSnapshot_t
	{
		size_t m_iHash = 0;
		bool m_b = false;
		int m_i = 0;
		float m_fl = 0.f;
		Color_t m_c = {};
		std::string m_s;
	};

	// Menu edit capture, called around the widget body: EditBegin puts the
	// bind's override for this var into *pVal (so the widget shows it) and
	// hands out the base value; EditEnd records what the widget wrote into
	// the bind - or removes the override when it matches the base - and puts
	// the base value back. Returns false when the var is not captured.
	bool EditBegin(void *pVal, size_t iHash, VarSnapshot_t &tBaseOut);
	void EditEnd(void *pVal, size_t iHash, const VarSnapshot_t &tBase);

	Bind_t *GetBind(int nSlot);
	int AddBind();
	void RemoveBind(int nSlot);

	nlohmann::json SaveJson() const;
	void LoadJson(const nlohmann::json &jConfig);

	void RestoreForSave(); // called through Config::fnRestoreOverrides before a config save
	void OnConfigLoaded(); // called through Config::fnOnConfigLoaded after a config load

private:
	static const Config::ConfigVarInitializer *FindVar(const char *pszName);
	static const Config::ConfigVarInitializer *FindVarByPtr(const void *pPtr);
	static bool BindableName(const char *pszName);
	static VarSnapshot_t ReadVar(const Config::ConfigVarInitializer *pEntry);
	static void WriteSnapshot(void *pPtr, const VarSnapshot_t &tVal);
	static void WriteOverride(const Config::ConfigVarInitializer *pEntry, const BindVar_t &tVal);
	static bool SnapshotEquals(const VarSnapshot_t &tA, const VarSnapshot_t &tB);

public:
	static bool IsBindType(size_t iHash);

private:
	std::unordered_map<void *, VarSnapshot_t> m_mOverrides; // live var ptr -> base value captured this frame
	std::vector<BindVar_t> m_vEditBackup; // the edited bind's vars when editing started, for CancelEditing
};

MAKE_SINGLETON_SCOPED(CBinds, Binds, F);

// The bind list lives in every config under "Binds"
namespace BindsConfig
{
	inline nlohmann::json Save()
	{
		return F::Binds->SaveJson();
	}

	inline void Load(const nlohmann::json &jConfig)
	{
		F::Binds->LoadJson(jConfig);
	}
}

CFG_JSON_BLOCK(Binds, BindsConfig::Save, BindsConfig::Load);
