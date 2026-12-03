package main

import (
	"bufio"
	"container/heap"
	"fmt"
	"os"
	"strconv"
	"strings"
)

// Entry is one cached item.
type Entry struct {
	key    string
	size   int64
	hasExp bool
	exp    int64
	cnt    int64 // use count as of base
	base   int64 // time the count was last faded to
	last   int64 // time of last use
	order  int64 // creation number
	pinned bool
	dead   bool
	hidx   int   // index in evH, -1 when not in it
	fgen   int64 // generation of the valid fade event
	egen   int64 // generation of the valid expiry event
}

// evictHeap holds the unpinned live entries; the minimum is evicted first.
type evictHeap []*Entry

func (h evictHeap) Len() int { return len(h) }

func (h evictHeap) Less(i, j int) bool {
	a, b := h[i], h[j]
	if a.cnt != b.cnt {
		return a.cnt < b.cnt
	}
	if a.last != b.last {
		return a.last < b.last
	}
	return a.order < b.order
}

func (h evictHeap) Swap(i, j int) {
	h[i], h[j] = h[j], h[i]
	h[i].hidx = i
	h[j].hidx = j
}

func (h *evictHeap) Push(x any) {
	e := x.(*Entry)
	e.hidx = len(*h)
	*h = append(*h, e)
}

func (h *evictHeap) Pop() any {
	old := *h
	n := len(old)
	e := old[n-1]
	old[n-1] = nil
	*h = old[:n-1]
	e.hidx = -1
	return e
}

// event is a scheduled time with a generation used for lazy invalidation.
type event struct {
	at  int64
	e   *Entry
	gen int64
}

type eventHeap []event

func (h eventHeap) Len() int           { return len(h) }
func (h eventHeap) Less(i, j int) bool { return h[i].at < h[j].at }
func (h eventHeap) Swap(i, j int)      { h[i], h[j] = h[j], h[i] }

func (h *eventHeap) Push(x any) { *h = append(*h, x.(event)) }

func (h *eventHeap) Pop() any {
	old := *h
	n := len(old)
	x := old[n-1]
	old[n-1] = event{}
	*h = old[:n-1]
	return x
}

var (
	capC        int64
	halfW       int64
	cache       = make(map[string]*Entry)
	total       int64
	pinnedBytes int64
	pinnedCount int64
	hits        int64
	misses      int64
	evictedN    int64
	expiredN    int64
	nextOrder   int64 = 1
	evH         evictHeap
	expH        eventHeap
	fadeH       eventHeap
	out         *bufio.Writer
)

func parseInt(s string) int64 {
	v, _ := strconv.ParseInt(s, 10, 64)
	return v
}

func arg(f []string, i int) string {
	if i < len(f) {
		return f[i]
	}
	return ""
}

func nextFields(sc *bufio.Scanner) []string {
	for sc.Scan() {
		f := strings.Fields(sc.Text())
		if len(f) > 0 {
			return f
		}
	}
	return nil
}

// fadeTo halves the count once per full W since base, and moves base on.
func fadeTo(e *Entry, t int64) {
	k := (t - e.base) / halfW
	if k <= 0 {
		return
	}
	if k >= 62 {
		e.cnt = 0
	} else {
		e.cnt >>= uint(k)
	}
	e.base += k * halfW
}

// scheduleFade (re)schedules the next time the count of e changes.
func scheduleFade(e *Entry) {
	e.fgen++
	if e.cnt > 0 {
		heap.Push(&fadeH, event{at: e.base + halfW, e: e, gen: e.fgen})
	}
}

// syncFade brings e to time t, keeping the eviction heap and schedule right.
func syncFade(e *Entry, t int64) {
	fadeTo(e, t)
	if e.hidx >= 0 {
		heap.Fix(&evH, e.hidx)
	}
	scheduleFade(e)
}

// useEntry records a use of e at time t.
func useEntry(e *Entry, t int64) {
	fadeTo(e, t)
	e.cnt++
	e.last = t
	if e.hidx >= 0 {
		heap.Fix(&evH, e.hidx)
	}
	scheduleFade(e)
}

func setExpiry(e *Entry, has bool, at int64) {
	e.egen++
	e.hasExp = has
	if has {
		e.exp = at
		heap.Push(&expH, event{at: at, e: e, gen: e.egen})
	}
}

// removeEntry deletes e from the cache (no eviction/expiry counting here).
func removeEntry(e *Entry) {
	if e.dead {
		return
	}
	e.dead = true
	delete(cache, e.key)
	total -= e.size
	if e.pinned {
		pinnedBytes -= e.size
		pinnedCount--
	}
	if e.hidx >= 0 {
		heap.Remove(&evH, e.hidx)
	}
}

// processExpiry removes every entry whose expiry is at or before t.
func processExpiry(t int64) {
	for expH.Len() > 0 && expH[0].at <= t {
		ev := heap.Pop(&expH).(event)
		e := ev.e
		if e.dead || !e.hasExp || ev.gen != e.egen {
			continue
		}
		removeEntry(e)
		expiredN++
	}
}

// processFades applies every count-halving time up to t.
func processFades(t int64) {
	for fadeH.Len() > 0 && fadeH[0].at <= t {
		ev := heap.Pop(&fadeH).(event)
		e := ev.e
		if e.dead || ev.gen != e.fgen {
			continue
		}
		syncFade(e, t)
	}
}

