package main

import (
	"bufio"
	"io"
	"os"
	"strconv"
	"strings"
)

// Approach
//
// Waiting in a town is free and unlimited, so a label (arrival time t, toll c,
// roads h) at a town dominates any label with the same or larger t, c, h there.
// Edge departures are not FIFO (SLOW can make an earlier departure arrive later),
// so for each road we try a small set of candidate departure times in
// [t, t+1440): t itself and the next occurrence of each open/slow breakpoint.
// Any other departure is dominated by one of these candidates.
//
// Unconstrained query (budget -1, maxroads -1): only the earliest arrival is
// needed, so this is a plain Dijkstra on arrival time.
//
// Constrained query: label-setting search over (time, toll, roads) with 3-way
// Pareto dominance, popped in lexicographic (time, toll, roads) order. The first
// label popped at d is the lexicographically smallest feasible trip.

const (
	DAY int64 = 1440
	BIG int64 = 1 << 62
)

type Arc struct {
	to      int
	minutes int64
	toll    int64
	hasOpen bool
	oFrom   int64
	oTo     int64
	hasSlow bool
	sFrom   int64
	sTo     int64
	pct     int64
}

// inWindow reports whether time of day x is in [from, to) with wrap-around;
// from == to means always.
func inWindow(x, from, to int64) bool {
	if from == to {
		return true
	}
	if from < to {
		return x >= from && x < to
	}
	return x >= from || x < to
}

func (a *Arc) isOpen(x int64) bool {
	return !a.hasOpen || inWindow(x, a.oFrom, a.oTo)
}

func (a *Arc) travel(x int64) int64 {
	if a.hasSlow && inWindow(x, a.sFrom, a.sTo) {
		return (a.minutes*(100+a.pct) + 99) / 100
	}
	return a.minutes
}

func mod(v int64) int64 {
	return ((v % DAY) + DAY) % DAY
}

type Label struct {
	t, c int64
	h    int64
	node int
}

func labelLess(a, b *Label) bool {
	if a.t != b.t {
		return a.t < b.t
	}
	if a.c != b.c {
		return a.c < b.c
	}
	return a.h < b.h
}

var hp []Label

func hpPush(x Label) {
	hp = append(hp, x)
	i := len(hp) - 1
	for i > 0 {
		p := (i - 1) / 2
		if !labelLess(&hp[i], &hp[p]) {
			break
		}
		hp[i], hp[p] = hp[p], hp[i]
		i = p
	}
}

func hpPop() Label {
	top := hp[0]
	n := len(hp) - 1
	hp[0] = hp[n]
	hp = hp[:n]
	i := 0
	for {
		l := 2*i + 1
		if l >= n {
			break
		}
		m := l
		if r := l + 1; r < n && labelLess(&hp[r], &hp[l]) {
			m = r
		}
		if !labelLess(&hp[m], &hp[i]) {
			break
		}
		hp[i], hp[m] = hp[m], hp[i]
		i = m
	}
	return top
}

type PL struct {
	t, c, h int64
}

// dominated reports whether some permanent label in list is <= (t, c, h) in every component.
func dominated(list []PL, t, c, h int64) bool {
	for i := range list {
		p := &list[i]
		if p.t <= t && p.c <= c && p.h <= h {
			return true
		}
	}
	return false
}

func pi(s string) int64 {
	v, err := strconv.ParseInt(s, 10, 64)
	if err != nil {
		return 0
	}
	return v
}

