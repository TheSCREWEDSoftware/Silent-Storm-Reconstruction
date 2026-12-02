# Multiplayer (screwed fork)

Silent Storm ships a hidden hotseat mode (up to 4 squads of up to 6 soldiers, optional AI squads,
maps 4412 / 4413 / 4414 — the same maps the main-menu demo uses). This fork exposes it and adds
network play on top of it.

## How to play

### Hotseat (one PC)
Main menu → **Multiplayer**. Pick a side and a squad for each row ("Team" button), set the tech
level, tick **AI** for computer squads, keep map `4412` (or type `4413` / `4414`) → **Next**.

### Network PvP (2–4 PCs)
Everyone needs the **same `Game.exe` build, `game.db` and active mods** — the handshake refuses
anything else.

> **Only play with people you trust.** Turns travel as save-game snapshots that your game loads;
> the save loader was never designed to resist deliberately malformed data.

1. Open the console with `~` (it unlocks automatically once you are in a session; before that,
   use the retail unlock: add `wirbelwind` to `cfg\autoexec.cfg`, or type it in the console).
2. Everyone: `mp_name YourName`
3. Host: `mp_host` (TCP port 24680, forward it on the router for internet play; `mp_host 30000`
   for another port).
4. Others: `mp_join <host IP>` (or `mp_join <host IP> 30000`). `mp_status` lists players.
5. Host: main menu → **Multiplayer**. Row 1 is the host, row 2 is the first player who joined,
   row 3 the second, row 4 the third (rows are pre-named after the players). The host sets up
   every row, then **Next**.
6. Chat with `say <text>` in the console at any time.

When your turn comes, the whole battle is sent to your PC ("Your turn."). While someone else plays
you see the last state and can only use the console and the menu. Loading saves is disabled during
a network match.

### Co-op vs AI
Console `mp_coop 1` before pressing **Next**: every human row becomes one allied side (shared
vision), every **AI** row the enemy side. Works in hotseat and over the network.

## Console reference

| Command | |
|---|---|
| `mp_name <name>` | your player name (saved in config) |
| `mp_host [port]` | host a session |
| `mp_join <addr> [port]` | join a session |
| `mp_leave` | leave / close the session |
| `mp_status` | players and pings |
| `say <text>` | chat |
| `mp_coop 0/1` | co-op teams for the next match |
| `mp_journal [on/off/clear]` | (dev) record human commands — live-play probe |
| `mp_checksum` | (dev) CRC of the current world — determinism probe |

## How it works

| Piece | Where |
|---|---|
| Session layer (TCP star, host relays, handshake = protocol + exe + game.db + mods CRC) | `Main/mpNet.*`, test: `Tests/mpnet/run.sh` |
| Console commands, chat, per-frame pump from `NMainLoop::StepApp` | `Main/mpGame.*` |
| PvP v1 turn transfer | `Main/mpTurn.*`, hooks in `iMission.cpp`, `iMissionUI.cpp`, `iMultiPlayerMenu.cpp` |
| Live-play probes | `Main/mpLive.*`, `CMission::Command`, `CMission::GetWorldChecksum` |
| Co-op teams | `Main/mpCoop.*`, `CWorld::GetDiplomacyState`, hotseat end check |

Save data: `CGlobalPlayer` gained `nNetOwner` (tag 100) and `nCoopTeam` (tag 101). Both are
outside the retail tag range, so retail saves load with the defaults (-1 / 0 = retail behaviour).

**Turn transfer (PvP v1).** Exactly one machine — the *holder* — simulates the match. When control
passes (new turn *or* interrupt) to a team whose `nNetOwner` is another peer, and the world is idle
(`!IsActionExecuted && !IsSequence && IsPlayerTurn`), the holder writes a full snapshot with
`CICSaveFile` (the same stream as `restart.sav`) and broadcasts it. The owner loads it with
`CICLoadFile` and becomes the holder; the others load it and watch. AI squads are simulated by
whoever holds the match. If a peer drops, the holder takes its squad over; if the peer drops *during
its own turn* the host resumes from the last state it received (that turn's moves are lost); if the
session is lost the match continues as local hotseat. A match with ≥2 parties is always turn-based
(`IsTBSRealTimeModePossible` forbids real time when `nPartiesAdded > 1`), so turns are discrete.

## Phase 4 — live PvP (design, next steps)

Goal: watch the opponent's turn as it happens and drop the per-turn snapshot.

1. **Measure determinism first** (probes are in): host and client load the same snapshot, both
   run `mp_checksum` — the values must match. Then the holder plays a few moves with
   `mp_journal on`; replaying them on the other machine must give the same checksum.
   Known risks: x87 float state differences, `GetTickCount`-driven code paths, unordered containers
   iterated in pointer order, AI path caches, physics/debris.
2. **Replicate commands**: send each journal entry (`MSG_GAME_FIRST+2`) to all peers; spectators
   deserialize and push it through the same commander. The RNG is the engine's seedable ISAAC
   generator, so equal state + equal commands should give equal results.
3. **Checksum each turn end**, and on mismatch fall back to the v1 snapshot (already implemented)
   to resync.
4. Interrupts then cost nothing (no transfer).

## Phase 5 — co-op (done: sequential co-op) / next

- Done: allied human squads vs AI, shared vision, side-based end condition (`mp_coop 1`).
- Next: simultaneous allied turns (both humans act in the same player phase) needs live
  replication (phase 4) with two command sources — out of reach of the snapshot model.
- Campaign co-op (global map, base, shared inventory) — stretch goal.

## Known limitations / TODO

- The host sets up every squad (the hotseat screen is host-side). Client-side squad picking needs a
  lobby message flow.
- Chat is the console (`say`); a proper chat box and an on-screen "waiting for X" overlay are TODO.
- Caption "Multiplayer" in the main menu is not localized (no DB string exists).
