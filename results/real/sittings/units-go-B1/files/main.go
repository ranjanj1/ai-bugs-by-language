package main

import (
	"bufio"
	"math"
	"math/big"
	"os"
	"strconv"
	"strings"
)

// ============================================================ dimensions

const nBase = 7

var baseNames = [nBase]string{"m", "kg", "s", "A", "K", "mol", "bit"}

// Dim holds the (rational) exponent of each base unit. Entries are never nil.
// Values are never mutated in place once they belong to a quantity.
type Dim [nBase]*big.Rat

func zeroDim() Dim {
	var d Dim
	for i := range d {
		d[i] = new(big.Rat)
	}
	return d
}

func baseDim(i int) Dim {
	d := zeroDim()
	d[i].SetInt64(1)
	return d
}

func dimMerge(a, b Dim, subtract bool) Dim {
	r := zeroDim()
	for i := range r {
		if subtract {
			r[i].Sub(a[i], b[i])
		} else {
			r[i].Add(a[i], b[i])
		}
	}
	return r
}

func dimScale(a Dim, s *big.Rat) Dim {
	r := zeroDim()
	for i := range r {
		r[i].Mul(a[i], s)
	}
	return r
}

func dimEqual(a, b Dim) bool {
	for i := range a {
		if a[i].Cmp(b[i]) != 0 {
			return false
		}
	}
	return true
}

func dimIsZero(a Dim) bool {
	for i := range a {
		if a[i].Sign() != 0 {
			return false
		}
	}
	return true
}

// dimString renders the non-zero exponents, e.g. "m^2 kg s^-2 m^(1/2)".
func dimString(d Dim) string {
	var parts []string
	for i, e := range d {
		if e.Sign() == 0 {
			continue
		}
		name := baseNames[i]
		if e.IsInt() {
			if e.Num().Cmp(big.NewInt(1)) == 0 {
				parts = append(parts, name)
			} else {
				parts = append(parts, name+"^"+e.Num().String())
			}
		} else {
			parts = append(parts, name+"^("+e.Num().String()+"/"+e.Denom().String()+")")
		}
	}
	return strings.Join(parts, " ")
}

func dimSuffix(d Dim) string {
	s := dimString(d)
	if s == "" {
		return ""
	}
	return " " + s
}

// ============================================================ quantities

// Q is an exact quantity: a rational value with a dimension.
type Q struct {
	v *big.Rat
	d Dim
}

const (
	errSyntax     = "SYNTAX"
	errName       = "NAME"
	errDimension  = "DIMENSION"
	errDivZero    = "DIVZERO"
	errDomain     = "DOMAIN"
	errIrrational = "IRRATIONAL"
	errUnits      = "UNITS"
)

// Registries.
var (
	units    = map[string]Q{}
	prefixes = map[string]*big.Rat{}
	vars     = map[string]Q{}
)

func init() {
	for i, n := range baseNames {
		units[n] = Q{v: big.NewRat(1, 1), d: baseDim(i)}
	}
}

func pow10(k int) *big.Int {
	return new(big.Int).Exp(big.NewInt(10), big.NewInt(int64(k)), nil)
}

// ratPow computes x^n exactly for a non-zero rational x.
func ratPow(x *big.Rat, n int64) *big.Rat {
	an := n
	if an < 0 {
		an = -an
	}
	e := big.NewInt(an)
	num := new(big.Int).Exp(new(big.Int).Abs(x.Num()), e, nil)
	den := new(big.Int).Exp(x.Denom(), e, nil)
	if x.Sign() < 0 && an%2 == 1 {
		num.Neg(num)
	}
	if n < 0 {
		num, den = den, num
		if den.Sign() < 0 {
			den.Neg(den)
			num.Neg(num)
		}
	}
	return new(big.Rat).SetFrac(num, den)
}

