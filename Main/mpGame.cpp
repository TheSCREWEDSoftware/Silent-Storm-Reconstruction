#include "StdAfx.h"
#include "mpGame.h"
#include "..\MiscDll\Commands.h"
#include "..\MiscDll\LogStream.h"
#include "..\FileIO\BasicChunk1.h"
#include "ModManager.h"
////////////////////////////////////////////////////////////////////////////////////////////////////
namespace NMP
{
////////////////////////////////////////////////////////////////////////////////////////////////////
static unordered_map<int, TMsgHandler>& GetHandlers() { static unordered_map<int, TMsgHandler> h; return h; }
static vector<TStepHandler>& GetStepHandlers() { static vector<TStepHandler> v; return v; }
////////////////////////////////////////////////////////////////////////////////////////////////////
void RegisterHandler( int nType, TMsgHandler pHandler ) { GetHandlers()[nType] = pHandler; }
void RegisterStepHandler( TStepHandler pHandler ) { GetStepHandlers().push_back( pHandler ); }
////////////////////////////////////////////////////////////////////////////////////////////////////
string ToUtf8( const wstring &ws )
{
	if ( ws.empty() )
		return string();
	int n = WideCharToMultiByte( CP_UTF8, 0, ws.c_str(), (int)ws.size(), 0, 0, 0, 0 );
	string sz( n, '\0' );
	WideCharToMultiByte( CP_UTF8, 0, ws.c_str(), (int)ws.size(), &sz[0], n, 0, 0 );
	return sz;
}
wstring FromUtf8( const string &sz )
{
	if ( sz.empty() )
		return wstring();
	int n = MultiByteToWideChar( CP_UTF8, 0, sz.c_str(), (int)sz.size(), 0, 0 );
	wstring ws( n, L'\0' );
	MultiByteToWideChar( CP_UTF8, 0, sz.c_str(), (int)sz.size(), &ws[0], n );
	return ws;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
wstring GetLocalPlayerName()
{
	wstring ws = NGlobal::GetVar( "mp_name", NGlobal::CValue( L"Player" ) ).GetString();
	if ( ws.empty() )
		ws = L"Player";
	if ( ws.size() > 24 )
		ws.resize( 24 );
	return ws;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
void ShowMessage( const wstring &ws )
{
	csGame << CC_YELLOW << ws << endl;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static bool HashFile( const char *pszPath, unsigned int *pHash )
{
	HANDLE h = CreateFileA( pszPath, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0 );
	if ( h == INVALID_HANDLE_VALUE )
		return false;
	vector<unsigned char> buf( 1 << 20 );
	DWORD dwRead = 0;
	while ( ReadFile( h, &buf[0], (DWORD)buf.size(), &dwRead, 0 ) && dwRead > 0 )
		*pHash = CRC32( &buf[0], dwRead, *pHash );
	CloseHandle( h );
	return true;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
unsigned int GetLocalDataHash()
{
	// Base part (cached): protocol + the running executable (two different Game.exe builds can't
	// load each other's world snapshots) + the base game.db (every RPG/item/map record).
	static unsigned int nBase = 0;
	static bool bBase = false;
	if ( !bBase )
	{
		bBase = true;
		nBase = CRC32( &N_PROTOCOL_VERSION, sizeof( N_PROTOCOL_VERSION ) );
		char szExe[MAX_PATH] = "";
		GetModuleFileNameA( 0, szExe, MAX_PATH );
		if ( !HashFile( szExe, &nBase ) )
			csSystem << CC_RED << "network: can't read the executable, build check disabled" << endl;
		if ( !HashFile( "game.db", &nBase ) )
			csSystem << CC_RED << "network: game.db not found, data check disabled" << endl;
	}
	// Active mods (not cached -- they can change between sessions): folder + its game.db.
	unsigned int nHash = nBase;
	vector<SModInfo> *pMods = CModManager::GetActiveMods();
	if ( pMods )
		for ( int i = 0; i < (int)pMods->size(); ++i )
		{
			const string &szDir = (*pMods)[i].szDirectory;
			nHash = CRC32( szDir.data(), szDir.size(), nHash );
			HashFile( ( szDir + "\\game.db" ).c_str(), &nHash );
		}
	return nHash;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void PrintRoster()
{
	vector<SPeerInfo> peers;
	GetPeers( &peers );
	csSystem << "network: " << (int)peers.size() << " player(s)" << endl;
	for ( int i = 0; i < (int)peers.size(); ++i )
	{
		csSystem << "  [" << peers[i].nID << "] " << FromUtf8( peers[i].szName );
		if ( peers[i].nID == GetLocalID() )
			csSystem << " (you)";
		if ( peers[i].nPingMs >= 0 && peers[i].nID != GetLocalID() )
			csSystem << " " << peers[i].nPingMs << "ms";
		csSystem << endl;
	}
}
////////////////////////////////////////////////////////////////////////////////////////////////////
void GameStep()
{
	Step();
	string szLine;
	while ( PopLog( &szLine ) )
		ShowMessage( FromUtf8( szLine ) );
	SMessage msg;
	while ( Receive( &msg ) )
	{
		if ( msg.nType == MSG_CHAT )
		{
			CReader r( msg.data );
			string szText = r.Str( 1024 );
			if ( r.IsOk() )
				csGame << CC_GREEN << FromUtf8( GetPeerName( msg.nFrom ) ) << L": " << CC_WHITE << FromUtf8( szText ) << endl;
			continue;
		}
		unordered_map<int, TMsgHandler>::iterator i = GetHandlers().find( msg.nType );
		if ( i != GetHandlers().end() && i->second )
			i->second( msg );
	}
	vector<TStepHandler> &steps = GetStepHandlers();
	for ( int k = 0; k < (int)steps.size(); ++k )
		steps[k]();
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static int ParsePort( const vector<wstring> &params, int nIndex )
{
	if ( (int)params.size() > nIndex )
	{
		int nPort = _wtoi( params[nIndex].c_str() );
		if ( nPort > 0 && nPort < 65536 )
			return nPort;
	}
	return N_DEFAULT_PORT;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void CmdHost( const string &szID, const vector<wstring> &params, void *pContext )
{
	Host( ParsePort( params, 0 ), ToUtf8( GetLocalPlayerName() ), GetLocalDataHash() );
}
static void CmdJoin( const string &szID, const vector<wstring> &params, void *pContext )
{
	if ( params.empty() )
	{
		csSystem << "usage: mp_join <address> [port]" << endl;
		return;
	}
	Join( ToUtf8( params[0] ), ParsePort( params, 1 ), ToUtf8( GetLocalPlayerName() ), GetLocalDataHash() );
}
static void CmdLeave( const string &szID, const vector<wstring> &params, void *pContext )
{
	Leave( "left the session" );
	string szLine;
	while ( PopLog( &szLine ) )
		ShowMessage( FromUtf8( szLine ) );
}
static void CmdStatus( const string &szID, const vector<wstring> &params, void *pContext )
{
	if ( !IsActive() )
		csSystem << "network: not in a session (mp_host / mp_join)" << endl;
	else if ( !IsConnected() )
		csSystem << "network: connecting..." << endl;
	else
		PrintRoster();
}
static void CmdSay( const string &szID, const vector<wstring> &params, void *pContext )
{
	if ( !IsConnected() || params.empty() )
		return;
	wstring ws;
	for ( int i = 0; i < (int)params.size(); ++i )
	{
		if ( i ) ws += L" ";
		ws += params[i];
	}
	vector<unsigned char> data;
	CWriter( data ).Str( ToUtf8( ws ) );
	Send( N_BROADCAST, MSG_CHAT, data );
	csGame << CC_GREEN << GetLocalPlayerName() << L": " << CC_WHITE << ws << endl;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
} // NAMESPACE
////////////////////////////////////////////////////////////////////////////////////////////////////
using namespace NMP;
START_REGISTER(mpGame)
	REGISTER_VAR( "mp_name", 0, NGlobal::CValue( L"Player" ), true )
	REGISTER_CMD( "mp_host", CmdHost )
	REGISTER_CMD( "mp_join", CmdJoin )
	REGISTER_CMD( "mp_leave", CmdLeave )
	REGISTER_CMD( "mp_status", CmdStatus )
	REGISTER_CMD( "say", CmdSay )
FINISH_REGISTER
