package main

import (
	"bufio"
	"errors"
	"fmt"
	"os"
	"strconv"
	"strings"
)

// Field kinds.
const (
	kSec = iota
	kMin
	kHour
	kDom
	kMon
	kDow
	kYear
)

var fMin = [7]int{0, 0, 0, 1, 1, 0, 1900}
var fMax = [7]int{59, 59, 23, 31, 12, 7, 2199}

var errBad = errors.New("bad")

var monNames = map[string]int{
	"JAN": 1, "FEB": 2, "MAR": 3, "APR": 4, "MAY": 5, "JUN": 6,
	"JUL": 7, "AUG": 8, "SEP": 9, "OCT": 10, "NOV": 11, "DEC": 12,
}

var dowNames = map[string]int{
	"SUN": 0, "MON": 1, "TUE": 2, "WED": 3, "THU": 4, "FRI": 5, "SAT": 6,
}

var macros = map[string]string{
	"@YEARLY":  "0 0 0 1 1 *",
	"@MONTHLY": "0 0 0 1 * *",
	"@WEEKLY":  "0 0 0 * * 0",
	"@DAILY":   "0 0 0 * * *",
	"@HOURLY":  "0 0 * * * *",
}

// Times are naive wall-clock seconds since 1970-01-01 00:00:00.
var startSec = daysFromCivil(1900, 1, 1) * 86400
var endSec = daysFromCivil(2200, 1, 1)*86400 - 1 // 2199-12-31 23:59:59

// ---------- calendar helpers ----------

func floorDiv(a, b int64) int64 {
	q := a / b
	if a%b != 0 && (a < 0) != (b < 0) {
		q--
	}
	return q
}

func ceilDiv(a, b int64) int64 { return -floorDiv(-a, b) }

func daysFromCivil(y, m, d int) int64 {
	yy := int64(y)
	if m <= 2 {
		yy--
	}
	era := floorDiv(yy, 400)
	yoe := yy - era*400
	var mp int64
	if m > 2 {
		mp = int64(m - 3)
	} else {
		mp = int64(m + 9)
	}
	doy := (153*mp+2)/5 + int64(d) - 1
	doe := yoe*365 + yoe/4 - yoe/100 + doy
	return era*146097 + doe - 719468
}

func civilFromDays(z int64) (int, int, int) {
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
	return int(y), int(m), int(d)
}

func dim(y, m int) int {
	switch m {
	case 2:
		if y%4 == 0 && (y%100 != 0 || y%400 == 0) {
			return 29
		}
		return 28
	case 4, 6, 9, 11:
		return 30
	}
	return 31
}

// wdOf returns the weekday (0 = Sunday) of day index di (days since 1970-01-01).
func wdOf(di int64) int {
	return int(((di+4)%7 + 7) % 7)
}

func mod7(x int) int { return ((x % 7) + 7) % 7 }

// ---------- schedule ----------

type sched struct {
	every  bool
	everyN int64

	secL, minL, hourL []int
	secPre            [61]int // secPre[x] = number of seconds in secL that are < x
	monOK             [13]bool
	yearOK            [300]bool // index = year - 1900

	and      bool // true: day-of-month AND day-of-week must match
	domMask  uint64
	domLastN []int
	domNW    []int
	domLast  bool
	domLW    bool
	dowMask  uint8
	dowNth   [][2]int // {weekday, n}
	dowLast  []int    // weekday
}

func (s *sched) domOK(d, w, L int) bool {
	if (s.domMask>>uint(d))&1 == 1 {
		return true
	}
	if s.domLast && d == L {
		return true
	}
	for _, n := range s.domLastN {
		if L-n >= 1 && d == L-n {
			return true
		}
	}
	for _, n := range s.domNW {
		if n > L {
			continue
		}
		wn := mod7(w + n - d) // weekday of day n
		t := n
		if wn == 6 { // Saturday: Friday before, or Monday after
			if n > 1 {
				t = n - 1
			} else {
				t = n + 2
			}
		} else if wn == 0 { // Sunday: Monday after, or Friday before
			if n < L {
				t = n + 1
			} else {
				t = n - 2
			}
		}
		if t == d {
			return true
		}
	}
	if s.domLW {
		wl := mod7(w + L - d) // weekday of last day
		lw := L
		if wl == 6 {
			lw = L - 1
		} else if wl == 0 {
			lw = L - 2
		}
		if lw == d {
			return true
		}
	}
	return false
}

