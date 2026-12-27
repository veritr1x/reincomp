package main

// Local static geometry batching for verified 2019.4 tower layouts.
// field_plans.py decides which draw calls can share a renderer. This code
// only moves the user's own vertex/index bytes, leaving the source intact.
// Object numbers and byte offsets below apply solely to these inputs.
// An unsupported scene, any I/O error or an incomplete write is a cache miss.
import (
	"bytes"
	"encoding/binary"
	"errors"
	"fmt"
	"hash/crc32"
	"math"
	"os"
	"path/filepath"
	"runtime"

	"lunar-tear/server/mobile/unityasset"
)

type fieldPlan struct {
	name, key                        string
	source, shared, scene, version   uint32
	keepVisibility                   bool
	count, table, objects, occlusion int
	portals                          []int
	groups                           [][]uint16 // destination mesh, surviving renderer, subsequent renderers
}

type fieldObject struct{ record, data []byte }
type fieldMesh struct {
	front, indexHeader, vertexHeader, tail []byte
	parts, indices, vertices               []byte
	stride                                 int
}
type fieldData struct {
	objects []fieldObject
	meshes  map[int]*fieldMesh
}

var fieldOrder = binary.LittleEndian
var errField = errors.New("unsupported scene structure")

func requireField(ok bool) {
	if !ok {
		panic(errField)
	}
}
func uintAt(b []byte, offset int) int {
	return int(fieldOrder.Uint32(b[offset:]))
}
func setUint(b []byte, offset, n int) { fieldOrder.PutUint32(b[offset:], uint32(n)) }
func alignField(n, a int) int         { return (n + a - 1) &^ (a - 1) }
func fieldID(data []byte, at int) int {
	requireField(uintAt(data, at) == 0)
	return int(fieldOrder.Uint64(data[at+4:]))
}

// The meshes here have a single interleaved vertex stream, triangle
// indices of 16 bits, and no blend shapes, skinning or compressed data.
func (f *fieldData) mesh(id int) *fieldMesh {
	if m := f.meshes[id]; m != nil {
		return m
	}
	data := f.objects[id].data
	name := uintAt(data, 0)
	requireField(bytes.HasPrefix(data[4:4+name], []byte("Combined Mesh (root: scene)")))
	pos := alignField(4+name, 4)
	parts := pos + 4
	meta := parts + uintAt(data, pos)*48
	ix := meta + 48
	ixEnd := ix + uintAt(data, ix-4)
	layout := alignField(ixEnd, 4)
	v := layout + 68
	vEnd := v + uintAt(data, v-4)
	count := uintAt(data, layout)
	requireField(count > 0 && count <= 65535 && len(data)-vEnd == 220 && uintAt(data, ix-8) == 0)
	stride := (vEnd - v) / count
	requireField((stride == 44 || stride == 48) && vEnd == v+stride*count)
	m := &fieldMesh{data[:parts], data[meta:ix], data[layout:v], data[vEnd:], data[parts:meta], data[ix:ixEnd], data[v:vEnd], stride}
	f.meshes[id] = m
	return m
}

// Bounding boxes remain conservative at the extremes after float32 rounding.
func mergeBoxes(dst, parts []byte) {
	for a := 0; a < 12; a += 4 {
		lo, hi := math.Inf(1), math.Inf(-1)
		for p := 24; p < len(parts); p += 48 {
			c := float64(math.Float32frombits(fieldOrder.Uint32(parts[p+a:])))
			e := float64(math.Float32frombits(fieldOrder.Uint32(parts[p+a+12:])))
			lo = min(lo, c-e)
			hi = max(hi, c+e)
		}
		fieldOrder.PutUint32(dst[a:], math.Float32bits(float32((lo+hi)*0.5)))
		fieldOrder.PutUint32(dst[12+a:], math.Float32bits(float32((hi-lo)*0.5+0.001)))
	}
}

