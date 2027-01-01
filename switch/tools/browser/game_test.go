package main

import (
	"image"
	"net/http"
	"strings"
	"testing"

	"github.com/go-webengine/engine"
)

func TestSummonRoutes(t *testing.T) {
	for _, path := range []string{
		"/web/en/gacha/box?gachaId=2100003&userId=2&sessionKey=private",
		"/web/en/gacha-details?userId=2&gachaId=2100003",
		"/en/gacha/box/?userId=2&gachaId=2100003",
	} {
		if route, ok := localGamePage(path); !ok || route != "/web/en/gacha-details?gachaId=2100003&userId=2" {
			t.Errorf("unexpected details route %q", route)
		}
	}
	if route, ok := localGamePage("/web/ja/gacha/box?gachaId=310&gachaId=311&nowPlayingId=311"); !ok ||
		route != "/web/ja/gacha-details?gachaId=310&gachaId=311&nowPlayingId=311" {
		t.Fatal("lost regional banner selection")
	}
	for _, path := range []string{"/web/ja/termsofuse", "/web/en/privacy"} {
		if route, summons := localGamePage(path); summons || route != path {
			t.Fatal("normal game notice rejected")
		}
	}
	for input, expected := range map[string]string{
		"/web/ja/information/?sessionKey=secret":              "/ja/information/",
		"/information/?informationId=0":                       "/en/information/",
		"/en/information?tab=bug&page=5&sessionKey=secret":    "/en/information/?page=5&tab=bug",
		"/en/information/?tab=event&page=-1":                  "/en/information/?tab=event",
		"/web/ja/gacha-rate?gachaId=4&sessionKey=secret":      "/web/ja/gacha-rate?gachaId=4",
		"/gacha-rate?gachaId=1&tab=Rate":                      "/web/en/gacha-rate?gachaId=1",
		"/en/information/?informationId=21&sessionKey=secret": "/en/information/?informationId=21",
	} {
		if route, ok := localGamePage(input); !ok || route != expected {
			t.Errorf("unexpected local route %q", route)
		}
	}
	for _, bad := range []string{
		"/information/?informationId=abc", "/web/en/gacha-rate/../../config",
		"/en/information/img/a.webp", "/web/en/gacha/box?gachaId=10&userId=1%00",
		"https://other.invalid/web/en/gacha/box?gachaId=1", "//other.invalid/web/en/gacha/box?gachaId=1",
		"/web/en/gacha/box?userId=3", "/web/en/gacha/box?gachaId=5&userId=2%0A",
		"/web/en/gacha/box?gachaId=0", "/web/en/gacha/box/../save?gachaId=5",
		"/web/en/save?gachaId=1", "/web/en/gacha/box/other?gachaId=1",
	} {
		if route, _ := localGamePage(bad); route != "" {
			t.Errorf("unexpected route for %q", bad)
		}
	}
}

func TestNoticesPage(t *testing.T) {
	const row = `<a class="row" href="?informationId=21&amp;tab=event">Article</a>`
	body := []byte(`<body><main class="list">` + strings.Repeat(row, 25) + `</main></body>`)
	path := "/ja/information/?page=1&tab=event"
	page := string(noticeHTML(body, path))
	if strings.Count(page, `class="row"`) != 12 || !strings.Contains(page, "?page=1&amp;informationId=21") ||
		!strings.Contains(page, "?page=2&tab=event") || !strings.Contains(page, "?page=0&tab=event") {
		t.Fatal("incorrect page or lost filter")
	}
	if last := string(noticeHTML(body, "/ja/information/?page=999")); strings.Count(last, "Article") != 1 {
		t.Fatal("incorrect final page")
	}
	article := []byte(`<body><a class="back" href="?tab=event" aria-label="Back"></a><time data-ms="1712196000000"></time></body>`)
	path = "/ja/information/?informationId=21&page=1&tab=event"
	html := noticeHTML(article, path)
	_, links := renderDetails(html, path, &http.Client{})
	back, ok := engine.LinkAt(links, image.Pt(24, 24))
	if !ok || back != pageOrigin+"/ja/information/?page=1&tab=event" || strings.Contains(string(html), "data-ms") {
		t.Fatalf("missing date or Back target: %q", back)
	}
}

func TestSummonTableScrolls(t *testing.T) {
	rows := strings.Repeat("<tr><td>Prize</td><td>6 of 122 remaining</td></tr>", 60)
	pixels := renderSummons([]byte("<body><h1>Summons</h1><table>" + rows + "</table></body>"))
	if len(pixels)%(detailsWidth*4) != 0 || len(pixels) <= detailsWidth*detailsHeight*4 {
		t.Fatal("prize table clipped at first screen")
	}
	if renderSummons([]byte("<body><div style='height:24000px'>oversize</div></body>")) != nil {
		t.Fatal("oversized page not rejected before painting")
	}
}

func TestCampaignArtDoesNotOverlapArticle(t *testing.T) {
	path := "/ja/information/?informationId=1900000093"
	body := []byte(`<html><head><style>
	.campaign-banner {position:relative;overflow:hidden;aspect-ratio:1174/150;border:1px solid #8a817c}
	.campaign-banner img {position:absolute;display:block}
	</style></head><body><article><div class="campaign-banner limited_93"><img class="scene"><img class="headline"></div>
	<a href="?tab=event">After</a></article></body></html>`)
	_, links := renderDetails(noticeHTML(body, path), path, &http.Client{})
	if len(links) != 1 || links[0].Rect.Min.Y < 246 || links[0].Rect.Min.Y > 300 {
		t.Fatalf("expected the link just below the JP poster, got %v", links)
	}
}