func (s *sched) dowOK(d, w, L int) bool {
	if (s.dowMask>>uint(w))&1 == 1 {
		return true
	}
	for _, x := range s.dowNth {
		if x[0] == w && (d-1)/7+1 == x[1] {
			return true
		}
	}
	for _, dd := range s.dowLast {
		if dd == w && d+7 > L {
			return true
		}
	}
	return false
}

// dayOK reports whether day d (1-based) of a month with L days, whose weekday is w, matches.
func (s *sched) dayOK(d, w, L int) bool {
	if s.and {
		return s.domOK(d, w, L) && s.dowOK(d, w, L)
	}
	return s.domOK(d, w, L) || s.dowOK(d, w, L)
}

// partial counts the times of day tod in [a, b) (seconds) that match the time-of-day fields.
func (s *sched) partial(a, b int64) int64 {
	var total int64
	clamp := func(x int64) int {
		if x < 0 {
			return 0
		}
		if x > 60 {
			return 60
		}
		return int(x)
	}
	for _, h := range s.hourL {
		for _, mi := range s.minL {
			base := int64(h*3600 + mi*60)
			l := clamp(a - base)
			hh := clamp(b - base)
			if hh > l {
				total += int64(s.secPre[hh] - s.secPre[l])
			}
		}
	}
	return total
}

// ---------- parsing ----------

func parseNum(s string) (int, bool) {
	if s == "" {
		return 0, false
	}
	for i := 0; i < len(s); i++ {
		if s[i] < '0' || s[i] > '9' {
			return 0, false
		}
	}
	t := strings.TrimLeft(s, "0")
	if len(t) > 12 {
		return 1 << 40, true
	}
	v := 0
	for i := 0; i < len(t); i++ {
		v = v*10 + int(t[i]-'0')
	}
	return v, true
}

// parseValue parses a single value (number or name) of the given field kind.
func parseValue(s string, kind int) (int, bool) {
	if v, ok := parseNum(s); ok {
		if v < fMin[kind] || v > fMax[kind] {
			return 0, false
		}
		return v, true
	}
	switch kind {
	case kMon:
		v, ok := monNames[s]
		return v, ok
	case kDow:
		v, ok := dowNames[s]
		return v, ok
	}
	return 0, false
}

// expandItem expands one generic item: *, value, a-b, optionally followed by /k.
// The result lists the values in order (duplicates possible for wrapped dow ranges).
func expandItem(item string, kind int) ([]int, error) {
	parts := strings.Split(item, "/")
	if len(parts) > 2 {
		return nil, errBad
	}
	step := 1
	hasStep := len(parts) == 2
	if hasStep {
		k, ok := parseNum(parts[1])
		if !ok || k < 1 || k > 9999 {
			return nil, errBad
		}
		step = k
	}
	base := parts[0]
	var lo, hi int
	switch {
	case base == "*":
		lo, hi = fMin[kind], fMax[kind]
		if kind == kDow {
			hi = 6
		}
	case strings.Contains(base, "-"):
		p := strings.Split(base, "-")
		if len(p) != 2 {
			return nil, errBad
		}
		a, ok1 := parseValue(p[0], kind)
		b, ok2 := parseValue(p[1], kind)
		if !ok1 || !ok2 {
			return nil, errBad
		}
		if kind == kDow && a == 7 {
			a = 0
		}
		lo, hi = a, b
		if lo > hi && (kind == kDom || kind == kYear) {
			return nil, errBad
		}
	default:
		a, ok := parseValue(base, kind)
		if !ok {
			return nil, errBad
		}
		lo = a
		if hasStep {
			hi = fMax[kind]
		} else {
			hi = a
		}
	}
	var seq []int
	if lo <= hi {
		for v := lo; v <= hi; v++ {
			seq = append(seq, v)
		}
	} else { // wrap round the end of the field
		for v := lo; v <= fMax[kind]; v++ {
			seq = append(seq, v)
		}
		for v := fMin[kind]; v <= hi; v++ {
			seq = append(seq, v)
		}
	}
	var out []int
	for i := 0; i < len(seq); i += step {
		out = append(out, seq[i])
	}
	return out, nil
}

func parseSimple(field string, kind int) ([]int, error) {
	var out []int
	for _, it := range strings.Split(field, ",") {
		v, err := expandItem(it, kind)
		if err != nil {
			return nil, err
		}
		out = append(out, v...)
	}
	return out, nil
}

