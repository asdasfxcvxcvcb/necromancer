#include "Fonts.h"

#include "../Draw/Draw.h"
#include "../../../App/Features/Menu/MenuScale.h"
#include <cmath>
#include <algorithm>

void CFontManager::Rebuild()
{
	if (!m_bInitialized)
	{
		m_Fonts[static_cast<size_t>(EFonts::Menu)] = { "Verdana", 12, FONTFLAG_ANTIALIAS, 0, 0, 0 };
		m_Fonts[static_cast<size_t>(EFonts::ESP)] = { "Verdana", 12, FONTFLAG_OUTLINE, 0, 0, 0 };
		m_Fonts[static_cast<size_t>(EFonts::ESP_CONDS)] = { "Small Fonts", 9, FONTFLAG_OUTLINE, 0, 0, 0 };
		m_Fonts[static_cast<size_t>(EFonts::ESP_SMALL)] = { "Small Fonts", 11, FONTFLAG_OUTLINE, 0, 0, 0 };
		m_Fonts[static_cast<size_t>(EFonts::CritIndicator)] = { "Small Fonts", 11, FONTFLAG_OUTLINE, 0, 0, 0 };
		m_Fonts[static_cast<size_t>(EFonts::ChatESP_Large)] = { "Small Fonts", 14, FONTFLAG_OUTLINE, 0, 0, 0 };
		m_Fonts[static_cast<size_t>(EFonts::ChatESP_Medium)] = { "Small Fonts", 12, FONTFLAG_OUTLINE, 0, 0, 0 };
		m_Fonts[static_cast<size_t>(EFonts::ChatESP_Small)] = { "Small Fonts", 10, FONTFLAG_OUTLINE, 0, 0, 0 };
		m_Fonts[static_cast<size_t>(EFonts::StatusAnnounce)] = { "Verdana", 15, FONTFLAG_OUTLINE | FONTFLAG_ANTIALIAS, 0, 0, 0 };
		m_Fonts[static_cast<size_t>(EFonts::NecroNet)] = { "Verdana", 14, FONTFLAG_ANTIALIAS, 0, 0, 0 };
		m_bInitialized = true;
	}

	const int nScreenW = H::Draw ? H::Draw->GetScreenW() : 0;
	const int nScreenH = H::Draw ? H::Draw->GetScreenH() : 0;
	const float flScale = MenuScale::Calculate(nScreenW, nScreenH);

	for (auto &font : m_Fonts)
	{
		if (!font.m_dwFont)
			font.m_dwFont = I::MatSystemSurface->CreateFont();
		if (!font.m_dwScaledFont)
			font.m_dwScaledFont = I::MatSystemSurface->CreateFont();

		const bool bBase = I::MatSystemSurface->SetFontGlyphSet
		(
			font.m_dwFont,
			font.m_szName,
			font.m_nTall,
			font.m_nWeight,
			0,
			0,
			font.m_nFlags
		);
		const int nScaledTall = std::max(1, static_cast<int>(std::lround(font.m_nTall * flScale)));
		const bool bScaled = I::MatSystemSurface->SetFontGlyphSet
		(
			font.m_dwScaledFont,
			font.m_szName,
			nScaledTall,
			font.m_nWeight,
			0,
			0,
			font.m_nFlags
		);
		if (!bBase || !bScaled)
		{
			char szMsg[160] = {};
			sprintf_s(szMsg, sizeof(szMsg), "[Necromancer] font rebuild failed: %s tall=%d scaled=%d base=%d\n", font.m_szName, font.m_nTall, nScaledTall, bBase);
			OutputDebugStringA(szMsg);
			m_bDirty = true;
		}
	}
	m_bDirty = false;
	m_nLastScreenW = nScreenW;
	m_nLastScreenH = nScreenH;
	++m_nRevision;
}

void CFontManager::Reload()
{
	m_bDirty = true;
	if (H::Draw && H::Draw->GetScreenW() > 0)
		Rebuild();
}

void CFontManager::EnsureValid()
{
	const int nScreenW = H::Draw ? H::Draw->GetScreenW() : 0;
	const int nScreenH = H::Draw ? H::Draw->GetScreenH() : 0;
	if (m_nLastScreenW != nScreenW || m_nLastScreenH != nScreenH)
		m_bDirty = true;
	if (m_bDirty)
		Rebuild();
}

void CFontManager::Invalidate()
{
	m_bDirty = true;
}

void CFontManager::UpdateCritIndicatorFont(int nSizePercent)
{
	int nTall = 11 * nSizePercent / 100;

	auto& font = m_Fonts[static_cast<size_t>(EFonts::CritIndicator)];
	if (font.m_nTall != nTall)
	{
		font.m_nTall = nTall;
		m_bDirty = true;
	}
}

const CFont &CFontManager::Get(EFonts eFont)
{
	return m_Fonts[static_cast<size_t>(eFont)];
}
