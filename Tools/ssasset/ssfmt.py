"""Silent Storm resource formats (pure Python, no dependencies).

Formats are ported from the reconstructed engine source:
  * CNetCompressor     FileIO/Cruncher.cpp     LZ codec used by packed save streams
  * CStructureSaver    FileIO/BasicChunk1.*    chunked serializer used by every resource and save
  * CFilesPackage      FileIO/FilesPackage.cpp the .res package container
"""
import struct

# ----------------------------------------------------------------------------------------------
# CNetCompressor.Unpack -- LZ77 over a 0x400 ring, bit flags interleaved with raw bytes, LSB-first
# ----------------------------------------------------------------------------------------------
class _Bits:
    __slots__ = ("d", "p", "bits", "n")

    def __init__(self, d, p):
        self.d, self.p, self.bits, self.n = d, p, 0, 0

    def bit(self):
        if self.n < 1:
            self.bits = self.d[self.p]
            self.p += 1
            self.n = 8
        r = self.bits & 1
        self.bits >>= 1
        self.n -= 1
        return r

    def read(self, k):
        while self.n < k:
            self.bits |= self.d[self.p] << self.n
            self.p += 1
            self.n += 8
        r = self.bits & ((1 << k) - 1)
        self.bits >>= k
        self.n -= k
        return r

    def byte(self):
        b = self.d[self.p]
        self.p += 1
        return b


def _match_length(b):
    if not b.bit():
        return 4 if b.bit() else 2
    if not b.bit():
        if not b.bit():
            return b.read(3) + 0xB if b.bit() else 3
        return b.read(2) + 7
    if not b.bit():
        return b.read(6) + 0x23 if b.bit() else 5
    if not b.bit():
        return 6
    return b.read(7) + 99 if b.bit() else b.read(4) + 0x13


def _match_distance(b):
    if b.bit():
        return b.read(10) + 0x162 if b.bit() else b.read(12) + 0x562
    if b.bit():
        return b.read(8) + 0x62 if b.bit() else b.read(6) + 0x22
    if not b.bit():
        return b.read(2) + 2 if b.bit() else b.read(3) + 10
    if not b.bit():
        return b.read(2) + 6
    return b.read(1) if b.bit() else b.read(4) + 0x12


def unpack(data, pos=0):
    """CNetCompressor stream ([u32 size][coded]) -> bytes."""
    left = struct.unpack_from("<I", data, pos)[0]
    b = _Bits(data, pos + 4)
    ring = bytearray(0x400)
    cur = 0
    out = bytearray()
    while left > 0:
        if b.bit() == 0:
            c = b.byte()
            out.append(c)
            ring[cur] = c
            cur = (cur + 1) & 0x3FF
            left -= 1
        else:
            ln = _match_length(b)
            dist = _match_distance(b)
            if left <= ln:
                ln = left
            for _ in range(ln):
                c = ring[(cur - dist - 1) & 0x3FF]
                out.append(c)
                ring[cur] = c
                cur = (cur + 1) & 0x3FF
            left -= ln
    return bytes(out)


# ----------------------------------------------------------------------------------------------
# CStructureSaver chunk streams
# ----------------------------------------------------------------------------------------------
def read_chunk_header(d, p, end):
    """-> (id, start, length, next) or None. id is a signed char in the engine; we return 0..255."""
    if p + 2 > end:
        return None
    cid = d[p]
    ln = d[p + 1]
    p += 2
    if ln & 1:
        if p + 3 > end:
            return None
        ln |= (d[p] << 8) | (d[p + 1] << 16) | (d[p + 2] << 24)
        p += 3
    ln >>= 1
    if p + ln > end:
        return None
    return cid, p, ln, p + ln


def iter_chunks(d, start=0, end=None):
    end = len(d) if end is None else end
    p = start
    while True:
        h = read_chunk_header(d, p, end)
        if h is None:
            return
        cid, s, ln, p = h
        yield cid, s, ln


