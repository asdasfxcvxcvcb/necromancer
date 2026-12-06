#pragma once
#include "../../Utils/Memory/Memory.h"

#include <cstdint>

MAKE_SIGNATURE(Get_TFPartyClient, "client.dll", "48 8B 05 ? ? ? ? C3 CC CC CC CC CC CC CC CC 48 89 5C 24 ? 48 89 74 24 ? 48 89 7C 24 ? 41 56", 0x0);
MAKE_SIGNATURE(CTFPartyClient_LoadSavedCasualCriteria, "client.dll", "48 83 79 ? ? C6 81 ? ? ? ? ? 74 ? 80 79 ? ? 74 ? C6 81 ? ? ? ? ? 48 8B 15", 0x0);
MAKE_SIGNATURE(CTFPartyClient_BInQueueForMatchGroup, "client.dll", "48 89 5C 24 ? 57 48 83 EC ? 48 8B F9 8B DA 8B CA E8 ? ? ? ? 84 C0", 0x0);
MAKE_SIGNATURE(CTFPartyClient_RequestQueueForMatch, "client.dll", "40 55 56 48 81 EC ? ? ? ? 48 63 F2", 0x0);
// the menu's own Cancel: asks the GC to take the party out of the queue for a match group
MAKE_SIGNATURE(CTFPartyClient_RequestExitQueueForMatch, "client.dll", "40 55 56 48 83 EC ? 48 63 F2 48 8B E9 8B CE E8 ? ? ? ? 84 C0 0F 84 ? ? ? ? 83 FE FF", 0x0);
MAKE_SIGNATURE(CTFPartyClient_UpdateActiveParty, "client.dll", "48 89 4C 24 08 55 53 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 E8 FC FF FF 48 81 EC 18 04 00 00 48 8B 05 ? ? ? ? 45 33 FF 41 8B D7", 0x0);
// the game's "is the GC session up" test, as its jobs make it before sending: cmp byte ptr [rax + <session flag>], 0,
// right after the call that got rax. It is in several of the game's jobs, the one for a queue request among them, and
// they all ask the same accessor and flag
MAKE_SIGNATURE(CTFPartyClient_QueueJobSessionCheck, "client.dll", "44 38 70 ? 74 ? 48 8B 4B 10 48 8D 93 ? ? ? ? 48 8B 83 ? ? ? ? 4C 89 B4 24 ? ? ? ? 83 48 10 08", 0x0);

// Match group enum - must match Amalgam/TF2's values exactly
enum ETFMatchGroup
{
	k_eTFMatchGroup_Invalid = -1,
	k_eTFMatchGroup_MvM_Practice = 0,
	k_eTFMatchGroup_MvM_MannUp = 1,
	k_eTFMatchGroup_First = 0,
	k_eTFMatchGroup_MvM_Default = 0,
	k_eTFMatchGroup_MvM_First = 0,
	k_eTFMatchGroup_MvM_Last = 1,
	k_eTFMatchGroup_Ladder_6v6 = 2,
	k_eTFMatchGroup_Ladder_9v9 = 3,
	k_eTFMatchGroup_Ladder_12v12 = 4,
	k_eTFMatchGroup_Ladder_Default = 2,
	k_eTFMatchGroup_Ladder_First = 2,
	k_eTFMatchGroup_Ladder_Last = 4,
	k_eTFMatchGroup_Casual_6v6 = 5,
	k_eTFMatchGroup_Casual_9v9 = 6,
	k_eTFMatchGroup_Casual_12v12 = 7,
	k_eTFMatchGroup_Casual_Default = 7,  // This is the one used for auto casual queue
	k_eTFMatchGroup_Casual_First = 5,
	k_eTFMatchGroup_Casual_Last = 7,
	k_eTFMatchGroup_Event_Placeholder = 8,
	k_eTFMatchGroup_Event_Default = 8,
	k_eTFMatchGroup_Event_First = 8,
	k_eTFMatchGroup_Event_Last = 8
};

class CTFPartyClient
{
public:
	void LoadSavedCasualCriteria()
	{
		static auto fn = reinterpret_cast<void(__fastcall*)(void*)>(Signatures::CTFPartyClient_LoadSavedCasualCriteria.Get());
		if (fn)
			fn(this);
	}

	bool BInQueueForMatchGroup(ETFMatchGroup eMatchGroup)
	{
		static auto fn = reinterpret_cast<bool(__fastcall*)(void*, int)>(Signatures::CTFPartyClient_BInQueueForMatchGroup.Get());
		if (fn)
			return fn(this, eMatchGroup);
		return false;
	}

	void RequestQueueForMatch(ETFMatchGroup eMatchGroup)
	{
		static auto fn = reinterpret_cast<void(__fastcall*)(void*, int)>(Signatures::CTFPartyClient_RequestQueueForMatch.Get());
		if (fn)
			fn(this, eMatchGroup);
	}

	// The menu's own Cancel: asks the GC to take the party out of the queue for a match group. It
	// returns without sending unless the game already counts us as queued for the group, and keeps
	// a "request sent" byte per group too, so it does nothing while an earlier ask is with the GC
	void RequestExitQueueForMatch(ETFMatchGroup eMatchGroup)
	{
		static auto fn = reinterpret_cast<void(__fastcall*)(void*, int)>(Signatures::CTFPartyClient_RequestExitQueueForMatch.Get());
		if (fn)
			fn(this, eMatchGroup);
	}