func solve(adj [][]Arc, n, s, d int, start, budget, maxroads int64, avoidList []int64) string {
	avoid := make([]bool, n+1)
	for _, v := range avoidList {
		if v >= 1 && int(v) <= n {
			avoid[v] = true
		}
	}
	if avoid[s] || avoid[d] {
		return "NO"
	}

	tracked := budget != -1 || maxroads != -1
	R := int64(1) << 40
	B := BIG
	if tracked {
		if maxroads != -1 {
			R = maxroads
		}
		if budget != -1 {
			B = budget
		}
	}

	perm := make([][]PL, n+1)
	var bestT []int64
	if !tracked {
		bestT = make([]int64, n+1)
		for i := range bestT {
			bestT[i] = BIG
		}
		bestT[s] = start
	}

	hp = hp[:0]
	hpPush(Label{t: start, c: 0, h: 0, node: s})

	for len(hp) > 0 {
		L := hpPop()
		if dominated(perm[L.node], L.t, L.c, L.h) {
			continue
		}
		perm[L.node] = append(perm[L.node], PL{L.t, L.c, L.h})

		if L.node == d {
			if tracked {
				return strconv.FormatInt(L.t, 10) + " " + strconv.FormatInt(L.c, 10) + " " + strconv.FormatInt(L.h, 10)
			}
			return strconv.FormatInt(L.t, 10)
		}

		nh := L.h + 1
		if nh > R {
			continue
		}
		tod := L.t % DAY

		for k := range adj[L.node] {
			a := &adj[L.node][k]
			v := a.to
			if avoid[v] {
				continue
			}
			nc, nhh := int64(0), int64(0)
			if tracked {
				nc = L.c + a.toll
				nhh = nh
			}
			if nc > B {
				continue
			}

			// Candidate departure times in [L.t, L.t+1440).
			var cand [4]int64
			nca := 0
			cand[nca] = L.t
			nca++
			if a.hasOpen && a.oFrom != a.oTo {
				cand[nca] = L.t + mod(a.oFrom-tod)
				nca++
			}
			if a.hasSlow && a.sFrom != a.sTo {
				cand[nca] = L.t + mod(a.sFrom-tod)
				nca++
				cand[nca] = L.t + mod(a.sTo-tod)
				nca++
			}

			for j := 0; j < nca; j++ {
				dep := cand[j]
				x := dep % DAY
				if !a.isOpen(x) {
					continue
				}
				arr := dep + a.travel(x)
				if tracked {
					if dominated(perm[v], arr, nc, nhh) {
						continue
					}
				} else {
					if arr >= bestT[v] {
						continue
					}
					bestT[v] = arr
				}
				hpPush(Label{t: arr, c: nc, h: nhh, node: v})
			}
		}
	}
	return "NO"
}

func main() {
	data, _ := io.ReadAll(os.Stdin)
	raw := strings.Split(string(data), "\n")
	recs := make([][]string, 0, len(raw))
	for _, ln := range raw {
		f := strings.Fields(ln)
		if len(f) > 0 {
			recs = append(recs, f)
		}
	}

	w := bufio.NewWriter(os.Stdout)
	defer w.Flush()

	if len(recs) == 0 || len(recs[0]) < 3 {
		return
	}
	n := int(pi(recs[0][0]))
	m := int(pi(recs[0][1]))
	q := int(pi(recs[0][2]))

	adj := make([][]Arc, n+1)
	pos := 1
	for i := 0; i < m && pos < len(recs); i++ {
		f := recs[pos]
		pos++
		if len(f) < 5 {
			continue
		}
		a := int(pi(f[1]))
		b := int(pi(f[2]))
		ar := Arc{to: b, minutes: pi(f[3]), toll: pi(f[4])}
		oneway := false
		for j := 5; j < len(f); {
			switch strings.ToUpper(f[j]) {
			case "OPEN":
				if j+2 < len(f) {
					ar.hasOpen = true
					ar.oFrom = pi(f[j+1])
					ar.oTo = pi(f[j+2])
				}
				j += 3
			case "SLOW":
				if j+3 < len(f) {
					ar.hasSlow = true
					ar.sFrom = pi(f[j+1])
					ar.sTo = pi(f[j+2])
					ar.pct = pi(f[j+3])
				}
				j += 4
			case "ONEWAY":
				oneway = true
				j++
			default:
				j++
			}
		}
		if a == b {
			// Self-loops never help: they only add time, toll and roads.
			continue
		}
		adj[a] = append(adj[a], ar)
		if !oneway {
			rev := ar
			rev.to = a
			adj[b] = append(adj[b], rev)
		}
	}

	for i := 0; i < q && pos < len(recs); i++ {
		f := recs[pos]
		pos++
		if len(f) < 6 {
			continue
		}
		s := int(pi(f[1]))
		d := int(pi(f[2]))
		start := pi(f[3])
		budget := pi(f[4])
		maxr := pi(f[5])
		var av []int64
		for _, tok := range f[6:] {
			if strings.ToUpper(tok) == "AVOID" {
				continue
			}
			av = append(av, pi(tok))
		}
		w.WriteString(solve(adj, n, s, d, start, budget, maxr, av))
		w.WriteString("\n")
	}
}
