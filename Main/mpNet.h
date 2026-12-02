#ifndef __A5_MP_NET_H_
#define __A5_MP_NET_H_
#if _MSC_VER > 1000
#pragma once
#endif // _MSC_VER > 1000
////////////////////////////////////////////////////////////////////////////////////////////////////
// screwed: minimal TCP session layer for network multiplayer.
//
// Topology is a star: one host (peer 0) and up to N_MAX_PEERS-1 clients. Clients only talk to the
// host; the host relays packets addressed to another client (or broadcast). Every frame is
//     u32 nSize (bytes after this field) | u8 nType | u8 nFrom | u8 nTo | payload
// little-endian. The module is engine-agnostic (STL + Winsock only) so it can be unit-checked
// in isolation; the game glue lives in mpGame.cpp. Call NMP::Step() once per frame.
////////////////////////////////////////////////////////////////////////////////////////////////////
namespace NMP
{
////////////////////////////////////////////////////////////////////////////////////////////////////
const int N_PROTOCOL_VERSION = 1;
const int N_DEFAULT_PORT = 24680;
const int N_MAX_PEERS = 4;			// hotseat supports 4 teams
const int N_HOST_PEER = 0;
const int N_BROADCAST = 0xFF;
const int N_NO_PEER = -1;
////////////////////////////////////////////////////////////////////////////////////////////////////
enum EMsgType
{
	// session (handled inside NMP, never returned by Receive except where noted)
	MSG_HELLO = 1,			// c->h: u32 protocol, u32 data hash, str name
	MSG_WELCOME = 2,		// h->c: u8 assigned peer id
	MSG_REJECT = 3,			// h->c: str reason
	MSG_ROSTER = 4,			// h->all: u8 count, { u8 id, str name }   (also returned by Receive)
	MSG_BYE = 5,			// any: str reason
	MSG_PING = 6,			// any: u32 tick
	MSG_PONG = 7,			// any: u32 tick (echo)
	// local notifications synthesized for the game (never sent on the wire)
	MSG_PEER_JOINED = 16,	// nFrom = peer id
	MSG_PEER_LEFT = 17,		// nFrom = peer id (N_HOST_PEER on a client = session lost)
	// game level (returned by Receive)
	MSG_CHAT = 32,			// str utf8 text
	MSG_GAME_FIRST = 64		// mpGame.cpp / multiplayer modes allocate from here
};
////////////////////////////////////////////////////////////////////////////////////////////////////
struct SPeerInfo
{
	int nID;
	string szName;
	int nPingMs;
	SPeerInfo(): nID( N_NO_PEER ), nPingMs( -1 ) {}
};
////////////////////////////////////////////////////////////////////////////////////////////////////
struct SMessage
{
	int nType;
	int nFrom;
	int nTo;
	vector<unsigned char> data;
	SMessage(): nType( 0 ), nFrom( N_NO_PEER ), nTo( N_NO_PEER ) {}
};
////////////////////////////////////////////////////////////////////////////////////////////////////
// payload helpers
class CWriter
{
	vector<unsigned char> &buf;
public:
	explicit CWriter( vector<unsigned char> &_buf ): buf( _buf ) {}
	void U8( unsigned int n ) { buf.push_back( (unsigned char)n ); }
	void U32( unsigned int n ) { for ( int i = 0; i < 4; ++i ) buf.push_back( (unsigned char)( n >> ( i * 8 ) ) ); }
	void Bytes( const void *p, int nSize ) { const unsigned char *c = (const unsigned char*)p; buf.insert( buf.end(), c, c + nSize ); }
	void Str( const string &sz ) { U32( (unsigned int)sz.size() ); Bytes( sz.data(), (int)sz.size() ); }
};
class CReader
{
	const vector<unsigned char> &buf;
	size_t nPos;
	bool bOk;
public:
	explicit CReader( const vector<unsigned char> &_buf, size_t nStart = 0 ): buf( _buf ), nPos( nStart ), bOk( true ) {}
	bool IsOk() const { return bOk; }
	size_t GetPos() const { return nPos; }
	size_t GetLeft() const { return nPos <= buf.size() ? buf.size() - nPos : 0; }
	unsigned int U8() { if ( GetLeft() < 1 ) { bOk = false; return 0; } return buf[nPos++]; }
	unsigned int U32() { if ( GetLeft() < 4 ) { bOk = false; return 0; } unsigned int n = 0; for ( int i = 0; i < 4; ++i ) n |= (unsigned int)buf[nPos++] << ( i * 8 ); return n; }
	string Str( unsigned int nMax = 1 << 20 ) { unsigned int n = U32(); if ( !bOk || n > nMax || n > GetLeft() ) { bOk = false; return string(); } string sz( (const char*)&buf[0] + nPos, n ); nPos += n; return sz; }
	const unsigned char* Bytes( unsigned int n ) { if ( n > GetLeft() ) { bOk = false; return 0; } const unsigned char *p = n ? &buf[nPos] : 0; nPos += n; return p; }
};
////////////////////////////////////////////////////////////////////////////////////////////////////
// session
bool Host( int nPort, const string &szName, unsigned int nDataHash );
bool Join( const string &szAddress, int nPort, const string &szName, unsigned int nDataHash );
void Leave( const string &szReason );
void Step();

bool IsActive();			// hosting, connecting or connected
bool IsHost();
bool IsConnected();			// host: always while active; client: handshake complete
int GetLocalID();			// N_NO_PEER until a client is welcomed
void GetPeers( vector<SPeerInfo> *pRes );	// includes self
string GetPeerName( int nID );
bool IsPeerConnected( int nID );

// messaging. nTo = peer id or N_BROADCAST (everyone except the sender). Clients route via host.
void Send( int nTo, int nType, const vector<unsigned char> &data );
bool Receive( SMessage *pMsg );
// human-readable status lines produced by the session (connects, drops, rejects)
bool PopLog( string *pLine );
// bytes still queued for sending (all peers) -- lets callers show progress of big transfers
size_t GetPendingSendBytes();
////////////////////////////////////////////////////////////////////////////////////////////////////
unsigned int CRC32( const void *pData, size_t nSize, unsigned int nCRC = 0 );
////////////////////////////////////////////////////////////////////////////////////////////////////
} // NAMESPACE
////////////////////////////////////////////////////////////////////////////////////////////////////
#endif
