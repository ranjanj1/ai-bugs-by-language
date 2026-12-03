package main

import (
	"bufio"
	"io"
	"os"
	"strconv"
	"strings"
)

const (
	INF int64 = 1 << 62
	DAY int64 = 1440
)

// bpt is a breakpoint (time of day mod 1440) where the arc's behaviour may change.
// open and tr are the validity and travel time of a departure exactly at p.
type bpt struct {
	p    int64
	open bool
	tr   int64
}

type arc struct {
	to      int32
	toll    int64
	m       int64
	hasOpen bool
	of, ot  int64
	hasSlow bool
	sf, st  int64
	slowTr  int64
	nb      int
	bps     [5]bpt
}

// inWin reports whether time of day x lies in [f, t) with wrap-around.
// f == t means always.
func inWin(x, f, t int64) bool {
	if f == t {
		return true
	}
	if f < t {
		return x >= f && x < t
	}
	return x >= f || x < t
}

func (a *arc) isOpen(x int64) bool {
	if !a.hasOpen {
		return true
	}
	return inWin(x, a.of, a.ot)
}

func (a *arc) travel(x int64) int64 {
	if a.hasSlow && inWin(x, a.sf, a.st) {
		return a.slowTr
	}
	return a.m
}

func (a *arc) finalize() {
	ps := []int64{0}
	if a.hasOpen {
		ps = append(ps, a.of, a.ot)
	}
	if a.hasSlow {
		ps = append(ps, a.sf, a.st)
	}
	a.nb = len(ps)
	for i, p := range ps {
		a.bps[i] = bpt{p: p, open: a.isOpen(p), tr: a.travel(p)}
	}
}

// earliest returns the earliest arrival over the arc for any departure time >= t
// (waiting at the town is allowed). Returns INF if impossible.
func (a *arc) earliest(t int64) int64 {
	x := t % DAY
	best := INF
	if a.isOpen(x) {
		best = t + a.travel(x)
	}
	for i := 0; i < a.nb; i++ {
		b := &a.bps[i]
		if !b.open {
			continue
		}
		delta := (b.p - x + DAY) % DAY
		if arr := t + delta + b.tr; arr < best {
			best = arr
		}
	}
	return best
}

type lab struct {
	t, c int64
	r, v int32
}

func labLess(a, b *lab) bool {
	if a.t != b.t {
		return a.t < b.t
	}
	if a.c != b.c {
		return a.c < b.c
	}
	return a.r < b.r
}

func hpush(h []lab, x lab) []lab {
	h = append(h, x)
	i := len(h) - 1
	for i > 0 {
		p := (i - 1) / 2
		if !labLess(&h[i], &h[p]) {
			break
		}
		h[i], h[p] = h[p], h[i]
		i = p
	}
	return h
}

func hpop(h []lab) (lab, []lab) {
	top := h[0]
	n := len(h) - 1
	h[0] = h[n]
	h = h[:n]
	i := 0
	for {
		l := 2*i + 1
		if l >= n {
			break
		}
		m := l
		if r := l + 1; r < n && labLess(&h[r], &h[l]) {
			m = r
		}
		if !labLess(&h[m], &h[i]) {
			break
		}
		h[i], h[m] = h[m], h[i]
		i = m
	}
	return top, h
}

// solveTime: earliest arrival with no constraints. Returns -1 if none.
func solveTime(adj [][]arc, n, s, d int, start int64, avoid []bool) int64 {
	dist := make([]int64, n+1)
	for i := range dist {
		dist[i] = INF
	}
	dist[s] = start
	h := []lab{{t: start, v: int32(s)}}
	for len(h) > 0 {
		var L lab
		L, h = hpop(h)
		if L.t > dist[L.v] {
			continue
		}
		if int(L.v) == d {
			return L.t
		}
		for i := range adj[L.v] {
			e := &adj[L.v][i]
			if avoid[e.to] {
				continue
			}
			arr := e.earliest(L.t)
			if arr < dist[e.to] {
				dist[e.to] = arr
				h = hpush(h, lab{t: arr, v: e.to})
			}
		}
	}
	return -1
}

type pr struct {
	c int64
	r int32
}

