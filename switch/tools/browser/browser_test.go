package main

import (
	"database/sql"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestSwitchUsesUnmodifiedOverview(t *testing.T) {
	h := host{data: t.TempDir(), assets: t.TempDir()}
	src, err := h.dispatch(command{Op: "home"})
	if err != nil {
		t.Fatal(err)
	}
	for _, want := range []string{"<button", "data-go=\"programs\"", "bunker-home", "bunkerStatus", "@font-face", "data-go=\"options\""} {
		if !strings.Contains(src, want) {
			t.Errorf("missing %s", want)
		}
	}
	if _, err = h.dispatch(command{Op: "display"}); err == nil {
		t.Fatal("Only Bunker's Python app can host a Pod page")
	}
}
func TestConsistentReadSnapshot(t *testing.T) {
	h := host{data: t.TempDir(), assets: t.TempDir()}
	db, err := sql.Open("sqlite", filepath.Join(h.data, "game.db"))
	if err != nil {
		t.Fatal(err)
	}
	defer db.Close()
	if _, err = db.Exec("PRAGMA journal_mode=WAL;CREATE TABLE player(id INTEGER)"); err != nil {
		t.Fatal(err)
	}
	for i := 1; i <= 2; i++ {
		if _, err = db.Exec("INSERT INTO player VALUES(?)", i); err != nil {
			t.Fatal(err)
		}
		if err = h.snapshot(); err != nil {
			t.Fatal(err)
		}
		verify, err := sql.Open("sqlite", "file:"+filepath.Join(h.data, "pods-read.db")+"?mode=ro&immutable=1")
		if err != nil {
			t.Fatal(err)
		}
		var count int
		if err = verify.QueryRow("SELECT count(*) FROM player").Scan(&count); err != nil || count != i {
			t.Fatalf("snapshot %d: count=%d err=%v", i, count, err)
		}
		verify.Close()
	}
}
func TestNotice(t *testing.T) {
	if len(renderNotice([]byte("<html><body><h1>Notice</h1></body></html>"))) != screenW*screenH*4 {
		t.Fatal("notice did not render")
	}
}
func TestEmbeddedLicenses(t *testing.T) {
	dir := t.TempDir()
	for _, want := range []string{"Switch player", "github.com/go-webengine/engine v", "SourceCodePro-OFL.txt"} {
		if !strings.Contains(embeddedLicenses, want) {
			t.Errorf("no notice for %s", want)
		}
	}
	for i := 0; i < 2; i++ {
		if err := writeLicenses(dir); err != nil {
			t.Fatal(err)
		}
		file, err := os.ReadFile(filepath.Join(dir, licensesFile))
		if err != nil || string(file) != embeddedLicenses {
			t.Fatalf("license file changed: %v", err)
		}
	}
}
func TestProfileRefreshOnFirstQuest(t *testing.T) {
	var changes playerUpdates
	if changes.refresh(true) || !changes.refresh(false) || !changes.refresh(true) || changes.refresh(true) {
		t.Fatal("expected a refresh for the player name and only the following quest")
	}
}

func TestPausedEditorReturnsSaveToPython(t *testing.T) {
	h := host{data: t.TempDir(), assets: t.TempDir()}
	path := filepath.Join(h.data, "game.db")
	if err := os.WriteFile(path, nil, 0600); err != nil {
		t.Fatal(err)
	}
	// A trial opens the real save in WAL mode even when validation fails.
	// Missing players exercise that path without a game or master data.
	trial := command{Op: "edit", Payload: `{"action":"story_jump","user_id":1,"story":{"dry_run":true}}`}
	run := func(c command, expected string, want byte) {
		t.Helper()
		result, err := h.dispatch(c)
		if err != nil || !strings.Contains(result, expected) {
			t.Fatalf("edit: %s, %v", result, err)
		}
		// Inspect the on-disk read/write versions before reopening SQLite.
		// The embedded Python build deliberately omits WAL support.
		data, err := os.ReadFile(path)
		if err != nil || len(data) < 20 {
			t.Fatalf("read database header: length %d, error %v", len(data), err)
		}
		if data[18] != want || data[19] != want {
			t.Fatalf("paused=%v: SQLite header %v, want %d/%d", h.paused, data[18:20], want, want)
		}
	}
	run(trial, "Player not found", 2) // A live preview must leave the server in WAL mode.
	if _, err := h.dispatch(command{Op: "pause"}); err != nil {
		t.Fatal(err)
	}
	run(trial, "Player not found", 1) // Python can now take the automatic backup before an edit.

	// Both successful writes and failed trials must return a readable save.
	db, err := sql.Open("sqlite", path)
	if err != nil {
		t.Fatal(err)
	}
	_, err = db.Exec(`INSERT INTO users (user_id, uuid) VALUES (1, 'test')`)
	if closeErr := db.Close(); closeErr != nil {
		t.Fatal(closeErr)
	}
	if err != nil {
		t.Fatal(err)
	}
	gift := command{Op: "edit", Payload: `{"action":"grant_possession","user_id":1,"possession_type":5,"possession_id":100001,"count":1}`}
	run(gift, `"ok":true`, 1)
}
