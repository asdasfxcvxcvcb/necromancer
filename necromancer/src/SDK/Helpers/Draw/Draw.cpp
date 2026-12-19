#include "Draw.h"
#include "../../TF2/cdll_int.h"
#include "../../TF2/ivrenderview.h"
#include "../../TF2/ivdebugoverlay.h"
#include "../../TF2/renderutils.h"
#include "../../Steam/SteamInterfaces.h"
#include "../../SDK.h"
#include "../../../App/Features/CFG.h"
#include <cstdint>
#include <set>
#include <string_view>

#pragma warning (disable : 6385)

const CDraw::Transform_t &CDraw::GetTransform() const
{
	static const Transform_t Identity = {};
	return m_nTransformDepth > 0 ? m_Transforms[m_nTransformDepth - 1] : Identity;
}

int CDraw::X(int x) const
{
	const auto &t = GetTransform();
	return t.m_bActive ? static_cast<int>(std::lround(t.m_flDestX + (x - t.m_flSourceX) * t.m_flScaleX)) : x;
}

int CDraw::Y(int y) const
{
	const auto &t = GetTransform();
	return t.m_bActive ? static_cast<int>(std::lround(t.m_flDestY + (y - t.m_flSourceY) * t.m_flScaleY)) : y;
}

int CDraw::W(int w) const
{
	const auto &t = GetTransform();
	return t.m_bActive ? static_cast<int>(std::lround(w * t.m_flScaleX)) : w;
}

int CDraw::H(int h) const
{
	const auto &t = GetTransform();
	return t.m_bActive ? static_cast<int>(std::lround(h * t.m_flScaleY)) : h;
}

void CDraw::PushTransform(float flSourceX, float flSourceY, float flDestX, float flDestY, float flScaleX, float flScaleY)
{
	if (m_nTransformDepth >= 8)
		return;
	if (flScaleY == 0.0f)
		flScaleY = flScaleX;
	m_Transforms[m_nTransformDepth++] = { flSourceX, flSourceY, flDestX, flDestY, flScaleX, flScaleY, flScaleX != 1.0f || flScaleY != 1.0f || flSourceX != flDestX || flSourceY != flDestY };
}

void CDraw::PopTransform()
{
	if (m_nTransformDepth > 0)
		m_nTransformDepth--;
}

void CDraw::ClearTransforms()
{
	m_nTransformDepth = 0;
}

int CDraw::InverseMouseX(int x) const
{
	const auto &t = GetTransform();
	return t.m_bActive ? static_cast<int>(std::lround(t.m_flSourceX + (x - t.m_flDestX) / t.m_flScaleX)) : x;
}

int CDraw::InverseMouseY(int y) const
{
	const auto &t = GetTransform();
	return t.m_bActive ? static_cast<int>(std::lround(t.m_flSourceY + (y - t.m_flDestY) / t.m_flScaleY)) : y;
}

bool CDraw::IsTransformed() const
{
	return GetTransform().m_bActive;
}

void CDraw::UpdateScreenSize()
{
	m_nScreenW = I::BaseClientDLL->GetScreenWidth();
	m_nScreenH = I::BaseClientDLL->GetScreenHeight();
}

void CDraw::UpdateW2SMatrix()
{
	CViewSetup ViewSetup = {};

	if (I::BaseClientDLL->GetPlayerView(ViewSetup))
	{
		static VMatrix WorldToView = {};
		static VMatrix ViewToProjection = {};
		static VMatrix WorldToPixels = {};

		I::RenderView->GetMatricesForView(ViewSetup, &WorldToView, &ViewToProjection, &m_WorldToProjection, &WorldToPixels);
	}
}

