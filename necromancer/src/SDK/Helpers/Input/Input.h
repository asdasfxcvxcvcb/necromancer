#pragma once

#include <chrono>
#include <cstdint>
#include <string>

#include "../../TF2/IMatSystemSurface.h"

class CInput
{
private:
	enum EKeyState { NONE, PRESSED, HELD };
	// Keys are polled on the first query of each frame instead of scanning all
	// 256 every frame; nFrame says which frame the cached state belongs to.
	struct KeyState_t
	{
		EKeyState eState = NONE;
		bool bDown = false;
		std::uint32_t nFrame = 0;
	};
	KeyState_t m_Keys[256] = {};
	std::uint32_t m_nFrame = 0;
	int m_nMouseX = 0, m_nMouseY = 0;
	bool m_bGameFocused = false;
	std::wstring m_wsPendingChars;
	std::chrono::steady_clock::time_point m_tpLastChar = std::chrono::steady_clock::now();

	EKeyState PollKey(short key);

public:
	inline bool IsPressed(short key) { return PollKey(key) == PRESSED; }
	inline bool IsHeld(short key) { return PollKey(key) == HELD; }
	inline bool IsDown(short key) { return PollKey(key) != NONE; }
	int GetMouseX();
	int GetMouseY();
	inline bool IsGameFocused() { return m_bGameFocused; }
	void PushChar(unsigned int nUnit)
	{
		m_wsPendingChars.push_back(static_cast<wchar_t>(nUnit));
		m_tpLastChar = std::chrono::steady_clock::now();
	}
	void ClearChars() { m_wsPendingChars.clear(); }
	bool CharsRecent() const { return std::chrono::steady_clock::now() - m_tpLastChar < std::chrono::seconds(1); }
	std::string DrainCharsUtf8();

public:
	bool IsPressedAndHeld(short key);

public:
	void Update();
};

MAKE_SINGLETON_SCOPED(CInput, Input, H);