#include "AutoQueue.h"

#include "../CFG.h"
#include "../Menu/Menu.h"
#include "../NavBot/NavEngine/NavEngine.h"

#include <algorithm>
#include <cctype>
#include <format>

namespace
{
	// Auto Queue's loop: the GC round-trip to register a queue isn't instant, so
	// the request is throttled, and the criteria are re-loaded in case the party
	// client had no data the first time round
	constexpr float CRITERIA_INTERVAL = 5.0f;
	constexpr float REQUEST_INTERVAL = 1.0f;

	// The game drops a queue request unless its own request latch for the match
	// group is clear, and only the GC's expected reply clears that latch. A
	// request the GC answered some other way leaves it set for good - and the
	// game counts a set latch as being in queue, so every later request, ours or
	// the game UI's own, returns without being sent. A request still pending after
	// this long with the GC session up is treated as stuck: the latch is cleared by
	// hand and the queue list rebuilt from the GC's view. Every clear starts
	// another request, so the wait doubles per clear in a row up to
	// PENDING_TIMEOUT_MAX, and then settles at PENDING_RETRY_TIME for as long as
	// the latch keeps coming back stuck. Time without a GC session is left out of
	// those - the game's job waits it out by itself - but counts toward
	// PENDING_RETRY_TIME on its own
	constexpr float PENDING_TIMEOUT = 6.0f;
	constexpr float PENDING_TIMEOUT_MAX = 60.0f;
	constexpr int STUCK_BACKOFF_CLEARS = 5;
	constexpr float PENDING_RETRY_TIME = 300.0f;

	// the GC needs a moment to see us leave a match before it will queue us again
	constexpr float LEAVE_GRACE_TIME = 3.0f;
	// A loading screen is sat out: a level always finishes loading, but the wait is capped all
	// the same, so a connection hung on one cannot hold the queue back for good
	constexpr float LOADING_TRUST_TIME = 180.0f;
	// A server connection is sat out only for this long - the main menu can sit on a background
	// map, connected to it for as long as the game runs, so past it requests go out anyway and
	// no stuck flag can hold the queue back for good
	constexpr float CONNECTED_TRUST_TIME = 30.0f;

	// The menu takes an offer of a match after a ten second countdown, and connects to the match
	// as soon as the GC has assigned it. Nothing else in the game does either, so Auto Queue
	// waits out the grace for that and then does the same itself, repeating no sooner than the
	// retry time in case the menu is still on its way - Join Queue when kicked's doing, since
	// stepping in on the menu is that option's business. Without it the menu is left to join
	// the match on its own, and nothing found holds the asking back either - the queue keeps
	// being asked for while it waits
	constexpr float INVITE_GRACE_TIME = 15.0f;
	constexpr float JOIN_GRACE_TIME = 15.0f;
	constexpr float OWN_JOIN_GRACE_TIME = 3.0f;		// once the offer was taken by hand
	constexpr float MATCH_RETRY_TIME = 10.0f;

	// A queue that has not turned into a match after this long is left and asked again. Right
	// after a kick that is sooner the first few times: a match for a player just kicked is
	// normally found in moments, so a queue that just sits there is one the GC has lost track
	// of. The wait for the queue to go away after asking to leave is capped too - the game's
	// request to leave can go unanswered the same way a request to queue can - and then the
	// queue is left alone until it stalls again, rather than asked about every frame
	constexpr float QUEUE_STALL_TIME = 300.0f;
	constexpr float QUEUE_STALL_TIME_AFTER_KICK = 60.0f;
	constexpr int QUEUE_RESTARTS_AFTER_KICK = 2;
	constexpr float EXIT_WAIT_TIME = 15.0f;

	// A queue that is gone again without a match coming of it - refused or dropped
	// by the GC, or a match that was found and lost on the way in - is asked again
	// after QUEUE_DROP_DELAY, doubling per one in a row up to QUEUE_DROP_DELAY_MAX,
	// so a queue that keeps being dropped is not hammered. The wait is also long
	// enough for a match that was just found to have us connected before anything
	// is asked
	constexpr float QUEUE_DROP_DELAY = 5.0f;
	constexpr int QUEUE_DROP_DOUBLINGS = 3;		// 5s, 10s, 20s, then the maximum every time
	constexpr float QUEUE_DROP_DELAY_MAX = 30.0f;

