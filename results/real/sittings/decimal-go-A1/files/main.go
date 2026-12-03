package main

import (
	"bufio"
	"math/big"
	"os"
	"strconv"
	"strings"
)

// Rounding modes.
const (
	modeUp = iota
	modeDown
	modeCeiling
	modeFloor
	modeHalfUp
	modeHalfDown
	modeHalfEven
)

var modeNames = map[string]int{
	"UP":        modeUp,
	"DOWN":      modeDown,
	"CEILING":   modeCeiling,
	"FLOOR":     modeFloor,
	"HALF_UP":   modeHalfUp,
	"HALF_DOWN": modeHalfDown,
	"HALF_EVEN": modeHalfEven,
}

const (
	maxExp  = 9999
	minExp  = -9999
	maxPrec = 60
)

var (
	precN = 28
	rmode = modeHalfEven
	vars  = map[string]Dec{}
)

// arity lists the built-in functions and their argument counts.
var arity = map[string]int{
	"abs":   1,
	"neg":   1,
	"strip": 1,
	"sqrt":  1,
	"round": 2,
	"min":   2,
	"max":   2,
	"cmp":   2,
}

// Dec is a decimal number: (-1)^neg * c * 10^e, or NaN, or Infinity.
type Dec struct {
	nan bool
	inf bool
	neg bool
	c   *big.Int // coefficient, never negative; nil for NaN and Infinity
	e   int
}

func nanDec() Dec         { return Dec{nan: true} }
func infDec(neg bool) Dec { return Dec{inf: true, neg: neg} }

func (d Dec) isZero() bool {
	return !d.nan && !d.inf && d.c.Sign() == 0
}

type parseError struct{}

func fail() {
	panic(parseError{})
}

func clampExp(e int) int {
	if e > maxExp {
		return maxExp
	}
	if e < minExp {
		return minExp
	}
	return e
}

func zeroDec(neg bool, e int) Dec {
	return Dec{neg: neg, c: new(big.Int), e: clampExp(e)}
}

func pow10(k int) *big.Int {
	return new(big.Int).Exp(big.NewInt(10), big.NewInt(int64(k)), nil)
}

// ndigits returns the number of decimal digits of c (c >= 0); 0 has 1 digit.
func ndigits(c *big.Int) int {
	if c.Sign() == 0 {
		return 1
	}
	if c.BitLen() <= 1000 {
		return len(c.String())
	}
	d := int(float64(c.BitLen()-1) * 0.30102999566398120)
	for pow10(d).Cmp(c) > 0 {
		d--
	}
	for pow10(d + 1).Cmp(c) <= 0 {
		d++
	}
	return d + 1
}

// stripZeros removes trailing decimal zeros of c (c >= 0), returning the
// stripped coefficient (a new value) and the number of zeros removed.
func stripZeros(c *big.Int) (*big.Int, int) {
	z := new(big.Int).Set(c)
	tz := 0
	ten := big.NewInt(10)
	for z.Sign() != 0 {
		q := new(big.Int)
		r := new(big.Int)
		q.QuoRem(z, ten, r)
		if r.Sign() != 0 {
			break
		}
		z = q
		tz++
	}
	return z, tz
}

// roundUp decides whether the truncated quotient q (dropping remainder r out
// of divisor p) must be incremented under rounding mode m.
func roundUp(m int, neg bool, q, r, p *big.Int) bool {
	if r.Sign() == 0 {
		return false
	}
	switch m {
	case modeUp:
		return true
	case modeDown:
		return false
	case modeCeiling:
		return !neg
	case modeFloor:
		return neg
	}
	cmp := new(big.Int).Lsh(r, 1).Cmp(p)
	switch m {
	case modeHalfUp:
		return cmp >= 0
	case modeHalfDown:
		return cmp > 0
	}
	return cmp > 0 || (cmp == 0 && q.Bit(0) == 1)
}

// fin builds the value (-1)^neg * c * 10^e, rounded to precN digits with
// mode m, and applies the exponent range rules.
func fin(m int, neg bool, c *big.Int, e int) Dec {
	if c.Sign() == 0 {
		return zeroDec(neg, e)
	}
	d := ndigits(c)
	if d > precN {
		drop := d - precN
		p := pow10(drop)
		q := new(big.Int)
		r := new(big.Int)
		q.QuoRem(c, p, r)
		if roundUp(m, neg, q, r, p) {
			q.Add(q, big.NewInt(1))
		}
		e += drop
		if q.Cmp(pow10(precN)) >= 0 {
			q.Quo(q, big.NewInt(10))
			e++
		}
		c = q
		d = precN
	}
	adj := e + d - 1
	if adj > maxExp {
		return infDec(neg)
	}
	if adj < minExp {
		return zeroDec(neg, minExp)
	}
	return Dec{neg: neg, c: c, e: e}
}

