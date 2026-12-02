# ssasset — Silent Storm asset extractor & item catalog

Pure Python 3.8+ (no packages to install). Works on the Steam/GOG game folder (the one with
`game.db` and `res\`), on the Nival dev tree (`Complete\`, loose files) and on unpacked folders.

```bat
cd Tools\ssasset
python ssasset.py info    "F:\SteamLibrary\steamapps\common\Silent Storm"
python ssasset.py catalog "F:\SteamLibrary\steamapps\common\Silent Storm" out\catalog
python ssasset.py db      "F:\SteamLibrary\steamapps\common\Silent Storm" out\db
python ssasset.py model   "F:\SteamLibrary\steamapps\common\Silent Storm" out\models "Colt M1911"
python ssasset.py unpack  "F:\SteamLibrary\steamapps\common\Silent Storm" out\raw --res Geometries --convert
```

| Command | Output |
|---|---|
| `info` | packages with file counts, every game.db table with row/column counts |
| `catalog` | `index.html` + `data.js`: offline item browser — inventory icons rendered the way the game draws them, weapons table (damage, range, snap/aimed AP, magazine, ammo, reload, weight), 3D view with orbit, PNG icon / OBJ export |
| `db` | every game.db table as UTF-8 CSV + `schema.json` |
| `model` | one geometry (by id) or item (by name) as OBJ + MTL + PNG texture |
| `unpack` | raw resource files from `.res` packages; `--convert` writes textures as PNG and geometries as OBJ (file names include the database name) |

## Formats (ported from the reconstructed engine source)

- **`.res` package** (`FileIO/FilesPackage.cpp`): `u32 signature (0x95938921 / Steam 0x96948A22)`,
  `u32 index offset`, blobs, then the index — a `CStructureSaver` stream holding
  `hash_map<file id, {u32 start, u32 length}>`. Each blob equals the loose file `<Package>\<id>`.
- **`CStructureSaver`** (`FileIO/BasicChunk1.*`): chunks `[u8 id][u8 len<<1 | u32 len<<1|1][data]`;
  top level 4 = version, 3 = pack marker, 0 = object table, 2 = object data, 1 = main data. Packed
  streams use `CNetCompressor` (`FileIO/Cruncher.cpp`, LZ over a 1 KB ring) — implemented in `ssfmt.unpack`.
- **Textures** (`Image/mmpFormat.h`): `MMP\0` header (format, average colour, size, mip count) +
  mips in DXT1/3/5, A8R8G8B8, A4R4G4B4, R5G6B5, A1R5G5B5.
- **Geometry** (`Main/GObjectInfo.cpp`): 1 = vertices (pos, normal, uv, tangents, colour; 60 bytes),
  2 = polygon indices, 3 = polygon end offsets (fans), 5 = bone weights.
- **game.db** (Steam v1, `ADOImport/BasicDB.cpp`): one columnar `CDBTableDataStorage` per SQL table
  (int/float/string columns), keyed by the table ids in `tables.txt` (from `REGISTER_DATABASE_CLASS`).

Item → model chain: `RPGItems.ModelID` → `ModelTemplates` → `Models.TemplateID` → `GeometryID` +
`Material0` (`MaterialTemplates`) → `Materials.TemplateID` → `TextureID`.

Inventory icons are not images: each item has three cameras in `RPGItems` (normal / hand slot /
ammo). The game renders the model with a full-screen 1024×768 projection (horizontal FOV 60) and
shows the centre crop the size of the item's cells (`Main/UIWrap.cpp`, `Main/iCommonUI.cpp`). The
catalog does the same in WebGL. Weapon damage = ammo minimum × `DamageMod`..`DamageModMax` %, aimed
AP = `ShotAP + Targeting` (`CUnit::GetWeaponAP`); burst AP depends on the soldier (max AP ÷ RoF).

## Known gaps / TODO
- Multi-material models use `Material0` only; skinned characters are shown in bind pose.
- Animations, heads (FaceGen), terrain, buildings and sounds are extracted raw but not converted.
- Item costs are 0 in `RPGItems`; prices come from the store logic.