func (m *fieldMesh) encoded() []byte {
	out := make([]byte, 0, len(m.front)+len(m.parts)+len(m.indices)+len(m.vertices)+340)
	out = append(out, m.front...)
	setUint(out, len(out)-4, len(m.parts)/48)
	out = append(out, m.parts...)
	out = append(out, m.indexHeader...)
	setUint(out, len(out)-4, len(m.indices))
	out = append(out, m.indices...)
	if len(out)&2 != 0 {
		out = append(out, 0, 0)
	}
	out = append(out, m.vertexHeader...)
	setUint(out, len(out)-68, len(m.vertices)/m.stride)
	setUint(out, len(out)-4, len(m.vertices))
	out = append(out, m.vertices...)
	end := len(out)
	out = append(out, m.tail...)
	mergeBoxes(out[end+164:], m.parts)
	return out
}

func (f *fieldData) combine(dest *fieldMesh, id int, members []uint16, keepVisibility bool) {
	firstIx, firstV := len(dest.indices), len(dest.vertices)/dest.stride
	submeshes := make([]byte, 0, 48*len(members))
	for i, rid := range members {
		r := &f.objects[rid]
		requireField(len(r.data) == 140 && fieldOrder.Uint16(r.data[82:]) == 1)
		g := &f.objects[fieldID(r.data, 0)]
		requireField(uintAt(g.data, 0) == 3 && fieldID(g.data, 28) == int(rid))
		filter := &f.objects[fieldID(g.data, 16)]
		original := f.mesh(fieldID(filter.data, 12))
		slot := int(fieldOrder.Uint16(r.data[80:]))
		sub := original.parts[48*slot : 48*(slot+1)]
		start, n := uintAt(sub, 0), uintAt(sub, 4)
		v, count := uintAt(sub, 16), uintAt(sub, 20)
		base := len(dest.vertices) / dest.stride
		requireField(original.stride == dest.stride && uintAt(sub, 8) == 0 && uintAt(sub, 12) == 0 &&
			n > 0 && n%3 == 0 && base+count <= 65535)
		submeshes = append(submeshes, sub...)
		dest.vertices = append(dest.vertices, original.vertices[v*dest.stride:(v+count)*dest.stride]...)
		src := original.indices[start : start+2*n]
		dest.indices = append(dest.indices, src...)
		ix := dest.indices[len(dest.indices)-len(src):]
		for j := 0; j < len(ix); j += 2 {
			delta := int(fieldOrder.Uint16(ix[j:])) - v
			requireField(delta >= 0 && delta < count)
			fieldOrder.PutUint16(ix[j:], uint16(base+delta))
		}
		if i == 0 {
			if len(members) > 1 {
				// The merged bounds may be tested against the static occluders
				// if the original visibility data is present.
				r.data[15] = 0
				if keepVisibility {
					r.data[15] = 1
				}
			}
			fieldOrder.PutUint16(r.data[80:], uint16(len(dest.parts)/48))
			fieldOrder.PutUint64(filter.data[16:], uint64(id))
		} else {
			// Keep the transform, its name and all hierarchy links.
			r.data = nil
			filter.data = nil
			setUint(g.data, 0, 1)
			g.data = append(g.data[:16], g.data[40:]...)
		}
	}
	part := submeshes[:48]
	setUint(part, 0, firstIx)
	setUint(part, 4, (len(dest.indices)-firstIx)/2)
	setUint(part, 16, firstV)
	setUint(part, 20, len(dest.vertices)/dest.stride-firstV)
	if len(members) > 1 {
		mergeBoxes(part[24:], submeshes)
	}
	dest.parts = append(dest.parts, part...)
}

