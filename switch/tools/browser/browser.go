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
	"strings"
	"syscall"
	"time"
	"unsafe"

	"github.com/go-webengine/engine"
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
	data, assets            string
	session                 uint32
	route                   string
	home, programs, current *page
	pressed                 bool
	dark                    bool
	stamp                   [5]int64
	warm                    bool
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

func runSwitchBrowser(data, assets string) {
	ui := &browser{data: data, assets: assets}
	ui.prepare()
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
			b.warm = false
		}
	}()
	b.programs, _ = render(podHTML)
	b.refresh()
}
func (b *browser) refresh() {
	stamp := b.revision()
	if b.home != nil && stamp == b.stamp {
		return
	}
	if home, err := render(b.overview()); err == nil && len(home.controls) > 0 {
		b.home = home
		b.stamp = stamp
		b.warm = true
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
		b.refresh()
	}
}
func (b *browser) event(kind int, p []byte) {
	defer func() {
		if recover() != nil {
			b.end(true)
		}
	}()
	id := binary.LittleEndian.Uint32(p)
	if kind == 4 {
		showGamePage(id, p[12:])
		return
	}
	if kind == 1 {
		b.session = id
		b.pressed = false
		b.open("overview")
		return
	}
	if b.session != id {
		return
	}
	if kind == 3 {
		b.current = nil
		b.refresh()
		return
	}
	if b.current == nil {
		return
	}
	flags := binary.BigEndian.Uint16(p[10:])
	pressed := flags&1 != 0
	down := pressed && !b.pressed
	b.pressed = pressed
	switch {
	case flags&32 != 0:
		b.open("overview")
	case flags&2 != 0:
		if b.route == "overview" {
			b.end(false)
		} else {
			b.open("overview")
		}
	case down:
		pt := image.Pt(int(binary.BigEndian.Uint16(p[4:])), int(binary.BigEndian.Uint16(p[6:])))
		for _, c := range b.current.controls {
			if pt.In(c.bounds) {
				b.open(c.action)
				break
			}
		}
	}
}

func (b *browser) overview() string {
	source := mobile.LauncherHome(b.data, b.assets, b.data)
	start := strings.Index(source, "<style>")
	end := strings.Index(source, "</style>")
	if start < 0 || end < start {
		return ""
	}
	// The entry page is Bunker's own HTML, JS, illustrations and snapshot.
	// The embedded renderer treats button children as plain text. Give them
	// a semantic role so the nested portraits and progress bars lay out.
	source = source[:start+7] + homeCSS + source[end:]
	source = strings.NewReplacer("<button", `<div role="button"`, "</button>", "</div>",
		"Array.from(document.images)", "Array.from(document.images || [])").Replace(source)
	return strings.Replace(source, "</body>", fmt.Sprintf(homeStatus, b.dark)+"</body>", 1)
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
	return p, nil
}

func (b *browser) open(route string) {
	if route == "close" || route == "deploy" {
		b.end(false)
		return
	}
	if route == "theme" {
		b.dark = !b.dark
		b.home = nil
		route = "overview"
	}
	var err error
	switch route {
	case "overview":
		if b.home == nil {
			b.home, err = render(b.overview())
		}
		b.current = b.home
	default:
		if b.programs == nil {
			b.programs, err = render(podHTML)
		}
		b.current = b.programs
		route = "programs"
	}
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