bool CDraw::W2S(const Vec3 &vOrigin, Vec3 &vScreen)
{
	const matrix3x4_t &w2s = m_WorldToProjection.As3x4();

	float w = w2s[3][0] * vOrigin[0] + w2s[3][1] * vOrigin[1] + w2s[3][2] * vOrigin[2] + w2s[3][3];

	if (w > 0.001f)
	{
		float flsw = static_cast<float>(m_nScreenW);
		float flsh = static_cast<float>(m_nScreenH);
		float fl1dbw = 1.0f / w;

		vScreen.x = (flsw / 2.0f) + (0.5f * ((w2s[0][0] * vOrigin[0] + w2s[0][1] * vOrigin[1] + w2s[0][2] * vOrigin[2] + w2s[0][3]) * fl1dbw) * flsw + 0.5f);
		vScreen.y = (flsh / 2.0f) - (0.5f * ((w2s[1][0] * vOrigin[0] + w2s[1][1] * vOrigin[1] + w2s[1][2] * vOrigin[2] + w2s[1][3]) * fl1dbw) * flsh + 0.5f);

		return true;
	}

	return false;
}

bool CDraw::ClipTransformWithProjection(const matrix3x4_t &worldToScreen, const Vec3 &point, Vec3 *pClip)
{
	pClip->x = worldToScreen[0][0] * point[0] + worldToScreen[0][1] * point[1] + worldToScreen[0][2] * point[2] + worldToScreen[0][3];
	pClip->y = worldToScreen[1][0] * point[0] + worldToScreen[1][1] * point[1] + worldToScreen[1][2] * point[2] + worldToScreen[1][3];
	pClip->z = 0.0f;

	float w = worldToScreen[3][0] * point[0] + worldToScreen[3][1] * point[1] + worldToScreen[3][2] * point[2] + worldToScreen[3][3];

	bool behind = w < 0.001f;

	if (behind)
	{
		pClip->x *= 100000.0f;
		pClip->y *= 100000.0f;
	}

	else
	{
		float invw = 1.0f / w;
		pClip->x *= invw;
		pClip->y *= invw;
	}

	return behind;
}

bool CDraw::ClipTransform(const Vector &point, Vector *pClip)
{
	const matrix3x4_t &worldToScreen = m_WorldToProjection.As3x4();
	return ClipTransformWithProjection(worldToScreen, point, pClip);
}

bool CDraw::ScreenPosition(const Vec3 &vPoint, Vec3 &vScreen)
{
	int retval = ClipTransform(vPoint, &vScreen);
	int w = m_nScreenW, h = m_nScreenH;
	vScreen.x = (0.5f * vScreen.x * w) + 0.5f * w;
	vScreen.y = (-0.5f * vScreen.y * h) + 0.5f * h;
	return retval;
}

namespace
{
	struct DrawTextSize_t
	{
		int m_nWidth = 0;
		int m_nHeight = 0;
	};

	struct DrawTextHash_t
	{
		using is_transparent = void;
		size_t operator()(std::wstring_view strText) const noexcept
		{
			return std::hash<std::wstring_view>{}(strText);
		}
	};

	using DrawTextCache_t = std::unordered_map<std::wstring, DrawTextSize_t, DrawTextHash_t, std::equal_to<>>;

	void GetDrawTextSize(const CFont &font, const wchar_t *wszText, int &nWidth, int &nHeight)
	{
		static std::unordered_map<DWORD, DrawTextCache_t> s_FontCaches;
		static std::uint64_t s_nFontRevision = 0;
		static int s_nScreenW = -1, s_nScreenH = -1;

		const std::uint64_t nFontRevision = H::Fonts->GetRevision();
		if (s_nFontRevision != nFontRevision || s_nScreenW != H::Draw->GetScreenW() || s_nScreenH != H::Draw->GetScreenH())
		{
			s_FontCaches.clear();
			s_nFontRevision = nFontRevision;
			s_nScreenW = H::Draw->GetScreenW();
			s_nScreenH = H::Draw->GetScreenH();
		}

		auto &cache = s_FontCaches[font.m_dwFont];
		const std::wstring_view strKey = wszText ? wszText : L"";
		auto it = cache.find(strKey);
		if (it == cache.end())
		{
			// Health, ammo, timers, and other dynamic strings must not grow this
			// without bound. Stable text remains cached until a real font rebuild.
			if (cache.size() >= 4096)
				cache.clear();
			it = cache.emplace(std::wstring(strKey), DrawTextSize_t{}).first;
			I::MatSystemSurface->GetTextSize(font.m_dwFont, it->first.c_str(), it->second.m_nWidth, it->second.m_nHeight);
		}
		nWidth = it->second.m_nWidth;
		nHeight = it->second.m_nHeight;
	}

