#pragma once

#include "../../../SDK/SDK.h"
#include "../../../Utils/Config/Config.h"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

// What carrying a tag does. The behavior is a preset for the effect toggles
// below: the default tags keep the effects they always had, a new tag starts
// out as a plain label + color with everything off.
enum class ETagBehavior : int
{
	Normal = 0,		// label + color only
	Ignored,		// preset: steam friend treatment
	Follow,			// preset: NavBot follows this player
	Cheater,		// preset: aimbot priority, auto F1, cheater fake lag dodge
	RetardLegit		// preset: aimbot priority, auto F1, legit fake lag dodge
};

inline const char *TagBehaviorName(ETagBehavior eBehavior)
{
	switch (eBehavior)
	{
	case ETagBehavior::Ignored: return "Ignored";
	case ETagBehavior::Follow: return "Follow";
	case ETagBehavior::Cheater: return "Cheater";
	case ETagBehavior::RetardLegit: return "RetardLegit";
	default: return "Normal";
	}
}

inline ETagBehavior TagBehaviorFromString(const std::string &sName)
{
	std::string sLower = sName;
	std::transform(sLower.begin(), sLower.end(), sLower.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });

	if (sLower == "ignored") return ETagBehavior::Ignored;
	if (sLower == "follow") return ETagBehavior::Follow;
	if (sLower == "cheater") return ETagBehavior::Cheater;
	if (sLower == "retardlegit") return ETagBehavior::RetardLegit;
	return ETagBehavior::Normal;
}

// Every reaction a tag can trigger, each one its own switch. The behavior
// presets these; the tag settings page can flip any of them afterwards.
struct TagOptions_t
{
	bool Friend = false;	// counts as a steam friend everywhere
	bool NavFollow = false;	// NavBot follows while "Follow Tagged" is on
	bool Marked = false;	// aimbot priority: "Ignore Untagged" admits them, Auto Vaccinator counts them
	bool VoteF1 = false;	// votes targeting them are auto-yes'd (F1)
	bool VoteF2 = false;	// votes targeting them are auto-no'd (F2)
	int FakeLagDodge = 0;	// 0 off, 1 legit (wider box, 6-12 ticks), 2 cheater (19-24 ticks) on their sniper zoom
	bool Heal = true;		// auto heal may target them
};

// The effect toggles a behavior stands for
inline TagOptions_t TagPresetFor(ETagBehavior eBehavior)
{
	TagOptions_t opts{};

	switch (eBehavior)
	{
	case ETagBehavior::Ignored:		opts.Friend = true; opts.VoteF2 = true; break;
	case ETagBehavior::Follow:		opts.NavFollow = true; break;
	case ETagBehavior::Cheater:		opts.Marked = true; opts.VoteF1 = true; opts.FakeLagDodge = 2; break;
	case ETagBehavior::RetardLegit:	opts.Marked = true; opts.VoteF1 = true; opts.FakeLagDodge = 1; break;
	default: break;
	}

	return opts;
}

// One tag. Id is the stable key players.json and configs store, Name is what gets
// shown and can be renamed freely.
struct TagDef
{
	std::string Id{};
	std::string Name{};
	Color_t Color{ 255, 255, 255, 255 };
	int Priority = 0;								// higher wins when a player carries several tags
	ETagBehavior Behavior = ETagBehavior::Normal;
	TagOptions_t Options{};							// which reactions carrying this tag triggers
};

// Behaviour bits for every tag a player carries, precomputed so per-frame users
// only have to AND. The reaction bits come from the tag options, not the behavior.
enum ETagFlags : uint32_t
{
	TAG_NONE = 0,
	TAG_ANY = 1 << 0,			// at least one tag
	TAG_NON_FOLLOW = 1 << 1,	// a tag other than a pure "follow" one (the ESP "tagged" tests)
	TAG_IGNORED = 1 << 2,		// treated like a steam friend (Friend)
	TAG_FOLLOW = 1 << 3,		// NavBot follows (NavFollow)
	TAG_CHEATER = 1 << 4,		// cheater threat level (FakeLagDodge = 2)
	TAG_RETARDLEGIT = 1 << 5,	// legit threat level (FakeLagDodge = 1)
	TAG_PRIORITY = 1 << 6,		// aimbot priority (Marked)
	TAG_VOTEYES = 1 << 7,		// auto vote-yes on votes targeting them
	TAG_VOTENO = 1 << 8,		// auto vote-no on votes targeting them
	TAG_NOHEAL = 1 << 9			// auto heal must not target them
};

// All tags one player carries
struct PlayerTags
{
	uint64_t Mask = 0;		// one bit per slot in the tag list
	uint32_t Flags = TAG_NONE;
	int Dodge = 0;			// highest fake lag dodge level carried: 0 none, 1 legit, 2 cheater

	bool Has(int nSlot) const
	{
		return nSlot >= 0 && nSlot < 64 && (Mask & (1ull << nSlot));
	}
};

