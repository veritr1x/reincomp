package main

import (
	"context"
	"encoding/binary"
	"errors"
	"fmt"
	"image"
	"os"
	"path/filepath"
	"runtime"
	"sort"
	"strconv"
	"strings"
	"sync/atomic"
	"syscall"
	"time"
	"unsafe"

	"github.com/go-webengine/engine"
	"lunar-tear/server/internal/service"
	"lunar-tear/server/mobile"
)

// The browser runs on a goroutine separate from the game, graphics and
// application server. No network client is linked into the HTML renderer.
const (
	screenW       = 1280
	screenH       = 720
	packetSize    = 12 + 513
	browserOrigin = "http://bunker.local"
)

type hitArea struct {
	bounds image.Rectangle
	action string
}
type page struct {
	frame    []byte
	controls []hitArea
}
type browser struct {
	data, assets             string
	session                  uint32
	route                    string
	home, programs, current  *page
	otherHome, otherPrograms *page
	source                   string
	pressed                  bool
	dark                     bool
	stamp                    [5]int64
	player                   profile
	panels                   map[string]*page
	focus                    int
	stack                    []string
	loading                  chan *browser
	playerChanged            bool
}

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

func runSwitchBrowser(data, assets string) {
	if err := writeLicenses(data); err != nil {
		fmt.Println("Switch: could not write license file")
	}
	ui := &browser{data: data, assets: assets}
	ui.prepare()
	if ui.player.Guest || ui.player.Story.Progress.Total == 0 {
		updatesOnSave.pendingQuest.Store(true)
	}
	var packet [packetSize]byte
	for {
		kind := exchange(0, 0, packet[:])
		if kind < 0 {
			return
		}
		ui.event(kind, packet[:])
	}
}

// Snapshot caching costs just one screen per page, without retaining a
// live DOM, a JS interpreter or decoded textures. The game uses a single
// local account. Refresh after a save, never on a controller movement.
func (b *browser) revision() (stamp [5]int64) {
	for i, file := range []string{"game.db", "game.db-wal", "calendar.json", "patcher/active.json", "battle_mods.conf"} {
		if st, err := os.Stat(filepath.Join(b.data, file)); err == nil {
			stamp[i] = st.ModTime().UnixNano() ^ st.Size()
		}
	}
	return
}

func (b *browser) prepare() {
	defer func() {
		if recover() != nil {
			b.home = nil
		}
	}()
	b.programs, _ = b.renderPrograms()
	b.refresh()
}
func (b *browser) refresh() {
	stamp := b.revision()
	if b.home != nil && stamp == b.stamp {
		return
	}
	b.source = ""
	if home, err := render(b.overview()); err == nil && len(home.controls) > 0 {
		b.home = home
		b.otherHome = nil
		b.stamp = stamp
		b.panels = nil
	}
}

// A warm page is immediately interactive. A save may have changed during
// play. Repaint it off the event loop, even if the panel closes or is
// opened again while Bunker is preparing the local artwork.
func (b *browser) refreshAsync() {
	if b.loading != nil || (!b.playerChanged && b.home != nil && b.revision() == b.stamp) {
		return
	}
	b.playerChanged = false
	updates := make(chan *browser, 1)
	b.loading = updates
	snapshot := &browser{data: b.data, assets: b.assets, dark: b.dark}
	go func() {
		defer func() {
			if recover() != nil {
				snapshot.home = nil
			}
			updates <- snapshot
			exchange(7, 0, nil)
		}()
		snapshot.refresh()
	}()
}

func (b *browser) acceptUpdate() {
	if b.loading == nil {
		return
	}
	ready := <-b.loading
	b.loading = nil
	if b.playerChanged {
		// Another name was committed while the previous page was rendering.
		b.refreshAsync()
		return
	}
	if ready.home == nil {
		return
	}
	if b.dark != ready.dark {
		b.refreshAsync()
		return
	}
	b.source, b.otherHome = ready.source, nil
	b.home, b.player, b.stamp = ready.home, ready.player, ready.stamp
	b.panels = nil
	if b.current != nil && b.route == "overview" {
		b.current = b.home
		exchange(1, b.session, b.home.frame)
	}
}

