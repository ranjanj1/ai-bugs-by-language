package main

import (
	"bufio"
	"io"
	"math/bits"
	"os"
	"sort"
	"strconv"
	"strings"
)

const rankChars = "23456789TJQKA"

const (
	kFIVE = iota
	kSF
	kFOUR
	kFULL
	kFLUSH
	kSTRAIGHT
	kTHREE
	kTWOPAIR
	kPAIR
	kHIGH
)

var kindNames = [10]string{
	"FIVE", "STRAIGHTFLUSH", "FOUR", "FULL", "FLUSH",
	"STRAIGHT", "THREE", "TWOPAIR", "PAIR", "HIGH",
}

// Value is the strength of a five-card hand: a kind (lower is better) and the
// five ranks in comparison order (higher is better, lexicographically).
type Value struct {
	kind int
	r    [5]int
}

func better(a, b Value) bool {
	if a.kind != b.kind {
		return a.kind < b.kind
	}
	for i := 0; i < 5; i++ {
		if a.r[i] != b.r[i] {
			return a.r[i] > b.r[i]
		}
	}
	return false
}

type Card struct {
	rank  int
	suit  int
	joker bool
}

type Player struct {
	name  string
	chips int64
	in    bool
	cards []Card
}

type Hand struct {
	board   []Card
	players []Player
}

// winMask[h] is the set of ranks of the straight whose high card is h.
// The wheel (5 high) is A,2,3,4,5 and is stored under index 5.
var winMask [15]uint32

func bit(r int) uint32 {
	return uint32(1) << uint(r)
}

func hiBit(m uint32) int {
	return bits.Len32(m) - 1
}

func init() {
	for h := 6; h <= 14; h++ {
		var m uint32
		for r := h - 4; r <= h; r++ {
			m |= bit(r)
		}
		winMask[h] = m
	}
	winMask[5] = bit(14) | bit(2) | bit(3) | bit(4) | bit(5)
}

func straightRanks(h int) [5]int {
	if h == 5 {
		return [5]int{5, 4, 3, 2, 1}
	}
	return [5]int{h, h - 1, h - 2, h - 3, h - 4}
}

// fillTop adds the highest ranks (not in exclude) to set until it has size bits.
func fillTop(set uint32, size int, exclude uint32) uint32 {
	for r := 14; r >= 2 && bits.OnesCount32(set) < size; r-- {
		if exclude&bit(r) == 0 && set&bit(r) == 0 {
			set |= bit(r)
		}
	}
	return set
}

// descRanks lists the ranks of set from high to low.
func descRanks(set uint32) [5]int {
	var out [5]int
	n := 0
	for r := 14; r >= 2; r-- {
		if set&bit(r) != 0 && n < 5 {
			out[n] = r
			n++
		}
	}
	return out
}

func sortDesc5(v *[5]int) {
	for i := 1; i < 5; i++ {
		for j := i; j > 0 && v[j] > v[j-1]; j-- {
			v[j], v[j-1] = v[j-1], v[j]
		}
	}
}