class Node:
    """A chunk level: lazily lists sub-chunks by id (ids repeat for container elements)."""

    __slots__ = ("d", "start", "length", "_kids")

    def __init__(self, d, start=0, length=None):
        self.d = d
        self.start = start
        self.length = len(d) - start if length is None else length
        self._kids = None

    @property
    def raw(self):
        return self.d[self.start:self.start + self.length]

    def kids(self):
        if self._kids is None:
            k = {}
            for cid, s, ln in iter_chunks(self.d, self.start, self.start + self.length):
                k.setdefault(cid, []).append((s, ln))
            self._kids = k
        return self._kids

    def walks_cleanly(self):
        """True if the payload parses end-to-end as sub-chunks (vs. raw POD bytes)."""
        p, end = self.start, self.start + self.length
        if self.length == 0:
            return False
        while p < end:
            h = read_chunk_header(self.d, p, end)
            if h is None:
                return False
            p = h[3]
        return p == end

    def get(self, cid, n=1):
        lst = self.kids().get(cid)
        if not lst or n > len(lst):
            return None
        s, ln = lst[n - 1]
        return Node(self.d, s, ln)

    def all(self, cid):
        return [Node(self.d, s, ln) for s, ln in self.kids().get(cid, [])]

    def count(self, cid):
        return len(self.kids().get(cid, []))

    # POD helpers
    def i32(self, cid=None, n=1, default=0):
        node = self if cid is None else self.get(cid, n)
        if node is None or node.length < 4:
            return default
        return struct.unpack_from("<i", node.d, node.start)[0]

    def u32(self, cid=None, n=1, default=0):
        node = self if cid is None else self.get(cid, n)
        if node is None or node.length < 4:
            return default
        return struct.unpack_from("<I", node.d, node.start)[0]

    def f32(self, cid=None, n=1, default=0.0):
        node = self if cid is None else self.get(cid, n)
        if node is None or node.length < 4:
            return default
        return struct.unpack_from("<f", node.d, node.start)[0]

    def string(self, cid=None, n=1):
        node = self if cid is None else self.get(cid, n)
        return "" if node is None else node.raw.decode("latin-1")

    def wstring(self, cid=None, n=1):
        node = self if cid is None else self.get(cid, n)
        return "" if node is None else node.raw.decode("utf-16-le", "replace")

    def blob(self, cid=None, n=1):
        """DataChunkBLOB: chunk1 = size, chunk2 = bytes."""
        node = self if cid is None else self.get(cid, n)
        if node is None:
            return b""
        b = node.get(2)
        return b"" if b is None else b.raw

    def data_vector(self, cid=None, n=1):
        """DoDataVector: chunk1 = count, chunk2 = packed elements -> (count, bytes)."""
        node = self if cid is None else self.get(cid, n)
        if node is None:
            return 0, b""
        cnt = node.i32(1)
        b = node.get(2)
        return cnt, (b"" if b is None else b.raw)

    def dump(self, depth=0, max_depth=6, out=None, max_items=6):
        out = [] if out is None else out
        for cid, lst in sorted(self.kids().items()):
            for i, (s, ln) in enumerate(lst):
                if i >= max_items:
                    out.append("  " * depth + "  ... %d more #%d" % (len(lst) - max_items, cid))
                    break
                sub = Node(self.d, s, ln)
                pv = sub.raw[:16].hex()
                out.append("  " * depth + "#%d[%d] len=%d %s" % (cid, i + 1, ln, pv))
                if depth < max_depth and ln > 0 and sub.walks_cleanly():
                    sub.dump(depth + 1, max_depth, out, max_items)
        return out


class SaverStream:
    """A whole CStructureSaver stream: top chunks 4=version, 3=pack marker, 0=object table,
    2=per-object data, 1=main data."""

    def __init__(self, d):
        self.d = d
        top = {}
        for cid, s, ln in iter_chunks(d):
            top.setdefault(cid, (s, ln))
        self.top = top
        self.version = 0
        if 4 in top and top[4][1] >= 4:
            self.version = struct.unpack_from("<i", d, top[4][0])[0]
        self.packed = 3 in top and top[3][1] > 0
        self.objects_table = self._payload(0)
        self.objects_data = self._payload(2)
        self.main_data = self._payload(1)

    def _payload(self, cid):
        if cid not in self.top:
            return b""
        s, ln = self.top[cid]
        raw = self.d[s:s + ln]
        return unpack(raw) if self.packed else raw

    @property
    def main(self):
        return Node(self.main_data)

    def objects(self):
        """-> list of (type_id, server_ptr, valid) from the object table."""
        res = []
        t = self.objects_table
        for p in range(0, len(t) - 8, 9):
            tid, ptr = struct.unpack_from("<II", t, p)
            res.append((tid, ptr, t[p + 8] != 0))
        return res

    def object_nodes(self):
        """-> {server_ptr: Node of the object's own data} (per-object chunk 1 -> sub 1)."""
        res = {}
        root = Node(self.objects_data)
        for obj in root.all(1):
            ptr = obj.u32(0)
            body = obj.get(1)
            if body is not None:
                res[ptr] = body
        return res


