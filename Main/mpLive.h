#ifndef __A5_MP_LIVE_H_
#define __A5_MP_LIVE_H_
#if _MSC_VER > 1000
#pragma once
#endif // _MSC_VER > 1000
////////////////////////////////////////////////////////////////////////////////////////////////////
// screwed: PvP v2 (live) scaffolding -- see Docs/Multiplayer.md "Phase 4".
//
// Live play replaces the per-turn world snapshot with replication of the commands a human gives
// (CMission::Command), executed on every peer in the same order. That only works if the
// simulation is deterministic across machines, so this module provides the two probes needed to
// find out before building on it:
//   * a command journal: every human command is serialized (same CStructureSaver stream as a save)
//     -- this is exactly the payload live play would send;
//   * a world checksum: CRC of the serialized world (no UI/camera), comparable across machines.
//
// Console:
//   mp_journal [on|off|clear]   record human commands (default off; prints count/bytes)
//   mp_checksum                 print the CRC of the current mission's world
////////////////////////////////////////////////////////////////////////////////////////////////////
namespace NMP
{
////////////////////////////////////////////////////////////////////////////////////////////////////
bool IsJournalEnabled();
void JournalAdd( const unsigned char *pData, int nSize );
////////////////////////////////////////////////////////////////////////////////////////////////////
} // NAMESPACE
////////////////////////////////////////////////////////////////////////////////////////////////////
#endif