	// Widens ASCII text into wszOut (nMax chars including the terminator).
	// Returns false when the text holds a non-ASCII byte: those keep going
	// through wsprintfW so their code page conversion is unchanged.
	bool WidenAscii(const char *szText, wchar_t *wszOut, size_t nMax)
	{
		size_t n = 0;
		for (; szText[n]; n++)
		{
			const unsigned char nChar = static_cast<unsigned char>(szText[n]);
			if (nChar >= 0x80)
				return false;
			if (n + 1 >= nMax)
				break;
			wszOut[n] = static_cast<wchar_t>(nChar);
		}
		wszOut[n] = L'\0';
		return true;
	}
}

void CDraw::StringW(const CFont &font, int x, int y, Color_t clr, short pos, const wchar_t *wszText, int nLength)
{
	if (!wszText || !*wszText)
		return;

	if (nLength < 0)
		nLength = int(wcslen(wszText));

	if (pos)
	{
		int w = 0, h = 0;
		GetDrawTextSize(font, wszText, w, h);

		if (pos & POS_LEFT) { x -= w; }
		if (pos & POS_TOP) { y -= h; }
		if (pos & POS_CENTERX) { x -= (w / 2); }
		if (pos & POS_CENTERY) { y -= (h / 2); }
	}

	I::MatSystemSurface->DrawSetTextPos(X(x), Y(y));
	I::MatSystemSurface->DrawSetTextFont(IsTransformed() && font.m_dwScaledFont ? font.m_dwScaledFont : font.m_dwFont);
	I::MatSystemSurface->DrawSetTextColor(clr.r, clr.g, clr.b, clr.a);
	I::MatSystemSurface->DrawPrintText(wszText, nLength);
}

void CDraw::String(const CFont &font, int x, int y, Color_t clr, short pos, const char *str, ...)
{
	if (!str)
		return;

	va_list va_alist = {};
	char cbuffer[1024];
	wchar_t wstr[1024];
	cbuffer[0] = '\0';
	wstr[0] = L'\0';

	va_start(va_alist, str);
	vsnprintf_s(cbuffer, sizeof(cbuffer), _TRUNCATE, str, va_alist);
	va_end(va_alist);
	if (!WidenAscii(cbuffer, wstr, sizeof(wstr) / sizeof(wstr[0])))
		wsprintfW(wstr, L"%hs", cbuffer);

	StringW(font, x, y, clr, pos, wstr);
}

void CDraw::String(const CFont &font, int x, int y, Color_t clr, short pos, const wchar_t *str, ...)
{
	if (!str)
		return;

	va_list va_alist{};
	wchar_t wstr[1024];
	wstr[0] = L'\0';

	va_start(va_alist, str);
	_vsnwprintf_s(wstr, sizeof(wstr) / sizeof(wchar_t), _TRUNCATE, str, va_alist);
	va_end(va_alist);

	StringW(font, x, y, clr, pos, wstr);
}

void CDraw::Line(int x, int y, int x1, int y1, Color_t clr)
{
	if (IsTransformed() && (y == y1 || x == x1))
	{
		const int nLx = x < x1 ? x : x1;
		const int nHx = x < x1 ? x1 : x;
		const int nLy = y < y1 ? y : y1;
		const int nHy = y < y1 ? y1 : y;
		const int nX0 = X(nLx), nX1 = X(nHx + 1);
		const int nY0 = Y(nLy), nY1 = Y(nHy + 1);
		I::MatSystemSurface->DrawSetColor(clr.r, clr.g, clr.b, clr.a);
		I::MatSystemSurface->DrawFilledRect(nX0, nY0, nX1 > nX0 ? nX1 : nX0 + 1, nY1 > nY0 ? nY1 : nY0 + 1);
		return;
	}
	I::MatSystemSurface->DrawSetColor(clr.r, clr.g, clr.b, clr.a);
	I::MatSystemSurface->DrawLine(X(x), Y(y), X(x1), Y(y1));
}