// intRoot returns the exact q-th root of n >= 0 and whether it is exact.
func intRoot(n *big.Int, q int64) (*big.Int, bool) {
	if n.Sign() == 0 {
		return new(big.Int), true
	}
	if n.Cmp(big.NewInt(1)) == 0 {
		return big.NewInt(1), true
	}
	bq := big.NewInt(q)
	qm1 := big.NewInt(q - 1)
	shift := (n.BitLen() + int(q) - 1) / int(q)
	x := new(big.Int).Lsh(big.NewInt(1), uint(shift)) // x >= floor root
	for {
		xp := new(big.Int).Exp(x, qm1, nil)
		t := new(big.Int).Quo(n, xp)
		t.Add(t, new(big.Int).Mul(qm1, x))
		y := t.Quo(t, bq)
		if y.Cmp(x) >= 0 {
			break
		}
		x = y
	}
	if new(big.Int).Exp(x, bq, nil).Cmp(n) == 0 {
		return x, true
	}
	return nil, false
}

var halfRat = big.NewRat(1, 2)

// powQ computes b^ex for an exponent that is a whole number or a fraction p/q
// (reduced, 2 <= q <= 9). It returns an error kind or "".
func powQ(b Q, ex *big.Rat) (Q, string) {
	if b.v.Sign() == 0 {
		if ex.Sign() < 0 {
			return Q{}, errDivZero
		}
		if ex.Sign() == 0 {
			return Q{v: big.NewRat(1, 1), d: zeroDim()}, ""
		}
		return Q{v: new(big.Rat), d: dimScale(b.d, ex)}, ""
	}
	if ex.IsInt() {
		return Q{v: ratPow(b.v, ex.Num().Int64()), d: dimScale(b.d, ex)}, ""
	}
	p := ex.Num().Int64()
	q := ex.Denom().Int64()
	r := ratPow(b.v, p)
	if r.Sign() < 0 && q%2 == 0 {
		return Q{}, errDomain
	}
	neg := r.Sign() < 0
	ra, ok1 := intRoot(new(big.Int).Abs(r.Num()), q)
	rb, ok2 := intRoot(new(big.Int).Set(r.Denom()), q)
	if !ok1 || !ok2 {
		return Q{}, errIrrational
	}
	v := new(big.Rat).SetFrac(ra, rb)
	if neg {
		v.Neg(v)
	}
	return Q{v: v, d: dimScale(b.d, ex)}, ""
}

// ============================================================ unit lookup

func lookupPrefixed(name string) (Q, bool) {
	for i := len(name) - 1; i >= 1; i-- {
		p, ok := prefixes[name[:i]]
		if !ok {
			continue
		}
		u, ok := units[name[i:]]
		if !ok {
			continue
		}
		return Q{v: new(big.Rat).Mul(p, u.v), d: u.d}, true
	}
	return Q{}, false
}

// resolveUnit implements the unit-name reading rules.
func resolveUnit(name string) (Q, bool) {
	if q, ok := units[name]; ok {
		return q, true
	}
	if q, ok := lookupPrefixed(name); ok {
		return q, true
	}
	if len(name) > 1 && name[len(name)-1] == 's' {
		n := name[:len(name)-1]
		if q, ok := units[n]; ok {
			return q, true
		}
		if q, ok := lookupPrefixed(n); ok {
			return q, true
		}
	}
	return Q{}, false
}

// ============================================================ tokens

type tokKind int

const (
	tkNum tokKind = iota
	tkWord
	tkVar
	tkSym
)

type token struct {
	kind tokKind
	text string
	num  *big.Rat
}

