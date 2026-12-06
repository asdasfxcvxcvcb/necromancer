#include "Players.h"

#include "../CFG.h"

#include <thread>
#include <mutex>
#include <condition_variable>
#include <vector>
#include <utility>
#include <algorithm>
#include <fstream>

static std::mutex s_StatsWriteMutex;
static std::condition_variable s_StatsWriteCV;
static bool s_bStatsWriteQuit = false;
static bool s_bStatsWritePending = false;
static std::filesystem::path s_StatsWritePath;
static std::vector<std::pair<uint64_t, PlayerStats>> s_StatsSnapshot;
static std::thread s_StatsWriteThread;

static void StatsWriteWorker()
{
	while (true)
	{
		std::filesystem::path path;
		std::vector<std::pair<uint64_t, PlayerStats>> snapshot;

		{
			std::unique_lock<std::mutex> lock(s_StatsWriteMutex);
			s_StatsWriteCV.wait(lock, [] { return s_bStatsWritePending || s_bStatsWriteQuit; });

			if (!s_bStatsWritePending)
				return;

			path = std::move(s_StatsWritePath);
			snapshot = std::move(s_StatsSnapshot);
			s_bStatsWritePending = false;
		}

		nlohmann::json j;
		for (const auto& [steamID64, stats] : snapshot)
		{
			std::string key = std::to_string(steamID64);
			j[key]["encounters"] = stats.Encounters;
			j[key]["kills"] = stats.Kills;
			j[key]["deaths"] = stats.Deaths;
			j[key]["last_seen"] = stats.LastSeen;
			j[key]["most_recent"] = stats.MostRecent;
			j[key]["first_seen"] = stats.FirstSeen;
		}

		std::ofstream file(path, std::ios::binary | std::ios::trunc);
		if (file.is_open())
		{
			const std::string data = j.dump(4);
			file.write(data.data(), static_cast<std::streamsize>(data.size()));
		}
	}
}

namespace
{
	struct DefaultTag_t
	{
		const char *pszId;
		const char *pszName;
		Color_t Color;
		int nPriority;
		ETagBehavior Behavior;
	};

	// The ids are the field names old players.json files and configs were written
	// with, so they must never change - only the names are free to edit
	const DefaultTag_t s_arrDefaultTags[] =
	{
		{ "ignored",      "Ignored",       { 38, 222, 129, 255 }, 20, ETagBehavior::Ignored },
		{ "cheater",      "Cheater",       { 248, 253, 8, 255 },  70, ETagBehavior::Cheater },
		{ "retardlegit",  "Retard Legit",  { 253, 3, 11, 255 },   40, ETagBehavior::RetardLegit },
		{ "targeted",     "Targeted",      { 255, 100, 0, 255 },  60, ETagBehavior::Cheater },
		{ "streamer",     "Streamer",      { 138, 43, 226, 255 }, 30, ETagBehavior::RetardLegit },
		{ "nigger",       "Nigger",        { 139, 69, 19, 255 },  50, ETagBehavior::Cheater },
		{ "followplayer", "Follow Player", { 0, 255, 255, 255 },  10, ETagBehavior::Follow },
	};

	// where the tag colors lived before tags were editable - configs saved by
	// older builds only have these
	struct LegacyColor_t
	{
		const char *pszVar;
		const char *pszId;
	};

	const LegacyColor_t s_arrLegacyColors[] =
	{
		{ "Color_Cheater", "cheater" },
		{ "Color_RetardLegit", "retardlegit" },
		{ "Color_Targeted", "targeted" },
		{ "Color_Streamer", "streamer" },
		{ "Color_Nigger", "nigger" },
		{ "Color_FollowPlayer", "followplayer" },
		{ "Color_Friend", "ignored" },
	};

	std::string JsonString(const nlohmann::json &node, const char *pszKey, const std::string &sDefault)
	{
		const auto it = node.find(pszKey);
		if (it == node.end() || !it->is_string())
			return sDefault;
		return it->get<std::string>();
	}

	int JsonInt(const nlohmann::json &node, const char *pszKey, int nDefault)
	{
		const auto it = node.find(pszKey);
		if (it == node.end() || !it->is_number_integer())
			return nDefault;
		return it->get<int>();
	}

