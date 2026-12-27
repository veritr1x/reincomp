package main

// Offline Pod Programs use the same public Overview model and the same
// selected local player as Bunker. Never expose account identifiers in the
// document. Keep save editing out of the running server's read session.
import (
	"context"
	"database/sql"
	"encoding/binary"
	"encoding/json"
	"fmt"
	"html"
	"net/url"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"time"

	"lunar-tear/server/internal/bunkerversion"
)

type tally struct{ Done, Total int }
type profile struct {
	Guest                   bool
	Name                    string
	Level, Free, Paid, Gold int64
	Story                   struct {
		Season, Title string
		Number        int
		Progress      tally
	}
	Daily, Costumes, Weapons tally
	Team                     struct {
		Arena       bool
		Slot, Power int
	}
	Content struct {
		Mode, Banner string
		Items        tally
		Summons      int
	}
}

func (n tally) text() string { return fmt.Sprintf("%d / %d", n.Done, n.Total) }
func publicProfile(source string) profile {
	var data struct{ Player profile }
	_, part, ok := strings.Cut(source, `<script type="application/json" id="model">`)
	if ok {
		raw, _, _ := strings.Cut(part, "</script>")
		if json.Unmarshal([]byte(raw), &data) == nil {
			return data.Player
		}
	}
	return profile{Guest: true}
}

type podTile struct{ label, value, action string }
type podPanel struct {
	title, detail string
	tiles         []podTile
}

func (p *podPanel) add(label string, value any, action string) {
	p.tiles = append(p.tiles, podTile{label, fmt.Sprint(value), action})
}
func (p *podPanel) html(dark bool) string {
	theme := "light"
	if dark {
		theme = "dark"
	}
	q := html.EscapeString
	var out strings.Builder
	fmt.Fprintf(&out, `<!DOCTYPE html><html lang="en" data-theme="%s"><head><meta charset="utf-8"><style>%s</style></head>
<body><header><a href="/overview">‹ Overview</a><a href="/programs">Pod Programs</a><strong>%s</strong></header>
<main><p>%s</p><section>`, theme, panelCSS, q(p.title), q(p.detail))
	for _, tile := range p.tiles {
		tag, attr := "div", ""
		if tile.action != "" {
			tag = "a"
			attr = ` href="/` + q(tile.action) + `"`
		}
		fmt.Fprintf(&out, `<%s%s><small>%s</small><strong>%s</strong></%s>`, tag, attr, q(tile.label), q(tile.value), tag)
	}
	out.WriteString(`</section></main><footer><a href="/programs">All programs</a><a href="/close">Return to game</a></footer></body></html>`)
	return out.String()
}

func (b *browser) gameSetting(toggle uint32) int {
	buf := [4]byte{}
	binary.LittleEndian.PutUint32(buf[:], toggle)
	return exchange(5, b.session, buf[:])
}

func on(v bool) string {
	if v {
		return "On"
	}
	return "Off"
}
func selected(v, alternative string) string {
	if v != "" {
		return v
	}
	return alternative
}

// Bunker's server keeps the live game database in WAL mode. Use a
// short, read-only connection with a bounded wait, as Overview does.
func (b *browser) stats(p *podPanel, labels []string, query string) {
	if b.player.Guest {
		return
	}
	path := filepath.Join(b.data, "game.db")
	file := url.URL{Scheme: "file", Path: path, RawQuery: "mode=ro&_pragma=query_only(1)&_pragma=busy_timeout(100)"}
	db, err := sql.Open("sqlite", file.String())
	if err != nil {
		return
	}
	defer db.Close()
	ctx, cancel := context.WithTimeout(context.Background(), 2*time.Second)
	defer cancel()
	values := make([]int64, len(labels))
	args := make([]any, len(labels))
	for i := range labels {
		args[i] = &values[i]
	}
	const who = "(SELECT user_id FROM users WHERE uuid=(SELECT uuid FROM sessions ORDER BY rowid DESC LIMIT 1))"
	if err = db.QueryRowContext(ctx, strings.ReplaceAll(query, "@player", who)).Scan(args...); err == nil {
		for i, label := range labels {
			p.add(label, values[i], "")
		}
	}
}

