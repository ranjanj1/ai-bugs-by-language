package main

import (
	"bufio"
	"os"
	"strconv"
	"strings"
)

// ---------------------------------------------------------------------------
// Event heap: min-heap of (time, id, version) used for fade and expiry events.
// Events are invalidated lazily by comparing versions.
// ---------------------------------------------------------------------------

type fev struct {
	t   int64
	id  int32
	ver int32
}

type evHeap []fev

func (h *evHeap) push(e fev) {
	*h = append(*h, e)
	a := *h
	i := len(a) - 1
	for i > 0 {
		p := (i - 1) / 2
		if a[p].t <= a[i].t {
			break
		}
		a[p], a[i] = a[i], a[p]
		i = p
	}
}

func (h *evHeap) pop() fev {
	a := *h
	top := a[0]
	n := len(a) - 1
	a[0] = a[n]
	a = a[:n]
	i := 0
	for {
		l := 2*i + 1
		if l >= n {
			break
		}
		m := l
		if r := l + 1; r < n && a[r].t < a[l].t {
			m = r
		}
		if a[i].t <= a[m].t {
			break
		}
		a[i], a[m] = a[m], a[i]
		i = m
	}
	*h = a
	return top
}

// ---------------------------------------------------------------------------
// Global state
// ---------------------------------------------------------------------------

var (
	capC, W                          int64
	total, pinnedTotal, pinnedCount  int64
	hits, misses, evictedN, expiredN int64
	nextOrder                        int32 = 1

	keyMap  map[string]int32
	alive   []bool
	keys    []string
	sizes   []int64
	hasExp  []bool
	expAt   []int64
	cnt     []int64
	base    []int64
	lastUse []int64
	pinned  []bool
	fver    []int32
	xver    []int32

	// Eviction candidate heap: all alive, non-pinned entries.
	// pos[id] is the index in cand, or -1 when absent.
	pos  []int32
	cand []int32

	fh evHeap // fade events
	xh evHeap // expiry events

	out *bufio.Writer
)

// candLess orders eviction candidates: smaller faded count first, then older
// last use, then smaller order number (the id equals the order number).
func candLess(a, b int32) bool {
	if cnt[a] != cnt[b] {
		return cnt[a] < cnt[b]
	}
	if lastUse[a] != lastUse[b] {
		return lastUse[a] < lastUse[b]
	}
	return a < b
}

func candUp(i int) {
	h := cand
	x := h[i]
	for i > 0 {
		p := (i - 1) / 2
		if !candLess(x, h[p]) {
			break
		}
		h[i] = h[p]
		pos[h[i]] = int32(i)
		i = p
	}
	h[i] = x
	pos[x] = int32(i)
}

func candDown(i int) {
	h := cand
	n := len(h)
	x := h[i]
	for {
		l := 2*i + 1
		if l >= n {
			break
		}
		m := l
		if r := l + 1; r < n && candLess(h[r], h[l]) {
			m = r
		}
		if !candLess(h[m], x) {
			break
		}
		h[i] = h[m]
		pos[h[i]] = int32(i)
		i = m
	}
	h[i] = x
	pos[x] = int32(i)
}

func candPush(id int32) {
	cand = append(cand, id)
	pos[id] = int32(len(cand) - 1)
	candUp(len(cand) - 1)
}

func candRemove(id int32) {
	i := int(pos[id])
	pos[id] = -1
	lastIdx := len(cand) - 1
	if i == lastIdx {
		cand = cand[:lastIdx]
		return
	}
	x := cand[lastIdx]
	cand[i] = x
	cand = cand[:lastIdx]
	candUp(i)
	candDown(int(pos[x]))
}

func candFix(id int32) {
	candUp(int(pos[id]))
	candDown(int(pos[id]))
}

func candPop() int32 {
	top := cand[0]
	candRemove(top)
	return top
}

// fade applies the halvings due between base and t, moving base along.
func fade(id int32, t int64) {
	k := (t - base[id]) / W
	if k > 0 {
		if k >= 63 {
			cnt[id] = 0
		} else {
			cnt[id] >>= uint(k)
		}
		base[id] += k * W
	}
}

// scheduleFade (re)arms the next halving event of an entry. Only entries with
// a non-zero count need one; a zero count stays zero forever.
func scheduleFade(id int32) {
	fver[id]++
	if cnt[id] > 0 {
		fh.push(fev{base[id] + W, id, fver[id]})
	}
}