	bool JsonColor(const nlohmann::json &node, Color_t &clr)
	{
		if (!node.is_array() || node.size() < 4)
			return false;

		int nChannels[4] = {};
		for (int i = 0; i < 4; i++)
		{
			if (!node[static_cast<size_t>(i)].is_number())
				return false;
			nChannels[i] = std::clamp(node[static_cast<size_t>(i)].get<int>(), 0, 255);
		}

		clr = Color_t{ static_cast<unsigned char>(nChannels[0]), static_cast<unsigned char>(nChannels[1]),
			static_cast<unsigned char>(nChannels[2]), static_cast<unsigned char>(nChannels[3]) };
		return true;
	}

	bool JsonColor(const nlohmann::json &node, const char *pszKey, Color_t &clr)
	{
		const auto it = node.find(pszKey);
		return it != node.end() && JsonColor(*it, clr);
	}

	std::string CleanTagName(const std::string &sName)
	{
		std::string sClean;
		sClean.reserve(sName.size());
		for (const char ch : sName)
		{
			const unsigned char uc = static_cast<unsigned char>(ch);
			if (uc >= 0x20 && uc != 0x7F)
				sClean += ch;
		}

		// trim
		const size_t nFirst = sClean.find_first_not_of(" \t");
		if (nFirst == std::string::npos)
			return {};
		const size_t nLast = sClean.find_last_not_of(" \t");
		sClean = sClean.substr(nFirst, nLast - nFirst + 1);

		if (sClean.size() > 48)
		{
			sClean.resize(48);

			// don't cut a multi-byte character in half
			while (!sClean.empty() && (static_cast<unsigned char>(sClean.back()) & 0xC0) == 0x80)
				sClean.pop_back();
			if (!sClean.empty() && (static_cast<unsigned char>(sClean.back()) & 0x80))
				sClean.pop_back();
		}

		return sClean;
	}
}

CPlayers::CPlayers()
{
	for (const auto &t : s_arrDefaultTags)
	{
		TagDef tag{};
		tag.Id = t.pszId;
		tag.Name = t.pszName;
		tag.Color = t.Color;
		tag.Priority = t.nPriority;
		tag.Behavior = t.Behavior;
		tag.Options = TagPresetFor(t.Behavior);
		m_vTags.push_back(std::move(tag));
	}

	SortTags();
}

// === tag list ===

void CPlayers::SortTags()
{
	m_vTagOrder.resize(m_vTags.size());
	for (size_t i = 0; i < m_vTags.size(); i++)
		m_vTagOrder[i] = static_cast<int>(i);

	// ties keep list order
	std::stable_sort(m_vTagOrder.begin(), m_vTagOrder.end(), [this](const int a, const int b)
	{
		return m_vTags[static_cast<size_t>(a)].Priority > m_vTags[static_cast<size_t>(b)].Priority;
	});
}

void CPlayers::RebuildAll()
{
	SortTags();

	for (auto &pair : m_Players)
		pair.second.Cached = Build(pair.second.Ids);
}

uint32_t CPlayers::FlagsFor(uint64_t uMask) const
{
	uint32_t uFlags = TAG_NONE;

	for (size_t i = 0; i < m_vTags.size(); i++)
	{
		if (!(uMask & (1ull << i)))
			continue;

		const TagDef &tag = m_vTags[i];
		uFlags |= TAG_ANY;

		// the ESP "tagged" tests count every tag that is not a pure follow one
		if (tag.Behavior != ETagBehavior::Follow)
			uFlags |= TAG_NON_FOLLOW;

		// the effect toggles own the reaction bits - the behavior only presets them
		if (tag.Options.Friend)				uFlags |= TAG_IGNORED;
		if (tag.Options.NavFollow)			uFlags |= TAG_FOLLOW;
		if (tag.Options.Marked)				uFlags |= TAG_PRIORITY;
		if (tag.Options.VoteF1)				uFlags |= TAG_VOTEYES;
		if (tag.Options.VoteF2)				uFlags |= TAG_VOTENO;
		if (!tag.Options.Heal)				uFlags |= TAG_NOHEAL;
		if (tag.Options.FakeLagDodge == 2)	uFlags |= TAG_CHEATER;
		if (tag.Options.FakeLagDodge == 1)	uFlags |= TAG_RETARDLEGIT;
	}

	return uFlags;
}

