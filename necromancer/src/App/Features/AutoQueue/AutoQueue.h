#pragma once
#include "../../../SDK/SDK.h"
#include <string>

// Casual matchmaking automation. The queue request is Necromancer's own: keep asking the GC for
// a casual queue until it puts us in one, and - with Join Queue when kicked on - see the match
// it finds through to being joined when the menu has not. Misc -
// Auto - Auto Queue runs it whenever it is on; NavBot - Queue adds two variants that only run
// after a kick and the options that leave a match the bot can't play.
class CAutoQueue
{
public:
	// called from CL_Move (in game) and the VGUI paint hook (always)
	void Run();

	// the engine runs every disconnect reason through DisconnectReasonCategorizer,
	// which is the only place a kick announces itself
	void OnDisconnectReason(const char *pszReason);

private:
	// Auto Queue's loop: load the saved casual criteria every 5s, request every 1s
	float m_flNextCriteriaLoad = 0.0f;
	float m_flNextQueueRequest = 0.0f;

	// the game's own "queue request sent, waiting for the GC" latch. Once it has
	// been set too long without the GC clearing it, it is stuck and gets cleared
	float m_flPendingSince = -1.0f;		// pending since, GC session or not
	float m_flPendingGCSince = -1.0f;	// pending since while the GC session is up
	int m_nStuckClears = 0;				// clears in a row without the GC clearing one itself
	bool m_bJustForcedClear = false;		// the latch was last cleared by hand, not by the GC

	// a match we are playing: entered once the menu is closed on a server, and over
	// when we leave the server or a level loads. The queue for the next match is
	// asked for from inside one, and nothing found there is joined until it is over
	bool m_bInLiveMatch = false;
	bool m_bWasInLiveMatch = false;
	float m_flLeftMatchAt = -100.0f;	// requests wait a moment after leaving a match
	float m_flLoadingSince = -1.0f;		// a level has been loading since, capped so it can't block for good
	float m_flConnectedSince = -1.0f;	// connected to a server since, capped the same - the main menu can sit on a background map

	// A match the GC has for us. The menu takes an offer of one after a countdown and connects to
	// it once it is assigned, and nothing else does either. These are what lets Auto Queue do the
	// same when the menu has not - for a match that answers a queue asked for since the last
	// match, and only for that. What the GC already had assigned or on offer when the queue was
	// asked for is not what the queue found - in a match of ours that is the match we are in, and
	// at the menu it is the last match's leftover, which the game's own leave call clears as soon
	// as it shows - so it can neither be joined again nor hold the queue back. What the queue
// does find while a match of ours runs is not joined from inside it either: it waits there,
// and the menu connects to it once the match is over. None of what is found holds the asking
// back either - the queue keeps being asked for while it waits, so the one after it is
// already being looked for. Join Queue when kicked only decides the joining: with it on this
// joins the match when the menu has not, without it the joining is the menu's alone
	bool m_bAskedForQueue = false;
	bool m_bLiveMatchAtRequest = false;	// a match was already assigned when the queue was asked for
	uint64_t m_uAssignedAtRequest = 0;	// the match assigned when the queue was asked for
	uint64_t m_uStaleInvites[8] = {};	// matches already on offer when the queue was asked for
	int m_nStaleInvites = 0;
	bool m_bStaleAbandoned = false;		// the GC was already told we are out of the leftover match
	float m_flInviteSince = -1.0f;		// an offer of a match has been waiting since
	float m_flLiveMatchSince = -1.0f;	// a match has been assigned since
	float m_flAcceptedAt = -1.0f;		// when the offer was last taken by hand
	float m_flNextAcceptAttempt = 0.0f;
	float m_flNextJoinAttempt = 0.0f;
	bool m_bMatchToastShown = false;	// said once per match, not once per attempt

	// a queue that has not turned into a match is left and asked again
	float m_flQueuedSince = -1.0f;		// in the queue since
	float m_flExitRequestedAt = -1.0f;	// when the GC was last asked to take us out of it
	int m_nQueueRestarts = 0;			// restarts since the last kick

	// Join Queue when kicked / Requeue If Kicked: a kick is outstanding until a new
	// match is actually entered. A queue on its own does not settle it, since the
	// GC can refuse or drop one again before any match comes of it
	bool m_bKicked = false;
	float m_flKickedAt = 0.0f;
	float m_flNextRequest = 0.0f;		// no request before this time

	// the game counts a queue request as a queue from the moment it is made, so this
	// is true from the first request until the queue is gone again
	bool m_bWasQueued = false;
	int m_nQueueDrops = 0;				// queues in a row that ended without a match
	bool m_bKickToastPending = false;	// a kick was seen since the last Run
	bool m_bDropToastPending = false;	// a queue ended without a match since the last toast

	// per-match state for the "leave the match" options. Leaving through them is
	// answered with the same disconnect a kick is, so one that follows a request
	// within moments must not count as a kick
	float m_flInMatchSince = -1.0f;
	std::string m_sLevelName;
	float m_flNoNavmeshSince = -1.0f;
	float m_flLowPlayersSince = -1.0f;
	bool m_bAbandonedThisMatch = false;
	float m_flAbandonAt = -100.0f;		// when the match was last asked to be left

	void RunMatchChecks(float flTime);
	void AbandonMatch(const char *pszWhy);
	bool BWaitOutPendingRequest(float flTime);
	bool BMatchOnTheWay(float flTime);
	void RestartStalledQueue(float flTime, bool bAfterKick);
};

MAKE_SINGLETON_SCOPED(CAutoQueue, AutoQueue, F);