// useEntry is a use at time t: fade, add one, record last use.
func useEntry(id int32, t int64) {
	fade(id, t)
	cnt[id]++
	lastUse[id] = t
	scheduleFade(id)
	if pos[id] >= 0 {
		candFix(id)
	}
}

func setExpiry(id int32, has bool, at int64) {
	hasExp[id] = has
	expAt[id] = at
	xver[id]++
	if has {
		xh.push(fev{at, id, xver[id]})
	}
}

func removeEntry(id int32) {
	alive[id] = false
	delete(keyMap, keys[id])
	total -= sizes[id]
	if pinned[id] {
		pinnedTotal -= sizes[id]
		pinnedCount--
	} else if pos[id] >= 0 {
		candRemove(id)
	}
	pos[id] = -1
	keys[id] = ""
}

// advance brings the state up to time t: applies all halvings and expiries
// that are due at or before t.
func advance(t int64) {
	for len(fh) > 0 && fh[0].t <= t {
		e := fh.pop()
		id := e.id
		if !alive[id] || fver[id] != e.ver {
			continue
		}
		cnt[id] >>= 1
		base[id] += W
		if pos[id] >= 0 {
			candFix(id)
		}
		scheduleFade(id)
	}
	for len(xh) > 0 && xh[0].t <= t {
		e := xh.pop()
		id := e.id
		if !alive[id] || !hasExp[id] || xver[id] != e.ver {
			continue
		}
		removeEntry(id)
		expiredN++
	}
}

// ---------------------------------------------------------------------------
// Operations
// ---------------------------------------------------------------------------

func opSet(t int64, key string, s int64, ttl int64) {
	id, exists := keyMap[key]
	var selfSize int64
	selfPinned := false
	if exists {
		selfSize = sizes[id]
		selfPinned = pinned[id]
	}

	pinnedOthers := pinnedTotal
	if selfPinned {
		pinnedOthers -= selfSize
	}
	// Even evicting every evictable entry cannot make room: reject.
	if s > capC || pinnedOthers+s > capC {
		out.WriteString("REJECT\n")
		return
	}

	// The entry being set must not be evicted by its own SET.
	if exists && !selfPinned {
		candRemove(id)
	}

	var ev []string
	for total-selfSize+s > capC {
		v := candPop()
		ev = append(ev, keys[v])
		removeEntry(v)
		evictedN++
	}

	if exists {
		total += s - selfSize
		if selfPinned {
			pinnedTotal += s - selfSize
		}
		sizes[id] = s
		useEntry(id, t)
		setExpiry(id, ttl > 0, t+ttl)
		if !selfPinned {
			candPush(id)
		}
	} else {
		nid := nextOrder
		nextOrder++
		alive[nid] = true
		keys[nid] = key
		sizes[nid] = s
		cnt[nid] = 0
		base[nid] = t
		lastUse[nid] = t
		pinned[nid] = false
		pos[nid] = -1
		keyMap[key] = nid
		total += s
		useEntry(nid, t) // new entry: count 1, last use t
		setExpiry(nid, ttl > 0, t+ttl)
		candPush(nid)
	}

	out.WriteString("OK")
	for _, k := range ev {
		out.WriteByte(' ')
		out.WriteString(k)
	}
	out.WriteByte('\n')
}

func dump(n int) {
	out.WriteString("DUMP")
	if n > 0 && len(cand) > 0 {
		// Best-first walk over the heap: the frontier holds heap indices.
		q := []int{0}
		got := 0
		for got < n && len(q) > 0 {
			bi := 0
			for j := 1; j < len(q); j++ {
				if candLess(cand[q[j]], cand[q[bi]]) {
					bi = j
				}
			}
			idx := q[bi]
			q[bi] = q[len(q)-1]
			q = q[:len(q)-1]

			id := cand[idx]
			out.WriteByte(' ')
			out.WriteString(keys[id])
			out.WriteByte(':')
			out.WriteString(strconv.FormatInt(cnt[id], 10))
			got++

			if l := 2*idx + 1; l < len(cand) {
				q = append(q, l)
			}
			if r := 2*idx + 2; r < len(cand) {
				q = append(q, r)
			}
		}
	}
	out.WriteByte('\n')
}

func parseInt(s string) int64 {
	v, _ := strconv.ParseInt(s, 10, 64)
	return v
}