PlayerTags CPlayers::Build(const std::vector<std::string> &vecIds) const
{
	PlayerTags tags{};

	for (const auto &sId : vecIds)
	{
		const int nSlot = FindTag(sId);
		if (nSlot >= 0)
		{
			tags.Mask |= 1ull << nSlot;
			tags.Dodge = (std::max)(tags.Dodge, m_vTags[static_cast<size_t>(nSlot)].Options.FakeLagDodge);
		}
	}

	tags.Flags = FlagsFor(tags.Mask);
	return tags;
}

int CPlayers::FindTag(const std::string &sId) const
{
	for (size_t i = 0; i < m_vTags.size(); i++)
	{
		if (m_vTags[i].Id == sId)
			return static_cast<int>(i);
	}

	return -1;
}

std::string CPlayers::MakeUniqueId() const
{
	// ids stick around in players.json after a tag is deleted, so never hand a
	// new tag an id anybody still remembers
	std::set<std::string> setUsed;
	for (const auto &tag : m_vTags)
		setUsed.insert(tag.Id);
	for (const auto &pair : m_Players)
	{
		for (const auto &sId : pair.second.Ids)
			setUsed.insert(sId);
	}

	for (int n = 1; ; n++)
	{
		std::string sId = "tag" + std::to_string(n);
		if (setUsed.find(sId) == setUsed.end())
			return sId;
	}
}

int CPlayers::AddTag(const std::string &sName, const Color_t &clr, ETagBehavior eBehavior)
{
	if (m_vTags.size() >= MAX_TAGS)
		return -1;

	TagDef tag{};
	tag.Id = MakeUniqueId();
	tag.Name = CleanTagName(sName.empty() ? std::string("New Tag") : sName);
	if (tag.Name.empty())
		tag.Name = "New Tag";
	tag.Color = clr;
	tag.Behavior = eBehavior;
	tag.Options = TagPresetFor(eBehavior);

	// new tags start at the bottom of the priority order
	int nLowest = 0;
	for (const auto &existing : m_vTags)
		nLowest = (std::min)(nLowest, existing.Priority);
	tag.Priority = (std::max)(-990, nLowest - 10);

	m_vTags.push_back(std::move(tag));
	SortTags();
	return GetTagCount() - 1;
}

bool CPlayers::RemoveTag(int nSlot)
{
	if (nSlot < 0 || nSlot >= GetTagCount())
		return false;

	m_vTags.erase(m_vTags.begin() + nSlot);

	// everyone after it moves down a slot
	RebuildAll();
	return true;
}

void CPlayers::RenameTag(int nSlot, const std::string &sName)
{
	if (nSlot < 0 || nSlot >= GetTagCount())
		return;

	const std::string sClean = CleanTagName(sName);
	if (!sClean.empty())
		m_vTags[static_cast<size_t>(nSlot)].Name = sClean;
}

void CPlayers::SetTagColor(int nSlot, const Color_t &clr)
{
	if (nSlot < 0 || nSlot >= GetTagCount())
		return;

	m_vTags[static_cast<size_t>(nSlot)].Color = clr;
	SyncLegacyColors();
}

void CPlayers::SyncLegacyColors() const
{
	// Color_Cheater doubles as the menu's generic warning color and used to be
	// edited through the cheater tag's picker, so keep it following the tag
	const int nSlot = FindTag("cheater");
	if (nSlot >= 0)
		CFG::Color_Cheater = m_vTags[static_cast<size_t>(nSlot)].Color;
}

void CPlayers::SetTagPriority(int nSlot, int nPriority)
{
	if (nSlot < 0 || nSlot >= GetTagCount())
		return;

	m_vTags[static_cast<size_t>(nSlot)].Priority = std::clamp(nPriority, -999, 999);
	SortTags();
}

void CPlayers::SetTagBehavior(int nSlot, ETagBehavior eBehavior)
{
	if (nSlot < 0 || nSlot >= GetTagCount())
		return;

	TagDef &tag = m_vTags[static_cast<size_t>(nSlot)];
	tag.Behavior = eBehavior;
	// the dropdown is a preset - picking one resets the effect toggles, which stay editable after
	tag.Options = TagPresetFor(eBehavior);
	RebuildAll();
}

