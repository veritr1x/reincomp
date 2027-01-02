package main

import (
	"bytes"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"time"
)

// A RecompLauncher archive brings the game's GameAssembly.dll as
// setup/GameAssembly.template, and the setup step puts it into the game. An
// update replaces the template only, and the game can start without that step:
// with Easy Setup off, or from launcher.exe itself. It then ran the earlier
// release's GameAssembly.dll beside the new release's other files (#61).
//
// finishManagedUpdate puts the new files in place before the game starts. It
// does nothing in any other installation, or before the first setup.
func finishManagedUpdate(root string) error {
	source := filepath.Join(root, "setup", "GameAssembly.template")
	dest := filepath.Join(root, "game", "GameAssembly.dll")
	if !regularFile(source) || !regularFile(dest) {
		return nil
	}
	// The second edition is a folder inside the first one, and setup copied the
	// files they share. GameAssembly.dll comes last: until it is the new one,
	// the next start tries again.
	if err := copySharedFiles(root); err != nil {
		return unfinishedUpdate(err)
	}
	want, err := os.ReadFile(source)
	if err != nil {
		return unfinishedUpdate(err)
	}
	have, err := os.ReadFile(dest)
	if err != nil {
		return unfinishedUpdate(err)
	}
	if err = addHeaderIcon(root, want, have); err != nil {
		fmt.Println("The Bunker button in the game's header has no icon:", err)
	}
	if bytes.Equal(want, have) {
		return nil
	}
	temp := dest + ".part"
	if err = os.WriteFile(temp, want, 0644); err == nil {
		err = os.Rename(temp, dest)
	}
	if err != nil {
		os.Remove(temp)
		return unfinishedUpdate(err)
	}
	fmt.Println("Finished the update to", version+": GameAssembly.dll was not this release's.")
	return nil
}

// addHeaderIcon fills the room that WANT leaves for the Bunker button's icon.
// It is drawn on a sprite of the player's own game, so no download has it: setup
// puts it into the installed DLL (player/native/package_assets.py). HAVE is that
// DLL, and keeps its icon when it has the right one in the right place.
func addHeaderIcon(root string, want, have []byte) error {
	raw, err := os.ReadFile(filepath.Join(root, "game", "portable-emblem.json"))
	if errors.Is(err, os.ErrNotExist) {
		return nil
	}
	if err != nil {
		return err
	}
	var icon struct {
		Offset, Size int
		SHA256       string
	}
	if err = json.Unmarshal(raw, &icon); err != nil {
		return err
	}
	if icon.Offset < 0 || icon.Size < 0 || icon.Size > len(want) || icon.Offset > len(want)-icon.Size {
		return errors.New("game/portable-emblem.json does not fit this GameAssembly.dll")
	}
	end := icon.Offset + icon.Size
	valid := func(png []byte) bool {
		sum := sha256.Sum256(png)
		return len(png) == icon.Size && hex.EncodeToString(sum[:]) == icon.SHA256
	}
	if end <= len(have) && valid(have[icon.Offset:end]) {
		copy(want[icon.Offset:end], have[icon.Offset:end])
		return nil
	}
	png, err := drawHeaderIcon(root)
	if err != nil {
		return err
	}
	if !valid(png) {
		return errors.New("the header sprite differs from the selected game's")
	}
	copy(want[icon.Offset:end], png)
	return nil
}

var drawHeaderIcon = func(root string) ([]byte, error) {
	game := filepath.Join(root, "game")
	cmd := exec.Command(filepath.Join(root, "pods", "python", "python.exe"), "-I", "-B", "-X", "utf8", "-c",
		"import sys; from pathlib import Path; sys.path.insert(0, sys.argv[1]); from header_emblem import image_bytes; "+
			"sys.stdout.buffer.write(image_bytes(Path(sys.argv[2])))", game, filepath.Join(game, "WindowsPlayer_Data"))
	hideHelperWindow(cmd)
	return cmd.Output()
}

func unfinishedUpdate(err error) error {
	return fmt.Errorf("The update to %s is not finished. Close the game if it is still running, then start it again.\n\n%w", version, err)
}

// copySharedFiles is install_edition in setup/prepare.py.
func copySharedFiles(root string) error {
	raw, err := os.ReadFile(filepath.Join(root, "setup", "shared.json"))
	if errors.Is(err, os.ErrNotExist) {
		return nil
	}
	if err != nil {
		return err
	}
	var names []string
	if err = json.Unmarshal(raw, &names); err != nil {
		return fmt.Errorf("setup/shared.json: %w", err)
	}
	for _, name := range names {
		if !filepath.IsLocal(filepath.FromSlash(name)) {
			return fmt.Errorf("setup/shared.json names a file outside the installation: %s", name)
		}
		source, dest := filepath.Join(filepath.Dir(root), name), filepath.Join(root, name)
		from, err := os.Stat(source)
		if err != nil {
			return err
		}
		// exFAT keeps a file's time to two seconds.
		if to, err := os.Stat(dest); err == nil && to.Size() == from.Size() && to.ModTime().Sub(from.ModTime()).Abs() <= 2*time.Second {
			continue
		}
		if err = replaceWithCopy(source, dest); err == nil {
			err = os.Chtimes(dest, from.ModTime(), from.ModTime())
		}
		if err != nil {
			return err
		}
	}
	return nil
}

func replaceWithCopy(source, dest string) error {
	if err := os.MkdirAll(filepath.Dir(dest), 0755); err != nil {
		return err
	}
	temp := dest + ".part"
	err := copyFile(source, temp)
	if err == nil {
		err = os.Rename(temp, dest)
	}
	if err != nil {
		os.Remove(temp)
	}
	return err
}
