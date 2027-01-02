package main

import (
	"crypto/sha256"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"testing"
	"time"
)

func putFile(t *testing.T, path, text string) {
	t.Helper()
	if err := os.MkdirAll(filepath.Dir(path), 0755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(path, []byte(text), 0644); err != nil {
		t.Fatal(err)
	}
}

func wantFile(t *testing.T, path, text string) {
	t.Helper()
	raw, err := os.ReadFile(path)
	if text == "" && os.IsNotExist(err) {
		return
	}
	if string(raw) != text {
		t.Fatalf("%s = %q, %v, want %q", path, raw, err, text)
	}
}

func TestAnUpdateWithoutItsSetupStepIsFinished(t *testing.T) {
	root := t.TempDir()
	template, dll := filepath.Join(root, "setup", "GameAssembly.template"), filepath.Join(root, "game", "GameAssembly.dll")
	finish := func() {
		t.Helper()
		if err := finishManagedUpdate(root); err != nil {
			t.Fatal(err)
		}
		if _, err := os.Stat(dll + ".part"); !os.IsNotExist(err) {
			t.Fatal("left a partial file")
		}
	}
	// A player from the builders has no template.
	putFile(t, dll, "1.16.1")
	finish()
	wantFile(t, dll, "1.16.1")
	// Updated from 1.16.1, and started without the setup step.
	putFile(t, template, "1.18.0")
	finish()
	wantFile(t, dll, "1.18.0")
	wantFile(t, template, "1.18.0")
	finish()
	// Never set up: Easy Setup makes the whole game folder.
	os.Remove(dll)
	finish()
	wantFile(t, dll, "")
}

// Setup writes an icon of the player's own game into the installed DLL, so that
// one never equals the template.
func TestTheInstalledDLLKeepsItsHeaderIcon(t *testing.T) {
	root := t.TempDir()
	template, dll := filepath.Join(root, "setup", "GameAssembly.template"), filepath.Join(root, "game", "GameAssembly.dll")
	recipe := func(offset int) {
		putFile(t, filepath.Join(root, "game", "portable-emblem.json"),
			fmt.Sprintf(`{"offset": %d, "size": 4, "sha256": "%x"}`, offset, sha256.Sum256([]byte("icon"))))
	}
	drawn, draw := 0, drawHeaderIcon
	defer func() { drawHeaderIcon = draw }()
	png, failure := "icon", error(nil)
	drawHeaderIcon = func(string) ([]byte, error) { drawn++; return []byte(png), failure }
	finish := func(want string, draws int) {
		t.Helper()
		if err := finishManagedUpdate(root); err != nil {
			t.Fatal(err)
		}
		wantFile(t, dll, want)
		if drawn != draws {
			t.Fatalf("drew the icon %d times, want %d", drawn, draws)
		}
	}
	// As setup left it: nothing is written.
	putFile(t, template, "new \x00\x00\x00\x00 dll")
	putFile(t, dll, "new icon dll")
	recipe(4)
	then := time.Now().Add(-time.Hour).Truncate(time.Second)
	if err := os.Chtimes(dll, then, then); err != nil {
		t.Fatal(err)
	}
	finish("new icon dll", 0)
	if info, err := os.Stat(dll); err != nil || !info.ModTime().Equal(then) {
		t.Fatal("wrote an installed DLL again", err)
	}
	// Another release has its icon in the same place, or in another one.
	putFile(t, dll, "old icon dll")
	finish("new icon dll", 0)
	putFile(t, dll, "oldicon  dll")
	finish("new icon dll", 1)
	// The template copied over it by hand.
	putFile(t, dll, "new \x00\x00\x00\x00 dll")
	finish("new icon dll", 2)
	// Without an icon the new DLL is still the one to start.
	putFile(t, dll, "oldicon  dll")
	failure = errors.New("no sprite")
	finish("new \x00\x00\x00\x00 dll", 3)
	failure, png = nil, "other"
	finish("new \x00\x00\x00\x00 dll", 4)
	recipe(9)
	finish("new \x00\x00\x00\x00 dll", 4)
}

func TestTheOtherEditionGetsTheUpdatedSharedFiles(t *testing.T) {
	outer := t.TempDir()
	root := filepath.Join(outer, "jp")
	putFile(t, filepath.Join(root, "setup", "GameAssembly.template"), "new jp")
	putFile(t, filepath.Join(root, "game", "GameAssembly.dll"), "old jp")
	putFile(t, filepath.Join(root, "setup", "shared.json"), `["game/EngineCalls.dll","pods/VERSION","pods/new/page.js"]`)
	putFile(t, filepath.Join(outer, "game", "EngineCalls.dll"), "new")
	putFile(t, filepath.Join(root, "game", "EngineCalls.dll"), "old")
	putFile(t, filepath.Join(outer, "pods", "VERSION"), "same")
	putFile(t, filepath.Join(root, "pods", "VERSION"), "kept")
	putFile(t, filepath.Join(outer, "pods", "new", "page.js"), "page")
	then := time.Now().Add(-time.Hour)
	for _, name := range []string{filepath.Join(outer, "pods", "VERSION"), filepath.Join(root, "pods", "VERSION")} {
		if err := os.Chtimes(name, then, then); err != nil {
			t.Fatal(err)
		}
	}
	old := then.Add(-time.Hour)
	if err := os.Chtimes(filepath.Join(root, "game", "EngineCalls.dll"), old, old); err != nil {
		t.Fatal(err)
	}
	if err := finishManagedUpdate(root); err != nil {
		t.Fatal(err)
	}
	wantFile(t, filepath.Join(root, "game", "GameAssembly.dll"), "new jp")
	wantFile(t, filepath.Join(root, "game", "EngineCalls.dll"), "new")
	wantFile(t, filepath.Join(root, "pods", "new", "page.js"), "page")
	wantFile(t, filepath.Join(root, "pods", "VERSION"), "kept") // same size and time: not read

	// The DLL stays the old one until every shared file is there, so the next start tries again.
	putFile(t, filepath.Join(root, "setup", "GameAssembly.template"), "newer")
	os.Remove(filepath.Join(outer, "game", "EngineCalls.dll"))
	if finishManagedUpdate(root) == nil {
		t.Fatal("a missing shared file went unnoticed")
	}
	wantFile(t, filepath.Join(root, "game", "GameAssembly.dll"), "new jp")
	putFile(t, filepath.Join(root, "setup", "shared.json"), `["../outside"]`)
	if finishManagedUpdate(root) == nil {
		t.Fatal("accepted a file outside the installation")
	}
}
