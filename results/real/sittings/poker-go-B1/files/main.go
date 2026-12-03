package main

import (
	"bufio"
	"io"
	"os"
	"sort"
	"strconv"
	"strings"
)

// Hand kinds, weakest first, so a larger value is a better hand.
const (
	kHIGH = iota + 1
	kPAIR
	kTWOPAIR
	kTHREE
	kSTRAIGHT
	kFLUSH
	kFULL
	kFOUR
	kSF
	kFIVE
)

var kindName = [...]string{
	kHIGH:     "HIGH",
	kPAIR:     "PAIR",
	kTWOPAIR:  "TWOPAIR",
	kTHREE:    "THREE",
	kSTRAIGHT: "STRAIGHT",
	kFLUSH:    "FLUSH",
	kFULL:     "FULL",
	kFOUR:     "FOUR",
	kSF:       "STRAIGHTFLUSH",
	kFIVE:     "FIVE",
}

const rankChars = "23456789TJQKA" // rank value 2..14
const suitChars = "cdhs"

type card struct{ r, s int }

// hand is a kind plus the five ranks in comparison order.
// Ace-low straights use rank value 1 for the ace.
type hand struct {
	kind int
	r    [5]int
}

func cmpHand(a, b hand) int {
	if a.kind != b.kind {
		return a.kind - b.kind
	}
	for i := 0; i < 5; i++ {
		if a.r[i] != b.r[i] {
			return a.r[i] - b.r[i]
		}
	}
	return 0
}

func lessInts(a, b []int) bool {
	for i := range a {
		if a[i] != b[i] {
			return a[i] < b[i]
		}
	}
	return false
}

func max0(x int) int {
	if x > 0 {
		return x
	}
	return 0
}

func b2i(b bool) int {
	if b {
		return 1
	}
	return 0
}

// windowRanks returns the five ranks of the straight whose high card is h.
func windowRanks(h int) []int {
	if h == 5 {
		return []int{14, 2, 3, 4, 5}
	}
	return []int{h - 4, h - 3, h - 2, h - 1, h}
}

func straightTuple(h int) [5]int {
	if h == 5 {
		return [5]int{5, 4, 3, 2, 1}
	}
	return [5]int{h, h - 1, h - 2, h - 3, h - 4}
}

