// Switch mounts one immutable revision for the life of the process. Retain
// only the latest set of encoded illustrations. The save, labels, schedule,
// player data and equipped items are read afresh on every refresh.
package overview

import "sync"

type imageKey struct {
	root, story, costume, weapon, portrait, report, banner string
	deck                                                   [3]string
	empty                                                  bool
}

var lastImages struct {
	sync.Mutex
	key   imageKey
	art   artwork
	valid bool
}

func cachedImages(root string, p *profile, saved inventory, art illustrations) artwork {
	key := imageKey{
		root: root, story: p.Story.still, costume: art.costume, weapon: art.weapon,
		portrait: art.actors[saved.favorite], report: art.heroReport,
		banner: p.Content.bannerAsset, empty: p.Team.Slot == 0,
	}
	for i, id := range p.Team.members {
		if id != 0 {
			key.deck[i] = art.actors[id]
		}
	}
	lastImages.Lock()
	defer lastImages.Unlock()
	if lastImages.valid && key == lastImages.key {
		return lastImages.art
	}
	result := images(root, p, saved, art)
	lastImages.key, lastImages.art, lastImages.valid = key, result, true
	return result
}