int CPlayers::RestoreDefaultTags()
{
	int nRestored = 0;

	for (const auto &t : s_arrDefaultTags)
	{
		if (m_vTags.size() >= MAX_TAGS)
			break;

		if (FindTag(t.pszId) >= 0)
			continue;

		TagDef tag{};
		tag.Id = t.pszId;
		tag.Name = t.pszName;
		tag.Color = t.Color;
		tag.Priority = t.nPriority;
		tag.Behavior = t.Behavior;
		tag.Options = TagPresetFor(t.Behavior);
		m_vTags.push_back(std::move(tag));
		nRestored++;
	}

	SortTags();
	return nRestored;
}

const TagDef *CPlayers::GetTopTag(const PlayerTags &tTags) const
{
	for (const int nSlot : m_vTagOrder)
	{
		if (tTags.Has(nSlot))
			return &m_vTags[static_cast<size_t>(nSlot)];
	}

	return nullptr;
}

int CPlayers::GetVotekickerTag() const
{
	return FindTag(CFG::Players_Votekicker_Tag);
}

// === config ===

nlohmann::json CPlayers::SaveTags() const
{
	nlohmann::json arr = nlohmann::json::array();

	for (const auto &tag : m_vTags)
	{
		nlohmann::json node = nlohmann::json::object();
		node["id"] = tag.Id;
		node["name"] = tag.Name;
		node["color"] = { tag.Color.r, tag.Color.g, tag.Color.b, tag.Color.a };
		node["priority"] = tag.Priority;
		node["behavior"] = TagBehaviorName(tag.Behavior);
		node["options"] = {
			{ "friend", tag.Options.Friend },
			{ "follow", tag.Options.NavFollow },
			{ "marked", tag.Options.Marked },
			{ "vote_f1", tag.Options.VoteF1 },
			{ "vote_f2", tag.Options.VoteF2 },
			{ "fakelag", tag.Options.FakeLagDodge },
			{ "heal", tag.Options.Heal },
		};
		arr.push_back(std::move(node));
	}

	return arr;
}

void CPlayers::LoadTags(const nlohmann::json &jConfig)
{
	if (!jConfig.is_object())
		return;

	try
	{
		const auto itTags = jConfig.find("Tags");
		if (itTags != jConfig.end() && itTags->is_array())
		{
			std::vector<TagDef> vecTags{};

			for (const auto &node : *itTags)
			{
				if (vecTags.size() >= MAX_TAGS || !node.is_object())
					continue;

				TagDef tag{};
				tag.Id = JsonString(node, "id", "");
				if (tag.Id.empty())
					continue;

				bool bDuplicate = false;
				for (const auto &existing : vecTags)
				{
					if (existing.Id == tag.Id)
						bDuplicate = true;
				}
				if (bDuplicate)
					continue;

				tag.Name = JsonString(node, "name", tag.Id);
				Color_t clr{};
				if (JsonColor(node, "color", clr))
					tag.Color = clr;
				tag.Priority = std::clamp(JsonInt(node, "priority", 0), -999, 999);
				tag.Behavior = TagBehaviorFromString(JsonString(node, "behavior", "Normal"));

				// configs saved before the toggles existed ran on the behavior's
				// hardcoded effects - those are exactly the preset
				tag.Options = TagPresetFor(tag.Behavior);
				if (const auto itOpts = node.find("options"); itOpts != node.end() && itOpts->is_object())
				{
					const auto &jOpts = *itOpts;
					const auto ReadBool = [&jOpts](const char *pszKey, bool &bOut)
					{
						const auto it = jOpts.find(pszKey);
						if (it != jOpts.end() && it->is_boolean())
							bOut = it->get<bool>();
					};

					ReadBool("friend", tag.Options.Friend);
					ReadBool("follow", tag.Options.NavFollow);
					ReadBool("marked", tag.Options.Marked);
					ReadBool("vote_f1", tag.Options.VoteF1);
					ReadBool("vote_f2", tag.Options.VoteF2);
					ReadBool("heal", tag.Options.Heal);
					tag.Options.FakeLagDodge = (std::clamp)(JsonInt(jOpts, "fakelag", tag.Options.FakeLagDodge), 0, 2);
				}
				vecTags.push_back(std::move(tag));
			}

			// an empty list is a user deleting every tag, a list nothing parses
			// out of is a broken config
			if (!vecTags.empty() || itTags->empty())
				m_vTags = std::move(vecTags);
		}
		else
		{
			// config predates editable tags: the tag colors it knows are the truth
			for (const auto &legacy : s_arrLegacyColors)
			{
				const auto it = jConfig.find(legacy.pszVar);
				if (it == jConfig.end())
					continue;

				Color_t clr{};
				const int nSlot = FindTag(legacy.pszId);
				if (nSlot >= 0 && JsonColor(*it, clr))
					m_vTags[static_cast<size_t>(nSlot)].Color = clr;
			}
		}
	}
	catch (...)
	{
		// malformed section - keep what we have
	}

	RebuildAll();
	SyncLegacyColors();
}

