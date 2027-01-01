package main

import (
	"fmt"
	"regexp"
	"strconv"
	"strings"
	"time"
)

// A countdown says how long a step still takes that reports a percentage, such
// as an import. It goes by the time the step has taken so far.
type countdown struct {
	step           string
	first, percent float64 // where it was first seen, and where it is now
	began, reached time.Time
}

// A download also says how much has arrived, which tells more than its percentage.
var stepProgress = regexp.MustCompile(`^(.+) · (\d+)%(?: · ([\d.]+) / ([\d.]+) MB)?$`)

// left reads a message such as "Importing NieR.7z · 42%". It returns "" for any
// other, and until the step has come far enough to tell.
func (c *countdown) left(message string, now time.Time) string {
	parts := stepProgress.FindStringSubmatch(message)
	if parts == nil {
		*c = countdown{}
		return ""
	}
	percent, _ := strconv.ParseFloat(parts[2], 64)
	least, soon := 2.0, 2*time.Second // how far a step must be, and how long it must run, to tell
	if total, _ := strconv.ParseFloat(parts[4], 64); total > 0 {
		arrived, _ := strconv.ParseFloat(parts[3], 64)
		percent, least, soon = 100*arrived/total, 0.2, 5*time.Second
	}
	if parts[1] != c.step || percent < c.percent {
		*c = countdown{parts[1], percent, percent, now, now}
	} else if percent > c.percent {
		c.percent, c.reached = percent, now
	}
	took := c.reached.Sub(c.began)
	if c.percent-c.first < least || took < soon || percent >= 100 {
		return ""
	}
	left := time.Duration(float64(took)*(100-percent)/(percent-c.first)) - now.Sub(c.reached)
	// The next step of it may be overdue. Then it takes at least as long as this.
	next := least / 2
	return timeLeft(max(left, time.Duration(float64(now.Sub(c.began))*(100-next-percent)/(percent+next-c.first))))
}

// with adds the time left to the message, for a window that shows one line.
func (c *countdown) with(message string, now time.Time) string {
	if left := c.left(message, now); left != "" {
		message += " · " + strings.TrimSuffix(left, ".")
	}
	return message
}

func timeLeft(left time.Duration) string {
	switch seconds := int(left.Seconds()); {
	case seconds < 10:
		return "A few seconds left."
	case seconds <= 90:
		return fmt.Sprintf("About %d seconds left.", (seconds+9)/10*10)
	case seconds <= 90*60:
		return fmt.Sprintf("About %d minutes left.", (seconds+59)/60)
	default:
		return fmt.Sprintf("About %d hours left.", (seconds+1800)/3600)
	}
}
