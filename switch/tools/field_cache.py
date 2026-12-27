"""Prepare a local UnityFS cache for the Switch port's baked tower scenery.

Requires UnityPy 1.25.4, numpy and a Bunker checkout. Give --assets the
assetbundle directory containing 3d/background/unique. The SD path is the
game directory, e.g. sdcard/switch/nier_nx. Source files are read-only.
"""

from __future__ import annotations

import argparse
import collections
import copy
import hashlib
import json
import os
import sys
import tempfile
import zlib
from pathlib import Path

import numpy as np
import UnityPy
from UnityPy.streams import EndianBinaryReader

# Only the layouts verified on the installed release. Other scenes can use
# skinned parts, interactable renderers and entirely different hierarchies.
SCENES = ("tw001004", "tw001008", "tw002001")
LIMIT = 65535


class Unsupported(ValueError):
    """Source scene is incompatible with this transformation."""


def check(ok, message):
    if not ok:
        raise Unsupported(message)


def unity_crc(bundle, data):
    """Unity checks the unpacked UnityFS blocks, including file padding."""
    reader = EndianBinaryReader(data, endian=">")
    check(reader.read_string_to_null() == "UnityFS", "expected UnityFS")
    reader.read_u_int()
    reader.read_string_to_null()
    reader.read_string_to_null()
    _, content = bundle.read_fs(reader)
    return zlib.crc32(content.bytes)


def union(bounds):
    center, extent = {}, {}
    for axis in "xyz":
        low = min(b["m_Center"][axis] - b["m_Extent"][axis] for b in bounds)
        high = max(b["m_Center"][axis] + b["m_Extent"][axis] for b in bounds)
        center[axis] = (low + high) * 0.5
        extent[axis] = (high - low) * 0.5 + 0.001  # conservative after float32 rounding
    return {"m_Center": center, "m_Extent": extent}


def local(ref):
    return ref["m_PathID"] if ref["m_FileID"] == 0 else None


def game_id(component):
    return local(component["m_GameObject"])


def refs(node):
    """All local object references in a serialized component."""
    if isinstance(node, dict):
        if "m_FileID" in node and "m_PathID" in node:
            if local(node):
                yield local(node)
        else:
            for item in node.values():
                yield from refs(item)
    elif isinstance(node, (list, tuple)):
        for item in node:
            yield from refs(item)


def table(scene, kind):
    return {obj.path_id: obj.read_typetree() for obj in scene.objects.values() if obj.type.name == kind}


def scene_files(bundle):
    check(len(bundle.files) == 2, "unexpected number of serialized files")
    shared, scene = bundle.files.values()
    check(scene.externals[0].path.rsplit("/", 1)[-1] == shared.name, "unknown shared assets")
    return shared, scene


def renderer_settings(renderer):
    # Lightmap UVs have already had the scale and offset applied by Unity's
    # static batching. The lightmap index and the actual UV bytes must match
    # the original assignments. Keep all other draw and shadow state.
    ignore = {"m_GameObject", "m_StaticBatchInfo", "m_LightmapTilingOffset"}
    return json.dumps({k: v for k, v in renderer.items() if k not in ignore}, sort_keys=True)


def mesh_layout(mesh):
    v = mesh["m_VertexData"]
    check(mesh["m_Name"].startswith("Combined Mesh (root: scene)"), "non-static mesh")
    check(not mesh["m_StreamData"]["size"] and not mesh["m_MeshCompression"]
          and not mesh["m_IndexFormat"] and not mesh["m_BindPose"], "unsupported vertex storage")
    check(0 < v["m_VertexCount"] <= LIMIT, "unexpected vertex count")
    stride, rem = divmod(len(v["m_DataSize"]), v["m_VertexCount"])
    check(not rem and stride in (44, 48) and all(c["stream"] == 0 for c in v["m_Channels"]),
          "unknown vertex layout")
    return stride, json.dumps(v["m_Channels"], sort_keys=True)