// === players.json ===

void CPlayers::LoadEntries(const nlohmann::json &j)
{
	for (const auto &item : j.items())
	{
		if (!item.value().is_object())
			continue;

		std::vector<std::string> vecIds{};
		const auto &entry = item.value();

		if (entry.contains("tags") && entry["tags"].is_array())
		{
			for (const auto &tag : entry["tags"])
			{
				if (tag.is_string())
					vecIds.push_back(tag.get<std::string>());
			}
		}
		else
		{
			// old format: one bool per default tag, the field name is the tag id
			for (const auto &field : entry.items())
			{
				if (field.value().is_boolean() && field.value().get<bool>())
					vecIds.push_back(field.key());
			}
		}

		if (vecIds.empty())
			continue;

		PlayerEntry player{};
		player.Ids = std::move(vecIds);
		player.Cached = Build(player.Ids);
		m_Players[item.key()] = std::move(player);
	}
}

void CPlayers::Parse()
{
	// Init player data file path
	if (m_LogPath.empty())
	{
		m_LogPath = U::Storage->GetWorkFolder() / "players.json";

		if (!exists(m_LogPath))
		{
			std::ofstream file(m_LogPath, std::ios::app);

			if (!file.is_open())
			{
				return;
			}

			file.close();
		}
	}

	if (!m_Players.empty())
	{
		return;
	}

	// Open the file
	std::ifstream logFile(m_LogPath);
	if (!logFile.is_open() || logFile.peek() == std::ifstream::traits_type::eof())
	{
		return;
	}

	// Load all players, old bool-per-tag files included
	try
	{
		nlohmann::json j = nlohmann::json::parse(logFile);
		LoadEntries(j);
	}
	catch (...)
	{
		// Failed to parse, ignore
	}
}

void CPlayers::SavePlayer(const std::string &sGuid, const PlayerEntry &player)
{
	nlohmann::json j = nlohmann::json::object();
	{
		// rewrite only this player so nothing else in the file is touched
		std::ifstream readFile(m_LogPath);
		if (readFile.is_open() && readFile.peek() != std::ifstream::traits_type::eof())
		{
			try
			{
				readFile >> j;
			}
			catch (...)
			{
				// unreadable file - don't write over it
				return;
			}
		}
	}

	if (!j.is_object())
		j = nlohmann::json::object();

	if (player.Ids.empty())
		j.erase(sGuid);
	else
		j[sGuid] = { { "tags", player.Ids } };

	std::ofstream outFile(m_LogPath);
	if (!outFile.is_open())
		return;

	outFile << std::setw(4) << j;
	outFile.close();
}

void CPlayers::SaveAll()
{
	nlohmann::json j = nlohmann::json::object();

	for (const auto &pair : m_Players)
	{
		if (pair.second.Ids.empty())
			continue;

		j[pair.first] = { { "tags", pair.second.Ids } };
	}

	std::ofstream outFile(m_LogPath);
	if (!outFile.is_open())
		return;

	outFile << std::setw(4) << j;
	outFile.close();
}

// === stats ===

