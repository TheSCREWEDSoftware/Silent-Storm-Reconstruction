#ifndef __A5_MP_TURN_H_
#define __A5_MP_TURN_H_
#if _MSC_VER > 1000
#pragma once
#endif // _MSC_VER > 1000
////////////////////////////////////////////////////////////////////////////////////////////////////
// screwed: PvP v1 -- networked hotseat by world-snapshot transfer.
//
// Exactly one machine (the "holder") simulates the match at a time. Every team carries the session
// peer that plays it (CGlobalPlayer::nNetOwner). When control passes to a team owned by another
// peer -- a new turn or an interrupt -- and the world is idle, the holder writes a full snapshot
// (CICSaveFile, the same stream as "restart.sav") and broadcasts it. The owner loads it and becomes
// the holder; everyone else loads it too and watches with input blocked until their turn. AI teams
// are simulated by whoever holds the match. Losing the session turns the match into plain hotseat.
////////////////////////////////////////////////////////////////////////////////////////////////////
namespace NRPG
{
	class CGlobalGame;
}
namespace NGame
{
	class IMission;
	class IPlayerTracker;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
namespace NMP
{
////////////////////////////////////////////////////////////////////////////////////////////////////
// lobby (host): assign team owners from the hotseat rows before the match starts. Row 0 is the
// host; row k is session peer k when connected, else the host (local hotseat / AI).
void AssignNetOwners( NRPG::CGlobalGame *pGame );
// host: the hotseat screen is about to start a networked match
void OnHostMatchStarting();
// true while a networked match is running on this machine
bool IsNetMatch();
// true while another peer holds the match: gameplay input must be ignored
bool IsWaitingForRemote();
// the hotseat "next player" curtain: skip it for teams played on another PC and when this PC plays
// a single team (keep it between two local hotseat teams on the same PC)
bool ShouldSuppressPlayerSwitch( NGame::IMission *pMission, NGame::IPlayerTracker *pPlayer );
// called every CMission::GameStep: hands the match over when control passes to a remote team
void OnMissionStep( NGame::IMission *pMission );
// called once when the hotseat match is decided (fewer than two teams can fight)
void OnMatchDecided( NGame::IMission *pMission );
// default row caption for hotseat row nRow (peer name when that peer is in the session)
wstring GetHotseatRowName( int nRow, const wstring &wsDefault );
// clients don't set up matches -- the host does
bool CanOpenHotseatSetup();
////////////////////////////////////////////////////////////////////////////////////////////////////
} // NAMESPACE
////////////////////////////////////////////////////////////////////////////////////////////////////
#endif
