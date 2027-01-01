package main

import (
	"context"
	"crypto/sha256"
	"errors"
	"fmt"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"reflect"
	"slices"
	"strings"
	"testing"
	"time"
)

type releaseTransport map[string]string

func (bodies releaseTransport) RoundTrip(r *http.Request) (*http.Response, error) {
	body, ok := bodies[r.URL.String()]
	if !ok {
		return nil, fmt.Errorf("unavailable: %s", r.URL)
	}
	return &http.Response{StatusCode: 200, Body: io.NopCloser(strings.NewReader(body)), Header: make(http.Header)}, nil
}

func TestAutoDeployChecksBeforeLaunch(t *testing.T) {
	newRelease := windowsRelease{Version: "9999.0.0", Bunker: "2.0.0", Runtime: strings.Repeat("a", 64), Executable: strings.Repeat("b", 64)}
	for _, tc := range []struct {
		name    string
		prefs   launcherPreferences
		release windowsRelease
		err     error
		offer   bool
	}{
		{"checks off", launcherPreferences{}, newRelease, nil, false},
		{"ask first", launcherPreferences{Updates: true}, newRelease, nil, true},
		{"automatic", launcherPreferences{Updates: true, AutoInstall: true}, newRelease, nil, true},
		{"builder only", launcherPreferences{Updates: true}, windowsRelease{Version: newRelease.Version}, nil, true},
		{"skipped", launcherPreferences{Updates: true, Skipped: newRelease.Version}, newRelease, nil, false},
		{"current", launcherPreferences{Updates: true}, windowsRelease{Version: version}, nil, false},
		{"offline", launcherPreferences{Updates: true}, windowsRelease{}, context.DeadlineExceeded, false},
	} {
		t.Run(tc.name, func(t *testing.T) {
			calls := 0
			got := startupOffer(tc.prefs, func(ctx context.Context) (windowsRelease, error) {
				calls++
				if _, ok := ctx.Deadline(); !ok {
					t.Fatal("startup check needs a deadline")
				}
				return tc.release, tc.err
			})
			if calls > 1 || (calls == 1) != tc.prefs.Updates || (got.Version != "") != tc.offer || tc.offer && got != tc.release {
				t.Fatalf("calls = %d, offer = %+v", calls, got)
			}
		})
	}
	// Under RecompLauncher no request is made, whatever the preferences say.
	managedInstall = true
	defer func() { managedInstall = false }()
	if got := startupOffer(launcherPreferences{Updates: true, AutoInstall: true}, func(context.Context) (windowsRelease, error) {
		t.Fatal("checked for a release under RecompLauncher")
		return newRelease, nil
	}); got.Version != "" {
		t.Fatalf("offer under RecompLauncher = %+v", got)
	}
}

func TestUpdateWaitsForLunarTearExit(t *testing.T) {
	update := &launcherUpdate{release: windowsRelease{Version: "1.0.0"}, serverDone: make(chan error, 1)}
	window := &resourceWindow{busy: true, services: true, running: true, update: update, restart: make(chan struct{})}
	if window.stopped(errStoppedFromLauncher, nil) != update || window.stopped(errReturnToLauncher, errors.New("player test exit")) != update {
		t.Fatal("lost the accepted release during shutdown")
	}
	done := make(chan struct{})
	go func() {
		window.installUpdate(context.Background(), "", "", update)
		close(done)
	}()
	select {
	case <-done:
		t.Fatal("started the update before Lunar Tear exited")
	case <-time.After(50 * time.Millisecond):
	}
	update.serverDone <- errors.New("test exit status")
	select {
	case <-done:
	case <-time.After(2 * time.Second):
		t.Fatal("update did not handle the server exit")
	}
	if window.busy || window.running || window.services || window.update != nil ||
		!strings.Contains(window.status, "Lunar Tear exited with an error") || !strings.Contains(window.status, "game exited with an error") {
		t.Fatalf("failed shutdown left the launcher in an invalid state: %q", window.status)
	}
	select {
	case <-window.restart:
		t.Fatal("restart after failed shutdown")
	default:
	}
}

