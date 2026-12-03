package main

import (
	"bufio"
	"fmt"
	"math/bits"
	"os"
	"strconv"
	"strings"
)

const (
	minYear = 1900
	maxYear = 2199
)

var (
	minDay = daysFromCivil(minYear, 1, 1)
	maxDay = daysFromCivil(maxYear, 12, 31)
	minSec = minDay * 86400
	endSec = (maxDay + 1) * 86400 // exclusive upper bound
	maxSec = endSec - 1
)

// allDays has bits 1..31 set (day-of-month bits).
const allDays uint32 = 0xFFFFFFFE

var monthNames = map[string]int{
	"JAN": 1, "FEB": 2, "MAR": 3, "APR": 4, "MAY": 5, "JUN": 6,
	"JUL": 7, "AUG": 8, "SEP": 9, "OCT": 10, "NOV": 11, "DEC": 12,
}

var dowNames = map[string]int{
	"SUN": 0, "MON": 1, "TUE": 2, "WED": 3, "THU": 4, "FRI": 5, "SAT": 6,
}

// domSpec is a day-of-month item that depends on the month.
type domSpec struct {
	kind int // 0: L, 1: L-n, 2: nW, 3: LW
	n    int
}

// dowSpec is a day-of-week item of the form d#n or dL.
type dowSpec struct {
	last bool // true: dL, false: d#n
	wd   int  // 0 = Sunday ... 6 = Saturday
	n    int  // n of d#n
}

type cronJob struct {
	secs, mins [60]bool
	hours      [24]bool
	mon        [13]bool
	year       [maxYear - minYear + 1]bool
	dowBits    uint8
	dowSpecs   []dowSpec
	domBits    uint32
	domSpecs   []domSpec
	useOR      bool
	prefS      [61]int // prefS[x] = number of allowed seconds < x
	full       int64   // allowed times in a full day
}

type job struct {
	every  bool
	period int64
	c      *cronJob
}

// ---------------------------------------------------------------- calendar

func floorDiv(a, b int64) int64 {
	q := a / b
	if a%b != 0 && (a < 0) != (b < 0) {
		q--
	}
	return q
}

func ceilDiv(a, b int64) int64 {
	return -floorDiv(-a, b)
}

// daysFromCivil returns days since 1970-01-01 (proleptic Gregorian).
func daysFromCivil(y, m, d int) int64 {
	Y := int64(y)
	if m <= 2 {
		Y--
	}
	era := floorDiv(Y, 400)
	yoe := Y - era*400
	mp := int64((m + 9) % 12)
	doy := (153*mp+2)/5 + int64(d) - 1
	doe := yoe*365 + yoe/4 - yoe/100 + doy
	return era*146097 + doe - 719468
}

// civilFromDays is the inverse of daysFromCivil.
func civilFromDays(z int64) (int, int, int) {
	z += 719468
	era := floorDiv(z, 146097)
	doe := z - era*146097
	yoe := (doe - doe/1460 + doe/36524 - doe/146096) / 365
	y := yoe + era*400
	doy := doe - (365*yoe + yoe/4 - yoe/100)
	mp := (5*doy + 2) / 153
	d := doy - (153*mp+2)/5 + 1
	m := mp + 3
	if mp >= 10 {
		m = mp - 9
	}
	if m <= 2 {
		y++
	}
	return int(y), int(m), int(d)
}

// weekday returns 0 for Sunday ... 6 for Saturday.
func weekday(z int64) int {
	w := (z + 4) % 7
	if w < 0 {
		w += 7
	}
	return int(w)
}

func isLeap(y int) bool {
	return y%4 == 0 && (y%100 != 0 || y%400 == 0)
}

