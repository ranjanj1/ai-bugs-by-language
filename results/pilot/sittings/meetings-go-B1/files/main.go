package main

import (
	"bufio"
	"io"
	"os"
	"sort"
	"strconv"
	"strings"
)

// All instants are minutes since 1970-01-01T00:00 UTC; all dates are day numbers since 1970-01-01.

func daysFromCivil(y, m, d int) int {
	if m <= 2 {
		y--
	}
	era := y / 400
	yoe := y - era*400
	mm := m - 3
	if m <= 2 {
		mm = m + 9
	}
	doy := (153*mm+2)/5 + d - 1
	doe := yoe*365 + yoe/4 - yoe/100 + doy
	return era*146097 + doe - 719468
}

func civilFromDays(z int) (int, int, int) {
	z += 719468
	era := z / 146097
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

// weekday returns 0 for Sunday .. 6 for Saturday.
func weekday(day int) int { return ((day+4)%7 + 7) % 7 }

func monthLen(y, m int) int {
	if m == 12 {
		return 31
	}
	return daysFromCivil(y, m+1, 1) - daysFromCivil(y, m, 1)
}

// nthWeekday returns the day number of the w-th weekday wd of the month (negative w counts from the end).
func nthWeekday(y, m, w, wd int) (int, bool) {
	first := daysFromCivil(y, m, 1)
	n := monthLen(y, m)
	var day int
	if w > 0 {
		day = first + (wd-weekday(first)+7)%7 + 7*(w-1)
	} else if w < 0 {
		last := first + n - 1
		day = last - (weekday(last)-wd+7)%7 - 7*(-w-1)
	} else {
		return 0, false
	}
	return day, day >= first && day < first+n
}

type transition struct {
	at  int
	off int
}

type zone struct {
	std, dst int
	trans    []transition // empty for fixed zones
}

func (z *zone) offsetAt(t int) int {
	tr := z.trans
	lo, hi := 0, len(tr)
	for lo < hi {
		mid := (lo + hi) / 2
		if tr[mid].at <= t {
			lo = mid + 1
		} else {
			hi = mid
		}
	}
	if lo == 0 {
		return z.std
	}
	return tr[lo-1].off
}

func (z *zone) toUTC(local int) int {
	if len(z.trans) == 0 {
		return local - z.std
	}
	// Daylight reading is the earlier instant, so it wins when both are valid.
	if a := local - z.dst; z.offsetAt(a) == z.dst {
		return a
	}
	// Otherwise standard; in a gap this same instant is the start moved later by the gap.
	return local - z.std
}

func atoi(s string) int {
	n, _ := strconv.Atoi(s)
	return n
}

func parseDate(s string) int {
	p := strings.Split(s, "-")
	return daysFromCivil(atoi(p[0]), atoi(p[1]), atoi(p[2]))
}

func parseTime(s string) int {
	p := strings.Split(s, ":")
	return atoi(p[0])*60 + atoi(p[1])
}

func parseInstant(s string) int {
	i := strings.IndexByte(s, 'T')
	return parseDate(s[:i])*1440 + parseTime(s[i+1:])
}

func parseOffset(s string) int {
	v := parseTime(s[1:])
	if s[0] == '-' {
		return -v
	}
	return v
}

type dayRule struct{ month, week, day, time int }

func parseDayRule(s string) dayRule {
	i := strings.IndexByte(s, '/')
	p := strings.Split(s[:i], ".")
	return dayRule{atoi(p[0]), atoi(p[1]), atoi(p[2]), parseTime(s[i+1:])}
}

func (r dayRule) local(y int) int {
	w := r.week
	if w == 5 {
		w = -1
	}
	d, _ := nthWeekday(y, r.month, w, r.day)
	return d*1440 + r.time
}

const (
	zoneFirstYear = 1985
	zoneLastYear  = 2068
)

func newZone(std, dst int, start, end dayRule) *zone {
	z := &zone{std: std, dst: dst}
	for y := zoneFirstYear; y <= zoneLastYear; y++ {
		z.trans = append(z.trans,
			transition{start.local(y) - std, dst},
			transition{end.local(y) - dst, std})
	}
	sort.SliceStable(z.trans, func(i, j int) bool { return z.trans[i].at < z.trans[j].at })
	return z
}

type meeting struct {
	id     string
	z      *zone
	dur    int
	starts []int
}

var dayNames = map[string]int{"SU": 0, "MO": 1, "TU": 2, "WE": 3, "TH": 4, "FR": 5, "SA": 6}

func newMeeting(f []string, zones map[string]*zone) *meeting {
	m := &meeting{id: f[1], z: zones[f[2]], dur: atoi(f[5])}
	date := parseDate(f[3])
	tm := parseTime(f[4])
	horizon := daysFromCivil(2063, 1, 1)
	count := -1
	except := map[int]bool{}
	for i := 7; i+1 < len(f); i += 2 {
		switch f[i] {
		case "COUNT":
			count = atoi(f[i+1])
		case "UNTIL":
			if u := parseDate(f[i+1]); u < horizon {
				horizon = u
			}
		case "EXCEPT":
			for _, s := range strings.Split(f[i+1], ",") {
				if s != "" {
					except[parseDate(s)] = true
				}
			}
		}
	}
	// emit takes rule dates in increasing order and reports whether to go on.
	emit := func(d int) bool {
		if d > horizon || count == 0 {
			return false
		}
		if d < date {
			return true
		}
		if count > 0 {
			count--
		}
		if !except[d] {
			m.starts = append(m.starts, m.z.toUTC(d*1440+tm))
		}
		return true
	}
	p := strings.Split(f[6], "/")
	k := atoi(p[1])
	if k < 1 {
		k = 1
	}
	switch p[0] {
	case "D":
		for d := date; emit(d); d += k {
		}
	case "W":
		var on [7]bool // Monday first
		for _, s := range strings.Split(p[2], ",") {
			on[(dayNames[s]+6)%7] = true
		}
		monday := date - (weekday(date)+6)%7
		for go_ := true; go_ && monday <= horizon; monday += 7 * k {
			for i := 0; i < 7 && go_; i++ {
				if on[i] {
					go_ = emit(monday + i)
				}
			}
		}
	case "M", "N":
		y, mo, _ := civilFromDays(date)
		dom, w, wd := 0, 0, 0
		if p[0] == "M" {
			dom = atoi(p[2])
		} else {
			n := len(p[2]) - 2
			w, wd = atoi(p[2][:n]), dayNames[p[2][n:]]
		}
		for idx := y*12 + mo - 1; ; idx += k {
			yy, mm := idx/12, idx%12+1
			if yy > 2063 {
				break
			}
			var d int
			var ok bool
			if p[0] == "M" {
				ok = dom >= 1 && dom <= monthLen(yy, mm)
				d = daysFromCivil(yy, mm, 1) + dom - 1
			} else {
				d, ok = nthWeekday(yy, mm, w, wd)
			}
			if ok && !emit(d) {
				break
			}
		}
	}
	return m
}

type occ struct {
	start, end int
	m          *meeting
}

func collect(meetings []*meeting, from, to int) []occ {
	var res []occ
	for _, m := range meetings {
		for _, s := range m.starts {
			if s < to && s+m.dur > from {
				res = append(res, occ{s, s + m.dur, m})
			}
		}
	}
	return res
}

func app2(b []byte, v int) []byte { return append(b, byte('0'+v/10), byte('0'+v%10)) }

func appInstant(b []byte, t int) []byte {
	day := t / 1440
	r := t % 1440
	if r < 0 {
		r += 1440
		day--
	}
	y, m, d := civilFromDays(day)
	b = app2(b, y/100)
	b = app2(b, y%100)
	b = append(b, '-')
	b = app2(b, m)
	b = append(b, '-')
	b = app2(b, d)
	b = append(b, 'T')
	b = app2(b, r/60)
	b = append(b, ':')
	return app2(b, r%60)
}

func appLocal(b []byte, t int, z *zone) []byte {
	off := z.offsetAt(t)
	b = appInstant(b, t+off)
	if off < 0 {
		b = append(b, '-')
		off = -off
	} else {
		b = append(b, '+')
	}
	b = app2(b, off/60)
	b = append(b, ':')
	return app2(b, off%60)
}

func main() {
	data, _ := io.ReadAll(os.Stdin)
	out := bufio.NewWriterSize(os.Stdout, 1<<20)
	defer out.Flush()
	zones := map[string]*zone{}
	var meetings []*meeting
	var buf []byte
	for _, line := range strings.Split(string(data), "\n") {
		f := strings.Fields(line)
		if len(f) == 0 {
			continue
		}
		switch f[0] {
		case "FIXED":
			o := parseOffset(f[2])
			zones[f[1]] = &zone{std: o, dst: o}
		case "ZONE":
			zones[f[1]] = newZone(parseOffset(f[2]), parseOffset(f[3]), parseDayRule(f[4]), parseDayRule(f[5]))
		case "MEET":
			meetings = append(meetings, newMeeting(f, zones))
		case "RANGE":
			os_ := collect(meetings, parseInstant(f[1]), parseInstant(f[2]))
			if len(os_) == 0 {
				out.WriteString("NONE\n")
				continue
			}
			sort.SliceStable(os_, func(i, j int) bool {
				if os_[i].start != os_[j].start {
					return os_[i].start < os_[j].start
				}
				return os_[i].m.id < os_[j].m.id
			})
			for _, o := range os_ {
				b := append(buf[:0], o.m.id...)
				b = append(b, ' ')
				b = appInstant(b, o.start)
				b = append(b, 'Z', ' ')
				b = appInstant(b, o.end)
				b = append(b, 'Z', ' ')
				b = appLocal(b, o.start, o.m.z)
				b = append(b, ' ')
				b = appLocal(b, o.end, o.m.z)
				b = append(b, '\n')
				out.Write(b)
				buf = b
			}
		case "CLASH":
			os_ := collect(meetings, parseInstant(f[1]), parseInstant(f[2]))
			starts := make([]int, len(os_))
			ends := make([]int, len(os_))
			for i, o := range os_ {
				starts[i], ends[i] = o.start, o.end
			}
			sort.Ints(starts)
			sort.Ints(ends)
			var total int64
			e := 0
			for j, s := range starts {
				for e < len(ends) && ends[e] <= s {
					e++
				}
				total += int64(j - e)
			}
			out.WriteString(strconv.FormatInt(total, 10))
			out.WriteByte('\n')
		}
	}
}