func TestWindowsUpdateChannel(t *testing.T) {
	const api = "https://api.github.com/repos/veritr1x/reincomp/releases/latest"
	const feed = "https://veritr1x.github.io/bunker/version.json"
	const manifest = "https://veritr1x.github.io/bunker/" + windowsKit + "/runtime/runtime.json"
	const lock = "https://raw.githubusercontent.com/veritr1x/reincomp/v0.2.6/release.lock.json"
	exe := strings.Repeat("a", 64)
	runtime := `{"sourceExeSHA256":"` + exe + `"}`
	sha := fmt.Sprintf("%x", sha256.Sum256([]byte(runtime)))
	bodies := releaseTransport{api: `{"tag_name":"v0.2.6"}`, manifest: runtime,
		lock: `{"portable":{"bunkerVersion":"1.12.21","sha256":"` + exe + `"}}`}
	client := &http.Client{Transport: bodies}
	check := func(current string, install bool) {
		t.Helper()
		r, err := checkWindowsRelease(context.Background(), current, client)
		if err != nil || r.Version != "0.2.6" || r.installable() != install {
			t.Fatalf("current %s, release %+v, error %v", current, r, err)
		}
	}
	bodies[feed] = `{"version":"1.12.20","windows":true,"windowsRuntime":"` + sha + `"}`
	check("0.2.5", false) // Legacy Bunker-only feed.
	bodies[feed] = `{"version":"1.12.21","reincompVersion":"0.2.6","windows":true,"windowsRuntime":"` + sha + `"}`
	if gameRegion == "jp" {
		check("0.2.5", false) // Never offer a Global-only release.
		bodies[feed] = `{"version":"1.12.21","jp":` + bodies[feed] + "}"
		check("0.2.5", false) // A Global-only lock cannot authorize a JP update.
		bodies[lock] = `{"jp":` + bodies[lock] + "}"
		local := bodies[feed]
		bodies[feed] = strings.Replace(local, `"jp":{`, `"jp":{"separateSite":true,`, 1)
		check("0.2.5", false)
		bodies["https://veritr1x.github.io/reincomp/"+windowsKit+"/runtime/runtime.json"] = runtime
		check("0.2.5", true)
		bodies[feed] = local
	}
	check("0.2.5", true)
	// An old release, a different regional manifest or a bad pin must never
	// authorize an installer that contains a compiler instead of the runtime.
	originalLock := bodies[lock]
	local := strings.Repeat("b", 64)
	for _, tc := range []struct{ manifest, pin, want string }{
		{sha, local, local}, {exe, local, ""}, {sha, "bad", ""},
	} {
		bodies[lock] = strings.Replace(originalLock, "\"sha256\":", "\"firstLaunchSHA256\":\""+tc.pin+"\",\"runtimeManifestSHA256\":\""+tc.manifest+"\",\"sha256\":", 1)
		r, err := checkWindowsRelease(context.Background(), "0.2.5", client)
		if err != nil || !r.installable() || r.FirstLaunchSHA256 != tc.want {
			t.Fatalf("unexpected first-launch fallback pin: %+v %v", r, err)
		}
	}
	bodies[lock] = originalLock
	check("0.2.6", false)
	check("0.2.7", false)
	bodies[lock] = strings.Replace(bodies[lock], exe, strings.Repeat("b", 64), 1)
	check("0.2.5", false)
	bodies[manifest] += " "
	check("0.2.5", false)
	delete(bodies, feed)
	check("0.2.5", false)
	bodies[api] = `{"tag_name":"v0.2.7","prerelease":true}`
	if _, err := checkWindowsRelease(context.Background(), "0.2.5", client); err == nil {
		t.Fatal("accepted a prerelease")
	}
	if !newerVersion("0.2.10", "0.2.6") || newerVersion("0.2.5", "0.2.6") || newerVersion("invalid", "0.2.6") {
		t.Fatal("invalid ordering")
	}
}

