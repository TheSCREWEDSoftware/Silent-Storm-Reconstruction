#ifndef __A5_MP_COOP_H_
#define __A5_MP_COOP_H_
#if _MSC_VER > 1000
#pragma once
#endif // _MSC_VER > 1000
////////////////////////////////////////////////////////////////////////////////////////////////////
// screwed: hotseat / network co-op.
//
// Retail hotseat is free-for-all. With "mp_coop 1" every human row is put on co-op team 1 and
// every AI row (the "AI" checkbox) on team 2: humans are allies (shared vision, no friendly
// targeting by the AI logic), the match ends when one side is left. Turns stay sequential --
// each human plays their own squad in turn; over the network the turn-transfer of PvP v1 hands
// the world from ally to ally.
////////////////////////////////////////////////////////////////////////////////////////////////////
namespace NRPG
{
	class CGlobalGame;
}
namespace NMP
{
// called by the hotseat screen before empty rows are dropped
void AssignCoopTeams( NRPG::CGlobalGame *pGame );
}
////////////////////////////////////////////////////////////////////////////////////////////////////
#endif
