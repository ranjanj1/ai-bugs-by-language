package main

import (
	"bufio"
	"fmt"
	"io"
	"os"
	"sort"
	"strconv"
	"strings"
)

const (
	yMin = 1960
	yMax = 2100
)

// ---------------------------------------------------------------------------
// Calendar helpers. Days are counted from 1970-01-01. Minutes are counted from
// the same epoch (day*1440 + minuteOfDay), both for UTC instants and for
// local wall-clock values.
// ---------------------------------------------------------------------------

func floorDiv(a, b int64) int64 {
	q := a / b
	if a%b != 0 && (a < 0) != (b < 0) {
		q--
	}
	return q
}

func floorMod(a, b int64) int64 {
	return a - floorDiv(a, b)*b
}

// dayNum returns the day number of a proleptic Gregorian date.
func dayNum(y, m, d int64) int64 {
	if m <= 2 {
		y--
	}
	era := floorDiv(y, 400)
	yoe := y - era*400
	mp := (m + 9) % 12
	doy := (153*mp+2)/5 + d - 1
	doe := yoe*365 + yoe/4 - yoe/100 + doy
	return era*146097 + doe - 719468
}

// civil converts a day number back to (year, month, day).
func civil(z int64) (int64, int64, int64) {
	z += 719468
	era := floorDiv(z, 146097)
	doe := z - era*146097
	yoe := (doe - doe/1460 + doe/36524 - doe/146096) / 365
	y := yoe + era*400
	doy := doe - (365*yoe + yoe/4 - yoe/100)
	mp := (5*doy + 2) / 153
	d := doy - (153*mp+2)/5 + 1
	var m int64
	if mp < 10 {
		m = mp + 3
	} else {
		m = mp - 9
	}
	if m <= 2 {
		y++
	}
	return y, m, d
}

func isLeap(y int64) bool {
	return y%4 == 0 && (y%100 != 0 || y%400 == 0)
}

func daysIn(y, m int64) int64 {
	switch m {
	case 2:
		if isLeap(y) {
			return 29
		}
		return 28
	case 4, 6, 9, 11:
		return 30
	}
	return 31
}

// monIdx: Monday=0 ... Sunday=6
func monIdx(days int64) int64 {
	return floorMod(days+3, 7)
}

// sunIdx: Sunday=0 ... Saturday=6
func sunIdx(days int64) int64 {
	return floorMod(days+4, 7)
}

func weekdayIdx(s string) int64 {
	switch s {
	case "MO":
		return 0
	case "TU":
		return 1
	case "WE":
		return 2
	case "TH":
		return 3
	case "FR":
		return 4
	case "SA":
		return 5
	case "SU":
		return 6
	}
	return 0
}

// ---------------------------------------------------------------------------
// Parsing helpers
// ---------------------------------------------------------------------------

func atoi(s string) int64 {
	v, _ := strconv.ParseInt(s, 10, 64)
	return v
}

// parseOff parses +HH:MM / -HH:MM into minutes.
func parseOff(s string) int64 {
	sign := int64(1)
	if s[0] == '-' {
		sign = -1
	}
	if s[0] == '+' || s[0] == '-' {
		s = s[1:]
	}
	p := strings.Split(s, ":")
	return sign * (atoi(p[0])*60 + atoi(p[1]))
}

// parseHHMM parses HH:MM into minutes of the day.
func parseHHMM(s string) int64 {
	p := strings.Split(s, ":")
	return atoi(p[0])*60 + atoi(p[1])
}

// parseDate parses YYYY-MM-DD into a day number.
func parseDate(s string) int64 {
	p := strings.Split(s, "-")
	return dayNum(atoi(p[0]), atoi(p[1]), atoi(p[2]))
}

// parseUTC parses YYYY-MM-DDTHH:MM into UTC minutes.
func parseUTC(s string) int64 {
	p := strings.SplitN(s, "T", 2)
	return parseDate(p[0])*1440 + parseHHMM(p[1])
}

// parseRule parses month.week.day/HH:MM.
func parseRule(s string) (int64, int64, int64, int64) {
	p := strings.Split(s, "/")
	dp := strings.Split(p[0], ".")
	return atoi(dp[0]), atoi(dp[1]), atoi(dp[2]), parseHHMM(p[1])
}

