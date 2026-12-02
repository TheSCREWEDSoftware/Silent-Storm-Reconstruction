#include "StdAfx.h"
#include "RPGGlobal.h"
#include "mpCoop.h"
#include "mpGame.h"
#include "..\Misc\StrProc.h"
#include "..\MiscDll\Commands.h"
#include "..\FileIO\BasicChunk1.h"
////////////////////////////////////////////////////////////////////////////////////////////////////
namespace NMP
{
////////////////////////////////////////////////////////////////////////////////////////////////////
void AssignCoopTeams( NRPG::CGlobalGame *pGame )
{
	if ( !pGame )
		return;
	for ( int i = 0; i < (int)pGame->players.size(); ++i )
		pGame->players[i]->nCoopTeam = 0;
	if ( NGlobal::GetVar( "mp_coop", NGlobal::CValue( 0.0f ) ).GetInt() == 0 )
		return;
	// co-op needs at least one human squad and one AI squad, otherwise the match would be decided
	// at once (a single side) -- fall back to free-for-all
	int nHumans = 0, nAI = 0;
	for ( int i = 0; i < (int)pGame->players.size(); ++i )
	{
		if ( pGame->players[i]->mercs.empty() )
			continue;
		if ( pGame->players[i]->bAIPlayer )
			++nAI;
		else
			++nHumans;
	}
	if ( nHumans == 0 || nAI == 0 )
	{
		ShowMessage( L"Co-op needs at least one human and one AI squad (tick \"AI\" on a row) -- playing free-for-all." );
		return;
	}
	for ( int i = 0; i < (int)pGame->players.size(); ++i )
		pGame->players[i]->nCoopTeam = pGame->players[i]->bAIPlayer ? 2 : 1;
	ShowMessage( NStr::Format( L"Co-op: %d human squad(s) vs %d AI squad(s).", nHumans, nAI ) );
}
////////////////////////////////////////////////////////////////////////////////////////////////////
} // NAMESPACE
////////////////////////////////////////////////////////////////////////////////////////////////////
START_REGISTER(mpCoop)
	REGISTER_VAR( "mp_coop", 0, NGlobal::CValue( 0.0f ), false )
FINISH_REGISTER
