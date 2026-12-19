#include "ESP.h"

#include "../CFG.h"
#include "../SpyCamera/SpyCamera.h"
#include "../VisualUtils/VisualUtils.h"
#include "../Players/Players.h"
#include "../MovementSimulation/MovementSimulation.h"
#include <unordered_map>

constexpr int SPACING_X = 2;
constexpr int SPACING_Y = 2;
constexpr Color_t WHITE = {220, 220, 220, 255};

namespace
{
	struct ESPWideText_t
	{
		std::string m_strSource;
		std::wstring m_strWide;
	};

	struct ESPPlayerTextCache_t
	{
		ESPWideText_t m_Name;
		ESPWideText_t m_Weapon;
		const void *m_pActiveWeapon = nullptr;
		int m_nWeaponDefinition = -1;
		int m_nWeaponID = -1;
		bool m_bWeaponInitialized = false;
		bool m_bHasName = false;
		int m_nHealthKey = -1;
		std::wstring m_wsHealth;
		int m_nUberKey = -1;
		std::wstring m_wsUber;
		int m_nPartyKey = -1;
		std::wstring m_wsParty;
	};

	struct ESPBuildingTextCache_t
	{
		int m_nHealthKey = -1;
		std::wstring m_wsHealth;
		int m_nLevelKey = -1;
		std::wstring m_wsLevel;
	};

	ESPPlayerTextCache_t &GetESPPlayerTextCache(int nPlayerIndex)
	{
		static std::unordered_map<int, ESPPlayerTextCache_t> s_PlayerText;
		return s_PlayerText.try_emplace(nPlayerIndex).first->second;
	}

	ESPBuildingTextCache_t &GetESPBuildingTextCache(int nEntityIndex)
	{
		static std::unordered_map<int, ESPBuildingTextCache_t> s_BuildingText;
		return s_BuildingText.try_emplace(nEntityIndex).first->second;
	}

	const wchar_t *UpdateESPWideText(ESPWideText_t &cache, const char *szText)
	{
		const char *szSafeText = szText ? szText : "";
		if (cache.m_strSource != szSafeText)
		{
			cache.m_strSource = szSafeText;
			cache.m_strWide = Utils::ConvertUtf8ToWide(szSafeText);
		}
		return cache.m_strWide.c_str();
	}

	// Widens a string literal that a name switch returns. Keys are the literal
	// pointers themselves (static storage), so lookups are pointer-identity
	// checks and the conversion happens once per distinct name.
	const wchar_t *GetESPLiteralWide(const char *szLiteral)
	{
		static std::unordered_map<const char *, std::wstring> s_LiteralWide;
		const auto it = s_LiteralWide.find(szLiteral);
		if (it != s_LiteralWide.end())
			return it->second.c_str();
		return s_LiteralWide.emplace(szLiteral, Utils::ConvertUtf8ToWide(szLiteral)).first->second.c_str();
	}

	// Widens a tag display name. Tags can be renamed or removed, so this is
	// keyed by content, not by TagDef pointer.
	const wchar_t *GetESTagWide(const std::string &strName)
	{
		static std::unordered_map<std::string, std::wstring> s_TagWide;
		const auto it = s_TagWide.find(strName);
		if (it != s_TagWide.end())
			return it->second.c_str();
		return s_TagWide.emplace(strName, Utils::ConvertUtf8ToWide(strName)).first->second.c_str();
	}

	const wchar_t *GetESPWeaponText(C_TFPlayer *pPlayer, ESPPlayerTextCache_t &cache)
	{
		const auto pWeaponEntity = pPlayer->m_hActiveWeapon().Get();
		const auto pWeapon = pWeaponEntity ? pWeaponEntity->As<C_TFWeaponBase>() : nullptr;
		const int nWeaponDefinition = pWeapon ? pWeapon->m_iItemDefinitionIndex() : -1;
		const int nWeaponID = pWeapon ? pWeapon->GetWeaponID() : -1;
		if (!cache.m_bWeaponInitialized || cache.m_pActiveWeapon != pWeapon
			|| cache.m_nWeaponDefinition != nWeaponDefinition || cache.m_nWeaponID != nWeaponID)
		{
			cache.m_bWeaponInitialized = true;
			cache.m_pActiveWeapon = pWeapon;
			cache.m_nWeaponDefinition = nWeaponDefinition;
			cache.m_nWeaponID = nWeaponID;
			UpdateESPWideText(cache.m_Weapon, pPlayer->GetWeaponName());
		}
		return cache.m_Weapon.m_strWide.c_str();
	}
}

void CESP::Store()
{
	// Runs once per tick from FrameStageNotify. Player names come from the
	// engine's player info, which is only worth querying at tick rate; the
	// paint pass below just draws whatever is cached here.
	if (G::bLevelTransition || !CFG::ESP_Active || !CFG::ESP_Players_Active || !CFG::ESP_Players_Name)
		return;
	if (!I::EngineClient->IsInGame())
		return;

	const int nMaxClients = I::EngineClient->GetMaxClients();
	if (nMaxClients <= 0)
		return;

	for (int n = 1; n <= nMaxClients; n++)
	{
		auto &cache = GetESPPlayerTextCache(n);
		player_info_t PlayerInfo = {};
		cache.m_bHasName = I::EngineClient->GetPlayerInfo(n, &PlayerInfo);
		if (cache.m_bHasName)
			UpdateESPWideText(cache.m_Name, PlayerInfo.name);
	}
}

// TODO: These utility functions should be moved somewhere else

const char* GetBuildingName(C_BaseObject* pBuilding)
{
	switch (pBuilding->GetClassId())
	{
	case ETFClassIds::CObjectSentrygun: return pBuilding->m_bMiniBuilding() ? "Mini Sentrygun" : "Sentrygun";
	case ETFClassIds::CObjectDispenser: return "Dispenser";
	case ETFClassIds::CObjectTeleporter: return pBuilding->m_iObjectMode() == MODE_TELEPORTER_ENTRANCE ? "Teleporter In" : "Teleporter Out";
	default: return "Unknown Building Name";
	}
}

