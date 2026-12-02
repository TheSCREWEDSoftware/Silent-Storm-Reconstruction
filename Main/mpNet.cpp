#include "StdAfx.h"
// StdAfx defines WIN32_LEAN_AND_MEAN, so windows.h did not pull in winsock.h and winsock2 is safe here.
#include <winsock2.h>
#include <ws2tcpip.h>
#include "mpNet.h"
////////////////////////////////////////////////////////////////////////////////////////////////////
namespace NMP
{
////////////////////////////////////////////////////////////////////////////////////////////////////
static const unsigned int N_MAX_FRAME = 256u << 20;		// a world snapshot can be tens of MB
static const DWORD N_HANDSHAKE_TIMEOUT = 15000;
static const DWORD N_PING_PERIOD = 2000;
static const DWORD N_DROP_TIMEOUT = 45000;
static const int N_HEADER = 4 + 3;
////////////////////////////////////////////////////////////////////////////////////////////////////
enum EState { S_IDLE, S_HOSTING, S_CONNECTING, S_HANDSHAKE, S_CONNECTED };
////////////////////////////////////////////////////////////////////////////////////////////////////
struct SConn
{
	SOCKET s;
	int nID;					// N_NO_PEER until welcomed
	bool bClosing;				// flush outbox then close
	vector<unsigned char> inbox;
	vector<unsigned char> outbox;
	size_t nOutPos;
	DWORD dwOpened, dwLastRecv, dwLastPing;
	string szName;
	int nPingMs;
	SConn(): s( INVALID_SOCKET ), nID( N_NO_PEER ), bClosing( false ), nOutPos( 0 ),
		dwOpened( 0 ), dwLastRecv( 0 ), dwLastPing( 0 ), nPingMs( -1 ) {}
};
////////////////////////////////////////////////////////////////////////////////////////////////////
static bool bWSA = false;
static EState eState = S_IDLE;
static SOCKET sListen = INVALID_SOCKET;
static list<SConn> conns;					// host: clients; client: exactly one (the host)
static int nLocalID = N_NO_PEER;
static string szLocalName;
static unsigned int nLocalHash = 0;
static vector<SPeerInfo> roster;			// last known roster (client view; host rebuilds)
static list<SMessage> received;
static list<string> logLines;
////////////////////////////////////////////////////////////////////////////////////////////////////
static void Log( const string &sz ) { logLines.push_back( sz ); }
static string FormatInt( int n ) { char b[16]; sprintf( b, "%d", n ); return b; }
////////////////////////////////////////////////////////////////////////////////////////////////////
unsigned int CRC32( const void *pData, size_t nSize, unsigned int nCRC )
{
	static unsigned int table[256];
	static bool bInit = false;
	if ( !bInit )
	{
		for ( unsigned int i = 0; i < 256; ++i )
		{
			unsigned int c = i;
			for ( int k = 0; k < 8; ++k )
				c = ( c & 1 ) ? 0xEDB88320u ^ ( c >> 1 ) : c >> 1;
			table[i] = c;
		}
		bInit = true;
	}
	const unsigned char *p = (const unsigned char*)pData;
	nCRC = ~nCRC;
	for ( size_t i = 0; i < nSize; ++i )
		nCRC = table[( nCRC ^ p[i] ) & 0xFF] ^ ( nCRC >> 8 );
	return ~nCRC;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static bool InitWSA()
{
	if ( bWSA )
		return true;
	WSADATA data;
	if ( WSAStartup( MAKEWORD( 2, 2 ), &data ) != 0 )
	{
		Log( "network: WSAStartup failed" );
		return false;
	}
	bWSA = true;
	return true;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void SetNonBlocking( SOCKET s )
{
	u_long nOn = 1;
	ioctlsocket( s, FIONBIO, &nOn );
	BOOL bNoDelay = TRUE;
	setsockopt( s, IPPROTO_TCP, TCP_NODELAY, (const char*)&bNoDelay, sizeof( bNoDelay ) );
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void QueueFrame( SConn &c, int nType, int nFrom, int nTo, const unsigned char *pData, size_t nSize )
{
	vector<unsigned char> &o = c.outbox;
	unsigned int nLen = (unsigned int)( nSize + 3 );
	for ( int i = 0; i < 4; ++i ) o.push_back( (unsigned char)( nLen >> ( i * 8 ) ) );
	o.push_back( (unsigned char)nType );
	o.push_back( (unsigned char)nFrom );
	o.push_back( (unsigned char)nTo );
	if ( nSize )
		o.insert( o.end(), pData, pData + nSize );
}
static void QueueFrame( SConn &c, int nType, int nFrom, int nTo, const vector<unsigned char> &data )
{
	QueueFrame( c, nType, nFrom, nTo, data.empty() ? 0 : &data[0], data.size() );
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void Notify( int nType, int nFrom )
{
	SMessage m;
	m.nType = nType;
	m.nFrom = nFrom;
	m.nTo = nLocalID;
	received.push_back( m );
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void CloseSocket( SConn &c )
{
	if ( c.s != INVALID_SOCKET )
	{
		closesocket( c.s );
		c.s = INVALID_SOCKET;
	}
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static SConn* FindConn( int nID )
{
	for ( list<SConn>::iterator i = conns.begin(); i != conns.end(); ++i )
		if ( i->nID == nID && i->s != INVALID_SOCKET && !i->bClosing )
			return &*i;
	return 0;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void BuildRoster()
{
	roster.clear();
	SPeerInfo self;
	self.nID = N_HOST_PEER;
	self.szName = szLocalName;
	self.nPingMs = 0;
	roster.push_back( self );
	for ( list<SConn>::iterator i = conns.begin(); i != conns.end(); ++i )
	{
		if ( i->nID == N_NO_PEER || i->bClosing || i->s == INVALID_SOCKET )
			continue;
		SPeerInfo p;
		p.nID = i->nID;
		p.szName = i->szName;
		p.nPingMs = i->nPingMs;
		roster.push_back( p );
	}
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void BroadcastRoster()
{
	BuildRoster();
	vector<unsigned char> data;
	CWriter w( data );
	w.U8( (unsigned int)roster.size() );
	for ( int i = 0; i < (int)roster.size(); ++i )
	{
		w.U8( roster[i].nID );
		w.Str( roster[i].szName );
	}
	for ( list<SConn>::iterator i = conns.begin(); i != conns.end(); ++i )
		if ( i->nID != N_NO_PEER && !i->bClosing )
			QueueFrame( *i, MSG_ROSTER, N_HOST_PEER, i->nID, data );
	SMessage m;
	m.nType = MSG_ROSTER;
	m.nFrom = N_HOST_PEER;
	m.nTo = N_HOST_PEER;
	m.data = data;
	received.push_back( m );
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void DropConn( SConn &c, const string &szReason, bool bSendBye )
{
	if ( c.bClosing )
		return;
	if ( bSendBye && c.s != INVALID_SOCKET )
	{
		vector<unsigned char> data;
		CWriter( data ).Str( szReason );
		QueueFrame( c, MSG_BYE, eState == S_HOSTING ? N_HOST_PEER : nLocalID, c.nID, data );
	}
	c.bClosing = true;
	int nID = c.nID;
	if ( eState == S_HOSTING )
	{
		if ( nID != N_NO_PEER )
		{
			Log( "network: " + c.szName + " left (" + szReason + ")" );
			Notify( MSG_PEER_LEFT, nID );
			BroadcastRoster();
		}
	}
	else
	{
		Log( "network: disconnected from host (" + szReason + ")" );
		Notify( MSG_PEER_LEFT, N_HOST_PEER );
		eState = S_IDLE;
		nLocalID = N_NO_PEER;
		roster.clear();
	}
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static int AllocatePeerID()
{
	for ( int nID = 1; nID < N_MAX_PEERS; ++nID )
	{
		bool bUsed = false;
		for ( list<SConn>::iterator i = conns.begin(); i != conns.end(); ++i )
			if ( i->nID == nID && !i->bClosing )
				bUsed = true;
		if ( !bUsed )
			return nID;
	}
	return N_NO_PEER;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void HostHandleHello( SConn &c, CReader &r )
{
	unsigned int nProto = r.U32();
	unsigned int nHash = r.U32();
	string szName = r.Str( 64 );
	if ( !r.IsOk() )
	{
		DropConn( c, "malformed hello", false );
		return;
	}
	string szReject;
	if ( nProto != (unsigned int)N_PROTOCOL_VERSION )
		szReject = "protocol mismatch (host " + FormatInt( N_PROTOCOL_VERSION ) + ", you " + FormatInt( nProto ) + ")";
	else if ( nHash != nLocalHash )
		szReject = "game data differs from host (game.db / build mismatch)";
	int nID = szReject.empty() ? AllocatePeerID() : N_NO_PEER;
	if ( szReject.empty() && nID == N_NO_PEER )
		szReject = "session is full";
	if ( !szReject.empty() )
	{
		vector<unsigned char> data;
		CWriter( data ).Str( szReject );
		QueueFrame( c, MSG_REJECT, N_HOST_PEER, N_NO_PEER & 0xFF, data );
		c.bClosing = true;
		Log( "network: rejected " + szName + ": " + szReject );
		return;
	}
	c.nID = nID;
	c.szName = szName.empty() ? "Player " + FormatInt( nID ) : szName;
	vector<unsigned char> data;
	CWriter( data ).U8( nID );
	QueueFrame( c, MSG_WELCOME, N_HOST_PEER, nID, data );
	Log( "network: " + c.szName + " joined as peer " + FormatInt( nID ) );
	Notify( MSG_PEER_JOINED, nID );
	BroadcastRoster();
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void HandleFrame( SConn &c, int nType, int nFrom, int nTo, const vector<unsigned char> &payload )
{
	CReader r( payload );
	// --- session messages ---
	if ( nType == MSG_PING )
	{
		QueueFrame( c, MSG_PONG, eState == S_HOSTING ? N_HOST_PEER : nLocalID, nFrom, payload );
		return;
	}
	if ( nType == MSG_PONG )
	{
		unsigned int nTick = r.U32();
		if ( r.IsOk() )
			c.nPingMs = (int)( GetTickCount() - nTick );
		return;
	}
	if ( nType == MSG_BYE )
	{
		string szReason = r.Str( 256 );
		DropConn( c, szReason.empty() ? "left" : szReason, false );
		return;
	}
	if ( eState == S_HOSTING )
	{
		if ( c.nID == N_NO_PEER )
		{
			if ( nType == MSG_HELLO )
				HostHandleHello( c, r );
			else
				DropConn( c, "expected hello", false );
			return;
		}
		// never trust the client's claimed sender id
		nFrom = c.nID;
		if ( nType < MSG_CHAT )
			return;
		// relay to other clients
		if ( nTo == N_BROADCAST || ( nTo != N_HOST_PEER ) )
		{
			for ( list<SConn>::iterator i = conns.begin(); i != conns.end(); ++i )
			{
				if ( i->nID == N_NO_PEER || i->bClosing || i->nID == nFrom )
					continue;
				if ( nTo == N_BROADCAST || nTo == i->nID )
					QueueFrame( *i, nType, nFrom, nTo, payload );
			}
		}
		if ( nTo == N_BROADCAST || nTo == N_HOST_PEER )
		{
			SMessage m;
			m.nType = nType;
			m.nFrom = nFrom;
			m.nTo = nTo;
			m.data = payload;
			received.push_back( m );
		}
		return;
	}
	// --- client side ---
	if ( eState == S_HANDSHAKE )
	{
		if ( nType == MSG_WELCOME )
		{
			int nID = (int)r.U8();
			if ( !r.IsOk() || nID <= 0 || nID >= N_MAX_PEERS )
			{
				DropConn( c, "malformed welcome", false );
				return;
			}
			nLocalID = nID;
			c.nID = N_HOST_PEER;
			eState = S_CONNECTED;
			Log( "network: connected, you are peer " + FormatInt( nID ) );
			Notify( MSG_PEER_JOINED, N_HOST_PEER );
			return;
		}
		if ( nType == MSG_REJECT )
		{
			string szReason = r.Str( 256 );
			DropConn( c, "rejected: " + szReason, false );
			return;
		}
		return;
	}
	if ( nType == MSG_ROSTER )
	{
		vector<SPeerInfo> res;
		unsigned int nCount = r.U8();
		for ( unsigned int i = 0; i < nCount && r.IsOk(); ++i )
		{
			SPeerInfo p;
			p.nID = (int)r.U8();
			p.szName = r.Str( 64 );
			res.push_back( p );
		}
		if ( r.IsOk() )
			roster = res;
	}
	if ( nType == MSG_ROSTER || nType >= MSG_CHAT )
	{
		SMessage m;
		m.nType = nType;
		m.nFrom = nFrom;
		m.nTo = nTo;
		m.data = payload;
		received.push_back( m );
	}
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void ParseInbox( SConn &c )
{
	size_t nPos = 0;
	while ( !c.bClosing && c.inbox.size() - nPos >= (size_t)N_HEADER )
	{
		const unsigned char *p = &c.inbox[nPos];
		unsigned int nLen = p[0] | ( p[1] << 8 ) | ( p[2] << 16 ) | ( (unsigned int)p[3] << 24 );
		if ( nLen < 3 || nLen > N_MAX_FRAME )
		{
			DropConn( c, "bad frame", false );
			break;
		}
		if ( c.inbox.size() - nPos < 4 + (size_t)nLen )
			break;
		int nType = p[4], nFrom = p[5], nTo = p[6];
		vector<unsigned char> payload( p + N_HEADER, p + 4 + nLen );
		nPos += 4 + nLen;
		HandleFrame( c, nType, nFrom, nTo, payload );
	}
	if ( nPos > 0 && nPos <= c.inbox.size() )
		c.inbox.erase( c.inbox.begin(), c.inbox.begin() + nPos );
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void PumpConn( SConn &c, DWORD dwNow )
{
	if ( c.s == INVALID_SOCKET )
		return;
	// send
	while ( c.nOutPos < c.outbox.size() )
	{
		int nChunk = (int)Min( c.outbox.size() - c.nOutPos, (size_t)( 256 << 10 ) );
		int nSent = send( c.s, (const char*)&c.outbox[c.nOutPos], nChunk, 0 );
		if ( nSent > 0 )
			c.nOutPos += nSent;
		else
		{
			if ( WSAGetLastError() != WSAEWOULDBLOCK )
			{
				c.outbox.clear();
				c.nOutPos = 0;
				if ( !c.bClosing )
					DropConn( c, "send failed", false );
				CloseSocket( c );
				return;
			}
			break;
		}
	}
	if ( c.nOutPos == c.outbox.size() )
	{
		c.outbox.clear();
		c.nOutPos = 0;
	}
	else if ( c.nOutPos > ( 4u << 20 ) )
	{
		c.outbox.erase( c.outbox.begin(), c.outbox.begin() + c.nOutPos );
		c.nOutPos = 0;
	}
	if ( c.bClosing )
	{
		// linger until flushed (or 5s), then close
		if ( c.outbox.empty() || dwNow - c.dwLastRecv > 5000 )
			CloseSocket( c );
		return;
	}
	// receive
	char buf[64 << 10];
	for ( ;; )
	{
		int nGot = recv( c.s, buf, sizeof( buf ), 0 );
		if ( nGot > 0 )
		{
			c.inbox.insert( c.inbox.end(), (unsigned char*)buf, (unsigned char*)buf + nGot );
			c.dwLastRecv = dwNow;
			continue;
		}
		if ( nGot == 0 )
		{
			ParseInbox( c );
			DropConn( c, "connection closed", false );
			CloseSocket( c );
			return;
		}
		if ( WSAGetLastError() != WSAEWOULDBLOCK )
		{
			DropConn( c, "connection lost", false );
			CloseSocket( c );
			return;
		}
		break;
	}
	ParseInbox( c );
	if ( c.bClosing )
		return;
	// keepalive / timeouts
	if ( c.nID == N_NO_PEER && eState == S_HOSTING && dwNow - c.dwOpened > N_HANDSHAKE_TIMEOUT )
	{
		DropConn( c, "handshake timeout", false );
		return;
	}
	if ( dwNow - c.dwLastRecv > N_DROP_TIMEOUT )
	{
		DropConn( c, "timed out", true );
		return;
	}
	if ( dwNow - c.dwLastPing > N_PING_PERIOD && ( eState == S_HOSTING ? c.nID != N_NO_PEER : eState == S_CONNECTED ) )
	{
		c.dwLastPing = dwNow;
		vector<unsigned char> data;
		CWriter( data ).U32( dwNow );
		QueueFrame( c, MSG_PING, eState == S_HOSTING ? N_HOST_PEER : nLocalID, c.nID, data );
	}
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void ResetSession()
{
	for ( list<SConn>::iterator i = conns.begin(); i != conns.end(); ++i )
		CloseSocket( *i );
	conns.clear();
	if ( sListen != INVALID_SOCKET )
	{
		closesocket( sListen );
		sListen = INVALID_SOCKET;
	}
	eState = S_IDLE;
	nLocalID = N_NO_PEER;
	roster.clear();
}
////////////////////////////////////////////////////////////////////////////////////////////////////
bool Host( int nPort, const string &szName, unsigned int nDataHash )
{
	if ( !InitWSA() )
		return false;
	ResetSession();
	sListen = socket( AF_INET, SOCK_STREAM, IPPROTO_TCP );
	if ( sListen == INVALID_SOCKET )
	{
		Log( "network: can't create socket" );
		return false;
	}
	sockaddr_in addr;
	memset( &addr, 0, sizeof( addr ) );
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl( INADDR_ANY );
	addr.sin_port = htons( (u_short)nPort );
	if ( bind( sListen, (sockaddr*)&addr, sizeof( addr ) ) != 0 || listen( sListen, 4 ) != 0 )
	{
		Log( "network: can't listen on port " + FormatInt( nPort ) + " (in use or blocked)" );
		closesocket( sListen );
		sListen = INVALID_SOCKET;
		return false;
	}
	u_long nOn = 1;
	ioctlsocket( sListen, FIONBIO, &nOn );
	szLocalName = szName;
	nLocalHash = nDataHash;
	nLocalID = N_HOST_PEER;
	eState = S_HOSTING;
	BuildRoster();
	Log( "network: hosting on port " + FormatInt( nPort ) );
	return true;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
bool Join( const string &szAddress, int nPort, const string &szName, unsigned int nDataHash )
{
	if ( !InitWSA() )
		return false;
	ResetSession();
	addrinfo hints, *pRes = 0;
	memset( &hints, 0, sizeof( hints ) );
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_protocol = IPPROTO_TCP;
	if ( getaddrinfo( szAddress.c_str(), FormatInt( nPort ).c_str(), &hints, &pRes ) != 0 || pRes == 0 )
	{
		Log( "network: can't resolve " + szAddress );
		return false;
	}
	SConn c;
	c.s = socket( AF_INET, SOCK_STREAM, IPPROTO_TCP );
	if ( c.s == INVALID_SOCKET )
	{
		freeaddrinfo( pRes );
		Log( "network: can't create socket" );
		return false;
	}
	SetNonBlocking( c.s );
	int nRes = connect( c.s, pRes->ai_addr, (int)pRes->ai_addrlen );
	freeaddrinfo( pRes );
	if ( nRes != 0 && WSAGetLastError() != WSAEWOULDBLOCK )
	{
		closesocket( c.s );
		Log( "network: can't connect to " + szAddress );
		return false;
	}
	DWORD dwNow = GetTickCount();
	c.dwOpened = c.dwLastRecv = c.dwLastPing = dwNow;
	c.nID = N_HOST_PEER;
	conns.push_back( c );
	szLocalName = szName;
	nLocalHash = nDataHash;
	eState = S_CONNECTING;
	Log( "network: connecting to " + szAddress + ":" + FormatInt( nPort ) + "..." );
	return true;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
void Leave( const string &szReason )
{
	if ( eState == S_IDLE )
		return;
	// best-effort goodbye: queue BYE and give the sockets one flush
	for ( list<SConn>::iterator i = conns.begin(); i != conns.end(); ++i )
	{
		if ( i->s == INVALID_SOCKET || i->bClosing )
			continue;
		vector<unsigned char> data;
		CWriter( data ).Str( szReason );
		QueueFrame( *i, MSG_BYE, nLocalID == N_NO_PEER ? 0 : nLocalID, i->nID == N_NO_PEER ? 0 : i->nID, data );
		if ( !i->outbox.empty() )
			send( i->s, (const char*)&i->outbox[i->nOutPos], (int)( i->outbox.size() - i->nOutPos ), 0 );
	}
	ResetSession();
	Log( "network: session closed" );
}
////////////////////////////////////////////////////////////////////////////////////////////////////
void Step()
{
	if ( eState == S_IDLE )
	{
		// a client drop leaves the (closing) host connection behind; release it
		if ( !conns.empty() || sListen != INVALID_SOCKET )
			ResetSession();
		return;
	}
	DWORD dwNow = GetTickCount();
	if ( eState == S_HOSTING && sListen != INVALID_SOCKET )
	{
		for ( ;; )
		{
			SOCKET s = accept( sListen, 0, 0 );
			if ( s == INVALID_SOCKET )
				break;
			SetNonBlocking( s );
			SConn c;
			c.s = s;
			c.dwOpened = c.dwLastRecv = c.dwLastPing = dwNow;
			conns.push_back( c );
		}
	}
	if ( eState == S_CONNECTING && !conns.empty() )
	{
		SConn &c = conns.front();
		fd_set wr, ex;
		FD_ZERO( &wr ); FD_ZERO( &ex );
		FD_SET( c.s, &wr ); FD_SET( c.s, &ex );
		timeval tv = { 0, 0 };
		if ( select( 0, 0, &wr, &ex, &tv ) > 0 )
		{
			if ( FD_ISSET( c.s, &ex ) )
			{
				Log( "network: connection refused" );
				ResetSession();
				Notify( MSG_PEER_LEFT, N_HOST_PEER );
				return;
			}
			if ( FD_ISSET( c.s, &wr ) )
			{
				eState = S_HANDSHAKE;
				c.dwLastRecv = dwNow;
				vector<unsigned char> data;
				CWriter w( data );
				w.U32( N_PROTOCOL_VERSION );
				w.U32( nLocalHash );
				w.Str( szLocalName );
				QueueFrame( c, MSG_HELLO, 0, N_HOST_PEER, data );
			}
		}
		else if ( dwNow - c.dwOpened > N_HANDSHAKE_TIMEOUT )
		{
			Log( "network: connection timed out" );
			ResetSession();
			Notify( MSG_PEER_LEFT, N_HOST_PEER );
			return;
		}
		if ( eState == S_CONNECTING )
			return;
	}
	for ( list<SConn>::iterator i = conns.begin(); i != conns.end(); ++i )
		PumpConn( *i, dwNow );
	if ( eState == S_HANDSHAKE && !conns.empty() && dwNow - conns.front().dwOpened > N_HANDSHAKE_TIMEOUT )
		DropConn( conns.front(), "handshake timeout", false );
	// reap closed sockets
	for ( list<SConn>::iterator i = conns.begin(); i != conns.end(); )
	{
		if ( i->s == INVALID_SOCKET )
			i = conns.erase( i );
		else
			++i;
	}
	if ( eState != S_HOSTING && conns.empty() && eState != S_IDLE )
	{
		eState = S_IDLE;
		nLocalID = N_NO_PEER;
	}
}
////////////////////////////////////////////////////////////////////////////////////////////////////
bool IsActive() { return eState != S_IDLE; }
bool IsHost() { return eState == S_HOSTING; }
bool IsConnected() { return eState == S_HOSTING || eState == S_CONNECTED; }
int GetLocalID() { return nLocalID; }
////////////////////////////////////////////////////////////////////////////////////////////////////
void GetPeers( vector<SPeerInfo> *pRes )
{
	if ( eState == S_HOSTING )
		BuildRoster();
	*pRes = roster;
	if ( eState == S_CONNECTED && !conns.empty() )
		for ( int i = 0; i < (int)pRes->size(); ++i )
			if ( (*pRes)[i].nID == N_HOST_PEER )
				(*pRes)[i].nPingMs = conns.front().nPingMs;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
string GetPeerName( int nID )
{
	if ( nID == nLocalID )
		return szLocalName;
	if ( eState == S_HOSTING )
		BuildRoster();
	for ( int i = 0; i < (int)roster.size(); ++i )
		if ( roster[i].nID == nID )
			return roster[i].szName;
	return "Player " + FormatInt( nID );
}
////////////////////////////////////////////////////////////////////////////////////////////////////
bool IsPeerConnected( int nID )
{
	if ( !IsConnected() )
		return false;
	if ( nID == nLocalID )
		return true;
	if ( eState == S_HOSTING )
		return FindConn( nID ) != 0;
	for ( int i = 0; i < (int)roster.size(); ++i )
		if ( roster[i].nID == nID )
			return true;
	return false;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
void Send( int nTo, int nType, const vector<unsigned char> &data )
{
	if ( !IsConnected() || nTo == nLocalID )
		return;
	if ( eState == S_HOSTING )
	{
		for ( list<SConn>::iterator i = conns.begin(); i != conns.end(); ++i )
			if ( i->nID != N_NO_PEER && !i->bClosing && ( nTo == N_BROADCAST || nTo == i->nID ) )
				QueueFrame( *i, nType, N_HOST_PEER, nTo, data );
	}
	else if ( !conns.empty() )
		QueueFrame( conns.front(), nType, nLocalID, nTo, data );
}
////////////////////////////////////////////////////////////////////////////////////////////////////
bool Receive( SMessage *pMsg )
{
	if ( received.empty() )
		return false;
	*pMsg = received.front();
	received.pop_front();
	return true;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
bool PopLog( string *pLine )
{
	if ( logLines.empty() )
		return false;
	*pLine = logLines.front();
	logLines.pop_front();
	return true;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
size_t GetPendingSendBytes()
{
	size_t n = 0;
	for ( list<SConn>::iterator i = conns.begin(); i != conns.end(); ++i )
		n += i->outbox.size() - i->nOutPos;
	return n;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
} // NAMESPACE