func daysIn(y, m int) int {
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

// ---------------------------------------------------------------- parsing

func parseDigits(s string) (int, bool) {
	if s == "" {
		return 0, false
	}
	v := 0
	for i := 0; i < len(s); i++ {
		c := s[i]
		if c < '0' || c > '9' {
			return 0, false
		}
		if v < 1000000 {
			v = v*10 + int(c-'0')
		}
	}
	return v, true
}

func parseBigDigits(s string) (int64, bool) {
	if s == "" {
		return 0, false
	}
	var v int64
	for i := 0; i < len(s); i++ {
		c := s[i]
		if c < '0' || c > '9' {
			return 0, false
		}
		if v < 1000000000000000 {
			v = v*10 + int64(c-'0')
		}
	}
	return v, true
}

func parseNum(s string, names map[string]int) (int, bool) {
	if v, ok := names[s]; ok {
		return v, true
	}
	return parseDigits(s)
}

func span(a, b int) []int {
	var out []int
	for v := a; v <= b; v++ {
		out = append(out, v)
	}
	return out
}

// parseItem parses one item: '*', value, a-b, optionally followed by /k.
// It returns the values in sequence order (after wrap-around and step).
func parseItem(item string, lo, hi int, names map[string]int, isDow, wrap bool) ([]int, bool) {
	base := item
	step := 1
	hasSlash := false
	if i := strings.IndexByte(item, '/'); i >= 0 {
		hasSlash = true
		base = item[:i]
		s, ok := parseDigits(item[i+1:])
		if !ok || s < 1 || s > 9999 {
			return nil, false
		}
		step = s
	}

	var seq []int
	if base == "*" {
		b := hi
		if isDow {
			b = 6
		}
		seq = span(lo, b)
	} else if i := strings.IndexByte(base, '-'); i >= 0 {
		rest := base[i+1:]
		if strings.IndexByte(rest, '-') >= 0 {
			return nil, false
		}
		a, ok1 := parseNum(base[:i], names)
		b, ok2 := parseNum(rest, names)
		if !ok1 || !ok2 {
			return nil, false
		}
		if isDow && a == 7 {
			a = 0
		}
		if a < lo || a > hi || b < lo || b > hi {
			return nil, false
		}
		if a <= b {
			seq = span(a, b)
		} else {
			if !wrap {
				return nil, false
			}
			seq = append(span(a, hi), span(lo, b)...)
		}
	} else {
		a, ok := parseNum(base, names)
		if !ok || a < lo || a > hi {
			return nil, false
		}
		if hasSlash {
			seq = span(a, hi)
		} else {
			seq = []int{a}
		}
	}

	out := make([]int, 0, len(seq))
	for i, v := range seq {
		if i%step == 0 {
			out = append(out, v)
		}
	}
	return out, true
}

// parseField parses a comma-separated list of items.
func parseField(field string, lo, hi int, names map[string]int, isDow, wrap bool) ([]int, bool) {
	var out []int
	for _, part := range strings.Split(field, ",") {
		seq, ok := parseItem(part, lo, hi, names, isDow, wrap)
		if !ok {
			return nil, false
		}
		out = append(out, seq...)
	}
	return out, true
}

// parseDom parses the day-of-month field.
func parseDom(field string) (uint32, []domSpec, bool) {
	if field == "?" {
		return allDays, nil, true
	}
	var mask uint32
	var specs []domSpec
	for _, part := range strings.Split(field, ",") {
		n := len(part)
		switch {
		case part == "L":
			specs = append(specs, domSpec{kind: 0})
		case part == "LW":
			specs = append(specs, domSpec{kind: 3})
		case strings.HasPrefix(part, "L-"):
			v, ok := parseDigits(part[2:])
			if !ok || v < 1 || v > 30 {
				return 0, nil, false
			}
			specs = append(specs, domSpec{kind: 1, n: v})
		case n > 1 && part[n-1] == 'W':
			v, ok := parseDigits(part[:n-1])
			if !ok || v < 1 || v > 31 {
				return 0, nil, false
			}
			specs = append(specs, domSpec{kind: 2, n: v})
		default:
			seq, ok := parseItem(part, 1, 31, nil, false, false)
			if !ok {
				return 0, nil, false
			}
			for _, v := range seq {
				mask |= 1 << uint(v)
			}
		}
	}
	return mask, specs, true
}

// parseDow parses the day-of-week field. Plain weekdays go to a bit set
// (bit 0 = Sunday), d#n and dL go to specs.
func parseDow(field string) (uint8, []dowSpec, bool) {
	if field == "?" {
		return 0x7F, nil, true
	}
	var plain uint8
	var specs []dowSpec
	for _, part := range strings.Split(field, ",") {
		if i := strings.IndexByte(part, '#'); i >= 0 {
			if strings.IndexByte(part[i+1:], '#') >= 0 {
				return 0, nil, false
			}
			d, ok := parseNum(part[:i], dowNames)
			if !ok || d > 7 {
				return 0, nil, false
			}
			nth, ok2 := parseDigits(part[i+1:])
			if !ok2 || nth < 1 || nth > 5 {
				return 0, nil, false
			}
			specs = append(specs, dowSpec{last: false, wd: d % 7, n: nth})
		} else if len(part) > 1 && part[len(part)-1] == 'L' {
			d, ok := parseNum(part[:len(part)-1], dowNames)
			if !ok || d > 7 {
				return 0, nil, false
			}
			specs = append(specs, dowSpec{last: true, wd: d % 7})
		} else {
			seq, ok := parseItem(part, 0, 7, dowNames, true, true)
			if !ok {
				return 0, nil, false
			}
			for _, v := range seq {
				plain |= 1 << uint(v%7)
			}
		}
	}
	return plain, specs, true
}

// compile builds a cron job from 6 fields (no year) or 7 fields (with year).
func compile(f []string) (*job, bool) {
	if len(f) != 6 && len(f) != 7 {
		return nil, false
	}
	if f[3] == "?" && f[5] == "?" {
		return nil, false
	}
	c := &cronJob{}

	secs, ok := parseField(f[0], 0, 59, nil, false, true)
	if !ok {
		return nil, false
	}
	for _, v := range secs {
		c.secs[v] = true
	}

	mins, ok := parseField(f[1], 0, 59, nil, false, true)
	if !ok {
		return nil, false
	}
	for _, v := range mins {
		c.mins[v] = true
	}

	hours, ok := parseField(f[2], 0, 23, nil, false, true)
	if !ok {
		return nil, false
	}
	for _, v := range hours {
		c.hours[v] = true
	}

	dm, ds, ok := parseDom(f[3])
	if !ok {
		return nil, false
	}
	c.domBits = dm
	c.domSpecs = ds

	mons, ok := parseField(f[4], 1, 12, monthNames, false, true)
	if !ok {
		return nil, false
	}
	for _, v := range mons {
		c.mon[v] = true
	}

	db, dsp, ok := parseDow(f[5])
	if !ok {
		return nil, false
	}
	c.dowBits = db
	c.dowSpecs = dsp

	if len(f) == 7 {
		ys, ok := parseField(f[6], minYear, maxYear, nil, false, false)
		if !ok {
			return nil, false
		}
		for _, v := range ys {
			c.year[v-minYear] = true
		}
	} else {
		for i := range c.year {
			c.year[i] = true
		}
	}

	domStar := f[3][0] == '*' || f[3] == "?"
	dowStar := f[5][0] == '*' || f[5] == "?"
	c.useOR = !domStar && !dowStar

	nS, nM, nH := 0, 0, 0
	for s := 0; s < 60; s++ {
		c.prefS[s+1] = c.prefS[s]
		if c.secs[s] {
			c.prefS[s+1]++
			nS++
		}
	}
	for mi := 0; mi < 60; mi++ {
		if c.mins[mi] {
			nM++
		}
	}
	for h := 0; h < 24; h++ {
		if c.hours[h] {
			nH++
		}
	}
	c.full = int64(nS) * int64(nM) * int64(nH)
	return &job{c: c}, true
}

// parseExpr parses the expression tokens (already upper-cased).
func parseExpr(tok []string) (*job, bool) {
	if len(tok) == 0 {
		return nil, false
	}
	if strings.HasPrefix(tok[0], "@") {
		if tok[0] == "@EVERY" {
			if len(tok) != 2 {
				return nil, false
			}
			t := tok[1]
			if len(t) < 2 {
				return nil, false
			}
			num, ok := parseBigDigits(t[:len(t)-1])
			if !ok || num < 1 || num > 1000000000 {
				return nil, false
			}
			var unit int64
			switch t[len(t)-1] {
			case 'S':
				unit = 1
			case 'M':
				unit = 60
			case 'H':
				unit = 3600
			default:
				return nil, false
			}
			return &job{every: true, period: num * unit}, true
		}
		if len(tok) != 1 {
			return nil, false
		}
		switch tok[0] {
		case "@YEARLY":
			return compile([]string{"0", "0", "0", "1", "1", "*"})
		case "@MONTHLY":
			return compile([]string{"0", "0", "0", "1", "*", "*"})
		case "@WEEKLY":
			return compile([]string{"0", "0", "0", "*", "*", "0"})
		case "@DAILY":
			return compile([]string{"0", "0", "0", "*", "*", "*"})
		case "@HOURLY":
			return compile([]string{"0", "0", "*", "*", "*", "*"})
		}
		return nil, false
	}
	if len(tok) != 6 && len(tok) != 7 {
		return nil, false
	}
	return compile(tok)
}

// parseDT reads a "YYYY-MM-DD" and "HH:MM:SS" pair as naive seconds.
func parseDT(d, t string) int64 {
	dp := strings.Split(d, "-")
	tp := strings.Split(t, ":")
	if len(dp) != 3 || len(tp) != 3 {
		return 0
	}
	y, _ := strconv.Atoi(dp[0])
	mo, _ := strconv.Atoi(dp[1])
	da, _ := strconv.Atoi(dp[2])
	h, _ := strconv.Atoi(tp[0])
	mi, _ := strconv.Atoi(tp[1])
	s, _ := strconv.Atoi(tp[2])
	return daysFromCivil(y, mo, da)*86400 + int64(h*3600+mi*60+s)
}

func formatTime(t int64) string {
	d := floorDiv(t, 86400)
	sod := int(t - d*86400)
	y, m, dd := civilFromDays(d)
	return fmt.Sprintf("%04d-%02d-%02d %02d:%02d:%02d", y, m, dd, sod/3600, (sod/60)%60, sod%60)
}

// ---------------------------------------------------------------- matching

// monthMask returns a bit d set for every day d of (y, m) that matches.
func (c *cronJob) monthMask(y, m int) uint32 {
	dim := daysIn(y, m)
	wd1 := weekday(daysFromCivil(y, m, 1))

	domM := c.domBits
	for _, sp := range c.domSpecs {
		d := 0
		switch sp.kind {
		case 0: // L
			d = dim
		case 1: // L-n
			d = dim - sp.n
		case 2: // nW
			if sp.n <= dim {
				switch (wd1 + sp.n - 1) % 7 {
				case 6: // Saturday: Friday before, or Monday after
					d = sp.n - 1
					if d < 1 {
						d = sp.n + 2
					}
				case 0: // Sunday: Monday after, or Friday before
					d = sp.n + 1
					if d > dim {
						d = sp.n - 2
					}
				default:
					d = sp.n
				}
			}
		case 3: // LW
			switch (wd1 + dim - 1) % 7 {
			case 6:
				d = dim - 1
			case 0:
				d = dim - 2
			default:
				d = dim
			}
		}
		if d >= 1 && d <= dim {
			domM |= 1 << uint(d)
		}
	}

	var dowM uint32
	for d := 1; d <= dim; d++ {
		wd := (wd1 + d - 1) % 7
		ok := c.dowBits&(1<<uint(wd)) != 0
		if !ok {
			for _, sp := range c.dowSpecs {
				if sp.wd != wd {
					continue
				}
				if sp.last {
					if d > dim-7 {
						ok = true
						break
					}
				} else if (d-1)/7+1 == sp.n {
					ok = true
					break
				}
			}
		}
		if ok {
			dowM |= 1 << uint(d)
		}
	}

	valid := uint32(1)<<uint(dim+1) - 2 // bits 1..dim
	if c.useOR {
		return (domM | dowM) & valid
	}
	return domM & dowM & valid
}

// nextDay returns the first matching day number >= d0.
func (c *cronJob) nextDay(d0 int64) (int64, bool) {
	if d0 < minDay {
		d0 = minDay
	}
	y, m, d := civilFromDays(d0)
	for {
		if y > maxYear {
			return 0, false
		}
		if c.year[y-minYear] && c.mon[m] {
			mask := c.monthMask(y, m) & (uint32(0xFFFFFFFF) << uint(d))
			if mask != 0 {
				return daysFromCivil(y, m, bits.TrailingZeros32(mask)), true
			}
		}
		m++
		if m > 12 {
			m = 1
			y++
		}
		d = 1
	}
}

// prevDay returns the last matching day number <= d0.
func (c *cronJob) prevDay(d0 int64) (int64, bool) {
	if d0 > maxDay {
		d0 = maxDay
	}
	if d0 < minDay {
		return 0, false
	}
	y, m, d := civilFromDays(d0)
	for {
		if y < minYear {
			return 0, false
		}
		if c.year[y-minYear] && c.mon[m] {
			mask := c.monthMask(y, m) & (uint32(1)<<uint(d+1) - 1)
			if mask != 0 {
				day := 31 - bits.LeadingZeros32(mask)
				return daysFromCivil(y, m, day), true
			}
		}
		m--
		if m < 1 {
			m = 12
			y--
		}
		d = daysIn(y, m)
	}
}

// firstTOD returns the smallest allowed second-of-day >= start.
func (c *cronJob) firstTOD(start int) (int, bool) {
	h0, m0, s0 := start/3600, (start/60)%60, start%60
	for h := h0; h < 24; h++ {
		if !c.hours[h] {
			continue
		}
		ms := 0
		if h == h0 {
			ms = m0
		}
		for mi := ms; mi < 60; mi++ {
			if !c.mins[mi] {
				continue
			}
			ss := 0
			if h == h0 && mi == m0 {
				ss = s0
			}
			for s := ss; s < 60; s++ {
				if c.secs[s] {
					return h*3600 + mi*60 + s, true
				}
			}
		}
	}
	return 0, false
}

// lastTODBefore returns the largest allowed second-of-day < limit.
func (c *cronJob) lastTODBefore(limit int) (int, bool) {
	if limit <= 0 {
		return 0, false
	}
	v := limit - 1
	h0, m0, s0 := v/3600, (v/60)%60, v%60
	for h := h0; h >= 0; h-- {
		if !c.hours[h] {
			continue
		}
		ms := 59
		if h == h0 {
			ms = m0
		}
		for mi := ms; mi >= 0; mi-- {
			if !c.mins[mi] {
				continue
			}
			ss := 59
			if h == h0 && mi == m0 {
				ss = s0
			}
			for s := ss; s >= 0; s-- {
				if c.secs[s] {
					return h*3600 + mi*60 + s, true
				}
			}
		}
	}
	return 0, false
}

func clampInt(x, lo, hi int) int {
	if x < lo {
		return lo
	}
	if x > hi {
		return hi
	}
	return x
}

// countTOD counts allowed second-of-day values in [lo, hi).
func (c *cronJob) countTOD(lo, hi int) int64 {
	var total int64
	for h := 0; h < 24; h++ {
		if !c.hours[h] {
			continue
		}
		for mi := 0; mi < 60; mi++ {
			if !c.mins[mi] {
				continue
			}
			base := h*3600 + mi*60
			a := clampInt(lo-base, 0, 60)
			b := clampInt(hi-base, 0, 60)
			if b > a {
				total += int64(c.prefS[b] - c.prefS[a])
			}
		}
	}
	return total
}

// countRange counts matching times t with F <= t < T (already clamped).
func (c *cronJob) countRange(F, T int64) int64 {
	dF := floorDiv(F, 86400)
	dT := floorDiv(T, 86400)
	sodF := int(F - dF*86400)
	sodT := int(T - dT*86400)
	last := dT
	if sodT == 0 {
		last = dT - 1
	}
	if last < dF {
		return 0
	}
	yF, mF, _ := civilFromDays(dF)
	yL, mL, _ := civilFromDays(last)

	var total int64
	y, m := yF, mF
	for y < yL || (y == yL && m <= mL) {
		if c.year[y-minYear] && c.mon[m] {
			mask := c.monthMask(y, m)
			first := daysFromCivil(y, m, 1)
			for mask != 0 {
				d := bits.TrailingZeros32(mask)
				mask &= mask - 1
				D := first + int64(d-1)
				if D < dF || D > last {
					continue
				}
				lo, hi := 0, 86400
				if D == dF {
					lo = sodF
				}
				if D == dT {
					hi = sodT
				}
				if lo == 0 && hi == 86400 {
					total += c.full
				} else {
					total += c.countTOD(lo, hi)
				}
			}
		}
		m++
		if m > 12 {
			m = 1
			y++
		}
	}
	return total
}

// ---------------------------------------------------------------- job API

// next returns the smallest matching time >= t.
func (j *job) next(t int64) (int64, bool) {
	if t < minSec {
		t = minSec
	}
	if t > maxSec {
		return 0, false
	}
	if j.every {
		p := j.period
		m := ceilDiv(t, p) * p
		if m > maxSec {
			return 0, false
		}
		return m, true
	}
	c := j.c
	D := floorDiv(t, 86400)
	sod := int(t - D*86400)
	D1, ok := c.nextDay(D)
	if !ok {
		return 0, false
	}
	if D1 == D {
		if v, ok2 := c.firstTOD(sod); ok2 {
			return D*86400 + int64(v), true
		}
		D1, ok = c.nextDay(D + 1)
		if !ok {
			return 0, false
		}
	}
	v, _ := c.firstTOD(0)
	return D1*86400 + int64(v), true
}

// prev returns the largest matching time < b.
func (j *job) prev(b int64) (int64, bool) {
	if b > endSec {
		b = endSec
	}
	if b <= minSec {
		return 0, false
	}
	if j.every {
		p := j.period
		m := floorDiv(b-1, p) * p
		if m < minSec {
			return 0, false
		}
		return m, true
	}
	c := j.c
	var D int64
	var sod int
	if b >= endSec {
		D = maxDay
		sod = 86400
	} else {
		D = floorDiv(b, 86400)
		sod = int(b - D*86400)
	}
	D1, ok := c.prevDay(D)
	if !ok {
		return 0, false
	}
	if D1 == D {
		if v, ok2 := c.lastTODBefore(sod); ok2 {
			return D*86400 + int64(v), true
		}
		D1, ok = c.prevDay(D - 1)
		if !ok {
			return 0, false
		}
	}
	v, _ := c.lastTODBefore(86400)
	return D1*86400 + int64(v), true
}

// count returns the number of matching times t with F <= t < T.
func (j *job) count(F, T int64) int64 {
	if F < minSec {
		F = minSec
	}
	if T > endSec {
		T = endSec
	}
	if T <= F {
		return 0
	}
	if j.every {
		p := j.period
		return ceilDiv(T, p) - ceilDiv(F, p)
	}
	return j.c.countRange(F, T)
}

// ---------------------------------------------------------------- main

func main() {
	sc := bufio.NewScanner(os.Stdin)
	sc.Buffer(make([]byte, 1<<16), 1<<22)
	w := bufio.NewWriter(os.Stdout)
	defer w.Flush()

	for sc.Scan() {
		tok := strings.Fields(strings.ToUpper(sc.Text()))
		if len(tok) == 0 {
			continue
		}
		switch tok[0] {
		case "NEXT":
			if len(tok) < 5 {
				fmt.Fprintln(w, "BAD")
				break
			}
			n, _ := strconv.Atoi(tok[1])
			from := parseDT(tok[2], tok[3])
			j, ok := parseExpr(tok[4:])
			if !ok {
				fmt.Fprintln(w, "BAD")
				break
			}
			printed := 0
			for t := from; printed < n; {
				r, found := j.next(t)
				if !found {
					break
				}
				fmt.Fprintln(w, formatTime(r))
				printed++
				t = r + 1
			}
			if printed < n {
				fmt.Fprintln(w, "END")
			}
		case "COUNT":
			if len(tok) < 6 {
				fmt.Fprintln(w, "BAD")
				break
			}
			from := parseDT(tok[1], tok[2])
			to := parseDT(tok[3], tok[4])
			j, ok := parseExpr(tok[5:])
			if !ok {
				fmt.Fprintln(w, "BAD")
				break
			}
			fmt.Fprintln(w, j.count(from, to))
		case "LAST":
			if len(tok) < 4 {
				fmt.Fprintln(w, "BAD")
				break
			}
			before := parseDT(tok[1], tok[2])
			j, ok := parseExpr(tok[3:])
			if !ok {
				fmt.Fprintln(w, "BAD")
				break
			}
			if r, found := j.prev(before); found {
				fmt.Fprintln(w, formatTime(r))
			} else {
				fmt.Fprintln(w, "NONE")
			}
		}
	}
}