func isDigit(c byte) bool  { return c >= '0' && c <= '9' }
func isLetter(c byte) bool { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') }

// parseNumber converts a numeric literal (digits, optional .digits, optional
// e[sign]digits) to an exact rational.
func parseNumber(s string) (*big.Rat, bool) {
	mant, expPart := s, ""
	if k := strings.IndexByte(s, 'e'); k >= 0 {
		mant, expPart = s[:k], s[k+1:]
	}
	intPart, fracPart := mant, ""
	if k := strings.IndexByte(mant, '.'); k >= 0 {
		intPart, fracPart = mant[:k], mant[k+1:]
	}
	e := 0
	if expPart != "" {
		v, err := strconv.Atoi(expPart)
		if err != nil {
			return nil, false
		}
		e = v
	}
	m, ok := new(big.Int).SetString(intPart+fracPart, 10)
	if !ok {
		return nil, false
	}
	e -= len(fracPart)
	r := new(big.Rat).SetInt(m)
	if e > 0 {
		r.Mul(r, new(big.Rat).SetInt(pow10(e)))
	} else if e < 0 {
		r.Quo(r, new(big.Rat).SetInt(pow10(-e)))
	}
	return r, true
}

func tokenize(s string) ([]token, bool) {
	var toks []token
	i, n := 0, len(s)
	for i < n {
		c := s[i]
		switch {
		case c == ' ' || c == '\t':
			i++
		case isDigit(c):
			start := i
			for i < n && isDigit(s[i]) {
				i++
			}
			if i+1 < n && s[i] == '.' && isDigit(s[i+1]) {
				i++
				for i < n && isDigit(s[i]) {
					i++
				}
			}
			if i < n && s[i] == 'e' {
				j := i + 1
				if j < n && (s[j] == '+' || s[j] == '-') {
					j++
				}
				if j < n && isDigit(s[j]) {
					i = j
					for i < n && isDigit(s[i]) {
						i++
					}
				}
			}
			r, ok := parseNumber(s[start:i])
			if !ok {
				return nil, false
			}
			toks = append(toks, token{kind: tkNum, text: s[start:i], num: r})
		case isLetter(c):
			start := i
			for i < n && isLetter(s[i]) {
				i++
			}
			toks = append(toks, token{kind: tkWord, text: s[start:i]})
		case c == '$':
			start := i
			i++
			ls := i
			for i < n && isLetter(s[i]) {
				i++
			}
			if i == ls {
				return nil, false
			}
			toks = append(toks, token{kind: tkVar, text: s[start:i]})
		case strings.IndexByte("+-*/^()=,", c) >= 0:
			toks = append(toks, token{kind: tkSym, text: string(c)})
			i++
		default:
			return nil, false
		}
	}
	return toks, true
}

// ============================================================ parser

type synErr struct{}

func syntax() { panic(synErr{}) }

type nodeKind int

const (
	kNum nodeKind = iota
	kUnit
	kVar
	kNeg
	kPos
	kAdd
	kSub
	kMul
	kDiv
	kPow
	kSqrt
	kAbs
)

type Node struct {
	kind nodeKind
	name string
	num  *big.Rat // number literal value or power exponent
	l, r *Node
	q    Q // resolved value of a unit or variable
}

type parser struct {
	toks []token
	pos  int
}

func reserved(s string) bool { return s == "per" || s == "IN" }

func (p *parser) done() bool { return p.pos >= len(p.toks) }

func (p *parser) isSym(s string) bool {
	return !p.done() && p.toks[p.pos].kind == tkSym && p.toks[p.pos].text == s
}

func (p *parser) isWord(s string) bool {
	return !p.done() && p.toks[p.pos].kind == tkWord && p.toks[p.pos].text == s
}

func (p *parser) expectSym(s string) {
	if !p.isSym(s) {
		syntax()
	}
	p.pos++
}

func (p *parser) takeWord() string {
	if p.done() || p.toks[p.pos].kind != tkWord || reserved(p.toks[p.pos].text) {
		syntax()
	}
	s := p.toks[p.pos].text
	p.pos++
	return s
}

func (p *parser) parseAll() *Node {
	n := p.parseSum()
	if !p.done() {
		syntax()
	}
	return n
}

func (p *parser) parseSum() *Node {
	n := p.parseProduct()
	for {
		switch {
		case p.isSym("+"):
			p.pos++
			rhs := p.parseProduct()
			n = &Node{kind: kAdd, l: n, r: rhs}
		case p.isSym("-"):
			p.pos++
			rhs := p.parseProduct()
			n = &Node{kind: kSub, l: n, r: rhs}
		default:
			return n
		}
	}
}

func (p *parser) parseProduct() *Node {
	n := p.parseFactor()
	for {
		switch {
		case p.isSym("*"):
			p.pos++
			rhs := p.parseFactor()
			n = &Node{kind: kMul, l: n, r: rhs}
		case p.isSym("/") || p.isWord("per"):
			p.pos++
			rhs := p.parseFactor()
			n = &Node{kind: kDiv, l: n, r: rhs}
		default:
			return n
		}
	}
}

func (p *parser) parseFactor() *Node {
	if p.isSym("-") {
		p.pos++
		return &Node{kind: kNeg, l: p.parseFactor()}
	}
	if p.isSym("+") {
		p.pos++
		return &Node{kind: kPos, l: p.parseFactor()}
	}
	return p.parseJuxta()
}

// startsPower reports whether the next token can begin a further juxtaposed
// power. A number can never do so (it may only stand first).
func (p *parser) startsPower() bool {
	if p.done() {
		return false
	}
	t := p.toks[p.pos]
	switch t.kind {
	case tkVar:
		return true
	case tkSym:
		return t.text == "("
	case tkWord:
		return !reserved(t.text)
	}
	return false
}

func (p *parser) parseJuxta() *Node {
	n := p.parsePower()
	for p.startsPower() {
		rhs := p.parsePower()
		n = &Node{kind: kMul, l: n, r: rhs}
	}
	return n
}

func (p *parser) parsePower() *Node {
	a := p.parseAtom()
	if p.isSym("^") {
		p.pos++
		ex := p.parseExponent()
		return &Node{kind: kPow, l: a, num: ex}
	}
	return a
}

func (p *parser) wholeNumber() *big.Int {
	if p.done() || p.toks[p.pos].kind != tkNum || !p.toks[p.pos].num.IsInt() {
		syntax()
	}
	v := new(big.Int).Set(p.toks[p.pos].num.Num())
	p.pos++
	return v
}

var (
	ratSixty      = big.NewRat(60, 1)
	ratMinusSixty = big.NewRat(-60, 1)
)

func (p *parser) parseExponent() *big.Rat {
	var ex *big.Rat
	if p.isSym("(") {
		p.pos++
		neg := false
		if p.isSym("-") {
			neg = true
			p.pos++
		}
		num := p.wholeNumber()
		p.expectSym("/")
		den := p.wholeNumber()
		p.expectSym(")")
		if neg {
			num.Neg(num)
		}
		if den.Sign() == 0 {
			syntax()
		}
		ex = new(big.Rat).SetFrac(num, den)
		if !ex.IsInt() && ex.Denom().Cmp(big.NewInt(9)) > 0 {
			syntax()
		}
	} else {
		neg := false
		if p.isSym("-") {
			neg = true
			p.pos++
		}
		v := p.wholeNumber()
		if neg {
			v.Neg(v)
		}
		ex = new(big.Rat).SetInt(v)
	}
	if ex.Cmp(ratSixty) > 0 || ex.Cmp(ratMinusSixty) < 0 {
		syntax()
	}
	return ex
}

func (p *parser) parseAtom() *Node {
	if p.done() {
		syntax()
	}
	t := p.toks[p.pos]
	switch t.kind {
	case tkNum:
		p.pos++
		return &Node{kind: kNum, num: t.num}
	case tkVar:
		p.pos++
		return &Node{kind: kVar, name: t.text}
	case tkSym:
		if t.text != "(" {
			syntax()
		}
		p.pos++
		n := p.parseSum()
		p.expectSym(")")
		return n
	case tkWord:
		if reserved(t.text) {
			syntax()
		}
		if (t.text == "sqrt" || t.text == "abs") && p.pos+1 < len(p.toks) &&
			p.toks[p.pos+1].kind == tkSym && p.toks[p.pos+1].text == "(" {
			p.pos += 2
			n := p.parseSum()
			p.expectSym(")")
			kind := kAbs
			if t.text == "sqrt" {
				kind = kSqrt
			}
			return &Node{kind: kind, l: n}
		}
		p.pos++
		return &Node{kind: kUnit, name: t.text}
	}
	syntax()
	return nil
}

// ============================================================ evaluation

// resolveNames checks that every unit and variable in the tree exists.
func resolveNames(n *Node) bool {
	if n == nil {
		return true
	}
	switch n.kind {
	case kUnit:
		q, ok := resolveUnit(n.name)
		if !ok {
			return false
		}
		n.q = q
	case kVar:
		q, ok := vars[n.name]
		if !ok {
			return false
		}
		n.q = q
	}
	return resolveNames(n.l) && resolveNames(n.r)
}

// eval evaluates left operand, right operand, then the operation; the first
// error encountered in that order is returned as an error kind.
func eval(n *Node) (Q, string) {
	switch n.kind {
	case kNum:
		return Q{v: n.num, d: zeroDim()}, ""
	case kUnit, kVar:
		return n.q, ""
	case kNeg:
		x, e := eval(n.l)
		if e != "" {
			return Q{}, e
		}
		return Q{v: new(big.Rat).Neg(x.v), d: x.d}, ""
	case kPos:
		return eval(n.l)
	case kSqrt:
		x, e := eval(n.l)
		if e != "" {
			return Q{}, e
		}
		return powQ(x, halfRat)
	case kAbs:
		x, e := eval(n.l)
		if e != "" {
			return Q{}, e
		}
		return Q{v: new(big.Rat).Abs(x.v), d: x.d}, ""
	case kPow:
		x, e := eval(n.l)
		if e != "" {
			return Q{}, e
		}
		return powQ(x, n.num)
	}

	// binary operations
	a, e := eval(n.l)
	if e != "" {
		return Q{}, e
	}
	b, e := eval(n.r)
	if e != "" {
		return Q{}, e
	}
	switch n.kind {
	case kAdd, kSub:
		if !dimEqual(a.d, b.d) {
			return Q{}, errDimension
		}
		v := new(big.Rat)
		if n.kind == kAdd {
			v.Add(a.v, b.v)
		} else {
			v.Sub(a.v, b.v)
		}
		return Q{v: v, d: a.d}, ""
	case kMul:
		return Q{v: new(big.Rat).Mul(a.v, b.v), d: dimMerge(a.d, b.d, false)}, ""
	case kDiv:
		if b.v.Sign() == 0 {
			return Q{}, errDivZero
		}
		return Q{v: new(big.Rat).Quo(a.v, b.v), d: dimMerge(a.d, b.d, true)}, ""
	}
	return Q{}, errSyntax
}

// ============================================================ formatting

func cmpPow10(a *big.Rat, k int) int {
	num, den := a.Num(), a.Denom()
	if k >= 0 {
		return num.Cmp(new(big.Int).Mul(den, pow10(k)))
	}
	return new(big.Int).Mul(num, pow10(-k)).Cmp(den)
}

// roundSig rounds a > 0 to 12 significant digits (half to even). It returns
// N with 12 digits (10^11 <= N < 10^12) and the decimal exponent e such that
// the value is N * 10^(e-11).
func roundSig(a *big.Rat) (*big.Int, int) {
	bl := a.Num().BitLen() - a.Denom().BitLen()
	e := int(math.Floor(float64(bl) * math.Log10(2)))
	for cmpPow10(a, e) < 0 {
		e--
	}
	for cmpPow10(a, e+1) >= 0 {
		e++
	}
	k := 11 - e
	num := new(big.Int).Set(a.Num())
	den := new(big.Int).Set(a.Denom())
	if k >= 0 {
		num.Mul(num, pow10(k))
	} else {
		den.Mul(den, pow10(-k))
	}
	q, r := new(big.Int).QuoRem(num, den, new(big.Int))
	r.Lsh(r, 1)
	c := r.Cmp(den)
	if c > 0 || (c == 0 && q.Bit(0) == 1) {
		q.Add(q, big.NewInt(1))
	}
	if q.Cmp(pow10(12)) == 0 {
		q = pow10(11)
		e++
	}
	return q, e
}

// roundSigRat returns x (>= 0) rounded to 12 significant digits as an exact rational.
func roundSigRat(x *big.Rat) *big.Rat {
	if x.Sign() == 0 {
		return new(big.Rat)
	}
	N, e := roundSig(x)
	k := e - 11
	if k >= 0 {
		return new(big.Rat).SetInt(new(big.Int).Mul(N, pow10(k)))
	}
	return new(big.Rat).SetFrac(N, pow10(-k))
}

// formatNum prints a number rounded to 12 significant digits.
func formatNum(x *big.Rat) string {
	if x.Sign() == 0 {
		return "0"
	}
	neg := x.Sign() < 0
	a := new(big.Rat).Abs(x)
	N, e := roundSig(a)
	sig := strings.TrimRight(N.String(), "0")
	var s string
	switch {
	case e < -6 || e > 14:
		s = sig[:1]
		if len(sig) > 1 {
			s += "." + sig[1:]
		}
		s += "e" + strconv.Itoa(e)
	case e >= 0:
		if len(sig) <= e+1 {
			s = sig + strings.Repeat("0", e+1-len(sig))
		} else {
			s = sig[:e+1] + "." + sig[e+1:]
		}
	default:
		s = "0." + strings.Repeat("0", -e-1) + sig
	}
	if neg {
		s = "-" + s
	}
	return s
}

// plainDecimal prints a non-negative rational with a finite decimal expansion
// in plain notation, without trailing zeros.
func plainDecimal(r *big.Rat) string {
	if r.Sign() == 0 {
		return "0"
	}
	if r.IsInt() {
		return r.Num().String()
	}
	d := new(big.Int).Set(r.Denom())
	two, five, one := big.NewInt(2), big.NewInt(5), big.NewInt(1)
	c2, c5 := 0, 0
	for {
		q, m := new(big.Int).QuoRem(d, two, new(big.Int))
		if m.Sign() != 0 {
			break
		}
		d = q
		c2++
	}
	for {
		q, m := new(big.Int).QuoRem(d, five, new(big.Int))
		if m.Sign() != 0 {
			break
		}
		d = q
		c5++
	}
	if d.Cmp(one) != 0 {
		return formatNum(r)
	}
	k := c2
	if c5 > k {
		k = c5
	}
	M := new(big.Int).Mul(r.Num(), pow10(k))
	M.Quo(M, r.Denom())
	s := M.String()
	if len(s) <= k {
		s = strings.Repeat("0", k-len(s)+1) + s
	}
	ip := s[:len(s)-k]
	fp := strings.TrimRight(s[len(s)-k:], "0")
	if fp == "" {
		return ip
	}
	return ip + "." + fp
}

// formatList prints |v| split into whole parts of the given units, the last
// part being the (rounded) remainder.
func formatList(v Q, names []string, us []Q) (string, string) {
	if !dimEqual(v.d, us[0].d) {
		return "", errDimension
	}
	n := len(us)
	for i := 1; i < n; i++ {
		if !dimEqual(us[i].d, us[0].d) {
			return "", errUnits
		}
	}
	for i := 0; i+1 < n; i++ {
		if us[i+1].v.Sign() == 0 {
			return "", errUnits
		}
		r := new(big.Rat).Quo(us[i].v, us[i+1].v)
		if r.Sign() <= 0 || !r.IsInt() {
			return "", errUnits
		}
	}
	last := us[n-1]
	rem := new(big.Rat)
	if v.v.Sign() != 0 {
		total := new(big.Rat).Quo(new(big.Rat).Abs(v.v), last.v)
		rem = roundSigRat(total)
	}
	var parts []string
	for i := 0; i+1 < n; i++ {
		mi := new(big.Int).Set(new(big.Rat).Quo(us[i].v, last.v).Num())
		den := new(big.Int).Mul(rem.Denom(), mi)
		whole := new(big.Int).Quo(rem.Num(), den)
		sub := new(big.Rat).SetInt(new(big.Int).Mul(whole, mi))
		rem = new(big.Rat).Sub(rem, sub)
		if whole.Sign() != 0 {
			parts = append(parts, whole.String()+" "+names[i])
		}
	}
	parts = append(parts, plainDecimal(rem)+" "+names[n-1])
	out := strings.Join(parts, " ")
	if v.v.Sign() < 0 {
		out = "-" + out
	}
	return out, ""
}

// ============================================================ commands

func fail(kind string) (string, bool) { return "ERROR " + kind, true }

// processLine handles one command. show is false when nothing is printed.
func processLine(line string) (out string, show bool) {
	defer func() {
		if r := recover(); r != nil {
			if _, ok := r.(synErr); !ok {
				panic(r)
			}
			out, show = "ERROR "+errSyntax, true
		}
	}()

	toks, ok := tokenize(line)
	if !ok {
		syntax()
	}
	if len(toks) == 0 {
		return "", false
	}
	if toks[0].kind != tkWord {
		syntax()
	}
	p := &parser{toks: toks, pos: 1}

	switch toks[0].text {
	case "UNIT":
		name := p.takeWord()
		if len(name) > 12 {
			syntax()
		}
		p.expectSym("=")
		node := p.parseAll()
		if _, exists := units[name]; exists {
			return fail(errName)
		}
		if !resolveNames(node) {
			return fail(errName)
		}
		q, e := eval(node)
		if e != "" {
			return fail(e)
		}
		units[name] = q
		return "", false

	case "PREFIX":
		name := p.takeWord()
		p.expectSym("=")
		node := p.parseAll()
		if _, exists := prefixes[name]; exists {
			return fail(errName)
		}
		if !resolveNames(node) {
			return fail(errName)
		}
		q, e := eval(node)
		if e != "" {
			return fail(e)
		}
		if !dimIsZero(q.d) {
			return fail(errDimension)
		}
		if q.v.Sign() == 0 {
			return fail(errDivZero)
		}
		prefixes[name] = q.v
		return "", false

	case "LET":
		if len(toks) < 2 || toks[1].kind != tkVar {
			syntax()
		}
		name := toks[1].text
		p.pos = 2
		p.expectSym("=")
		node := p.parseAll()
		if !resolveNames(node) {
			return fail(errName)
		}
		q, e := eval(node)
		if e != "" {
			return fail(e)
		}
		vars[name] = q
		return "", false

	case "SHOW":
		node := p.parseSum()
		var names []string
		if p.isWord("IN") {
			p.pos++
			for {
				names = append(names, p.takeWord())
				if p.isSym(",") {
					p.pos++
					continue
				}
				break
			}
		}
		if !p.done() {
			syntax()
		}
		if !resolveNames(node) {
			return fail(errName)
		}
		us := make([]Q, len(names))
		for i, nm := range names {
			q, ok := resolveUnit(nm)
			if !ok {
				return fail(errName)
			}
			us[i] = q
		}
		v, e := eval(node)
		if e != "" {
			return fail(e)
		}
		switch len(names) {
		case 0:
			return formatNum(v.v) + dimSuffix(v.d), true
		case 1:
			if !dimEqual(v.d, us[0].d) {
				return fail(errDimension)
			}
			if us[0].v.Sign() == 0 {
				return fail(errDivZero)
			}
			val := new(big.Rat).Quo(v.v, us[0].v)
			return formatNum(val) + " " + names[0], true
		}
		s, e2 := formatList(v, names, us)
		if e2 != "" {
			return fail(e2)
		}
		return s, true
	}
	syntax()
	return "", false
}

func main() {
	scanner := bufio.NewScanner(os.Stdin)
	scanner.Buffer(make([]byte, 1<<20), 1<<30)
	w := bufio.NewWriterSize(os.Stdout, 1<<20)
	defer w.Flush()
	for scanner.Scan() {
		line := strings.TrimRight(scanner.Text(), "\r")
		if out, show := processLine(line); show {
			w.WriteString(out)
			w.WriteByte('\n')
		}
	}
}
