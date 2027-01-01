package main

import (
	"bytes"
	"context"
	"errors"
	"fmt"
	"image"
	"io"
	"net/http"
	"net/url"
	"os"
	"regexp"
	"strconv"
	"strings"
	"time"

	"github.com/go-webengine/engine"
	_ "golang.org/x/image/webp"
)

// The APK sends its normal web URL, including session data. Only pass the
// identifiers used by the local, read-only details page. Never send a game
// origin, headers or session key to a browser or include them in diagnostics.
var summonPath = regexp.MustCompile(`^/(?:web/)?(?:([a-z]{2}(?:[-_][a-zA-Z]{2,4})?)/)?(gacha/box|gacha-details?|gacha-rate|information)/?$`)

func localGamePage(path string) (route string, summons bool) {
	uri, err := url.ParseRequestURI(path)
	if err != nil || uri.IsAbs() || uri.Host != "" || !strings.HasPrefix(uri.Path, "/") ||
		strings.HasPrefix(uri.Path, "//") || strings.Contains(uri.Path, "..") || strings.ContainsAny(uri.Path, "\\\r\n") {
		return "", false
	}
	if match := summonPath.FindStringSubmatch(uri.Path); match != nil {
		values, err := url.ParseQuery(uri.RawQuery)
		if err != nil {
			return "", false
		}
		lang := match[1]
		if lang == "" {
			lang = "en"
		}
		q := make(url.Values)
		if match[2] == "information" {
			// The Notices button opens the index, while Premium sends an ID.
			if id := values.Get("informationId"); id != "" && id != "0" {
				if n, err := strconv.ParseInt(id, 10, 32); err != nil || n <= 0 {
					return "", false
				}
				q.Set("informationId", id)
			}
			switch tab := values.Get("tab"); tab {
			case "update", "event", "bug":
				q.Set("tab", tab)
			}
			if n, err := strconv.ParseUint(values.Get("page"), 10, 16); err == nil && n > 0 {
				q.Set("page", strconv.Itoa(int(n)))
			}
			return (&url.URL{Path: "/" + strings.ReplaceAll(lang, "_", "-") + "/information/", RawQuery: q.Encode()}).RequestURI(), true
		}
		for _, key := range []string{"gachaId", "nowPlayingId", "userId"} {
			for _, v := range values[key] {
				if n, err := strconv.ParseInt(v, 10, 64); err != nil || n <= 0 {
					return "", false
				}
				q.Add(key, v)
			}
		}
		if match[2] == "gacha-rate" {
			return "/web/" + lang + "/gacha-rate?" + q.Encode(), true
		}
		if !q.Has("gachaId") {
			return "", false
		}
		// The box route can redirect to an announcement for regular banners.
		// Ask for the actual details document directly, with no redirects.
		return "/web/" + lang + "/gacha-details?" + q.Encode(), true
	}
	if strings.Contains(uri.Path, "termsofuse") || strings.Contains(uri.Path, "privacy") {
		return uri.RequestURI(), false
	}
	return "", false
}

// Keep only the current link rectangles, never a page's DOM or session URL.
type gamePage struct {
	id    uint32
	links []engine.Link
}

const pageOrigin = "http://bunker.local"

