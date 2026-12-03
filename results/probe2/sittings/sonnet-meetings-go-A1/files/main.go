package main

import (
	"bufio"
	"os"
	"slices"
	"sort"
	"strconv"
	"strings"
	"time"
)

type Trans struct {
	at  int
	off int
}

type Zone struct {
	std, dst int
	trans    []Trans
	before   int
}

func (z *Zone) offset(t int) int {
	i := sort.Search(len(z.trans), func(i int) bool { return z.trans[i].at > t })
	if i == 0 {
		return z.before
	}
	return z.trans[i-1].off
}

func (z *Zone) toUTC(local int) int {
	if len(z.trans) == 0 {
		return local - z.std
	}
	early := local - z.dst
	if z.offset(early) == z.dst {
		return early
	}
	// Either valid standard time, or inside a gap (shifted by the gap length).
	return local - z.std
}

type Meet struct {
	id     string
	zone   *Zone
	dur    int
	starts []int
}

type Occ struct {
	s, e int
	m    *Meet
}

func atoi(s string) int {
	v, _ := strconv.Atoi(s)
	return v
}

func days(y, m, d int) int {
	return int(time.Date(y, time.Month(m), d, 0, 0, 0, 0, time.UTC).Unix() / 86400)
}

func parseDate(s string) (int, int, int) {
	p := strings.Split(s, "-")
	return atoi(p[0]), atoi(p[1]), atoi(p[2])
}

func parseDay(s string) int {
	y, m, d := parseDate(s)
	return days(y, m, d)
}

func parseClock(s string) int {
	p := strings.Split(s, ":")
	return atoi(p[0])*60 + atoi(p[1])
}

func parseOffset(s string) int {
	v := parseClock(s[1:])
	if s[0] == '-' {
		return -v
	}
	return v
}

func parseInstant(s string) int {
	p := strings.Split(s, "T")
	return parseDay(p[0])*1440 + parseClock(p[1])
}

func daysInMonth(y, m int) int {
	return time.Date(y, time.Month(m+1), 0, 0, 0, 0, 0, time.UTC).Day()
}

// Sunday = 0
func weekday(d int) int {
	return (d + 4) % 7
}

// returns local minutes of the transition in the given year
func ruleTime(spec string, year int) int {
	p := strings.Split(spec, "/")
	q := strings.Split(p[0], ".")
	m, w, wd := atoi(q[0]), atoi(q[1]), atoi(q[2])
	first := days(year, m, 1)
	d := first + (wd-weekday(first)+7)%7
	if w >= 5 {
		last := first + daysInMonth(year, m) - 1
		d = last - (weekday(last)-wd+7)%7
	} else {
		d += (w - 1) * 7
	}
	return d*1440 + parseClock(p[1])
}

var baseDay int
var dateStr []string

func appendTime(b []byte, t int) []byte {
	d := t / 1440
	r := t - d*1440
	if r < 0 {
		r += 1440
		d--
	}
	b = append(b, dateStr[d-baseDay]...)
	b = append(b, 'T')
	h, m := r/60, r%60
	return append(b, byte('0'+h/10), byte('0'+h%10), ':', byte('0'+m/10), byte('0'+m%10))
}

func appendLocal(b []byte, t, off int) []byte {
	b = appendTime(b, t+off)
	sign := byte('+')
	if off < 0 {
		sign = '-'
		off = -off
	}
	h, m := off/60, off%60
	return append(b, sign, byte('0'+h/10), byte('0'+h%10), ':', byte('0'+m/10), byte('0'+m%10))
}

var dayCodes = map[string]int{"MO": 0, "TU": 1, "WE": 2, "TH": 3, "FR": 4, "SA": 5, "SU": 6}