func parseDom(field string, s *sched) error {
	if field == "?" {
		for v := 1; v <= 31; v++ {
			s.domMask |= uint64(1) << uint(v)
		}
		return nil
	}
	for _, it := range strings.Split(field, ",") {
		switch {
		case it == "L":
			s.domLast = true
		case it == "LW":
			s.domLW = true
		case strings.HasPrefix(it, "L-"):
			n, ok := parseNum(it[2:])
			if !ok || n < 1 || n > 30 {
				return errBad
			}
			s.domLastN = append(s.domLastN, n)
		case strings.HasSuffix(it, "W"):
			n, ok := parseNum(it[:len(it)-1])
			if !ok || n < 1 || n > 31 {
				return errBad
			}
			s.domNW = append(s.domNW, n)
		default:
			vals, err := expandItem(it, kDom)
			if err != nil {
				return err
			}
			for _, v := range vals {
				s.domMask |= uint64(1) << uint(v)
			}
		}
	}
	return nil
}

func parseDow(field string, s *sched) error {
	if field == "?" {
		s.dowMask = 0x7F
		return nil
	}
	for _, it := range strings.Split(field, ",") {
		switch {
		case strings.Contains(it, "#"):
			p := strings.Split(it, "#")
			if len(p) != 2 {
				return errBad
			}
			d, ok := parseValue(p[0], kDow)
			n, ok2 := parseNum(p[1])
			if !ok || !ok2 || n < 1 || n > 5 {
				return errBad
			}
			s.dowNth = append(s.dowNth, [2]int{d % 7, n})
		case len(it) > 1 && strings.HasSuffix(it, "L"):
			d, ok := parseValue(it[:len(it)-1], kDow)
			if !ok {
				return errBad
			}
			s.dowLast = append(s.dowLast, d%7)
		default:
			vals, err := expandItem(it, kDow)
			if err != nil {
				return err
			}
			for _, v := range vals {
				s.dowMask |= uint8(1) << uint(v%7)
			}
		}
	}
	return nil
}

func listOf(b []bool) []int {
	var out []int
	for i, ok := range b {
		if ok {
			out = append(out, i)
		}
	}
	return out
}

func parseFields(f []string) (*sched, error) {
	if f[3] == "?" && f[5] == "?" {
		return nil, errBad
	}
	s := &sched{}
	s.and = f[3][0] == '*' || f[3] == "?" || f[5][0] == '*' || f[5] == "?"

	secV, err := parseSimple(f[0], kSec)
	if err != nil {
		return nil, err
	}
	minV, err := parseSimple(f[1], kMin)
	if err != nil {
		return nil, err
	}
	hourV, err := parseSimple(f[2], kHour)
	if err != nil {
		return nil, err
	}
	if err := parseDom(f[3], s); err != nil {
		return nil, err
	}
	monV, err := parseSimple(f[4], kMon)
	if err != nil {
		return nil, err
	}
	if err := parseDow(f[5], s); err != nil {
		return nil, err
	}
	var yearV []int
	if len(f) == 7 {
		yearV, err = parseSimple(f[6], kYear)
		if err != nil {
			return nil, err
		}
	} else {
		for y := 1900; y <= 2199; y++ {
			yearV = append(yearV, y)
		}
	}

	secB := make([]bool, 60)
	for _, v := range secV {
		secB[v] = true
	}
	s.secL = listOf(secB)
	for x := 1; x <= 60; x++ {
		s.secPre[x] = s.secPre[x-1]
		if secB[x-1] {
			s.secPre[x]++
		}
	}
	minB := make([]bool, 60)
	for _, v := range minV {
		minB[v] = true
	}
	s.minL = listOf(minB)
	hourB := make([]bool, 24)
	for _, v := range hourV {
		hourB[v] = true
	}
	s.hourL = listOf(hourB)
	for _, v := range monV {
		s.monOK[v] = true
	}
	for _, v := range yearV {
		s.yearOK[v-1900] = true
	}
	return s, nil
}

