package main

import (
	"bufio"
	"fmt"
	"math"
	"math/big"
	"os"
	"strconv"
	"strings"
)

// ---------------------------------------------------------------------------
// Decimal values
// ---------------------------------------------------------------------------

const (
	kFinite = iota
	kInf
	kNaN
)

// Dec is a decimal number: finite (sign, coefficient c >= 0, exponent e),
// infinity, or NaN. value = c * 10^e.
type Dec struct {
	kind int
	neg  bool
	c    *big.Int
	e    int
}

const (
	mUp = iota
	mDown
	mCeiling
	mFloor
	mHalfUp
	mHalfDown
	mHalfEven
)

var modeByName = map[string]int{
	"UP":        mUp,
	"DOWN":      mDown,
	"CEILING":   mCeiling,
	"FLOOR":     mFloor,
	"HALF_UP":   mHalfUp,
	"HALF_DOWN": mHalfDown,
	"HALF_EVEN": mHalfEven,
}

var funcArity = map[string]int{
	"abs": 1, "neg": 1, "strip": 1, "sqrt": 1,
	"round": 2, "min": 2, "max": 2, "cmp": 2,
}

var (
	prec = 28
	mode = mHalfEven
	vars = map[string]Dec{}
)

// Shared constants: never mutated.
var (
	bigOne  = big.NewInt(1)
	bigTen  = big.NewInt(10)
	bigTwo  = big.NewInt(2)
	bigFive = big.NewInt(5)
)

// pow10cache memoizes large powers of ten. Cached values are never modified.
var pow10cache = map[int]*big.Int{}

func pow10(n int) *big.Int {
	if n < 200 {
		return new(big.Int).Exp(bigTen, big.NewInt(int64(n)), nil)
	}
	if p, ok := pow10cache[n]; ok {
		return p
	}
	p := new(big.Int).Exp(bigTen, big.NewInt(int64(n)), nil)
	if len(pow10cache) < 256 {
		pow10cache[n] = p
	}
	return p
}

const log10Of2 = 0.30102999566398120

// ndig returns the number of decimal digits of a non-negative coefficient
// (zero has one digit). Large values use a floating-point estimate of log10;
// only values very close to a power of ten fall back to exact conversion.
func ndig(c *big.Int) int {
	if c.Sign() == 0 {
		return 1
	}
	l := c.BitLen()
	if l <= 60 {
		return len(strconv.FormatUint(c.Uint64(), 10))
	}
	shift := l - 64
	top := new(big.Int).Rsh(c, uint(shift)).Uint64()
	lg := math.Log10(float64(top)) + float64(shift)*log10Of2
	f := math.Floor(lg)
	if frac := lg - f; frac > 1e-6 && frac < 1-1e-6 {
		return int(f) + 1
	}
	return len(c.String())
}

// digitsLower is a lower bound on the number of decimal digits of c (c > 0).
func digitsLower(c *big.Int) int {
	l := c.BitLen()
	if l <= 1 {
		return 0
	}
	return int(float64(l-1) * log10Of2)
}

// digitsUpper is an upper bound on the number of decimal digits of c (c > 0).
func digitsUpper(c *big.Int) int {
	return int(float64(c.BitLen())*log10Of2) + 2
}

// digitsGreater reports whether c (non-negative) has more than n digits.
func digitsGreater(c *big.Int, n int) bool {
	if digitsLower(c) > n {
		return true
	}
	return ndig(c) > n
}

// tzeros returns the number of trailing zeros of a positive coefficient.
func tzeros(c *big.Int) int {
	s := c.String()
	n := 0
	for i := len(s) - 1; i > 0 && s[i] == '0'; i-- {
		n++
	}
	return n
}

func clampZ(e int) int {
	if e > 9999 {
		return 9999
	}
	if e < -9999 {
		return -9999
	}
	return e
}

func nanD() Dec                 { return Dec{kind: kNaN} }
func infD(neg bool) Dec         { return Dec{kind: kInf, neg: neg} }
func zeroD(neg bool, e int) Dec { return Dec{kind: kFinite, neg: neg, c: new(big.Int), e: e} }
func isZero(d Dec) bool         { return d.kind == kFinite && d.c.Sign() == 0 }