func parseMeet(f []string, zones map[string]*Zone, limit int) *Meet {
	z := zones[f[2]]
	m := &Meet{id: f[1], zone: z, dur: atoi(f[5])}
	y0, mo0, d0 := parseDate(f[3])
	start := days(y0, mo0, d0)
	clock := parseClock(f[4])
	rule := strings.Split(f[6], "/")
	count := -1
	until := limit
	except := map[int]bool{}
	for i := 7; i+1 < len(f); i += 2 {
		switch f[i] {
		case "COUNT":
			count = atoi(f[i+1])
		case "UNTIL":
			u := parseDay(f[i+1])
			if u < until {
				until = u
			}
		case "EXCEPT":
			for _, s := range strings.Split(f[i+1], ",") {
				if s != "" {
					except[parseDay(s)] = true
				}
			}
		}
	}
	n := 0
	// emit returns false when no further dates are wanted
	emit := func(d int) bool {
		if d > until || (count >= 0 && n >= count) {
			return false
		}
		n++
		if !except[d] {
			m.starts = append(m.starts, z.toUTC(d*1440+clock))
		}
		return true
	}
	k := atoi(rule[1])
	if k > 1000000 {
		k = 1000000
	}
	if k < 1 {
		k = 1
	}
	switch rule[0] {
	case "D":
		for d := start; d <= until; d += k {
			if !emit(d) {
				break
			}
		}
	case "W":
		var mask [7]bool
		for _, s := range strings.Split(rule[2], ",") {
			if v, ok := dayCodes[s]; ok {
				mask[v] = true
			}
		}
		monday := start - (weekday(start)+6)%7
	weeks:
		for ws := monday; ws <= until; ws += 7 * k {
			for i := 0; i < 7; i++ {
				if mask[i] && ws+i >= start {
					if !emit(ws + i) {
						break weeks
					}
				}
			}
		}
	case "M", "N":
		var nth, wd, dom int
		if rule[0] == "M" {
			dom = atoi(rule[2])
		} else {
			s := rule[2]
			nth = atoi(s[:len(s)-2])
			wd = (dayCodes[s[len(s)-2:]] + 1) % 7
		}
		for idx := y0*12 + mo0 - 1; ; idx += k {
			y, mo := idx/12, idx%12+1
			if y > 2062 {
				break
			}
			first := days(y, mo, 1)
			if first > until {
				break
			}
			dim := daysInMonth(y, mo)
			day := 0
			if rule[0] == "M" {
				day = dom
			} else if nth > 0 {
				day = 1 + (wd-weekday(first)+7)%7 + (nth-1)*7
			} else {
				last := first + dim - 1
				day = dim - (weekday(last)-wd+7)%7 + (nth+1)*7
			}
			if day < 1 || day > dim {
				continue
			}
			d := first + day - 1
			if d < start {
				continue
			}
			if !emit(d) {
				break
			}
		}
	}
	sort.Ints(m.starts)
	return m
}

func collect(meets []*Meet, from, to int, buf []Occ) []Occ {
	buf = buf[:0]
	for _, m := range meets {
		i := sort.SearchInts(m.starts, from-m.dur+1)
		for ; i < len(m.starts) && m.starts[i] < to; i++ {
			buf = append(buf, Occ{m.starts[i], m.starts[i] + m.dur, m})
		}
	}
	return buf
}

func main() {
	in := bufio.NewReaderSize(os.Stdin, 1<<20)
	out := bufio.NewWriterSize(os.Stdout, 1<<20)
	defer out.Flush()

	baseDay = days(1988, 1, 1)
	endDay := days(2066, 1, 1)
	for d := baseDay; d < endDay; d++ {
		dateStr = append(dateStr, time.Unix(int64(d)*86400, 0).UTC().Format("2006-01-02"))
	}
	limit := days(2061, 12, 31)

	zones := map[string]*Zone{}
	var meets []*Meet
	var occ []Occ
	var line []byte

	for {
		text, err := in.ReadString('\n')
		f := strings.Fields(text)
		if len(f) > 0 {
			switch f[0] {
			case "FIXED":
				o := parseOffset(f[2])
				zones[f[1]] = &Zone{std: o, dst: o, before: o}
			case "ZONE":
				z := &Zone{std: parseOffset(f[2]), dst: parseOffset(f[3])}
				for y := 1988; y <= 2064; y++ {
					z.trans = append(z.trans, Trans{ruleTime(f[4], y) - z.std, z.dst})
					z.trans = append(z.trans, Trans{ruleTime(f[5], y) - z.dst, z.std})
				}
				sort.SliceStable(z.trans, func(a, b int) bool { return z.trans[a].at < z.trans[b].at })
				if z.trans[0].off == z.dst {
					z.before = z.std
				} else {
					z.before = z.dst
				}
				zones[f[1]] = z
			case "MEET":
				meets = append(meets, parseMeet(f, zones, limit))
			case "RANGE":
				from, to := parseInstant(f[1]), parseInstant(f[2])
				occ = collect(meets, from, to, occ)
				slices.SortFunc(occ, func(a, b Occ) int {
					if a.s != b.s {
						return a.s - b.s
					}
					if c := strings.Compare(a.m.id, b.m.id); c != 0 {
						return c
					}
					return a.e - b.e
				})
				if len(occ) == 0 {
					out.WriteString("NONE\n")
				}
				for _, o := range occ {
					z := o.m.zone
					line = append(line[:0], o.m.id...)
					line = append(line, ' ')
					line = appendTime(line, o.s)
					line = append(line, 'Z', ' ')
					line = appendTime(line, o.e)
					line = append(line, 'Z', ' ')
					line = appendLocal(line, o.s, z.offset(o.s))
					line = append(line, ' ')
					line = appendLocal(line, o.e, z.offset(o.e))
					line = append(line, '\n')
					out.Write(line)
				}
			case "CLASH":
				from, to := parseInstant(f[1]), parseInstant(f[2])
				occ = collect(meets, from, to, occ)
				starts := make([]int, len(occ))
				for i, o := range occ {
					starts[i] = o.s
				}
				sort.Ints(starts)
				slices.SortFunc(occ, func(a, b Occ) int { return a.s - b.s })
				total := int64(0)
				for i, o := range occ {
					j := sort.SearchInts(starts, o.e)
					total += int64(j - i - 1)
				}
				out.WriteString(strconv.FormatInt(total, 10))
				out.WriteString("\n")
			}
		}
		if err != nil {
			break
		}
	}
}
