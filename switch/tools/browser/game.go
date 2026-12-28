package main

import (
	"bytes"
	"context"
	"errors"
	"github.com/go-webengine/engine"
	"image"
	"io"
	"net/http"
	"net/url"
	"strings"
	"time"
)

// UniWebView opens the notices provided by the same Bunker that served the
// game's version checks. Only these two read-only routes are accepted here.
// The player answers the original Unity prompt. No button is pressed by Go.
func showGamePage(id uint32, raw []byte) {
	var result []byte
	defer func() {
		if recover() != nil {
			result = nil
		}
		exchange(4, id, result)
	}()
	path := string(bytes.SplitN(raw, []byte{0}, 2)[0])
	uri, err := url.ParseRequestURI(path)
	if err != nil || uri.IsAbs() || uri.Host != "" || !strings.HasPrefix(uri.Path, "/") ||
		strings.HasPrefix(uri.Path, "//") || strings.Contains(uri.Path, "..") ||
		!(strings.Contains(uri.Path, "termsofuse") || strings.Contains(uri.Path, "privacy")) {
		return
	}
	client := http.Client{
		Timeout:       6 * time.Second,
		CheckRedirect: func(*http.Request, []*http.Request) error { return errors.New("redirect refused") },
	}
	resp, err := client.Get("http://127.0.0.1:40080" + uri.RequestURI())
	if err != nil {
		return
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		return
	}
	body, err := io.ReadAll(io.LimitReader(resp.Body, 1<<20))
	if err != nil || len(body) == 0 || len(body) >= 1<<20 {
		return
	}

	result = renderNotice(body)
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