// roundDrop returns c / 10^drop rounded with mode md. sticky means the true
// value is slightly larger than c (by a fraction of one unit of c).
func roundDrop(neg bool, c *big.Int, sticky bool, drop int, md int) *big.Int {
	p := pow10(drop)
	q := new(big.Int)
	r := new(big.Int)
	q.QuoRem(c, p, r)
	if r.Sign() == 0 && !sticky {
		return q
	}
	half := new(big.Int).Rsh(p, 1)
	cmp := r.Cmp(half)
	if cmp == 0 && sticky {
		cmp = 1
	}
	inc := false
	switch md {
	case mUp:
		inc = true
	case mDown:
		inc = false
	case mCeiling:
		inc = !neg
	case mFloor:
		inc = neg
	case mHalfUp:
		inc = cmp >= 0
	case mHalfDown:
		inc = cmp > 0
	case mHalfEven:
		inc = cmp > 0 || (cmp == 0 && q.Bit(0) == 1)
	}
	if inc {
		q.Add(q, bigOne)
	}
	return q
}

// finishM rounds the exact value (c, e) to prec digits with mode md and applies
// the exponent limits. sticky means the exact value is slightly above c.
// Callers guarantee that sticky implies more than prec digits in c.
func finishM(neg bool, c *big.Int, e int, sticky bool, md int) Dec {
	if c.Sign() == 0 {
		return zeroD(neg, clampZ(e))
	}
	nd := ndig(c)
	if nd > prec {
		drop := nd - prec
		c = roundDrop(neg, c, sticky, drop, md)
		e += drop
		// The rounded value has prec digits, or prec+1 when it became 10^prec.
		nd = prec
		if c.Cmp(pow10(prec)) == 0 {
			c = pow10(prec - 1)
			e++
		}
	}
	x := e + nd - 1
	if x > 9999 {
		return infD(neg)
	}
	if x < -9999 {
		return zeroD(neg, -9999)
	}
	return Dec{kind: kFinite, neg: neg, c: c, e: e}
}

func finish(neg bool, c *big.Int, e int) Dec {
	return finishM(neg, c, e, false, mode)
}

// scaled returns the signed coefficient of finite d expressed at exponent emin.
func scaled(d Dec, emin int) *big.Int {
	if d.c.Sign() == 0 {
		return new(big.Int)
	}
	v := new(big.Int).Mul(d.c, pow10(d.e-emin))
	if d.neg {
		v.Neg(v)
	}
	return v
}

func negExact(d Dec) Dec {
	if d.kind == kNaN {
		return d
	}
	d.neg = !d.neg
	return d
}

// ---------------------------------------------------------------------------
// Arithmetic
// ---------------------------------------------------------------------------

func addD(a, b Dec) Dec {
	if a.kind == kNaN || b.kind == kNaN {
		return nanD()
	}
	if a.kind == kInf || b.kind == kInf {
		if a.kind == kInf && b.kind == kInf {
			if a.neg != b.neg {
				return nanD()
			}
			return infD(a.neg)
		}
		if a.kind == kInf {
			return infD(a.neg)
		}
		return infD(b.neg)
	}
	emin := a.e
	if b.e < emin {
		emin = b.e
	}
	s := new(big.Int).Add(scaled(a, emin), scaled(b, emin))
	if s.Sign() == 0 {
		neg := (a.neg && b.neg) || (a.neg != b.neg && mode == mFloor)
		return finish(neg, new(big.Int), emin)
	}
	return finish(s.Sign() < 0, new(big.Int).Abs(s), emin)
}

func subD(a, b Dec) Dec {
	return addD(a, negExact(b))
}

func mulD(a, b Dec) Dec {
	if a.kind == kNaN || b.kind == kNaN {
		return nanD()
	}
	neg := a.neg != b.neg
	if a.kind == kInf || b.kind == kInf {
		if isZero(a) || isZero(b) {
			return nanD()
		}
		return infD(neg)
	}
	return finish(neg, new(big.Int).Mul(a.c, b.c), a.e+b.e)
}