func TestUpdateCancel(t *testing.T) {
	ctx, cancel := context.WithCancel(context.Background())
	update := &launcherUpdate{cancel: cancel}
	window := &resourceWindow{update: update}
	show := window.updateStatus(update)
	if show("Downloading the update · 4%"); window.status != "Downloading the update · 4%" {
		t.Fatalf("status = %q", window.status)
	}
	if err := window.cancelUpdate(); err != nil || ctx.Err() == nil {
		t.Fatalf("cancel: %v, context %v", err, ctx.Err())
	}
	// What the helper still says does not hide that it was canceled.
	if show("Downloading the update · 5%"); window.status != "Canceling the update…" {
		t.Fatalf("status = %q", window.status)
	}
	if window.cancelUpdate() == nil {
		t.Fatal("canceled twice")
	}
	window.update = nil
	if window.cancelUpdate() == nil {
		t.Fatal("canceled without an update")
	}
}

// RecompLauncher updates its own installations, and not a web builder's.
func TestManagedNote(t *testing.T) {
	root, exe := windowsInstall(t)
	if note := managedNote(root, exe); !strings.Contains(note, "Open it directly to update") {
		t.Errorf("a web builder's player: %q", note)
	}
	if note := managedNote(filepath.Dir(exe), exe); note != managedNotice {
		t.Errorf("RecompLauncher's installation: %q", note)
	}
}

// Under RecompLauncher a page that asks anyway gets no release, and cannot start an update.
func TestManagedLauncherOffersNoUpdate(t *testing.T) {
	previous := managedInstall
	t.Cleanup(func() { managedInstall = previous })
	managedInstall = true
	menu := directTestLauncher(t)
	ask := func(method, path, origin string) (int, string) {
		t.Helper()
		req, err := http.NewRequest(method, menu.homeURL+path, nil)
		if err != nil {
			t.Fatal(err)
		}
		if origin == "" {
			origin = "http://" + req.URL.Host
		}
		req.Header.Set("Origin", origin)
		resp, err := http.DefaultClient.Do(req)
		if err != nil {
			t.Fatal(err)
		}
		defer resp.Body.Close()
		body, _ := io.ReadAll(resp.Body)
		return resp.StatusCode, string(body)
	}
	if status, body := ask("GET", "update", ""); status != 200 || !strings.Contains(body, `"available":false`) {
		t.Errorf("update: HTTP %d, %s", status, body)
	}
	if status, body := ask("GET", "preferences", ""); status != 200 || !strings.Contains(body, `"managed":true`) || !strings.Contains(body, managedNotice) {
		t.Errorf("preferences: HTTP %d, %s", status, body)
	}
	if status, body := ask("POST", "install-update?stop=1", ""); status != 409 || !strings.Contains(body, managedNotice) || menu.update != nil {
		t.Errorf("install-update: HTTP %d, %s", status, body)
	}
	// Without an update there is nothing to cancel, and only the launcher's own page may.
	if status, _ := ask("POST", "cancel-update", ""); status != 409 {
		t.Errorf("cancel-update: HTTP %d", status)
	}
	if status, _ := ask("POST", "cancel-update", "http://example.com"); status != 403 {
		t.Errorf("cancel-update from another page: HTTP %d", status)
	}
}

func TestHelperError(t *testing.T) {
	status := errors.New("exit status 1")
	if err := helperError("No space left.\n", status); err.Error() != "No space left." || !errors.Is(err, status) {
		t.Errorf("error = %v", err)
	}
	if err := helperError("", status); strings.Contains(err.Error(), "exit status") {
		t.Errorf("error = %v", err)
	}
}

// updateChild stands in for the Python that runs update_player.py.
// UPDATE_CHILD is the player its build makes; "locked" is one that cannot be
// swapped in.
func updateChild() {
	args := os.Args[1:]
	args = args[slices.Index(args, "utf8")+1:]
	if script, err := os.ReadFile(args[0]); err != nil || string(script) != updateHelper {
		fmt.Fprintln(os.Stderr, "the helper is not", args[0])
		os.Exit(1)
	}
	args = args[1:]
	player := os.Getenv("UPDATE_CHILD")
	switch args[0] {
	case "build": // ROOT CANDIDATE BUNKER RUNTIME EXECUTABLE ORIGIN
		if player == "local compiler" && !slices.Contains(args[7:], "local") {
			fmt.Println("Downloading runtime")
			fmt.Fprintln(os.Stderr, "Runtime part unavailable")
			os.Exit(runtimeUnavailableExit)
		}
		if player != "local compiler" && slices.Contains(args[7:], "local") {
			fmt.Fprintln(os.Stderr, "unexpected compiler fallback")
			os.Exit(1)
		}
		if args[6] != "" {
			fmt.Fprintln(os.Stderr, "the build was given a launcher window")
			os.Exit(1)
		}
		if os.WriteFile(args[2], []byte(player), 0644) != nil {
			os.Exit(1)
		}
		fmt.Println("Compiling the player")
		fmt.Println("Compiling the player")
		fmt.Printf("VERIFIED %x\n", sha256.Sum256([]byte(player)))
	case "install": // ROOT CANDIDATE EXE DIGEST
		if player == "locked" {
			fmt.Fprintln(os.Stderr, "move new in failed (WinError 5): Access denied.")
			os.Exit(1)
		}
		if os.Rename(args[3], filepath.Join(filepath.Dir(args[2]), "old.exe")) != nil || os.Rename(args[2], args[3]) != nil {
			os.Exit(1)
		}
	default:
		os.Exit(1)
	}
	os.Exit(0)
}

