package main

import (
	"bufio"
	"fmt"
	"math/big"
	"os"
	"sort"
	"strconv"
	"strings"
)

const (
	basis30360 = iota
	basisAct360
	basisAct365
	basisActAct
)

const (
	methodNone = iota
	methodLevel
	methodEqual
	methodBullet
)

var (
	bigTwo     = big.NewInt(2)
	bigHundred = big.NewInt(100)
	ratHundred = big.NewRat(100, 1)
)

// Date is a calendar date plus its day number N (days from a fixed epoch;
// only differences of N are used for real day counts).
type Date struct {
	Y, M, D int
	N       int64
}

type rateEnt struct {
	d Date
	r *big.Rat // percent
}

type extraEnt struct {
	d   Date
	amt *big.Int // cents
}

type Loan struct {
	name    string
	amount  *big.Int // cents
	start   Date
	rate0   *big.Rat // percent
	basis   int
	term    int
	every   int
	eom     bool
	method  int
	levelP  *big.Int // cents
	skip    map[int]bool
	rates   []rateEnt
	extras  []extraEnt
	fee     *big.Int // cents
	roundup *big.Int // cents, 0 = none
	stop    int
}

// civilDays returns the day number of a proleptic Gregorian date
// (Howard Hinnant's days_from_civil).
func civilDays(y, m, d int) int64 {
	yy := int64(y)
	if m <= 2 {
		yy--
	}
	var era int64
	if yy >= 0 {
		era = yy / 400
	} else {
		era = (yy - 399) / 400
	}
	yoe := yy - era*400
	mm := int64(m)
	var mp int64
	if mm > 2 {
		mp = mm - 3
	} else {
		mp = mm + 9
	}
	doy := (153*mp+2)/5 + int64(d) - 1
	doe := yoe*365 + yoe/4 - yoe/100 + doy
	return era*146097 + doe - 719468
}

