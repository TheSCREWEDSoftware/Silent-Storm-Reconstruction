#include "StdAfx.h"
#include "mpLive.h"
#include "mpNet.h"
#include "..\MiscDll\Commands.h"
#include "..\MiscDll\LogStream.h"
#include "..\FileIO\BasicChunk1.h"
////////////////////////////////////////////////////////////////////////////////////////////////////
namespace NMP
{
////////////////////////////////////////////////////////////////////////////////////////////////////
static bool bJournal = false;
static vector< vector<unsigned char> > journal;
static size_t nJournalBytes = 0;
////////////////////////////////////////////////////////////////////////////////////////////////////
bool IsJournalEnabled() { return bJournal; }
////////////////////////////////////////////////////////////////////////////////////////////////////
void JournalAdd( const unsigned char *pData, int nSize )
{
	if ( !bJournal || nSize <= 0 )
		return;
	journal.push_back( vector<unsigned char>( pData, pData + nSize ) );
	nJournalBytes += nSize;
	csSystem << "journal #" << (int)journal.size() << ": " << nSize << " bytes, crc "
		<< (int)CRC32( pData, nSize ) << endl;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
static void CmdJournal( const string &szID, const vector<wstring> &params, void *pContext )
{
	if ( !params.empty() )
	{
		if ( params[0] == L"on" ) bJournal = true;
		else if ( params[0] == L"off" ) bJournal = false;
		else if ( params[0] == L"clear" ) { journal.clear(); nJournalBytes = 0; }
	}
	csSystem << "journal " << ( bJournal ? "on" : "off" ) << ": " << (int)journal.size() << " command(s), "
		<< (int)nJournalBytes << " bytes" << endl;
}
////////////////////////////////////////////////////////////////////////////////////////////////////
} // NAMESPACE
////////////////////////////////////////////////////////////////////////////////////////////////////
using namespace NMP;
START_REGISTER(mpLive)
	REGISTER_CMD( "mp_journal", CmdJournal )
FINISH_REGISTER
