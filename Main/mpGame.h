#ifndef __A5_MP_GAME_H_
#define __A5_MP_GAME_H_
#if _MSC_VER > 1000
#pragma once
#endif // _MSC_VER > 1000
#include "mpNet.h"
////////////////////////////////////////////////////////////////////////////////////////////////////
// screwed: game-side glue for the network session (console commands, chat, message dispatch).
//
// Console:
//   mp_name <name>          set your player name (saved)
//   mp_host [port]          host a session (default port 24680)
//   mp_join <addr> [port]   join a session
//   mp_leave                leave / close the session
//   mp_status               list connected players and pings
//   say <text>              chat to everyone
////////////////////////////////////////////////////////////////////////////////////////////////////
namespace NMP
{
////////////////////////////////////////////////////////////////////////////////////////////////////
typedef void (*TMsgHandler)( const SMessage &msg );
typedef void (*TStepHandler)();
// multiplayer modes register for their message types (>= MSG_GAME_FIRST) and for a per-frame pump
void RegisterHandler( int nType, TMsgHandler pHandler );
void RegisterStepHandler( TStepHandler pHandler );
// main-loop hook (NMainLoop::StepApp): pumps sockets, prints logs/chat, dispatches messages
void GameStep();
// CRC of the game data + protocol; both sides must match to join
unsigned int GetLocalDataHash();
// helpers
string ToUtf8( const wstring &ws );
wstring FromUtf8( const string &sz );
wstring GetLocalPlayerName();
void ShowMessage( const wstring &ws );		// on-screen (game log) + console
////////////////////////////////////////////////////////////////////////////////////////////////////
} // NAMESPACE
////////////////////////////////////////////////////////////////////////////////////////////////////
#endif