void CPlayers::ParseStats()
{
	// Init stats file path
	if (m_StatsPath.empty())
	{
		m_StatsPath = U::Storage->GetWorkFolder() / "player_stats.json";

		if (!exists(m_StatsPath))
		{
			std::ofstream file(m_StatsPath, std::ios::app);
			if (file.is_open())
				file.close();
			return;
		}
	}

	if (!m_PlayerStats.empty())
		return;

	// Open the file
	std::ifstream statsFile(m_StatsPath);
	if (!statsFile.is_open() || statsFile.peek() == std::ifstream::traits_type::eof())
		return;

	try
	{
		nlohmann::json j = nlohmann::json::parse(statsFile);
		for (const auto &item : j.items())
		{
			uint64_t steamID64 = std::stoull(item.key());
			auto& entry = j[item.key()];

			m_PlayerStats[steamID64] = {
				entry.value("encounters", 0),
				entry.value("kills", 0),
				entry.value("deaths", 0),
				entry.value("last_seen", 0LL),
				entry.value("most_recent", 0LL),
				entry.value("first_seen", 0LL)
			};
		}
	}
	catch (...) {}
}

void CPlayers::SaveStats()
{
	if (m_StatsPath.empty())
		m_StatsPath = U::Storage->GetWorkFolder() / "player_stats.json";

	std::vector<std::pair<uint64_t, PlayerStats>> snapshot;
	snapshot.reserve(m_PlayerStats.size());
	for (const auto& [steamID64, stats] : m_PlayerStats)
		snapshot.emplace_back(steamID64, stats);

	{
		std::lock_guard<std::mutex> lock(s_StatsWriteMutex);
		s_StatsWritePath = m_StatsPath;
		s_StatsSnapshot = std::move(snapshot);
		s_bStatsWritePending = true;
	}

	if (!s_bStatsWriteQuit && !s_StatsWriteThread.joinable())
		s_StatsWriteThread = std::thread(StatsWriteWorker);

	s_StatsWriteCV.notify_one();

	m_bStatsDirty = false;
}

void CPlayers::MarkStatsDirty()
{
	m_bStatsDirty = true;
	m_flLastStatsChange = std::chrono::steady_clock::now();
}

void CPlayers::CheckDeferredSave()
{
	if (!m_bStatsDirty)
		return;
	
	// Save after 2 seconds of no changes
	auto now = std::chrono::steady_clock::now();
	auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_flLastStatsChange).count();
	
	if (elapsed >= 2000) // 2 seconds
	{
		SaveStats();
	}
}

void CPlayers::ShutdownStatsWriter()
{
	if (!s_StatsWriteThread.joinable())
		return;

	{
		std::lock_guard<std::mutex> lock(s_StatsWriteMutex);
		s_bStatsWriteQuit = true;
	}

	s_StatsWriteCV.notify_one();
	s_StatsWriteThread.join();
}

void CPlayers::RecordEncounter(uint64_t steamID64)
{
	ParseStats(); // Ensure stats are loaded
	
	// Check if we've already seen this player this session
	if (m_CurrentSessionPlayers.count(steamID64) > 0)
		return; // Already recorded this session
	
	m_CurrentSessionPlayers.insert(steamID64);
	
	auto& stats = m_PlayerStats[steamID64];
	
	// Get current time
	int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
		std::chrono::system_clock::now().time_since_epoch()).count();
	
	// If this is the first encounter ever, set FirstSeen
	if (stats.FirstSeen == 0)
		stats.FirstSeen = now;
	
	stats.Encounters++;
	
	// Move MostRecent to LastSeen (the previous encounter becomes "last seen")
	// Then set MostRecent to now
	stats.LastSeen = stats.MostRecent;
	stats.MostRecent = now;
	
	MarkStatsDirty();
}

void CPlayers::RecordKill(uint64_t steamID64)
{
	ParseStats(); // Ensure stats are loaded
	
	auto& stats = m_PlayerStats[steamID64];
	stats.Kills++;
	// Don't update LastSeen on kills - only on encounters
	
	MarkStatsDirty();
}

void CPlayers::RecordDeath(uint64_t steamID64)
{
	ParseStats(); // Ensure stats are loaded
	
	auto& stats = m_PlayerStats[steamID64];
	stats.Deaths++;
	// Don't update LastSeen on deaths - only on encounters
	
	MarkStatsDirty();
}

bool CPlayers::GetStats(uint64_t steamID64, PlayerStats& out)
{
	ParseStats(); // Ensure stats are loaded
	
	auto it = m_PlayerStats.find(steamID64);
	if (it != m_PlayerStats.end())
	{
		out = it->second;
		return true;
	}
	return false;
}

