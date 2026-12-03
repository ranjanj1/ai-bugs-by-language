package main

import (
	"bufio"
	"os"
	"slices"
	"sort"
	"strconv"
	"strings"
)

// ---- calendar helpers ----

// daysFromCivil returns the number of days since 1970-01-01.
func daysFromCivil(y, m, d int) int {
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

func civilFromDays(z int) (int, int, int) {
	z += 719468
	era := floorDiv(z, 146097)
	doe := z - era*146097
	yoe := (doe - doe/1460 + doe/36524 - doe/146096) / 365
	y := yoe + era*400
	doy := doe - (365*yoe + yoe/4 - yoe/100)
	mp := (5*doy + 2) / 153
	d := doy - (153*mp+2)/5 + 1
	m := mp + 3
	if m > 12 {
		m -= 12
	}
	if m <= 2 {
		y++
	}
	return y, m, d
}

func floorDiv(a, b int) int {
	q := a / b
	if a%b != 0 && (a < 0) != (b < 0) {
		q--
	}
	return q
}

func mod(a, b int) int {
	return a - floorDiv(a, b)*b
}

// weekday with Sunday = 0.
func dowSun(days int) int { return mod(days+4, 7) }

// weekday with Monday = 0.
func dowMon(days int) int { return mod(days+3, 7) }

func daysInMonth(y, m int) int {
	switch m {
	case 2:
		if (y%4 == 0 && y%100 != 0) || y%400 == 0 {
			return 29
		}
		return 28
	case 4, 6, 9, 11:
		return 30
	}
	return 31
}

// nthWeekday returns the day of month of the w-th (or last, for w < 0, counted
// from the end) weekday dow (Monday = 0), or 0 if the month has none.
func nthWeekday(y, m, w, dow int) int {
	n := daysInMonth(y, m)
	if w > 0 {
		first := dowMon(daysFromCivil(y, m, 1))
		d := 1 + mod(dow-first, 7) + 7*(w-1)
		if d > n {
			return 0
		}
		return d
	}
	last := dowMon(daysFromCivil(y, m, n))
	d := n - mod(last-dow, 7) - 7*(-w-1)
	if d < 1 {
		return 0
	}
	return d
}

// ---- parsing ----

func atoi(s string) int {
	v, _ := strconv.Atoi(s)
	return v
}

func parseHM(s string) int {
	i := strings.IndexByte(s, ':')
	if i < 0 {
		return atoi(s) * 60
	}
	return atoi(s[:i])*60 + atoi(s[i+1:])
}

func parseOffset(s string) int {
	sign := 1
	if s[0] == '-' {
		sign = -1
		s = s[1:]
	} else if s[0] == '+' {
		s = s[1:]
	}
	return sign * parseHM(s)
}

func parseDate(s string) int {
	return daysFromCivil(atoi(s[0:4]), atoi(s[5:7]), atoi(s[8:10]))
}

func parseInstant(s string) int {
	return parseDate(s[:10])*1440 + parseHM(s[11:16])
}

var dayNames = map[string]int{"MO": 0, "TU": 1, "WE": 2, "TH": 3, "FR": 4, "SA": 5, "SU": 6}

// ---- zones ----

type transition struct {
	at  int
	off int
}

type zone struct {
	fixed    bool
	std, dst int
	trans    []transition
}

type dstRule struct {
	month, week, day, minute int
}

func parseRule(s string) dstRule {
	i := strings.IndexByte(s, '/')
	p := strings.Split(s[:i], ".")
	return dstRule{atoi(p[0]), atoi(p[1]), atoi(p[2]), parseHM(s[i+1:])}
}

// local returns the local minute at which the rule fires in year y.
func (r dstRule) local(y int) int {
	dow := (r.day + 6) % 7
	w := r.week
	if w == 5 {
		w = -1
	}
	d := nthWeekday(y, r.month, w, dow)
	return daysFromCivil(y, r.month, d)*1440 + r.minute
}

func newZone(std, dst int, start, end dstRule) *zone {
	z := &zone{std: std, dst: dst}
	for y := 1987; y <= 2064; y++ {
		z.trans = append(z.trans, transition{start.local(y) - std, dst})
		z.trans = append(z.trans, transition{end.local(y) - dst, std})
	}
	sort.SliceStable(z.trans, func(i, j int) bool { return z.trans[i].at < z.trans[j].at })
	return z
}

func (z *zone) offset(t int) int {
	if z.fixed {
		return z.std
	}
	lo, hi := 0, len(z.trans)
	for lo < hi {
		mid := (lo + hi) / 2
		if z.trans[mid].at <= t {
			lo = mid + 1
		} else {
			hi = mid
		}
	}
	if lo == 0 {
		return z.std
	}
	return z.trans[lo-1].off
}

func (z *zone) toUTC(local int) int {
	if z.fixed {
		return local - z.std
	}
	t1 := local - z.dst
	if z.offset(t1) == z.dst {
		return t1
	}
	// Either plain standard time, or a skipped time, which moves later by the
	// length of the gap: both give the same instant.
	return local - z.std
}

// ---- meetings ----

type meeting struct {
	id     string
	z      *zone
	dur    int
	starts []int // sorted UTC start minutes
}

func newMeeting(f []string, zones map[string]*zone) *meeting {
	m := &meeting{id: f[1], z: zones[f[2]], dur: atoi(f[5])}
	date := parseDate(f[3])
	tm := parseHM(f[4])
	rule := strings.Split(f[6], "/")

	count := -1
	horizon := daysFromCivil(2061, 3, 1)
	except := map[int]bool{}
	for i := 7; i+1 < len(f); i += 2 {
		switch f[i] {
		case "COUNT":
			count = atoi(f[i+1])
		case "UNTIL":
			u := parseDate(f[i+1])
			if u < horizon {
				horizon = u
			}
		case "EXCEPT":
			for _, s := range strings.Split(f[i+1], ",") {
				if len(s) >= 10 {
					except[parseDate(s)] = true
				}
			}
		}
	}

	used := 0
	// emit handles one candidate date; it returns false when generation is over.
	emit := func(d int) bool {
		if d > horizon || (count >= 0 && used >= count) {
			return false
		}
		if d < date {
			return true
		}
		used++
		if !except[d] {
			m.starts = append(m.starts, m.z.toUTC(d*1440+tm))
		}
		return true
	}

	k := atoi(rule[1])
	if k < 1 {
		k = 1
	}
	if k > 1000000 {
		k = 1000000 // far beyond the horizon either way
	}
	switch rule[0] {
	case "D":
		for d := date; emit(d); d += k {
		}
	case "W":
		var want [7]bool
		for _, s := range strings.Split(rule[2], ",") {
			if w, ok := dayNames[s]; ok {
				want[w] = true
			}
		}
		ok := true
		for mon := date - dowMon(date); ok && mon <= horizon; mon += 7 * k {
			for i := 0; i < 7 && ok; i++ {
				if want[i] {
					ok = emit(mon + i)
				}
			}
		}
	case "M", "N":
		y0, m0, _ := civilFromDays(date)
		var n, w, dow int
		if rule[0] == "M" {
			n = atoi(rule[2])
		} else {
			s := rule[2]
			w = atoi(s[:len(s)-2])
			dow = dayNames[s[len(s)-2:]]
		}
		for mi := y0*12 + m0 - 1; ; mi += k {
			y, mo := mi/12, mi%12+1
			if daysFromCivil(y, mo, 1) > horizon {
				break
			}
			d := 0
			if rule[0] == "M" {
				if n <= daysInMonth(y, mo) {
					d = n
				}
			} else {
				d = nthWeekday(y, mo, w, dow)
			}
			if d >= 1 && !emit(daysFromCivil(y, mo, d)) {
				break
			}
		}
	}
	slices.Sort(m.starts)
	return m
}

// between returns the starts of occurrences touching [from, to).
func (m *meeting) between(from, to int) []int {
	lo := sort.Search(len(m.starts), func(i int) bool { return m.starts[i]+m.dur > from })
	hi := sort.Search(len(m.starts), func(i int) bool { return m.starts[i] >= to })
	if lo >= hi {
		return nil
	}
	return m.starts[lo:hi]
}

// ---- output ----

func append2(b []byte, v int) []byte {
	return append(b, byte('0'+v/10%10), byte('0'+v%10))
}

func appendTime(b []byte, t int) []byte {
	days := floorDiv(t, 1440)
	r := t - days*1440
	y, m, d := civilFromDays(days)
	b = append2(b, y/100)
	b = append2(b, y%100)
	b = append(b, '-')
	b = append2(b, m)
	b = append(b, '-')
	b = append2(b, d)
	b = append(b, 'T')
	b = append2(b, r/60)
	b = append(b, ':')
	b = append2(b, r%60)
	return b
}

func appendOffset(b []byte, off int) []byte {
	if off < 0 {
		b = append(b, '-')
		off = -off
	} else {
		b = append(b, '+')
	}
	b = append2(b, off/60)
	b = append(b, ':')
	return append2(b, off%60)
}

type occ struct {
	start int
	m     *meeting
}

func main() {
	in := bufio.NewScanner(os.Stdin)
	in.Buffer(make([]byte, 1<<20), 1<<28)
	out := bufio.NewWriterSize(os.Stdout, 1<<20)
	defer out.Flush()

	zones := map[string]*zone{}
	var meetings []*meeting
	var buf []byte

	for in.Scan() {
		f := strings.Fields(in.Text())
		if len(f) == 0 {
			continue
		}
		switch f[0] {
		case "FIXED":
			o := parseOffset(f[2])
			zones[f[1]] = &zone{fixed: true, std: o, dst: o}
		case "ZONE":
			zones[f[1]] = newZone(parseOffset(f[2]), parseOffset(f[3]), parseRule(f[4]), parseRule(f[5]))
		case "MEET":
			meetings = append(meetings, newMeeting(f, zones))
		case "RANGE":
			from, to := parseInstant(f[1]), parseInstant(f[2])
			var list []occ
			for _, m := range meetings {
				for _, s := range m.between(from, to) {
					list = append(list, occ{s, m})
				}
			}
			if len(list) == 0 {
				out.WriteString("NONE\n")
				continue
			}
			slices.SortStableFunc(list, func(a, b occ) int {
				if a.start != b.start {
					if a.start < b.start {
						return -1
					}
					return 1
				}
				return strings.Compare(a.m.id, b.m.id)
			})
			for _, o := range list {
				e := o.start + o.m.dur
				so, eo := o.m.z.offset(o.start), o.m.z.offset(e)
				buf = append(buf[:0], o.m.id...)
				buf = append(buf, ' ')
				buf = appendTime(buf, o.start)
				buf = append(buf, 'Z', ' ')
				buf = appendTime(buf, e)
				buf = append(buf, 'Z', ' ')
				buf = appendTime(buf, o.start+so)
				buf = appendOffset(buf, so)
				buf = append(buf, ' ')
				buf = appendTime(buf, e+eo)
				buf = appendOffset(buf, eo)
				buf = append(buf, '\n')
				out.Write(buf)
			}
		case "CLASH":
			from, to := parseInstant(f[1]), parseInstant(f[2])
			var starts, ends []int
			for _, m := range meetings {
				for _, s := range m.between(from, to) {
					starts = append(starts, s)
					ends = append(ends, s+m.dur)
				}
			}
			slices.Sort(starts)
			slices.Sort(ends)
			total := 0
			j := 0
			for i, s := range starts {
				for j < len(ends) && ends[j] <= s {
					j++
				}
				total += i - j
			}
			out.WriteString(strconv.Itoa(total))
			out.WriteByte('\n')
		}
	}
}