	// Requeue If Kicked gives up this long after the kick without a new match
	constexpr float KICK_GIVE_UP_TIME = 300.0f;

	// leaving a match through the "leave the match" options is answered by the server
	// with the same disconnect a kick is, within moments of the request
	constexpr float ABANDON_DISCONNECT_WINDOW = 30.0f;

	// a match gets this long to load and fill up before the "leave the match" options judge it
	constexpr float MATCH_GRACE_TIME = 15.0f;
	constexpr float NO_NAVMESH_TIME = 10.0f;
	constexpr float LOW_PLAYERS_TIME = 15.0f;
}

void CAutoQueue::OnDisconnectReason(const char *pszReason)
{
	if (!pszReason || !*pszReason)
		return;

	// The server names its kicks in the reason it drops us with - vote kicks as
	// "#TF_MM_Generic_Kicked" or "#TF_Vote_kicked", idle kicks as "#TF_Idle_kicked",
	// console kicks as "Kicked by ..." - and picks them back out of the string the
	// same way, by looking for "kick"
	std::string sReason(pszReason);
	std::transform(sReason.begin(), sReason.end(), sReason.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });

	if (sReason.find("kick") == std::string::npos && sReason.find("voted off") == std::string::npos)
		return;

	// Leaving through the "leave the match" options comes back as the same
	// "Removed from match by system" a real kick does. That one is not a kick
	const float flNow = I::GlobalVars ? I::GlobalVars->realtime : 0.0f;
	if (flNow - m_flAbandonAt < ABANDON_DISCONNECT_WINDOW)
		return;

	m_bKicked = true;
	m_flKickedAt = flNow;
	m_flNextRequest = 0.0f;
	m_nQueueDrops = 0;
	m_nQueueRestarts = 0;
	m_bWasQueued = false;
	m_bDropToastPending = false;
	m_bKickToastPending = true;

	// a kick starts the queueing over, so whatever the GC has left assigned or on offer from
	// the match just left is marked as its leftover the next time a request goes out
	m_bAskedForQueue = false;
	m_bLiveMatchAtRequest = false;
	m_uAssignedAtRequest = 0;
	m_nStaleInvites = 0;
	m_bStaleAbandoned = false;
}

void CAutoQueue::AbandonMatch(const char *pszWhy)
{
	if (!I::TFGCClientSystem)
		return;

	// one attempt per match, a match leaving on its own should never be a mystery
	m_bAbandonedThisMatch = true;
	m_flAbandonAt = I::GlobalVars ? I::GlobalVars->realtime : 0.0f;
	I::TFGCClientSystem->AbandonCurrentMatch();
	F::Menu->AddToast(std::format("AutoQueue: left the match ({})", pszWhy));
}

void CAutoQueue::RunMatchChecks(float flTime)
{
	// every match starts fresh - a new level, or leaving the old one for the menu
	const char *pszLevel = I::EngineClient->GetLevelName();
	const std::string sLevel = pszLevel ? pszLevel : "";
	if (sLevel != m_sLevelName || !m_bInLiveMatch)
	{
		m_sLevelName = sLevel;
		m_flNoNavmeshSince = -1.0f;
		m_flLowPlayersSince = -1.0f;
		m_bAbandonedThisMatch = false;
	}

	if (!m_bInLiveMatch)
	{
		m_flNoNavmeshSince = -1.0f;
		m_flLowPlayersSince = -1.0f;
		return;
	}

	if (m_bAbandonedThisMatch || flTime - m_flInMatchSince < MATCH_GRACE_TIME)
		return;

	// a map without a navmesh is a map the bot can't play
	if (CFG::NavBot_Queue_AbandonNoNavmesh && CFG::NavBot_Enabled && !G_NavEngine.IsNavMeshLoaded())
	{
		if (m_flNoNavmeshSince < 0.0f)
			m_flNoNavmeshSince = flTime;
		else if (flTime - m_flNoNavmeshSince >= NO_NAVMESH_TIME)
			AbandonMatch("no navmesh for this map");
	}
	else
	{
		m_flNoNavmeshSince = -1.0f;
	}

	const int nMinPlayers = CFG::NavBot_Queue_AbandonBelow;
	if (nMinPlayers > 0)
	{
		int nPlayers = 0;
		for (int i = 1; i <= I::EngineClient->GetMaxClients(); i++)
		{
			player_info_t info{};
			if (i == I::EngineClient->GetLocalPlayer())
				continue;
			if (!I::EngineClient->GetPlayerInfo(i, &info) || info.fakeplayer)
				continue;
			nPlayers++;
		}

		if (nPlayers < nMinPlayers)
		{
			if (m_flLowPlayersSince < 0.0f)
				m_flLowPlayersSince = flTime;
			else if (flTime - m_flLowPlayersSince >= LOW_PLAYERS_TIME)
				AbandonMatch("server emptied");
		}
		else
		{
			m_flLowPlayersSince = -1.0f;
		}
	}
	else
	{
		m_flLowPlayersSince = -1.0f;
	}
}

