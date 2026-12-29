package main

import (
	"bytes"
	"context"
	"errors"
	"image"
	"io"
	"net/http"
	"net/url"
	"regexp"
	"strconv"
	"strings"
	"time"

	"github.com/go-webengine/engine"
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
			id := values.Get("informationId")
			if n, err := strconv.ParseInt(id, 10, 32); err != nil || n <= 0 {
				return "", false
			}
			q.Set("informationId", id)
			return "/" + lang + "/information/?" + q.Encode(), true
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

// Unity still owns the surrounding dialog and its buttons.
func showGamePage(id uint32, raw []byte) {
	var result []byte
	op := 4
	defer func() {
		if recover() != nil {
			result = nil
		}
		exchange(op, id, result)
	}()
	path, summons := localGamePage(string(bytes.SplitN(raw, []byte{0}, 2)[0]))
	if path == "" {
		return
	}
	client := http.Client{
		Timeout:       6 * time.Second,
		CheckRedirect: func(*http.Request, []*http.Request) error { return errors.New("redirect refused") },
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
		result = renderSummons(body)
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
	renderer := engine.New()
	renderer.DisableJS = true
	renderer.Fetcher = func(context.Context, string) ([]byte, string, error) {
		return nil, "", errors.New("unexpected subresource")
	}
	layout, err := renderer.LayoutHTML(context.Background(), string(body), "http://bunker.local/details",
		image.Rect(0, 0, detailsWidth, detailsHeight))
	if err != nil || layout.Info().ContentHeight > maxDetailsRows {
		return nil
	}
	im := layout.Paint()
	if im.Stride != detailsWidth*4 || im.Rect.Dy() < detailsHeight || im.Rect.Dy() > maxDetailsRows {
		return nil
	}
	return im.Pix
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
