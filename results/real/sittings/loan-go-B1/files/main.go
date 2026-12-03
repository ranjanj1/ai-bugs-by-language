package main

import (
	"bufio"
	"fmt"
	"math/big"
	"os"
	"sort"
	"strconv"
	"strings"
	"time"
)

type basisKind int

const (
	basis30360 basisKind = iota
	basisAct360
	basisAct365
	basisActAct
)

// event is either a rate change (isRate) or an extra repayment.
// For rate events value is the yearly rate in percent; for extras it is cents.
type event struct {
	date   int64
	isRate bool
	value  *big.Rat
}

type loan struct {
	name    string
	amount  *big.Rat // cents
	start   int64    // days since epoch
	rate    *big.Rat // percent
	basis   basisKind
	term    int
	every   int
	eom     bool
	method  string
	levelP  *big.Rat // cents
	skip    map[int]bool
	events  []event
	fee     *big.Rat // cents
	roundup *big.Rat // cents, nil if no ROUNDUP
	stop    int      // 0 if no STOP
}

var hundred = big.NewRat(100, 1)

func parseRat(s string) *big.Rat {
	r, ok := new(big.Rat).SetString(s)
	if !ok {
		return new(big.Rat)
	}
	return r
}

// parseCents parses an amount like "1200.00" and returns it in cents.
func parseCents(s string) *big.Rat {
	return new(big.Rat).Mul(parseRat(s), hundred)
}

func parseDate(s string) int64 {
	t, err := time.Parse("2006-01-02", s)
	if err != nil {
		return 0
	}
	return t.Unix() / 86400
}

func atoi(s string) int {
	n, _ := strconv.Atoi(s)
	return n
}

func ymd(d int64) (int, int, int) {
	t := time.Unix(d*86400, 0).UTC()
	return t.Year(), int(t.Month()), t.Day()
}

func mkDay(y, m, d int) int64 {
	return time.Date(y, time.Month(m), d, 0, 0, 0, 0, time.UTC).Unix() / 86400
}

func daysIn(y, m int) int {
	return time.Date(y, time.Month(m)+1, 0, 0, 0, 0, 0, time.UTC).Day()
}

func dateStr(d int64) string {
	y, m, dd := ymd(d)
	return fmt.Sprintf("%04d-%02d-%02d", y, m, dd)
}

// dueDate returns the date of payment i: i*every months after start,
// same day of month or the last day of the month if shorter.
func dueDate(start int64, i, every int, eom bool) int64 {
	y, m, d := ymd(start)
	total := y*12 + (m - 1) + i*every
	ty := total / 12
	tm := total%12 + 1
	dim := daysIn(ty, tm)
	day := min(d, dim)
	if eom && d == daysIn(y, m) {
		day = dim
	}
	return mkDay(ty, tm, day)
}

// yearFrac returns the year fraction for the period [a, b).
func yearFrac(a, b int64, bk basisKind) *big.Rat {
	if b <= a {
		return new(big.Rat)
	}
	switch bk {
	case basis30360:
		y1, m1, d1 := ymd(a)
		y2, m2, d2 := ymd(b)
		D1 := d1
		if D1 == 31 {
			D1 = 30
		}
		D2 := d2
		if d2 == 31 && D1 == 30 {
			D2 = 30
		}
		days := 360*(y2-y1) + 30*(m2-m1) + (D2 - D1)
		return big.NewRat(int64(days), 360)
	case basisAct360:
		return big.NewRat(b-a, 360)
	case basisAct365:
		return big.NewRat(b-a, 365)
	default: // ACT/ACT: each day counts 1/365 or 1/366 (leap year)
		sum := new(big.Rat)
		y1, _, _ := ymd(a)
		y2, _, _ := ymd(b - 1)
		for y := y1; y <= y2; y++ {
			ys := mkDay(y, 1, 1)
			ye := mkDay(y+1, 1, 1)
			lo := max(a, ys)
			hi := min(b, ye)
			if hi > lo {
				sum.Add(sum, big.NewRat(hi-lo, ye-ys))
			}
		}
		return sum
	}
}