// True while a queue request is with the GC. One that the game's own job keeps
// waiting on for good, though the GC is reachable, is taken as stuck after the
// back-off above and asked again
bool CAutoQueue::BWaitOutPendingRequest(float flTime)
{
	if (!I::TFPartyClient->BQueueRequestPending(k_eTFMatchGroup_Casual_Default))
	{
		// the GC answered the game's request properly, so a stuck one is no longer suspected
		if (m_flPendingSince >= 0.0f && !m_bJustForcedClear)
			m_nStuckClears = 0;
		m_flPendingSince = -1.0f;
		m_flPendingGCSince = -1.0f;
		m_bJustForcedClear = false;
		return false;
	}

	if (m_flPendingSince < 0.0f)
		m_flPendingSince = flTime;

	// The game's job for the request sends nothing while there is no GC session and
	// retries by itself once there is one, so only time with the GC reachable counts
	// toward the back-off. That is not for good, though: with the GC out of reach the
	// request is still asked again after PENDING_RETRY_TIME, so a session flag that
	// never reads as up cannot hold the queue back for the rest of the session
	if (CTFPartyClient::BGCSessionUp())
	{
		if (m_flPendingGCSince < 0.0f)
			m_flPendingGCSince = flTime;

		const float flTimeout = m_nStuckClears < STUCK_BACKOFF_CLEARS
			? (std::min)(PENDING_TIMEOUT * static_cast<float>(1 << m_nStuckClears), PENDING_TIMEOUT_MAX)
			: PENDING_RETRY_TIME;
		if (flTime - m_flPendingGCSince < flTimeout)
			return true;
	}
	else
	{
		m_flPendingGCSince = -1.0f;
		if (flTime - m_flPendingSince < PENDING_RETRY_TIME)
			return true;
	}

	I::TFPartyClient->ClearQueueRequestPending(k_eTFMatchGroup_Casual_Default);

	// the game's queue list still counts the cleared latch until the party client rebuilds it
	I::TFPartyClient->UpdateActiveParty();
	m_flPendingSince = -1.0f;
	m_flPendingGCSince = -1.0f;
	m_flNextQueueRequest = 0.0f;
	m_bJustForcedClear = true;
	if (m_nStuckClears < STUCK_BACKOFF_CLEARS)
		m_nStuckClears++;

	return true;
}

