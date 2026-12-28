package main

import (
	"archive/zip"
	"io"
	"io/fs"
	"path/filepath"
	"strconv"
	"strings"

	"lunar-tear/server/mobile/unityasset"
)

// Only the boot thread uses this reader. Keep at most the current Unity
// bundle and the player's zip directory across requests. The last, empty
// request releases both before the game loads.
type shaderFiles struct {
	apk    *zip.ReadCloser
	bundle *unityasset.Bundle
	name   string
}

func (r *shaderFiles) close() {
	if r.apk != nil {
		r.apk.Close()
	}
	*r = shaderFiles{}
}

func (r *shaderFiles) read(assets string, c command) []byte {
	if c.Bundle == "" {
		r.close()
		return []byte{0}
	}
	if c.Size <= 0 || c.Size > 2<<20 || c.Offset < 0 || c.Offset > 256<<20 ||
		!fs.ValidPath(c.Bundle) || strings.ContainsAny(c.Bundle, "\\:") {
		return nil
	}
	if name, player := strings.CutPrefix(c.Bundle, "player/"); player {
		if name == "" || c.Folder != "" || (strings.ContainsRune(name, '/') && name != "Resources/unity_builtin_extra") {
			return nil
		}
		if r.apk == nil {
			f, err := zip.OpenReader("/base.apk")
			if err != nil {
				return nil
			}
			r.apk = f
		}
		return apkRange(&r.apk.Reader, "assets/bin/Data/"+name, c.Offset, c.Size)
	}
	if !strings.HasSuffix(c.Bundle, ".assetbundle") || c.Folder == "" {
		return nil
	}
	if c.Bundle != r.name {
		r.bundle = nil
		r.name = ""
		bundle, err := unityasset.OpenBundle(filepath.Join(assets, "assets/revisions/0/assetbundle", c.Bundle))
		if err != nil {
			return nil
		}
		r.name, r.bundle = c.Bundle, bundle
	}
	data := r.bundle.Files[c.Folder]
	if c.Offset+c.Size > len(data) {
		return nil
	}
	return data[c.Offset : c.Offset+c.Size]
}

// A serialized file in the APK can span a sequence of .splitN entries.
func apkRange(apk *zip.Reader, name string, offset, size int) []byte {
	out := make([]byte, size)
	tail := out
	path := name
	for i := -1; i < 256; i++ {
		if i >= 0 {
			path = name + ".split" + strconv.Itoa(i)
		}
		f, err := apk.Open(path)
		if err != nil {
			if i < 0 {
				continue
			}
			return nil
		}
		info, err := f.Stat()
		if err != nil || !info.Mode().IsRegular() || info.Size() > 256<<20 {
			f.Close()
			return nil
		}
		length := int(info.Size())
		if offset < length {
			n := min(length-offset, len(tail))
			if _, err = io.CopyN(io.Discard, f, int64(offset)); err == nil {
				_, err = io.ReadFull(f, tail[:n])
			}
			if err != nil {
				f.Close()
				return nil
			}
			offset = 0
			tail = tail[n:]
		} else {
			offset -= length
		}
		f.Close()
		if len(tail) == 0 {
			return out
		}
		if i < 0 {
			break
		}
	}
	return nil
}
