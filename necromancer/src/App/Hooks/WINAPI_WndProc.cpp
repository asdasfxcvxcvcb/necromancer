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

	return CallWindowProc(Original, hWnd, uMsg, wParam, lParam);
}

void Hooks::WINAPI_WndProc::Init()
{
	// nothing waits in here anymore - the lookup used to sleep until the game
	// window was found and, once the update changed the window title, never
	// returned. Until the window exists (very early injection) this is a no-op
	// and the app loop calls it again every tick
	if (Original)
		return;

	hwWindow = SDKUtils::GetTeamFortressWindow();
	if (!hwWindow)
		return;

	Original = reinterpret_cast<WNDPROC>(SetWindowLongPtr(hwWindow, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(Func)));
}

void Hooks::WINAPI_WndProc::Release()
{
	if (Original && hwWindow)
		SetWindowLongPtr(hwWindow, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(Original));
}