// The object table contains one-based, contiguous IDs in these releases.
// Rebuild it and all alignment padding without re-encoding unrelated objects.
func (p fieldPlan) repack(input []byte) []byte {
	be := binary.BigEndian
	base := int(be.Uint32(input[12:]))
	endMeta := 20 + int(be.Uint32(input))
	requireField(be.Uint32(input[8:]) == 21 && uintAt(input, p.count) == p.objects && endMeta <= base)
	f := fieldData{make([]fieldObject, p.objects+1), make(map[int]*fieldMesh)}
	tableEnd := p.table + 20*p.objects
	for i := 1; i <= p.objects; i++ {
		rec := input[p.table+(i-1)*20 : p.table+i*20]
		off := base + uintAt(rec, 8)
		requireField(fieldOrder.Uint64(rec) == uint64(i))
		f.objects[i] = fieldObject{rec, input[off : off+uintAt(rec, 12)]}
	}
	packed := make(map[int]*fieldMesh)
	for _, group := range p.groups {
		id := int(group[0])
		m := packed[id]
		if m == nil {
			temp := *f.mesh(id)
			temp.parts = nil
			temp.vertices = make([]byte, 0, temp.stride*65535)
			temp.indices = make([]byte, 0, len(temp.indices))
			m = &temp
			packed[id] = m
		}
		f.combine(m, id, group[1:], p.keepVisibility)
	}
	for k, m := range packed {
		f.objects[k].data = m.encoded()
	}
	for _, k := range p.portals {
		portal := &f.objects[k]
		d := portal.data
		requireField(len(d) == 36+uintAt(d, 32)*12)
		out := d[:36]
		for i := 36; i < len(d); i += 12 {
			if f.objects[fieldID(d, i)].data != nil {
				out = append(out, d[i:i+12]...)
			}
		}
		setUint(out, 32, (len(out)-36)/12)
		portal.data = out
	}
	// The old PVS describes individual pieces. Preserve portal lists, and
	// never hide a combined draw when just one piece is behind an occluder.
	occ := &f.objects[p.occlusion]
	portalStart := 32 + uintAt(occ.data, 28)*12
	if p.keepVisibility {
		merged := make(map[int]bool)
		for _, group := range p.groups {
			if len(group) > 2 {
				for _, rid := range group[1:] {
					merged[int(rid)] = true
				}
			}
		}
		for pos := 32; pos < portalStart; pos += 12 {
			if merged[fieldID(occ.data, pos)] {
				clear(occ.data[pos : pos+12])
			}
		}
	} else {
		clear(occ.data[16:32])
		occ.data = append(occ.data[:32], occ.data[portalStart:]...)
	}
	// The shared object file, including lighting, particles, shadow and
	// shader resources, is published verbatim alongside the modified scene.
	out := make([]byte, base, len(input)+(4<<20))
	copy(out, input[:p.table])
	next := p.table
	for _, o := range f.objects[1:] {
		if o.data == nil {
			continue
		}
		if pad := alignField(len(out), 8) - len(out); pad != 0 {
			out = append(out, make([]byte, pad)...)
		}
		copy(out[next:], o.record)
		setUint(out, next+8, len(out)-base)
		setUint(out, next+12, len(o.data))
		next += 20
		out = append(out, o.data...)
	}
	copy(out[next:], input[tableEnd:endMeta])
	setUint(out, p.count, (next-p.table)/20)
	be.PutUint32(out[:4], uint32(endMeta-20-(tableEnd-next)))
	be.PutUint32(out[4:8], uint32(len(out)))
	return out
}

// A single uncompressed UnityFS block lets Unity stream directly from SD.
func fieldHeader(name string, shared, scene int) []byte {
	be := binary.BigEndian
	meta := make([]byte, 34, 160)
	be.PutUint32(meta[16:], 1)
	be.PutUint32(meta[20:], uint32(shared+scene))
	be.PutUint32(meta[24:], uint32(shared+scene))
	be.PutUint32(meta[30:], 2)
	for _, entry := range []struct {
		name         string
		offset, size int
	}{
		{"BuildPlayer-" + name + ".sharedAssets", 0, shared},
		{"BuildPlayer-" + name, shared, scene},
	} {
		meta = be.AppendUint64(meta, uint64(entry.offset))
		meta = be.AppendUint64(meta, uint64(entry.size))
		meta = be.AppendUint32(meta, 4)
		meta = append(meta, entry.name...)
		meta = append(meta, 0)
	}
	head := []byte("UnityFS\x00\x00\x00\x00\x065.x.x\x002019.4.9f1\x00")
	total := len(head) + 20 + len(meta) + shared + scene
	head = be.AppendUint64(head, uint64(total))
	head = be.AppendUint32(head, uint32(len(meta)))
	head = be.AppendUint32(head, uint32(len(meta)))
	head = be.AppendUint32(head, 0x40)
	return append(head, meta...)
}