func fmtOff(o int64) string {
	sign := "+"
	if o < 0 {
		sign = "-"
		o = -o
	}
	return fmt.Sprintf("%s%02d:%02d", sign, o/60, o%60)
}

func fmtUTC(t int64) string {
	y, m, d := civil(floorDiv(t, 1440))
	mins := floorMod(t, 1440)
	return fmt.Sprintf("%04d-%02d-%02dT%02d:%02dZ", y, m, d, mins/60, mins%60)
}

func fmtLocal(t int64, off int64) string {
	L := t + off
	y, m, d := civil(floorDiv(L, 1440))
	mins := floorMod(L, 1440)
	return fmt.Sprintf("%04d-%02d-%02dT%02d:%02d%s", y, m, d, mins/60, mins%60, fmtOff(off))
}

// ---------------------------------------------------------------------------
// Zones
// ---------------------------------------------------------------------------

// transition returns the local wall-clock minutes of the given rule in year y.
// w = 1..4 is the nth such weekday, w = 5 is the last one. dd is Sunday=0.
func transition(y, m, w, dd, tm int64) int64 {
	first := dayNum(y, m, 1)
	dim := daysIn(y, m)
	var day int64
	if w == 5 {
		last := first + dim - 1
		back := floorMod(sunIdx(last)-dd, 7)
		day = dim - back
	} else {
		off := floorMod(dd-sunIdx(first), 7)
		day = 1 + off + 7*(w-1)
	}
	return dayNum(y, m, day)*1440 + tm
}

type Zone struct {
	fixed bool
	off   int64 // fixed offset
	std   int64
	dst   int64
	sUTC  []int64 // UTC instant daylight time starts, indexed by year-yMin
	eUTC  []int64 // UTC instant daylight time ends, indexed by year-yMin
}

func newZone(std, dst, sm, sw, sd, stm, em, ew, ed, etm int64) *Zone {
	z := &Zone{
		std:  std,
		dst:  dst,
		sUTC: make([]int64, yMax-yMin+1),
		eUTC: make([]int64, yMax-yMin+1),
	}
	for yy := int64(yMin); yy <= yMax; yy++ {
		i := yy - yMin
		z.sUTC[i] = transition(yy, sm, sw, sd, stm) - std
		z.eUTC[i] = transition(yy, em, ew, ed, etm) - dst
	}
	return z
}

// offsetAt returns the offset in force at UTC instant t.
func (z *Zone) offsetAt(t int64) int64 {
	if z.fixed {
		return z.off
	}
	yr, _, _ := civil(floorDiv(t, 1440))
	var bestS, bestE int64
	hasS, hasE := false, false
	for yy := yr - 2; yy <= yr+2; yy++ {
		i := yy - yMin
		if i < 0 || i >= int64(len(z.sUTC)) {
			continue
		}
		s := z.sUTC[i]
		if s <= t && (!hasS || s > bestS) {
			bestS = s
			hasS = true
		}
		e := z.eUTC[i]
		if e <= t && (!hasE || e > bestE) {
			bestE = e
			hasE = true
		}
	}
	if hasS && (!hasE || bestS > bestE) {
		return z.dst
	}
	return z.std
}

// resolve maps a local wall-clock value L to a UTC instant.
// Ambiguous (repeated) local times take the earlier instant. Skipped local
// times are moved forward by the gap, which is the same as using the offset
// that was in force before the transition.
func (z *Zone) resolve(L int64) int64 {
	if z.fixed {
		return L - z.off
	}
	b := L - z.dst
	if z.offsetAt(b) == z.dst {
		return b
	}
	return L - z.std
}

// ---------------------------------------------------------------------------
// Meetings
// ---------------------------------------------------------------------------

type occ struct {
	s, e int64
}

type Meeting struct {
	id       string
	zone     *Zone
	d0       int64
	tm       int64
	dur      int64
	kind     byte
	k        int64
	wd       [7]bool
	n        int64 // M: day of month
	w        int64 // N: which weekday (1..5 or -1..-5)
	dd       int64 // N: weekday, Monday=0
	hasCount bool
	count    int64
	hasUntil bool
	until    int64
	except   map[int64]bool
	built    bool
	occs     []occ
}

