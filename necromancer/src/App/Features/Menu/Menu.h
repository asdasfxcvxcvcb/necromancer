#pragma once

#include "../../../SDK/SDK.h"
#include "MenuAnimations.h"
#include "MenuScale.h"
#include <chrono>
#include <cstdint>
#include <unordered_map>

// Draggable GroupBox system
enum class EGroupBoxColumn { LEFT = 0, MIDDLE = 1, RIGHT = 2 };
enum class EGroupBoxSize { EXTRA_SMALL = 0, SMALL = 1, MEDIUM = 2, BIG = 3, VERY_BIG = 4 };

struct DraggableGroupBox_t
{
	std::string m_szId;           // Unique identifier (tab_name)
	std::string m_szLabel;        // Display label
	EGroupBoxColumn m_nColumn;    // Current column (0=left, 1=middle, 2=right)
	int m_nOrderInColumn;         // Order within the column
	int m_nWidth;                 // GroupBox width
	int m_nHeight;                // Calculated height after rendering
	int m_nRenderX;               // Last rendered X position
	int m_nRenderY;               // Last rendered Y position
	EGroupBoxSize m_eSize;        // Size category for column placement rules
	std::function<void()> m_fnRenderContent; // Function to render the content
};

	struct MenuToast_t
	{
		std::string m_strText;
		std::chrono::steady_clock::time_point m_tpBorn;
	};

	struct DescriptionState_t
	{
		std::string m_strKey;
		std::string m_strTitle;
		std::string m_strBody;
		std::string m_strHint;
		float m_flHoverStart = 0.0f;
		float m_flLastTrackTime = 0.0f;
		float m_flAlpha = 0.0f;
		int m_nSide = 0;
	};

// Widget popup/drag states. The proxy keeps the existing m_mapStates[&var]
// read/write syntax while maintaining enough bookkeeping for constant-time
// "is another widget active?" checks in the per-frame hover path.
class CMenuWidgetStates
{
	std::unordered_map<void *, bool> m_mapStates;
	int m_nActiveCount = 0;
	void *m_pActiveKey = nullptr;

	bool Get(void *pKey)
	{
		return m_mapStates.try_emplace(pKey, false).first->second;
	}

public:
	class Proxy
	{
		CMenuWidgetStates *m_pOwner;
		void *m_pKey;

	public:
		Proxy(CMenuWidgetStates *pOwner, void *pKey) : m_pOwner(pOwner), m_pKey(pKey) {}
		operator bool() const { return m_pOwner->Get(m_pKey); }
		Proxy &operator=(bool bActive)
		{
			m_pOwner->Set(m_pKey, bActive);
			return *this;
		}
	};

	Proxy operator[](void *pKey) { return Proxy(this, pKey); }

	void Set(void *pKey, bool bActive)
	{
		auto it = m_mapStates.try_emplace(pKey, false).first;
		if (it->second == bActive)
			return;
		it->second = bActive;
		if (bActive)
		{
			++m_nActiveCount;
			m_pActiveKey = pKey;
			return;
		}

		--m_nActiveCount;
		if (m_pActiveKey == pKey)
			m_pActiveKey = nullptr;
		if (m_nActiveCount == 1 && !m_pActiveKey)
		{
			for (const auto &state : m_mapStates)
			{
				if (state.second)
				{
					m_pActiveKey = state.first;
					break;
				}
			}
		}
	}

	bool HasActive(const void *pExcept = nullptr) const
	{
		if (m_nActiveCount == 0)
			return false;
		if (m_nActiveCount > 1)
			return true;
		return m_pActiveKey != pExcept;
	}

	void Clear()
	{
		m_mapStates.clear();
		m_nActiveCount = 0;
		m_pActiveKey = nullptr;
	}

	// clear() remains source-compatible with the old std::map call sites.
	void clear() { Clear(); }
	auto begin() { return m_mapStates.begin(); }
	auto end() { return m_mapStates.end(); }
	auto begin() const { return m_mapStates.begin(); }
	auto end() const { return m_mapStates.end(); }
};