	// Rebuilds the list of match groups this client believes the party is queued for - the list
	// BInQueueForMatchGroup and the game UI read. It is not the GC's view: it is the party as the
	// GC last sent it plus whichever request latches below are still set, so a request counts as
	// a queue from the moment it is made. A latch cleared by hand only shows once this has run.
	void UpdateActiveParty()
	{
		static auto fn = reinterpret_cast<void(__fastcall*)(void*)>(Signatures::CTFPartyClient_UpdateActiveParty.Get());
		if (fn)
			fn(this);
	}

	// RequestQueueForMatch keeps a "request sent, waiting for the GC" byte per match group and
	// returns without sending while ours is set. Only the GC's expected reply clears it - any other
	// reply ends the request as a "type mismatch" and leaves the byte set for the rest of the
	// session - so the latch is exposed here to let a stuck request be asked again.
	static std::uintptr_t GetQueueRequestFlagsOffset()
	{
		// The array's offset is read out of RequestQueueForMatch's own first test,
		// cmp byte ptr [rsi + rbp + <offset>], 0, so a layout change cannot turn the
		// access into a blind write
		static std::uintptr_t dwOffset = []() -> std::uintptr_t
		{
			const auto pCode = reinterpret_cast<const unsigned char *>(Signatures::CTFPartyClient_RequestQueueForMatch.Get());
			if (!pCode)
				return 0;

			for (std::uintptr_t i = 0x14; i <= 0x40; i++)
			{
				if (pCode[i] != 0x80 || pCode[i + 1] != 0xBC || pCode[i + 2] != 0x2E || pCode[i + 7] != 0x00)
					continue;

				std::uintptr_t dwDisp = 0;
				for (int j = 0; j < 4; j++)
					dwDisp |= static_cast<std::uintptr_t>(pCode[i + 3 + j]) << (8 * j);

				// inside the object and past the queued match groups (+0x48)
				return dwDisp > 0x58 && dwDisp < 0x10000 ? dwDisp : 0;
			}

			return 0;
		}();
		return dwOffset;
	}

	bool BQueueRequestPending(ETFMatchGroup eMatchGroup)
	{
		const std::uintptr_t dwFlags = GetQueueRequestFlagsOffset();
		if (!dwFlags || eMatchGroup < 0 || eMatchGroup > k_eTFMatchGroup_Event_Last)
			return false;

		return *reinterpret_cast<const unsigned char *>(reinterpret_cast<std::uintptr_t>(this) + dwFlags + static_cast<std::uintptr_t>(eMatchGroup)) != 0;
	}

	void ClearQueueRequestPending(ETFMatchGroup eMatchGroup)
	{
		const std::uintptr_t dwFlags = GetQueueRequestFlagsOffset();
		if (!dwFlags || eMatchGroup < 0 || eMatchGroup > k_eTFMatchGroup_Event_Last)
			return;

		*reinterpret_cast<unsigned char *>(reinterpret_cast<std::uintptr_t>(this) + dwFlags + static_cast<std::uintptr_t>(eMatchGroup)) = 0;
	}

	// The game's job for a queue request sends nothing while there is no GC session and keeps
	// retrying by itself once there is one, so a request waiting on that is not stuck. Its test
	// is "call <GC client system>; cmp byte ptr [rax + <session flag>], 0", and both the accessor
	// and the flag's offset are read straight out of that instruction, so a layout change cannot
	// turn this into a blind read. With the instruction not found, or its call not landing in the
	// game's own code, the session is taken as up, so a request that never comes back is still
	// asked again
	static bool BGCSessionUp()
	{
		struct SSessionCheck
		{
			void *(*pfnGetSystem)() = nullptr;
			std::uintptr_t dwFlagOffset = 0;
		};

		static const SSessionCheck s_Check = []() -> SSessionCheck
		{
			SSessionCheck check{};

			// the cmp is where the pattern starts, the call is the five bytes before it
			const auto pCode = reinterpret_cast<const unsigned char *>(Signatures::CTFPartyClient_QueueJobSessionCheck.Get());
			if (!pCode || pCode[-5] != 0xE8)
				return check;

			// A call's target is its own address plus five plus its displacement, and its own
			// address plus five is where the cmp starts. The displacement is signed and negative
			// for a call downwards like this one - read unsigned it lands 4 GiB past the game
			// (crash_20261204_153730) - so it goes through rel2abs, which reads it signed
			const auto pfnGetSystem = reinterpret_cast<void *(*)()>(Memory::rel2abs(reinterpret_cast<std::uintptr_t>(pCode) - 5, 1));

			// nothing is called that the game does not have as code
			if (!Memory::IsInModule("client.dll", reinterpret_cast<const void *>(pfnGetSystem)))
				return check;

			check.pfnGetSystem = pfnGetSystem;
			check.dwFlagOffset = pCode[3];
			return check;
		}();

		if (!s_Check.pfnGetSystem || !s_Check.dwFlagOffset)
			return true;

		const auto pSystem = s_Check.pfnGetSystem();
		return pSystem && *reinterpret_cast<const unsigned char *>(reinterpret_cast<std::uintptr_t>(pSystem) + s_Check.dwFlagOffset) != 0;
	}
};

namespace I { inline CTFPartyClient* TFPartyClient = nullptr; }
