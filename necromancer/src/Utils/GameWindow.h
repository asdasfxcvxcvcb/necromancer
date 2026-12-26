#pragma once

#include <Windows.h>
#include <atomic>
#include <cstring>

// Safe game-window lookup shared by the initialization thread, the render/game
// thread hooks and the unload hotkey loop.
//
// The old SDKUtils::GetTeamFortressWindow looped forever until it found a window
// whose title started with "Team Fortress 2 - ". The actual TF2 window is titled
// "Team Fortress 2" (class "Valve001"), so the loop never ended. Because the
// render thread's FrameStageNotify hook calls this every frame through
// H::Input->Update(), that turned into a permanent freeze right after the hooks
// were enabled. It also called GetWindowTextA on same-process windows, which can
// send WM_GETTEXT to the game's UI thread and deadlock it.
//
// This version matches by process id + window class without sending any window
// messages, caches the handle atomically, and never waits.
namespace GameWindow
{
	inline BOOL CALLBACK EnumProc(HWND hwnd, LPARAM lParam)
	{
		DWORD dwProcessId = 0;
		GetWindowThreadProcessId(hwnd, &dwProcessId);
		if (dwProcessId != GetCurrentProcessId() || !IsWindowVisible(hwnd))
			return TRUE;

		char szClassName[64] = {};
		if (GetClassNameA(hwnd, szClassName, sizeof(szClassName)) && strcmp(szClassName, "Valve001") == 0)
		{
			*reinterpret_cast<HWND*>(lParam) = hwnd;
			return FALSE;
		}

		return TRUE;
	}

	inline HWND Get()
	{
		static std::atomic<HWND> hwWindow{ nullptr };
		HWND hwnd = hwWindow.load(std::memory_order_acquire);
		if (hwnd && IsWindow(hwnd))
			return hwnd;

		hwnd = nullptr;
		EnumWindows(EnumProc, reinterpret_cast<LPARAM>(&hwnd));
		if (hwnd)
			hwWindow.store(hwnd, std::memory_order_release);
		return hwnd;
	}

	inline bool IsInFocus()
	{
		const HWND hwnd = Get();
		return hwnd && GetForegroundWindow() == hwnd;
	}
}