void CDraw::Rect(int x, int y, int w, int h, Color_t clr)
{
	I::MatSystemSurface->DrawSetColor(clr.r, clr.g, clr.b, clr.a);
	I::MatSystemSurface->DrawFilledRect(X(x), Y(y), X(x + w), Y(y + h));
}

void CDraw::OutlinedRect(int x, int y, int w, int h, Color_t clr)
{
	I::MatSystemSurface->DrawSetColor(clr.r, clr.g, clr.b, clr.a);
	I::MatSystemSurface->DrawOutlinedRect(X(x), Y(y), X(x + w), Y(y + h));
}

void CDraw::GradientRect(int x, int y, int w, int h, Color_t top_clr, Color_t bottom_clr, bool horizontal)
{
	const int nX0 = X(x), nY0 = Y(y), nX1 = X(x + w), nY1 = Y(y + h);
	I::MatSystemSurface->DrawSetColor(top_clr.r, top_clr.g, top_clr.b, top_clr.a);
	I::MatSystemSurface->DrawFilledRectFade(nX0, nY0, nX1, nY1, 255, 255, horizontal);

	I::MatSystemSurface->DrawSetColor(bottom_clr.r, bottom_clr.g, bottom_clr.b, bottom_clr.a);
	I::MatSystemSurface->DrawFilledRectFade(nX0, nY0, nX1, nY1, 0, 255, horizontal);
}

void CDraw::OutlinedCircle(int x, int y, int radius, int segments, Color_t clr)
{
	I::MatSystemSurface->DrawSetColor(clr.r, clr.g, clr.b, clr.a);
	I::MatSystemSurface->DrawOutlinedCircle(X(x), Y(y), W(radius), segments);
}

namespace
{
	const std::array<Vec2, 100> &GetUnitCirclePoints(int segments)
	{
		static std::array<std::array<Vec2, 100>, 101> s_Points = {};
		static std::array<bool, 101> s_bInitialized = {};
		auto &points = s_Points[segments];
		if (!s_bInitialized[segments])
		{
			const float step = static_cast<float>(PI) * 2.0f / segments;
			float a = 0.0f;
			for (int i = 0; i < segments; i++, a += step)
				points[i] = Vec2(cosf(a), sinf(a));
			s_bInitialized[segments] = true;
		}
		return points;
	}

	const std::array<Vec2, 64> &GetRoundedRectUnitPoints()
	{
		static const std::array<Vec2, 64> s_Points = []
		{
			std::array<Vec2, 64> points = {};
			for (int i = 0; i < 4; i++)
			{
				for (int j = 0; j < 16; j++)
				{
					const float flAngle = DEG2RAD(90.0f * i + j * 6.0f);
					points[i * 16 + j] = Vec2(sinf(flAngle), -cosf(flAngle));
				}
			}
			return points;
		}();
		return s_Points;
	}
}

void CDraw::FilledCircle(int x, int y, int radius, int segments, Color_t clr)
{
	if (segments <= 0)
		return;

	if (segments <= 100)
	{
		const auto &unitPoints = GetUnitCirclePoints(segments);
		Vertex_t vertices[100];
		for (int i = 0; i < segments; i++)
			vertices[i] = Vertex_t{ { radius * unitPoints[i].x + x, radius * unitPoints[i].y + y } };
		Polygon(segments, vertices, clr);
	}
	else
	{
		const float step = static_cast<float>(PI) * 2.0f / segments;
		thread_local std::vector<Vertex_t> vertices;
		vertices.clear();
		vertices.reserve(segments);

		for (float a = 0; a < PI * 2.0f; a += step)
			vertices.emplace_back(Vertex_t{ { radius * cosf(a) + x, radius * sinf(a) + y } });

		Polygon(segments, vertices.data(), clr);
	}
}