func (b *browser) end(failed bool) {
	if failed {
		exchange(3, b.session, nil)
	} else {
		exchange(2, b.session, nil)
	}
	b.current = nil
	b.pressed = false
	if !failed {
		b.refreshAsync()
	}
}
func (b *browser) event(kind int, p []byte) {
	defer func() {
		if recover() != nil {
			b.end(true)
		}
	}()
	id := binary.LittleEndian.Uint32(p)
	if kind == 6 {
		b.playerChanged = true
		b.refreshAsync()
		return
	}
	if kind == 5 {
		b.acceptUpdate()
		return
	}
	if kind == 4 {
		showGamePage(id, p[12:])
		return
	}
	if kind == 1 {
		b.session = id
		b.stack = nil
		b.pressed = false
		b.open("overview")
		b.refreshAsync()
		return
	}
	if b.session != id {
		return
	}
	if kind == 3 {
		b.current = nil
		b.refreshAsync()
		return
	}
	if b.current == nil {
		return
	}
	flags := binary.BigEndian.Uint16(p[10:])
	pressed := flags&1 != 0
	down := pressed && !b.pressed
	b.pressed = pressed
	b.input(flags, image.Pt(int(binary.BigEndian.Uint16(p[4:])), int(binary.BigEndian.Uint16(p[6:]))), down)
}

func (b *browser) overview() string {
	if b.source == "" {
		b.source = mobile.LauncherHome(b.data, b.assets, b.data)
	}
	source := b.source
	b.player = publicProfile(source)
	start := strings.Index(source, "<style>")
	end := strings.Index(source, "</style>")
	if start < 0 || end < start {
		return ""
	}
	// The entry page is Bunker's own HTML, JS, illustrations and snapshot.
	// The embedded renderer treats button children as plain text. Give them
	// a semantic role so the nested portraits and progress bars lay out.
	source = source[:start+7] + homeCSS + source[end:]
	// An empty event schedule or a first launch has no installed banner.
	// Keep Bunker's dial visible as the navigation illustration in that case.
	for _, name := range []string{"Hero", "Story", "Banner"} {
		if strings.Contains(source, `"`+name+`":"data:image/`) {
			continue
		}
		key := `data-art="` + name + `"`
		at := strings.Index(source, key)
		if at < 0 {
			continue
		}
		begin, end := strings.LastIndex(source[:at], "<img"), strings.Index(source[at:], ">")
		if begin >= 0 && end >= 0 {
			source = source[:begin] + `<img class="compass" alt="" src="` + compassArt + `">` + source[begin:]
		}
	}
	source = strings.NewReplacer("<button", `<div role="button"`, "</button>", "</div>",
		"Array.from(document.images)", "Array.from(document.images || [])").Replace(source)
	return strings.Replace(source, "</body>", fmt.Sprintf(homeStatus, b.dark)+"</body>", 1)
}

func (b *browser) renderPrograms() (*page, error) {
	source := podHTML
	if b.dark {
		source = strings.Replace(source, "<html ", `<html data-theme="dark" `, 1)
	}
	return renderHTML(source, true)
}

func render(source string) (*page, error) { return renderHTML(source, false) }
func renderHTML(source string, static bool) (*page, error) {
	if source == "" {
		return nil, errors.New("no page")
	}
	ctx := context.Background()
	e := engine.New()
	e.DisableJS = static
	e.JSTimeout = 5 * time.Second
	e.MaxRequests = 32
	e.Fetcher = func(_ context.Context, u string) ([]byte, string, error) {
		if u == browserOrigin+"/" {
			return []byte(source), "text/html", nil
		}
		return nil, "", errors.New("only embedded pages can be opened")
	}
	d, err := e.Open(ctx, browserOrigin+"/", image.Rect(0, 0, screenW, screenH))
	if err != nil {
		return nil, err
	}
	defer d.Close()
	im, _, err := d.Frame()
	if err != nil {
		return nil, err
	}
	p := &page{frame: make([]byte, 4*screenW*screenH)}
	stride := screenW * 4
	for y := 0; y < min(screenH, im.Rect.Dy()); y++ {
		copy(p.frame[y*stride:(y+1)*stride], im.Pix[y*im.Stride:y*im.Stride+min(stride, 4*im.Rect.Dx())])
	}
	for node, r := range d.Elements() {
		action, _ := node.Attribute("data-go")
		if action == "" && node.Tag == "a" {
			href, _ := node.Attribute("href")
			if strings.HasPrefix(href, "/") {
				action = href[1:]
			}
		}
		if nodeID, _ := node.Attribute("id"); nodeID == "system" {
			action = "system"
		}
		if action == "" || r.W < 1 || r.H < 1 {
			continue
		}
		p.controls = append(p.controls, hitArea{image.Rect(int(r.X), int(r.Y), int(r.X+r.W), int(r.Y+r.H)), action})
	}
	sort.Slice(p.controls, func(i, j int) bool {
		a, c := p.controls[i].bounds.Min, p.controls[j].bounds.Min
		if a.Y != c.Y {
			return a.Y < c.Y
		}
		if a.X != c.X {
			return a.X < c.X
		}
		return p.controls[i].action < p.controls[j].action
	})
	return p, nil
}