// roundDec re-rounds an existing value to the current precision and mode.
func roundDec(v Dec) Dec {
	if v.nan || v.inf {
		return v
	}
	return fin(rmode, v.neg, v.c, v.e)
}

func addOp(a, b Dec, sub bool) Dec {
	if a.nan || b.nan {
		return nanDec()
	}
	bneg := b.neg != sub
	if a.inf || b.inf {
		if a.inf && b.inf {
			if a.neg == bneg {
				return infDec(a.neg)
			}
			return nanDec()
		}
		if a.inf {
			return infDec(a.neg)
		}
		return infDec(bneg)
	}
	e := a.e
	if b.e < e {
		e = b.e
	}
	x := new(big.Int).Mul(a.c, pow10(a.e-e))
	y := new(big.Int).Mul(b.c, pow10(b.e-e))
	if a.neg {
		x.Neg(x)
	}
	if bneg {
		y.Neg(y)
	}
	s := new(big.Int).Add(x, y)
	if s.Sign() == 0 {
		zneg := (a.neg && bneg) || (a.neg != bneg && rmode == modeFloor)
		return zeroDec(zneg, e)
	}
	neg := s.Sign() < 0
	s.Abs(s)
	return fin(rmode, neg, s, e)
}

func mulOp(a, b Dec) Dec {
	if a.nan || b.nan {
		return nanDec()
	}
	neg := a.neg != b.neg
	if a.inf || b.inf {
		if (a.inf && b.isZero()) || (b.inf && a.isZero()) {
			return nanDec()
		}
		return infDec(neg)
	}
	return fin(rmode, neg, new(big.Int).Mul(a.c, b.c), a.e+b.e)
}

// divFinite computes (-1)^neg * (ca*10^ea) / (cb*10^eb) for nonzero ca, cb.
func divFinite(neg bool, ca *big.Int, ea int, cb *big.Int, eb int) Dec {
	ideal := ea - eb
	d := ndigits(ca)
	dc := ndigits(cb)
	s := precN + 2 + dc - d
	if s < 0 {
		s = 0
	}
	x := new(big.Int).Mul(ca, pow10(s))
	q := new(big.Int)
	r := new(big.Int)
	q.QuoRem(x, cb, r)
	E := ideal - s // value = (q + r/cb) * 10^E
	if r.Sign() == 0 {
		q2, tz := stripZeros(q)
		F := E + tz
		dq := ndigits(q2)
		if dq <= precN {
			// exact result with at most precN digits: pick the exponent
			// closest to the ideal one that can hold it
			lo := F - (precN - dq)
			eo := ideal
			if eo < lo {
				eo = lo
			}
			if eo > F {
				eo = F
			}
			coef := new(big.Int).Mul(q2, pow10(F-eo))
			return fin(rmode, neg, coef, eo)
		}
		return fin(rmode, neg, q, E)
	}
	// inexact: append a sticky digit so that rounding sees the non-zero rest
	sticky := new(big.Int).Mul(q, big.NewInt(10))
	sticky.Add(sticky, big.NewInt(1))
	return fin(rmode, neg, sticky, E-1)
}

func divOp(a, b Dec) Dec {
	if a.nan || b.nan {
		return nanDec()
	}
	neg := a.neg != b.neg
	if a.inf {
		if b.inf {
			return nanDec()
		}
		return infDec(neg)
	}
	if b.inf {
		return zeroDec(neg, minExp)
	}
	if b.isZero() {
		if a.isZero() {
			return nanDec()
		}
		return infDec(neg)
	}
	if a.isZero() {
		return zeroDec(neg, a.e-b.e)
	}
	return divFinite(neg, a.c, a.e, b.c, b.e)
}