func process(f []string) {
	t := parseInt(f[0])
	advance(t)
	if len(f) < 2 {
		return
	}
	switch f[1] {
	case "SET":
		if len(f) < 4 {
			return
		}
		var ttl int64
		if len(f) >= 5 {
			ttl = parseInt(f[4])
		}
		opSet(t, f[2], parseInt(f[3]), ttl)

	case "GET":
		if len(f) < 3 {
			return
		}
		id, ok := keyMap[f[2]]
		if !ok {
			misses++
			out.WriteString("MISS\n")
			return
		}
		useEntry(id, t)
		hits++
		out.WriteString("HIT ")
		out.WriteString(strconv.FormatInt(sizes[id], 10))
		out.WriteByte('\n')

	case "TOUCH":
		if len(f) < 4 {
			return
		}
		ttl := parseInt(f[3])
		id, ok := keyMap[f[2]]
		if !ok {
			out.WriteString("MISS\n")
			return
		}
		setExpiry(id, ttl > 0, t+ttl)
		out.WriteString("OK\n")

	case "DEL":
		if len(f) < 3 {
			return
		}
		id, ok := keyMap[f[2]]
		if !ok {
			out.WriteString("MISS\n")
			return
		}
		removeEntry(id)
		out.WriteString("OK\n")

	case "PIN":
		if len(f) < 3 {
			return
		}
		id, ok := keyMap[f[2]]
		if !ok {
			out.WriteString("MISS\n")
			return
		}
		if !pinned[id] {
			pinned[id] = true
			pinnedTotal += sizes[id]
			pinnedCount++
			if pos[id] >= 0 {
				candRemove(id)
			}
		}
		out.WriteString("OK\n")

	case "UNPIN":
		if len(f) < 3 {
			return
		}
		id, ok := keyMap[f[2]]
		if !ok {
			out.WriteString("MISS\n")
			return
		}
		if pinned[id] {
			pinned[id] = false
			pinnedTotal -= sizes[id]
			pinnedCount--
			fade(id, t)
			candPush(id)
		}
		out.WriteString("OK\n")

	case "RENAME":
		if len(f) < 4 {
			return
		}
		oldKey, newKey := f[2], f[3]
		id, ok := keyMap[oldKey]
		if !ok {
			out.WriteString("MISS\n")
			return
		}
		if oldKey != newKey {
			if nid, ok2 := keyMap[newKey]; ok2 {
				removeEntry(nid)
			}
			delete(keyMap, oldKey)
			keyMap[newKey] = id
			keys[id] = newKey
		}
		out.WriteString("OK\n")

	case "STAT":
		out.WriteString(strconv.Itoa(len(keyMap)))
		out.WriteByte(' ')
		out.WriteString(strconv.FormatInt(total, 10))
		out.WriteByte(' ')
		out.WriteString(strconv.FormatInt(pinnedCount, 10))
		out.WriteByte(' ')
		out.WriteString(strconv.FormatInt(hits, 10))
		out.WriteByte(' ')
		out.WriteString(strconv.FormatInt(misses, 10))
		out.WriteByte(' ')
		out.WriteString(strconv.FormatInt(evictedN, 10))
		out.WriteByte(' ')
		out.WriteString(strconv.FormatInt(expiredN, 10))
		out.WriteByte('\n')

	case "DUMP":
		n := 0
		if len(f) >= 3 {
			n = int(parseInt(f[2]))
		}
		dump(n)
	}
}

func main() {
	out = bufio.NewWriterSize(os.Stdout, 1<<20)
	defer out.Flush()

	sc := bufio.NewScanner(os.Stdin)
	sc.Buffer(make([]byte, 0, 1<<16), 1<<20)

	var header []string
	for sc.Scan() {
		f := strings.Fields(sc.Text())
		if len(f) > 0 {
			header = f
			break
		}
	}
	if len(header) < 3 {
		return
	}
	n := int(parseInt(header[0]))
	capC = parseInt(header[1])
	W = parseInt(header[2])
	if W <= 0 {
		W = 1
	}

	m := n + 2
	keyMap = make(map[string]int32, 1024)
	alive = make([]bool, m)
	keys = make([]string, m)
	sizes = make([]int64, m)
	hasExp = make([]bool, m)
	expAt = make([]int64, m)
	cnt = make([]int64, m)
	base = make([]int64, m)
	lastUse = make([]int64, m)
	pinned = make([]bool, m)
	fver = make([]int32, m)
	xver = make([]int32, m)
	pos = make([]int32, m)
	for i := range pos {
		pos[i] = -1
	}
	cand = make([]int32, 0, 1024)

	done := 0
	for done < n && sc.Scan() {
		f := strings.Fields(sc.Text())
		if len(f) == 0 {
			continue
		}
		done++
		process(f)
	}
}