func parseExpr(in []string) (*sched, error) {
	toks := make([]string, len(in))
	for i, t := range in {
		toks[i] = strings.ToUpper(t)
	}
	if len(toks) == 0 {
		return nil, errBad
	}
	if strings.HasPrefix(toks[0], "@") {
		if len(toks) == 1 {
			m, ok := macros[toks[0]]
			if !ok {
				return nil, errBad
			}
			return parseFields(strings.Fields(m))
		}
		if len(toks) == 2 && toks[0] == "@EVERY" {
			t := toks[1]
			if len(t) < 2 {
				return nil, errBad
			}
			num, ok := parseNum(t[:len(t)-1])
			if !ok || num < 1 || num > 1000000000 {
				return nil, errBad
			}
			var mult int64
			switch t[len(t)-1] {
			case 'S':
				mult = 1
			case 'M':
				mult = 60
			case 'H':
				mult = 3600
			default:
				return nil, errBad
			}
			return &sched{every: true, everyN: int64(num) * mult}, nil
		}
		return nil, errBad
	}
	if len(toks) != 6 && len(toks) != 7 {
		return nil, errBad
	}
	return parseFields(toks)
}

// parseDT parses "YYYY-MM-DD" and "HH:MM:SS" into naive epoch seconds.
func parseDT(d, t string) (int64, bool) {
	dp := strings.Split(d, "-")
	tp := strings.Split(t, ":")
	if len(dp) != 3 || len(tp) != 3 {
		return 0, false
	}
	var v [6]int
	parts := append(append([]string{}, dp...), tp...)
	for i, p := range parts {
		n, err := strconv.Atoi(p)
		if err != nil {
			return 0, false
		}
		v[i] = n
	}
	y, m, dd, H, M, S := v[0], v[1], v[2], v[3], v[4], v[5]
	if m < 1 || m > 12 || dd < 1 || dd > dim(y, m) || H < 0 || H > 23 || M < 0 || M > 59 || S < 0 || S > 59 {
		return 0, false
	}
	return daysFromCivil(y, m, dd)*86400 + int64(H*3600+M*60+S), true
}

func fmtT(t int64) string {
	day := floorDiv(t, 86400)
	tod := t - day*86400
	y, m, d := civilFromDays(day)
	return fmt.Sprintf("%04d-%02d-%02d %02d:%02d:%02d", y, m, d, tod/3600, tod%3600/60, tod%60)
}

// ---------- queries ----------

// nextTimes returns up to n matching times >= from, in order.
func nextTimes(s *sched, from int64, n int) []int64 {
	var res []int64
	if from < startSec {
		from = startSec
	}
	if from > endSec {
		return res
	}
	if s.every {
		t := ceilDiv(from, s.everyN) * s.everyN
		for len(res) < n && t <= endSec {
			res = append(res, t)
			t += s.everyN
		}
		return res
	}
	day0 := floorDiv(from, 86400)
	tod0 := from - day0*86400
	y, m, _ := civilFromDays(day0)
	for y <= 2199 {
		if s.yearOK[y-1900] && s.monOK[m] {
			L := dim(y, m)
			first := daysFromCivil(y, m, 1)
			wd1 := wdOf(first)
			for d := 1; d <= L; d++ {
				di := first + int64(d-1)
				if di < day0 {
					continue
				}
				w := (wd1 + d - 1) % 7
				if !s.dayOK(d, w, L) {
					continue
				}
				var startTod int64
				if di == day0 {
					startTod = tod0
				}
				base := di * 86400
				for _, h := range s.hourL {
					for _, mi := range s.minL {
						for _, se := range s.secL {
							tod := int64(h*3600 + mi*60 + se)
							if tod < startTod {
								continue
							}
							res = append(res, base+tod)
							if len(res) == n {
								return res
							}
						}
					}
				}
			}
		}
		m++
		if m > 12 {
			m = 1
			y++
		}
	}
	return res
}