func divD(a, b Dec) Dec {
	if a.kind == kNaN || b.kind == kNaN {
		return nanD()
	}
	neg := a.neg != b.neg
	if a.kind == kInf {
		if b.kind == kInf {
			return nanD()
		}
		return infD(neg)
	}
	if b.kind == kInf {
		return zeroD(neg, -9999)
	}
	if b.c.Sign() == 0 {
		if a.c.Sign() == 0 {
			return nanD()
		}
		return infD(neg)
	}
	if a.c.Sign() == 0 {
		return finish(neg, new(big.Int), a.e-b.e)
	}
	return divCore(neg, a.c, a.e, b.c, b.e)
}

// divCore divides finite nonzero ca*10^ea by cb*10^eb (cb nonzero) and rounds.
func divCore(neg bool, ca *big.Int, ea int, cb *big.Int, eb int) Dec {
	e0 := ea - eb
	g := new(big.Int).GCD(nil, nil, ca, cb)
	p := new(big.Int).Quo(ca, g)
	d := new(big.Int).Quo(cb, g)

	// Is the quotient a terminating decimal? d must be 2^x * 5^y.
	dd := new(big.Int).Set(d)
	x := 0
	for dd.Bit(0) == 0 {
		dd.Rsh(dd, 1)
		x++
	}
	y := 0
	for {
		q := new(big.Int)
		r := new(big.Int)
		q.QuoRem(dd, bigFive, r)
		if r.Sign() != 0 {
			break
		}
		dd = q
		y++
	}
	if dd.Cmp(bigOne) == 0 {
		m := x
		if y > m {
			m = y
		}
		mult := new(big.Int).Mul(
			new(big.Int).Exp(bigTwo, big.NewInt(int64(m-x)), nil),
			new(big.Int).Exp(bigFive, big.NewInt(int64(m-y)), nil))
		cq := new(big.Int).Mul(p, mult) // quotient = cq * 10^(b)
		b := e0 - m
		dC := ndig(cq)
		tzC := tzeros(cq)
		if dC-tzC <= prec {
			lo := b + dC - prec
			hi := b + tzC
			e := e0
			if e < lo {
				e = lo
			}
			if e > hi {
				e = hi
			}
			var coef *big.Int
			if e <= b {
				coef = new(big.Int).Mul(cq, pow10(b-e))
			} else {
				coef = new(big.Int).Quo(cq, pow10(e-b))
			}
			return finish(neg, coef, e)
		}
	}

	// Inexact (or too long): compute prec+1.. digits and a sticky flag.
	// k only needs to be large enough that the quotient has more than prec
	// digits; bounds on the digit counts are enough (and avoid conversions).
	k := prec + digitsUpper(cb) - digitsLower(ca) + 1
	n := ca
	dv := cb
	if k >= 0 {
		n = new(big.Int).Mul(ca, pow10(k))
	} else {
		dv = new(big.Int).Mul(cb, pow10(-k))
	}
	q := new(big.Int)
	r := new(big.Int)
	q.QuoRem(n, dv, r)
	return finishM(neg, q, ea-eb-k, r.Sign() != 0, mode)
}

// truncQuot returns trunc(|ca*10^ea / (cb*10^eb)|) for nonzero cb.
func truncQuot(ca *big.Int, ea int, cb *big.Int, eb int) *big.Int {
	n := ca
	dv := cb
	if ea >= eb {
		n = new(big.Int).Mul(ca, pow10(ea-eb))
	} else {
		dv = new(big.Int).Mul(cb, pow10(eb-ea))
	}
	return new(big.Int).Quo(n, dv)
}

// intDivD implements a // b.
func intDivD(a, b Dec) Dec {
	if a.kind == kNaN || b.kind == kNaN {
		return nanD()
	}
	neg := a.neg != b.neg
	if a.kind == kInf {
		if b.kind == kInf {
			return nanD()
		}
		return infD(neg)
	}
	if b.kind == kInf {
		return zeroD(neg, 0)
	}
	if b.c.Sign() == 0 {
		if a.c.Sign() == 0 {
			return nanD()
		}
		return infD(neg)
	}
	q := truncQuot(a.c, a.e, b.c, b.e)
	if digitsGreater(q, prec) {
		return nanD()
	}
	return finish(neg, q, 0)
}