const char* GetProjectileName(C_BaseEntity* pEntity)
{
	switch (pEntity->GetClassId())
	{
	case ETFClassIds::CTFProjectile_Rocket:
	case ETFClassIds::CTFProjectile_SentryRocket: return "Rocket";
	case ETFClassIds::CTFProjectile_Jar: return "Jarate";
	case ETFClassIds::CTFProjectile_JarGas: return "Gas";
	case ETFClassIds::CTFProjectile_JarMilk: return "Milk";
	case ETFClassIds::CTFProjectile_Arrow: return "Arrow";
	case ETFClassIds::CTFProjectile_Flare: return "Flare";
	case ETFClassIds::CTFProjectile_Cleaver: return "Cleaver";
	case ETFClassIds::CTFProjectile_HealingBolt: return "Healing Arrow";
	case ETFClassIds::CTFGrenadePipebombProjectile:
		{
			const auto pPipebomb = pEntity->As<C_TFGrenadePipebombProjectile>();

			return pPipebomb->HasStickyEffects() ? "Sticky" : pPipebomb->m_iType() == TF_GL_MODE_CANNONBALL ? "Cannonball" : "Pipe";
		}

	default: return "Projectile";
	}
}

const char* GetPlayerClassName(C_TFPlayer* pPlayer)
{
	switch (pPlayer->m_iClass())
	{
	case TF_CLASS_SCOUT: return "Scout";
	case TF_CLASS_SOLDIER: return "Soldier";
	case TF_CLASS_PYRO: return "Pyro";
	case TF_CLASS_DEMOMAN: return "Demoman";
	case TF_CLASS_HEAVYWEAPONS: return "Heavy";
	case TF_CLASS_ENGINEER: return "Engineer";
	case TF_CLASS_MEDIC: return "Medic";
	case TF_CLASS_SNIPER: return "Sniper";
	case TF_CLASS_SPY: return "Spy";
	default: return "Unknown Class";
	}
}

bool CESP::GetDrawBounds(C_BaseEntity* pEntity, int& x, int& y, int& w, int& h)
{
	if (!pEntity)
		return false;

	bool bIsPlayer = false;
	Vec3 vMins = {}, vMaxs = {};
	auto& transform = const_cast<matrix3x4_t&>(pEntity->RenderableToWorldTransform()); // TODO: This is bad

	switch (pEntity->GetClassId())
	{
	case ETFClassIds::CTFPlayer:
		{
			const auto pPlayer = pEntity->As<C_TFPlayer>();

			bIsPlayer = true;
			vMins = pPlayer->m_vecMins();
			vMaxs = pPlayer->m_vecMaxs();

			if (pPlayer->entindex() == I::EngineClient->GetLocalPlayer())
			{
				Vec3 vAngles = I::EngineClient->GetViewAngles();
				vAngles.x = vAngles.z = 0.0f;
				Math::AngleMatrix(vAngles, transform);
				Math::MatrixSetColumn(pPlayer->GetRenderOrigin(), 3, transform);
			}

			break;
		}

	case ETFClassIds::CObjectSentrygun:
	case ETFClassIds::CObjectDispenser:
	case ETFClassIds::CObjectTeleporter:
		{
			vMins = pEntity->m_vecMins();
			vMaxs = pEntity->m_vecMaxs();
			break;
		}

	default:
		{
			pEntity->GetRenderBounds(vMins, vMaxs);
			break;
		}
	}

	const Vec3 vPoints[] =
	{
		Vec3(vMins.x, vMins.y, vMins.z),
		Vec3(vMins.x, vMaxs.y, vMins.z),
		Vec3(vMaxs.x, vMaxs.y, vMins.z),
		Vec3(vMaxs.x, vMins.y, vMins.z),
		Vec3(vMaxs.x, vMaxs.y, vMaxs.z),
		Vec3(vMins.x, vMaxs.y, vMaxs.z),
		Vec3(vMins.x, vMins.y, vMaxs.z),
		Vec3(vMaxs.x, vMins.y, vMaxs.z)
	};

	Vec3 vTransformed[8] = {};

	for (int n = 0; n < 8; n++)
	{
		Math::VectorTransform(vPoints[n], transform, vTransformed[n]);
	}

	Vec3 flb = {}, brt = {}, blb = {}, frt = {}, frb = {}, brb = {}, blt = {}, flt = {};

	if (H::Draw->W2S(vTransformed[3], flb) && H::Draw->W2S(vTransformed[5], brt)
		&& H::Draw->W2S(vTransformed[0], blb) && H::Draw->W2S(vTransformed[4], frt)
		&& H::Draw->W2S(vTransformed[2], frb) && H::Draw->W2S(vTransformed[1], brb)
		&& H::Draw->W2S(vTransformed[6], blt) && H::Draw->W2S(vTransformed[7], flt))
	{
		const Vec3 arr[] = {flb, brt, blb, frt, frb, brb, blt, flt};

		float left = flb.x;
		float top = flb.y;
		float righ = flb.x;
		float bottom = flb.y;

		for (int n = 1; n < 8; n++)
		{
			if (left > arr[n].x)
				left = arr[n].x;

			if (top < arr[n].y)
				top = arr[n].y;

			if (righ < arr[n].x)
				righ = arr[n].x;

			if (bottom > arr[n].y)
				bottom = arr[n].y;
		}

		float x_ = left;
		float y_ = bottom;
		float w_ = (righ - left);
		float h_ = (top - bottom);

		if (bIsPlayer)
		{
			x_ += ((righ - left) / 8.0f);
			w_ -= (((righ - left) / 8.0f) * 2.0f);
		}

		x = static_cast<int>(x_);
		y = static_cast<int>(y_);
		w = static_cast<int>(w_);
		h = static_cast<int>(h_);

		return x <= H::Draw->GetScreenW() && (x + w) >= 0 && y <= H::Draw->GetScreenH() && (y + h) >= 0;
	}

	return false;
}

void CESP::DrawBones(C_TFPlayer* pPlayer, Color_t color)
{
	const model_t* pModel = pPlayer->GetModel();
	if (!pModel)
		return;

	const studiohdr_t* pStudioHdr = I::ModelInfoClient->GetStudiomodel(pModel);
	if (!pStudioHdr)
		return;

	// Use cached bone data instead of calling SetupBones (saves ~6KB stack alloc + full bone computation per player per frame)
	const auto pCachedBoneData = pPlayer->GetCachedBoneData();
	if (!pCachedBoneData || pCachedBoneData->Count() <= 0 || !pCachedBoneData->Base())
		return;

	const matrix3x4_t* pBoneMatrix = pCachedBoneData->Base();
	const int nBoneCount = std::min(pCachedBoneData->Count(), MAXSTUDIOBONES);

	Vec3 p1 = {}, p2 = {};
	Vec3 p1s = {}, p2s = {};

	for (int n = 0; n < pStudioHdr->numbones && n < nBoneCount; n++)
	{
		const mstudiobone_t* pBone = pStudioHdr->pBone(n);

		if (!pBone || pBone->parent == -1 || !(pBone->flags & BONE_USED_BY_HITBOX))
			continue;

		p1.x = pBoneMatrix[n][0][3];
		p1.y = pBoneMatrix[n][1][3];
		p1.z = pBoneMatrix[n][2][3];

		if (!H::Draw->W2S(p1, p1s))
			continue;

		if (pBone->parent >= nBoneCount)
			continue;

		p2.x = pBoneMatrix[pBone->parent][0][3];
		p2.y = pBoneMatrix[pBone->parent][1][3];
		p2.z = pBoneMatrix[pBone->parent][2][3];

		if (!H::Draw->W2S(p2, p2s))
			continue;

		H::Draw->Line(static_cast<int>(p1s.x), static_cast<int>(p1s.y), static_cast<int>(p2s.x), static_cast<int>(p2s.y), color);
	}
}

