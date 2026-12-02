# Sentinels QoL as options (plan)

Goal: bring Silent Storm: Sentinels' quality-of-life changes to the Silent Storm reconstruction as
individual **opt-in options** (default = retail Silent Storm behaviour), so purists and Sentinels
fans can both play.

## Mechanism
Each option is a saved console variable registered next to the code it changes, e.g.

```cpp
static bool bQoLExample = false;
START_REGISTER(qolExample)
	REGISTER_VAR_EX( "qol_example", NGlobal::VarBoolHandler, &bQoLExample, 0, true )  // saved to config.cfg
FINISH_REGISTER
```

so `qol_example 1` in the console or `cfg\autoexec.cfg` turns it on. A later step can surface the
`qol_*` variables in the Options screen.

## Sources for the list
1. **Sentinels source code** — on nival/Silent-Storm issue #3 a user ("Novik") states they hold
   the full S3 (Sentinels) sources (game, SDK, tools) and asks whether they are needed. With them the
   changes can be ported directly instead of reverse-engineered.
2. **Sentinels binary** (`Sentinels.exe`, installed next to this repo's game) — the reconstruction
   already cross-references it in a few places (`iGameStates.cpp` pose handling, widescreen
   `gfx_resolution`, `LSHead.cpp`).
3. **Sentinels 1.1 patch notes** (`Docs/readme_patch_1.1.txt` in the Sentinels install) — mostly
   bug fixes, worth checking one by one against Silent Storm.

Already in the reconstruction (always on): all resolutions / widescreen like Sentinels.

## Status
Waiting for the list of wanted Sentinels changes (TODO(ask)).