// remD implements a % b.
func remD(a, b Dec) Dec {
	if a.kind == kNaN || b.kind == kNaN {
		return nanD()
	}
	if a.kind == kInf {
		return nanD()
	}
	if b.kind == kInf {
		return finish(a.neg, a.c, a.e)
	}
	if b.c.Sign() == 0 {
		return nanD()
	}
	q := truncQuot(a.c, a.e, b.c, b.e)
	if digitsGreater(q, prec) {
		return nanD()
	}
	emin := a.e
	if b.e < emin {
		emin = b.e
	}
	sa := new(big.Int).Mul(a.c, pow10(a.e-emin))
	sbq := new(big.Int).Mul(b.c, q)
	sbq.Mul(sbq, pow10(b.e-emin))
	mag := new(big.Int).Sub(sa, sbq)
	return finish(a.neg, mag, emin)
}

// smallInt returns the value of d as an int if it is a whole number with
// |value| <= lim; otherwise ok is false.
func smallInt(d Dec, lim int64) (int, bool) {
	if d.kind != kFinite {
		return 0, false
	}
	if d.c.Sign() == 0 {
		return 0, true
	}
	var v *big.Int
	if d.e >= 0 {
		if d.e > 20 {
			return 0, false
		}
		v = new(big.Int).Mul(d.c, pow10(d.e))
	} else {
		s := -d.e
		if tzeros(d.c) < s {
			return 0, false
		}
		v = new(big.Int).Quo(d.c, pow10(s))
	}
	if !v.IsInt64() || v.Int64() > lim {
		return 0, false
	}
	r := v.Int64()
	if d.neg {
		r = -r
	}
	return int(r), true
}

func powD(a, b Dec) Dec {
	if a.kind == kNaN || b.kind == kNaN {
		return nanD()
	}
	v, ok := smallInt(b, 999)
	if !ok {
		return nanD()
	}
	if v == 0 {
		if isZero(a) {
			return nanD()
		}
		return finish(false, big.NewInt(1), 0)
	}
	odd := v%2 != 0
	pneg := a.neg && odd
	if a.kind == kInf {
		if v > 0 {
			return infD(pneg)
		}
		return zeroD(pneg, 0)
	}
	if isZero(a) {
		if v > 0 {
			return finish(pneg, new(big.Int), a.e*v)
		}
		return infD(pneg)
	}
	av := v
	if av < 0 {
		av = -av
	}
	pw := new(big.Int).Exp(a.c, big.NewInt(int64(av)), nil)
	pe := a.e * av
	if v > 0 {
		return finish(pneg, pw, pe)
	}
	return divCore(pneg, bigOne, 0, pw, pe)
}

func floorHalf(e int) int {
	if e >= 0 {
		return e / 2
	}
	return -((-e + 1) / 2)
}

func sqrtD(x Dec) Dec {
	if x.kind == kNaN {
		return nanD()
	}
	if x.kind == kInf {
		if x.neg {
			return nanD()
		}
		return infD(false)
	}
	if isZero(x) {
		return finish(x.neg, new(big.Int), floorHalf(x.e))
	}
	if x.neg {
		return nanD()
	}
	E := floorHalf(x.e)
	cp := x.c
	if x.e-2*E == 1 {
		cp = new(big.Int).Mul(x.c, bigTen)
	}
	s := new(big.Int).Sqrt(cp)
	exact := new(big.Int).Mul(s, s).Cmp(cp) == 0
	if exact {
		ds := ndig(s)
		tzs := tzeros(s)
		if ds-tzs <= prec {
			lo := E + ds - prec
			hi := E + tzs
			e := E
			if e < lo {
				e = lo
			}
			if e > hi {
				e = hi
			}
			var coef *big.Int
			if e <= E {
				coef = new(big.Int).Mul(s, pow10(E-e))
			} else {
				coef = new(big.Int).Quo(s, pow10(e-E))
			}
			return finishM(false, coef, e, false, mHalfEven)
		}
	}
	k := prec + 2
	scaledCp := new(big.Int).Mul(cp, pow10(2*k))
	q := new(big.Int).Sqrt(scaledCp)
	return finishM(false, q, E-k, !exact, mHalfEven)
}