// alignedQuot returns A = |a| scaled, B = |b| scaled to a common exponent m,
// and Q = trunc(A / B). b must be nonzero and finite.
func alignedQuot(a, b Dec) (*big.Int, *big.Int, *big.Int, int) {
	m := a.e
	if b.e < m {
		m = b.e
	}
	A := new(big.Int).Mul(a.c, pow10(a.e-m))
	B := new(big.Int).Mul(b.c, pow10(b.e-m))
	Q := new(big.Int).Quo(A, B)
	return A, B, Q, m
}

func intDivOp(a, b Dec) Dec {
	if a.nan || b.nan {
		return nanDec()
	}
	neg := a.neg != b.neg
	if a.inf {
		if b.inf {
			return nanDec()
		}
		return infDec(neg)
	}
	if b.inf {
		return zeroDec(neg, 0)
	}
	if b.isZero() {
		if a.isZero() {
			return nanDec()
		}
		return infDec(neg)
	}
	_, _, q, _ := alignedQuot(a, b)
	if ndigits(q) > precN {
		return nanDec()
	}
	return fin(rmode, neg, q, 0)
}

func remOp(a, b Dec) Dec {
	if a.nan || b.nan || a.inf {
		return nanDec()
	}
	if b.inf {
		return roundDec(a)
	}
	if b.isZero() {
		return nanDec()
	}
	A, B, Q, m := alignedQuot(a, b)
	if ndigits(Q) > precN {
		return nanDec()
	}
	rem := new(big.Int).Mul(B, Q)
	rem.Sub(A, rem)
	if rem.Sign() == 0 {
		return zeroDec(a.neg, m)
	}
	return fin(rmode, a.neg, rem, m)
}

// smallWhole returns the value of d if it is a whole number with |value| <= 999.
func smallWhole(d Dec) (int, bool) {
	if d.nan || d.inf {
		return 0, false
	}
	if d.c.Sign() == 0 {
		return 0, true
	}
	var t *big.Int
	if d.e >= 0 {
		if d.e > 3 {
			return 0, false
		}
		t = new(big.Int).Mul(d.c, pow10(d.e))
	} else {
		p := pow10(-d.e)
		q := new(big.Int)
		r := new(big.Int)
		q.QuoRem(d.c, p, r)
		if r.Sign() != 0 {
			return 0, false
		}
		t = q
	}
	if !t.IsInt64() || t.Int64() > 999 {
		return 0, false
	}
	v := int(t.Int64())
	if d.neg {
		v = -v
	}
	return v, true
}

func powOp(a, b Dec) Dec {
	if a.nan || b.nan {
		return nanDec()
	}
	n, ok := smallWhole(b)
	if !ok {
		return nanDec()
	}
	if n == 0 {
		if a.isZero() {
			return nanDec()
		}
		return Dec{c: big.NewInt(1)}
	}
	odd := n%2 != 0
	neg := a.neg && odd
	if n > 0 {
		if a.inf {
			return infDec(neg)
		}
		if a.isZero() {
			return zeroDec(neg, a.e*n)
		}
		c := new(big.Int).Exp(a.c, big.NewInt(int64(n)), nil)
		return fin(rmode, neg, c, a.e*n)
	}
	m := -n
	if a.inf {
		return zeroDec(neg, 0)
	}
	if a.isZero() {
		return infDec(neg)
	}
	p := new(big.Int).Exp(a.c, big.NewInt(int64(m)), nil)
	return divFinite(neg, big.NewInt(1), 0, p, a.e*m)
}

func absOp(x Dec) Dec {
	if x.nan {
		return x
	}
	if x.inf {
		return infDec(false)
	}
	if x.isZero() {
		return zeroDec(false, x.e)
	}
	return fin(rmode, false, x.c, x.e)
}

// negRaw changes the sign without rounding.
func negRaw(x Dec) Dec {
	if x.nan {
		return x
	}
	x.neg = !x.neg
	return x
}

// negOp is the unary minus: changes the sign and rounds; zero gives +0.
func negOp(x Dec) Dec {
	if x.nan {
		return x
	}
	if x.inf {
		return infDec(!x.neg)
	}
	if x.isZero() {
		return zeroDec(false, x.e)
	}
	return fin(rmode, !x.neg, x.c, x.e)
}

// plusOp is the unary plus: rounds; zero gives +0.
func plusOp(x Dec) Dec {
	if x.nan || x.inf {
		return x
	}
	if x.isZero() {
		return zeroDec(false, x.e)
	}
	return fin(rmode, x.neg, x.c, x.e)
}