// accrue returns the exact interest (in cents) on balance bal (cents)
// at yearly rate (percent) for the period [a, b).
func accrue(bal, rate *big.Rat, a, b int64, bk basisKind) *big.Rat {
	r := new(big.Rat).Mul(rate, yearFrac(a, b, bk))
	r.Quo(r, hundred)
	return r.Mul(r, bal)
}

// roundInt rounds a rational to an integer, half away from zero.
func roundInt(x *big.Rat) *big.Rat {
	a := new(big.Rat).Abs(x)
	num := new(big.Int).Mul(a.Num(), big.NewInt(2))
	num.Add(num, a.Denom())
	den := new(big.Int).Mul(a.Denom(), big.NewInt(2))
	num.Quo(num, den)
	if x.Sign() < 0 {
		num.Neg(num)
	}
	return new(big.Rat).SetInt(num)
}

// ceilTo returns the smallest multiple of m that is >= t (m > 0).
func ceilTo(t, m *big.Rat) *big.Rat {
	q := new(big.Rat).Quo(t, m)
	negNum := new(big.Int).Neg(q.Num())
	fl := new(big.Int).Div(negNum, q.Denom()) // floor(-q), Euclidean with positive divisor
	c := fl.Neg(fl)                           // ceil(q)
	return new(big.Rat).Mul(new(big.Rat).SetInt(c), m)
}

// fmtMoney prints an amount given in cents with two decimals.
func fmtMoney(x *big.Rat) string {
	n := roundInt(x).Num()
	neg := n.Sign() < 0
	a := new(big.Int).Abs(n)
	q, r := new(big.Int).QuoRem(a, big.NewInt(100), new(big.Int))
	s := fmt.Sprintf("%s.%02d", q.String(), r.Int64())
	if neg {
		s = "-" + s
	}
	return s
}

func runLoan(ln *loan, w *bufio.Writer) {
	fmt.Fprintln(w, ln.name)

	evs := make([]event, len(ln.events))
	copy(evs, ln.events)
	sort.SliceStable(evs, func(i, j int) bool { return evs[i].date < evs[j].date })

	bal := new(big.Rat).Set(ln.amount)
	rate := new(big.Rat).Set(ln.rate)
	sumExtra := new(big.Rat)

	apply := func(e event) {
		if e.isRate {
			rate = new(big.Rat).Set(e.value)
			return
		}
		taken := new(big.Rat).Set(e.value)
		if taken.Cmp(bal) > 0 {
			taken.Set(bal)
		}
		bal.Sub(bal, taken)
		sumExtra.Add(sumExtra, taken)
	}

	ei := 0
	// Events on the start date take effect before interest starts.
	for ei < len(evs) && evs[ei].date <= ln.start {
		apply(evs[ei])
		ei++
	}

	L := ln.term
	if ln.stop > 0 && ln.stop < L {
		L = ln.stop
	}

	var base *big.Rat
	if ln.method == "equal" {
		base = roundInt(new(big.Rat).Quo(ln.amount, big.NewRat(int64(ln.term), 1)))
	}

	cur := ln.start
	lastDue := ln.start
	sumInt := new(big.Rat)
	sumTot := new(big.Rat)

	for i := 1; i <= L; i++ {
		P := dueDate(ln.start, i, ln.every, ln.eom)

		// Interest over the period, split at balance/rate changes strictly inside it.
		acc := new(big.Rat)
		for ei < len(evs) && evs[ei].date < P {
			d := evs[ei].date
			if d > cur {
				acc.Add(acc, accrue(bal, rate, cur, d, ln.basis))
				cur = d
			}
			apply(evs[ei])
			ei++
		}
		acc.Add(acc, accrue(bal, rate, cur, P, ln.basis))
		cur = P
		I := roundInt(acc)

		if bal.Sign() == 0 && I.Sign() == 0 {
			break // plan ends
		}

		isLast := i == L
		if ln.skip[i] && !isLast {
			bal.Add(bal, I)
			sumInt.Add(sumInt, I)
			fmt.Fprintf(w, "%d %s %s SKIPPED %s\n", i, dateStr(P), fmtMoney(I), fmtMoney(bal))
		} else {
			principal := new(big.Rat)
			if isLast {
				principal.Set(bal)
			} else {
				switch ln.method {
				case "level":
					principal.Sub(ln.levelP, I)
					if principal.Cmp(bal) > 0 {
						principal.Set(bal)
					}
				case "equal":
					principal.Set(base)
					if principal.Cmp(bal) > 0 {
						principal.Set(bal)
					}
				default: // bullet
				}
			}

			fee := ln.fee
			if !isLast && ln.roundup != nil {
				T := new(big.Rat).Add(I, principal)
				T.Add(T, fee)
				D := new(big.Rat).Sub(ceilTo(T, ln.roundup), T)
				room := new(big.Rat).Sub(bal, principal)
				if D.Cmp(room) > 0 {
					D = room
				}
				principal.Add(principal, D)
			}

			total := new(big.Rat).Add(I, principal)
			total.Add(total, fee)
			bal.Sub(bal, principal)

			sumInt.Add(sumInt, I)
			sumTot.Add(sumTot, total)
			lastDue = P
			fmt.Fprintf(w, "%d %s %s %s %s %s %s\n", i, dateStr(P), fmtMoney(I), fmtMoney(principal),
				fmtMoney(fee), fmtMoney(total), fmtMoney(bal))
		}

		// Extras on the due date are taken after the payment of that day.
		for ei < len(evs) && evs[ei].date <= P {
			apply(evs[ei])
			ei++
		}
	}

	fmt.Fprintf(w, "TOTAL %s %s %d\n", fmtMoney(sumInt),
		fmtMoney(new(big.Rat).Add(sumTot, sumExtra)), lastDue-ln.start)
}