// Sees a match the GC has for us through to being joined: an offer of one waiting to be taken,
// or a match assigned and waiting for us to connect. The menu does both by itself; this is what
// steps in when it has not after the grace above, for a match that answers a queue asked for
// from here and only for that - Join Queue when kicked's doing, since joining what the queue
// found is that option's business. True while what stands is a match of ours, which Run uses to
// keep the queue bookkeeping straight, a queue that turned into a match not being a dropped
// one. What the GC already had assigned when the queue was asked for is not what the queue
// found - in a match of ours that is the match we are in, which is never joined again and
// holds nothing back, and at the menu it is the last match's assignment still standing, which
// the GC only clears once it has seen us out of it, and getting back into it is the menu's
// reconnect business. There the GC is told the way the game itself does that we are out of it,
// once, and the queue is asked for all the same. Nothing found while a match of ours runs is
// acted on from inside it either - the match being played would be dropped for it - so there
// an offer or an assignment is only waited on, and seen to once the match is over
bool CAutoQueue::BMatchOnTheWay(float flTime)
{
	if (!I::TFGCClientSystem)
		return false;

	const bool bLiveMatch = I::TFGCClientSystem->BHaveLiveMatch();
	const int nInvites = I::TFGCClientSystem->GetNumMatchInvites();
	if (!bLiveMatch && nInvites <= 0)
	{
		// nothing is assigned or offered anymore, so nothing here is held against the queue
		m_flInviteSince = -1.0f;
		m_flLiveMatchSince = -1.0f;
		m_flAcceptedAt = -1.0f;
		m_bStaleAbandoned = false;
		m_bMatchToastShown = false;
		return false;
	}

	const bool bOurs = m_bAskedForQueue;
	const uint64_t uAssigned = I::TFGCClientSystem->GetAssignedLobbyID();

	// An offer the queue could have found is one that was not already on offer when the queue
	// was asked for. The first of those is the one taken - an older offer left standing beside
	// it is not this queue's answer
	SMatchInvite sInvite{};
	bool bOursInvite = false;
	for (int i = 0; i < nInvites && !bOursInvite; i++)
	{
		SMatchInvite invite{};
		if (!I::TFGCClientSystem->GetMatchInvite(i, &invite))
			continue;

		bOursInvite = true;
		for (int j = 0; j < m_nStaleInvites; j++)
		{
			if (m_uStaleInvites[j] == invite.uLobbyID)
			{
				bOursInvite = false;
				break;
			}
		}

		if (bOursInvite)
			sInvite = invite;
	}

	// A match assigned for the queue is one that was not already assigned when the queue was
	// asked for. What was, is the match we are in when the queue went out from inside it, or
	// the last match's leftover at the menu
	const bool bOursLiveMatch = bOurs && (!m_bLiveMatchAtRequest || uAssigned != m_uAssignedAtRequest);

	// In a match of ours nothing found is acted on: taking an offer or connecting to an
	// assignment from inside one would drop the match being played. What the queue found waits
	// here instead, until the match is over - the menu connects to it by itself once we are
	// out, and this does the same if the menu has not. The hold lasts as long as what was
	// found stands; gone, the queue is asked again below
	if (m_bInLiveMatch)
		return bOurs && (bOursLiveMatch || bOursInvite);

	if (bLiveMatch && !bOursLiveMatch)
	{
		// At the menu the GC has been left holding a match we are not in anymore. Once a queue has
		// gone out from here, so that what stands is that queue's leftover and not something the
		// user is on their own way into, it is told once that we are out of it - the game's own
		// call also marks the assignment seen here as over, so this does not repeat on the same
		// match. In a match of ours nothing is told: what stands is the match we are playing, and
		// telling the GC we are out of it would take us out of it
		if (!m_bInLiveMatch)
		{
			if (bOurs && !m_bStaleAbandoned)
			{
				m_bStaleAbandoned = true;
				I::TFGCClientSystem->AbandonCurrentMatch();
			}

			// and the leftover is not this queue's match either, so nothing is waited on
			return false;
		}
	}

	if (bOursLiveMatch && !bOursInvite)
	{
		if (m_flLiveMatchSince < 0.0f)
			m_flLiveMatchSince = flTime;

		// Once the offer was taken by hand the menu has no part left in it, so the match is
		// not given the countdown's worth of waiting on top
		const float flGrace = m_flAcceptedAt >= 0.0f ? OWN_JOIN_GRACE_TIME : JOIN_GRACE_TIME;
		if (flTime - m_flLiveMatchSince >= flGrace && flTime >= m_flNextJoinAttempt)
		{
			// Join Queue when kicked owns the joining. Without it the menu is left to connect
			// to the match by its own countdown, and nothing is joined from here
			if (!CFG::NavBot_Queue_JoinOnKick)
				return bOurs && (bOursLiveMatch || bOursInvite);

			m_flNextJoinAttempt = flTime + MATCH_RETRY_TIME;
			if (!m_bMatchToastShown)
			{
				m_bMatchToastShown = true;
				F::Menu->AddToast("AutoQueue: connecting to the found match");
			}
			I::TFGCClientSystem->JoinMMMatch();
		}
	}
	else if (bOursInvite)
	{
		if (m_flInviteSince < 0.0f)
			m_flInviteSince = flTime;

		if (bOurs && flTime - m_flInviteSince >= INVITE_GRACE_TIME && flTime >= m_flNextAcceptAttempt)
		{
			// the joining is Join Queue when kicked's business, the same as for an assignment
			if (!CFG::NavBot_Queue_JoinOnKick)
				return bOurs && (bOursLiveMatch || bOursInvite);

			m_flNextAcceptAttempt = flTime + MATCH_RETRY_TIME;
			m_flAcceptedAt = flTime;
			if (!m_bMatchToastShown)
			{
				m_bMatchToastShown = true;
				F::Menu->AddToast("AutoQueue: taking the found match");
			}
			I::TFGCClientSystem->RequestAcceptMatchInvite(sInvite.uLobbyID);
		}
	}
	else
	{
		// what is assigned or on offer was already there before the queue was asked for - the
		// match we are in, or a leftover - so nothing here is ours to see to, and nothing here
		// holds the queue back either
		m_flInviteSince = -1.0f;
		m_flLiveMatchSince = -1.0f;
		m_flAcceptedAt = -1.0f;
		m_bMatchToastShown = false;
		return false;
	}

	return bOurs && (bOursLiveMatch || bOursInvite);
}