class CMenu
{
private:
	bool m_bOpen = false;
	bool m_bMenuWindowHovered = false;
	int m_nCursorX = 0, m_nCursorY = 0;

	int m_nLastGroupBoxY = 0, m_nLastGroupBoxW = 0;
	int m_nLastButtonW = 0;

	bool m_bClickConsumed = false;
	CMenuWidgetStates m_mapStates;
	float m_flLayoutScale = 1.0f;
	
	// Animation system
	CAnimationController m_animator;
	CParticleSystem m_particles;
	std::unordered_map<std::uint64_t, float> m_buttonHoverStates;
	std::unordered_map<std::uint64_t, float> m_buttonPressStates;
	float m_flLastFrameTime = 0.0f;
	float m_flMenuOpenProgress = 0.0f;
	bool m_bWasOpen = false;

	// Autosave system
	bool m_bConfigChanged = false;
	float m_flLastChangeTime = 0.0f;
	static constexpr float AUTOSAVE_DELAY = 2.0f; // Save 2 seconds after last change

	// Draggable GroupBox system
	std::map<std::string, DraggableGroupBox_t> m_mapGroupBoxes;
	std::string m_strDraggingGroupBox;      // ID of currently dragged GroupBox
	bool m_bIsDraggingGroupBox = false;
	int m_nDragOffsetX = 0, m_nDragOffsetY = 0;
	EGroupBoxColumn m_nHoveredDropColumn = EGroupBoxColumn::LEFT;
	bool m_bShowDropZones = false;
	float m_flDropZoneAlpha = 0.0f;
	std::map<std::string, float> m_mapGroupBoxDragAlpha; // For smooth drag animation
	int m_nDragContentY = 0;
	int m_nDragContentH = 0;

	//std::string m_strConfigPath = {};

	std::unique_ptr<Color_t[]> m_pGradient = nullptr;
	unsigned int m_nColorPickerTextureId = 0;

	std::vector<MenuToast_t> m_vecToasts;
	DescriptionState_t m_Description;

	enum class EConfirmAction { NONE = 0, UNLOCK_ACHIEVEMENTS = 1, LOCK_ACHIEVEMENTS = 2, AUTH_LOGIN = 3, AUTH_REGISTER = 4 };
	EConfirmAction m_eConfirmAction = EConfirmAction::NONE;
	std::string m_strAchievementStatus;

private:
	void Drag(int &x, int &y, int w, int h, int offset_y);
	bool IsHovered(int x, int y, int w, int h, void *pVar, bool bStrict = false);
	bool IsHoveredSimple(int x, int y, int w, int h);
	void TrackControl(const char *szLabel, void *pVar, int nType, bool bHovered, const char *szBody = nullptr, const char *szHint = nullptr, const char *szParentLabel = nullptr);
	void DrawDescriptionPanel();
	void SetDescriptionContext(const char *szTab, const char *szGroup);

