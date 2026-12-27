package main

import (
	"bytes"
	"errors"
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
	const style = "<style>html,body{margin:0;background:#141310;color:#e9e0c3;font:32px sans-serif}body{padding:50px 60px}h1{font-size:44px;border-bottom:2px solid #b3a783;padding-bottom:18px}</style>"
	p, err := renderHTML(style+string(body), true)
	if err == nil {
		result = p.frame
	}
}