// Leaves a queue that has not turned into a match after the stall times above. The queue is
// expected to go away on its own once the GC has been asked, and is asked for again by Run
// when it has
void CAutoQueue::RestartStalledQueue(float flTime, bool bAfterKick)
{
	if (m_flQueuedSince < 0.0f)
		m_flQueuedSince = flTime;

	if (m_flExitRequestedAt >= 0.0f)
	{
		if (flTime - m_flExitRequestedAt < EXIT_WAIT_TIME)
			return;

		// The ask is still with the GC. The game keeps a "leave request sent" byte per match
		// group that only the GC's reply clears, the same way it does for queueing, so this one
		// is counted as lost: the queue is left alone until it stalls again
		m_flExitRequestedAt = -1.0f;
		m_flQueuedSince = flTime;
		return;
	}

	const bool bAfterKickStall = bAfterKick && m_nQueueRestarts < QUEUE_RESTARTS_AFTER_KICK;
	if (flTime - m_flQueuedSince < (bAfterKickStall ? QUEUE_STALL_TIME_AFTER_KICK : QUEUE_STALL_TIME))
		return;

	I::TFPartyClient->RequestExitQueueForMatch(k_eTFMatchGroup_Casual_Default);
	m_flExitRequestedAt = flTime;
	if (bAfterKickStall)
		m_nQueueRestarts++;

	F::Menu->AddToast("AutoQueue: no match found - searching again");
}