// solveLabels: label-setting over (arrival, toll, roads) with Pareto dominance
// per town. Labels are processed in arrival-time order, so a label is dominated
// iff an already accepted label at the same town has toll <= and roads <=.
func solveLabels(adj [][]arc, n, s, d int, start int64, hasB bool, B int64, hasK bool, K int64, avoid []bool) (int64, int64, int32, bool) {
	acc := make([][]pr, n+1)
	dominated := func(v int32, c int64, r int32) bool {
		for _, p := range acc[v] {
			if p.c <= c && p.r <= r {
				return true
			}
		}
		return false
	}
	h := []lab{{t: start, c: 0, r: 0, v: int32(s)}}
	bestT := int64(-1)
	var bestC int64
	var bestR int32
	for len(h) > 0 {
		var L lab
		L, h = hpop(h)
		if bestT >= 0 && L.t > bestT {
			break
		}
		if dominated(L.v, L.c, L.r) {
			continue
		}
		acc[L.v] = append(acc[L.v], pr{L.c, L.r})
		if int(L.v) == d {
			if bestT < 0 {
				bestT, bestC, bestR = L.t, L.c, L.r
			} else if L.c < bestC || (L.c == bestC && L.r < bestR) {
				bestC, bestR = L.c, L.r
			}
			continue
		}
		if bestT >= 0 && L.t >= bestT {
			continue
		}
		for i := range adj[L.v] {
			e := &adj[L.v][i]
			if avoid[e.to] {
				continue
			}
			nc := L.c + e.toll
			if hasB && nc > B {
				continue
			}
			nr := L.r + 1
			if hasK && int64(nr) > K {
				continue
			}
			if dominated(e.to, nc, nr) {
				continue
			}
			arr := e.earliest(L.t)
			if arr >= INF {
				continue
			}
			h = hpush(h, lab{t: arr, c: nc, r: nr, v: e.to})
		}
	}
	return bestT, bestC, bestR, bestT >= 0
}

func isNumTok(s string) bool {
	if len(s) == 0 {
		return false
	}
	c := s[0]
	return (c >= '0' && c <= '9') || c == '-' || c == '+'
}

func main() {
	data, _ := io.ReadAll(os.Stdin)
	toks := strings.Fields(string(data))
	pos := 0
	next := func() string {
		if pos >= len(toks) {
			return ""
		}
		s := toks[pos]
		pos++
		return s
	}
	num := func() int64 {
		v, _ := strconv.ParseInt(next(), 10, 64)
		return v
	}
	out := bufio.NewWriter(os.Stdout)
	defer out.Flush()

	n := int(num())
	m := int(num())
	q := int(num())

	adj := make([][]arc, n+1)
	for i := 0; i < m; i++ {
		next() // R
		a := int(num())
		b := int(num())
		mins := num()
		toll := num()
		var ar arc
		ar.m = mins
		ar.toll = toll
		oneway := false
		for pos < len(toks) {
			k := toks[pos]
			if k == "OPEN" {
				pos++
				ar.hasOpen = true
				ar.of = num()
				ar.ot = num()
			} else if k == "SLOW" {
				pos++
				ar.hasSlow = true
				ar.sf = num()
				ar.st = num()
				pct := num()
				ar.slowTr = (mins*(100+pct) + 99) / 100
			} else if k == "ONEWAY" {
				pos++
				oneway = true
			} else {
				break
			}
		}
		if a == b {
			continue // self-loops never help: they only add time, toll and roads
		}
		ar.finalize()
		fwd := ar
		fwd.to = int32(b)
		adj[a] = append(adj[a], fwd)
		if !oneway {
			bwd := ar
			bwd.to = int32(a)
			adj[b] = append(adj[b], bwd)
		}
	}

	for qi := 0; qi < q; qi++ {
		next() // Q
		s := int(num())
		d := int(num())
		start := num()
		budget := num()
		maxr := num()
		avoid := make([]bool, n+1)
		if pos < len(toks) && toks[pos] == "AVOID" {
			pos++
			for pos < len(toks) && isNumTok(toks[pos]) {
				v := int(num())
				if v >= 1 && v <= n {
					avoid[v] = true
				}
			}
		}
		if s < 1 || s > n || d < 1 || d > n || avoid[s] || avoid[d] {
			out.WriteString("NO\n")
			continue
		}
		if budget == -1 && maxr == -1 {
			t := solveTime(adj, n, s, d, start, avoid)
			if t < 0 {
				out.WriteString("NO\n")
			} else {
				out.WriteString(strconv.FormatInt(t, 10) + "\n")
			}
			continue
		}
		T, C, R, ok := solveLabels(adj, n, s, d, start, budget != -1, budget, maxr != -1, maxr, avoid)
		if !ok {
			out.WriteString("NO\n")
		} else {
			out.WriteString(strconv.FormatInt(T, 10) + " " + strconv.FormatInt(C, 10) + " " + strconv.Itoa(int(R)) + "\n")
		}
	}
}
