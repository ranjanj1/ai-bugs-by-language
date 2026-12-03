package main

import (
	"bufio"
	"fmt"
	"io"
	"math"
	"os"
	"sort"
	"strconv"
	"strings"
	"time"
)

const minutesPerDay = 1440
const noFrom = math.MinInt64

type rateEntry struct {
	from  int64 // day number, or noFrom when no FROM was given
	order int   // input order, later wins on ties
	cents int64
}

type rawShift struct {
	day    int64 // day number of the start date
	sTime  int64 // minutes after midnight of start
	eTime  int64 // minutes after midnight of end
	brk    int64 // sum of BREAK minutes
	ranges [][2]int64
}

type person struct {
	name   string
	rates  []rateEntry
	shifts []rawShift
	seen   bool
}

type interval struct{ a, b int64 } // absolute minutes, [a, b)

type shiftPiece struct {
	s, e int64
	brk  int64
	ivs  []interval
}

type group struct { // joined shift
	s, e int64
	brk  int64
	ivs  []interval
}

type result struct {
	name                                               string
	minutes, regular, night, sunday, holiday, overtime int64
	num                                                int64 // sum of rate_cents * percent
}

type weekState struct {
	week  int64
	count int64
}

var holidays = map[int64]bool{}
var roundN int64 = 1

func fail(msg string) {
	fmt.Fprintln(os.Stderr, msg)
	os.Exit(1)
}

func floorDiv(a, b int64) int64 {
	q := a / b
	if (a%b != 0) && ((a < 0) != (b < 0)) {
		q--
	}
	return q
}

func floorMod(a, b int64) int64 {
	m := a % b
	if m < 0 {
		m += b
	}
	return m
}

func ceilDiv(a, b int64) int64 {
	return -floorDiv(-a, b)
}

func min64(a, b int64) int64 {
	if a < b {
		return a
	}
	return b
}

func parseDate(s string) int64 {
	t, err := time.Parse("2006-01-02", s)
	if err != nil {
		fail("bad date: " + s)
	}
	return floorDiv(t.Unix(), 86400)
}

func parseHM(s string) int64 {
	parts := strings.Split(s, ":")
	h, _ := strconv.Atoi(parts[0])
	m := 0
	if len(parts) > 1 {
		m, _ = strconv.Atoi(parts[1])
	}
	return int64(h*60 + m)
}

// parseCents parses an amount like "20.00" into cents.
func parseCents(s string) int64 {
	parts := strings.SplitN(s, ".", 2)
	ip, _ := strconv.ParseInt(parts[0], 10, 64)
	var frac int64
	if len(parts) == 2 {
		f := parts[1]
		for len(f) < 2 {
			f += "0"
		}
		f = f[:2]
		frac, _ = strconv.ParseInt(f, 10, 64)
	}
	return ip*100 + frac
}

