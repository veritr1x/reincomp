package main

import (
	"image"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestWebMenu(t *testing.T) {
	ui := &browser{data: t.TempDir(), assets: t.TempDir()}
	// A first launch can open the dashboard before a save exists.
	home, err := render(ui.overview())
	if err != nil || home == nil {
		t.Fatalf("render overview: %v", err)
	}
	menu, err := renderHTML(podHTML, true)
	if err != nil || menu == nil {
		t.Fatalf("render programs: %v", err)
	}
	if len(menu.controls) < 18 {
		t.Fatalf("only %d Pod links", len(menu.controls))
	}
	routes := map[string]bool{}
	for _, page := range []*page{home, menu} {
		if len(page.frame) != screenW*screenH*4 {
			t.Fatal("incomplete frame")
		}
		for _, target := range page.controls {
			if !target.bounds.In(image.Rect(0, 0, screenW, screenH)) {
				t.Errorf("%s outside screen (%v)", target.action, target.bounds)
			}
			routes[target.action] = true
		}
	}
	for _, route := range []string{"programs", "overview", "controller", "mods", "display", "weapons", "decks", "language"} {
		if !routes[route] {
			t.Errorf("%s missing from navigation", route)
		}
	}
	for route := range routes {
		switch route {
		case "programs", "deploy", "close", "theme", "overview":
			continue
		case "options":
			route = "mods"
		}
		panel := ui.program(route, 0)
		if panel == nil {
			t.Errorf("missing route %s", route)
			continue
		}
		page, err := renderHTML(panel.html(false), true)
		if err != nil || page == nil || len(page.controls) < 4 {
			t.Errorf("no links on %s, error %v", route, err)
			continue
		}
		for _, link := range page.controls {
			if !link.bounds.In(image.Rect(0, 0, screenW, screenH)) {
				t.Errorf("%s has an offscreen link %s %v", route, link.action, link.bounds)
			}
		}
	}
}

func TestWebProfile(t *testing.T) {
	const model = `<script type="application/json" id="model">{"Player":{"Name":"\u003cimg\u003e","Gold":234,"Level":13}}</script>`
	b := browser{data: t.TempDir(), player: publicProfile(model)}
	if b.player.Gold != 234 || b.player.Guest {
		t.Fatal("missing Overview account")
	}
	if strings.Contains(b.program("users", 0).html(false), "<img>") {
		t.Fatal("profile data became markup")
	}
	if !publicProfile("").Guest || !publicProfile("<html>").Guest {
		t.Fatal("expected guest")
	}
	if b.program("unknown", 0) != nil {
		t.Fatal("unexpected program")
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
func TestNameSavedDuringRender(t *testing.T) {
	initial := &page{}
	previous := make(chan *browser, 1)
	ui := &browser{data: t.TempDir(), assets: t.TempDir(), home: initial, loading: previous}
	ui.stamp = ui.revision()
	var event [packetSize]byte
	ui.event(6, event[:])
	ui.event(6, event[:])
	if !ui.playerChanged || ui.loading != previous {
		t.Fatal("name changes must coalesce while a render is in flight")
	}
	previous <- &browser{home: &page{}}
	ui.event(5, event[:])
	if ui.playerChanged || ui.loading == nil || ui.loading == previous || ui.home != initial {
		t.Fatal("stale overview replaced the page or a matching file stamp hid the new player")
	}
	ui.acceptUpdate()
	if ui.loading != nil || ui.home == initial {
		t.Fatal("replacement page was not published")
	}
}
func TestProfileRefreshOnFirstQuest(t *testing.T) {
	var changes playerUpdates
	if changes.refresh(true) || !changes.refresh(false) || !changes.refresh(true) || changes.refresh(true) {
		t.Fatal("expected a refresh for the player name and only the following quest")
	}
}
