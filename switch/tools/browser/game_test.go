package main

import (
	"strings"
	"testing"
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
