package main

import (
	"bufio"
	"fmt"
	"os"
	"sort"
	"strconv"
	"strings"
	"time"
)

const (
	dayMin    = 1440
	noFrom    = -(1 << 30)
	weekLimit = 2400 // 40 hours in minutes
)

// Day indices are counted from 1990-01-01 (a Monday), so dd%7==6 is Sunday
// and dd/7 identifies a Monday-to-Sunday week.
var epoch = time.Date(1990, time.January, 1, 0, 0, 0, 0, time.UTC)

type rateEntry struct {
	from int
	rate int64 // cents per hour
}

type rawShift struct {
	name   string
	day    int
	sTod   int
	eTod   int
	brk    int
	ranges [][2]int
}

type shiftRec struct {
	start, end int // absolute minutes (after rounding)
	brk        int
	ranges     [][2]int // time-of-day minutes [a,b)
}

type person struct {
	name   string
	rates  map[int]int64
	sched  []rateEntry
	shifts []shiftRec
}

type stats struct {
	minutes, regular, night, sunday, holiday, overtime int
	n                                                  int64 // sum of rate*(100+supp)
}

type weekState struct {
	cur   int
	count int
}

func dayIndex(s string) int {
	t, err := time.Parse("2006-01-02", s)
	if err != nil {
		return 0
	}
	return int(t.Sub(epoch) / (24 * time.Hour))
}

func parseHM(s string) int {
	i := strings.IndexByte(s, ':')
	if i < 0 {
		return 0
	}
	h, _ := strconv.Atoi(s[:i])
	m, _ := strconv.Atoi(s[i+1:])
	return h*60 + m
}

// parseCents parses an amount like "20.00" into cents.
func parseCents(s string) int64 {
	neg := false
	if strings.HasPrefix(s, "-") {
		neg = true
		s = s[1:]
	}
	ip, fp := s, ""
	if i := strings.IndexByte(s, '.'); i >= 0 {
		ip, fp = s[:i], s[i+1:]
	}
	whole, _ := strconv.ParseInt(ip, 10, 64)
	for len(fp) < 2 {
		fp += "0"
	}
	frac, _ := strconv.ParseInt(fp[:2], 10, 64)
	v := whole*100 + frac
	if neg {
		v = -v
	}
	return v
}

func getPerson(m map[string]*person, name string) *person {
	p, ok := m[name]
	if !ok {
		p = &person{name: name, rates: map[int]int64{}}
		m[name] = p
	}
	return p
}

// rateAt returns the hourly rate (cents) in effect on day dd.
func (p *person) rateAt(dd int) int64 {
	s := p.sched
	if len(s) == 0 {
		return 0
	}
	idx := sort.Search(len(s), func(j int) bool { return s[j].from > dd }) - 1
	if idx < 0 {
		idx = 0
	}
	return s[idx].rate
}

func minI(a, b int) int {
	if a < b {
		return a
	}
	return b
}

func fmtCents(c int64) string {
	return fmt.Sprintf("%d.%02d", c/100, c%100)
}

func main() {
	sc := bufio.NewScanner(os.Stdin)
	sc.Buffer(make([]byte, 1<<20), 1<<28)

	people := map[string]*person{}
	seen := map[string]bool{}
	var order []string
	var raws []rawShift
	hol := map[int]bool{}
	roundN := 1

	for sc.Scan() {
		f := strings.Fields(sc.Text())
		if len(f) == 0 {
			continue
		}
		switch f[0] {
		case "RATE":
			if len(f) < 3 {
				continue
			}
			p := getPerson(people, f[1])
			rate := parseCents(f[2])
			from := noFrom
			if len(f) >= 5 && f[3] == "FROM" {
				from = dayIndex(f[4])
			}
			p.rates[from] = rate // later lines override the same date
		case "HOLIDAY":
			if len(f) >= 2 {
				hol[dayIndex(f[1])] = true
			}
		case "ROUND":
			if len(f) >= 2 {
				n, err := strconv.Atoi(f[1])
				if err == nil && n > 0 {
					roundN = n
				}
			}
		case "SHIFT":
			if len(f) < 5 {
				continue
			}
			if !seen[f[1]] {
				seen[f[1]] = true
				order = append(order, f[1])
			}
			getPerson(people, f[1])
			rs := rawShift{name: f[1], day: dayIndex(f[2]), sTod: parseHM(f[3]), eTod: parseHM(f[4])}
			for k := 5; k < len(f); {
				switch f[k] {
				case "BREAK":
					if k+1 < len(f) {
						v, _ := strconv.Atoi(f[k+1])
						rs.brk += v
					}
					k += 2
				case "BREAKS":
					if k+1 < len(f) {
						tok := f[k+1]
						if i := strings.IndexByte(tok, '-'); i >= 0 {
							rs.ranges = append(rs.ranges, [2]int{parseHM(tok[:i]), parseHM(tok[i+1:])})
						}
					}
					k += 2
				default:
					k++
				}
			}
			raws = append(raws, rs)
		}
	}

	for _, p := range people {
		keys := make([]int, 0, len(p.rates))
		for k := range p.rates {
			keys = append(keys, k)
		}
		sort.Ints(keys)
		for _, k := range keys {
			p.sched = append(p.sched, rateEntry{from: k, rate: p.rates[k]})
		}
	}

	for _, rs := range raws {
		p := people[rs.name]
		start := rs.day*dayMin + rs.sTod
		end := rs.day*dayMin + rs.eTod
		if end <= start {
			end += dayMin
		}
		if roundN > 1 {
			start = (start + roundN - 1) / roundN * roundN
			end = end / roundN * roundN
		}
		if end <= start {
			continue // no time
		}
		p.shifts = append(p.shifts, shiftRec{start: start, end: end, brk: rs.brk, ranges: rs.ranges})
	}

	w := bufio.NewWriter(os.Stdout)
	defer w.Flush()

	totMin := 0
	var totPay int64
	for _, name := range order {
		p := people[name]
		st := computePerson(p, hol)
		pay := (2*st.n + 6000) / 12000 // exact pay / 6000 cents, rounded half up
		totMin += st.minutes
		totPay += pay
		fmt.Fprintf(w, "%s %d %d %d %d %d %d %s\n", name, st.minutes, st.regular, st.night,
			st.sunday, st.holiday, st.overtime, fmtCents(pay))
	}
	fmt.Fprintf(w, "TOTAL %d %s\n", totMin, fmtCents(totPay))
}