func (b *browser) input(flags uint16, pt image.Point, down bool) {
	if flags&32 != 0 {
		b.open("overview")
		return
	}
	if flags&2 != 0 {
		if b.route == "overview" {
			b.end(false)
			return
		}
		route := "overview"
		if n := len(b.stack); n > 0 {
			route = b.stack[n-1]
			b.stack = b.stack[:n-1]
		}
		b.route = ""
		b.open(route)
		return
	}
	controls := b.current.controls
	if flags&12 != 0 && len(controls) > 0 {
		next := 1
		if flags&8 != 0 {
			next = -1
			if b.focus < 0 {
				b.focus = 0
			}
		}
		b.focus = (b.focus + len(controls) + next) % len(controls)
		box := controls[b.focus].bounds
		centre := box.Min.Add(box.Max).Div(2)
		var coord [4]byte
		binary.LittleEndian.PutUint16(coord[:], uint16(centre.X))
		binary.LittleEndian.PutUint16(coord[2:], uint16(centre.Y))
		exchange(6, b.session, coord[:])
		return
	}
	if down || flags&16 != 0 {
		for _, c := range controls {
			if pt.In(c.bounds) {
				b.open(c.action)
				return
			}
		}
		if flags&16 != 0 && b.focus >= 0 && b.focus < len(controls) {
			b.open(controls[b.focus].action)
		}
	}
}

func (b *browser) open(route string) {
	if route == "close" || route == "deploy" {
		b.end(false)
		return
	}
	if route == "theme" {
		b.dark = !b.dark
		b.home, b.otherHome = b.otherHome, b.home
		b.programs, b.otherPrograms = b.otherPrograms, b.programs
		b.panels = nil
		route = "overview"
	}
	if route == "options" {
		route = "mods"
	}
	change := uint32(0)
	if name, ok := strings.CutPrefix(route, "toggle/"); ok {
		id, err := strconv.Atoi(name)
		if err != nil || id < 1 || id > 16 || id&(id-1) != 0 {
			return
		}
		change = uint32(id)
		route = b.route
		delete(b.panels, route)
	}
	if route == "overview" {
		b.stack = nil
	} else if b.route != "" && b.route != route {
		if len(b.stack) > 15 {
			b.stack = b.stack[1:]
		}
		b.stack = append(b.stack, b.route)
	}
	var err error
	switch route {
	case "overview":
		if b.home == nil {
			b.home, err = render(b.overview())
		}
		b.current = b.home
	case "programs":
		if b.programs == nil {
			b.programs, err = b.renderPrograms()
		}
		b.current = b.programs
	default:
		b.current = b.panels[route]
		if b.current == nil {
			flags := b.gameSetting(change)
			panel := b.program(route, flags)
			if panel == nil {
				b.open("programs")
				return
			}
			b.current, err = renderHTML(panel.html(b.dark), true)
			if b.panels == nil || len(b.panels) >= 5 {
				b.panels = make(map[string]*page)
			}
			if err == nil {
				b.panels[route] = b.current
			}
		}
	}
	b.focus = -1
	b.route = route
	if err != nil || b.current == nil || exchange(1, b.session, b.current.frame) < 0 {
		b.end(true)
	}
}

const homeStatus = `<script>
window.bunkerStatus({platform:"Nintendo Switch",inGame:true,ready:true,busy:false,desktop:false,
canPlay:true,canClose:true,canChoose:false,canEdit:true,canArchive:true,files:"SD",server:"Bunker",dark:%t});
document.querySelector('[data-go=theme]').textContent='◐';
document.querySelector('[data-go=close]').textContent='×';
</script>`