// candidates returns the nominal dates (day numbers, ascending, >= d0,
// <= limit) that match the rule.
func (m *Meeting) candidates(limit int64) []int64 {
	var out []int64
	d0 := m.d0
	k := m.k
	switch m.kind {
	case 'D':
		for d := d0; d <= limit; d += k {
			out = append(out, d)
		}
	case 'W':
		ws0 := d0 - monIdx(d0)
		for j := int64(0); ; j++ {
			ws := ws0 + 7*k*j
			if ws > limit {
				break
			}
			for off := int64(0); off < 7; off++ {
				if !m.wd[off] {
					continue
				}
				d := ws + off
				if d >= d0 && d <= limit {
					out = append(out, d)
				}
			}
		}
	case 'M':
		y0, mo0, _ := civil(d0)
		mi0 := y0*12 + mo0 - 1
		for j := int64(0); ; j++ {
			mi := mi0 + k*j
			y := floorDiv(mi, 12)
			mo := floorMod(mi, 12) + 1
			if dayNum(y, mo, 1) > limit {
				break
			}
			if m.n <= daysIn(y, mo) {
				d := dayNum(y, mo, m.n)
				if d >= d0 && d <= limit {
					out = append(out, d)
				}
			}
		}
	case 'N':
		y0, mo0, _ := civil(d0)
		mi0 := y0*12 + mo0 - 1
		for j := int64(0); ; j++ {
			mi := mi0 + k*j
			y := floorDiv(mi, 12)
			mo := floorMod(mi, 12) + 1
			if dayNum(y, mo, 1) > limit {
				break
			}
			dim := daysIn(y, mo)
			var day int64
			ok := true
			if m.w > 0 {
				first := dayNum(y, mo, 1)
				off := floorMod(m.dd-monIdx(first), 7)
				day = 1 + off + 7*(m.w-1)
				ok = day <= dim
			} else {
				last := dayNum(y, mo, dim)
				off := floorMod(monIdx(last)-m.dd, 7)
				day = dim - off - 7*(-m.w-1)
				ok = day >= 1
			}
			if ok {
				d := dayNum(y, mo, day)
				if d >= d0 && d <= limit {
					out = append(out, d)
				}
			}
		}
	}
	return out
}

// build computes all occurrences (UTC start/end) of the meeting up to limit.
func (m *Meeting) build(limit int64) {
	m.built = true
	var seen int64
	for _, d := range m.candidates(limit) {
		if m.hasCount && seen >= m.count {
			break
		}
		seen++
		u := m.zone.resolve(d*1440 + m.tm)
		ld := floorDiv(u+m.zone.offsetAt(u), 1440)
		if m.hasUntil && ld > m.until {
			break
		}
		if m.except[ld] {
			continue
		}
		m.occs = append(m.occs, occ{u, u + m.dur})
	}
}

func parseMeeting(f []string, zones map[string]*Zone) *Meeting {
	m := &Meeting{
		id:   f[1],
		zone: zones[f[2]],
		d0:   parseDate(f[3]),
		tm:   parseHHMM(f[4]),
		dur:  atoi(f[5]),
	}
	parts := strings.Split(f[6], "/")
	m.kind = parts[0][0]
	m.k = atoi(parts[1])
	if m.k < 1 {
		m.k = 1
	}
	switch m.kind {
	case 'W':
		for _, name := range strings.Split(parts[2], ",") {
			m.wd[weekdayIdx(name)] = true
		}
	case 'M':
		m.n = atoi(parts[2])
	case 'N':
		s := parts[2]
		i := 0
		if i < len(s) && s[i] == '-' {
			i = 1
		}
		for i < len(s) && s[i] >= '0' && s[i] <= '9' {
			i++
		}
		m.w = atoi(s[:i])
		m.dd = weekdayIdx(s[i:])
	}
	for i := 7; i < len(f); {
		switch f[i] {
		case "COUNT":
			if i+1 >= len(f) {
				i = len(f)
				break
			}
			m.hasCount = true
			m.count = atoi(f[i+1])
			i += 2
		case "UNTIL":
			if i+1 >= len(f) {
				i = len(f)
				break
			}
			m.hasUntil = true
			m.until = parseDate(f[i+1])
			i += 2
		case "EXCEPT":
			if i+1 >= len(f) {
				i = len(f)
				break
			}
			m.except = map[int64]bool{}
			for _, s := range strings.Split(f[i+1], ",") {
				m.except[parseDate(s)] = true
			}
			i += 2
		default:
			i++
		}
	}
	return m
}