func computePerson(p *person, hol map[int]bool) stats {
	var st stats
	sort.SliceStable(p.shifts, func(i, j int) bool {
		return p.shifts[i].start < p.shifts[j].start
	})
	ws := weekState{cur: -1}
	sh := p.shifts
	for i := 0; i < len(sh); {
		S := sh[i].start
		E := sh[i].end
		j := i + 1
		for j < len(sh) && sh[j].start <= E {
			if sh[j].end > E {
				E = sh[j].end
			}
			j++
		}
		processGroup(p, S, E, sh[i:j], hol, &ws, &st)
		i = j
	}
	return st
}

// processGroup handles one joined shift [S,E) of a person, in time order.
func processGroup(p *person, S, E int, members []shiftRec, hol map[int]bool, ws *weekState, st *stats) {
	L := E - S

	// Break ranges (union over all shifts of the group), via a difference array.
	diff := make([]int32, L+1)
	brkTotal := 0
	for _, m := range members {
		brkTotal += m.brk
		D := (m.start / dayMin) * dayMin
		for _, r := range m.ranges {
			ln := r[1] - r[0]
			if ln <= 0 {
				ln += dayMin
			}
			for k := 0; k < 2; k++ {
				x0 := D + k*dayMin + r[0]
				x1 := x0 + ln
				if x0 < S {
					x0 = S
				}
				if x1 > E {
					x1 = E
				}
				if x0 < x1 {
					diff[x0-S]++
					diff[x1-S]--
				}
			}
		}
	}
	excl := make([]bool, L) // true = not worked
	var run int32
	for i := 0; i < L; i++ {
		run += diff[i]
		excl[i] = run > 0
	}

	dayBase := S / dayMin
	nd := (E-1)/dayMin - dayBase + 1
	dayRate := make([]int64, nd)
	dayHol := make([]bool, nd)
	for k := 0; k < nd; k++ {
		dd := dayBase + k
		dayRate[k] = p.rateAt(dd)
		dayHol[k] = hol[dd]
	}

	// Rule-2 supplement of every minute that is still a candidate.
	supp := make([]uint8, L)
	var cnt [256]int
	w0 := 0
	for i := 0; i < L; i++ {
		if excl[i] {
			continue
		}
		t := S + i
		dd := t / dayMin
		tod := t - dd*dayMin
		s := 0
		if dayHol[dd-dayBase] {
			s = 125
		} else if dd%7 == 6 {
			s = 50
		}
		if tod >= 1380 || tod < 360 {
			if tod < 240 && S < dd*dayMin {
				s += 40
			} else {
				s += 25
			}
		}
		supp[i] = uint8(s)
		cnt[s]++
		w0++
	}

	// Order candidates by supplement ascending, then latest first.
	var off [256]int
	acc := 0
	for v := 0; v < 256; v++ {
		off[v] = acc
		acc += cnt[v]
	}
	order := make([]int32, w0)
	pos := off
	for i := L - 1; i >= 0; i-- {
		if excl[i] {
			continue
		}
		v := supp[i]
		order[pos[v]] = int32(i)
		pos[v]++
	}

	// Rule 1: BREAK minutes come from the front of that order.
	R := brkTotal
	if R > w0 {
		R = w0
	}
	// Rule 4: extra break minutes.
	w := w0 - R
	b := L - w
	x := 0
	if w > 540 && b < 45 {
		x = minI(45-b, w-540)
		if x < 30-b {
			x = 30 - b
		}
		x = minI(x, w-360)
	} else if w > 360 && w <= 540 && b < 30 {
		x = minI(30-b, w-360)
	}
	if x < 0 {
		x = 0
	}
	R += x
	if R > w0 {
		R = w0
	}
	for j := 0; j < R; j++ {
		excl[order[j]] = true
	}

	// Worked minutes of the joined shift, in time order.
	pidx := 0
	for i := 0; i < L; i++ {
		if excl[i] {
			continue
		}
		t := S + i
		dd := t / dayMin
		tod := t - dd*dayMin
		k := dd - dayBase
		isHol := dayHol[k]
		isSun := !isHol && dd%7 == 6
		night := tod >= 1380 || tod < 360

		// Shift overtime by position among worked minutes.
		ot := 0
		if pidx >= 600 {
			ot = 50
		} else if pidx >= 480 {
			ot = 25
		}
		pidx++

		// Weekly overtime (per person, Monday to Sunday).
		if dd/7 != ws.cur {
			ws.cur = dd / 7
			ws.count = 0
		}
		weekly := 0
		if ws.count >= weekLimit && ot == 0 {
			weekly = 25
		}
		ws.count++

		total := int(supp[i]) + ot + weekly

		st.minutes++
		if night {
			st.night++
		}
		if isHol {
			st.holiday++
		} else if isSun {
			st.sunday++
		}
		if ot > 0 || weekly > 0 {
			st.overtime++
		}
		if total == 0 {
			st.regular++
		}
		st.n += dayRate[k] * int64(100+total)
	}
}