// evaluate returns the best hand that contains the s real cards rs/ss
// (ranks and suits, first s entries used) plus 5-s jokers, each of which may
// be any card. Only the best kind is searched, from best to worst; each stage
// finds the largest feasible value of that kind.
func evaluate(rs, ss [5]int, s int) Value {
	if s == 0 {
		return Value{kFIVE, [5]int{14, 14, 14, 14, 14}}
	}
	var cnt [15]int
	var dmask, dup uint32
	for i := 0; i < s; i++ {
		cnt[rs[i]]++
	}
	for r := 2; r <= 14; r++ {
		if cnt[r] > 0 {
			dmask |= bit(r)
		}
		if cnt[r] > 1 {
			dup |= bit(r)
		}
	}
	allSame := true
	for i := 1; i < s; i++ {
		if ss[i] != ss[0] {
			allSame = false
		}
	}

	// FIVE: all real cards share one rank.
	if bits.OnesCount32(dmask) == 1 {
		r := hiBit(dmask)
		return Value{kFIVE, [5]int{r, r, r, r, r}}
	}

	// STRAIGHTFLUSH: same suit, distinct ranks inside a window.
	if allSame && dup == 0 {
		for h := 14; h >= 5; h-- {
			if dmask&^winMask[h] == 0 {
				return Value{kSF, straightRanks(h)}
			}
		}
	}

	// FOUR: a four of rank a, kicker k.
	for a := 14; a >= 2; a-- {
		if cnt[a] > 4 || dup&^bit(a) != 0 {
			continue
		}
		x := dmask &^ bit(a)
		if bits.OnesCount32(x) > 1 {
			continue
		}
		k := 14
		if a == 14 {
			k = 13
		}
		if x != 0 {
			k = hiBit(x)
		}
		return Value{kFOUR, [5]int{a, a, a, a, k}}
	}

	// FULL: three of a, two of b.
	for a := 14; a >= 2; a-- {
		if cnt[a] > 3 {
			continue
		}
		x := dmask &^ bit(a)
		if bits.OnesCount32(x) > 1 {
			continue
		}
		b := 14
		if a == 14 {
			b = 13
		}
		if x != 0 {
			b = hiBit(x)
			if cnt[b] > 2 {
				continue
			}
		}
		return Value{kFULL, [5]int{a, a, a, b, b}}
	}

	// FLUSH: all five cards of one suit. The best ranks are the real ranks
	// plus jokers as aces (duplicates are allowed).
	if allSame {
		var v [5]int
		for i := 0; i < 5; i++ {
			if i < s {
				v[i] = rs[i]
			} else {
				v[i] = 14
			}
		}
		sortDesc5(&v)
		return Value{kFLUSH, v}
	}

	// STRAIGHT: five distinct ranks in a window, any suits.
	if dup == 0 {
		for h := 14; h >= 5; h-- {
			if dmask&^winMask[h] == 0 {
				return Value{kSTRAIGHT, straightRanks(h)}
			}
		}
	}

	// THREE: three of a, two distinct kickers.
	for a := 14; a >= 2; a-- {
		if cnt[a] > 3 || dup&^bit(a) != 0 {
			continue
		}
		x := dmask &^ bit(a)
		if bits.OnesCount32(x) > 2 {
			continue
		}
		ks := descRanks(fillTop(x, 2, bit(a)))
		return Value{kTHREE, [5]int{a, a, a, ks[0], ks[1]}}
	}

	// TWOPAIR: pairs a > b, one kicker k.
	for a := 14; a >= 2; a-- {
		if cnt[a] > 2 {
			continue
		}
		for b := a - 1; b >= 2; b-- {
			m := bit(a) | bit(b)
			if cnt[b] > 2 || dup&^m != 0 {
				continue
			}
			x := dmask &^ m
			if bits.OnesCount32(x) > 1 {
				continue
			}
			k := 14
			for k == a || k == b {
				k--
			}
			if x != 0 {
				k = hiBit(x)
			}
			return Value{kTWOPAIR, [5]int{a, a, b, b, k}}
		}
	}

	// PAIR: pair a, three distinct kickers.
	for a := 14; a >= 2; a-- {
		if cnt[a] > 2 || dup&^bit(a) != 0 {
			continue
		}
		x := dmask &^ bit(a)
		if bits.OnesCount32(x) > 3 {
			continue
		}
		ks := descRanks(fillTop(x, 3, bit(a)))
		return Value{kPAIR, [5]int{a, a, ks[0], ks[1], ks[2]}}
	}

	// HIGH: five distinct ranks (reached only when all real ranks are distinct).
	ks := descRanks(fillTop(dmask, 5, 0))
	return Value{kHIGH, ks}
}

// bestHand returns the best hand of a player's seven cards (board + two cards).
// Any set of five cards out of the seven may be used, and each joker may be
// any card. Using the fewest real cards is never worse, so only subsets of
// exactly max(0, 5-jokers) real cards need to be tried.
func bestHand(cs []Card) Value {
	var reals [7]Card
	nr, j := 0, 0
	for _, c := range cs {
		if c.joker {
			j++
		} else {
			reals[nr] = c
			nr++
		}
	}
	s := 5 - j
	if s < 0 {
		s = 0
	}
	best := Value{kind: -1}
	for mask := 0; mask < 1<<uint(nr); mask++ {
		if bits.OnesCount(uint(mask)) != s {
			continue
		}
		var rs, ss [5]int
		k := 0
		for i := 0; i < nr; i++ {
			if mask&(1<<uint(i)) != 0 {
				rs[k] = reals[i].rank
				ss[k] = reals[i].suit
				k++
			}
		}
		v := evaluate(rs, ss, s)
		if best.kind < 0 || better(v, best) {
			best = v
		}
	}
	return best
}

func rankByte(r int) byte {
	if r <= 1 || r == 14 {
		return 'A'
	}
	return rankChars[r-2]
}

func ranksStr(r [5]int) string {
	b := make([]byte, 5)
	for i := 0; i < 5; i++ {
		b[i] = rankByte(r[i])
	}
	return string(b)
}

func parseCard(tok string) Card {
	if len(tok) < 2 {
		return Card{joker: true}
	}
	idx := strings.Index(rankChars, strings.ToUpper(tok[:1]))
	if idx < 0 {
		return Card{joker: true}
	}
	suit := 0
	switch strings.ToLower(tok[1:2]) {
	case "d":
		suit = 1
	case "h":
		suit = 2
	case "s":
		suit = 3
	}
	return Card{rank: idx + 2, suit: suit}
}

