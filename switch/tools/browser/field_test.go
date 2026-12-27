package main

import (
	"bytes"
	"encoding/binary"
	"fmt"
	"hash/crc32"
	"os"
	"path/filepath"
	"testing"

	"lunar-tear/server/mobile/unityasset"
)

func TestSceneHeader(t *testing.T) {
	const name = "sample"
	data := append(fieldHeader(name, 5, 7), []byte("firstsecond!")...)
	b, err := unityasset.ParseBundle(data)
	if err != nil || !bytes.Equal(b.Files["BuildPlayer-sample.sharedAssets"], []byte("first")) ||
		!bytes.Equal(b.Files["BuildPlayer-sample"], []byte("second!")) {
		t.Fatalf("round trip: %v", err)
	}
	if binary.BigEndian.Uint64(data[29:]) != uint64(len(data)) {
		t.Fatal("length mismatch")
	}
}

func TestFieldPublication(t *testing.T) {
	p := fieldPlan{key: "test", source: 100, version: 12}
	dir := t.TempDir()
	data := []byte("test geometry")
	index := []byte(fmt.Sprintf("test %08x %d %08x\n", p.source, len(data), crc32.ChecksumIEEE(data)))
	path := filepath.Join(dir, p.key)
	receipt := p.record(int64(len(data)), crc32.ChecksumIEEE(data))
	if err := publishLocalFile(path+".v2", receipt); err != nil {
		t.Fatal(err)
	}
	if p.indexRow(dir) != nil {
		t.Fatal("accepted a receipt with no object")
	}
	if err := publishLocalFile(path+".unity3d", data[:3], data[3:]); err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(p.indexRow(dir), index) {
		t.Fatal("complete entry rejected")
	}
	old := p
	old.version--
	if old.indexRow(dir) != nil {
		t.Fatal("accepted the same size from another build")
	}
	if err := publishLocalFile(path+".v2", receipt, index); err != nil {
		t.Fatal(err)
	}
	if p.indexRow(dir) != nil {
		t.Fatal("accepted an extra row")
	}
	if err := publishLocalFile(path+".v2", receipt); err != nil {
		t.Fatal(err)
	}
	if err := os.Truncate(path+".unity3d", 1); err != nil {
		t.Fatal(err)
	}
	if p.indexRow(dir) != nil {
		t.Fatal("accepted a torn write")
	}
}

func TestFieldPlans(t *testing.T) {
	for _, p := range fieldPlans {
		seen := make(map[uint16]bool)
		for _, group := range p.groups {
			if len(group) < 2 {
				t.Fatal("empty batch")
			}
			for _, rid := range group[1:] {
				if seen[rid] || rid == 0 || int(rid) > p.objects {
					t.Fatalf("invalid renderer in %s", p.name)
				}
				seen[rid] = true
			}
		}
		if len(seen) < len(p.groups) || len(p.groups) == 0 {
			t.Fatal("no batches")
		}
		if err := p.prepare(t.TempDir(), t.TempDir()); err == nil {
			t.Fatal("accepted a missing scene")
		}
	}
}