func doSet(t int64, f []string) {
	key := arg(f, 2)
	s := parseInt(arg(f, 3))
	hasTTL := len(f) >= 5
	ttl := parseInt(arg(f, 4))

	e := cache[key]
	var selfSize, pinnedOthers int64
	if e != nil {
		selfSize = e.size
		if e.pinned {
			pinnedOthers = pinnedBytes - e.size
		} else {
			pinnedOthers = pinnedBytes
		}
	} else {
		pinnedOthers = pinnedBytes
	}
	if pinnedOthers+s > capC {
		out.WriteString("REJECT\n")
		return
	}

	// The entry being set must not be evicted by its own SET.
	if e != nil && e.hidx >= 0 {
		heap.Remove(&evH, e.hidx)
	}
	others := total - selfSize
	var victims []string
	for others+s > capC && evH.Len() > 0 {
		v := heap.Pop(&evH).(*Entry)
		victims = append(victims, v.key)
		others -= v.size
		removeEntry(v)
		evictedN++
	}

	out.WriteString("OK")
	for _, k := range victims {
		out.WriteString(" ")
		out.WriteString(k)
	}
	out.WriteString("\n")

	if e != nil {
		useEntry(e, t)
		total += s - e.size
		if e.pinned {
			pinnedBytes += s - e.size
		}
		e.size = s
		setExpiry(e, hasTTL, t+ttl)
		if !e.pinned {
			heap.Push(&evH, e)
		}
		return
	}

	e = &Entry{key: key, size: s, cnt: 1, base: t, last: t, order: nextOrder, hidx: -1}
	nextOrder++
	cache[key] = e
	total += s
	setExpiry(e, hasTTL, t+ttl)
	scheduleFade(e)
	heap.Push(&evH, e)
}

func process(f []string) {
	if len(f) < 2 {
		return
	}
	t := parseInt(f[0])
	processExpiry(t)
	processFades(t)

	op := strings.ToUpper(f[1])
	key := arg(f, 2)
	switch op {
	case "SET":
		doSet(t, f)

	case "GET":
		e := cache[key]
		if e == nil {
			misses++
			out.WriteString("MISS\n")
			break
		}
		useEntry(e, t)
		hits++
		fmt.Fprintf(out, "HIT %d\n", e.size)

	case "TOUCH":
		e := cache[key]
		if e == nil {
			out.WriteString("MISS\n")
			break
		}
		ttl := parseInt(arg(f, 3))
		if ttl == 0 {
			setExpiry(e, false, 0)
		} else {
			setExpiry(e, true, t+ttl)
		}
		out.WriteString("OK\n")

	case "DEL":
		e := cache[key]
		if e == nil {
			out.WriteString("MISS\n")
			break
		}
		removeEntry(e)
		out.WriteString("OK\n")

	case "PIN":
		e := cache[key]
		if e == nil {
			out.WriteString("MISS\n")
			break
		}
		if !e.pinned {
			e.pinned = true
			pinnedBytes += e.size
			pinnedCount++
			if e.hidx >= 0 {
				heap.Remove(&evH, e.hidx)
			}
		}
		out.WriteString("OK\n")

	case "UNPIN":
		e := cache[key]
		if e == nil {
			out.WriteString("MISS\n")
			break
		}
		if e.pinned {
			e.pinned = false
			pinnedBytes -= e.size
			pinnedCount--
			syncFade(e, t)
			heap.Push(&evH, e)
		}
		out.WriteString("OK\n")

	case "RENAME":
		newKey := arg(f, 3)
		e := cache[key]
		if e == nil {
			out.WriteString("MISS\n")
			break
		}
		if key != newKey {
			if o := cache[newKey]; o != nil {
				removeEntry(o)
			}
			delete(cache, key)
			e.key = newKey
			cache[newKey] = e
		}
		out.WriteString("OK\n")

	case "STAT":
		fmt.Fprintf(out, "%d %d %d %d %d %d %d\n",
			len(cache), total, pinnedCount, hits, misses, evictedN, expiredN)

	case "DUMP":
		n := int(parseInt(arg(f, 2)))
		var popped []*Entry
		for len(popped) < n && evH.Len() > 0 {
			popped = append(popped, heap.Pop(&evH).(*Entry))
		}
		out.WriteString("DUMP")
		for _, p := range popped {
			fmt.Fprintf(out, " %s:%d", p.key, p.cnt)
		}
		out.WriteString("\n")
		for _, p := range popped {
			heap.Push(&evH, p)
		}
	}
}

func main() {
	sc := bufio.NewScanner(os.Stdin)
	sc.Buffer(make([]byte, 1<<16), 1<<20)
	out = bufio.NewWriterSize(os.Stdout, 1<<16)
	defer out.Flush()

	hdr := nextFields(sc)
	if len(hdr) < 3 {
		return
	}
	n := int(parseInt(hdr[0]))
	capC = parseInt(hdr[1])
	halfW = parseInt(hdr[2])
	if halfW <= 0 {
		halfW = 1
	}

	for i := 0; i < n; i++ {
		f := nextFields(sc)
		if f == nil {
			break
		}
		process(f)
	}
}