# ----------------------------------------------------------------------------------------------
# .res packages (CFilesPackage)
# ----------------------------------------------------------------------------------------------
PACKAGE_SIGNATURES = (0x95938921, 0x96948A22)


class Package:
    def __init__(self, path):
        self.path = path
        self.f = open(path, "rb")
        sig, pos = struct.unpack("<II", self.f.read(8))
        if sig not in PACKAGE_SIGNATURES:
            raise ValueError("%s: not a Silent Storm package (signature %08x)" % (path, sig))
        self.f.seek(pos)
        header = SaverStream(self.f.read())
        files = header.main.get(1)
        self.files = {}
        if files is not None:
            keys = files.all(1)
            vals = files.all(2)
            for k, v in zip(keys, vals):
                start, length = struct.unpack_from("<II", v.d, v.start)
                self.files[k.i32()] = (start, length)

    def ids(self):
        return sorted(self.files)

    def read(self, fid):
        start, length = self.files[fid]
        self.f.seek(start)
        return self.f.read(length)

    def close(self):
        self.f.close()

    def __enter__(self):
        return self

    def __exit__(self, *a):
        self.close()


# ----------------------------------------------------------------------------------------------
# game.db (Steam/release v1): per-table columnar CDBTableDataStorage dumps
# ----------------------------------------------------------------------------------------------
def _vec_of_strings(node, wide=False):
    if node is None:
        return []
    return [(n.raw.decode("utf-16-le", "replace") if wide else n.raw.decode("latin-1")) for n in node.all(1)]


class Table:
    """One SQL table: column names per type and row-major values."""

    def __init__(self, table_id, name, body):
        self.id = table_id
        self.name = name
        self.int_cols = _vec_of_strings(body.get(6))
        self.float_cols = _vec_of_strings(body.get(7))
        self.str_cols = _vec_of_strings(body.get(8))
        self._ints = []
        ints = body.get(2)
        if ints is not None:
            for row in ints.all(1):
                cnt, raw = row.data_vector()
                self._ints.append(list(struct.unpack_from("<%di" % cnt, raw)) if cnt else [])
        self._floats = []
        fl = body.get(3)
        if fl is not None:
            for row in fl.all(1):
                cnt, raw = row.data_vector()
                self._floats.append(list(struct.unpack_from("<%df" % cnt, raw)) if cnt else [])
        self._strs = []
        st = body.get(4)
        if st is not None:
            for row in st.all(1):
                self._strs.append(_vec_of_strings(row, wide=True))

    def __len__(self):
        return len(self._ints)

    @property
    def columns(self):
        return self.int_cols + self.float_cols + self.str_cols

    def rows(self):
        for i in range(len(self._ints)):
            r = {}
            vi = self._ints[i]
            for k, c in enumerate(self.int_cols):
                r[c] = vi[k] if k < len(vi) else None
            vf = self._floats[i] if i < len(self._floats) else []
            for k, c in enumerate(self.float_cols):
                r[c] = round(vf[k], 6) if k < len(vf) else None
            vs = self._strs[i] if i < len(self._strs) else []
            for k, c in enumerate(self.str_cols):
                r[c] = vs[k] if k < len(vs) else None
            yield r


def _table_names():
    import os
    names = {}
    p = os.path.join(os.path.dirname(os.path.abspath(__file__)), "tables.txt")
    if os.path.exists(p):
        for line in open(p, encoding="ascii"):
            parts = line.split()
            if len(parts) >= 2:
                names[int(parts[0], 0) & 0xFFFFFFFF] = parts[1]
    return names