// evaluate returns the best hand that can be made from the fixed (non-joker)
// cards plus J jokers, where each joker may stand for any card (duplicates
// allowed). Kinds are checked from the best down; the first kind that is
// achievable is the best kind, and within it the lexicographically largest
// rank tuple is chosen.
func evaluate(fixed []card, J int) hand {
	var c [15]int
	var d [4][15]int
	var suitRanks [4][]int
	for _, x := range fixed {
		c[x.r]++
		d[x.s][x.r]++
		suitRanks[x.s] = append(suitRanks[x.s], x.r)
	}

	// FIVE: five cards of one rank.
	for r := 14; r >= 2; r-- {
		if c[r]+J >= 5 {
			return hand{kFIVE, [5]int{r, r, r, r, r}}
		}
	}

	// STRAIGHTFLUSH: a straight in one suit.
	for h := 14; h >= 5; h-- {
		w := windowRanks(h)
		for s := 0; s < 4; s++ {
			miss := 0
			for _, r := range w {
				if d[s][r] == 0 {
					miss++
				}
			}
			if miss <= J {
				return hand{kSF, straightTuple(h)}
			}
		}
	}

	// FOUR: four of one rank plus a kicker of another rank.
	for r := 14; r >= 2; r-- {
		n4 := max0(4 - c[r])
		for k := 14; k >= 2; k-- {
			if k != r && n4+max0(1-c[k]) <= J {
				return hand{kFOUR, [5]int{r, r, r, r, k}}
			}
		}
	}

	// FULL: three of one rank and two of another.
	for a := 14; a >= 2; a-- {
		n3 := max0(3 - c[a])
		for b := 14; b >= 2; b-- {
			if b != a && n3+max0(2-c[b]) <= J {
				return hand{kFULL, [5]int{a, a, a, b, b}}
			}
		}
	}

	// FLUSH: five cards of one suit. Jokers in the suit are best as aces.
	var best []int
	for s := 0; s < 4; s++ {
		lst := make([]int, 0, len(suitRanks[s])+J)
		lst = append(lst, suitRanks[s]...)
		for i := 0; i < J; i++ {
			lst = append(lst, 14)
		}
		if len(lst) < 5 {
			continue
		}
		sort.Sort(sort.Reverse(sort.IntSlice(lst)))
		if best == nil || lessInts(best, lst[:5]) {
			best = append([]int(nil), lst[:5]...)
		}
	}
	if best != nil {
		var r [5]int
		copy(r[:], best)
		return hand{kFLUSH, r}
	}

	// STRAIGHT: five consecutive ranks (ace high or low), any suits.
	for h := 14; h >= 5; h-- {
		miss := 0
		for _, r := range windowRanks(h) {
			if c[r] == 0 {
				miss++
			}
		}
		if miss <= J {
			return hand{kSTRAIGHT, straightTuple(h)}
		}
	}

	// THREE: three of one rank and two different kickers.
	for a := 14; a >= 2; a-- {
		n3 := max0(3 - c[a])
		for k1 := 14; k1 >= 2; k1-- {
			if k1 == a {
				continue
			}
			for k2 := k1 - 1; k2 >= 2; k2-- {
				if k2 != a && n3+b2i(c[k1] == 0)+b2i(c[k2] == 0) <= J {
					return hand{kTHREE, [5]int{a, a, a, k1, k2}}
				}
			}
		}
	}

	// TWOPAIR.
	for a := 14; a >= 2; a-- {
		na := max0(2 - c[a])
		for b := a - 1; b >= 2; b-- {
			nab := na + max0(2-c[b])
			for k := 14; k >= 2; k-- {
				if k != a && k != b && nab+b2i(c[k] == 0) <= J {
					return hand{kTWOPAIR, [5]int{a, a, b, b, k}}
				}
			}
		}
	}

	// PAIR.
	for p := 14; p >= 2; p-- {
		np := max0(2 - c[p])
		for k1 := 14; k1 >= 2; k1-- {
			if k1 == p {
				continue
			}
			for k2 := k1 - 1; k2 >= 2; k2-- {
				if k2 == p {
					continue
				}
				for k3 := k2 - 1; k3 >= 2; k3-- {
					if k3 == p {
						continue
					}
					if np+b2i(c[k1] == 0)+b2i(c[k2] == 0)+b2i(c[k3] == 0) <= J {
						return hand{kPAIR, [5]int{p, p, k1, k2, k3}}
					}
				}
			}
		}
	}

	// HIGH: five different ranks, not a straight.
	for k1 := 14; k1 >= 2; k1-- {
		for k2 := k1 - 1; k2 >= 2; k2-- {
			for k3 := k2 - 1; k3 >= 2; k3-- {
				for k4 := k3 - 1; k4 >= 2; k4-- {
					for k5 := k4 - 1; k5 >= 2; k5-- {
						need := b2i(c[k1] == 0) + b2i(c[k2] == 0) + b2i(c[k3] == 0) +
							b2i(c[k4] == 0) + b2i(c[k5] == 0)
						if need <= J {
							return hand{kHIGH, [5]int{k1, k2, k3, k4, k5}}
						}
					}
				}
			}
		}
	}
	return hand{kHIGH, [5]int{14, 13, 12, 11, 10}} // not reached
}

func rankOf(c byte) int {
	return strings.IndexByte(rankChars, c) + 2
}

func suitOf(c byte) int {
	return strings.IndexByte(suitChars, c)
}

func rankLetter(v int) byte {
	if v == 1 {
		return 'A'
	}
	return rankChars[v-2]
}

type player struct {
	name  string
	chips int64
	in    bool
	cards []string
}

type deal struct {
	board   []string
	players []player
}

