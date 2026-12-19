#include "Input.h"

#include "../../SDK.h"

int CInput::GetMouseX()
{
	return H::Draw ? H::Draw->InverseMouseX(m_nMouseX) : m_nMouseX;
}

int CInput::GetMouseY()
{
	return H::Draw ? H::Draw->InverseMouseY(m_nMouseY) : m_nMouseY;
}

std::string CInput::DrainCharsUtf8()
{
	std::string strOut;

	size_t nCount = m_wsPendingChars.size();
	if (!nCount)
		return strOut;

	if (m_wsPendingChars[nCount - 1] >= 0xD800 && m_wsPendingChars[nCount - 1] <= 0xDBFF)
		nCount--;

	if (nCount)
	{
		const int nUtf8 = WideCharToMultiByte(CP_UTF8, 0, m_wsPendingChars.data(), static_cast<int>(nCount), nullptr, 0, nullptr, nullptr);
		if (nUtf8 > 0)
		{
			strOut.resize(static_cast<size_t>(nUtf8));
			WideCharToMultiByte(CP_UTF8, 0, m_wsPendingChars.data(), static_cast<int>(nCount), strOut.data(), nUtf8, nullptr, nullptr);
		}
		m_wsPendingChars.erase(m_wsPendingChars.begin(), m_wsPendingChars.begin() + static_cast<ptrdiff_t>(nCount));
	}
	else
		m_wsPendingChars.clear();

	return strOut;
}

bool CInput::IsPressedAndHeld(short key)
{
	auto Now = std::chrono::steady_clock::now();

	static std::chrono::time_point<std::chrono::steady_clock> KeyTimes[256] = { Now };

	const EKeyState eState = PollKey(key);
	if (eState == PRESSED) {
		KeyTimes[key] = Now;
		return true;
	}

	if (eState == HELD && std::chrono::duration_cast<std::chrono::milliseconds>(Now - KeyTimes[key]).count() > 400) {
		KeyTimes[key] = Now;
		return true;
	}

	return false;
}

CInput::EKeyState CInput::PollKey(short key)
{
	if (key < 0 || key >= 256)
		return NONE;

	KeyState_t &state = m_Keys[key];
	if (state.nFrame == m_nFrame)
		return state.eState;

	state.nFrame = m_nFrame;
	const bool bDown = m_bGameFocused && (GetAsyncKeyState(key) & 0x8000);

	if (!bDown)
		state.eState = NONE;
	else
		state.eState = state.bDown ? HELD : PRESSED;
	state.bDown = bDown;

	return state.eState;
}

void CInput::Update()
{
	// Key states refresh lazily in PollKey(); every consumer within one frame
	// sees the same state, exactly as the old full scan produced.
	++m_nFrame;
	m_bGameFocused = SDKUtils::IsGameWindowInFocus();
	I::MatSystemSurface->SurfaceGetCursorPos(m_nMouseX, m_nMouseY);
}