void CESP::Run()
{
	// Safety check for level transitions
	if (G::bLevelTransition)
		return;

	if (!CFG::ESP_Active || I::EngineVGui->IsGameUIVisible() || SDKUtils::BInEndOfMatch() || F::SpyCamera->IsRendering())
		return;

	if (CFG::Misc_Clean_Screenshot && I::EngineClient->IsTakingScreenshot())
		return;

	// Early exit if nothing is enabled - massive performance gain
	if (!CFG::ESP_Players_Active && !CFG::ESP_Buildings_Active && !CFG::ESP_World_Active)
		return;

	auto pLocal = H::Entities->GetLocal();
	if (!pLocal)
		return;

	float flOriginalAlpha = I::MatSystemSurface->DrawGetAlphaMultiplier();

	// Cache screen dimensions and tracer origin for all ESP sections
	const int nScreenW = H::Draw->GetScreenW();
	const int nScreenH = H::Draw->GetScreenH();
	const int nScreenCenterX = nScreenW / 2;
	const int nScreenCenterY = nScreenH / 2;
	int nTracerFromY;
	switch (CFG::ESP_Tracer_From)
	{
	case 0: nTracerFromY = 0; break;
	case 1: nTracerFromY = nScreenCenterY; break;
	case 2: nTracerFromY = nScreenH; break;
	default: nTracerFromY = 0; break;
	}

	if (CFG::ESP_Players_Active)
	{
		I::MatSystemSurface->DrawSetAlphaMultiplier(CFG::ESP_Players_Alpha);

		// =====================================================================
		// OPTIMIZATION: Cache ALL expensive lookups ONCE outside the player loop
		// This is the main source of FPS drops when looking at groups of enemies
		// =====================================================================
		const int nLocalTeam = pLocal->m_iTeamNum();
		const bool bThirdPerson = I::Input->CAM_IsThirdPerson();

		// Cache font references ONCE - H::Fonts->Get() is expensive
		const auto& fontSmall = H::Fonts->Get(EFonts::ESP_SMALL);
		const auto& fontConds = H::Fonts->Get(EFonts::ESP_CONDS);
		const auto& fontESP = H::Fonts->Get(EFonts::ESP);
		const int nFontSmallTall = fontSmall.m_nTall;
		const int nFontCondsTall = fontConds.m_nTall;

		// Cache ALL config values - CFG:: access has overhead
		const bool bDrawArrows = CFG::ESP_Players_Arrows;
		const bool bIgnoreLocal = CFG::ESP_Players_Ignore_Local;
		const bool bIgnoreFriends = CFG::ESP_Players_Ignore_Friends;
		const bool bIgnoreInvisible = CFG::ESP_Players_Ignore_Invisible;
		const bool bIgnoreTeammates = CFG::ESP_Players_Ignore_Teammates;
		const bool bIgnoreEnemies = CFG::ESP_Players_Ignore_Enemies;
		const bool bIgnoreTagged = CFG::ESP_Players_Ignore_Tagged;
		const bool bIgnoreTaggedTeammates = CFG::ESP_Players_Ignore_Tagged_Teammates;
		const bool bShowTeammateMedics = CFG::ESP_Players_Show_Teammate_Medics;
		const bool bFriendTeammates = CFG::ESP_Players_Friend_Teammates;

		for (const auto pEntity : H::Entities->GetGroup(EEntGroup::PLAYERS_ALL))
		{
			if (!pEntity)
				continue;

			auto pPlayer = pEntity->As<C_TFPlayer>();
			if (pPlayer->deadflag())
				continue;

			const bool bIsLocal = pPlayer == pLocal;

			if ((bIgnoreLocal && bIsLocal) || (!bThirdPerson && bIsLocal))
				continue;

			// Cache player index ONCE - used multiple times per player
			const int nPlayerIndex = pPlayer->entindex();

			// OPTIMIZATION: Look up the player's tags ONCE per player instead of 4+ times
			const PlayerTags *pPlayerTags = nullptr;
				bool bIsTagged = false;
				bool bIsIgnoredTag = false;
				bool bIsFriend = false;

				if (!bIsLocal)
				{
					// Early invisibility check before expensive operations
					if (bIgnoreInvisible && pPlayer->m_flInvisibility() >= 1.0f)
						continue;

					bIsFriend = pPlayer->IsPlayerOnSteamFriendsList();

					if (bIgnoreFriends && bIsFriend)
						continue;

					// Get player info ONCE and reuse throughout
					pPlayerTags = F::Players->GetInfo(nPlayerIndex);
					if (pPlayerTags)
					{
						bIsIgnoredTag = (pPlayerTags->Flags & TAG_IGNORED) != 0;
						if (!bIgnoreTagged || bFriendTeammates)
							bIsTagged = (pPlayerTags->Flags & TAG_NON_FOLLOW) != 0;
					}

					// Check if this is a tagged teammate that should be ignored
					const int nPlayerTeam = pPlayer->m_iTeamNum();
					const bool bIsTeammate = nPlayerTeam == nLocalTeam;

					if (bFriendTeammates && bIsTeammate)
					{
						if (!bIsFriend && !bIsIgnoredTag)
						{
							if (!bShowTeammateMedics || pPlayer->m_iClass() != TF_CLASS_MEDIC)
								continue;
						}
					}
					else if (bIsTagged && !bIsIgnoredTag && bIsTeammate && bIgnoreTaggedTeammates)
					{
						// Exception: show teammate medics if that option is enabled
						if (!bShowTeammateMedics || pPlayer->m_iClass() != TF_CLASS_MEDIC)
							continue;
					}

					if (!bIsFriend && !bIsTagged)
					{
						if (bIgnoreTeammates && bIsTeammate)
						{
							if (!bShowTeammateMedics || pPlayer->m_iClass() != TF_CLASS_MEDIC)
								continue;
						}

						if (bIgnoreEnemies && !bIsTeammate)
							continue;
					}
				}

			int x = 0, y = 0, w = 0, h = 0;

			if (!GetDrawBounds(pPlayer, x, y, w, h))
			{
				if (bDrawArrows && pPlayer != pLocal && !pLocal->deadflag())
				{
					Vec3 vScreen = {}, vPlayerWSC = pPlayer->GetCenter();
					H::Draw->ScreenPosition(vPlayerWSC, vScreen);

					if (pLocal->GetCenter().DistTo(vPlayerWSC) > CFG::ESP_Players_Arrows_Max_Distance)
						continue;

					Vec3 vAngle = {};
					Math::VectorAngles({nScreenCenterX - vScreen.x, nScreenCenterY - vScreen.y, 0.0f}, vAngle);

					float flYaw = DEG2RAD(vAngle.y);
					float flRadius = CFG::ESP_Players_Arrows_Radius;
					float flDrawX = nScreenCenterX - flRadius * cosf(flYaw);
					float flDrawY = nScreenCenterY - flRadius * sinf(flYaw);

					std::array<Vec2, 3> vPoints = {
						Vec2(flDrawX + 10.0f, flDrawY + 10.0f),
						Vec2(flDrawX - 8.0f, flDrawY),
						Vec2(flDrawX + 10.0f, flDrawY - 10.0f)
					};

						Math::RotateTriangle(vPoints, vAngle.y);

						H::Draw->FilledTriangle(vPoints, F::VisualUtils->GetEntityColor(pLocal, pPlayer, bIsFriend, pPlayerTags));
				}

				continue;
			}

			// OPTIMIZATION: Cache colors and values ONCE per player
			auto entColor = F::VisualUtils->GetEntityColor(pLocal, pPlayer, bIsFriend, pPlayerTags);
			auto textColor = CFG::ESP_Text_Color == 0 ? entColor : CFG::Color_ESP_Text;

			// Determine name/weapon color ONCE using cached tag info - the highest priority tag colors it
			Color_t nameColor = textColor;
			if (CFG::Misc_Enemy_Custom_Name_Color)
			{
				nameColor = CFG::Color_Custom_Name;
			}
			else if (pPlayerTags)
			{
				if (const TagDef *pTopTag = F::Players->GetTopTag(*pPlayerTags))
					nameColor = pTopTag->Color;
			}

			int nTextOffsetY = 0;
			const int xCenter = x + (w / 2);

			if (CFG::ESP_Players_Tracer)
			{
				if (!bIsLocal)
				{
					int nToY;
					switch (CFG::ESP_Tracer_To)
					{
					case 0: nToY = y; break;
					case 1: nToY = y + (h / 2); break;
					case 2: nToY = y + h; break;
					default: nToY = 0; break;
					}

					H::Draw->Line(nScreenCenterX, nTracerFromY, xCenter, nToY, entColor);
				}
			}

			if (CFG::ESP_Players_Bones)
			{
				DrawBones(pPlayer, CFG::ESP_Players_Bones_Color == 0 ? entColor : WHITE);
			}

			if (CFG::ESP_Players_Weapon_Name)
			{
				// Use cached font and nameColor
				H::Draw->StringW(
					fontConds,
					xCenter,
					y + h + nFontCondsTall,
					nameColor,
					POS_CENTERXY,
					GetESPWeaponText(pPlayer, GetESPPlayerTextCache(nPlayerIndex))
				);
			}

			if (CFG::ESP_Players_Name)
			{
				// Names refresh once per tick in Store(); draw the cached text
				auto &nameCache = GetESPPlayerTextCache(nPlayerIndex);
				if (nameCache.m_bHasName)
				{
					H::Draw->StringW(
						fontSmall,
						xCenter,
						(y - (nFontSmallTall - 1)) - SPACING_Y,
						nameColor,
						POS_CENTERX,
						nameCache.m_Name.m_strWide.c_str()
					);
				}
			}

			// Draw tags using CACHED priority info (no more redundant GetInfo calls)
			if (CFG::ESP_Players_Tags)
			{
				int tagOffset = 0;
				int baseY = CFG::ESP_Players_Name
					? (y - nFontSmallTall - SPACING_Y) - nFontSmallTall - SPACING_Y
					: (y - nFontSmallTall - SPACING_Y);

				// Use cached bIsFriend instead of calling IsPlayerOnSteamFriendsList again
				if (bIsFriend)
				{
					H::Draw->StringW(
						fontSmall,
						xCenter,
						baseY - tagOffset,
						CFG::Color_Friend,
						POS_CENTERX,
						L"Friend"
					);
					tagOffset += nFontSmallTall + SPACING_Y;
				}

				// Every tag, highest priority first, in its own color
				if (pPlayerTags)
				{
					F::Players->ForEachTag(*pPlayerTags, [&](const TagDef &tag)
					{
						H::Draw->StringW(
							fontSmall,
							xCenter,
							baseY - tagOffset,
							tag.Color,
							POS_CENTERX,
							GetESTagWide(tag.Name)
						);
						tagOffset += nFontSmallTall + SPACING_Y;
					});
				}
			}

			if (CFG::ESP_Players_Class)
			{
				H::Draw->StringW(
					fontSmall,
					x + w + SPACING_X,
					y + (nFontSmallTall * nTextOffsetY++),
					textColor,
					POS_DEFAULT,
					GetESPLiteralWide(GetPlayerClassName(pPlayer))
				);
			}

			if (CFG::ESP_Players_Class_Icon)
			{
				static constexpr int CLASS_ICON_SIZE = 18;

				H::Draw->Texture(
					xCenter,
					CFG::ESP_Players_Name ? ((y - (fontESP.m_nTall - 1)) - SPACING_Y) - CLASS_ICON_SIZE : y - (CLASS_ICON_SIZE + SPACING_Y),
					CLASS_ICON_SIZE,
					CLASS_ICON_SIZE,
					F::VisualUtils->GetClassIcon(pPlayer->m_iClass()),
					POS_CENTERX
				);
			}

			// OPTIMIZATION: Cache health values ONCE for both health text and bar
			const bool bIsGhost = pPlayer->InCond(TF_COND_HALLOWEEN_GHOST_MODE);
			const bool bDrawHealthText = CFG::ESP_Players_Health && !bIsGhost;
			const bool bDrawHealthBarNow = CFG::ESP_Players_HealthBar && !bIsGhost;
			
			if (bDrawHealthText || bDrawHealthBarNow)
			{
				const int nHealth = pPlayer->m_iHealth();
				const int nMaxHealth = pPlayer->GetMaxHealth();
				auto healthColor = F::VisualUtils->GetHealthColor(nHealth, nMaxHealth);

				if (bDrawHealthText)
				{
					// Format only when the value actually changed
					auto &healthCache = GetESPPlayerTextCache(nPlayerIndex);
					if (healthCache.m_nHealthKey != nHealth)
					{
						healthCache.m_nHealthKey = nHealth;
						healthCache.m_wsHealth = std::to_wstring(nHealth);
					}
					H::Draw->StringW(
						fontSmall,
						x + w + SPACING_X,
						y + (nFontSmallTall * nTextOffsetY++),
						healthColor,
						POS_DEFAULT,
						healthCache.m_wsHealth.c_str()
					);
				}

				if (bDrawHealthBarNow)
				{
					auto flHealth = static_cast<float>(nHealth);
					auto flMaxHealth = static_cast<float>(nMaxHealth);

					if (flHealth > 0.f && flMaxHealth > 0.f)
					{
						if (flHealth > flMaxHealth)
							flMaxHealth = flHealth;

						static constexpr int BAR_WIDTH = 2;
						int nBarX = x - ((BAR_WIDTH * 2) + 1);
						int nFillH = static_cast<int>(Math::RemapValClamped(flHealth, 0.0f, flMaxHealth, 0.0f, static_cast<float>(h)));

						H::Draw->OutlinedRect(nBarX - 1, (y + h - nFillH) - 1, BAR_WIDTH + 2, nFillH + 2, CFG::Color_ESP_Outline);
						H::Draw->Rect(nBarX, y + h - nFillH, BAR_WIDTH, nFillH, healthColor);
					}
				}
			}

			// OPTIMIZATION: Check medic class ONCE for both uber text and bar
			const bool bIsMedic = pPlayer->m_iClass() == TF_CLASS_MEDIC;
			if (bIsMedic && (CFG::ESP_Players_Uber || CFG::ESP_Players_UberBar))
			{
				if (auto pWeapon = pPlayer->GetWeaponFromSlot(1))
				{
					auto pMedigun = pWeapon->As<C_WeaponMedigun>();
					float flCharge = pMedigun->m_flChargeLevel();

					if (CFG::ESP_Players_Uber)
					{
						// Format only when the whole percent changed
						const int nUberPercent = static_cast<int>(flCharge * 100.0f);
						auto &uberCache = GetESPPlayerTextCache(nPlayerIndex);
						if (uberCache.m_nUberKey != nUberPercent)
						{
							uberCache.m_nUberKey = nUberPercent;
							uberCache.m_wsUber = std::to_wstring(nUberPercent);
							uberCache.m_wsUber += L'%';
						}
						H::Draw->StringW(
							fontSmall,
							x + w + SPACING_X,
							y + (nFontSmallTall * nTextOffsetY++),
							CFG::Color_Uber,
							POS_DEFAULT,
							uberCache.m_wsUber.c_str()
						);
					}

					if (CFG::ESP_Players_UberBar && flCharge > 0.0f)
					{
						int nBarH = 2;
						int nDrawY = y + h + nBarH + 1;
						float flFillW = Math::RemapValClamped(flCharge, 0.0f, 1.0f, 0.0f, static_cast<float>(w));

						H::Draw->OutlinedRect(x - 1, nDrawY - 1, static_cast<int>(flFillW) + 2, nBarH + 2, CFG::Color_ESP_Outline);
						H::Draw->Rect(x, nDrawY, static_cast<int>(flFillW), nBarH, CFG::Color_Uber);

						if (pMedigun->m_iItemDefinitionIndex() == Medic_s_TheVaccinator)
						{
							if (flCharge >= 0.25f)
								H::Draw->Rect(x + static_cast<int>(static_cast<float>(w) * 0.25f) - 1, nDrawY, 2, nBarH, CFG::Color_ESP_Outline);
							if (flCharge >= 0.5f)
								H::Draw->Rect(x + static_cast<int>(static_cast<float>(w) * 0.5f) - 1, nDrawY, 2, nBarH, CFG::Color_ESP_Outline);
							if (flCharge >= 0.75f)
								H::Draw->Rect(x + static_cast<int>(static_cast<float>(w) * 0.75f) - 1, nDrawY, 2, nBarH, CFG::Color_ESP_Outline);
						}
					}
				}
			}

			if (CFG::ESP_Players_Box)
			{
				H::Draw->OutlinedRect(x, y, w, h, entColor);
				H::Draw->OutlinedRect(x - 1, y - 1, w + 2, h + 2, CFG::Color_ESP_Outline);
			}

			if (CFG::ESP_Players_Conds)
			{
				if (nTextOffsetY > 0)
					nTextOffsetY += 1;

				int drawX = x + w + SPACING_X;
				Color_t color = CFG::Color_Conds;

				if (pPlayer->IsZoomed())
					H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"ZOOM");

				if (pPlayer->IsInvisible())
					H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"INVIS");

				if (pPlayer->m_bFeignDeathReady())
					H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"DEADRINGER");

				if (pPlayer->IsInvulnerable())
					H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"INVULN");

				if (pPlayer->IsCritBoosted())
					H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"CRIT");

				if (pPlayer->IsMiniCritBoosted())
					H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"MINICRIT");

				if (pPlayer->IsMarked())
					H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"MARKED");

				if (pPlayer->InCond(TF_COND_MAD_MILK))
					H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"MILK");

				if (pPlayer->InCond(TF_COND_TAUNTING) || (pPlayer == pLocal && G::bStartedFakeTaunt))
					H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"TAUNT");

				if (pPlayer->InCond(TF_COND_DISGUISED))
					H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"DISGUISE");

				if (pPlayer->InCond(TF_COND_BURNING) || pPlayer->InCond(TF_COND_BURNING_PYRO))
					H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"BURNING");

				if (pPlayer->InCond(TF_COND_OFFENSEBUFF))
					H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"BANNER");

				if (pPlayer->InCond(TF_COND_DEFENSEBUFF))
					H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"BACKUP");

				if (pPlayer->InCond(TF_COND_REGENONDAMAGEBUFF))
					H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"CONCH");

				if (!pPlayer->InCond(TF_COND_MEDIGUN_UBER_BULLET_RESIST))
				{
					if (pPlayer->InCond(TF_COND_MEDIGUN_SMALL_BULLET_RESIST))
						H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"BULLET(RES)");
				}
				else
				{
					H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"BULLET(UBER)");
				}

				if (!pPlayer->InCond(TF_COND_MEDIGUN_UBER_BLAST_RESIST))
				{
					if (pPlayer->InCond(TF_COND_MEDIGUN_SMALL_BLAST_RESIST))
						H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"EXPLOSION(RES)");
				}
				else
				{
					H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"EXPLOSION(UBER)");
				}

				if (!pPlayer->InCond(TF_COND_MEDIGUN_UBER_FIRE_RESIST))
				{
					if (pPlayer->InCond(TF_COND_MEDIGUN_SMALL_FIRE_RESIST))
						H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"FIRE(RES)");
				}
				else
				{
					H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTextOffsetY++), color, POS_DEFAULT, L"FIRE(UBER)");
				}
			}

			// F2P and Party tags - use cached nPlayerIndex
			if (CFG::ESP_Players_Show_F2P || CFG::ESP_Players_Show_Party)
			{
				static constexpr int BAR_WIDTH = 2;
				int drawX = x - ((BAR_WIDTH * 2) + 1) - 1 - SPACING_X;
				int nTagOffsetY = 0;

				if (CFG::ESP_Players_Show_F2P && H::Entities->IsF2P(nPlayerIndex))
				{
					H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTagOffsetY++), CFG::Color_F2P, POS_LEFT, L"F2P");
				}

				if (CFG::ESP_Players_Show_Party)
				{
					int nPartyIndex = H::Entities->GetPartyIndex(nPlayerIndex);
					if (nPartyIndex > 0 && nPartyIndex <= 12)
					{
						// Format only when the party slot changed
						auto &partyCache = GetESPPlayerTextCache(nPlayerIndex);
						if (partyCache.m_nPartyKey != nPartyIndex)
						{
							partyCache.m_nPartyKey = nPartyIndex;
							partyCache.m_wsParty = L"P";
							partyCache.m_wsParty += std::to_wstring(nPartyIndex);
						}
						// Use array lookup instead of switch for better performance
						static const Color_t* partyColors[] = {
							nullptr,
							&CFG::Color_Party_1, &CFG::Color_Party_2, &CFG::Color_Party_3, &CFG::Color_Party_4,
							&CFG::Color_Party_5, &CFG::Color_Party_6, &CFG::Color_Party_7, &CFG::Color_Party_8,
							&CFG::Color_Party_9, &CFG::Color_Party_10, &CFG::Color_Party_11, &CFG::Color_Party_12
						};
						H::Draw->StringW(fontConds, drawX, y + (nFontCondsTall * nTagOffsetY++), *partyColors[nPartyIndex], POS_LEFT, partyCache.m_wsParty.c_str());
					}
				}
			}

			// Behavior debug removed with behavior system removal
		}
	}

	if (CFG::ESP_Buildings_Active)
	{
		I::MatSystemSurface->DrawSetAlphaMultiplier(CFG::ESP_Buildings_Alpha);

		// Cache font references ONCE - avoid repeated H::Fonts->Get() calls inside entity loop
		const auto& bldFontSmall = H::Fonts->Get(EFonts::ESP_SMALL);
		const auto& bldFontConds = H::Fonts->Get(EFonts::ESP_CONDS);
		const int nBldFontSmallTall = bldFontSmall.m_nTall;
		const int nBldFontCondsTall = bldFontConds.m_nTall;

		for (const auto pEntity : H::Entities->GetGroup(EEntGroup::BUILDINGS_ALL))
		{
			if (!pEntity)
				continue;

			auto pBuilding = pEntity->As<C_BaseObject>();

			if (pBuilding->m_bPlacing())
				continue;

			bool bIsLocal = F::VisualUtils->IsEntityOwnedBy(pBuilding, pLocal);

			if (CFG::ESP_Buildings_Ignore_Local && bIsLocal)
				continue;

			if (!bIsLocal)
			{
				if (CFG::ESP_Buildings_Ignore_Teammates && pBuilding->m_iTeamNum() == pLocal->m_iTeamNum())
				{
					if (CFG::ESP_Buildings_Show_Teammate_Dispensers)
					{
						if (pBuilding->GetClassId() != ETFClassIds::CObjectDispenser)
							continue;
					}
					else
					{
						continue;
					}
				}

				if (CFG::ESP_Buildings_Ignore_Enemies && pBuilding->m_iTeamNum() != pLocal->m_iTeamNum())
					continue;
			}

			int x = 0, y = 0, w = 0, h = 0;

			if (!GetDrawBounds(pBuilding, x, y, w, h))
				continue;

			auto entColor = F::VisualUtils->GetEntityColor(pLocal, pBuilding);
			auto healthColor = F::VisualUtils->GetHealthColor(pBuilding->m_iHealth(), pBuilding->m_iMaxHealth());
			auto textColor = CFG::ESP_Text_Color == 0 ? entColor : CFG::Color_ESP_Text;

			int nTextOffsetY = 0;

			if (CFG::ESP_Buildings_Tracer)
			{
				int nToY;
				switch (CFG::ESP_Tracer_To)
				{
				case 0: nToY = y; break;
				case 1: nToY = y + (h / 2); break;
				case 2: nToY = y + h; break;
				default: nToY = 0; break;
				}

				H::Draw->Line(nScreenCenterX, nTracerFromY, x + (w / 2), nToY, entColor);
			}

			if (CFG::ESP_Buildings_Name)
			{
				H::Draw->StringW(
					bldFontSmall,
					x + (w / 2),
					(y - (nBldFontSmallTall - 1)) - SPACING_Y,
					textColor,
					POS_CENTERX,
					GetESPLiteralWide(GetBuildingName(pBuilding))
				);
			}

			if (CFG::ESP_Buildings_Health)
			{
				// Format only when the value actually changed
				const int nBuildingHealth = pBuilding->m_iHealth();
				auto &healthCache = GetESPBuildingTextCache(pBuilding->entindex());
				if (healthCache.m_nHealthKey != nBuildingHealth)
				{
					healthCache.m_nHealthKey = nBuildingHealth;
					healthCache.m_wsHealth = std::to_wstring(nBuildingHealth);
				}
				H::Draw->StringW(
					bldFontSmall,
					x + w + SPACING_X,
					y + (nBldFontSmallTall * nTextOffsetY++),
					healthColor,
					POS_DEFAULT,
					healthCache.m_wsHealth.c_str()
				);
			}

			if (CFG::ESP_Buildings_HealthBar)
			{
				auto flHealth = static_cast<float>(pBuilding->m_iHealth());
				auto flMaxHealth = static_cast<float>(pBuilding->m_iMaxHealth());

				if (flHealth > 0.f && flMaxHealth > 0.f)
				{
					if (flHealth > flMaxHealth)
						flMaxHealth = flHealth;

					static constexpr int BAR_WIDTH = 2;
					int nBarX = x - ((BAR_WIDTH * 2) + 1);
					int nFillH = static_cast<int>(Math::RemapValClamped(flHealth, 0.0f, flMaxHealth, 0.0f, static_cast<float>(h)));

					H::Draw->OutlinedRect(nBarX - 1, (y + h - nFillH) - 1, BAR_WIDTH + 2, nFillH + 2, CFG::Color_ESP_Outline);
					H::Draw->Rect(nBarX, y + h - nFillH, BAR_WIDTH, nFillH, healthColor);
				}
			}

			if (CFG::ESP_Buildings_Level)
			{
				// Format only when the level changed
				const int nBuildingLevel = pBuilding->m_iUpgradeLevel();
				auto &levelCache = GetESPBuildingTextCache(pBuilding->entindex());
				if (levelCache.m_nLevelKey != nBuildingLevel)
				{
					levelCache.m_nLevelKey = nBuildingLevel;
					levelCache.m_wsLevel = std::to_wstring(nBuildingLevel);
				}
				H::Draw->StringW(
					bldFontSmall,
					x + w + SPACING_X,
					y + (nBldFontSmallTall * nTextOffsetY++),
					textColor,
					POS_DEFAULT,
					levelCache.m_wsLevel.c_str()
				);
			}

			if (CFG::ESP_Buildings_LevelBar)
			{
				int nBarH = 2;
				int nDrawY = y + h + nBarH + 1;
				auto flLevel = static_cast<float>(pBuilding->m_iUpgradeLevel());
				float flFillW = Math::RemapValClamped(flLevel, 1.0f, 3.0f, w / 3.0f, static_cast<float>(w));

				if (pBuilding->m_bMiniBuilding())
					flFillW = static_cast<float>(w);

				H::Draw->OutlinedRect(x - 1, nDrawY - 1, static_cast<int>(flFillW) + 2, nBarH + 2, CFG::Color_ESP_Outline);
				H::Draw->Rect(x, nDrawY, static_cast<int>(flFillW), nBarH, WHITE);
			}

			if (CFG::ESP_Buildings_Box)
			{
				H::Draw->OutlinedRect(x, y, w, h, entColor);
				H::Draw->OutlinedRect(x - 1, y - 1, w + 2, h + 2, CFG::Color_ESP_Outline);
			}

			if (CFG::ESP_Buildings_Conds)
			{
				if (nTextOffsetY > 0)
					nTextOffsetY += 1;

				int drawX = x + w + SPACING_X;
				int tall = nBldFontCondsTall;

				Color_t color = CFG::Color_Conds;

				if (pBuilding->m_bBuilding())
				{
					H::Draw->StringW(bldFontConds, drawX, y + (tall * nTextOffsetY++), color, POS_DEFAULT, L"BUILDING");
				}

				else
				{
					if (pBuilding->GetClassId() == ETFClassIds::CObjectSentrygun && pBuilding->As<C_ObjectSentrygun>()->m_iAmmoShells() == 0)
						H::Draw->StringW(bldFontConds, drawX, y + (tall * nTextOffsetY++), color, POS_DEFAULT, L"NOSHELLS");

					if (!pBuilding->m_bMiniBuilding())
					{
						if (pBuilding->GetClassId() == ETFClassIds::CObjectSentrygun && pBuilding->As<C_ObjectSentrygun>()->m_iAmmoRockets() == 0)
						{
							if (pBuilding->m_iUpgradeLevel() == 3)
								H::Draw->StringW(bldFontConds, drawX, y + (tall * nTextOffsetY++), color, POS_DEFAULT, L"NOROCKETS");
						}
					}
				}

				if (pBuilding->IsDisabled())
					H::Draw->StringW(bldFontConds, drawX, y + (tall * nTextOffsetY++), color, POS_DEFAULT, L"DISABLED");

				if (pBuilding->GetClassId() == ETFClassIds::CObjectSentrygun && pBuilding->As<C_ObjectSentrygun>()->m_bShielded())
					H::Draw->StringW(bldFontConds, drawX, y + (tall * nTextOffsetY++), color, POS_DEFAULT, L"WRANGLED");
			}
		}
	}

	if (CFG::ESP_World_Active)
	{
		I::MatSystemSurface->DrawSetAlphaMultiplier(CFG::ESP_World_Alpha);

		// Cache font reference ONCE for world ESP section
		const auto& worldFontSmall = H::Fonts->Get(EFonts::ESP_SMALL);

		int x = 0, y = 0, w = 0, h = 0;

		if (!CFG::ESP_World_Ignore_HealthPacks)
		{
			auto color = CFG::Color_HealthPack;
			auto textColor = CFG::ESP_Text_Color == 0 ? color : CFG::Color_ESP_Text;

			for (const auto pEntity : H::Entities->GetGroup(EEntGroup::HEALTHPACKS))
			{
				if (!pEntity || !GetDrawBounds(pEntity, x, y, w, h))
					continue;

				if (CFG::ESP_World_Tracer)
				{
					int nToY;
					switch (CFG::ESP_Tracer_To)
					{
					case 0: nToY = y; break;
					case 1: nToY = y + (h / 2); break;
					case 2: nToY = y + h; break;
					default: nToY = 0; break;
					}

					H::Draw->Line(nScreenCenterX, nTracerFromY, x + (w / 2), nToY, color);
				}

				if (CFG::ESP_World_Name)
				{
					H::Draw->StringW(
						worldFontSmall,
						x + (w / 2),
						(y - (worldFontSmall.m_nTall - 1)) - SPACING_Y,
						textColor,
						POS_CENTERX,
						L"health"
					);
				}

				if (CFG::ESP_World_Box)
				{
					H::Draw->OutlinedRect(x, y, w, h, color);
					H::Draw->OutlinedRect(x - 1, y - 1, w + 2, h + 2, CFG::Color_ESP_Outline);
				}
			}
		}

		if (!CFG::ESP_World_Ignore_AmmoPacks)
		{
			auto color = CFG::Color_AmmoPack;
			auto textColor = CFG::ESP_Text_Color == 0 ? color : CFG::Color_ESP_Text;

			for (const auto pEntity : H::Entities->GetGroup(EEntGroup::AMMOPACKS))
			{
				if (!pEntity || !GetDrawBounds(pEntity, x, y, w, h))
					continue;

				if (CFG::ESP_World_Tracer)
				{
					int nToY;
					switch (CFG::ESP_Tracer_To)
					{
					case 0: nToY = y; break;
					case 1: nToY = y + (h / 2); break;
					case 2: nToY = y + h; break;
					default: nToY = 0; break;
					}

					H::Draw->Line(nScreenCenterX, nTracerFromY, x + (w / 2), nToY, color);
				}

				if (CFG::ESP_World_Name)
				{
					H::Draw->StringW(
						worldFontSmall,
						x + (w / 2),
						(y - (worldFontSmall.m_nTall - 1)) - SPACING_Y,
						textColor,
						POS_CENTERX,
						L"ammo"
					);
				}

				if (CFG::ESP_World_Box)
				{
					H::Draw->OutlinedRect(x, y, w, h, color);
					H::Draw->OutlinedRect(x - 1, y - 1, w + 2, h + 2, CFG::Color_ESP_Outline);
				}
			}
		}

		bool bIgnoringAllProjectiles = CFG::ESP_World_Ignore_LocalProjectiles
			&& CFG::ESP_World_Ignore_EnemyProjectiles
			&& CFG::ESP_World_Ignore_TeammateProjectiles;

		if (!bIgnoringAllProjectiles)
		{
			for (const auto pEntity : H::Entities->GetGroup(EEntGroup::PROJECTILES_ALL))
			{
				if (!pEntity || !pEntity->ShouldDraw())
					continue;

				bool bIsLocal = F::VisualUtils->IsEntityOwnedBy(pEntity, pLocal);

				if (CFG::ESP_World_Ignore_LocalProjectiles && bIsLocal)
					continue;

				if (!bIsLocal)
				{
					if (CFG::ESP_World_Ignore_EnemyProjectiles && pEntity->m_iTeamNum() != pLocal->m_iTeamNum())
						continue;

					if (CFG::ESP_World_Ignore_TeammateProjectiles && pEntity->m_iTeamNum() == pLocal->m_iTeamNum())
						continue;
				}

				if (!GetDrawBounds(pEntity, x, y, w, h))
					continue;

				auto entColor = F::VisualUtils->GetEntityColor(pLocal, pEntity);
				auto textColor = CFG::ESP_Text_Color == 0 ? entColor : CFG::Color_ESP_Text;

				if (CFG::ESP_World_Tracer)
				{
					int nToY;
					switch (CFG::ESP_Tracer_To)
					{
					case 0: nToY = y; break;
					case 1: nToY = y + (h / 2); break;
					case 2: nToY = y + h; break;
					default: nToY = 0; break;
					}

					H::Draw->Line(nScreenCenterX, nTracerFromY, x + (w / 2), nToY, entColor);
				}

				if (CFG::ESP_World_Name)
				{
					H::Draw->StringW(
						worldFontSmall,
						x + (w / 2),
						(y - (worldFontSmall.m_nTall - 1)) - SPACING_Y,
						textColor,
						POS_CENTERX,
						GetESPLiteralWide(GetProjectileName(pEntity))
					);
				}

				if (CFG::ESP_World_Box)
				{
					H::Draw->OutlinedRect(x, y, w, h, entColor);
					H::Draw->OutlinedRect(x - 1, y - 1, w + 2, h + 2, CFG::Color_ESP_Outline);
				}
			}
		}

		if (!CFG::ESP_World_Ignore_Halloween_Gift)
		{
			auto color = CFG::Color_Halloween_Gift;
			auto textColor = CFG::ESP_Text_Color == 0 ? color : CFG::Color_ESP_Text;

			for (const auto pEntity : H::Entities->GetGroup(EEntGroup::HALLOWEEN_GIFT))
			{
				if (!pEntity || !pEntity->ShouldDraw() || !GetDrawBounds(pEntity, x, y, w, h))
					continue;

				if (CFG::ESP_World_Tracer)
				{
					int nToY;
					switch (CFG::ESP_Tracer_To)
					{
					case 0: nToY = y; break;
					case 1: nToY = y + (h / 2); break;
					case 2: nToY = y + h; break;
					default: nToY = 0; break;
					}

					H::Draw->Line(nScreenCenterX, nTracerFromY, x + (w / 2), nToY, color);
				}

				if (CFG::ESP_World_Name)
				{
					H::Draw->StringW(
						worldFontSmall,
						x + (w / 2),
						(y - (worldFontSmall.m_nTall - 1)) - SPACING_Y,
						textColor,
						POS_CENTERX,
						L"halloween gift"
					);
				}

				if (CFG::ESP_World_Box)
				{
					H::Draw->OutlinedRect(x, y, w, h, color);
					H::Draw->OutlinedRect(x - 1, y - 1, w + 2, h + 2, CFG::Color_ESP_Outline);
				}
			}
		}

		if (!CFG::ESP_World_Ignore_Halloween_Gift)
		{
			auto color = CFG::Color_MVM_Money;
			auto textColor = CFG::ESP_Text_Color == 0 ? color : CFG::Color_ESP_Text;

			for (const auto pEntity : H::Entities->GetGroup(EEntGroup::MVM_MONEY))
			{
				if (!pEntity || !pEntity->ShouldDraw() || !GetDrawBounds(pEntity, x, y, w, h))
					continue;

				if (CFG::ESP_World_Tracer)
				{
					int nToY;
					switch (CFG::ESP_Tracer_To)
					{
					case 0: nToY = y; break;
					case 1: nToY = y + (h / 2); break;
					case 2: nToY = y + h; break;
					default: nToY = 0; break;
					}

					H::Draw->Line(nScreenCenterX, nTracerFromY, x + (w / 2), nToY, color);
				}

				if (CFG::ESP_World_Name)
				{
					H::Draw->StringW(
						worldFontSmall,
						x + (w / 2),
						(y - (worldFontSmall.m_nTall - 1)) - SPACING_Y,
						textColor,
						POS_CENTERX,
						L"money"
					);
				}

				if (CFG::ESP_World_Box)
				{
					H::Draw->OutlinedRect(x, y, w, h, color);
					H::Draw->OutlinedRect(x - 1, y - 1, w + 2, h + 2, CFG::Color_ESP_Outline);
				}
			}
		}
	}

	I::MatSystemSurface->DrawSetAlphaMultiplier(flOriginalAlpha);
}