func writeDeal(w *bufio.Writer, d deal) {
	n := len(d.players)
	hands := make([]hand, n)
	isIn := make([]bool, n)
	chips := make([]int64, n)
	inCount := 0
	var levels []int64
	for i, p := range d.players {
		chips[i] = p.chips
		isIn[i] = p.in
		if !p.in {
			continue
		}
		inCount++
		levels = append(levels, p.chips)
		var fixed []card
		J := 0
		toks := make([]string, 0, len(d.board)+len(p.cards))
		toks = append(toks, d.board...)
		toks = append(toks, p.cards...)
		for _, t := range toks {
			if t == "*" {
				J++
				continue
			}
			fixed = append(fixed, card{rankOf(t[0]), suitOf(t[1])})
		}
		hands[i] = evaluate(fixed, J)
	}

	sort.Slice(levels, func(a, b int) bool { return levels[a] < levels[b] })
	uniq := levels[:0]
	for _, v := range levels {
		if len(uniq) == 0 || uniq[len(uniq)-1] != v {
			uniq = append(uniq, v)
		}
	}
	levels = uniq

	won := make([]int64, n)
	var pots []string
	for j, hi := range levels {
		var lo int64
		if j > 0 {
			lo = levels[j-1]
		}
		var amt int64
		for i := 0; i < n; i++ {
			x := chips[i]
			if x > hi {
				x = hi
			}
			x -= lo
			if x > 0 {
				amt += x
			}
		}
		if j == len(levels)-1 {
			for i := 0; i < n; i++ {
				if !isIn[i] && chips[i] > hi {
					amt += chips[i] - hi
				}
			}
		}

		// Eligible: IN players whose amount reaches this level.
		var elig []int
		for i := 0; i < n; i++ {
			if isIn[i] && chips[i] >= hi {
				elig = append(elig, i)
			}
		}
		best := hands[elig[0]]
		for _, i := range elig[1:] {
			if cmpHand(hands[i], best) > 0 {
				best = hands[i]
			}
		}
		var win []int
		for _, i := range elig {
			if cmpHand(hands[i], best) == 0 {
				win = append(win, i)
			}
		}

		k := int64(len(win))
		share := amt / k
		rem := amt % k
		for t, i := range win {
			won[i] += share
			if int64(t) < rem {
				won[i]++
			}
		}
		if amt > 0 {
			names := make([]string, len(win))
			for t, i := range win {
				names[t] = d.players[i].name
			}
			pots = append(pots, " "+strconv.FormatInt(amt, 10)+":"+strings.Join(names, "+"))
		}
	}

	for i, p := range d.players {
		if !p.in {
			continue
		}
		if inCount == 1 {
			w.WriteString(p.name + " - - " + strconv.FormatInt(won[i], 10) + "\n")
			continue
		}
		h := hands[i]
		ranks := make([]byte, 5)
		for t := 0; t < 5; t++ {
			ranks[t] = rankLetter(h.r[t])
		}
		w.WriteString(p.name + " " + kindName[h.kind] + " " + string(ranks) + " " +
			strconv.FormatInt(won[i], 10) + "\n")
	}
	w.WriteString("POTS")
	for _, s := range pots {
		w.WriteString(s)
	}
	w.WriteString("\n")
}

func main() {
	data, _ := io.ReadAll(bufio.NewReader(os.Stdin))
	var deals []deal
	for _, line := range strings.Split(string(data), "\n") {
		f := strings.Fields(line)
		if len(f) == 0 {
			continue
		}
		if f[0] == "BOARD" && !(len(f) > 2 && (f[2] == "IN" || f[2] == "FOLD")) {
			deals = append(deals, deal{board: f[1:]})
			continue
		}
		if len(deals) == 0 || len(f) < 3 {
			continue
		}
		p := player{name: f[0], in: f[2] == "IN"}
		p.chips, _ = strconv.ParseInt(f[1], 10, 64)
		if p.in {
			p.cards = f[3:]
		}
		d := &deals[len(deals)-1]
		d.players = append(d.players, p)
	}

	w := bufio.NewWriter(os.Stdout)
	defer w.Flush()
	for di, d := range deals {
		if di > 0 {
			w.WriteString("\n")
		}
		writeDeal(w, d)
	}
}