// Unity still owns the surrounding dialog and its buttons. Navigation within
// the Notices document replaces the pixels without re-firing PageFinished.
func (p *gamePage) show(id uint32, raw []byte) {
	path := string(bytes.SplitN(raw, []byte{0}, 2)[0])
	tap := strings.HasPrefix(path, "tap ")
	if tap {
		var pt image.Point
		if n, _ := fmt.Sscanf(path, "tap %d %d", &pt.X, &pt.Y); n != 2 || p.id != id {
			return
		}
		href, ok := engine.LinkAt(p.links, pt)
		if !ok || !strings.HasPrefix(href, pageOrigin+"/") {
			return
		}
		path = strings.TrimPrefix(href, pageOrigin)
	} else {
		*p = gamePage{id: id}
	}
	var result []byte
	var links []engine.Link
	op := 4
	defer func() {
		if recover() != nil {
			result = nil
		}
		if tap {
			if result == nil {
				return
			}
			op = 6
		}
		p.links = links
		exchange(op, id, result)
	}()
	path, summons := localGamePage(path)
	if path == "" || (tap && !summons) {
		return
	}
	client := http.Client{
		Timeout:       6 * time.Second,
		CheckRedirect: func(*http.Request, []*http.Request) error { return errors.New("redirect refused") },
	}
	if strings.Contains(path, "/information/") {
		// First access opens and indexes the archive on the SD card.
		client.Timeout = 15 * time.Second
	}
	resp, err := client.Get("http://127.0.0.1:40080" + path)
	if err != nil {
		return
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK ||
		!strings.HasPrefix(strings.ToLower(resp.Header.Get("Content-Type")), "text/html") {
		return
	}
	body, err := io.ReadAll(io.LimitReader(resp.Body, 1<<20))
	if err != nil || len(body) == 0 || len(body) >= 1<<20 {
		return
	}
	if summons {
		op = 5
		if strings.Contains(path, "/information/") {
			result, links = renderDetails(noticeHTML(body, path), path, &client)
		} else {
			result = renderSummons(body)
		}
	} else {
		result = renderNotice(body)
	}
}

// Keep the whole prize table for local scrolling, without fetching it again
// on each input. Bound the allocation before rasterizing. These dimensions
// match the Switch page bridge's RGBA buffer and the game's details dialog.
const (
	detailsWidth   = 864
	detailsHeight  = 364
	maxDetailsRows = 16384
)

func renderSummons(body []byte) []byte {
	pix, _ := renderDetails(body, "/details", nil)
	return pix
}

var noticeImagePath = regexp.MustCompile(`^/(?:[a-z]{2}(?:-[a-zA-Z]{2,4})?/)?information/img/[A-Za-z0-9_-]+\.webp$`)
var noticeTime = regexp.MustCompile(`<time data-ms="([0-9]+)"></time>`)
var noticeBack = regexp.MustCompile(`(<a class="back" [^>]*>)</a>`)

// The JP posters already include the title. WebEngine can't mask the two
// absolutely positioned layers, so show the central 246px of the original
// 512px square in normal flow, without painting across the article.
const campaignStyle = `<style>
article .campaign-banner {height:246px!important;width:512px!important;max-width:100%;margin:0 auto 10px;overflow:hidden}
article .campaign-banner .headline,article .campaign-banner:after {display:none!important}
article .campaign-banner .scene {display:block!important;position:static!important;transform:none!important;
margin:-133px auto 0!important;width:512px!important;height:512px!important}
</style>`

// Bunker's web page normally lazy-loads hundreds of images and formats times
// with JS. Keep the original tabs, rows and articles, but limit each paint to
// a small set of rows on the static in-game renderer.
func noticeHTML(body []byte, path string) []byte {
	u, _ := url.ParseRequestURI(path)
	q := u.Query()
	page, _ := strconv.Atoi(q.Get("page"))
	html := string(body)
	const row = `<a class="row" `
	if start := strings.Index(html, row); start >= 0 {
		list, tail, ok := strings.Cut(html[start:], "</main>")
		if ok {
			const size = 12
			rows := strings.Split(list, row)[1:]
			last := (len(rows) - 1) / size
			page = max(0, min(page, last))
			pager := ""
			if last > 0 {
				var b strings.Builder
				b.WriteString(`<nav class="tabs">`)
				for _, step := range []int{-10, -1, 0, 1, 10} {
					n := page + step
					switch {
					case step == 0:
						fmt.Fprintf(&b, `<a class="on">%d / %d</a>`, page+1, last+1)
					case n < 0 || n > last:
						fmt.Fprintf(&b, `<a style="opacity:0.4">%+d</a>`, step)
					default:
						q.Set("page", strconv.Itoa(n))
						fmt.Fprintf(&b, `<a class="step" href="?%s">%+d</a>`, q.Encode(), step)
					}
				}
				pager = b.String() + "</nav>"
			}
			chunk := row + strings.Join(rows[page*size:min((page+1)*size, len(rows))], row)
			chunk = strings.ReplaceAll(chunk, "?informationId=", fmt.Sprintf("?page=%d&amp;informationId=", page))
			html = html[:start] + pager + chunk + pager + "</main>" + tail
		}
	} else {
		if strings.Contains(html, `class="campaign-banner `) {
			html = strings.Replace(html, "</head>", campaignStyle+"</head>", 1)
		}
		// The arrow itself is a CSS pseudo-element. Give its empty anchor a
		// text box so WebEngine includes it in the document's link map.
		html = noticeBack.ReplaceAllString(html, "$1&nbsp;</a>")
		if page > 0 {
			html = strings.Replace(html, `class="back" href="?tab=`, fmt.Sprintf(`class="back" href="?page=%d&amp;tab=`, page), 1)
		}
	}
	return noticeTime.ReplaceAllFunc([]byte(html), func(tag []byte) []byte {
		ms, _ := strconv.ParseInt(string(noticeTime.FindSubmatch(tag)[1]), 10, 64)
		return []byte(time.UnixMilli(ms).Format("2006-01-02 15:04"))
	})
}

func renderDetails(body []byte, path string, client *http.Client) ([]byte, []engine.Link) {
	renderer := engine.New()
	renderer.DisableJS = true
	renderer.Fetcher = func(ctx context.Context, u string) ([]byte, string, error) {
		route, local := strings.CutPrefix(u, pageOrigin)
		if client == nil || !local || !noticeImagePath.MatchString(route) {
			return nil, "", errors.New("unexpected subresource")
		}
		req, err := http.NewRequestWithContext(ctx, "GET", "http://127.0.0.1:40080"+route, nil)
		if err != nil {
			return nil, "", err
		}
		res, err := client.Do(req)
		if err != nil {
			return nil, "", err
		}
		defer res.Body.Close()
		if res.StatusCode != http.StatusOK || res.Header.Get("Content-Type") != "image/webp" {
			return nil, "", errors.New("no notice image")
		}
		data, err := io.ReadAll(io.LimitReader(res.Body, 1<<20))
		return data, "image/webp", err
	}
	if client != nil && strings.HasPrefix(path, "/ja/") {
		if font, err := os.ReadFile("/.fonts/NintendoStandard.ttf"); err == nil {
			renderer.FontFaces = []engine.LoadedFontFace{{Family: "Noto Sans", Weight: 400, Data: font}}
		}
	}
	layout, err := renderer.LayoutHTML(context.Background(), string(body), pageOrigin+path,
		image.Rect(0, 0, detailsWidth, detailsHeight))
	if err != nil || layout.Info().ContentHeight > maxDetailsRows {
		return nil, nil
	}
	im := layout.Paint()
	if im.Stride != detailsWidth*4 || im.Rect.Dy() < detailsHeight || im.Rect.Dy() > maxDetailsRows {
		return nil, nil
	}
	var links []engine.Link
	if client != nil {
		links = layout.Links()
		for i := range links {
			// WebEngine reports the bounds of the words within an anchor.
			// Include the surrounding padding of Bunker's actual controls.
			r := &links[i].Rect
			class, _ := links[i].Node.Attribute("class")
			switch class {
			case "row":
				r.Min.X, r.Max.X = 8, detailsWidth-8
				r.Min.Y -= 5
				r.Max.Y = max(r.Max.Y+8, r.Min.Y+54)
			case "back":
				r.Max = r.Min.Add(image.Pt(36, 36))
			case "step":
				r.Min.X -= 64
				r.Max.X += 64
			default:
				if r.Min.Y < 30 {
					r.Min.X -= 110
					r.Max.X += 110
				}
			}
			links[i].Node = nil
		}
	}
	return im.Pix, links
}

func renderNotice(body []byte) []byte {
	const source = "http://bunker.local/notice"
	renderer := engine.New()
	renderer.DisableJS = true
	renderer.Fetcher = func(_ context.Context, u string) ([]byte, string, error) {
		if u != source {
			return nil, "", errors.New("unexpected subresource")
		}
		return body, "text/html", nil
	}
	im, _, err := renderer.Render(context.Background(), source, image.Rect(0, 0, screenW, screenH))
	if err != nil {
		return nil
	}
	frame := make([]byte, 4*screenW*screenH)
	for y := 0; y < min(screenH, im.Rect.Dy()); y++ {
		copy(frame[y*screenW*4:(y+1)*screenW*4], im.Pix[y*im.Stride:y*im.Stride+min(screenW, im.Rect.Dx())*4])
	}
	return frame
}
