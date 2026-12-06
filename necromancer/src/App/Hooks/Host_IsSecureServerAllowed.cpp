#include "../../SDK/SDK.h"
#include "../Features/CFG.h"

MAKE_SIGNATURE(Host_IsSecureServerAllowed, "engine.dll", "48 83 EC ? FF 15 ? ? ? ? 48 8D 15 ? ? ? ? 48 8B C8 4C 8B 00 41 FF 50 ? 85 C0 75", 0x0);
MAKE_SIGNATURE(g_bAllowSecureServers, "engine.dll", "40 88 35 ? ? ? ? 40 84 FF", 0x0);

MAKE_HOOK(Host_IsSecureServerAllowed, Signatures::Host_IsSecureServerAllowed.Get(), bool, __fastcall)
{
	if (CFG::Misc_InsecureBypass_Enabled)
	{
		// resolve the engine's g_bAllowSecureServers global (40 88 35 disp32 = mov [rip+disp32], sil)
		// and report secure servers as allowed so a -insecure session can still join them
		return *reinterpret_cast<bool*>(Memory::RelToAbs(Signatures::g_bAllowSecureServers.Get())) = true;
	}

	return CALL_ORIGINAL();
}