void CDraw::Texture(int x, int y, int w, int h, int id, short pos, Color_t tint)
{
	if (pos)
	{
		if (pos & POS_LEFT)
			x -= w;

		if (pos & POS_TOP)
			y -= h;

		if (pos & POS_CENTERX)
			x -= (w / 2);

		if (pos & POS_CENTERY)
			y -= (h / 2);
	}

	I::MatSystemSurface->DrawSetTexture(id);
	I::MatSystemSurface->DrawSetColor(tint.r, tint.g, tint.b, tint.a);
	I::MatSystemSurface->DrawTexturedRect(X(x), Y(y), X(x + w), Y(y + h));
}

void CDraw::Polygon(int count, Vertex_t *vertices, Color_t clr)
{
	static int id = 0;

	if (!I::MatSystemSurface->IsTextureIDValid(id))
		id = I::MatSystemSurface->CreateNewTextureID();

	I::MatSystemSurface->DrawSetColor(clr.r, clr.g, clr.b, clr.a);
	I::MatSystemSurface->DrawSetTexture(id);
	if (!IsTransformed())
	{
		I::MatSystemSurface->DrawTexturedPolygon(count, vertices);
		return;
	}
	thread_local std::vector<Vertex_t> vecTransformed;
	vecTransformed.assign(vertices, vertices + count);
	// map vertices in float space - snapping to whole design pixels first shears small
	// shapes (a scaled Pac-Man lost his top and right side), so let the rasterizer round
	const auto &t = GetTransform();
	for (auto &v : vecTransformed)
	{
		v.m_Position.x = t.m_flDestX + (v.m_Position.x - t.m_flSourceX) * t.m_flScaleX;
		v.m_Position.y = t.m_flDestY + (v.m_Position.y - t.m_flSourceY) * t.m_flScaleY;
	}
	I::MatSystemSurface->DrawTexturedPolygon(count, vecTransformed.data());
}

void CDraw::FilledTriangle(const std::array<Vec2, 3> &points, Color_t clr)
{
	std::array<Vertex_t, 3> vertices = { Vertex_t{ { points[0] } }, Vertex_t{ { points[1] } }, Vertex_t{ { points[2] } } };
	Polygon(3, vertices.data(), clr);
}

void CDraw::Arc(int x, int y, int radius, float thickness, float start, float end, Color_t clr)
{
	static const float flPercision = 7.2f;
	static const float flStep = static_cast<float>(PI / 180.0f);

	const float flInner = radius - thickness;
	const float flStartRad = start * flStep;
	const float flStartCos = cosf(flStartRad);
	const float flStartSin = sinf(flStartRad);
	const auto &unitPoints = GetUnitCirclePoints(50);
	auto Rotate = [&](const Vec2 &point)
	{
		return Vec2{ flStartCos * point.x - flStartSin * point.y, flStartSin * point.x + flStartCos * point.y };
	};

	int nSegment = 0;
	for (float flAngle = start; flAngle < start + end; flAngle += flPercision, nSegment++)
	{
		const Vec2 vecDirection1 = Rotate(unitPoints[nSegment % 50]);
		const Vec2 vecDirection2 = Rotate(unitPoints[(nSegment + 1) % 50]);
		const Vec2 vecInner1 = { x + vecDirection1.x * flInner, y + vecDirection1.y * flInner };
		const Vec2 vecInner2 = { x + vecDirection2.x * flInner, y + vecDirection2.y * flInner };
		const Vec2 vecOuter1 = { x + vecDirection1.x * radius, y + vecDirection1.y * radius };
		const Vec2 vecOuter2 = { x + vecDirection2.x * radius, y + vecDirection2.y * radius };

		Vertex_t poly[4] = { Vertex_t{ vecOuter1 }, Vertex_t{ vecOuter2 }, Vertex_t{ vecInner2 }, Vertex_t{ vecInner1 } };
		Polygon(4, poly, clr);
	}
}