void CPlayers::ClearCurrentSession()
{
	m_CurrentSessionPlayers.clear();
}

// === player tags ===

const PlayerTags *CPlayers::GetInfo(int entindex) const
{
	if (entindex <= 0 || entindex == I::EngineClient->GetLocalPlayer())
	{
		return nullptr;
	}

	player_info_t playerInfo{};
	if (!I::EngineClient->GetPlayerInfo(entindex, &playerInfo) || playerInfo.fakeplayer)
	{
		return nullptr;
	}

	return GetInfoGUID(playerInfo.guid);
}

const PlayerTags *CPlayers::GetInfoGUID(const std::string &sGuid) const
{
	const auto it = m_Players.find(sGuid);
	if (it == m_Players.end() || !it->second.Cached.Mask)
		return nullptr;

	return &it->second.Cached;
}

bool CPlayers::HasBehavior(int entindex, uint32_t uFlags) const
{
	const PlayerTags *pTags = GetInfo(entindex);
	return pTags && (pTags->Flags & uFlags);
}

void CPlayers::SetPlayerTag(const std::string &sGuid, const std::string &sId, bool bOn)
{
	PlayerEntry &player = m_Players[sGuid];

	const auto it = std::find(player.Ids.begin(), player.Ids.end(), sId);
	if (bOn)
	{
		if (it == player.Ids.end())
			player.Ids.push_back(sId);
	}
	else if (it != player.Ids.end())
	{
		player.Ids.erase(it);
	}

	player.Cached = Build(player.Ids);
	SavePlayer(sGuid, player);

	// entries without tags don't exist
	if (player.Ids.empty())
		m_Players.erase(sGuid);
}

void CPlayers::ToggleTag(int entindex, int nSlot)
{
	if (entindex <= 0 || nSlot < 0 || nSlot >= GetTagCount())
		return;

	if (entindex == I::EngineClient->GetLocalPlayer())
		return;

	player_info_t playerInfo{};
	if (!I::EngineClient->GetPlayerInfo(entindex, &playerInfo) || playerInfo.fakeplayer)
		return;

	const std::string sGuid = playerInfo.guid;
	const PlayerTags *pTags = GetInfoGUID(sGuid);
	const bool bHas = pTags && pTags->Has(nSlot);

	SetPlayerTag(sGuid, m_vTags[static_cast<size_t>(nSlot)].Id, !bHas);
}

void CPlayers::ClearAllFollowPlayer()
{
	Parse();

	// strip every tag that makes NavBot follow from every player, in memory and on disk
	std::vector<int> vecFollow;
	for (size_t i = 0; i < m_vTags.size(); i++)
	{
		if (m_vTags[i].Options.NavFollow)
			vecFollow.push_back(static_cast<int>(i));
	}

	for (auto &pair : m_Players)
	{
		PlayerEntry &player = pair.second;

		for (const int nSlot : vecFollow)
		{
			const std::string &sId = m_vTags[static_cast<size_t>(nSlot)].Id;
			player.Ids.erase(std::remove(player.Ids.begin(), player.Ids.end(), sId), player.Ids.end());
		}

		player.Cached = Build(player.Ids);
	}

	// remove entries that have no tags left
	for (auto it = m_Players.begin(); it != m_Players.end();)
	{
		if (it->second.Ids.empty())
			it = m_Players.erase(it);
		else
			++it;
	}

	SaveAll();
}

void CPlayers::ImportLegacyPlayers()
{
	try
	{
		Parse();

		// Check if we already have players (don't overwrite)
		if (!m_Players.empty())
			return;

		// Check if legacy seonwdde players.json exists
		const auto legacyPath = std::filesystem::current_path() / "SEOwnedDE" / "players.json";

		if (!std::filesystem::exists(legacyPath))
			return;

		// Load legacy players
		std::ifstream legacyFile(legacyPath);
		if (!legacyFile.is_open() || legacyFile.peek() == std::ifstream::traits_type::eof())
			return;

		nlohmann::json legacyJson = nlohmann::json::parse(legacyFile);
		legacyFile.close();

		LoadEntries(legacyJson);

		// Save to new location
		SaveAll();
	}
	catch (...)
	{
		// Failed to parse legacy file, ignore
	}
}