func main() {
	data, _ := io.ReadAll(bufio.NewReader(os.Stdin))
	lines := strings.Split(string(data), "\n")

	people := map[string]*person{}
	var order []*person
	getPerson := func(name string) *person {
		p, ok := people[name]
		if !ok {
			p = &person{name: name}
			people[name] = p
		}
		return p
	}

	rateOrder := 0
	for _, line := range lines {
		f := strings.Fields(line)
		if len(f) == 0 {
			continue
		}
		switch f[0] {
		case "RATE":
			if len(f) < 3 {
				continue
			}
			p := getPerson(f[1])
			e := rateEntry{from: noFrom, order: rateOrder, cents: parseCents(f[2])}
			rateOrder++
			if len(f) >= 5 && f[3] == "FROM" {
				e.from = parseDate(f[4])
			}
			p.rates = append(p.rates, e)
		case "HOLIDAY":
			if len(f) >= 2 {
				holidays[parseDate(f[1])] = true
			}
		case "ROUND":
			if len(f) >= 2 {
				n, _ := strconv.Atoi(f[1])
				if n > 0 {
					roundN = int64(n)
				}
			}
		case "SHIFT":
			if len(f) < 5 {
				continue
			}
			p := getPerson(f[1])
			if !p.seen {
				p.seen = true
				order = append(order, p)
			}
			rs := rawShift{day: parseDate(f[2]), sTime: parseHM(f[3]), eTime: parseHM(f[4])}
			i := 5
			for i < len(f) {
				switch f[i] {
				case "BREAK":
					if i+1 < len(f) {
						v, _ := strconv.ParseInt(f[i+1], 10, 64)
						rs.brk += v
					}
					i += 2
				case "BREAKS":
					if i+1 < len(f) {
						parts := strings.Split(f[i+1], "-")
						if len(parts) == 2 {
							a := parseHM(parts[0]) % minutesPerDay
							b := parseHM(parts[1]) % minutesPerDay
							rs.ranges = append(rs.ranges, [2]int64{a, b})
						}
					}
					i += 2
				default:
					i++
				}
			}
			p.shifts = append(p.shifts, rs)
		}
	}

	out := bufio.NewWriter(os.Stdout)
	defer out.Flush()

	var totMin, totCents int64
	for _, p := range order {
		res := computePerson(p)
		cents := (res.num + 3000) / 6000 // half up
		fmt.Fprintf(out, "%s %d %d %d %d %d %d %d.%02d\n",
			p.name, res.minutes, res.regular, res.night, res.sunday, res.holiday,
			res.overtime, cents/100, cents%100)
		totMin += res.minutes
		totCents += cents
	}
	fmt.Fprintf(out, "TOTAL %d %d.%02d\n", totMin, totCents/100, totCents%100)
}

// rateFor returns the hourly rate in cents applying on the given day.
func rateFor(p *person, day int64) int64 {
	best := -1
	for i, e := range p.rates {
		if e.from != noFrom && e.from > day {
			continue
		}
		if best < 0 {
			best = i
			continue
		}
		b := p.rates[best]
		if e.from > b.from || (e.from == b.from && e.order > b.order) {
			best = i
		}
	}
	if best < 0 {
		return 0
	}
	return p.rates[best].cents
}

func computePerson(p *person) result {
	// Build the shift pieces: rounding, next-day rule, break ranges.
	var pieces []shiftPiece
	for _, r := range p.shifts {
		dStart := r.day * minutesPerDay
		S := dStart + r.sTime
		E := dStart + r.eTime
		if r.eTime <= r.sTime {
			E += minutesPerDay
		}
		S2 := ceilDiv(S, roundN) * roundN
		E2 := floorDiv(E, roundN) * roundN
		if E2 <= S2 {
			continue // no time
		}
		dS := floorDiv(S2, minutesPerDay)
		var ivs []interval
		for _, rg := range r.ranges {
			ra, rb := rg[0], rg[1]
			ln := (rb - ra + minutesPerDay) % minutesPerDay
			if ln == 0 {
				ln = minutesPerDay
			}
			for k := int64(0); k < 2; k++ {
				x := (dS+k)*minutesPerDay + ra
				y := x + ln
				if x < S2 {
					x = S2
				}
				if y > E2 {
					y = E2
				}
				if x < y {
					ivs = append(ivs, interval{x, y})
				}
			}
		}
		pieces = append(pieces, shiftPiece{S2, E2, r.brk, ivs})
	}
	sort.SliceStable(pieces, func(i, j int) bool { return pieces[i].s < pieces[j].s })

	// Join overlapping or touching shifts.
	var groups []group
	for _, pc := range pieces {
		if n := len(groups); n > 0 && pc.s <= groups[n-1].e {
			g := &groups[n-1]
			if pc.e > g.e {
				g.e = pc.e
			}
			g.brk += pc.brk
			g.ivs = append(g.ivs, pc.ivs...)
		} else {
			groups = append(groups, group{pc.s, pc.e, pc.brk, pc.ivs})
		}
	}

	res := result{name: p.name}
	st := weekState{week: math.MinInt64}
	for _, g := range groups {
		processGroup(p, g, &res, &st)
	}
	return res
}

