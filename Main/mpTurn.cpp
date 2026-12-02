#include "StdAfx.h"
#include "ScreenShot.h"
#include "iMain.h"
#include "iMission.h"
#include "iLoseFake.h"
#include "iSaveManager.h"
#include "RPGGlobal.h"
#include "mpGame.h"
#include "mpTurn.h"
#include "..\MiscDll\LogStream.h"
#include "..\Misc\StrProc.h"
////////////////////////////////////////////////////////////////////////////////////////////////////
namespace NMP
{
////////////////////////////////////////////////////////////////////////////////////////////////////
enum
{
	MSG_MATCH_START = MSG_GAME_FIRST,	// h->all: (empty) -- a networked match begins on the host
	MSG_SNAPSHOT,						// holder->all: u32 seq, u8 new holder (0xFF = none, match over), u32 size, bytes
};
static const char S_SNAPSHOT_FILE[] = "mp_turn.sav";
static const int N_NO_HOLDER = 0xFF;
////////////////////////////////////////////////////////////////////////////////////////////////////
static bool bMatch = false;			// a networked match is running
static bool bHolding = false;		// this machine simulates the match right now
static bool bTransferPending = false;	// snapshot save/send queued
static unsigned int nSeq = 0;		// last snapshot sequence sent/applied
static int nCurrentHolder = N_NO_HOLDER;	// peer simulating the match right now (as far as we know)
static DWORD dwLastWaitNote = 0;
static wstring wsWaitingFor;
////////////////////////////////////////////////////////////////////////////////////////////////////
static string GetSnapshotPath()
{
	NMainLoop::CSaveManager *pSaveManager = NMainLoop::GetSaveManager();
	pSaveManager->PrepareSlot( NMainLoop::S_SLOT_ACTIVE );
	return pSaveManager->GetSlotFilePath( NMainLoop::S_SLOT_ACTIVE, S_SNAPSHOT_FILE );
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void EndNetMatch( const wstring &wsWhy )
{
	if ( !bMatch )
		return;
	bMatch = false;
	bHolding = false;
	bTransferPending = false;
	ShowMessage( wsWhy );
}
////////////////////////////////////////////////////////////////////////////////////////////////////
// queued after CICSaveFile: read the snapshot it just wrote and broadcast it
class CICMpSendSnapshot: public NMainLoop::CInterfaceCommand
{
	OBJECT_BASIC_METHODS(CICMpSendSnapshot);
	int nNewHolder;
public:
	CICMpSendSnapshot(): nNewHolder( N_NO_HOLDER ) {}
	CICMpSendSnapshot( int _nNewHolder ): nNewHolder( _nNewHolder ) {}
	void Exec();
};
void CICMpSendSnapshot::Exec()
{
	bTransferPending = false;
	if ( !bMatch || !IsConnected() )
		return;
	vector<unsigned char> file;
	HANDLE h = CreateFileA( GetSnapshotPath().c_str(), GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0 );
	if ( h != INVALID_HANDLE_VALUE )
	{
		DWORD dwSize = GetFileSize( h, 0 ), dwRead = 0;
		if ( dwSize != INVALID_FILE_SIZE && dwSize > 0 )
		{
			file.resize( dwSize );
			if ( !ReadFile( h, &file[0], dwSize, &dwRead, 0 ) || dwRead != dwSize )
				file.clear();
		}
		CloseHandle( h );
	}
	if ( file.empty() )
	{
		// keep playing locally rather than freezing everyone
		EndNetMatch( L"network: couldn't write the turn snapshot -- continuing as local hotseat" );
		return;
	}
	vector<unsigned char> data;
	data.reserve( file.size() + 16 );
	CWriter w( data );
	w.U32( ++nSeq );
	w.U8( nNewHolder );
	w.U32( (unsigned int)file.size() );
	w.Bytes( &file[0], (int)file.size() );
	Send( N_BROADCAST, MSG_SNAPSHOT, data );
	bHolding = false;
	nCurrentHolder = nNewHolder;
	if ( nNewHolder != N_NO_HOLDER )
	{
		wsWaitingFor = FromUtf8( GetPeerName( nNewHolder ) );
		ShowMessage( L"Turn passed to " + wsWaitingFor + NStr::Format( L" (%d KB sent)", (int)( file.size() >> 10 ) ) );
	}
	dwLastWaitNote = GetTickCount();
}
////////////////////////////////////////////////////////////////////////////////////////////////////
// queued after CICLoadFile on the receiving side
class CICMpSnapshotLoaded: public NMainLoop::CInterfaceCommand
{
	OBJECT_BASIC_METHODS(CICMpSnapshotLoaded);
	int nHolder;
public:
	CICMpSnapshotLoaded(): nHolder( N_NO_HOLDER ) {}
	CICMpSnapshotLoaded( int _nHolder ): nHolder( _nHolder ) {}
	void Exec();
};
void CICMpSnapshotLoaded::Exec()
{
	bMatch = true;
	bHolding = ( nHolder == GetLocalID() );
	nCurrentHolder = nHolder;
	dwLastWaitNote = GetTickCount();
	if ( nHolder == N_NO_HOLDER )
	{
		// final snapshot: the match is decided. The sender already raised its own result screen and
		// the flag that would raise ours is part of the snapshot, so raise it explicitly.
		bMatch = false;
		CObj<NGScene::CScreenshotTexture> pScreenshot = new NGScene::CScreenshotTexture;
		pScreenshot->Generate( false );
		NMainLoop::Command( new NGame::CICLoseMenu( -1, pScreenshot ) );
		ShowMessage( L"Match over." );
		return;
	}
	if ( bHolding )
		ShowMessage( L"Your turn." );
	else
	{
		wsWaitingFor = FromUtf8( GetPeerName( nHolder ) );
		ShowMessage( L"Watching -- " + wsWaitingFor + L" is playing." );
	}
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void OnSnapshot( const SMessage &msg )
{
	CReader r( msg.data );
	unsigned int nMsgSeq = r.U32();
	int nHolder = (int)r.U8();
	unsigned int nSize = r.U32();
	const unsigned char *p = r.Bytes( nSize );
	if ( !r.IsOk() || nSize == 0 )
	{
		ShowMessage( L"network: received a damaged turn snapshot" );
		return;
	}
	if ( bMatch && nMsgSeq <= nSeq && nSeq != 0 )
		return;	// stale (can't happen with one holder, but never step back in time)
	nSeq = nMsgSeq;
	HANDLE h = CreateFileA( GetSnapshotPath().c_str(), GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0 );
	DWORD dwWritten = 0;
	bool bOk = h != INVALID_HANDLE_VALUE && WriteFile( h, p, nSize, &dwWritten, 0 ) && dwWritten == nSize;
	if ( h != INVALID_HANDLE_VALUE )
		CloseHandle( h );
	if ( !bOk )
	{
		ShowMessage( L"network: can't store the turn snapshot (disk full / write protected?)" );
		return;
	}
	bMatch = true;
	bHolding = false;
	bTransferPending = false;
	NMainLoop::Command( new NMainLoop::CICLoadFile( S_SNAPSHOT_FILE ) );
	NMainLoop::Command( new CICMpSnapshotLoaded( nHolder ) );
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void OnMatchStart( const SMessage &msg )
{
	if ( msg.nFrom != N_HOST_PEER || IsHost() )
		return;
	bMatch = true;
	bHolding = false;
	nSeq = 0;
	nCurrentHolder = N_HOST_PEER;
	wsWaitingFor = FromUtf8( GetPeerName( N_HOST_PEER ) );
	ShowMessage( L"The host started a match -- waiting for your turn." );
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void OnPeerLeft( const SMessage &msg )
{
	if ( !bMatch )
		return;
	if ( !IsConnected() )
	{
		EndNetMatch( L"network: session lost -- the match continues as local hotseat on the machine that held it" );
		return;
	}
	// the peer simulating the match dropped mid-turn: its copy is gone, so the host resumes from the
	// last state it has (that turn's moves are lost) and takes the team over (OnMissionStep)
	if ( IsHost() && msg.nFrom == nCurrentHolder && !bHolding )
	{
		bHolding = true;
		bTransferPending = false;
		nCurrentHolder = GetLocalID();
		ShowMessage( FromUtf8( GetPeerName( msg.nFrom ) ) + L" left during their turn -- continuing from the last received state." );
	}
	// otherwise the holder reassigns the departed peer's teams when control reaches them
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void StepWaitNote()
{
	if ( !bMatch || bHolding || bTransferPending )
		return;
	DWORD dwNow = GetTickCount();
	if ( dwNow - dwLastWaitNote > 15000 )
	{
		dwLastWaitNote = dwNow;
		if ( !wsWaitingFor.empty() )
			ShowMessage( L"Waiting for " + wsWaitingFor + L"..." );
	}
}
////////////////////////////////////////////////////////////////////////////////////////////////////
void AssignNetOwners( NRPG::CGlobalGame *pGame )
{
	if ( !pGame )
		return;
	bool bNet = IsHost() && IsConnected();
	for ( int i = 0; i < (int)pGame->players.size(); ++i )
	{
		int nOwner = -1;
		if ( bNet )
			nOwner = ( i > 0 && i < N_MAX_PEERS && IsPeerConnected( i ) ) ? i : N_HOST_PEER;
		pGame->players[i]->nNetOwner = nOwner;
	}
}
////////////////////////////////////////////////////////////////////////////////////////////////////
void OnHostMatchStarting()
{
	if ( !IsHost() || !IsConnected() )
		return;
	vector<SPeerInfo> peers;
	GetPeers( &peers );
	if ( peers.size() < 2 )
		return;	// nobody joined: plain hotseat
	bMatch = true;
	bHolding = true;
	bTransferPending = false;
	nSeq = 0;
	nCurrentHolder = GetLocalID();
	Send( N_BROADCAST, MSG_MATCH_START, vector<unsigned char>() );
}
////////////////////////////////////////////////////////////////////////////////////////////////////
bool IsNetMatch() { return bMatch; }
bool IsWaitingForRemote() { return bMatch && ( !bHolding || bTransferPending ); }
////////////////////////////////////////////////////////////////////////////////////////////////////
bool ShouldSuppressPlayerSwitch( NGame::IMission *pMission, NGame::IPlayerTracker *pPlayer )
{
	if ( !bMatch || !pMission || !pPlayer || !pPlayer->GetGlobalPlayer() || pPlayer->GetGlobalPlayer()->nNetOwner < 0 )
		return false;
	if ( pPlayer->GetGlobalPlayer()->nNetOwner != GetLocalID() )
		return true;
	// count the human teams this PC plays: the curtain only matters between two of them
	vector< CPtr<NGame::IPlayerTracker> > players;
	pMission->GetPlayers( &players );
	int nLocalHumans = 0;
	for ( int i = 0; i < (int)players.size(); ++i )
		if ( !players[i]->IsAIPlayer() && players[i]->GetGlobalPlayer() && players[i]->GetGlobalPlayer()->nNetOwner == GetLocalID() )
			++nLocalHumans;
	return nLocalHumans <= 1;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
void OnMissionStep( NGame::IMission *pMission )
{
	if ( !bMatch || !bHolding || bTransferPending || !pMission || pMission->IsSetupMode() )
		return;
	vector< CPtr<NGame::IPlayerTracker> > players;
	pMission->GetPlayers( &players );
	if ( players.size() < 2 )
		return;
	NGame::IPlayerTracker *pActive = pMission->GetActivePlayer();
	if ( !pActive || pActive->IsAIPlayer() || !pActive->GetGlobalPlayer() )
		return;
	NRPG::CGlobalPlayer *pGlobal = pActive->GetGlobalPlayer();
	int nOwner = pGlobal->nNetOwner;
	if ( nOwner < 0 || nOwner == GetLocalID() )
		return;
	if ( !IsPeerConnected( nOwner ) )
	{
		// the owner dropped: this machine takes the team over (hotseat)
		pGlobal->nNetOwner = GetLocalID();
		ShowMessage( FromUtf8( GetPeerName( nOwner ) ) + L" is gone -- you now control their team." );
		return;
	}
	// hand over only at a clean point: nothing executing, no scripted sequence, our turn proper
	if ( pMission->IsActionExecuted() || pMission->IsSequence() || !pMission->IsPlayerTurn() )
		return;
	bTransferPending = true;
	NMainLoop::Command( new NMainLoop::CICSaveFile( S_SNAPSHOT_FILE ) );
	NMainLoop::Command( new CICMpSendSnapshot( nOwner ) );
}
////////////////////////////////////////////////////////////////////////////////////////////////////
// queued after the final snapshot: the holder leaves match mode too
class CICMpEndAfterFinal: public NMainLoop::CInterfaceCommand
{
	OBJECT_BASIC_METHODS(CICMpEndAfterFinal);
public:
	void Exec() { bMatch = false; bHolding = false; bTransferPending = false; }
};
////////////////////////////////////////////////////////////////////////////////////////////////////
void OnMatchDecided( NGame::IMission *pMission )
{
	if ( !bMatch || !bHolding )
		return;
	// let everyone see the final state and their own result screen
	bTransferPending = true;
	NMainLoop::Command( new NMainLoop::CICSaveFile( S_SNAPSHOT_FILE ) );
	NMainLoop::Command( new CICMpSendSnapshot( N_NO_HOLDER ) );
	NMainLoop::Command( new CICMpEndAfterFinal() );
}
////////////////////////////////////////////////////////////////////////////////////////////////////
wstring GetHotseatRowName( int nRow, const wstring &wsDefault )
{
	if ( !IsHost() || !IsConnected() )
		return wsDefault;
	if ( nRow == 0 )
		return GetLocalPlayerName();
	if ( nRow < N_MAX_PEERS && IsPeerConnected( nRow ) )
		return FromUtf8( GetPeerName( nRow ) );
	return wsDefault;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
bool CanOpenHotseatSetup()
{
	if ( IsConnected() && !IsHost() )
	{
		ShowMessage( L"In a network session only the host sets up the match." );
		return false;
	}
	return true;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static struct SRegisterTurnHandlers
{
	SRegisterTurnHandlers()
	{
		RegisterHandler( MSG_MATCH_START, OnMatchStart );
		RegisterHandler( MSG_SNAPSHOT, OnSnapshot );
		RegisterHandler( MSG_PEER_LEFT, OnPeerLeft );
		RegisterStepHandler( StepWaitNote );
	}
} registerTurnHandlers;
////////////////////////////////////////////////////////////////////////////////////////////////////
} // NAMESPACE