func main() {
	sc := bufio.NewScanner(os.Stdin)
	sc.Buffer(make([]byte, 1<<20), 1<<24)
	w := bufio.NewWriter(os.Stdout)
	defer w.Flush()

	var cur *loan
	for sc.Scan() {
		f := strings.Fields(sc.Text())
		if len(f) == 0 {
			continue
		}
		key := strings.ToUpper(f[0])
		if key == "LOAN" {
			if len(f) < 6 {
				cur = nil
				continue
			}
			cur = &loan{
				name:   f[1],
				amount: parseCents(f[2]),
				start:  parseDate(f[3]),
				rate:   parseRat(f[4]),
				every:  1,
				skip:   map[int]bool{},
				fee:    new(big.Rat),
				levelP: new(big.Rat),
			}
			switch strings.ToUpper(f[5]) {
			case "30/360":
				cur.basis = basis30360
			case "ACT/360":
				cur.basis = basisAct360
			case "ACT/365":
				cur.basis = basisAct365
			default:
				cur.basis = basisActAct
			}
			continue
		}
		if cur == nil {
			continue
		}
		switch key {
		case "END":
			runLoan(cur, w)
			cur = nil
		case "TERM":
			cur.term = atoi(f[1])
		case "EVERY":
			cur.every = atoi(f[1])
			if cur.every < 1 {
				cur.every = 1
			}
		case "EOM":
			cur.eom = true
		case "METHOD":
			cur.method = strings.ToLower(f[1])
			if cur.method == "level" && len(f) > 2 {
				cur.levelP = parseCents(f[2])
			}
		case "SKIP":
			for _, t := range f[1:] {
				cur.skip[atoi(t)] = true
			}
		case "RATE":
			cur.events = append(cur.events, event{date: parseDate(f[1]), isRate: true, value: parseRat(f[2])})
		case "EXTRA":
			cur.events = append(cur.events, event{date: parseDate(f[1]), value: parseCents(f[2])})
		case "FEE":
			cur.fee = parseCents(f[1])
		case "ROUNDUP":
			m := parseCents(f[1])
			if m.Sign() > 0 {
				cur.roundup = m
			}
		case "STOP":
			cur.stop = atoi(f[1])
		}
	}
	if cur != nil {
		runLoan(cur, w)
	}
}
