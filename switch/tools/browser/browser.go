package main

import (
	"database/sql"
	"encoding/binary"
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"runtime"
	"sync/atomic"
	"syscall"
	"unsafe"

	"lunar-tear/server/internal/database"
	"lunar-tear/server/internal/service"
	"lunar-tear/server/mobile"
)

const (
	screenW = 1280
	screenH = 720
)

// The first quest creates the story progress, artwork and starter inventory.
// Request one more paint after registration, then let ordinary quest starts
// reuse the cache. The RPC handler never renders or reads the database.
type playerUpdates struct{ pendingQuest atomic.Bool }

func (u *playerUpdates) refresh(quest bool) bool {
	if quest {
		return u.pendingQuest.Swap(false)
	}
	u.pendingQuest.Store(true)
	return true
}

var updatesOnSave playerUpdates

func init() {
	service.SwitchPlayerSaved = func(quest bool) {
		if updatesOnSave.refresh(quest) {
			exchange(8, 0, nil)
		}
	}
}

func exchange(op int, id uint32, data []byte) int {
	var ptr uintptr
	if len(data) > 0 {
		ptr = uintptr(unsafe.Pointer(&data[0]))
	}
	result, _, err := syscall.Syscall6(0x4e58, uintptr(op), uintptr(id), ptr, uintptr(len(data)), 0, 0)
	runtime.KeepAlive(data)
	if err != 0 {
		return -1
	}
	return int(result)
}

const licensesFile = "THIRD-PARTY.txt"

func writeLicenses(data string) error {
	path := filepath.Join(data, licensesFile)
	if current, err := os.ReadFile(path); err == nil && string(current) == embeddedLicenses {
		return nil
	}
	return publishLocalFile(path, []byte(embeddedLicenses))
}

// Serve Bunker's native operations to the bundled Python app. No HTML or
// settings are constructed here. Use the same operations as control.go.
type host struct {
	shaders      shaderFiles
	data, assets string
	paused       bool
}
type command struct {
	Op, Payload                         string
	Bundle, Actor, Folder, Clip, Target string
	Offset, Size                        int
	Title                               bool
}

func (h *host) resume(title bool) error {
	if !h.paused {
		return nil
	}
	if err := mobile.Start(h.data, h.assets); err != nil {
		return err
	}
	h.paused = false
	if title {
		mobile.RequestTitle()
	}
	return nil
}

// The Go server owns the WAL. The read-only web views get a consistent
// standalone copy, never a racing copy of a .db and its sidecar files.
func (h *host) snapshot() error {
	path := filepath.Join(h.data, "game.db")
	if _, err := os.Stat(path); err != nil {
		return err
	}
	current := filepath.Join(h.data, "pods-read.db")
	tmp := current + ".new"
	if err := os.Remove(tmp); err != nil && !os.IsNotExist(err) {
		return err
	}
	defer os.Remove(tmp)
	db, err := sql.Open("sqlite", "file:"+filepath.ToSlash(path)+"?mode=ro&_pragma=busy_timeout(2000)")
	if err != nil {
		return err
	}
	defer db.Close()
	if err = database.Backup(db, tmp); err != nil {
		return err
	}
	if err = database.RequireIdle(tmp); err != nil {
		return err
	}
	return os.Rename(tmp, current)
}

func (h *host) dispatch(c command) (string, error) {
	switch c.Op {
	case "home":
		content := mobile.LauncherHome(h.data, h.assets, h.data)
		if content == "" {
			return "", errors.New("overview is not available")
		}
		return content, nil
	case "snapshot":
		return "", h.snapshot()
	case "status":
		return mobile.Status(), nil
	case "pause":
		if h.paused {
			return "", errors.New("game services already paused")
		}
		mobile.Stop()
		h.paused = true
		// SQLite in Python uses the SD file lock backend. Hand off the database
		// only after the Go connections have closed and the WAL has been synced.
		if err := database.RequireIdle(filepath.Join(h.data, "game.db")); err != nil {
			if restore := h.resume(false); restore != nil {
				return "", restore
			}
			return "", err
		}
		return "", nil
	case "resume":
		return "", h.resume(c.Title)
	case "edit":
		result := mobile.Edit(h.data, h.assets, c.Payload)
		// Even Story Jump's dry run reopens game.db in WAL mode. While
		// paused, Python can read it again immediately to take a backup.
		// Its SQLite build omits WAL, so repeat the handoff after each
		// editor call, including ones that failed validation.
		if h.paused {
			if err := database.RequireIdle(filepath.Join(h.data, "game.db")); err != nil {
				return "", fmt.Errorf("return save to Pod Programs: %w", err)
			}
		}
		return result, nil
	case "packs":
		return mobile.Packs(h.assets, c.Payload), nil
	case "texture":
		return mobile.Texture(c.Bundle, c.Target, c.Size), nil
	case "audio":
		return mobile.Audio(c.Bundle, c.Target), nil
	case "model":
		return mobile.Model(c.Actor, c.Target), nil
	case "motion":
		return mobile.Motion(c.Clip, c.Actor, c.Target), nil
	case "scenario":
		return mobile.Scenario(c.Folder, c.Target), nil
	case "worldmap":
		return mobile.WorldMap(c.Bundle, c.Target), nil
	}
	return "", errors.New("unknown native request")
}

func (h *host) handle(id uint32, body []byte) {
	var out []byte
	defer func() {
		if recover() != nil {
			out = nil
		}
		exchange(11, id, out)
	}()
	var c command
	if err := json.Unmarshal(body, &c); err != nil {
		return
	}
	if c.Op == "shader" {
		// The loader requests a compressed range named by the read-only
		// index. Keep shader source and binary data out of the web API.
		out = h.shaders.read(h.assets, c)
		return
	}
	result, err := h.dispatch(c)
	if err != nil {
		out = append([]byte{1}, err.Error()...)
		return
	}
	out = append([]byte{0}, result...)
}

func (h *host) run() {
	defer h.shaders.close()
	for {
		n := exchange(9, 0, nil)
		if n <= 0 || n > 64<<20 {
			return
		}
		packet := make([]byte, n)
		id := exchange(10, 0, packet)
		if id > 0 {
			h.handle(uint32(id), packet)
		}
	}
}

func runSwitchBrowser(data, assets string) {
	if err := writeLicenses(data); err != nil {
		fmt.Println("Switch: could not write license file")
	}
	updatesOnSave.pendingQuest.Store(true)
	h := &host{data: data, assets: assets}
	go h.run()
	// Summons Details and the in-game notices use Unity's own UniWebView rectangle.
	var packet [4 + 512]byte
	var page gamePage
	for exchange(0, 0, packet[:]) == 4 {
		page.show(binary.LittleEndian.Uint32(packet[:]), packet[4:])
	}
}