class Scene:
    def __init__(self, bundle):
        self.shared, self.file = scene_files(bundle)
        self.games = table(self.file, "GameObject")
        self.transforms = table(self.file, "Transform")
        self.renderers = table(self.file, "MeshRenderer")
        self.filters = {game_id(f): (key, f) for key, f in table(self.file, "MeshFilter").items()}
        self.meshes = table(self.file, "Mesh")
        self.appearances = collections.defaultdict(set)
        self.portals = {}
        self.occlusion = table(self.file, "OcclusionCullingSettings")
        self.protected = set()
        self.materials = table(self.shared, "Material")
        # Merge only renderers affected by exactly the same portal switches.
        # Other references to a renderer, filter, transform or its object
        # exclude that component (for example ActorAccessor or animations).
        for obj in self.file.objects.values():
            if obj.type.name in {"GameObject", "Transform", "MeshRenderer", "MeshFilter", "Mesh",
                                 "OcclusionCullingSettings"}:
                continue
            data = obj.read_typetree()
            if obj.type.name == "MonoBehaviour" and "_renderers" in data:
                script = data["m_Script"]
                if (script["m_FileID"] == 1 and
                        self.shared.objects[script["m_PathID"]].read_typetree()["m_ClassName"] == "GimmickOcclusionPortal"):
                    self.portals[obj.path_id] = data
                    for ref in data["_renderers"]:
                        self.appearances[local(ref)].add(obj.path_id)
                    data = {k: v for k, v in data.items() if k != "_renderers"}
            self.protected.update(refs(data))
        check(not self.protected.intersection(self.meshes), "a combined mesh is referenced outside a filter")
        self.leaders = set()
        self.removed = set()
        self.plan = {}
        self.parts = {}
        self.source = {}
        self.probe_boxes = None

    def reflection_region(self, box):
        """Select a Simple reflection probe by importance and intersection.

        For these world-space batches all probe transforms are translations.
        Reject ties and recheck the final combined bounds before merging.
        https://docs.unity3d.com/Manual/UsingReflectionProbes.html
        """
        if self.probe_boxes is None:
            ids = {game_id(t): n for n, t in self.transforms.items()}
            self.probe_boxes = []
            for p in table(self.file, "ReflectionProbe").values():
                at = ids[game_id(p)]
                centre = p["m_BoxOffset"].copy()
                while at:
                    parent = self.transforms[at]
                    check(tuple(parent["m_LocalRotation"].values()) == (0, 0, 0, 1) and
                          tuple(parent["m_LocalScale"].values()) == (1, 1, 1), "probe transform")
                    for axis in "xyz":
                        centre[axis] += parent["m_LocalPosition"][axis]
                    at = local(parent["m_Father"])
                check(p["m_Enabled"] and not p["m_BoxProjection"], "unexpected probe")
                self.probe_boxes.append((centre, p["m_BoxSize"], p["m_Importance"]))
        hits = []
        for code, (centre, size, priority) in enumerate(self.probe_boxes, 1):
            volume = 1.0
            for axis in "xyz":
                a, b = box["m_Center"][axis], box["m_Extent"][axis]
                c, d = centre[axis], size[axis] * 0.5
                span = min(a+b, c+d) - max(a-b, c-d)
                if span < 0:
                    break
                volume *= max(0.0, span)
            else:
                hits.append((priority, volume, code))
        if not hits:
            return (0,)
        hits.sort(reverse=True)
        if len(hits) > 1 and hits[0][0] == hits[1][0] and hits[1][1] >= hits[0][1] * 0.998:
            return None
        return (hits[0][2],)

    def group_key(self, key):
        r = self.renderers[key]
        g = self.games[game_id(r)]
        components = [local(c["component"]) for c in g["m_Component"]]
        transform = self.transforms[components[0]]
        parent = self.transforms.get(local(transform["m_Father"]))
        if not parent:
            return ("unique", key)
        container = self.games[game_id(parent)]
        tower = (self.file.name == "BuildPlayer-tw002001" and
                 container["m_Name"] in ("occluder_gp", "occludee_only"))
        # Only unreferenced spatial containers can share a draw under
        # their common parent. The Switch player retains the hierarchy.
        plain = (container["m_IsActive"] and len(container["m_Component"]) == 1 and
                 game_id(parent) not in self.protected and local(transform["m_Father"]) not in self.protected)
        if plain and (container["m_Name"].startswith("combine-bake-") or
                      (tower and local(parent["m_Father"]))):
            root = local(parent["m_Father"])
        elif tower or container["m_Name"] in ("shadowoff", "shadowon"):
            root = local(transform["m_Father"])
        else:
            return ("unique", key)
        fid, _ = self.filters[game_id(r)]
        material = r["m_Materials"][0] if len(r["m_Materials"]) == 1 else None
        region = ()
        if tower and r["m_ReflectionProbeUsage"] == 3 and not r["m_ProbeAnchor"]["m_PathID"]:
            region = self.reflection_region(self.parts[key][1]['localAABB'])
        elif r["m_ReflectionProbeUsage"]:
            return ("unique", key)
        if (region is None or not (tower or g["m_Name"].startswith("combine--")) or
                transform["m_Children"] or not g["m_IsActive"] or not r["m_Enabled"] or
                set(components) != {components[0], fid, key} or
                not self.protected.isdisjoint([game_id(r), *components]) or
                r["m_LightProbeUsage"] or
                r["m_AdditionalVertexStreams"]["m_PathID"] or r["m_StaticBatchRoot"]["m_PathID"] or
                not material or material["m_FileID"] != 1 or material["m_PathID"] not in self.materials or
                self.materials[material["m_PathID"]]["m_CustomRenderQueue"] > 2500):
            return ("unique", key)
        return ("batch", root, g["m_Layer"], renderer_settings(r), tuple(sorted(self.appearances[key])), region)

    def collect(self):
        owners = {}
        for key, renderer in self.renderers.items():
            f = self.filters.get(game_id(renderer))
            if not f or local(f[1]["m_Mesh"]) not in self.meshes:
                continue
            info = renderer["m_StaticBatchInfo"]
            part = (local(f[1]["m_Mesh"]), info["firstSubMesh"])
            check(info["subMeshCount"] == 1 and part not in owners, "shared or multi-material submesh")
            owners[part] = key
        layouts = collections.defaultdict(list)
        for mid, mesh in self.meshes.items():
            layout = mesh_layout(mesh)
            layouts[layout].append(mid)
            stride = layout[0]
            v = bytes(mesh["m_VertexData"]["m_DataSize"])
            indices = np.frombuffer(bytes(mesh["m_IndexBuffer"]), dtype="<u2")
            for i, s in enumerate(mesh["m_SubMeshes"]):
                check((mid, i) in owners, "unowned submesh")
                key = owners.pop((mid, i))
                check(s["topology"] == 0 and s["baseVertex"] == 0 and s["indexCount"] % 3 == 0
                      and s["firstByte"] % 2 == 0, "expected indexed triangles")
                first = s["firstVertex"]
                end = first + s["vertexCount"]
                start = s["firstByte"] // 2
                ix = indices[start:start + s["indexCount"]]
                check(len(ix) == s["indexCount"] and len(ix) > 0 and first <= ix.min() and ix.max() < end
                      and end * stride <= len(v), "invalid submesh bounds")
                self.source[key] = (v[first * stride:end * stride], ix.astype("i4") - first)
                self.parts[key] = (mid, s)
        check(not owners and self.parts, "no complete static batch")
        return layouts

    def write(self, key, fields):
        self.file.objects[key].save_typetree(fields)

    def tower_clusters(self, groups):
        out = {}
        for group, keys in groups.items():
            if group[0] != "batch" or not group[-1] or len(keys) <= 1:
                out[group[:-1] + (0, group[-1])] = keys
                continue
            # Form compatible spatial groups, preserving the reflection volume
            # of every submesh, even when their object numbers are interleaved.
            boxes = {k: self.parts[k][1]["localAABB"] for k in keys}
            def area(b):
                x, y, z = (b["m_Extent"][i] for i in "xyz")
                return x*y + y*z + z*x
            bins = []
            for key in sorted(keys, key=lambda k: (-area(boxes[k]), k)):
                choices = []
                for i, (current, ids) in enumerate(bins):
                    proposed = union([boxes[m] for m in ids] + [boxes[key]])
                    if self.reflection_region(proposed) == group[-1]:
                        choices.append((area(proposed) - area(current), i, proposed))
                if choices:
                    _, choice, box = min(choices)
                    bins[choice] = box, bins[choice][1] + [key]
                else:
                    bins.append((boxes[key], [key]))
            for i, (_, members) in enumerate(bins):
                out[group[:-1] + (i, group[-1])] = members
        return out

    def pack(self, stride, mesh_ids):
        # Retain the original serialized mesh IDs and 16-bit indices. Each
        # packed draw has one renderer, one material and one visibility group.
        groups = collections.defaultdict(list)
        for key, (mid, _) in self.parts.items():
            if mid in mesh_ids:
                groups[self.group_key(key)].append(key)
        if self.file.name == "BuildPlayer-tw002001":
            groups = self.tower_clusters(groups)
        mesh_iter = iter(mesh_ids)
        mid = next(mesh_iter)
        v, indices, meta = bytearray(), bytearray(), []

        def finish():
            tree = self.meshes[mid]
            tree["m_VertexData"]["m_DataSize"] = bytes(v)
            tree["m_VertexData"]["m_VertexCount"] = len(v) // stride
            tree["m_IndexBuffer"] = list(indices)
            tree["m_SubMeshes"] = meta
            tree["m_LocalAABB"] = union([s["localAABB"] for s in meta])
            self.write(mid, tree)

        for group in sorted(groups):
            keys = sorted(groups[group])
            cursor = 0
            while cursor < len(keys):
                slots = LIMIT - len(v) // stride
                start = cursor
                while cursor < len(keys):
                    needed = self.parts[keys[cursor]][1]["vertexCount"]
                    if needed > slots:
                        break
                    slots -= needed
                    cursor += 1
                if start == cursor:
                    check(bool(meta), "submesh larger than a 16-bit buffer")
                    finish()
                    mid = next(mesh_iter, None)
                    check(mid is not None, "packed scene exceeds original mesh count")
                    v, indices, meta = bytearray(), bytearray(), []
                    continue
                if group[0] == "batch" and group[-1]:
                    while cursor - start > 1:
                        bounds = union([self.parts[k][1]["localAABB"] for k in keys[start:cursor]])
                        if self.reflection_region(bounds) == group[-1]:
                            break
                        cursor -= 1
                batch = keys[start:cursor]
                leader = batch[0]
                parts = [self.parts[k][1] for k in batch]
                combined = copy.deepcopy(parts[0])
                combined.update(firstByte=len(indices), firstVertex=len(v) // stride,
                                vertexCount=sum(s["vertexCount"] for s in parts),
                                indexCount=sum(s["indexCount"] for s in parts))
                self.plan[leader] = (mid, len(meta), batch, stride)
                renderer = self.renderers[leader]
                if len(batch) > 1:
                    combined["localAABB"] = union([s["localAABB"] for s in parts])
                    self.leaders.add(leader)
                    self.removed.update(batch[1:])
                    renderer["m_DynamicOccludee"] = int(self.file.name == "BuildPlayer-tw002001")
                renderer["m_StaticBatchInfo"]["firstSubMesh"] = len(meta)
                self.write(leader, renderer)
                fid, f = self.filters[game_id(renderer)]
                f["m_Mesh"]["m_PathID"] = mid
                self.write(fid, f)
                for key in batch:
                    raw, ix = self.source[key]
                    indices.extend((ix + len(v) // stride).astype("<u2").tobytes())
                    v.extend(raw)
                meta.append(combined)
        finish()

    def build(self, keep_pvs):
        layouts = self.collect()
        for (stride, _), mesh_ids in layouts.items():
            self.pack(stride, mesh_ids)
        check(self.removed, "no compatible draw groups")
        for pid, portal in self.portals.items():
            portal["_renderers"] = [r for r in portal["_renderers"] if local(r) not in self.removed]
            self.write(pid, portal)
        for key in self.removed:
            gid = game_id(self.renderers[key])
            game = self.games[gid]
            fid, _ = self.filters[gid]
            game["m_Component"] = [c for c in game["m_Component"] if local(c["component"]) not in (key, fid)]
            check(len(game["m_Component"]) == 1, "unexpected component on a batch member")
            # Keep the GameObject and its transform so hierarchy paths remain valid.
            self.write(gid, game)
            del self.file.objects[key], self.file.objects[fid]
        for key, settings in self.occlusion.items():
            # Baked visibility describes the old pieces. A merged renderer
            # must never disappear when only one of those pieces is hidden.
            if keep_pvs:
                for ref in settings["m_StaticRenderers"]:
                    if local(ref) in self.removed or local(ref) in self.leaders:
                        ref["m_PathID"] = 0
            else:
                settings["m_OcclusionCullingData"] = {"m_FileID": 0, "m_PathID": 0}
                settings["m_StaticRenderers"] = []
            self.write(key, settings)

    def verify(self, output):
        """Reopen the serialized result and compare every vertex and triangle."""
        _, scene = scene_files(output)
        check(scene.objects.keys() == self.file.objects.keys(), "serialized object set changed")
        meshes = table(scene, "Mesh")
        renderers = table(scene, "MeshRenderer")
        filters = {game_id(f): f for f in table(scene, "MeshFilter").values()}
        for pid, portal in self.portals.items():
            check(scene.objects[pid].read_typetree()["_renderers"] == portal["_renderers"], "portal mismatch")
        check(renderers.keys() == self.renderers.keys() - self.removed, "unexpected renderer removal")
        seen = set()
        for leader, (mid, slot, batch, stride) in self.plan.items():
            r = renderers[leader]
            check(r == self.renderers[leader] and local(filters[game_id(r)]["m_Mesh"]) == mid,
                  "renderer or mesh assignment mismatch")
            mesh = meshes[mid]
            s = mesh["m_SubMeshes"][slot]
            raw = mesh["m_VertexData"]["m_DataSize"]
            vertex = s["firstVertex"]
            start = s["firstByte"] // 2
            buf = mesh["m_IndexBuffer"]
            for key in batch:
                check(key not in seen, "duplicate draw")
                seen.add(key)
                data, ix = self.source[key]
                check(bytes(raw[vertex * stride:vertex * stride + len(data)]) == data, "vertex data changed")
                packed = np.frombuffer(bytes(buf[2 * start:2 * (start + len(ix))]), dtype="<u2")
                check(np.array_equal(packed, ix + vertex), "triangle index mismatch")
                start += len(ix)
                vertex += len(data) // stride
            check(vertex == s["firstVertex"] + s["vertexCount"] and
                  start == s["firstByte"] // 2 + s["indexCount"], "incorrect draw extent")
        check(seen == self.parts.keys(), "incomplete batch plan")

def write_atomic(path, data):
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as tmp:
        temp = Path(tmp.name)
        try:
            tmp.write(data)
            tmp.close()
            os.replace(temp, path)
        finally:
            tmp.close()
            temp.unlink(missing_ok=True)


def generate(assets, name, unmask, cache, keep_pvs):
    rel = f"3d/background/unique/{name}/{name}.assetbundle"
    raw = (assets / rel).read_bytes()
    ident = hashlib.md5(raw, usedforsecurity=False).hexdigest()  # Octo's filename
    data = unmask(raw, rel)
    bundle = UnityPy.load(data).file
    before = unity_crc(bundle, data)
    scene = Scene(bundle)
    scene.build(keep_pvs)
    data = bundle.save(packer="none")
    final = UnityPy.load(data).file
    scene.verify(final)
    after = unity_crc(final, data)
    check(after != 0, "unexpected zero checksum")
    write_atomic(cache / (ident + ".unity3d"), data)
    print(f"{name} verified {len(scene.parts)} static draws in {len(scene.plan)} batches, {len(data):,} bytes")
    return f"{ident} {before:08x} {len(data)} {after:08x}\n"


def verify_switch(assets, name, unmask, cache):
    """Read-only comparison of the Go writer with the desktop reference."""
    rel = f"3d/background/unique/{name}/{name}.assetbundle"
    raw = (assets / rel).read_bytes()
    ident = hashlib.md5(raw, usedforsecurity=False).hexdigest()
    original = unmask(raw, rel)
    bundle = UnityPy.load(original).file
    before = unity_crc(bundle, original)
    reference = Scene(bundle)
    reference.build(name == "tw002001")
    data = (cache / (ident + ".unity3d")).read_bytes()
    built = UnityPy.load(data).file
    check(scene_files(built)[0].reader.bytes == reference.shared.reader.bytes, "shared file changed")
    reference.verify(built)
    after = unity_crc(built, data)
    row = f"{ident} {before:08x} {len(data)} {after:08x}"
    check(any(p.read_text(encoding="ascii").strip() == row for p in cache.glob(ident + ".*v1")),
          "receipt mismatch")
    check(row in (cache / "index-v1.txt").read_text(encoding="ascii").splitlines(), "missing entry")
    print(f"{name} verified {len(reference.parts)} draws in {len(reference.plan)} batches")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", type=Path, required=True)
    parser.add_argument("--bunker", type=Path, required=True)
    parser.add_argument("--sd", type=Path, required=True)
    parser.add_argument("--scene", choices=SCENES, action="append", help="repeat for multiple scenes")
    parser.add_argument("--keep-pvs", action="store_true", help="retain baked visibility for unmerged draws")
    parser.add_argument("--verify-switch", action="store_true",
                        help="compare the NRO's automatic cache to source meshes without writing")
    args = parser.parse_args()
    scripts = args.bunker / "scripts"
    if not (scripts / "export_asset_images.py").is_file():
        parser.error("expected Bunker's scripts/export_asset_images.py")
    sys.path.insert(0, str(scripts))
    from export_asset_images import unmask

    cache = args.sd / "field-cache"
    if args.verify_switch:
        for name in dict.fromkeys(args.scene or SCENES):
            verify_switch(args.assets, name, unmask, cache / "automatic")
        return 0
    cache.mkdir(parents=True, exist_ok=True)
    index = cache / "index-v1.txt"
    rows = {}
    if index.exists():
        for line in index.read_text("ascii").splitlines():
            if line.strip():
                rows[line.split()[0]] = line + "\n"
    failed = False
    for name in dict.fromkeys(args.scene or SCENES):
        try:
            row = generate(args.assets, name, unmask, cache, args.keep_pvs)
            rows[row.split()[0]] = row
            write_atomic(index, "".join(rows.values()).encode("ascii"))
        except (ValueError, KeyError, IndexError, OSError) as exc:
            print(f"{name} skipped ({exc})", file=sys.stderr)
            failed = True
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