// ---------------------------------------------------------------------------
// Queries
// ---------------------------------------------------------------------------

type hit struct {
	m    *Meeting
	s, e int64
}

// collect returns every occurrence of every meeting defined so far that
// covers at least one minute of [from, to).
func collect(meetings []*Meeting, from, to, limit int64) []hit {
	var hs []hit
	for _, m := range meetings {
		if !m.built {
			m.build(limit)
		}
		i0 := sort.Search(len(m.occs), func(i int) bool {
			return m.occs[i].e > from
		})
		for i := i0; i < len(m.occs) && m.occs[i].s < to; i++ {
			hs = append(hs, hit{m, m.occs[i].s, m.occs[i].e})
		}
	}
	return hs
}

func main() {
	data, _ := io.ReadAll(os.Stdin)
	var lines [][]string
	for _, raw := range strings.Split(string(data), "\n") {
		f := strings.Fields(raw)
		if len(f) > 0 {
			lines = append(lines, f)
		}
	}

	// Occurrences are generated up to a single global limit (day number),
	// covering every RANGE/CLASH query in the input.
	var limit int64
	for _, f := range lines {
		if (f[0] == "RANGE" || f[0] == "CLASH") && len(f) >= 3 {
			if c := floorDiv(parseUTC(f[2]), 1440) + 2; c > limit {
				limit = c
			}
		}
	}

	out := bufio.NewWriter(os.Stdout)
	defer out.Flush()

	zones := map[string]*Zone{}
	var meetings []*Meeting

	for _, f := range lines {
		switch f[0] {
		case "FIXED":
			zones[f[1]] = &Zone{fixed: true, off: parseOff(f[2])}
		case "ZONE":
			sm, sw, sd, stm := parseRule(f[4])
			em, ew, ed, etm := parseRule(f[5])
			zones[f[1]] = newZone(parseOff(f[2]), parseOff(f[3]), sm, sw, sd, stm, em, ew, ed, etm)
		case "MEET":
			meetings = append(meetings, parseMeeting(f, zones))
		case "RANGE":
			from := parseUTC(f[1])
			to := parseUTC(f[2])
			hs := collect(meetings, from, to, limit)
			sort.Slice(hs, func(i, j int) bool {
				if hs[i].s != hs[j].s {
					return hs[i].s < hs[j].s
				}
				return hs[i].m.id < hs[j].m.id
			})
			if len(hs) == 0 {
				out.WriteString("NONE\n")
			}
			for _, h := range hs {
				z := h.m.zone
				so := z.offsetAt(h.s)
				eo := z.offsetAt(h.e)
				fmt.Fprintf(out, "%s %s %s %s %s\n", h.m.id, fmtUTC(h.s), fmtUTC(h.e),
					fmtLocal(h.s, so), fmtLocal(h.e, eo))
			}
		case "CLASH":
			from := parseUTC(f[1])
			to := parseUTC(f[2])
			hs := collect(meetings, from, to, limit)
			sort.Slice(hs, func(i, j int) bool {
				return hs[i].s < hs[j].s
			})
			ends := make([]int64, len(hs))
			for i, h := range hs {
				ends[i] = h.e
			}
			sort.Slice(ends, func(i, j int) bool {
				return ends[i] < ends[j]
			})
			// For occurrences sorted by start, occurrence i overlaps an
			// earlier one j exactly when e_j > s_i. The number of j with
			// e_j <= s_i is subtracted from i.
			var ans int64
			for i, h := range hs {
				cnt := sort.Search(len(ends), func(j int) bool {
					return ends[j] > h.s
				})
				ans += int64(i) - int64(cnt)
			}
			fmt.Fprintln(out, ans)
		}
	}
}