struct PlayerStats
{
	int Encounters{};       // How many times you've seen this player
	int Kills{};            // How many times you killed this player
	int Deaths{};           // How many times this player killed you
	int64_t LastSeen{};     // Timestamp of the PREVIOUS encounter (before the most recent)
	int64_t MostRecent{};   // Timestamp of the most recent encounter (saved, becomes LastSeen next time)
	int64_t FirstSeen{};    // Timestamp of first ever encounter
};

class CPlayers
{
public:
	static constexpr size_t MAX_TAGS = 64;		// one bit each in PlayerTags::Mask

private:
	struct PlayerEntry
	{
		std::vector<std::string> Ids;	// tag ids - the source of truth, and what players.json stores
		PlayerTags Cached;				// slots + behaviour bits, rebuilt whenever the tag list changes
	};

	std::vector<TagDef> m_vTags{};				// slot = index, only add/remove shift them
	std::vector<int> m_vTagOrder{};				// slots sorted by priority, highest first
	std::unordered_map<std::string, PlayerEntry> m_Players{};
	std::unordered_map<uint64_t, PlayerStats> m_PlayerStats; // Keyed by Steam64 ID
	std::set<uint64_t> m_CurrentSessionPlayers; // Players seen this session (to track LastSeen properly)
	std::filesystem::path m_LogPath;
	std::filesystem::path m_StatsPath;

	PlayerTags Build(const std::vector<std::string> &vecIds) const;
	uint32_t FlagsFor(uint64_t uMask) const;
	void SortTags();
	void RebuildAll();
	void SyncLegacyColors() const;
	void LoadEntries(const nlohmann::json &j);
	void SavePlayer(const std::string &sGuid, const PlayerEntry &player);
	void SaveAll();
	void SetPlayerTag(const std::string &sGuid, const std::string &sId, bool bOn);
	std::string MakeUniqueId() const;

	// Deferred save system
	bool m_bStatsDirty = false;
	std::chrono::steady_clock::time_point m_flLastStatsChange;

public:
	CPlayers();

	void Parse();
	void ParseStats();
	void SaveStats();
	void ShutdownStatsWriter();
	void MarkStatsDirty();
	void CheckDeferredSave(); // Call this every frame
	void ImportLegacyPlayers(); // Import players.json from old seonwdde folder

	// --- tag list (slots stay valid until a tag is added or removed) ---
	const std::vector<TagDef> &GetTags() const { return m_vTags; }
	TagDef *GetTag(int nSlot) { return nSlot >= 0 && nSlot < GetTagCount() ? &m_vTags[static_cast<size_t>(nSlot)] : nullptr; }
	int GetTagCount() const { return static_cast<int>(m_vTags.size()); }
	int FindTag(const std::string &sId) const;
	int AddTag(const std::string &sName, const Color_t &clr, ETagBehavior eBehavior); // returns the new slot, -1 when full
	bool RemoveTag(int nSlot);
	void RenameTag(int nSlot, const std::string &sName);
	void SetTagColor(int nSlot, const Color_t &clr);
	void SetTagPriority(int nSlot, int nPriority);
	void SetTagBehavior(int nSlot, ETagBehavior eBehavior);
	int RestoreDefaultTags(); // re-adds every default tag that was deleted, returns how many
	// rebuilds the cached behaviour bits after a tag's options were edited in place
	void RefreshAll() { RebuildAll(); }

	// --- config ---
	nlohmann::json SaveTags() const;
	void LoadTags(const nlohmann::json &jConfig);

	// --- players ---
	// nullptr for yourself, bots and untagged players; players carry their tags
	// highest priority first
	const PlayerTags *GetInfo(int entindex) const;
	const PlayerTags *GetInfoGUID(const std::string &sGuid) const;
	bool HasBehavior(int entindex, uint32_t uFlags) const;
	void ToggleTag(int entindex, int nSlot);
	void ClearAllFollowPlayer();
	int GetVotekickerTag() const; // slot of the tag votekickers get, -1 when it no longer exists

	const TagDef *GetTopTag(const PlayerTags &tTags) const;

	template <typename Fn>
	void ForEachTag(const PlayerTags &tTags, Fn &&fn) const
	{
		for (const int nSlot : m_vTagOrder)
		{
			if (tTags.Has(nSlot))
				fn(m_vTags[static_cast<size_t>(nSlot)]);
		}
	}

	// Stats tracking
	void RecordEncounter(uint64_t steamID64);
	void RecordKill(uint64_t steamID64);
	void RecordDeath(uint64_t steamID64);
	bool GetStats(uint64_t steamID64, PlayerStats& out);
	void ClearCurrentSession(); // Call when disconnecting from server
};

MAKE_SINGLETON_SCOPED(CPlayers, Players, F);

// The tag list lives in every config under "Tags"
namespace TagsConfig
{
	inline nlohmann::json Save()
	{
		return F::Players->SaveTags();
	}

	inline void Load(const nlohmann::json &jConfig)
	{
		F::Players->LoadTags(jConfig);
	}
}

CFG_JSON_BLOCK(Tags, TagsConfig::Save, TagsConfig::Load);