func publishLocalFile(path string, chunks ...[]byte) error {
	tmp := path + ".tmp"
	file, err := os.Create(tmp)
	if err != nil {
		return err
	}
	defer os.Remove(tmp)
	for _, data := range chunks {
		if _, err = file.Write(data); err != nil {
			break
		}
	}
	if err == nil {
		err = file.Sync()
	}
	if e := file.Close(); err == nil {
		err = e
	}
	if err != nil {
		return err
	}
	return os.Rename(tmp, path)
}

func (p fieldPlan) prepare(folder, root string) (err error) {
	defer func() {
		if recover() != nil {
			err = errField
		}
	}()
	bundle, err := unityasset.OpenBundle(filepath.Join(root, "3d/background/unique", p.name, p.name+".assetbundle"))
	if err != nil {
		return err
	}
	key := "BuildPlayer-" + p.name
	shared, src := bundle.Files[key+".sharedAssets"], bundle.Files[key]
	if len(bundle.Files) != 2 || crc32.ChecksumIEEE(shared) != p.shared || crc32.ChecksumIEEE(src) != p.scene {
		return errField
	}
	scene := p.repack(src)
	header := fieldHeader(p.name, len(shared), len(scene))
	size := len(header) + len(shared) + len(scene)
	crc := crc32.Update(p.shared, crc32.IEEETable, scene)
	if crc == 0 {
		return errField
	}
	path := filepath.Join(folder, p.key)
	// A plan update can produce a scene of exactly the same byte length.
	// Invalidate the old receipt before the object changes, even if we are
	// restarting a previously installed build after a failed update.
	if err := os.Remove(path + ".v2"); err != nil && !errors.Is(err, os.ErrNotExist) {
		return err
	}
	if err := publishLocalFile(path+".unity3d", header, shared, scene); err != nil {
		return err
	}
	return publishLocalFile(path+".v2", p.record(int64(size), crc))
}

func (p fieldPlan) record(size int64, crc uint32) []byte {
	return []byte(fmt.Sprintf("%08x %s %08x %d %08x\n", p.version, p.key, p.source, size, crc))
}

// Each cached object has one receipt, independent of the generation.
// Return only a validated, canonical row for the runtime's v1 index.
func (p fieldPlan) indexRow(folder string) []byte {
	path := filepath.Join(folder, p.key)
	file, err := os.Stat(path + ".unity3d")
	if err != nil || !file.Mode().IsRegular() {
		return nil
	}
	record, err := os.ReadFile(path + ".v2")
	if err != nil {
		return nil
	}
	var name string
	var version, crc, source uint32
	var size int64
	n, _ := fmt.Sscanf(string(record), "%x %s %x %d %x", &version, &name, &source, &size, &crc)
	if n != 5 || crc == 0 || !bytes.Equal(record, p.record(file.Size(), crc)) {
		return nil
	}
	return record[9:]
}

func prepareSwitchFields(assets string) {
	const folder = "/field-cache/automatic"
	if os.MkdirAll(folder, 0755) != nil {
		return
	}
	root := filepath.Join(assets, "assets/revisions/0/assetbundle")
	var index []byte
	for _, p := range fieldPlans {
		row := p.indexRow(folder)
		if row == nil {
			fmt.Println("Switch field cache: preparing")
			err := p.prepare(folder, root)
			runtime.GC()
			if err != nil {
				fmt.Println("Switch field cache: original scene retained")
				continue
			}
			row = p.indexRow(folder)
		}
		index = append(index, row...)
	}
	path := filepath.Join(folder, "index-v1.txt")
	if current, err := os.ReadFile(path); err != nil || !bytes.Equal(index, current) {
		_ = publishLocalFile(path, index)
	}
}