// -update on Windows rebuilds the player without a launcher window and swaps
// it in while this launcher runs. The new player is not started.
func TestWindowsTerminalUpdate(t *testing.T) {
	root, exe := windowsInstall(t)
	python := filepath.Join(root, "pods", "python", "python.exe")
	if err := errors.Join(os.MkdirAll(filepath.Dir(python), 0755), copyFile(os.Args[0], python), os.Chmod(python, 0755)); err != nil {
		t.Fatal(err)
	}
	release := func(player string) windowsRelease {
		t.Setenv("UPDATE_CHILD", player)
		return windowsRelease{Version: "9999.0.0", Bunker: "2.0.0", Runtime: strings.Repeat("a", 64), Executable: fmt.Sprintf("%x", sha256.Sum256([]byte(player)))}
	}
	var said []string
	update := func(release windowsRelease) error {
		said = nil
		return updatePlayer(context.Background(), root, exe, release, "", func(s string) { said = append(said, s) }, func(string) { t.Error("a page was opened") })
	}
	check := func(want string) {
		t.Helper()
		if got, _ := os.ReadFile(exe); string(got) != want {
			t.Errorf("the player is %q, want %q", got, want)
		}
		if stages, _ := filepath.Glob(filepath.Join(filepath.Dir(exe), updatePrefix+"*")); len(stages) != 0 {
			t.Errorf("left %q", stages)
		}
	}
	normal := release("new player")
	normal.FirstLaunchSHA256 = strings.Repeat("c", 64)
	if err := update(normal); err != nil || !reflect.DeepEqual(said, []string{"Compiling the player", "Compiling the player"}) {
		t.Fatalf("update: %v, said %q", err, said)
	}
	check("new player")
	// A swap that fails says why, and the installed player stays.
	if err := update(release("locked")); err == nil || err.Error() != "move new in failed (WinError 5): Access denied." {
		t.Fatalf("a player that cannot be swapped in: %v", err)
	}
	check("new player")
	// A build that is not the published player is not installed.
	other := release("another build")
	other.FirstLaunchSHA256 = other.Executable
	other.Executable = strings.Repeat("b", 64)
	if err := update(other); err == nil || !strings.Contains(err.Error(), "verification") {
		t.Fatalf("an unpublished build: %v", err)
	}
	check("new player")
	local := release("local compiler")
	local.Executable = strings.Repeat("b", 64)
	if err := update(local); err == nil || !strings.Contains(err.Error(), "Runtime part unavailable") {
		t.Fatal("accepted local compilation without a separate installer pin")
	}
	check("new player")
	local.FirstLaunchSHA256 = strings.Repeat("c", 64)
	if err := update(local); err == nil || !strings.Contains(err.Error(), "verification") {
		t.Fatalf("accepted an unverified compiler package: %v", err)
	}
	check("new player")
	local.FirstLaunchSHA256 = fmt.Sprintf("%x", sha256.Sum256([]byte("local compiler")))
	if err := update(local); err != nil || len(said) != 5 || said[0] != "Downloading runtime" ||
		!strings.Contains(said[1], "on the next start") || !strings.Contains(said[4], "next start compiles") {
		t.Fatalf("runtime fallback: %v, said %q", err, said)
	}
	check("local compiler")
}
