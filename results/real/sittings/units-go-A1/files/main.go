package main

import (
	"bufio"
	"fmt"
	"math/big"
	"os"
	"strconv"
	"strings"
)

// ===================== errors =====================

// fail is raised (via panic) for the first error found; processLine turns it
// into an "ERROR kind" line.
type fail struct {
	kind string
}

func throw(kind string) {
	panic(fail{kind: kind})
}

// ===================== dimensions and quantities =====================

var baseNames = []string{"m", "kg", "s", "A", "K", "mol", "bit"}

// Dim holds the (rational) exponent of each base unit. Entries are never nil
// and are never modified in place.
type Dim [7]*big.Rat

func zeroDim() Dim {
	var d Dim
	for i := range d {
		d[i] = new(big.Rat)
	}
	return d
}

func dimAdd(a, b Dim) Dim {
	var d Dim
	for i := range d {
		d[i] = new(big.Rat).Add(a[i], b[i])
	}
	return d
}

func dimScale(a Dim, f *big.Rat) Dim {
	var d Dim
	for i := range d {
		d[i] = new(big.Rat).Mul(a[i], f)
	}
	return d
}

func dimNeg(a Dim) Dim {
	return dimScale(a, big.NewRat(-1, 1))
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

// Q is a quantity: exact value (in base units) with a dimension.
type Q struct {
	v *big.Rat
	d Dim
}

func numQ(r *big.Rat) Q {
	return Q{v: r, d: zeroDim()}
}

func baseQ(i int) Q {
	d := zeroDim()
	d[i] = big.NewRat(1, 1)
	return Q{v: big.NewRat(1, 1), d: d}
}

func qMul(a, b Q) Q {
	return Q{v: new(big.Rat).Mul(a.v, b.v), d: dimAdd(a.d, b.d)}
}

func qDiv(a, b Q) Q {
	if b.v.Sign() == 0 {
		throw("DIVZERO")
	}
	return Q{v: new(big.Rat).Quo(a.v, b.v), d: dimAdd(a.d, dimNeg(b.d))}
}

func qAddSub(a, b Q, sub bool) Q {
	if !dimEqual(a.d, b.d) {
		throw("DIMENSION")
	}
	var v *big.Rat
	if sub {
		v = new(big.Rat).Sub(a.v, b.v)
	} else {
		v = new(big.Rat).Add(a.v, b.v)
	}
	return Q{v: v, d: a.d}
}

// ===================== integer and rational helpers =====================

func pow10Int(k int) *big.Int {
	return new(big.Int).Exp(big.NewInt(10), big.NewInt(int64(k)), nil)
}

func absInt(x int) int {
	if x < 0 {
		return -x
	}
	return x
}

// powInt returns r^p for an integer p (|p| <= 60). r must be non-zero if p < 0.
func powInt(r *big.Rat, p int64) *big.Rat {
	ap := p
	if ap < 0 {
		ap = -ap
	}
	n := new(big.Int).Exp(new(big.Int).Abs(r.Num()), big.NewInt(ap), nil)
	d := new(big.Int).Exp(new(big.Int).Set(r.Denom()), big.NewInt(ap), nil)
	if r.Sign() < 0 && ap%2 == 1 {
		n.Neg(n)
	}
	if p < 0 {
		n, d = d, n
	}
	return new(big.Rat).SetFrac(n, d)
}

// intRoot returns floor(n^(1/q)) and whether it is exact. n >= 0, q >= 2.
func intRoot(n *big.Int, q int64) (*big.Int, bool) {
	if n.Sign() == 0 {
		return new(big.Int), true
	}
	bl := int64(n.BitLen())
	e := (bl + q - 1) / q
	x := new(big.Int).Lsh(big.NewInt(1), uint(e))
	qb := big.NewInt(q)
	qm1 := big.NewInt(q - 1)
	for {
		xp := new(big.Int).Exp(x, qm1, nil)
		t := new(big.Int).Quo(n, xp)
		t.Add(t, new(big.Int).Mul(qm1, x))
		y := new(big.Int).Quo(t, qb)
		if y.Cmp(x) >= 0 {
			break
		}
		x = y
	}
	chk := new(big.Int).Exp(x, qb, nil)
	return x, chk.Cmp(n) == 0
}

// ratRoot returns the exact q-th root of r >= 0 if it exists.
func ratRoot(r *big.Rat, q int64) (*big.Rat, bool) {
	rn, ok1 := intRoot(r.Num(), q)
	rd, ok2 := intRoot(r.Denom(), q)
	if !ok1 || !ok2 {
		return nil, false
	}
	return new(big.Rat).SetFrac(rn, rd), true
}

// qPow computes a^e for an exponent e that is a whole number or p/q (2 <= q <= 9).
func qPow(a Q, e *big.Rat) Q {
	if e.Sign() == 0 {
		return numQ(big.NewRat(1, 1))
	}
	if a.v.Sign() == 0 && e.Sign() < 0 {
		throw("DIVZERO")
	}
	var v *big.Rat
	if e.IsInt() {
		v = powInt(a.v, e.Num().Int64())
	} else {
		q := e.Denom().Int64()
		if a.v.Sign() < 0 && q%2 == 0 {
			throw("DOMAIN")
		}
		root, ok := ratRoot(new(big.Rat).Abs(a.v), q)
		if !ok {
			throw("IRRATIONAL")
		}
		if a.v.Sign() < 0 {
			root.Neg(root)
		}
		v = powInt(root, e.Num().Int64())
	}
	return Q{v: v, d: dimScale(a.d, e)}
}

// ===================== number formatting =====================

func geq10(num, den *big.Int, e int) bool {
	if e >= 0 {
		return num.Cmp(new(big.Int).Mul(den, pow10Int(e))) >= 0
	}
	return new(big.Int).Mul(num, pow10Int(-e)).Cmp(den) >= 0
}

// sigDigits rounds x > 0 to 12 significant digits (half to even). It returns
// the 12 digits and the decimal exponent of the first digit.
func sigDigits(x *big.Rat) (string, int) {
	num := new(big.Int).Set(x.Num())
	den := new(big.Int).Set(x.Denom())
	e := len(num.String()) - len(den.String())
	for !geq10(num, den, e) {
		e--
	}
	for geq10(num, den, e+1) {
		e++
	}
	// y = x * 10^(11-e) lies in [10^11, 10^12)
	s := 11 - e
	yn := new(big.Int)
	yd := new(big.Int)
	if s >= 0 {
		yn.Mul(num, pow10Int(s))
		yd.Set(den)
	} else {
		yn.Set(num)
		yd.Mul(den, pow10Int(-s))
	}
	q := new(big.Int)
	rem := new(big.Int)
	q.QuoRem(yn, yd, rem)
	c := new(big.Int).Lsh(rem, 1).Cmp(yd)
	if c > 0 || (c == 0 && q.Bit(0) == 1) {
		q.Add(q, big.NewInt(1))
	}
	if q.Cmp(pow10Int(12)) >= 0 {
		q.Set(pow10Int(11))
		e++
	}
	return q.String(), e
}

// roundSig returns x rounded to 12 significant digits as an exact rational.
func roundSig(x *big.Rat) *big.Rat {
	if x.Sign() == 0 {
		return new(big.Rat)
	}
	ds, e := sigDigits(x)
	n, _ := new(big.Int).SetString(ds, 10)
	r := new(big.Rat).SetInt(n)
	p := new(big.Rat).SetInt(pow10Int(absInt(e - 11)))
	if e-11 >= 0 {
		return r.Mul(r, p)
	}
	return r.Quo(r, p)
}

// formatNumber prints x rounded to 12 significant digits.
func formatNumber(x *big.Rat) string {
	if x.Sign() == 0 {
		return "0"
	}
	a := new(big.Rat).Abs(x)
	ds, e := sigDigits(a)
	d := strings.TrimRight(ds, "0")
	var s string
	switch {
	case e < -6 || e > 14:
		s = d[:1]
		if len(d) > 1 {
			s += "." + d[1:]
		}
		s += fmt.Sprintf("e%d", e)
	case e >= 0:
		il := e + 1
		if len(d) <= il {
			s = d + strings.Repeat("0", il-len(d))
		} else {
			s = d[:il] + "." + d[il:]
		}
	default:
		s = "0." + strings.Repeat("0", -e-1) + d
	}
	if x.Sign() < 0 {
		s = "-" + s
	}
	return s
}

// plainDecimal prints an exact finite decimal in plain notation, without
// trailing zeros.
func plainDecimal(x *big.Rat) string {
	if x.Sign() == 0 {
		return "0"
	}
	a := new(big.Rat).Abs(x)
	// den = 2^twos * 5^fives * rest (rest is 1 for decimal values)
	den := new(big.Int).Set(a.Denom())
	twos := int(den.TrailingZeroBits())
	den.Rsh(den, uint(twos))
	fives := 0
	five := big.NewInt(5)
	for {
		q := new(big.Int)
		r := new(big.Int)
		q.QuoRem(den, five, r)
		if r.Sign() != 0 {
			break
		}
		den.Set(q)
		fives++
	}
	k := twos
	if fives > k {
		k = fives
	}
	m := new(big.Int).Mul(a.Num(), pow10Int(k))
	m.Quo(m, a.Denom())
	ms := m.String()
	if len(ms) <= k {
		ms = strings.Repeat("0", k+1-len(ms)) + ms
	}
	ip := ms[:len(ms)-k]
	fp := ""
	if k > 0 {
		fp = strings.TrimRight(ms[len(ms)-k:], "0")
	}
	s := ip
	if fp != "" {
		s += "." + fp
	}
	if x.Sign() < 0 {
		s = "-" + s
	}
	return s
}

// dimString prints the base units with their exponents.
func dimString(d Dim) string {
	var sb strings.Builder
	for i, e := range d {
		if e.Sign() == 0 {
			continue
		}
		sb.WriteString(" ")
		sb.WriteString(baseNames[i])
		if e.Cmp(big.NewRat(1, 1)) != 0 {
			sb.WriteString("^")
			if e.IsInt() {
				sb.WriteString(e.Num().String())
			} else {
				sb.WriteString(fmt.Sprintf("(%s/%s)", e.Num().String(), e.Denom().String()))
			}
		}
	}
	return sb.String()
}

// ===================== definitions and name resolution =====================

var (
	definedUnits    = map[string]Q{}
	definedPrefixes = map[string]*big.Rat{}
	variables       = map[string]Q{}
)

func baseIndex(name string) int {
	for i, b := range baseNames {
		if b == name {
			return i
		}
	}
	return -1
}

// exactUnit finds a base unit or defined unit with exactly this name.
func exactUnit(name string) (Q, bool) {
	if i := baseIndex(name); i >= 0 {
		return baseQ(i), true
	}
	if q, ok := definedUnits[name]; ok {
		return q, true
	}
	return Q{}, false
}

// resolveOnce: exact unit, otherwise prefix + unit (longest prefix first).
func resolveOnce(name string) (Q, bool) {
	if q, ok := exactUnit(name); ok {
		return q, true
	}
	for i := len(name) - 1; i >= 1; i-- {
		pv, ok := definedPrefixes[name[:i]]
		if !ok {
			continue
		}
		if u, ok2 := exactUnit(name[i:]); ok2 {
			return Q{v: new(big.Rat).Mul(pv, u.v), d: u.d}, true
		}
	}
	return Q{}, false
}

// resolveUnit applies the full unit-name reading, including dropping one
// trailing "s" when the plain reading fails.
func resolveUnit(name string) (Q, bool) {
	if q, ok := resolveOnce(name); ok {
		return q, true
	}
	if len(name) > 1 && strings.HasSuffix(name, "s") {
		return resolveOnce(name[:len(name)-1])
	}
	return Q{}, false
}

// ===================== lexer =====================

type tokKind int

const (
	tEOF tokKind = iota
	tNum
	tWord
	tVar
	tOp
)

type token struct {
	kind tokKind
	text string
	num  *big.Rat
}

func isDigit(c byte) bool {
	return c >= '0' && c <= '9'
}

func isLetter(c byte) bool {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
}

// parseNum converts a numeric literal (digits, optional .digits, optional
// e[+-]digits) to an exact rational, without using base-prefix parsing.
func parseNum(text string) *big.Rat {
	mant := text
	exp := 0
	if k := strings.IndexByte(text, 'e'); k >= 0 {
		mant = text[:k]
		ev, err := strconv.Atoi(text[k+1:])
		if err != nil {
			throw("SYNTAX")
		}
		exp = ev
	}
	digits := mant
	frac := 0
	if k := strings.IndexByte(mant, '.'); k >= 0 {
		digits = mant[:k] + mant[k+1:]
		frac = len(mant) - k - 1
	}
	n, ok := new(big.Int).SetString(digits, 10)
	if !ok {
		throw("SYNTAX")
	}
	e10 := exp - frac
	r := new(big.Rat).SetInt(n)
	p := new(big.Rat).SetInt(pow10Int(absInt(e10)))
	if e10 >= 0 {
		return r.Mul(r, p)
	}
	return r.Quo(r, p)
}

func lex(s string) []token {
	var toks []token
	n := len(s)
	i := 0
	for i < n {
		c := s[i]
		switch {
		case c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v':
			i++
		case isDigit(c):
			j := i
			for j < n && isDigit(s[j]) {
				j++
			}
			if j+1 < n && s[j] == '.' && isDigit(s[j+1]) {
				j++
				for j < n && isDigit(s[j]) {
					j++
				}
			}
			if j < n && s[j] == 'e' {
				k := j + 1
				if k+1 < n && (s[k] == '+' || s[k] == '-') && isDigit(s[k+1]) {
					k++
				}
				if k < n && isDigit(s[k]) {
					for k < n && isDigit(s[k]) {
						k++
					}
					j = k
				}
			}
			text := s[i:j]
			toks = append(toks, token{kind: tNum, text: text, num: parseNum(text)})
			i = j
		case isLetter(c):
			j := i
			for j < n && isLetter(s[j]) {
				j++
			}
			toks = append(toks, token{kind: tWord, text: s[i:j]})
			i = j
		case c == '$':
			j := i + 1
			for j < n && isLetter(s[j]) {
				j++
			}
			if j == i+1 {
				throw("SYNTAX")
			}
			toks = append(toks, token{kind: tVar, text: s[i:j]})
			i = j
		case strings.IndexByte("+-*/^(),=", c) >= 0:
			toks = append(toks, token{kind: tOp, text: string(rune(c))})
			i++
		default:
			throw("SYNTAX")
		}
	}
	toks = append(toks, token{kind: tEOF})
	return toks
}

// ===================== parser =====================

const (
	nNum = iota
	nUnit
	nVar
	nNeg
	nAdd
	nSub
	nMul
	nDiv
	nPow
	nAbs
)

// Node is an expression tree node. For nUnit and nVar, val is filled in by
// checkNames (the NAME phase) before anything is evaluated.
type Node struct {
	kind int
	name string
	val  Q
	exp  *big.Rat
	l    *Node
	r    *Node
}

type parser struct {
	toks []token
	pos  int
}

func (p *parser) cur() token {
	return p.toks[p.pos]
}

func (p *parser) isOp(s string) bool {
	t := p.toks[p.pos]
	return t.kind == tOp && t.text == s
}

func (p *parser) isWord(s string) bool {
	t := p.toks[p.pos]
	return t.kind == tWord && t.text == s
}

func (p *parser) expectOp(s string) {
	if !p.isOp(s) {
		throw("SYNTAX")
	}
	p.pos++
}

func (p *parser) expectEOF() {
	if p.cur().kind != tEOF {
		throw("SYNTAX")
	}
}

// sum: product { (+|-) product }
func (p *parser) parseSum() *Node {
	left := p.parseProduct()
	for {
		if p.isOp("+") {
			p.pos++
			right := p.parseProduct()
			left = &Node{kind: nAdd, l: left, r: right}
		} else if p.isOp("-") {
			p.pos++
			right := p.parseProduct()
			left = &Node{kind: nSub, l: left, r: right}
		} else {
			return left
		}
	}
}

// product: factor { (* | / | per) factor }, left to right
func (p *parser) parseProduct() *Node {
	left := p.parseFactor()
	for {
		if p.isOp("*") {
			p.pos++
			right := p.parseFactor()
			left = &Node{kind: nMul, l: left, r: right}
		} else if p.isOp("/") || p.isWord("per") {
			p.pos++
			right := p.parseFactor()
			left = &Node{kind: nDiv, l: left, r: right}
		} else {
			return left
		}
	}
}

// factor: sign factor | juxta
func (p *parser) parseFactor() *Node {
	if p.isOp("-") {
		p.pos++
		return &Node{kind: nNeg, l: p.parseFactor()}
	}
	if p.isOp("+") {
		p.pos++
		return p.parseFactor()
	}
	return p.parseJuxta()
}

// startsAtom reports whether the current token can begin a power in a juxta.
func (p *parser) startsAtom() bool {
	t := p.cur()
	switch t.kind {
	case tNum, tVar:
		return true
	case tWord:
		return t.text != "per" && t.text != "IN"
	case tOp:
		return t.text == "("
	}
	return false
}

// juxta: power { power }, multiplied; a number may only stand first.
func (p *parser) parseJuxta() *Node {
	left := p.parsePower()
	for p.startsAtom() {
		if p.cur().kind == tNum {
			throw("SYNTAX")
		}
		right := p.parsePower()
		left = &Node{kind: nMul, l: left, r: right}
	}
	return left
}

// power: atom [ ^ exponent ]
func (p *parser) parsePower() *Node {
	base := p.parseAtom()
	if p.isOp("^") {
		p.pos++
		e := p.parseExponent()
		return &Node{kind: nPow, l: base, exp: e}
	}
	return base
}

// checkExponent enforces the exponent range and fraction denominators.
func checkExponent(e *big.Rat) {
	if !e.IsInt() {
		d := e.Denom()
		if !d.IsInt64() || d.Int64() < 2 || d.Int64() > 9 {
			throw("SYNTAX")
		}
	}
	if new(big.Rat).Abs(e).Cmp(big.NewRat(60, 1)) > 0 {
		throw("SYNTAX")
	}
}

// exponent: whole number with optional -, or (p/q) with optional - on p.
func (p *parser) parseExponent() *big.Rat {
	t := p.cur()
	if t.kind == tOp && t.text == "-" {
		p.pos++
		n := p.cur()
		if n.kind != tNum || !n.num.IsInt() {
			throw("SYNTAX")
		}
		p.pos++
		e := new(big.Rat).Neg(n.num)
		checkExponent(e)
		return e
	}
	if t.kind == tNum {
		if !t.num.IsInt() {
			throw("SYNTAX")
		}
		p.pos++
		e := new(big.Rat).Set(t.num)
		checkExponent(e)
		return e
	}
	if t.kind == tOp && t.text == "(" {
		p.pos++
		fneg := false
		if p.isOp("-") {
			p.pos++
			fneg = true
		}
		pn := p.cur()
		if pn.kind != tNum || !pn.num.IsInt() {
			throw("SYNTAX")
		}
		p.pos++
		p.expectOp("/")
		qn := p.cur()
		if qn.kind != tNum || !qn.num.IsInt() || qn.num.Sign() <= 0 {
			throw("SYNTAX")
		}
		p.pos++
		p.expectOp(")")
		e := new(big.Rat).Quo(pn.num, qn.num)
		if fneg {
			e.Neg(e)
		}
		checkExponent(e)
		return e
	}
	throw("SYNTAX")
	return nil
}

// atom: number | unit | $variable | ( sum ) | sqrt( sum ) | abs( sum )
func (p *parser) parseAtom() *Node {
	t := p.cur()
	switch t.kind {
	case tNum:
		p.pos++
		return &Node{kind: nNum, val: numQ(t.num)}
	case tVar:
		p.pos++
		return &Node{kind: nVar, name: t.text}
	case tWord:
		if t.text == "per" || t.text == "IN" {
			throw("SYNTAX")
		}
		p.pos++
		if (t.text == "sqrt" || t.text == "abs") && p.isOp("(") {
			p.pos++
			inner := p.parseSum()
			p.expectOp(")")
			if t.text == "abs" {
				return &Node{kind: nAbs, l: inner}
			}
			return &Node{kind: nPow, l: inner, exp: big.NewRat(1, 2)}
		}
		return &Node{kind: nUnit, name: t.text}
	case tOp:
		if t.text == "(" {
			p.pos++
			inner := p.parseSum()
			p.expectOp(")")
			return inner
		}
	}
	throw("SYNTAX")
	return nil
}

// ===================== NAME phase and evaluation =====================

// checkNames resolves every unit name and variable in the tree, raising NAME
// for unknown ones. It runs before any evaluation.
func checkNames(n *Node) {
	if n == nil {
		return
	}
	switch n.kind {
	case nUnit:
		q, ok := resolveUnit(n.name)
		if !ok {
			throw("NAME")
		}
		n.val = q
	case nVar:
		q, ok := variables[n.name]
		if !ok {
			throw("NAME")
		}
		n.val = q
	}
	checkNames(n.l)
	checkNames(n.r)
}

// evalNode evaluates left operand, right operand, then the operation, so the
// first error in that order is the one raised.
func evalNode(n *Node) Q {
	switch n.kind {
	case nNum, nUnit, nVar:
		return n.val
	case nNeg:
		a := evalNode(n.l)
		return Q{v: new(big.Rat).Neg(a.v), d: a.d}
	case nAbs:
		a := evalNode(n.l)
		return Q{v: new(big.Rat).Abs(a.v), d: a.d}
	case nAdd:
		a := evalNode(n.l)
		b := evalNode(n.r)
		return qAddSub(a, b, false)
	case nSub:
		a := evalNode(n.l)
		b := evalNode(n.r)
		return qAddSub(a, b, true)
	case nMul:
		a := evalNode(n.l)
		b := evalNode(n.r)
		return qMul(a, b)
	case nDiv:
		a := evalNode(n.l)
		b := evalNode(n.r)
		return qDiv(a, b)
	case nPow:
		a := evalNode(n.l)
		return qPow(a, n.exp)
	}
	throw("SYNTAX")
	return Q{}
}

// ===================== output for IN =====================

// showSingle prints the value in one unit.
func showSingle(val Q, name string, u Q) string {
	if !dimEqual(val.d, u.d) {
		throw("DIMENSION")
	}
	if u.v.Sign() == 0 {
		throw("DIVZERO")
	}
	return formatNumber(new(big.Rat).Quo(val.v, u.v)) + " " + name
}

// showList splits the value into whole parts of the given units, the last
// part being the (rounded) rest.
func showList(val Q, names []string, us []Q) string {
	for _, u := range us {
		if !dimEqual(val.d, u.d) {
			throw("DIMENSION")
		}
	}
	for _, u := range us {
		if u.v.Sign() <= 0 {
			throw("UNITS")
		}
	}
	for i := 0; i+1 < len(us); i++ {
		r := new(big.Rat).Quo(us[i].v, us[i+1].v)
		if !r.IsInt() {
			throw("UNITS")
		}
	}
	last := len(us) - 1
	// round the value in the last unit first, then split it
	total := new(big.Rat).Quo(new(big.Rat).Abs(val.v), us[last].v)
	rem := new(big.Rat).Mul(roundSig(total), us[last].v)
	var parts []string
	for i := 0; i < last; i++ {
		ratio := new(big.Rat).Quo(rem, us[i].v)
		c := new(big.Int).Quo(ratio.Num(), ratio.Denom())
		if c.Sign() != 0 {
			parts = append(parts, c.String()+" "+names[i])
			part := new(big.Rat).Mul(new(big.Rat).SetInt(c), us[i].v)
			rem = new(big.Rat).Sub(rem, part)
		}
	}
	lastPart := new(big.Rat).Quo(rem, us[last].v)
	parts = append(parts, plainDecimal(lastPart)+" "+names[last])
	out := strings.Join(parts, " ")
	if val.v.Sign() < 0 {
		out = "-" + out
	}
	return out
}

// ===================== commands =====================

func doUnit(p *parser) string {
	nt := p.cur()
	if nt.kind != tWord || len(nt.text) > 12 || nt.text == "per" || nt.text == "IN" {
		throw("SYNTAX")
	}
	p.pos++
	p.expectOp("=")
	expr := p.parseSum()
	p.expectEOF()
	name := nt.text
	if baseIndex(name) >= 0 {
		throw("NAME")
	}
	if _, ok := definedUnits[name]; ok {
		throw("NAME")
	}
	checkNames(expr)
	q := evalNode(expr)
	definedUnits[name] = q
	return ""
}

func doPrefix(p *parser) string {
	nt := p.cur()
	if nt.kind != tWord {
		throw("SYNTAX")
	}
	p.pos++
	p.expectOp("=")
	expr := p.parseSum()
	p.expectEOF()
	if _, ok := definedPrefixes[nt.text]; ok {
		throw("NAME")
	}
	checkNames(expr)
	q := evalNode(expr)
	if !dimIsZero(q.d) {
		throw("DIMENSION")
	}
	if q.v.Sign() == 0 {
		throw("DIVZERO")
	}
	definedPrefixes[nt.text] = q.v
	return ""
}

func doLet(p *parser) string {
	nt := p.cur()
	if nt.kind != tVar {
		throw("SYNTAX")
	}
	p.pos++
	p.expectOp("=")
	expr := p.parseSum()
	p.expectEOF()
	checkNames(expr)
	variables[nt.text] = evalNode(expr)
	return ""
}

func doShow(p *parser) string {
	expr := p.parseSum()
	hasIn := false
	var names []string
	if p.isWord("IN") {
		p.pos++
		hasIn = true
		for {
			t := p.cur()
			if t.kind != tWord || t.text == "per" || t.text == "IN" {
				throw("SYNTAX")
			}
			p.pos++
			names = append(names, t.text)
			if !p.isOp(",") {
				break
			}
			p.pos++
		}
	}
	p.expectEOF()

	// NAME phase
	checkNames(expr)
	us := make([]Q, len(names))
	for i, nm := range names {
		u, ok := resolveUnit(nm)
		if !ok {
			throw("NAME")
		}
		us[i] = u
	}

	// evaluation
	val := evalNode(expr)
	if !hasIn {
		return formatNumber(val.v) + dimString(val.d)
	}
	if len(us) == 1 {
		return showSingle(val, names[0], us[0])
	}
	return showList(val, names, us)
}

// processLine handles one input line and returns the text to print ("" for none).
func processLine(line string) (out string) {
	defer func() {
		if r := recover(); r != nil {
			f, ok := r.(fail)
			if !ok {
				panic(r)
			}
			out = "ERROR " + f.kind
		}
	}()
	toks := lex(line)
	if toks[0].kind == tEOF {
		return ""
	}
	p := &parser{toks: toks}
	head := p.cur()
	if head.kind != tWord {
		throw("SYNTAX")
	}
	p.pos++
	switch head.text {
	case "UNIT":
		return doUnit(p)
	case "PREFIX":
		return doPrefix(p)
	case "LET":
		return doLet(p)
	case "SHOW":
		return doShow(p)
	}
	throw("SYNTAX")
	return ""
}

func main() {
	in := bufio.NewScanner(os.Stdin)
	in.Buffer(make([]byte, 0, 1<<20), 1<<28)
	w := bufio.NewWriter(os.Stdout)
	defer w.Flush()
	for in.Scan() {
		res := processLine(in.Text())
		if res != "" {
			w.WriteString(res)
			w.WriteString("\n")
		}
	}
}
