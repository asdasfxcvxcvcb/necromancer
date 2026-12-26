#include "WINAPI_WndProc.h"

#include "../Features/Menu/Menu.h"

LRESULT __stdcall Hooks::WINAPI_WndProc::Func(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	if (F::Menu->IsOpen() && H::Input->IsGameFocused())
	{
		if (F::Menu->m_bWantTextInput || F::Menu->m_bInKeybind)
		{
			if (uMsg == WM_CHAR && F::Menu->m_bWantTextInput)
				H::Input->PushChar(static_cast<unsigned int>(wParam));
			I::InputSystem->ResetInputState();
			return 1;
		}

		if (uMsg >= WM_MOUSEFIRST && WM_MOUSELAST >= uMsg)
			return 1;
	}

	if (!Original)
		return DefWindowProc(hWnd, uMsg, wParam, lParam);

	return CallWindowProc(Original, hWnd, uMsg, wParam, lParam);
}

void Hooks::WINAPI_WndProc::Init()
{
	// Bounded wait: the game window normally already exists when the cheat is
	// injected, but never block initialization forever if it doesn't.
	hwWindow = nullptr;
	for (int i = 0; i < 100 && !hwWindow; ++i)
	{
		hwWindow = SDKUtils::GetTeamFortressWindow();
		if (!hwWindow)
			Sleep(50);
	}

	if (!hwWindow)
		return;

	Original = reinterpret_cast<WNDPROC>(SetWindowLongPtr(hwWindow, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(Func)));
}

void Hooks::WINAPI_WndProc::Release()
{
	if (hwWindow && Original)
	{
		SetWindowLongPtr(hwWindow, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(Original));
		Original = nullptr;
	}
}