func mkDate(y, m, d int) Date {
	return Date{Y: y, M: m, D: d, N: civilDays(y, m, d)}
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

func yearLen(y int) int64 {
	if isLeap(y) {
		return 366
	}
	return 365
}

// addMonths returns the due date: same day of month, or the last day of the
// month if shorter. With eom, a start on the last day of its month gives the
// last day of the target month.
func addMonths(s Date, months int, eom bool) Date {
	total := s.Y*12 + (s.M - 1) + months
	ny := total / 12
	nm := total%12 + 1
	dim := daysIn(ny, nm)
	nd := s.D
	if eom && s.D == daysIn(s.Y, s.M) {
		nd = dim
	} else if nd > dim {
		nd = dim
	}
	return mkDate(ny, nm, nd)
}

func days30360(a, b Date) int64 {
	d1 := a.D
	if d1 == 31 {
		d1 = 30
	}
	d2 := b.D
	if d2 == 31 && d1 == 30 {
		d2 = 30
	}
	return int64(360*(b.Y-a.Y) + 30*(b.M-a.M) + (d2 - d1))
}

// actAct returns the ACT/ACT year fraction from a (included) to b (excluded).
// Each full calendar year contributes exactly 1.
func actAct(a, b Date) *big.Rat {
	if a.Y == b.Y {
		return new(big.Rat).SetFrac(big.NewInt(b.N-a.N), big.NewInt(yearLen(a.Y)))
	}
	res := new(big.Rat).SetFrac(big.NewInt(civilDays(a.Y+1, 1, 1)-a.N), big.NewInt(yearLen(a.Y)))
	res.Add(res, new(big.Rat).SetInt64(int64(b.Y-a.Y-1)))
	res.Add(res, new(big.Rat).SetFrac(big.NewInt(b.N-civilDays(b.Y, 1, 1)), big.NewInt(yearLen(b.Y))))
	return res
}

func yearFrac(basis int, a, b Date) *big.Rat {
	switch basis {
	case basis30360:
		return new(big.Rat).SetFrac(big.NewInt(days30360(a, b)), big.NewInt(360))
	case basisAct360:
		return new(big.Rat).SetFrac(big.NewInt(b.N-a.N), big.NewInt(360))
	case basisAct365:
		return new(big.Rat).SetFrac(big.NewInt(b.N-a.N), big.NewInt(365))
	}
	return actAct(a, b)
}

// roundRat rounds half away from zero to an integer.
func roundRat(x *big.Rat) *big.Int {
	a := new(big.Rat).Abs(x)
	num := new(big.Int).Mul(a.Num(), bigTwo)
	num.Add(num, a.Denom())
	den := new(big.Int).Mul(a.Denom(), bigTwo)
	q := new(big.Int).Quo(num, den)
	if x.Sign() < 0 {
		q.Neg(q)
	}
	return q
}

func atoi(s string) int {
	v, _ := strconv.Atoi(s)
	return v
}

func arg(f []string, i int) string {
	if i < len(f) {
		return f[i]
	}
	return ""
}

func parseDate(s string) Date {
	p := strings.Split(s, "-")
	if len(p) != 3 {
		return mkDate(0, 1, 1)
	}
	return mkDate(atoi(p[0]), atoi(p[1]), atoi(p[2]))
}

func parseRat(s string) *big.Rat {
	r, ok := new(big.Rat).SetString(s)
	if !ok {
		return new(big.Rat)
	}
	return r
}

// parseCents parses an amount like 1200.00 into integer cents.
func parseCents(s string) *big.Int {
	r := parseRat(s)
	r.Mul(r, ratHundred)
	return roundRat(r)
}

func parseBasis(s string) int {
	switch strings.ToUpper(s) {
	case "30/360":
		return basis30360
	case "ACT/360":
		return basisAct360
	case "ACT/365":
		return basisAct365
	}
	return basisActAct
}

func addI(a, b *big.Int) *big.Int { return new(big.Int).Add(a, b) }
func subI(a, b *big.Int) *big.Int { return new(big.Int).Sub(a, b) }

func minI(a, b *big.Int) *big.Int {
	if a.Cmp(b) <= 0 {
		return new(big.Int).Set(a)
	}
	return new(big.Int).Set(b)
}

// ceilMul returns the smallest multiple of m (m > 0) that is >= t.
func ceilMul(t, m *big.Int) *big.Int {
	q := new(big.Int).Div(new(big.Int).Neg(t), m) // Euclidean: floor for m > 0
	q.Neg(q)                                      // ceil(t/m)
	return q.Mul(q, m)
}

func fmtMoney(c *big.Int) string {
	neg := c.Sign() < 0
	a := new(big.Int).Abs(c)
	q, r := new(big.Int).QuoRem(a, bigHundred, new(big.Int))
	s := fmt.Sprintf("%s.%02d", q.String(), r.Int64())
	if neg {
		s = "-" + s
	}
	return s
}

func dateStr(d Date) string {
	return fmt.Sprintf("%04d-%02d-%02d", d.Y, d.M, d.D)
}

func newLoan(f []string) *Loan {
	return &Loan{
		name:    arg(f, 1),
		amount:  parseCents(arg(f, 2)),
		start:   parseDate(arg(f, 3)),
		rate0:   parseRat(arg(f, 4)),
		basis:   parseBasis(arg(f, 5)),
		every:   1,
		levelP:  new(big.Int),
		skip:    map[int]bool{},
		fee:     new(big.Int),
		roundup: new(big.Int),
	}
}

func simulate(L *Loan, w *bufio.Writer) {
	fmt.Fprintln(w, L.name)

	// Rate changes: sorted by date; for equal dates the last line wins.
	rl := append([]rateEnt(nil), L.rates...)
	sort.SliceStable(rl, func(i, j int) bool { return rl[i].d.N < rl[j].d.N })
	var RD []Date
	var RV []*big.Rat
	for k := range rl {
		if k+1 < len(rl) && rl[k+1].d.N == rl[k].d.N {
			continue
		}
		RD = append(RD, rl[k].d)
		RV = append(RV, rl[k].r)
	}

	// Extras: sorted by date, stable so line order is kept within a date.
	ex := append([]extraEnt(nil), L.extras...)
	sort.SliceStable(ex, func(i, j int) bool { return ex[i].d.N < ex[j].d.N })

	// accrue adds bal * rate/100 * yearfraction over [from, to) to sum,
	// splitting at rate changes.
	accrue := func(from, to Date, bal *big.Int, sum *big.Rat) {
		x := from
		for x.N < to.N {
			xn := x.N
			idx := sort.Search(len(RD), func(k int) bool { return RD[k].N > xn })
			rate := L.rate0
			if idx > 0 {
				rate = RV[idx-1]
			}
			y := to
			if idx < len(RD) && RD[idx].N < to.N {
				y = RD[idx]
			}
			seg := new(big.Rat).SetInt(bal)
			seg.Mul(seg, rate)
			seg.Quo(seg, ratHundred)
			seg.Mul(seg, yearFrac(L.basis, x, y))
			sum.Add(sum, seg)
			x = y
		}
	}

	var equalBase *big.Int
	if L.method == methodEqual && L.term > 0 {
		equalBase = roundRat(new(big.Rat).SetFrac(L.amount, big.NewInt(int64(L.term))))
	}

	bal := new(big.Int).Set(L.amount)
	taken := new(big.Int)
	totInt := new(big.Int)
	totSum := new(big.Int)
	prev := L.start
	ep := 0
	var lastDate Date
	hasLast := false

	for i := 1; i <= L.term; i++ {
		due := addMonths(L.start, i*L.every, L.eom)

		// Interest over [prev, due), with extras taking effect on their dates.
		sum := new(big.Rat)
		cursor := prev
		for ep < len(ex) && ex[ep].d.N < due.N {
			en := ex[ep].d.N
			t := ex[ep].d
			if t.N < cursor.N {
				t = cursor
			}
			accrue(cursor, t, bal, sum)
			cursor = t
			for ep < len(ex) && ex[ep].d.N == en {
				take := minI(ex[ep].amt, bal)
				bal = subI(bal, take)
				taken = addI(taken, take)
				ep++
			}
		}
		accrue(cursor, due, bal, sum)
		I := roundRat(sum)

		if bal.Sign() == 0 && I.Sign() == 0 {
			break // plan ends; this and later payments do not happen
		}
		totInt = addI(totInt, I)

		stop := false
		if L.skip[i] && i != L.term {
			bal = addI(bal, I)
			fmt.Fprintf(w, "%d %s %s SKIPPED %s\n", i, dateStr(due), fmtMoney(I), fmtMoney(bal))
		} else {
			var principal *big.Int
			switch {
			case i == L.term || i == L.stop:
				principal = new(big.Int).Set(bal)
			case L.method == methodLevel:
				principal = minI(subI(L.levelP, I), bal)
			case L.method == methodEqual:
				principal = minI(equalBase, bal)
			default:
				principal = new(big.Int)
			}
			total := addI(addI(I, principal), L.fee)
			if L.roundup.Sign() > 0 && i != L.term {
				diff := subI(ceilMul(total, L.roundup), total)
				if diff.Sign() > 0 {
					extra := minI(diff, subI(bal, principal))
					principal = addI(principal, extra)
					total = addI(total, extra)
				}
			}
			newBal := subI(bal, principal)
			totSum = addI(totSum, total)
			fmt.Fprintf(w, "%d %s %s %s %s %s %s\n", i, dateStr(due),
				fmtMoney(I), fmtMoney(principal), fmtMoney(L.fee), fmtMoney(total), fmtMoney(newBal))
			bal = newBal
			stop = i == L.stop
		}

		lastDate = due
		hasLast = true
		prev = due

		// Extras on the due date are taken after that day's payment.
		for ep < len(ex) && ex[ep].d.N <= due.N {
			take := minI(ex[ep].amt, bal)
			bal = subI(bal, take)
			taken = addI(taken, take)
			ep++
		}

		if stop {
			break
		}
	}

	var days int64
	if hasLast {
		days = lastDate.N - L.start.N
	}
	fmt.Fprintf(w, "TOTAL %s %s %d\n", fmtMoney(totInt), fmtMoney(addI(totSum, taken)), days)
}

func main() {
	sc := bufio.NewScanner(os.Stdin)
	sc.Buffer(make([]byte, 1<<20), 1<<26)
	w := bufio.NewWriter(os.Stdout)
	defer w.Flush()

	var cur *Loan
	for sc.Scan() {
		f := strings.Fields(sc.Text())
		if len(f) == 0 {
			continue
		}
		key := strings.ToUpper(f[0])
		if cur == nil {
			if key == "LOAN" {
				cur = newLoan(f)
			}
			continue
		}
		switch key {
		case "END":
			simulate(cur, w)
			cur = nil
		case "TERM":
			cur.term = atoi(arg(f, 1))
		case "EVERY":
			k := atoi(arg(f, 1))
			if k < 1 {
				k = 1
			}
			cur.every = k
		case "EOM":
			cur.eom = true
		case "METHOD":
			switch strings.ToUpper(arg(f, 1)) {
			case "LEVEL":
				cur.method = methodLevel
				cur.levelP = parseCents(arg(f, 2))
			case "EQUAL":
				cur.method = methodEqual
			case "BULLET":
				cur.method = methodBullet
			}
		case "SKIP":
			for _, t := range f[1:] {
				cur.skip[atoi(t)] = true
			}
		case "RATE":
			cur.rates = append(cur.rates, rateEnt{d: parseDate(arg(f, 1)), r: parseRat(arg(f, 2))})
		case "EXTRA":
			cur.extras = append(cur.extras, extraEnt{d: parseDate(arg(f, 1)), amt: parseCents(arg(f, 2))})
		case "FEE":
			cur.fee = parseCents(arg(f, 1))
		case "ROUNDUP":
			cur.roundup = parseCents(arg(f, 1))
		case "STOP":
			cur.stop = atoi(arg(f, 1))
		}
	}
	if cur != nil {
		simulate(cur, w)
	}
}