// lastTime returns the latest matching time strictly before `before`.
func lastTime(s *sched, before int64) (int64, bool) {
	lim := before - 1
	if lim > endSec {
		lim = endSec
	}
	if lim < startSec {
		return 0, false
	}
	if s.every {
		t := floorDiv(lim, s.everyN) * s.everyN
		if t < startSec {
			return 0, false
		}
		return t, true
	}
	D0 := floorDiv(lim, 86400)
	tod0 := lim - D0*86400
	y, m, _ := civilFromDays(D0)
	for y >= 1900 {
		if s.yearOK[y-1900] && s.monOK[m] {
			L := dim(y, m)
			first := daysFromCivil(y, m, 1)
			wd1 := wdOf(first)
			for d := L; d >= 1; d-- {
				di := first + int64(d-1)
				if di > D0 {
					continue
				}
				w := (wd1 + d - 1) % 7
				if !s.dayOK(d, w, L) {
					continue
				}
				maxTod := int64(86399)
				if di == D0 {
					maxTod = tod0
				}
				base := di * 86400
				for hi := len(s.hourL) - 1; hi >= 0; hi-- {
					for mi := len(s.minL) - 1; mi >= 0; mi-- {
						for si := len(s.secL) - 1; si >= 0; si-- {
							tod := int64(s.hourL[hi]*3600 + s.minL[mi]*60 + s.secL[si])
							if tod > maxTod {
								continue
							}
							return base + tod, true
						}
					}
				}
			}
		}
		m--
		if m < 1 {
			m = 12
			y--
		}
	}
	return 0, false
}

// countTimes counts matching times in [from, to).
func countTimes(s *sched, from, to int64) int64 {
	lo := from
	if lo < startSec {
		lo = startSec
	}
	hi := to
	if hi > endSec+1 {
		hi = endSec + 1
	}
	if hi <= lo {
		return 0
	}
	if s.every {
		return ceilDiv(hi, s.everyN) - ceilDiv(lo, s.everyN)
	}
	Dlo := floorDiv(lo, 86400)
	Dhi := floorDiv(hi-1, 86400)
	yl, ml, _ := civilFromDays(Dlo)
	hmsCount := int64(len(s.hourL) * len(s.minL) * len(s.secL))
	var total int64
	y, m := yl, ml
	for {
		first := daysFromCivil(y, m, 1)
		if first > Dhi {
			break
		}
		L := dim(y, m)
		if s.yearOK[y-1900] && s.monOK[m] {
			wd1 := wdOf(first)
			for d := 1; d <= L; d++ {
				di := first + int64(d-1)
				if di < Dlo || di > Dhi {
					continue
				}
				w := (wd1 + d - 1) % 7
				if !s.dayOK(d, w, L) {
					continue
				}
				ds := di * 86400
				a := lo - ds
				if a < 0 {
					a = 0
				}
				b := hi - ds
				if b > 86400 {
					b = 86400
				}
				if a == 0 && b == 86400 {
					total += hmsCount
				} else {
					total += s.partial(a, b)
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

// ---------- driver ----------

func handle(w *bufio.Writer, tk []string) {
	bad := func() { w.WriteString("BAD\n") }
	switch strings.ToUpper(tk[0]) {
	case "NEXT":
		if len(tk) < 5 {
			bad()
			return
		}
		n, err := strconv.Atoi(tk[1])
		if err != nil || n < 1 || n > 50 {
			bad()
			return
		}
		from, ok := parseDT(tk[2], tk[3])
		if !ok {
			bad()
			return
		}
		s, err := parseExpr(tk[4:])
		if err != nil {
			bad()
			return
		}
		res := nextTimes(s, from, n)
		for _, t := range res {
			w.WriteString(fmtT(t))
			w.WriteByte('\n')
		}
		if len(res) < n {
			w.WriteString("END\n")
		}
	case "COUNT":
		if len(tk) < 6 {
			bad()
			return
		}
		from, ok1 := parseDT(tk[1], tk[2])
		to, ok2 := parseDT(tk[3], tk[4])
		if !ok1 || !ok2 {
			bad()
			return
		}
		s, err := parseExpr(tk[5:])
		if err != nil {
			bad()
			return
		}
		w.WriteString(strconv.FormatInt(countTimes(s, from, to), 10))
		w.WriteByte('\n')
	case "LAST":
		if len(tk) < 4 {
			bad()
			return
		}
		before, ok := parseDT(tk[1], tk[2])
		if !ok {
			bad()
			return
		}
		s, err := parseExpr(tk[3:])
		if err != nil {
			bad()
			return
		}
		if t, found := lastTime(s, before); found {
			w.WriteString(fmtT(t))
		} else {
			w.WriteString("NONE")
		}
		w.WriteByte('\n')
	default:
		bad()
	}
}

func main() {
	sc := bufio.NewScanner(os.Stdin)
	sc.Buffer(make([]byte, 1<<20), 1<<26)
	out := bufio.NewWriter(os.Stdout)
	defer out.Flush()
	for sc.Scan() {
		tk := strings.Fields(sc.Text())
		if len(tk) == 0 {
			continue
		}
		handle(out, tk)
	}
}