func (b *browser) program(route string, flags int) *podPanel {
	v := b.player
	p := &podPanel{}
	level := "Level " + strconv.FormatInt(v.Level, 10)
	if v.Guest {
		level = "Play once to create a profile"
	}
	title := selected(v.Story.Title, "Prologue")
	if v.Story.Season != "" {
		title = v.Story.Season + " · " + title
	}
	switch route {
	case "system", "server", "files":
		p.title = "System"
		p.detail = "The game and Bunker run on this console. Game files stay on the SD card."
		p.add("Bunker", bunkerversion.Version, "")
		p.add("Player", selected(v.Name, "Local player"), "users")
		p.add("Game data", "SD card", "archive")
		p.add("Save data", "Local files", "backups")
		p.add("Licenses", "data/"+licensesFile, "")
		p.add("Controls", "Button guide", "controller")
	case "display":
		p.title = "Display"
		p.detail = "The frame counter measures frames presented by the game. Your counter choice lasts until the game closes."
		p.add("Frame rate card", on(flags&8 != 0), "toggle/8")
		p.add("Frame target", "60 FPS", "")
		p.add("Output", "1280 × 720", "")
		p.add("Reflections", "On", "")
		p.add("Shadows", "On", "")
		p.add("Bloom and vignette", "On", "")
	case "controller":
		p.title = "Controller"
		p.detail = "Use the touch screen or move the pointer with the stick. The speed setting applies to Bunker for this session."
		speed := "Normal"
		if flags&16 != 0 {
			speed = "Fast"
		}
		p.add("Pointer speed", speed, "toggle/16")
		p.add("Point and press", "Stick and A", "")
		p.add("Next or previous", "R or L", "")
		p.add("Open selection", "ZR", "")
		p.add("Return to Overview", "Y or −", "")
		p.add("Close Bunker", "+", "close")
	case "mods":
		p.title = "Mods"
		p.detail = "Changes apply to battles immediately and are saved on this console. Scripted battles may require the original rules."
		p.add("No death", on(flags&1 != 0), "toggle/1")
		p.add("One hit", on(flags&2 != 0), "toggle/2")
		p.add("Zero cooldown", on(flags&4 != 0), "toggle/4")
		p.add("Screen", "Display", "display")
		p.add("Buttons", "Controller", "controller")
		p.add("Players", "Profile", "users")
	case "archive":
		p.title = "Archive"
		p.detail = "Review this save’s progress and collection. Use the Library in the game to replay unlocked stories."
		p.add("Chapter", title, "story")
		p.add("Daily missions", v.Daily.text(), "missions")
		p.add("Team power", v.Team.Power, "decks")
		p.add("Costumes", v.Costumes.text(), "costumes")
		p.add("Weapons", v.Weapons.text(), "weapons")
		p.add("Memoirs", "View collection", "memoirs")
	case "users":
		p.title = "Players"
		p.detail = selected(v.Name, "Local player") + " · " + level
		p.add("Player level", v.Level, "")
		p.add("Story", title, "story")
		p.add("Team power", v.Team.Power, "decks")
		p.add("Costumes", v.Costumes.text(), "costumes")
		p.add("Weapons", v.Weapons.text(), "weapons")
		p.add("Wallet", "Items", "items")
	case "items":
		p.title = "Items"
		p.detail = "Your current balance and materials."
		p.add("Gold", v.Gold, "")
		p.add("Free gems", v.Free, "")
		p.add("Paid gems", v.Paid, "")
		b.stats(p, []string{"Kinds of materials", "Total materials"}, "SELECT count(*),coalesce(sum(count),0) FROM user_materials WHERE user_id=@player AND count>0")
		p.add("Inbox", "Gifts", "gift")
	case "costumes", "weapons", "memoirs", "upgrades":
		kind := map[string]string{"costumes": "Costumes", "weapons": "Weapons", "memoirs": "Memoirs", "upgrades": "Companions"}[route]
		table := map[string]string{"costumes": "user_costumes", "weapons": "user_weapons", "memoirs": "user_parts", "upgrades": "user_companions"}[route]
		p.title = kind
		p.detail = "Collection totals for this player. Use Enhance in the game to level up your equipment."
		if route == "upgrades" {
			p.title = "Upgrades"
		}
		b.stats(p, []string{kind + " owned", "Highest level", "Level 10 or higher"}, "SELECT count(*),coalesce(max(level),0),count(*) FILTER (WHERE level>=10) FROM "+table+" WHERE user_id=@player")
		p.add("Costume collection", v.Costumes.text(), "costumes")
		p.add("Weapon collection", v.Weapons.text(), "weapons")
		p.add("Team", "Deck Builder", "decks")
	case "decks":
		p.title = "Deck Builder"
		p.detail = "Review the active team here. Open Loadout in the game to change party members or equipment."
		mode := "Quest"
		if v.Team.Arena {
			mode = "Arena"
		}
		p.add("Deck", mode+" "+strconv.Itoa(v.Team.Slot), "")
		p.add("Power", v.Team.Power, "")
		b.stats(p, []string{"Highest deck power"}, "SELECT coalesce(max(power),0) FROM user_decks WHERE user_id=@player")
		p.add("Costumes", v.Costumes.text(), "costumes")
		p.add("Weapons", v.Weapons.text(), "weapons")
		p.add("Companions", "Upgrades", "upgrades")
	case "missions":
		p.title = "Missions"
		p.detail = "Check your progress here, then claim rewards in the game."
		p.add("Daily missions", v.Daily.text(), "")
		b.stats(p, []string{"Missions cleared", "Quests cleared"}, "SELECT (SELECT count(*) FROM user_missions WHERE user_id=@player AND clear_datetime>0),count(*) FROM user_quests WHERE user_id=@player AND clear_count>0")
		p.add("Rewards", "Gifts", "gift")
	case "gift":
		p.title = "Gift"
		p.detail = "Collect available gifts in the game. Sending items from the save editor requires a stopped server."
		b.stats(p, []string{"Unclaimed", "Claimed"}, "SELECT count(*) FILTER (WHERE is_received=0),count(*) FILTER (WHERE is_received!=0) FROM user_gifts WHERE user_id=@player")
		p.add("Balances", "Items", "items")
	case "story":
		p.title = "Story Jump"
		p.detail = "Your last saved location. Changing chapters through the save editor requires a stopped server."
		p.add("Chapter", title, "")
		p.add("Quests", v.Story.Progress.text(), "")
		p.add("Continue", "Return to game", "close")
	case "patcher", "gacha":
		p.title = "Content patcher"
		if route == "gacha" {
			p.title = "Summon rates"
		}
		p.detail = "The current content schedule appears here. Editing content and summon rates requires the desktop tools."
		p.add("Schedule", selected(v.Content.Mode, "Default"), "")
		p.add("Items", v.Content.Items.text(), "")
		p.add("Summons", v.Content.Summons, "")
		if v.Content.Banner != "" {
			p.add("Featured", v.Content.Banner, "")
		}
	case "backups":
		p.title = "Save data"
		p.detail = "Bunker saves progress locally. Close the game before copying the data folder, prefs.kv and android_id from the game directory."
		p.add("Player", selected(v.Name, "Local player"), "users")
		p.add("Story", title, "story")
		if info, err := os.Stat(filepath.Join(b.data, "game.db")); err == nil {
			p.add("Game database", fmt.Sprintf("%.1f MB", float64(info.Size())/1e6), "")
		}
		slots, _ := os.ReadDir(filepath.Join(b.data, "backups"))
		p.add("Local backups", len(slots), "")
	case "language", "textures":
		p.title = map[string]string{"language": "Language", "textures": "Texture packs"}[route]
		p.detail = "This player uses the files from your selected regional edition. Pack installation requires the desktop tools."
		p.add("Game files", "Local assets", "files")
		p.add("Textures", "Full size", "display")
		p.add("Story", title, "story")
	default:
		return nil
	}
	return p
}