class GameDB:
    def __init__(self, path):
        d = open(path, "rb").read()
        s = SaverStream(d)
        if s.version < 1:
            raise ValueError("only the release/Steam (v1, columnar) game.db is supported")
        bodies = s.object_nodes()
        names = _table_names()
        hm = s.main.get(1)
        self.tables = {}
        for k, v in zip(hm.all(1), hm.all(2)):
            tid = k.i32() & 0xFFFFFFFF
            ptr = v.u32()
            body = bodies.get(ptr)
            if body is None:
                continue
            name = names.get(tid, "Table_%08X" % tid)
            self.tables[name] = Table(tid, name, body)

    def __getitem__(self, name):
        return self.tables[name]


# ----------------------------------------------------------------------------------------------
# Textures: .mmp (Image/mmpFormat.h) -- 24-byte header + mip chain
# ----------------------------------------------------------------------------------------------
MMP_SIGNATURE = 0x00504D4D
PIXEL_FORMATS = {1: "DXT1", 2: "DXT2", 3: "DXT3", 4: "DXT4", 5: "DXT5",
                 6: "A8R8G8B8", 7: "A4R4G4B4", 8: "R5G6B5", 9: "A1R5G5B5"}
_BPP = {1: 4, 2: 8, 3: 8, 4: 8, 5: 8, 6: 32, 7: 16, 8: 16, 9: 16}


def mmp_header(d):
    if len(d) < 24:
        return None
    sig, fmt, avg, sx, sy, mips = struct.unpack_from("<IIIiii", d, 0)
    if sig != MMP_SIGNATURE:
        return None
    return {"format": fmt, "format_name": PIXEL_FORMATS.get(fmt, "?%d" % fmt), "average_color": avg,
            "width": sx, "height": sy, "mips": mips}


def _c565(c):
    r = (c >> 11) & 31
    g = (c >> 5) & 63
    b = c & 31
    return ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))


