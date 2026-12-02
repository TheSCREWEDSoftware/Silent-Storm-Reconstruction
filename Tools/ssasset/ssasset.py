#!/usr/bin/env python3
"""Silent Storm asset tool -- extract, convert and browse game resources.

Pure Python 3.8+ (no dependencies). Point it at a game folder (the one holding game.db and res\\).

  python ssasset.py info    "C:\\...\\Silent Storm"
  python ssasset.py db      "C:\\...\\Silent Storm" out\\db            # every game.db table as CSV + schema.json
  python ssasset.py unpack  "C:\\...\\Silent Storm" out\\raw [--res Textures Geometries] [--convert]
  python ssasset.py model   "C:\\...\\Silent Storm" out\\models <geometry id | item name>
  python ssasset.py catalog "C:\\...\\Silent Storm" out\\catalog [--limit N]   # items/weapons browser

--convert turns textures into PNG and geometries into OBJ while unpacking.
The catalog writes index.html + data.js: open index.html in any browser (works offline).
"""
import argparse
import base64
import csv
import json
import os
import shutil
import struct
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import ssfmt  # noqa: E402


# ----------------------------------------------------------------------------------------------
class Game:
    def __init__(self, root):
        self.root = root
        self.res_dir = os.path.join(root, "res")
        if not os.path.isfile(os.path.join(root, "game.db")):
            sys.exit("game.db not found in %s -- point the tool at the game folder" % root)
        self._db = None
        self._packages = {}

    @property
    def db(self):
        if self._db is None:
            t = time.time()
            print("reading game.db ...", flush=True)
            self._db = ssfmt.GameDB(os.path.join(self.root, "game.db"))
            print("  %d tables in %.1fs" % (len(self._db.tables), time.time() - t))
        return self._db

    def packages(self):
        if not os.path.isdir(self.res_dir):
            return []
        return sorted(f[:-4] for f in os.listdir(self.res_dir) if f.lower().endswith(".res"))

    def package(self, name):
        if name not in self._packages:
            path = os.path.join(self.res_dir, name + ".res")
            self._packages[name] = ssfmt.Package(path) if os.path.isfile(path) else None
        return self._packages[name]

    def read(self, package, fid):
        p = self.package(package)
        if p is not None and fid in p.files:
            return p.read(fid)
        # loose-file layout (Nival dev tree "Complete\\<Package>\\<id>", unpacked folders)
        loose = os.path.join(self.root, package, str(fid))
        if os.path.isfile(loose):
            with open(loose, "rb") as f:
                return f.read()
        return None

    def index(self, table):
        return {r["ID"]: r for r in self.db[table].rows()}


def safe_name(s):
    s = "".join(c if c.isalnum() or c in "-_. " else "_" for c in (s or "")).strip()
    return s[:80] or "unnamed"


# ----------------------------------------------------------------------------------------------
def cmd_info(g, a):
    print("game folder:", g.root)
    for name in g.packages():
        p = g.package(name)
        size = os.path.getsize(p.path)
        print("  %-16s %6d files  %8.1f MB" % (name, len(p.files), size / 1048576))
    db = g.db
    print("game.db tables:")
    for name in sorted(db.tables):
        t = db.tables[name]
        print("  %-36s %6d rows  %d columns" % (name, len(t), len(t.columns)))


def cmd_db(g, a):
    os.makedirs(a.out, exist_ok=True)
    schema = {}
    for name, t in sorted(g.db.tables.items()):
        path = os.path.join(a.out, name + ".csv")
        with open(path, "w", newline="", encoding="utf-8-sig") as f:
            w = csv.DictWriter(f, fieldnames=t.columns)
            w.writeheader()
            for r in t.rows():
                w.writerow(r)
        schema[name] = {"id": "0x%08X" % t.id, "rows": len(t), "int": t.int_cols, "float": t.float_cols,
                        "string": t.str_cols}
    with open(os.path.join(a.out, "schema.json"), "w", encoding="utf-8") as f:
        json.dump(schema, f, indent=1)
    print("wrote %d tables to %s" % (len(schema), a.out))