func parseHand(lines []string) Hand {
	var h Hand
	f := strings.Fields(lines[0])
	for i := 1; i < len(f) && len(h.board) < 5; i++ {
		h.board = append(h.board, parseCard(f[i]))
	}
	for _, ln := range lines[1:] {
		f := strings.Fields(ln)
		if len(f) < 2 {
			continue
		}
		p := Player{name: f[0]}
		p.chips, _ = strconv.ParseInt(f[1], 10, 64)
		if len(f) >= 3 && strings.ToUpper(f[2]) == "IN" {
			p.in = true
			if len(f) >= 5 {
				p.cards = []Card{parseCard(f[3]), parseCard(f[4])}
			}
		}
		h.players = append(h.players, p)
	}
	return h
}

// solveHand returns the output lines for one hand (without the separator).
func solveHand(h Hand) []string {
	n := len(h.players)

	levels := make([]int64, 0, n)
	for _, p := range h.players {
		if p.in {
			levels = append(levels, p.chips)
		}
	}
	numIn := len(levels)
	sort.Slice(levels, func(i, j int) bool { return levels[i] < levels[j] })
	var uniq []int64
	for i, v := range levels {
		if i == 0 || v != levels[i-1] {
			uniq = append(uniq, v)
		}
	}

	vals := make([]Value, n)
	if numIn >= 2 {
		for i, p := range h.players {
			if p.in {
				cs := make([]Card, 0, 7)
				cs = append(cs, h.board...)
				cs = append(cs, p.cards...)
				vals[i] = bestHand(cs)
			}
		}
	}

	// Pots: one per distinct IN amount. Folded chips above the largest IN
	// amount go into the last pot.
	type pot struct {
		amt  int64
		elig []int
	}
	var pots []pot
	var prev int64
	m := len(uniq)
	for k := 0; k < m; k++ {
		L := uniq[k]
		var amt int64
		for _, p := range h.players {
			hi := p.chips
			if hi > L {
				hi = L
			}
			if hi > prev {
				amt += hi - prev
			}
		}
		if k == m-1 {
			for _, p := range h.players {
				if !p.in && p.chips > L {
					amt += p.chips - L
				}
			}
		}
		var elig []int
		for i, p := range h.players {
			if p.in && p.chips >= L {
				elig = append(elig, i)
			}
		}
		pots = append(pots, pot{amt, elig})
		prev = L
	}

	won := make([]int64, n)
	var potStrs []string
	for _, pt := range pots {
		if pt.amt == 0 || len(pt.elig) == 0 {
			continue
		}
		winners := pt.elig
		if len(pt.elig) > 1 {
			best := vals[pt.elig[0]]
			for _, i := range pt.elig[1:] {
				if better(vals[i], best) {
					best = vals[i]
				}
			}
			winners = nil
			for _, i := range pt.elig {
				if !better(best, vals[i]) {
					winners = append(winners, i)
				}
			}
		}
		w := int64(len(winners))
		share := pt.amt / w
		rem := pt.amt % w
		names := make([]string, 0, len(winners))
		for idx, i := range winners {
			won[i] += share
			if int64(idx) < rem {
				won[i]++
			}
			names = append(names, h.players[i].name)
		}
		potStrs = append(potStrs, strconv.FormatInt(pt.amt, 10)+":"+strings.Join(names, "+"))
	}

	var lines []string
	for i, p := range h.players {
		if !p.in {
			continue
		}
		if numIn == 1 {
			lines = append(lines, p.name+" - - "+strconv.FormatInt(won[i], 10))
			continue
		}
		v := vals[i]
		lines = append(lines, p.name+" "+kindNames[v.kind]+" "+ranksStr(v.r)+" "+strconv.FormatInt(won[i], 10))
	}
	pl := "POTS"
	for _, s := range potStrs {
		pl += " " + s
	}
	lines = append(lines, pl)
	return lines
}

func main() {
	data, _ := io.ReadAll(os.Stdin)
	text := strings.ReplaceAll(string(data), "\r", "")
	var hands []Hand
	var cur []string
	for _, ln := range strings.Split(text, "\n") {
		t := strings.TrimSpace(ln)
		if t == "" {
			if len(cur) > 0 {
				hands = append(hands, parseHand(cur))
				cur = nil
			}
			continue
		}
		cur = append(cur, t)
	}
	if len(cur) > 0 {
		hands = append(hands, parseHand(cur))
	}

	w := bufio.NewWriter(os.Stdout)
	defer w.Flush()
	for hi, h := range hands {
		if hi > 0 {
			w.WriteString("\n")
		}
		for _, l := range solveHand(h) {
			w.WriteString(l)
			w.WriteString("\n")
		}
	}
}