func stripOp(x Dec) Dec {
	if x.nan || x.inf {
		return x
	}
	if x.isZero() {
		return zeroDec(x.neg, 0)
	}
	c, tz := stripZeros(x.c)
	return Dec{neg: x.neg, c: c, e: x.e + tz}
}

func roundOp(x, kd Dec) Dec {
	k, ok := smallWhole(kd)
	if !ok || k < -99 || k > 99 {
		return nanDec()
	}
	if x.nan {
		return nanDec()
	}
	if x.inf {
		return infDec(x.neg)
	}
	T := -k
	if x.isZero() {
		return zeroDec(x.neg, T)
	}
	q := new(big.Int)
	if x.e >= T {
		q.Mul(x.c, pow10(x.e-T))
	} else {
		p := pow10(T - x.e)
		r := new(big.Int)
		q.QuoRem(x.c, p, r)
		if roundUp(rmode, x.neg, q, r, p) {
			q.Add(q, big.NewInt(1))
		}
	}
	if ndigits(q) > precN {
		return nanDec()
	}
	return fin(rmode, x.neg, q, T)
}

// cmpVal compares two non-NaN values: -1, 0 or 1.
func cmpVal(a, b Dec) int {
	if a.inf || b.inf {
		if a.inf && b.inf {
			if a.neg == b.neg {
				return 0
			}
			if a.neg {
				return -1
			}
			return 1
		}
		if a.inf {
			if a.neg {
				return -1
			}
			return 1
		}
		if b.neg {
			return 1
		}
		return -1
	}
	m := a.e
	if b.e < m {
		m = b.e
	}
	x := new(big.Int).Mul(a.c, pow10(a.e-m))
	y := new(big.Int).Mul(b.c, pow10(b.e-m))
	if a.neg {
		x.Neg(x)
	}
	if b.neg {
		y.Neg(y)
	}
	return x.Cmp(y)
}

func cmpOp(a, b Dec) Dec {
	if a.nan || b.nan {
		return nanDec()
	}
	r := cmpVal(a, b)
	if r < 0 {
		return Dec{neg: true, c: big.NewInt(1)}
	}
	return Dec{c: big.NewInt(int64(r))}
}

// pick returns b if cmpVal(b, a) == dir, else a; the result is rounded.
func pick(a, b Dec, dir int) Dec {
	if a.nan || b.nan {
		return nanDec()
	}
	v := a
	if cmpVal(b, a) == dir {
		v = b
	}
	return roundDec(v)
}

func sqrtOp(x Dec) Dec {
	if x.nan {
		return x
	}
	if x.inf {
		if x.neg {
			return nanDec()
		}
		return infDec(false)
	}
	if x.isZero() {
		return zeroDec(x.neg, x.e>>1)
	}
	if x.neg {
		return nanDec()
	}
	c := new(big.Int).Set(x.c)
	e := x.e
	if e%2 != 0 {
		c.Mul(c, big.NewInt(10))
		e--
	}
	ideal := e / 2
	t := precN + 2
	cc := new(big.Int).Mul(c, pow10(2*t))
	s := new(big.Int).Sqrt(cc)
	sq := new(big.Int).Mul(s, s)
	exact := sq.Cmp(cc) == 0
	E := ideal - t // root = s * 10^E (floor), plus a fraction when inexact
	if exact {
		s2, tz := stripZeros(s)
		F := E + tz
		ds := ndigits(s2)
		if ds <= precN {
			lo := F - (precN - ds)
			eo := ideal
			if eo < lo {
				eo = lo
			}
			if eo > F {
				eo = F
			}
			coef := new(big.Int).Mul(s2, pow10(F-eo))
			return fin(modeHalfEven, false, coef, eo)
		}
		return fin(modeHalfEven, false, s, E)
	}
	st := new(big.Int).Mul(s, big.NewInt(10))
	st.Add(st, big.NewInt(1))
	return fin(modeHalfEven, false, st, E-1)
}

func callFunc(name string, args []Dec) Dec {
	n, ok := arity[name]
	if !ok || n != len(args) {
		fail()
	}
	switch name {
	case "abs":
		return absOp(args[0])
	case "neg":
		return negRaw(args[0])
	case "strip":
		return stripOp(args[0])
	case "sqrt":
		return sqrtOp(args[0])
	case "round":
		return roundOp(args[0], args[1])
	case "min":
		return pick(args[0], args[1], -1)
	case "max":
		return pick(args[0], args[1], 1)
	case "cmp":
		return cmpOp(args[0], args[1])
	}
	fail()
	return Dec{}
}