// roundFn implements round(x, k): exponent becomes -k.
func roundFn(x, kd Dec) Dec {
	if x.kind == kNaN || kd.kind == kNaN {
		return nanD()
	}
	k, ok := smallInt(kd, 99)
	if !ok {
		return nanD()
	}
	if x.kind == kInf {
		return x
	}
	target := -k
	if isZero(x) {
		return zeroD(x.neg, target)
	}
	var q *big.Int
	if x.e >= target {
		q = new(big.Int).Mul(x.c, pow10(x.e-target))
	} else {
		q = roundDrop(x.neg, x.c, false, target-x.e, mode)
	}
	if digitsGreater(q, prec) {
		return nanD()
	}
	return Dec{kind: kFinite, neg: x.neg, c: q, e: target}
}

func stripD(x Dec) Dec {
	if x.kind != kFinite {
		return x
	}
	if isZero(x) {
		return zeroD(x.neg, 0)
	}
	tz := tzeros(x.c)
	c := new(big.Int).Quo(x.c, pow10(tz))
	return Dec{kind: kFinite, neg: x.neg, c: c, e: x.e + tz}
}

func plusD(x Dec) Dec {
	if x.kind != kFinite {
		return x
	}
	if isZero(x) {
		return finish(false, new(big.Int), x.e)
	}
	return finish(x.neg, x.c, x.e)
}

func minusD(x Dec) Dec {
	if x.kind == kNaN {
		return x
	}
	if x.kind == kInf {
		return infD(!x.neg)
	}
	if isZero(x) {
		return finish(false, new(big.Int), x.e)
	}
	return finish(!x.neg, x.c, x.e)
}

func absD(x Dec) Dec {
	if x.kind == kNaN {
		return x
	}
	if x.kind == kInf {
		return infD(false)
	}
	return finish(false, x.c, x.e)
}

// signClass: -1, 0, 1 by sign (zero is 0).
func signClass(d Dec) int {
	if d.kind == kInf {
		if d.neg {
			return -1
		}
		return 1
	}
	if d.c.Sign() == 0 {
		return 0
	}
	if d.neg {
		return -1
	}
	return 1
}

// cmpD compares two non-NaN values by value.
func cmpD(a, b Dec) int {
	sa := signClass(a)
	sb := signClass(b)
	if sa != sb {
		if sa < sb {
			return -1
		}
		return 1
	}
	if sa == 0 {
		return 0
	}
	if a.kind == kInf && b.kind == kInf {
		return 0
	}
	if a.kind == kInf {
		return sa
	}
	if b.kind == kInf {
		return -sb
	}
	emin := a.e
	if b.e < emin {
		emin = b.e
	}
	ma := new(big.Int).Mul(a.c, pow10(a.e-emin))
	mb := new(big.Int).Mul(b.c, pow10(b.e-emin))
	return sa * ma.Cmp(mb)
}

func minmaxD(a, b Dec, isMin bool) Dec {
	if a.kind == kNaN || b.kind == kNaN {
		return nanD()
	}
	c := cmpD(a, b)
	pick := b
	if isMin {
		if c <= 0 {
			pick = a
		}
	} else {
		if c >= 0 {
			pick = a
		}
	}
	if pick.kind != kFinite {
		return pick
	}
	return finish(pick.neg, pick.c, pick.e)
}

func cmpFn(a, b Dec) Dec {
	if a.kind == kNaN || b.kind == kNaN {
		return nanD()
	}
	c := cmpD(a, b)
	if c < 0 {
		return Dec{kind: kFinite, neg: true, c: big.NewInt(1), e: 0}
	}
	return Dec{kind: kFinite, c: big.NewInt(int64(c)), e: 0}
}

// ---------------------------------------------------------------------------
// Formatting and literals
// ---------------------------------------------------------------------------

func formatD(d Dec) string {
	switch d.kind {
	case kNaN:
		return "NaN"
	case kInf:
		if d.neg {
			return "-Infinity"
		}
		return "Infinity"
	}
	D := d.c.String()
	e := d.e
	x := e + len(D) - 1
	sign := ""
	if d.neg {
		sign = "-"
	}
	if e <= 0 && x >= -6 {
		k := -e
		if k == 0 {
			return sign + D
		}
		if len(D) > k {
			return sign + D[:len(D)-k] + "." + D[len(D)-k:]
		}
		return sign + "0." + strings.Repeat("0", k-len(D)) + D
	}
	s := D[:1]
	if len(D) > 1 {
		s += "." + D[1:]
	}
	return sign + s + fmt.Sprintf("E%+d", x)
}