void CDraw::StartClipping(int x, int y, int w, int h)
{
	I::MatSystemSurface->DisableClipping(false);
	I::MatSystemSurface->SetClippingRect(X(x), Y(y), X(x + w), Y(y + h));
}

void CDraw::EndClipping()
{
	I::MatSystemSurface->DisableClipping(true);
}

void CDraw::FillRectRounded(int x, int y, int w, int h, int radius, Color_t col)
{
	Vertex_t round[64] = {};
	const auto &unitPoints = GetRoundedRectUnitPoints();

	for (int i = 0; i < 4; i++)
	{
		const int nCenterX = x + ((i < 2) ? (w - radius) : radius);
		const int nCenterY = y + ((i % 3) ? (h - radius) : radius);
		for (int j = 0; j < 16; j++)
		{
			const Vec2 &point = unitPoints[i * 16 + j];
			round[i * 16 + j] = Vertex_t(Vector2D(nCenterX + radius * point.x, nCenterY + radius * point.y));
		}
	}

	Polygon(64, round, col);
}


void CDraw::Avatar(int x, int y, int w, int h, uint32_t nFriendID)
{
	if (!I::SteamFriends || !I::SteamUtils)
		return;

	const int nX0 = X(x), nY0 = Y(y), nX1 = X(x + w), nY1 = Y(y + h);
	const uint64_t nID = static_cast<uint64_t>(nFriendID) + 0x0110000100000000ULL;

	auto it = m_mapAvatars.find(nID);
	if (it != m_mapAvatars.end())
	{
		I::MatSystemSurface->DrawSetColor(255, 255, 255, 255);
		I::MatSystemSurface->DrawSetTexture(it->second);
		I::MatSystemSurface->DrawTexturedRect(nX0, nY0, nX1, nY1);
		return;
	}

	CSteamID steamID(nID);
	const int nAvatar = I::SteamFriends->GetMediumFriendAvatar(steamID);

	if (nAvatar <= 0)
	{
		static std::set<uint64_t> setRequested;
		if (setRequested.size() > 4096)
			setRequested.clear();
		if (setRequested.insert(nID).second)
			I::SteamFriends->RequestUserInformation(steamID, false);
		return;
	}

	uint32 nWidth = 0, nHeight = 0;
	if (!I::SteamUtils->GetImageSize(nAvatar, &nWidth, &nHeight))
		return;

	if (nWidth == 0 || nHeight == 0)
		return;

	const int nSize = static_cast<int>(4 * nWidth * nHeight * sizeof(uint8));
	uint8* pData = static_cast<uint8*>(malloc(nSize));
	
	if (!pData)
		return;

	if (I::SteamUtils->GetImageRGBA(nAvatar, pData, nSize))
	{
		const int nTextureID = I::MatSystemSurface->CreateNewTextureID(true);
		if (I::MatSystemSurface->IsTextureIDValid(nTextureID))
		{
			I::MatSystemSurface->DrawSetTextureRGBAEx(nTextureID, pData, nWidth, nHeight, IMAGE_FORMAT_RGBA8888);
			m_mapAvatars[nID] = nTextureID;

			I::MatSystemSurface->DrawSetColor(255, 255, 255, 255);
			I::MatSystemSurface->DrawSetTexture(nTextureID);
			I::MatSystemSurface->DrawTexturedRect(nX0, nY0, nX1, nY1);
		}
	}

	free(pData);
}

void CDraw::RenderLine(const Vec3& vStart, const Vec3& vEnd, Color_t tColor, bool bZBuffer)
{
	if (!tColor.a)
		return;

	RenderUtils::RenderLine(vStart, vEnd, tColor, bZBuffer);
}

