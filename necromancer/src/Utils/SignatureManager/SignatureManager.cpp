#include "SignatureManager.h"
#include "../Memory/Memory.h"
#include "../Assert/Assert.h"
#include <string>
#include <format>

CSignature::CSignature(const char *sDLLName, const char *sSignature, int nOffset, const char *sName)
{
	m_pszDLLName = sDLLName;
	m_pszSignature = sSignature;
	m_nOffset = nOffset;
	m_pszName = sName;

	U::SignatureManager->AddSignature(this);
}

void CSignature::Initialize()
{
	m_dwVal = Memory::FindSignature(m_pszDLLName, m_pszSignature);

	if (!m_dwVal)
	{
		// The error says which module was actually scanned, so injecting into the wrong game is
		// obvious from the error itself - the other Source engine games look just like TF2 to the
		// load wait (their client.dll matches its probe) and then fail every signature after it
		char szModule[MAX_PATH] = {};
		if (const auto hMod = GetModuleHandleA(m_pszDLLName))
			GetModuleFileNameA(hMod, szModule, MAX_PATH);

		AssertCustom(m_dwVal, std::format("CSignature::Initialize() failed to initialize:\n  {}\n  {}\n  {}\n  scanned module: {}\n", m_pszName, m_pszDLLName, m_pszSignature, szModule[0] ? szModule : "<not loaded in this process>").c_str());
	}

	m_dwVal += m_nOffset;
}

void CSignatureManager::InitializeAllSignatures()
{
	for (auto Signature : m_vecSignatures)
	{
		if (!Signature)
			continue;

		Signature->Initialize();
	}
}