// parseLiteral converts a literal (already validated by the tokenizer).
func parseLiteral(s string) Dec {
	mant := s
	ex := 0
	if i := strings.IndexAny(s, "eE"); i >= 0 {
		mant = s[:i]
		v, _ := strconv.Atoi(s[i+1:])
		ex = v
	}
	intPart := mant
	frac := ""
	if i := strings.IndexByte(mant, '.'); i >= 0 {
		intPart = mant[:i]
		frac = mant[i+1:]
	}
	c, ok := new(big.Int).SetString(intPart+frac, 10)
	if !ok {
		c = new(big.Int)
	}
	return finish(false, c, ex-len(frac))
}

// ---------------------------------------------------------------------------
// Tokenizer and parser
// ---------------------------------------------------------------------------

const (
	tNum = iota
	tName
	tOp
	tEnd
)

type token struct {
	kind int
	text string
}

func isDigit(c byte) bool  { return c >= '0' && c <= '9' }
func isLetter(c byte) bool { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') }

func tokenize(s string) ([]token, bool) {
	var out []token
	n := len(s)
	i := 0
	for i < n {
		c := s[i]
		switch {
		case c == ' ' || c == '\t' || c == '\r':
			i++
		case isDigit(c) || (c == '.' && i+1 < n && isDigit(s[i+1])):
			j := i
			for j < n && isDigit(s[j]) {
				j++
			}
			if j < n && s[j] == '.' {
				j++
				for j < n && isDigit(s[j]) {
					j++
				}
			}
			if j < n && (s[j] == 'e' || s[j] == 'E') {
				k := j + 1
				if k < n && (s[k] == '+' || s[k] == '-') {
					k++
				}
				m := k
				for m < n && m-k < 4 && isDigit(s[m]) {
					m++
				}
				if m > k {
					j = m
				}
			}
			out = append(out, token{tNum, s[i:j]})
			i = j
		case isLetter(c):
			j := i
			for j < n && isLetter(s[j]) {
				j++
			}
			out = append(out, token{tName, s[i:j]})
			i = j
		default:
			if i+1 < n && c == '/' && s[i+1] == '/' {
				out = append(out, token{tOp, "//"})
				i += 2
				continue
			}
			if strings.IndexByte("+-*/%^(),", c) >= 0 {
				out = append(out, token{tOp, string(c)})
				i++
			} else {
				return nil, false
			}
		}
	}
	return out, true
}

type parser struct {
	toks []token
	pos  int
	ok   bool
}

func (p *parser) peek() token {
	if p.pos < len(p.toks) {
		return p.toks[p.pos]
	}
	return token{kind: tEnd}
}

func (p *parser) isOp(s string) bool {
	t := p.peek()
	return t.kind == tOp && t.text == s
}

func (p *parser) expr() Dec {
	v := p.term()
	for p.ok && (p.isOp("+") || p.isOp("-")) {
		op := p.peek().text
		p.pos++
		r := p.term()
		if op == "+" {
			v = addD(v, r)
		} else {
			v = subD(v, r)
		}
	}
	return v
}

func (p *parser) term() Dec {
	v := p.unary()
	for p.ok && (p.isOp("*") || p.isOp("/") || p.isOp("//") || p.isOp("%")) {
		op := p.peek().text
		p.pos++
		r := p.unary()
		switch op {
		case "*":
			v = mulD(v, r)
		case "/":
			v = divD(v, r)
		case "//":
			v = intDivD(v, r)
		case "%":
			v = remD(v, r)
		}
	}
	return v
}

func (p *parser) unary() Dec {
	if p.ok && (p.isOp("+") || p.isOp("-")) {
		op := p.peek().text
		p.pos++
		x := p.unary()
		if op == "-" {
			return minusD(x)
		}
		return plusD(x)
	}
	return p.power()
}

func (p *parser) power() Dec {
	b := p.primary()
	if p.ok && p.isOp("^") {
		p.pos++
		e := p.unary()
		return powD(b, e)
	}
	return b
}

func (p *parser) primary() Dec {
	if !p.ok {
		return nanD()
	}
	t := p.peek()
	switch t.kind {
	case tNum:
		p.pos++
		return parseLiteral(t.text)
	case tOp:
		if t.text == "(" {
			p.pos++
			v := p.expr()
			if p.ok && p.isOp(")") {
				p.pos++
			} else {
				p.ok = false
			}
			return v
		}
	case tName:
		p.pos++
		if p.isOp("(") {
			return p.call(t.text)
		}
		low := strings.ToLower(t.text)
		if low == "nan" {
			return nanD()
		}
		if low == "inf" {
			return infD(false)
		}
		if v, found := vars[t.text]; found {
			return v
		}
	}
	p.ok = false
	return nanD()
}

func (p *parser) call(name string) Dec {
	p.pos++ // '('
	args := []Dec{p.expr()}
	for p.ok && p.isOp(",") {
		p.pos++
		args = append(args, p.expr())
	}
	if !p.ok || !p.isOp(")") {
		p.ok = false
		return nanD()
	}
	p.pos++
	want, known := funcArity[name]
	if !known || want != len(args) {
		p.ok = false
		return nanD()
	}
	switch name {
	case "abs":
		return absD(args[0])
	case "neg":
		return negExact(args[0])
	case "strip":
		return stripD(args[0])
	case "sqrt":
		return sqrtD(args[0])
	case "round":
		return roundFn(args[0], args[1])
	case "min":
		return minmaxD(args[0], args[1], true)
	case "max":
		return minmaxD(args[0], args[1], false)
	case "cmp":
		return cmpFn(args[0], args[1])
	}
	p.ok = false
	return nanD()
}

func evalTokens(toks []token) (Dec, bool) {
	p := &parser{toks: toks, ok: true}
	v := p.expr()
	if !p.ok || p.pos != len(toks) {
		return Dec{}, false
	}
	return v, true
}

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

func isKeyword(raw, kw string) bool {
	if !strings.HasPrefix(raw, kw) {
		return false
	}
	return len(raw) == len(kw) || !isLetter(raw[len(kw)])
}

func allDigits(s string) bool {
	if s == "" {
		return false
	}
	for i := 0; i < len(s); i++ {
		if !isDigit(s[i]) {
			return false
		}
	}
	return true
}

// handle processes one input line. It returns the text to print and whether
// anything should be printed.
func handle(line string) (string, bool) {
	raw := strings.TrimSpace(line)
	if isKeyword(raw, "ROUND") {
		rest := strings.Join(strings.Fields(raw[len("ROUND"):]), "")
		if m, ok := modeByName[rest]; ok {
			mode = m
			return "", false
		}
		return "ERROR", true
	}
	toks, ok := tokenize(raw)
	if !ok || len(toks) == 0 {
		return "ERROR", true
	}
	if toks[0].kind == tName && toks[0].text == "PREC" {
		if len(toks) == 2 && toks[1].kind == tNum && allDigits(toks[1].text) {
			v, err := strconv.Atoi(toks[1].text)
			if err == nil && v >= 1 && v <= 60 {
				prec = v
				return "", false
			}
		}
		return "ERROR", true
	}
	if toks[0].kind == tName && toks[0].text == "LET" {
		if len(toks) < 3 || toks[1].kind != tName {
			return "ERROR", true
		}
		name := toks[1].text
		low := strings.ToLower(name)
		if _, isFunc := funcArity[name]; isFunc || low == "nan" || low == "inf" {
			return "ERROR", true
		}
		v, ok := evalTokens(toks[2:])
		if !ok {
			return "ERROR", true
		}
		vars[name] = v
		return "", false
	}
	v, ok := evalTokens(toks)
	if !ok {
		return "ERROR", true
	}
	return formatD(v), true
}

func main() {
	reader := bufio.NewReaderSize(os.Stdin, 1<<16)
	writer := bufio.NewWriterSize(os.Stdout, 1<<16)
	defer writer.Flush()
	for {
		line, err := reader.ReadString('\n')
		if len(line) == 0 && err != nil {
			break
		}
		line = strings.TrimRight(line, "\r\n")
		if out, print := handle(line); print {
			writer.WriteString(out)
			writer.WriteByte('\n')
		}
		if err != nil {
			break
		}
	}
}