void CDraw::RenderPath(const std::vector<Vec3>& vPath, Color_t tColor, bool bZBuffer, int iStyle, float flTime, int iSeparatorSpacing, float flSeparatorLength)
{
	if (!tColor.a || iStyle == G::PathStyle::Off || vPath.size() < 2)
		return;

	for (size_t i = 1; i < vPath.size(); i++)
	{
		if (flTime < 0.f && vPath.size() - i > static_cast<size_t>(-flTime))
			continue;

		switch (iStyle)
		{
		case G::PathStyle::Line:
		{
			RenderLine(vPath[i - 1], vPath[i], tColor, bZBuffer);
			break;
		}
		case G::PathStyle::Separators:
		{
			RenderLine(vPath[i - 1], vPath[i], tColor, bZBuffer);
			if (!(i % iSeparatorSpacing))
			{
				const Vec3& vStart = vPath[i - 1];
				const Vec3& vEnd = vPath[i];

				Vec3 vDir = (vEnd - vStart);
				vDir.z = 0.f;
				float flLen = vDir.Length();
				if (flLen > 0.01f)
				{
					vDir = vDir / flLen;
					// Rotate 90 degrees for perpendicular
					Vec3 vPerp = { -vDir.y * flSeparatorLength, vDir.x * flSeparatorLength, 0.f };
					RenderLine(vEnd, vEnd + vPerp, tColor, bZBuffer);
				}
			}
			break;
		}
		case G::PathStyle::Spaced:
		{
			if (!(i % 2))
				RenderLine(vPath[i - 1], vPath[i], tColor, bZBuffer);
			break;
		}
		case G::PathStyle::Arrows:
		{
			if (!(i % 3))
			{
				const Vec3& vStart = vPath[i - 1];
				const Vec3& vEnd = vPath[i];

				Vec3 vDelta = vEnd - vStart;
				if (vDelta.Length() > 0.01f)
				{
					Vec3 vAngles = Math::CalcAngle(vStart, vEnd);
					Vec3 vForward, vRight;
					Math::AngleVectors(vAngles, &vForward, &vRight, nullptr);
					RenderLine(vEnd, vEnd - vForward * 5.f + vRight * 5.f, tColor, bZBuffer);
					RenderLine(vEnd, vEnd - vForward * 5.f - vRight * 5.f, tColor, bZBuffer);
				}
			}
			break;
		}
		case G::PathStyle::Boxes:
		{
			RenderLine(vPath[i - 1], vPath[i], tColor, bZBuffer);
			if (!(i % iSeparatorSpacing))
				RenderWireframeBox(vPath[i], { -1.f, -1.f, -1.f }, { 1.f, 1.f, 1.f }, {}, tColor, bZBuffer);
			break;
		}
		}
	}
}

void CDraw::RenderBox(const Vec3& vOrigin, const Vec3& vMins, const Vec3& vMaxs, const Vec3& vAngles, Color_t tColor, bool bZBuffer)
{
	if (!tColor.a)
		return;

	QAngle angles = { vAngles.x, vAngles.y, vAngles.z };
	RenderUtils::RenderWireframeBox(vOrigin, angles, vMins, vMaxs, tColor, bZBuffer);
}

void CDraw::RenderWireframeBox(const Vec3& vOrigin, const Vec3& vMins, const Vec3& vMaxs, const Vec3& vAngles, Color_t tColor, bool bZBuffer)
{
	if (!tColor.a)
		return;

	QAngle angles = { vAngles.x, vAngles.y, vAngles.z };
	RenderUtils::RenderWireframeBox(vOrigin, angles, vMins, vMaxs, tColor, bZBuffer);
}

