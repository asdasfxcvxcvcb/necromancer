#pragma once

#include "../../TF2/IMatSystemSurface.h"
#include <array>
#include <cstdint>

enum class EFonts
{
	Menu,
	ESP, ESP_CONDS, ESP_SMALL,
	CritIndicator, // Dynamic font for crit indicator text mode
	ChatESP_Large,   // ChatESP fonts at different sizes for distance scaling
	ChatESP_Medium,
	ChatESP_Small,
	StatusAnnounce,
	NecroNet,
	COUNT
};

class CFont
{
public:
	const char *m_szName;
	int m_nTall, m_nFlags, m_nWeight;
	DWORD m_dwFont;
	DWORD m_dwScaledFont;
};

class CFontManager
{
private:
	std::array<CFont, static_cast<size_t>(EFonts::COUNT)> m_Fonts = {};
	bool m_bInitialized = false;
	bool m_bDirty = true;
	int m_nLastScreenW = 0;
	int m_nLastScreenH = 0;
	std::uint64_t m_nRevision = 0;

	void Rebuild();

public:
	void Reload();
	void EnsureValid();
	void Invalidate();
	void UpdateCritIndicatorFont(int nSizePercent);
	const CFont &Get(EFonts eFont);
	std::uint64_t GetRevision() const { return m_nRevision; }
};

MAKE_SINGLETON_SCOPED(CFontManager, Fonts, H);