def _dxt_color_block(d, p, out, w, x0, y0, h, dxt1):
    c0, c1, bits = struct.unpack_from("<HHI", d, p)
    a = _c565(c0)
    b = _c565(c1)
    if c0 > c1 or not dxt1:
        pal = [a + (255,), b + (255,),
               (tuple((2 * a[i] + b[i]) // 3 for i in range(3)) + (255,)),
               (tuple((a[i] + 2 * b[i]) // 3 for i in range(3)) + (255,))]
    else:
        pal = [a + (255,), b + (255,), (tuple((a[i] + b[i]) // 2 for i in range(3)) + (255,)), (0, 0, 0, 0)]
    for j in range(4):
        y = y0 + j
        if y >= h:
            break
        row = y * w
        for i in range(4):
            x = x0 + i
            if x < w:
                out[row + x] = pal[(bits >> (2 * (4 * j + i))) & 3]


def decode_mmp(d, mip=0):
    """-> (width, height, list of (r,g,b,a)) for the given mip level."""
    h = mmp_header(d)
    if h is None:
        raise ValueError("not an MMP texture")
    fmt, w, ht = h["format"], h["width"], h["height"]
    p = 24
    for _ in range(mip):
        p += w * ht * _BPP[fmt] // 8
        w, ht = max(1, w >> 1), max(1, ht >> 1)
    out = [(0, 0, 0, 0)] * (w * ht)
    if fmt in (1, 2, 3, 4, 5):
        bs = 8 if fmt == 1 else 16
        bw = (w + 3) // 4
        bh = (ht + 3) // 4
        for by in range(bh):
            for bx in range(bw):
                q = p + (by * bw + bx) * bs
                if q + bs > len(d):
                    break
                if fmt == 1:
                    _dxt_color_block(d, q, out, w, bx * 4, by * 4, ht, True)
                    continue
                _dxt_color_block(d, q + 8, out, w, bx * 4, by * 4, ht, False)
                if fmt in (2, 3):
                    alpha = struct.unpack_from("<Q", d, q)[0]
                    av = [((alpha >> (4 * k)) & 15) * 17 for k in range(16)]
                else:
                    a0, a1 = d[q], d[q + 1]
                    ab = int.from_bytes(d[q + 2:q + 8], "little")
                    if a0 > a1:
                        pal = [a0, a1] + [((6 - k) * a0 + (k + 1) * a1) // 7 for k in range(6)]
                    else:
                        pal = [a0, a1] + [((4 - k) * a0 + (k + 1) * a1) // 5 for k in range(4)] + [0, 255]
                    av = [pal[(ab >> (3 * k)) & 7] for k in range(16)]
                for j in range(4):
                    y = by * 4 + j
                    if y >= ht:
                        break
                    for i in range(4):
                        x = bx * 4 + i
                        if x < w:
                            px = out[y * w + x]
                            out[y * w + x] = (px[0], px[1], px[2], av[4 * j + i])
    elif fmt == 6:
        for k in range(w * ht):
            b, g, r, a = d[p + 4 * k:p + 4 * k + 4]
            out[k] = (r, g, b, a)
    elif fmt in (7, 8, 9):
        for k in range(w * ht):
            c = d[p + 2 * k] | (d[p + 2 * k + 1] << 8)
            if fmt == 7:
                out[k] = (((c >> 8) & 15) * 17, ((c >> 4) & 15) * 17, (c & 15) * 17, ((c >> 12) & 15) * 17)
            elif fmt == 8:
                out[k] = _c565(c) + (255,)
            else:
                r, g, b = (c >> 10) & 31, (c >> 5) & 31, c & 31
                out[k] = ((r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 3) | (b >> 2), 255 if c & 0x8000 else 0)
    else:
        raise ValueError("unsupported pixel format %d" % fmt)
    return w, ht, out


def png_bytes(w, h, pixels):
    """RGBA pixel list -> PNG file bytes (stdlib zlib only)."""
    import zlib
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        for r, g, b, a in pixels[y * w:(y + 1) * w]:
            raw += bytes((r, g, b, a))

    def chunk(t, body):
        c = struct.pack(">I", len(body)) + t + body
        return c + struct.pack(">I", zlib.crc32(t + body) & 0xFFFFFFFF)

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


# ----------------------------------------------------------------------------------------------
# Geometry (Main/GObjectInfo.cpp CObjectInfoLoader): 1=vertices, 2=polygon indices,
# 3=polygon offsets (fans), 5=bone weights
# ----------------------------------------------------------------------------------------------
def decode_geometry(d):
    s = SaverStream(d)
    m = s.main
    cnt, raw = m.data_vector(1)
    verts = []
    for k in range(cnt):
        v = struct.unpack_from("<15f", raw, k * 60)   # pos3 normal3 tex2 texU3 texV3 + DWORD color
        color = struct.unpack_from("<I", raw, k * 60 + 56)[0]
        verts.append({"pos": v[0:3], "normal": v[3:6], "uv": v[6:8], "color": color})
    n, raw = m.data_vector(2)
    indices = list(struct.unpack_from("<%dH" % n, raw)) if n else []
    n, raw = m.data_vector(3)
    polys = list(struct.unpack_from("<%dH" % n, raw)) if n else []
    tris = []
    # SPolygonIndices::GetTriangles: polygons are fans; polys holds cumulative end offsets
    i1, i2, poly = 0, 2, 1
    while poly < len(polys) and i2 < len(indices):
        tris.append((indices[i1], indices[i2 - 1], indices[i2]))
        i2 += 1
        if i2 == polys[poly]:
            i1 = i2
            i2 = i1 + 2
            poly += 1
    weights = []
    n, raw = m.data_vector(5)
    for k in range(n):
        weights.append(struct.unpack_from("<fii", raw, k * 12))   # weight, vertex, bone
    return {"vertices": verts, "triangles": tris, "weights": weights}


def geometry_to_obj(geom, name="mesh", mtl=None):
    lines = ["# Silent Storm geometry exported by ssasset"]
    if mtl:
        lines.append("mtllib %s" % mtl)
    lines.append("o %s" % name)
    for v in geom["vertices"]:
        x, y, z = v["pos"]
        lines.append("v %.6f %.6f %.6f" % (x, z, -y))          # Z-up -> Y-up
    for v in geom["vertices"]:
        lines.append("vt %.6f %.6f" % (v["uv"][0], 1.0 - v["uv"][1]))
    for v in geom["vertices"]:
        x, y, z = v["normal"]
        lines.append("vn %.6f %.6f %.6f" % (x, z, -y))
    if mtl:
        lines.append("usemtl %s" % name)
    for a, b, c in geom["triangles"]:
        lines.append("f %d/%d/%d %d/%d/%d %d/%d/%d" % (a + 1, a + 1, a + 1, b + 1, b + 1, b + 1, c + 1, c + 1, c + 1))
    return "\n".join(lines) + "\n"