void CAutoQueue::Run()
{
	if (!I::EngineClient || !I::GlobalVars || !I::EngineVGui)
		return;

	const float flTime = I::GlobalVars->realtime;

	// Where we are. A match counts from the moment the menu is closed on a server
	// until we are off it, so the escape menu coming up mid-match doesn't turn it
	// into "not in a match". The main menu never gets there - its game UI is up
	const bool bInGame = I::EngineClient->IsInGame();
	const bool bLoading = I::EngineClient->IsDrawingLoadingImage();
	const bool bConnected = I::EngineClient->IsConnected();

	if (bLoading)
	{
		if (m_flLoadingSince < 0.0f)
			m_flLoadingSince = flTime;
	}
	else
	{
		m_flLoadingSince = -1.0f;
	}

	if (bConnected)
	{
		if (m_flConnectedSince < 0.0f)
			m_flConnectedSince = flTime;
	}
	else
	{
		m_flConnectedSince = -1.0f;
	}

	if (bInGame && !bLoading && !I::EngineVGui->IsGameUIVisible())
		m_bInLiveMatch = true;
	else if (!bInGame || bLoading)
		m_bInLiveMatch = false;

	const bool bEnteredMatch = m_bInLiveMatch && !m_bWasInLiveMatch;
	const bool bLeftMatch = !m_bInLiveMatch && m_bWasInLiveMatch;
	m_bWasInLiveMatch = m_bInLiveMatch;

	if (bEnteredMatch)
	{
		m_flInMatchSince = flTime;

		// landing in a match settles an outstanding kick, and the next queue starts
		// with a clean slate
		m_bKicked = false;
		m_flNextRequest = 0.0f;
		m_nStuckClears = 0;
		m_nQueueDrops = 0;
		m_bWasQueued = false;
		m_bDropToastPending = false;
		m_flAbandonAt = -100.0f;
		m_flQueuedSince = -1.0f;
		m_flExitRequestedAt = -1.0f;
		m_nQueueRestarts = 0;
		m_bAskedForQueue = false;
		m_bLiveMatchAtRequest = false;
		m_uAssignedAtRequest = 0;
		m_nStaleInvites = 0;
		m_bStaleAbandoned = false;
		m_flInviteSince = -1.0f;
		m_flLiveMatchSince = -1.0f;
		m_flAcceptedAt = -1.0f;
	}
	if (bLeftMatch)
		m_flLeftMatchAt = flTime;

	const bool bAutoQueue = CFG::Misc_Auto_Queue;
	if (bAutoQueue)
		RunMatchChecks(flTime);

	// Auto Queue always wants a match. Join Queue when kicked and Requeue If
	// Kicked only want one after a kick, and differ in how long they wait for it
	const bool bJoinOnKick = CFG::NavBot_Queue_JoinOnKick && m_bKicked;
	const bool bRequeue = CFG::NavBot_Queue_RequeueOnKick && m_bKicked;

	// everything kick-specific belongs to the two kick options. Auto Queue on its own queues
	// the way it always does - a kick is just one of the ways it ends up out of a match
	const bool bKickFlow = bJoinOnKick || bRequeue;
	if (!bAutoQueue && !bJoinOnKick && !bRequeue)
	{
		// nothing wants a queue, so whatever asks next starts from scratch
		m_flPendingSince = -1.0f;
		m_flPendingGCSince = -1.0f;
		m_nStuckClears = 0;
		m_bJustForcedClear = false;
		m_flNextRequest = 0.0f;
		m_nQueueDrops = 0;
		m_bKickToastPending = false;
		m_bDropToastPending = false;
		m_flQueuedSince = -1.0f;
		m_flExitRequestedAt = -1.0f;
		m_bAskedForQueue = false;
		m_bLiveMatchAtRequest = false;
		m_uAssignedAtRequest = 0;
		m_nStaleInvites = 0;
		m_bStaleAbandoned = false;
		return;
	}

	if (!I::TFPartyClient)
		return;

	// said from here rather than the disconnect hook, so the menu is only touched on a normal
	// frame, and only when a kick option is on - Auto Queue on its own says nothing about kicks
	if (m_bKickToastPending)
	{
		m_bKickToastPending = false;
		if (bKickFlow)
			F::Menu->AddToast("AutoQueue: kicked - joining a new queue");
	}

	// On the way into a match, nothing is asked and nothing is forced: a request made just
	// before a match came of it is not stuck, only unanswered. A loading screen is sat out,
	// and so is a server connection for a while - the main menu can sit on a background map,
	// connected to it for as long as the game runs, so that wait is capped. In a match itself
	// the asking goes on: the GC takes a queue from inside one and holds it while the match
	// runs, so the next one is already found when this one is over - and is not joined from
	// inside one, only seen to once the match is over
	if (!m_bInLiveMatch
		&& ((bLoading && flTime - m_flLoadingSince < LOADING_TRUST_TIME)
			|| (bConnected && flTime - m_flConnectedSince < CONNECTED_TRUST_TIME)))
	{
		// and none of that time counts toward a request being stuck
		m_flPendingSince = -1.0f;
		m_flPendingGCSince = -1.0f;
		return;
	}

	// A match the GC has for us is still seen to here - the menu gets its countdown first, and
	// with Join Queue when kicked on this joins it if the menu has not. Either way the asking
	// goes on while it waits, so the one after it is already being looked for - only the
	// joining is left to the menu unless that option is on. What a found match does end is the
	// queue that was in - the party comes off the queue the moment the GC finds a match - and
	// that going away is counted as the queue turning into a match, not as the GC dropping it
	const bool bMatchOnTheWay = BMatchOnTheWay(flTime);

	const bool bQueued = I::TFPartyClient->BInQueueForMatchGroup(k_eTFMatchGroup_Casual_Default);

	// The game counts a request as queued from the moment it is made, so one that
	// is still with the GC already reads as a queue
	if (BWaitOutPendingRequest(flTime))
	{
		m_bWasQueued = true;
		return;
	}

	if (bMatchOnTheWay)
	{
		// the queue that was in went and became the match, so none of it is counted here: no
		// drop to sit out, and no stall in a queue that found one. With the queue still in the
		// GC has it and nothing more is asked; without it, it goes on being asked for below
		if (bQueued)
			return;

		m_bWasQueued = false;
		m_nQueueDrops = 0;
		m_flQueuedSince = -1.0f;
		m_flExitRequestedAt = -1.0f;
		m_flNextRequest = 0.0f;
	}
	else if (bQueued)
	{
		// A kick stays outstanding while the queue is in - a queue is not a match.
		// If it goes away again without one coming of it, that is caught below
		m_bWasQueued = true;
		RestartStalledQueue(flTime, bKickFlow);
		return;
	}
	else
	{
		m_flQueuedSince = -1.0f;

		// The queue is gone because it was left on purpose, not because the GC dropped it,
		// so it is asked for straight back and does not count as a drop
		if (m_flExitRequestedAt >= 0.0f)
		{
			m_flExitRequestedAt = -1.0f;
			m_bWasQueued = false;
			m_nQueueDrops = 0;
			m_flNextRequest = 0.0f;
		}
		else if (m_bWasQueued)
		{
			// The queue is gone without a match coming of it: the GC refused or dropped
			// it, or a match was found and lost on the way in. It is asked again below,
			// not straight away, and a little later each time it keeps happening
			m_bWasQueued = false;
			const float flDelay = (std::min)(QUEUE_DROP_DELAY * static_cast<float>(1 << (std::min)(m_nQueueDrops, QUEUE_DROP_DOUBLINGS)), QUEUE_DROP_DELAY_MAX);
			m_nQueueDrops = (std::min)(m_nQueueDrops + 1, QUEUE_DROP_DOUBLINGS + 1);
			m_flNextRequest = (std::max)(m_flNextRequest, flTime + flDelay);
			if (!bAutoQueue)
				m_bDropToastPending = true;
		}
	}

	// Requeue If Kicked on its own sits out the delay first, and gives up on a
	// kick that never turns into a new match. Join Queue when kicked goes at Auto
	// Queue's pace instead, so it goes first when both are on
	const bool bDelayed = bRequeue && !bAutoQueue && !bJoinOnKick;
	if (bDelayed)
	{
		const float flSinceKick = flTime - m_flKickedAt;
		if (flSinceKick < (std::max)(0.0f, CFG::NavBot_Queue_Delay))
			return;
		if (flSinceKick >= KICK_GIVE_UP_TIME)
		{
			m_bKicked = false;
			m_bDropToastPending = false;
			return;
		}
	}

	// the moment after leaving a match is sat out: the GC needs a moment to see us
	// gone before it will queue us again
	if (flTime - m_flLeftMatchAt < LEAVE_GRACE_TIME)
		return;

	// The one-shot LoadSavedCasualCriteria could fire before the party client
	// had its data (fresh session) and silently do nothing, which left auto
	// queue dead until the user queued manually once; re-loading whenever no
	// maps are selected keeps it from staying dead.
	if (flTime >= m_flNextCriteriaLoad)
	{
		I::TFPartyClient->LoadSavedCasualCriteria();
		m_flNextCriteriaLoad = flTime + CRITERIA_INTERVAL;
	}

	// a queue that just went away is not asked straight back
	if (flTime < m_flNextRequest)
		return;

	// Request to queue for casual match (throttled - the GC round-trip to
	// register the queue isn't instant and spamming the request every frame
	// while it pends accomplishes nothing)
	if (flTime >= m_flNextQueueRequest)
	{
		// Whatever the GC already has assigned or on offer at this moment was not found by
		// this request - the match we are in, when this was asked from inside one, or the
		// last match's leftover - and is marked here so only what comes after is joined.
		// The mark is taken once per run of queueing, not on the retries, so a match the
		// queue found is never marked against itself
		if (!m_bAskedForQueue)
		{
			m_bAskedForQueue = true;
			m_bLiveMatchAtRequest = I::TFGCClientSystem && I::TFGCClientSystem->BHaveLiveMatch();
			m_uAssignedAtRequest = I::TFGCClientSystem ? I::TFGCClientSystem->GetAssignedLobbyID() : 0;
			m_nStaleInvites = 0;
			if (I::TFGCClientSystem)
			{
				const int nInvites = I::TFGCClientSystem->GetNumMatchInvites();
				for (int i = 0; i < nInvites && m_nStaleInvites < 8; i++)
				{
					SMatchInvite invite{};
					if (I::TFGCClientSystem->GetMatchInvite(i, &invite))
						m_uStaleInvites[m_nStaleInvites++] = invite.uLobbyID;
				}
			}
		}

		I::TFPartyClient->RequestQueueForMatch(k_eTFMatchGroup_Casual_Default);
		m_flNextQueueRequest = flTime + REQUEST_INTERVAL;

		if (m_bDropToastPending)
		{
			m_bDropToastPending = false;
			F::Menu->AddToast("AutoQueue: queue was dropped - joining a new queue");
		}
	}
}