def convert_blob(package, fid, data, out_dir, names):
    base = os.path.join(out_dir, "%d" % fid)
    nice = names.get(fid)
    if nice:
        base += "_" + safe_name(nice)
    if package in ("Textures", "LRTextures") and ssfmt.mmp_header(data):
        w, h, px = ssfmt.decode_mmp(data)
        open(base + ".png", "wb").write(ssfmt.png_bytes(w, h, px))
        return True
    if package == "Geometries":
        try:
            geom = ssfmt.decode_geometry(data)
        except Exception:
            return False
        if geom["vertices"]:
            open(base + ".obj", "w").write(ssfmt.geometry_to_obj(geom, safe_name(nice or str(fid))))
            return True
    return False


def cmd_unpack(g, a):
    wanted = a.res or g.packages()
    names_by_pkg = {}
    if a.convert:
        for pkg, table in (("Textures", "Textures"), ("LRTextures", "Textures"), ("Geometries", "Geometries")):
            if pkg in wanted:
                names_by_pkg[pkg] = {r["ID"]: r.get("UserName") for r in g.db[table].rows()}
    for name in wanted:
        p = g.package(name)
        if p is None:
            print("no package", name)
            continue
        out = os.path.join(a.out, name)
        os.makedirs(out, exist_ok=True)
        n = conv = 0
        for fid in p.ids():
            data = p.read(fid)
            if a.convert:
                try:
                    if convert_blob(name, fid, data, out, names_by_pkg.get(name, {})):
                        conv += 1
                        n += 1
                        continue
                except Exception as e:
                    print("  %s/%d: %s" % (name, fid, e))
            open(os.path.join(out, str(fid)), "wb").write(data)
            n += 1
        print("%-14s %d files (%d converted) -> %s" % (name, n, conv, out))


# ----------------------------------------------------------------------------------------------
# model resolution: item -> model template -> model -> geometry + material template -> texture
class ModelResolver:
    def __init__(self, g):
        self.g = g
        self.models_by_template = {}
        for r in g.db["Models"].rows():
            self.models_by_template.setdefault(r["TemplateID"], []).append(r)
        self.materials_by_template = {}
        for r in g.db["Materials"].rows():
            self.materials_by_template.setdefault(r["TemplateID"], []).append(r)
        self.geometries = g.index("Geometries")

    def model(self, template_id):
        lst = self.models_by_template.get(template_id)
        if not lst:
            return None
        return max(lst, key=lambda r: r["RndWeight"] or 0)

    def texture_of(self, material_template):
        lst = self.materials_by_template.get(material_template)
        if not lst:
            return 0
        return max(lst, key=lambda r: r["RndWeight"] or 0)["TextureID"]


def export_model(g, res, geometry_id, texture_id, out_dir, name):
    data = g.read("Geometries", geometry_id)
    if not data:
        print("geometry %d not found" % geometry_id)
        return
    geom = ssfmt.decode_geometry(data)
    base = safe_name(name)
    mtl = None
    if texture_id:
        tex = g.read("Textures", texture_id)
        if tex and ssfmt.mmp_header(tex):
            w, h, px = ssfmt.decode_mmp(tex)
            open(os.path.join(out_dir, base + ".png"), "wb").write(ssfmt.png_bytes(w, h, px))
            mtl = base + ".mtl"
            with open(os.path.join(out_dir, mtl), "w") as f:
                f.write("newmtl %s\nKd 1 1 1\nmap_Kd %s.png\nmap_d %s.png\n" % (base, base, base))
    with open(os.path.join(out_dir, base + ".obj"), "w") as f:
        f.write(ssfmt.geometry_to_obj(geom, base, mtl))
    print("wrote %s.obj (%d vertices, %d triangles)%s" % (os.path.join(out_dir, base), len(geom["vertices"]),
                                                         len(geom["triangles"]), " + texture" if mtl else ""))


def cmd_model(g, a):
    os.makedirs(a.out, exist_ok=True)
    res = ModelResolver(g)
    if a.what.isdigit():
        gid = int(a.what)
        geo = res.geometries.get(gid, {})
        export_model(g, res, gid, 0, a.out, geo.get("UserName") or "geometry_%d" % gid)
        return
    strings = g.index("Strings")
    for it in g.db["RPGItems"].rows():
        nm = strings.get(it["NameID"], {}).get("String", "").strip()
        if a.what.lower() in (it["UserName"] or "").lower() or a.what.lower() in nm.lower():
            m = res.model(it["ModelID"])
            if m:
                export_model(g, res, m["GeometryID"], res.texture_of(m["Material0"]), a.out, nm or it["UserName"])
            return
    print("no item matching", a.what)