void CDraw::DrawStoredPaths()
{
	if (CFG::Misc_Clean_Screenshot && I::EngineClient->IsTakingScreenshot())
		return;

	for (const auto& tPath : G::PathStorage)
	{
		if (tPath.m_flTime >= 0.f && tPath.m_flTime < I::GlobalVars->curtime)
			continue;

			RenderPath(tPath.m_vPath, tPath.m_tColor, tPath.m_bZBuffer, tPath.m_iStyle, tPath.m_flTime);
	}

	for (const auto& tLine : G::LineStorage)
	{
		if (tLine.m_flTime < I::GlobalVars->curtime)
			continue;

		RenderLine(tLine.m_vStart, tLine.m_vEnd, tLine.m_tColor, tLine.m_bZBuffer);
	}

	for (const auto& tBox : G::BoxStorage)
	{
		if (tBox.m_flTime < I::GlobalVars->curtime)
			continue;

		if (tBox.m_tColorEdge.a)
			RenderWireframeBox(tBox.m_vOrigin, tBox.m_vMins, tBox.m_vMaxs, tBox.m_vAngles, tBox.m_tColorEdge, tBox.m_bZBuffer);
	}
}
void CDraw::DrawStoredBoxFills()
{
	if (CFG::Misc_Clean_Screenshot && I::EngineClient->IsTakingScreenshot())
		return;

	for (const auto& tBox : G::BoxStorage)
	{
		if (tBox.m_flTime < I::GlobalVars->curtime)
			continue;

		if (!tBox.m_tColorFace.a || tBox.m_bZBuffer)
			continue;

		{
			const Vec3 aCorners[8] = {
				tBox.m_vOrigin + Math::RotatePoint(tBox.m_vMins, {}, tBox.m_vAngles),
				tBox.m_vOrigin + Math::RotatePoint(Vec3(tBox.m_vMaxs.x, tBox.m_vMins.y, tBox.m_vMins.z), {}, tBox.m_vAngles),
				tBox.m_vOrigin + Math::RotatePoint(Vec3(tBox.m_vMaxs.x, tBox.m_vMaxs.y, tBox.m_vMins.z), {}, tBox.m_vAngles),
				tBox.m_vOrigin + Math::RotatePoint(Vec3(tBox.m_vMins.x, tBox.m_vMaxs.y, tBox.m_vMins.z), {}, tBox.m_vAngles),
				tBox.m_vOrigin + Math::RotatePoint(Vec3(tBox.m_vMins.x, tBox.m_vMins.y, tBox.m_vMaxs.z), {}, tBox.m_vAngles),
				tBox.m_vOrigin + Math::RotatePoint(Vec3(tBox.m_vMaxs.x, tBox.m_vMins.y, tBox.m_vMaxs.z), {}, tBox.m_vAngles),
				tBox.m_vOrigin + Math::RotatePoint(tBox.m_vMaxs, {}, tBox.m_vAngles),
				tBox.m_vOrigin + Math::RotatePoint(Vec3(tBox.m_vMins.x, tBox.m_vMaxs.y, tBox.m_vMaxs.z), {}, tBox.m_vAngles)
			};

			constexpr int aFaces[6][4] = {
				{ 0, 1, 2, 3 }, { 4, 5, 6, 7 },
				{ 0, 1, 5, 4 }, { 2, 3, 7, 6 },
				{ 0, 4, 7, 3 }, { 1, 2, 6, 5 }
			};

			Vec3 aScreens[8] = {};
			float aDepth[8] = {};
			const matrix3x4_t &w2s = m_WorldToProjection.As3x4();
			for (int c = 0; c < 8; c++)
			{
				aDepth[c] = w2s[3][0] * aCorners[c][0] + w2s[3][1] * aCorners[c][1] + w2s[3][2] * aCorners[c][2] + w2s[3][3];
				W2S(aCorners[c], aScreens[c]);
			}

			int aOrder[6] = { 0, 1, 2, 3, 4, 5 };
			std::sort(aOrder, aOrder + 6, [&](int a, int b)
			{
				float flA = 0.f, flB = 0.f;
				for (int k = 0; k < 4; k++) { flA += aDepth[aFaces[a][k]]; flB += aDepth[aFaces[b][k]]; }
				return flA > flB;
			});

			for (int f = 0; f < 6; f++)
			{
				const int* pFace = aFaces[aOrder[f]];
				bool bFaceOk = true;
				for (int k = 0; k < 4; k++)
				{
					if (aDepth[pFace[k]] <= 0.001f)
						bFaceOk = false;
				}
				if (!bFaceOk)
					continue;

				Vertex_t aVerts[4];
				for (int k = 0; k < 4; k++)
					aVerts[k] = Vertex_t(Vector2D(aScreens[pFace[k]].x, aScreens[pFace[k]].y));

				Polygon(4, aVerts, tBox.m_tColorFace);
			}
		}
	}
}