// makeLiteral builds a literal value: digits * 10^e, rounded like a result.
func makeLiteral(digits string, e int) Dec {
	c, ok := new(big.Int).SetString(digits, 10)
	if !ok {
		fail()
	}
	return fin(rmode, false, c, e)
}

// ---------- lexer ----------

type tokKind int

const (
	tNum tokKind = iota
	tIdent
	tOp
	tEOF
)

type token struct {
	kind tokKind
	text string
	val  Dec
}

func isDigit(c byte) bool {
	return c >= '0' && c <= '9'
}

func isLetter(c byte) bool {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
}

func lex(s string) []token {
	var toks []token
	n := len(s)
	i := 0
	for i < n {
		ch := s[i]
		if ch == ' ' || ch == '\t' {
			i++
			continue
		}
		if isDigit(ch) || (ch == '.' && i+1 < n && isDigit(s[i+1])) {
			j := i
			for j < n && isDigit(s[j]) {
				j++
			}
			intPart := s[i:j]
			fracPart := ""
			if j < n && s[j] == '.' {
				k := j + 1
				for k < n && isDigit(s[k]) {
					k++
				}
				fracPart = s[j+1 : k]
				j = k
			}
			exp := 0
			if j < n && (s[j] == 'e' || s[j] == 'E') {
				k := j + 1
				negExp := false
				if k < n && (s[k] == '+' || s[k] == '-') {
					negExp = s[k] == '-'
					k++
				}
				ds := k
				for k < n && isDigit(s[k]) {
					k++
				}
				if k == ds || k-ds > 4 {
					fail()
				}
				exp, _ = strconv.Atoi(s[ds:k])
				if negExp {
					exp = -exp
				}
				j = k
			}
			toks = append(toks, token{kind: tNum, val: makeLiteral(intPart+fracPart, exp-len(fracPart))})
			i = j
			continue
		}
		if isLetter(ch) {
			j := i
			for j < n && isLetter(s[j]) {
				j++
			}
			toks = append(toks, token{kind: tIdent, text: s[i:j]})
			i = j
			continue
		}
		if ch == '/' && i+1 < n && s[i+1] == '/' {
			toks = append(toks, token{kind: tOp, text: "//"})
			i += 2
			continue
		}
		if strings.IndexByte("+-*/%^(),", ch) >= 0 {
			toks = append(toks, token{kind: tOp, text: string(ch)})
			i++
			continue
		}
		fail()
	}
	toks = append(toks, token{kind: tEOF})
	return toks
}

// ---------- parser (evaluates while parsing) ----------

type parser struct {
	toks []token
	pos  int
}

func (p *parser) peek() token {
	return p.toks[p.pos]
}

func (p *parser) advance() token {
	t := p.toks[p.pos]
	if t.kind != tEOF {
		p.pos++
	}
	return t
}

func (p *parser) isOp(s string) bool {
	t := p.toks[p.pos]
	return t.kind == tOp && t.text == s
}

func (p *parser) expect(s string) {
	if !p.isOp(s) {
		fail()
	}
	p.advance()
}

// expr := term { ('+' | '-') term }
func (p *parser) parseExpr() Dec {
	v := p.parseTerm()
	for {
		if p.isOp("+") {
			p.advance()
			r := p.parseTerm()
			v = addOp(v, r, false)
		} else if p.isOp("-") {
			p.advance()
			r := p.parseTerm()
			v = addOp(v, r, true)
		} else {
			return v
		}
	}
}

// term := unary { ('*' | '/' | '//' | '%') unary }
func (p *parser) parseTerm() Dec {
	v := p.parseUnary()
	for {
		var op string
		switch {
		case p.isOp("*"), p.isOp("/"), p.isOp("//"), p.isOp("%"):
			op = p.peek().text
		default:
			return v
		}
		p.advance()
		r := p.parseUnary()
		switch op {
		case "*":
			v = mulOp(v, r)
		case "/":
			v = divOp(v, r)
		case "//":
			v = intDivOp(v, r)
		case "%":
			v = remOp(v, r)
		}
	}
}