# ----------------------------------------------------------------------------------------------
CAMERA_KEYS = ("AnchorX", "AnchorY", "AnchorZ", "Distance", "Yaw", "Pitch", "Roll", "FOV")


def build_catalog(g, limit=0):
    db = g.db
    res = ModelResolver(g)
    strings = g.index("Strings")

    def s(i):
        return (strings.get(i, {}).get("String") or "").strip()

    weapons = {r["ItemID"]: r for r in db["RPGWeapons"].rows()}
    melee = {r["ItemID"]: r for r in db["RPGMeleeWeapons"].rows()}
    grenades = {r["ItemID"]: r for r in db["RPGGrenades"].rows()}
    clips = g.index("RPGClips")
    clip_by_item = {r["ItemID"]: r for r in clips.values()}
    ammos = list(db["RPGAmmos"].rows())
    ammo_by_id = {r["ID"]: r for r in ammos}
    wtypes = g.index("RPGWeaponTypes")

    def default_ammo(clip):
        if not clip:
            return None
        a = ammo_by_id.get(clip["DefaultAmmo"])
        if a and a["AmmoGroup"] == clip["AmmoGroup"]:
            return a
        return next((x for x in ammos if x["AmmoGroup"] == clip["AmmoGroup"]), a)

    items, meshes, textures = [], {}, {}
    for it in db["RPGItems"].rows():
        if limit and len(items) >= limit:
            break
        e = {"id": it["ID"], "key": it["UserName"], "name": s(it["NameID"]) or it["UserName"],
             "type": it["SubType"] or "Other", "size": [it["SizeX"], it["SizeY"]],
             "weight": it["Weight"], "desc": s(it["DescrID"])}
        for prefix, label in (("Camera", "normal"), ("SlotCamera", "slot"), ("AmmoCamera", "ammo")):
            cam = [it[prefix + k] for k in CAMERA_KEYS]
            if cam[3]:
                e.setdefault("cameras", {})[label] = cam
        w = weapons.get(it["ID"])
        if w:
            clip = clips.get(w["InnerClip"])
            am = default_ammo(clip)
            st = {"range": w["MaxRange"], "reloadAP": w["ReloadAP"], "rof": w["RoF"],
                  "quality": w["Quality"], "scope": w["Scope"], "silencer": w["Silencer"],
                  "weaponType": (wtypes.get(w["WeaponTypeID"]) or {}).get("UserName", "")}
            if w["SnapShot"]:
                st["snapAP"] = w["ShotAP"]
            if w["AimedShot"] or w["CarefulShot"]:
                st["aimAP"] = w["ShotAP"] + w["Targeting"]       # CUnit::GetWeaponAP
            if w["ShortBurst"] or w["LongBurst"]:
                st["burst"] = "/".join(x for x, f in (("short", w["ShortBurst"]), ("long", w["LongBurst"])) if f)
            # revolvers etc. hold InnerClipAmmoQuantity rounds; the clip record is the ammo box
            if w["InnerClipAmmoQuantity"] and w["InnerClipAmmoQuantity"] > 0:
                st["mag"] = w["InnerClipAmmoQuantity"]
            elif clip:
                st["mag"] = clip["Quantity"]
            if am:
                # damage = ammo minimum scaled by the weapon's DamageMod..DamageModMax (matches the
                # values players quote, e.g. Colt M1911 .45 ACP 37 -> 33..38)
                st["damage"] = [am["DmgMin"] * w["DamageMod"] // 100, am["DmgMin"] * w["DamageModMax"] // 100]
                st["ammo"] = s(am["NameID"]) or am["UserName"]
            e["weapon"] = st
            if st["weaponType"]:
                e["type"] = st["weaponType"]     # Pistol / Rifle / SMG / MG ... instead of "2HWeapon"
        m = melee.get(it["ID"])
        if m:
            e["melee"] = {"damage": [m["DmgMin"], m["DmgMax"]], "ap": [m["MinAP"], m["MaxAP"]],
                          "throwing": m["Throwing"]}
        gr = grenades.get(it["ID"])
        if gr:
            e["grenade"] = {"wave": [gr["WaveDmgMin"], gr["WaveDmgMax"]], "radius": gr["WaveRadius"],
                            "fragments": gr["FragmentNumber"], "fragmentDamage": [gr["FragmentDmgMin"], gr["FragmentDmgMax"]]}
        c = clip_by_item.get(it["ID"])
        if c:
            am = default_ammo(c)
            e["clip"] = {"rounds": c["Quantity"], "ammo": (s(am["NameID"]) or am["UserName"]) if am else ""}
        model = res.model(it["ModelID"])
        if model:
            gid, tid = model["GeometryID"], res.texture_of(model["Material0"])
            e["mesh"], e["texture"] = gid, tid
            if gid not in meshes:
                meshes[gid] = mesh_payload(g, gid)
            if tid and tid not in textures:
                textures[tid] = texture_payload(g, tid)
        items.append(e)
        if len(items) % 50 == 0:
            print("  %d items ..." % len(items), flush=True)
    return {"items": items, "meshes": {k: v for k, v in meshes.items() if v},
            "textures": {k: v for k, v in textures.items() if v}, "generated": time.strftime("%Y-%m-%d %H:%M")}


def _b64(fmt, values):
    return base64.b64encode(struct.pack("<%d%s" % (len(values), fmt), *values)).decode("ascii")


def mesh_payload(g, gid):
    data = g.read("Geometries", gid)
    if not data:
        return None
    try:
        geom = ssfmt.decode_geometry(data)
    except Exception:
        return None
    if not geom["vertices"] or not geom["triangles"]:
        return None
    pos, nrm, uv = [], [], []
    for v in geom["vertices"]:
        pos += v["pos"]
        nrm += v["normal"]
        uv += v["uv"]
    idx = [i for t in geom["triangles"] for i in t]
    return {"p": _b64("f", pos), "n": _b64("f", nrm), "t": _b64("f", uv), "i": _b64("H", idx)}


def texture_payload(g, tid):
    data = g.read("Textures", tid)
    if not data or not ssfmt.mmp_header(data):
        return None
    try:
        w, h, px = ssfmt.decode_mmp(data)
    except Exception:
        return None
    return "data:image/png;base64," + base64.b64encode(ssfmt.png_bytes(w, h, px)).decode("ascii")


def cmd_catalog(g, a):
    os.makedirs(a.out, exist_ok=True)
    t = time.time()
    cat = build_catalog(g, a.limit)
    with open(os.path.join(a.out, "data.js"), "w", encoding="utf-8") as f:
        f.write("window.SS_DATA = ")
        json.dump(cat, f, separators=(",", ":"), ensure_ascii=False)
        f.write(";\n")
    shutil.copy(os.path.join(HERE, "viewer.html"), os.path.join(a.out, "index.html"))
    print("catalog: %d items, %d meshes, %d textures in %.0fs -> %s" % (
        len(cat["items"]), len(cat["meshes"]), len(cat["textures"]), time.time() - t,
        os.path.join(a.out, "index.html")))


# ----------------------------------------------------------------------------------------------
def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("info"); p.add_argument("game")
    p = sub.add_parser("db"); p.add_argument("game"); p.add_argument("out")
    p = sub.add_parser("unpack"); p.add_argument("game"); p.add_argument("out")
    p.add_argument("--res", nargs="*", help="package names (default: all)")
    p.add_argument("--convert", action="store_true", help="textures -> PNG, geometries -> OBJ")
    p = sub.add_parser("model"); p.add_argument("game"); p.add_argument("out"); p.add_argument("what")
    p = sub.add_parser("catalog"); p.add_argument("game"); p.add_argument("out")
    p.add_argument("--limit", type=int, default=0)
    a = ap.parse_args()
    g = Game(a.game)
    {"info": cmd_info, "db": cmd_db, "unpack": cmd_unpack, "model": cmd_model, "catalog": cmd_catalog}[a.cmd](g, a)


if __name__ == "__main__":
    main()