func processGroup(p *person, g group, res *result, st *weekState) {
	L := g.e - g.s
	Li := int(L)

	// Break ranges (union, each already clipped to its own shift).
	diff := make([]int32, Li+1)
	for _, iv := range g.ivs {
		diff[iv.a-g.s]++
		diff[iv.b-g.s]--
	}
	gone := make([]bool, Li) // true when the minute is not worked
	supp := make([]uint8, Li)
	flags := make([]uint8, Li) // bit0 night, bit1 sunday, bit2 holiday
	rates := make([]int32, Li)

	var run int32
	var rangeRem int64
	for i := 0; i < Li; i++ {
		run += diff[i]
		if run > 0 {
			gone[i] = true
			rangeRem++
		}
	}

	// Per-minute supplement (rule 2) and calendar flags.
	var present [256]bool
	curDay := int64(math.MinInt64)
	var dayRate, dayStart int64
	var isHol, isSun bool
	for i := 0; i < Li; i++ {
		t := g.s + int64(i)
		day := floorDiv(t, minutesPerDay)
		if day != curDay {
			curDay = day
			dayStart = day * minutesPerDay
			dayRate = rateFor(p, day)
			isHol = holidays[day]
			isSun = floorMod(day+3, 7) == 6 // Monday = 0
		}
		mod := t - dayStart
		var sp int64
		var fl uint8
		if isHol {
			sp = 125
		} else if isSun {
			sp = 50
		}
		if mod >= 1380 {
			sp += 25
			fl |= 1
		} else if mod < 360 {
			fl |= 1
			if mod < 240 && g.s < dayStart {
				sp += 40
			} else {
				sp += 25
			}
		}
		if isHol {
			fl |= 4
		} else if isSun {
			fl |= 2
		}
		supp[i] = uint8(sp)
		flags[i] = fl
		rates[i] = int32(dayRate)
		present[int(sp)] = true
	}

	var vals []uint8
	for v := 0; v < 256; v++ {
		if present[v] {
			vals = append(vals, uint8(v))
		}
	}
	// Remove K worked minutes: lowest supplement first, latest among equals.
	removeK := func(K int64) {
		for _, v := range vals {
			if K <= 0 {
				break
			}
			for i := Li - 1; i >= 0 && K > 0; i-- {
				if !gone[i] && supp[i] == v {
					gone[i] = true
					K--
				}
			}
		}
	}

	// BREAK minutes.
	wr := L - rangeRem
	kb := g.brk
	if kb > wr {
		kb = wr
	}
	removeK(kb)

	// Rule 4.
	w := wr - kb
	b := L - w
	var extra int64
	if w > 540 && b < 45 {
		extra = min64(45-b, w-540)
		if extra < 30-b {
			extra = 30 - b
		}
		if extra > w-360 {
			extra = w - 360
		}
	} else if w > 360 && w <= 540 && b < 30 {
		extra = min64(30-b, w-360)
	}
	if extra > 0 {
		removeK(extra)
	}

	// Overtime, weekly overtime and totals, in time order.
	var k int64
	for i := 0; i < Li; i++ {
		if gone[i] {
			continue
		}
		k++
		var ot int64
		if k > 600 {
			ot = 50
		} else if k > 480 {
			ot = 25
		}
		t := g.s + int64(i)
		day := floorDiv(t, minutesPerDay)
		wk := floorDiv(day+3, 7)
		if wk != st.week {
			st.week = wk
			st.count = 0
		}
		st.count++
		if ot == 0 && st.count > 2400 {
			ot = 25
		}
		pct := 100 + int64(supp[i]) + ot
		res.minutes++
		res.num += int64(rates[i]) * pct
		fl := flags[i]
		if supp[i] == 0 && ot == 0 {
			res.regular++
		}
		if fl&1 != 0 {
			res.night++
		}
		if fl&2 != 0 {
			res.sunday++
		}
		if fl&4 != 0 {
			res.holiday++
		}
		if ot > 0 {
			res.overtime++
		}
	}
}