// unary := ('-' | '+') pow | pow
func (p *parser) parseUnary() Dec {
	if p.isOp("-") {
		p.advance()
		return negOp(p.parsePow())
	}
	if p.isOp("+") {
		p.advance()
		return plusOp(p.parsePow())
	}
	return p.parsePow()
}

// pow := atom [ '^' [sign] pow ]   (right associative)
func (p *parser) parsePow() Dec {
	a := p.parseAtom()
	if !p.isOp("^") {
		return a
	}
	p.advance()
	sign := ""
	if p.isOp("-") || p.isOp("+") {
		sign = p.peek().text
		p.advance()
	}
	b := p.parsePow()
	if sign == "-" {
		b = negOp(b)
	} else if sign == "+" {
		b = plusOp(b)
	}
	return powOp(a, b)
}

// atom := number | name | name '(' args ')' | '(' expr ')'
func (p *parser) parseAtom() Dec {
	t := p.advance()
	switch t.kind {
	case tNum:
		return t.val
	case tOp:
		if t.text == "(" {
			v := p.parseExpr()
			p.expect(")")
			return v
		}
	case tIdent:
		if p.isOp("(") {
			p.advance()
			args := []Dec{p.parseExpr()}
			for p.isOp(",") {
				p.advance()
				args = append(args, p.parseExpr())
			}
			p.expect(")")
			return callFunc(t.text, args)
		}
		switch strings.ToLower(t.text) {
		case "nan":
			return nanDec()
		case "inf":
			return infDec(false)
		}
		if v, ok := vars[t.text]; ok {
			return v
		}
	}
	fail()
	return Dec{}
}

func evalExpr(s string) Dec {
	p := &parser{toks: lex(s)}
	v := p.parseExpr()
	if p.peek().kind != tEOF {
		fail()
	}
	return v
}

// ---------- output ----------

func format(d Dec) string {
	if d.nan {
		return "NaN"
	}
	if d.inf {
		if d.neg {
			return "-Infinity"
		}
		return "Infinity"
	}
	digits := d.c.String()
	nd := len(digits)
	sign := ""
	if d.neg {
		sign = "-"
	}
	x := d.e + nd - 1
	if d.e <= 0 && x >= -6 {
		k := -d.e
		if k == 0 {
			return sign + digits
		}
		if nd > k {
			return sign + digits[:nd-k] + "." + digits[nd-k:]
		}
		return sign + "0." + strings.Repeat("0", k-nd) + digits
	}
	s := digits[:1]
	if nd > 1 {
		s += "." + digits[1:]
	}
	if x < 0 {
		s += "E-" + strconv.Itoa(-x)
	} else {
		s += "E+" + strconv.Itoa(x)
	}
	return sign + s
}

// ---------- commands ----------

func leadingLetters(s string) string {
	i := 0
	for i < len(s) && isLetter(s[i]) {
		i++
	}
	return s[:i]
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

// process handles one input line. It returns the text to print and whether
// anything should be printed.
func process(line string) (out string, show bool) {
	defer func() {
		if r := recover(); r != nil {
			out, show = "ERROR", true
		}
	}()
	s := strings.TrimSpace(line)
	word := leadingLetters(s)
	switch word {
	case "PREC":
		rest := strings.TrimSpace(s[len(word):])
		if !allDigits(rest) {
			fail()
		}
		n, err := strconv.Atoi(rest)
		if err != nil || n < 1 || n > maxPrec {
			fail()
		}
		precN = n
		return "", false
	case "ROUND":
		rest := strings.TrimSpace(s[len(word):])
		m, ok := modeNames[rest]
		if !ok {
			fail()
		}
		rmode = m
		return "", false
	case "LET":
		rest := strings.TrimLeft(s[len(word):], " \t")
		name := leadingLetters(rest)
		if name == "" {
			fail()
		}
		lower := strings.ToLower(name)
		if lower == "nan" || lower == "inf" {
			fail()
		}
		if _, isFunc := arity[name]; isFunc {
			fail()
		}
		v := evalExpr(rest[len(name):])
		vars[name] = v
		return "", false
	}
	return format(evalExpr(s)), true
}

func main() {
	in := bufio.NewScanner(os.Stdin)
	in.Buffer(make([]byte, 64*1024), 16*1024*1024)
	w := bufio.NewWriter(os.Stdout)
	defer w.Flush()
	for in.Scan() {
		res, show := process(in.Text())
		if show {
			w.WriteString(res)
			w.WriteByte('\n')
		}
	}
}