	bool CheckBox(const char *szLabel, bool &bVar);
	bool SliderFloat(const char *szLabel, float &flVar, float flMin, float flMax, float flStep, const char *szFormat);
	bool SliderInt(const char *szLabel, int &nVar, int nMin, int nMax, int nStep);
	bool InputKey(const char *szLabel, int &nKeyOut);
	// szBody is the hover description's text; without one the panel falls back
	// to its generic "Runs <group> - <label>", which says nothing about a
	// button whose label is a file name or a state line
	bool Button(const char *szLabel, bool bActive = false, int nCustomWidth = 0, const char *szBody = nullptr);
	bool playerListButton(const wchar_t *label, int nCustomWidth, Color_t clr, bool center_txt);
	bool InputText(const char *szLabel, const char *szLabel2, std::string &strOutput, int nMaxLen = 128);
	bool SelectSingle(const char *szLabel, int &nVar, const std::vector<std::pair<const char *, int>> &vecSelects);
	bool SelectMulti(const char *szLabel, std::vector<std::pair<const char *, bool &>> &vecSelects);
	bool ColorPicker(const char *szLabel, Color_t &colVar);
	// Self-placed text button for the tag controls, which lay their rows out by
	// hand. Doesn't move the cursor; true on click.
	bool TagButton(int x, int y, int w, int h, const std::wstring &sLabel, const Color_t &clr, const char *szTip);
	// A row of a picker list (custom models, weapon packs): the name on the
	// left, an ON / OFF badge on the right. ON while bActive - the row fills
	// with the accent and the badge reads ON; clicking an ON row turns it off
	// again. Full group width, taller than a button, so a long list reads like
	// a list. szRight (optional) replaces the badge with a right-aligned value
	// caption - what a weapon list row carries. Labels and captions that do
	// not fit are cut into "..." so nothing runs out of the row. True on click
	bool PickerRow(const char *szLabel, bool bActive, const char *szBody, const char *szRight = nullptr);
	// Width of a string in menu design units, using the same font the draw call
	// picks - the scaled one while the layout transform is on. Measuring the
	// plain font instead lands short and drifts carets into the letters.
	int TextWidth(const wchar_t *wszText, EFonts eFont = EFonts::Menu) const;
	int TextWidthUtf8(const char *szText, EFonts eFont = EFonts::Menu) const;
	void GroupBoxStart(const char *szLabel, int nWidth);
	void GroupBoxEnd();

	// Draggable GroupBox methods
	void RegisterGroupBox(const std::string& szTab, const std::string& szLabel, EGroupBoxColumn nDefaultColumn, int nOrder, int nWidth, EGroupBoxSize eSize = EGroupBoxSize::SMALL);
	void RenderDraggableGroupBoxes(const std::string& szTab, int nContentX, int nContentY, int nContentW, int nContentH);
	void RenderDropZones(int nContentX, int nContentY, int nContentW, int nContentH);
	void HandleGroupBoxDrag();
	EGroupBoxColumn GetColumnFromMouseX(int nContentX, int nContentW);
	void ReorderGroupBoxesInColumn(const std::string& szTab, EGroupBoxColumn nColumn);
	int CalculateGroupBoxInsertionIndex(const std::string& szTab, EGroupBoxColumn nColumn, int nContentY, int nMouseY, const std::string& szExcludeId);
	std::string GetGroupBoxConfigKey(const std::string& szId);

public:
	inline bool IsOpen() { return m_bOpen; }
	inline bool IsMenuWindowHovered() { return m_bMenuWindowHovered; }
	inline bool IsDraggingGroupBox() { return m_bIsDraggingGroupBox; }
	inline float GetLayoutScale() { return m_flLayoutScale; }
	inline int GetDesignScreenW() { return static_cast<int>(H::Draw->GetScreenW() / m_flLayoutScale); }
	inline int GetDesignScreenH() { return static_cast<int>(H::Draw->GetScreenH() / m_flLayoutScale); }

	bool m_bWantTextInput = false;
	bool m_bInKeybind = false;
	
	// Mark config as changed (triggers autosave after delay)
	void MarkConfigChanged();

private:
	void ProcessAutosave();
	void MainWindow();
	void Snow();
	void Indicators();
	void DrawBindsWindow();
	void HandleAchievementConfirmInput();
	void DrawAchievementConfirm();

public:
	void Run();
	void DrawNetNotifications();
	void AddToast(const std::string &strText);
	void DrawToasts();
	CMenu();

private:
	std::unordered_map<Color_t*, bool> m_mapContextMenuStates;
	Color_t m_copiedColor = { 255, 255, 255, 255 };
	std::string m_strDescTab = "Aim";
	std::string m_strDescGroup;

	std::unordered_map<uint32, bool> m_mapPlayerContextMenuStates;
};

MAKE_SINGLETON_SCOPED(CMenu, Menu, F);