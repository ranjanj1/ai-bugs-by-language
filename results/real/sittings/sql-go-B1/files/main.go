package main

import (
	"bufio"
	"fmt"
	"io"
	"math"
	"math/big"
	"os"
	"sort"
	"strconv"
	"strings"
	"unicode/utf8"
)

// ===================== errors =====================

// qerr is raised (via panic) for SYNTAX, NAME and VALUE errors.
type qerr struct{ kind string }

func throw(kind string) { panic(qerr{kind}) }

// ===================== values =====================

const (
	vNull = iota
	vInt
	vText
)

type Value struct {
	k int
	i int64
	s string
}

func nullV() Value         { return Value{k: vNull} }
func intV(i int64) Value   { return Value{k: vInt, i: i} }
func textV(s string) Value { return Value{k: vText, s: s} }

func boolV(b bool) Value {
	if b {
		return intV(1)
	}
	return intV(0)
}

// three-valued truth
const (
	tF = 0
	tT = 1
	tU = 2
)

// truth turns a value into a condition; text is a value error.
func truth(v Value) int {
	switch v.k {
	case vNull:
		return tU
	case vInt:
		if v.i != 0 {
			return tT
		}
		return tF
	}
	throw("VALUE")
	return tU
}

func tv(t int) Value {
	switch t {
	case tT:
		return intV(1)
	case tF:
		return intV(0)
	}
	return nullV()
}

func and3(a, b int) int {
	if a == tF || b == tF {
		return tF
	}
	if a == tU || b == tU {
		return tU
	}
	return tT
}

func or3(a, b int) int {
	if a == tT || b == tT {
		return tT
	}
	if a == tU || b == tU {
		return tU
	}
	return tF
}

func not3(a int) int {
	switch a {
	case tT:
		return tF
	case tF:
		return tT
	}
	return tU
}

// toText converts a non-null value to text.
func toText(v Value) string {
	if v.k == vInt {
		return strconv.FormatInt(v.i, 10)
	}
	return v.s
}

func showValue(v Value) string {
	switch v.k {
	case vNull:
		return "NULL"
	case vInt:
		return strconv.FormatInt(v.i, 10)
	}
	return v.s
}

// encodeValue gives a prefix-free encoding; equal encodings mean equal values
// (NULLs are equal to each other).
func encodeValue(v Value) string {
	switch v.k {
	case vNull:
		return "N"
	case vInt:
		return "I" + strconv.FormatInt(v.i, 10) + ";"
	}
	return "T" + strconv.Itoa(len(v.s)) + ":" + v.s
}

// compareVals compares two non-null values: numbers < texts; texts by code point.
func compareVals(a, b Value) int {
	if a.k != b.k {
		if a.k == vInt {
			return -1
		}
		return 1
	}
	if a.k == vInt {
		switch {
		case a.i < b.i:
			return -1
		case a.i > b.i:
			return 1
		}
		return 0
	}
	return strings.Compare(a.s, b.s)
}

// cmpOrder orders values for ORDER BY: NULL first in ASC, last in DESC.
func cmpOrder(a, b Value, desc bool) int {
	var c int
	switch {
	case a.k == vNull && b.k == vNull:
		c = 0
	case a.k == vNull:
		c = -1
	case b.k == vNull:
		c = 1
	default:
		c = compareVals(a, b)
	}
	if desc {
		c = -c
	}
	return c
}

func compareOp(op string, a, b Value) Value {
	if a.k == vNull || b.k == vNull {
		return nullV()
	}
	c := compareVals(a, b)
	var r bool
	switch op {
	case "=":
		r = c == 0
	case "<>":
		r = c != 0
	case "<":
		r = c < 0
	case "<=":
		r = c <= 0
	case ">":
		r = c > 0
	case ">=":
		r = c >= 0
	}
	return boolV(r)
}

func arith(op string, a, b Value) Value {
	if op == "||" {
		if a.k == vNull || b.k == vNull {
			return nullV()
		}
		return textV(toText(a) + toText(b))
	}
	if a.k == vText || b.k == vText {
		throw("VALUE")
	}
	if a.k == vNull || b.k == vNull {
		return nullV()
	}
	x, y := a.i, b.i
	switch op {
	case "+":
		if (y > 0 && x > math.MaxInt64-y) || (y < 0 && x < math.MinInt64-y) {
			throw("VALUE")
		}
		return intV(x + y)
	case "-":
		if (y < 0 && x > math.MaxInt64+y) || (y > 0 && x < math.MinInt64+y) {
			throw("VALUE")
		}
		return intV(x - y)
	case "*":
		if x == 0 || y == 0 {
			return intV(0)
		}
		if (x == -1 && y == math.MinInt64) || (y == -1 && x == math.MinInt64) {
			throw("VALUE")
		}
		r := x * y
		if r/y != x {
			throw("VALUE")
		}
		return intV(r)
	case "/":
		if y == 0 {
			return nullV()
		}
		if x == math.MinInt64 && y == -1 {
			throw("VALUE")
		}
		return intV(x / y)
	case "%":
		if y == 0 {
			return nullV()
		}
		if y == -1 {
			return intV(0)
		}
		return intV(x % y)
	}
	throw("SYNTAX")
	return nullV()
}

func upperASCII(s string) string {
	b := []byte(s)
	for i, c := range b {
		if c >= 'a' && c <= 'z' {
			b[i] = c - 32
		}
	}
	return string(b)
}

// likeMatch implements LIKE: % any sequence, _ exactly one code point.
func likeMatch(s, p string) bool {
	sr := []rune(s)
	pr := []rune(p)
	si, pi := 0, 0
	starP, starS := -1, 0
	for si < len(sr) {
		if pi < len(pr) && pr[pi] == '%' {
			starP = pi
			starS = si
			pi++
		} else if pi < len(pr) && (pr[pi] == '_' || pr[pi] == sr[si]) {
			si++
			pi++
		} else if starP >= 0 {
			pi = starP + 1
			starS++
			si = starS
		} else {
			return false
		}
	}
	for pi < len(pr) && pr[pi] == '%' {
		pi++
	}
	return pi == len(pr)
}

// ===================== lexer =====================

const (
	tkEOF = iota
	tkWord
	tkIdent
	tkNum
	tkStr
	tkOp
	tkBad
)

type tok struct {
	kind int
	text string // word: upper case; ident/num/op: as written; str: decoded content
	raw  string // source spelling (used for expression keys)
}

func (t tok) norm() string {
	if t.kind == tkStr {
		return t.raw
	}
	return t.text
}

var keywords = map[string]bool{
	"TABLE": true, "INSERT": true, "SELECT": true, "DISTINCT": true, "FROM": true,
	"WHERE": true, "GROUP": true, "BY": true, "HAVING": true, "ORDER": true,
	"LIMIT": true, "OFFSET": true, "JOIN": true, "LEFT": true, "ON": true,
	"AS": true, "VALUES": true, "AND": true, "OR": true, "NOT": true,
	"IS": true, "NULL": true, "IN": true, "BETWEEN": true, "LIKE": true,
	"CASE": true, "WHEN": true, "THEN": true, "ELSE": true, "END": true,
	"ASC": true, "DESC": true, "COALESCE": true, "LENGTH": true, "UPPER": true,
	"ABS": true, "COUNT": true, "SUM": true, "MIN": true, "MAX": true,
}

func isLetter(c byte) bool { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') }
func isDigit(c byte) bool  { return c >= '0' && c <= '9' }

// lex never fails: an invalid token becomes tkBad, which no rule accepts.
func lex(s string) []tok {
	var toks []tok
	n := len(s)
	i := 0
	for i < n {
		c := s[i]
		switch {
		case c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v':
			i++
		case isLetter(c):
			j := i
			for j < n && (isLetter(s[j]) || isDigit(s[j]) || s[j] == '_') {
				j++
			}
			w := s[i:j]
			up := strings.ToUpper(w)
			if keywords[up] {
				toks = append(toks, tok{kind: tkWord, text: up, raw: up})
			} else {
				toks = append(toks, tok{kind: tkIdent, text: w, raw: w})
			}
			i = j
		case isDigit(c):
			j := i
			for j < n && isDigit(s[j]) {
				j++
			}
			toks = append(toks, tok{kind: tkNum, text: s[i:j], raw: s[i:j]})
			i = j
		case c == '\'':
			var b strings.Builder
			j := i + 1
			closed := false
			for j < n {
				if s[j] == '\'' {
					if j+1 < n && s[j+1] == '\'' {
						b.WriteByte('\'')
						j += 2
						continue
					}
					closed = true
					j++
					break
				}
				b.WriteByte(s[j])
				j++
			}
			if !closed {
				return append(toks, tok{kind: tkBad}, tok{kind: tkEOF})
			}
			toks = append(toks, tok{kind: tkStr, text: b.String(), raw: s[i:j]})
			i = j
		default:
			if i+1 < n {
				two := s[i : i+2]
				if two == "<>" || two == "<=" || two == ">=" || two == "||" {
					toks = append(toks, tok{kind: tkOp, text: two, raw: two})
					i += 2
					continue
				}
			}
			if strings.IndexByte("=<>+-*/%(),.", c) >= 0 {
				toks = append(toks, tok{kind: tkOp, text: string(c), raw: string(c)})
				i++
			} else {
				return append(toks, tok{kind: tkBad}, tok{kind: tkEOF})
			}
		}
	}
	return append(toks, tok{kind: tkEOF})
}

// ===================== AST =====================

const (
	eLit = iota
	eCol
	eParen
	eNeg
	eNot
	eArith
	eCmp
	eIsNull
	eIn
	eBetween
	eLike
	eAnd
	eOr
	eCase
	eCoalesce
	eFunc
	eAgg
)

type Expr struct {
	kind     int
	key      string // canonical token text, used for GROUP BY matching
	op       string
	val      Value
	neg      bool
	distinct bool
	star     bool
	hasElse  bool
	args     []*Expr
	qual     string
	name     string
	idx      int // resolved global column index
}

// ===================== parser =====================

type parser struct {
	t        []tok
	p        int
	allowAgg bool
	inAgg    bool
}

func (ps *parser) peek() tok { return ps.t[ps.p] }

func (ps *parser) peekAt(k int) tok {
	if ps.p+k < len(ps.t) {
		return ps.t[ps.p+k]
	}
	return ps.t[len(ps.t)-1]
}

func (ps *parser) adv() {
	if ps.t[ps.p].kind != tkEOF {
		ps.p++
	}
}

func (ps *parser) isKw(w string) bool {
	t := ps.peek()
	return t.kind == tkWord && t.text == w
}

func (ps *parser) acceptKw(w string) bool {
	if ps.isKw(w) {
		ps.p++
		return true
	}
	return false
}

func (ps *parser) expectKw(w string) {
	if !ps.acceptKw(w) {
		throw("SYNTAX")
	}
}

func (ps *parser) isOp(o string) bool {
	t := ps.peek()
	return t.kind == tkOp && t.text == o
}

func (ps *parser) acceptOp(o string) bool {
	if ps.isOp(o) {
		ps.p++
		return true
	}
	return false
}

func (ps *parser) expectOp(o string) {
	if !ps.acceptOp(o) {
		throw("SYNTAX")
	}
}

func (ps *parser) ident() string {
	t := ps.peek()
	if t.kind != tkIdent {
		throw("SYNTAX")
	}
	ps.p++
	return t.text
}

func (ps *parser) keyRange(lo, hi int) string {
	parts := make([]string, 0, hi-lo)
	for _, t := range ps.t[lo:hi] {
		parts = append(parts, t.norm())
	}
	return strings.Join(parts, "\x00")
}

// mk finishes a node whose tokens run from lo to the current position.
func (ps *parser) mk(lo int, e *Expr) *Expr {
	e.key = ps.keyRange(lo, ps.p)
	return e
}

func (ps *parser) parseExpr() *Expr { return ps.parseOr() }

func (ps *parser) parseOr() *Expr {
	lo := ps.p
	e := ps.parseAnd()
	for ps.acceptKw("OR") {
		r := ps.parseAnd()
		e = ps.mk(lo, &Expr{kind: eOr, args: []*Expr{e, r}})
	}
	return e
}

func (ps *parser) parseAnd() *Expr {
	lo := ps.p
	e := ps.parseNot()
	for ps.acceptKw("AND") {
		r := ps.parseNot()
		e = ps.mk(lo, &Expr{kind: eAnd, args: []*Expr{e, r}})
	}
	return e
}

func (ps *parser) parseNot() *Expr {
	lo := ps.p
	if ps.acceptKw("NOT") {
		c := ps.parseNot()
		return ps.mk(lo, &Expr{kind: eNot, args: []*Expr{c}})
	}
	return ps.parseCmp()
}

// parseCmp parses the comparison level: at most one operator, not chained.
func (ps *parser) parseCmp() *Expr {
	lo := ps.p
	x := ps.parseAdd()
	t := ps.peek()
	if t.kind == tkOp {
		switch t.text {
		case "=", "<>", "<", "<=", ">", ">=":
			ps.adv()
			y := ps.parseAdd()
			return ps.mk(lo, &Expr{kind: eCmp, op: t.text, args: []*Expr{x, y}})
		}
	}
	if ps.acceptKw("IS") {
		neg := ps.acceptKw("NOT")
		ps.expectKw("NULL")
		return ps.mk(lo, &Expr{kind: eIsNull, neg: neg, args: []*Expr{x}})
	}
	neg := false
	if ps.isKw("NOT") {
		nt := ps.peekAt(1)
		if nt.kind == tkWord && (nt.text == "IN" || nt.text == "BETWEEN" || nt.text == "LIKE") {
			ps.adv()
			neg = true
		}
	}
	if ps.acceptKw("IN") {
		ps.expectOp("(")
		args := []*Expr{x}
		for {
			args = append(args, ps.parseExpr())
			if !ps.acceptOp(",") {
				break
			}
		}
		ps.expectOp(")")
		return ps.mk(lo, &Expr{kind: eIn, neg: neg, args: args})
	}
	if ps.acceptKw("BETWEEN") {
		a := ps.parseAdd()
		ps.expectKw("AND")
		b := ps.parseAdd()
		return ps.mk(lo, &Expr{kind: eBetween, neg: neg, args: []*Expr{x, a, b}})
	}
	if ps.acceptKw("LIKE") {
		pat := ps.parseAdd()
		return ps.mk(lo, &Expr{kind: eLike, neg: neg, args: []*Expr{x, pat}})
	}
	if neg {
		throw("SYNTAX")
	}
	return x
}

func (ps *parser) parseAdd() *Expr {
	lo := ps.p
	e := ps.parseMul()
	for {
		t := ps.peek()
		if t.kind == tkOp && (t.text == "+" || t.text == "-" || t.text == "||") {
			ps.adv()
			r := ps.parseMul()
			e = ps.mk(lo, &Expr{kind: eArith, op: t.text, args: []*Expr{e, r}})
		} else {
			break
		}
	}
	return e
}

func (ps *parser) parseMul() *Expr {
	lo := ps.p
	e := ps.parseUnary()
	for {
		t := ps.peek()
		if t.kind == tkOp && (t.text == "*" || t.text == "/" || t.text == "%") {
			ps.adv()
			r := ps.parseUnary()
			e = ps.mk(lo, &Expr{kind: eArith, op: t.text, args: []*Expr{e, r}})
		} else {
			break
		}
	}
	return e
}

func (ps *parser) parseUnary() *Expr {
	lo := ps.p
	if ps.acceptOp("-") {
		c := ps.parseUnary()
		return ps.mk(lo, &Expr{kind: eNeg, args: []*Expr{c}})
	}
	return ps.parsePrimary()
}

func (ps *parser) parsePrimary() *Expr {
	lo := ps.p
	t := ps.peek()
	switch t.kind {
	case tkNum:
		ps.adv()
		v, err := strconv.ParseInt(t.text, 10, 64)
		if err != nil {
			throw("SYNTAX")
		}
		return ps.mk(lo, &Expr{kind: eLit, val: intV(v)})
	case tkStr:
		ps.adv()
		return ps.mk(lo, &Expr{kind: eLit, val: textV(t.text)})
	case tkOp:
		if t.text == "(" {
			ps.adv()
			e := ps.parseExpr()
			ps.expectOp(")")
			return ps.mk(lo, &Expr{kind: eParen, args: []*Expr{e}})
		}
	case tkIdent:
		ps.adv()
		if ps.acceptOp(".") {
			col := ps.ident()
			return ps.mk(lo, &Expr{kind: eCol, qual: t.text, name: col})
		}
		return ps.mk(lo, &Expr{kind: eCol, name: t.text})
	case tkWord:
		switch t.text {
		case "NULL":
			ps.adv()
			return ps.mk(lo, &Expr{kind: eLit, val: nullV()})
		case "CASE":
			return ps.parseCase()
		case "COALESCE":
			ps.adv()
			ps.expectOp("(")
			args := []*Expr{ps.parseExpr()}
			for ps.acceptOp(",") {
				args = append(args, ps.parseExpr())
			}
			ps.expectOp(")")
			return ps.mk(lo, &Expr{kind: eCoalesce, args: args})
		case "LENGTH", "UPPER", "ABS":
			ps.adv()
			ps.expectOp("(")
			arg := ps.parseExpr()
			ps.expectOp(")")
			return ps.mk(lo, &Expr{kind: eFunc, op: t.text, args: []*Expr{arg}})
		case "COUNT", "SUM", "MIN", "MAX":
			return ps.parseAgg()
		}
	}
	throw("SYNTAX")
	return nil
}

func (ps *parser) parseAgg() *Expr {
	lo := ps.p
	name := ps.peek().text
	ps.adv()
	if !ps.allowAgg || ps.inAgg {
		throw("SYNTAX")
	}
	ps.expectOp("(")
	if name == "COUNT" && ps.acceptOp("*") {
		ps.expectOp(")")
		return ps.mk(lo, &Expr{kind: eAgg, op: name, star: true})
	}
	distinct := false
	if name == "COUNT" && ps.acceptKw("DISTINCT") {
		distinct = true
	}
	saved := ps.inAgg
	ps.inAgg = true
	arg := ps.parseExpr()
	ps.inAgg = saved
	ps.expectOp(")")
	return ps.mk(lo, &Expr{kind: eAgg, op: name, distinct: distinct, args: []*Expr{arg}})
}

func (ps *parser) parseCase() *Expr {
	lo := ps.p
	ps.adv() // CASE
	var args []*Expr
	for ps.acceptKw("WHEN") {
		c := ps.parseExpr()
		ps.expectKw("THEN")
		r := ps.parseExpr()
		args = append(args, c, r)
	}
	if len(args) == 0 {
		throw("SYNTAX")
	}
	hasElse := false
	if ps.acceptKw("ELSE") {
		args = append(args, ps.parseExpr())
		hasElse = true
	}
	ps.expectKw("END")
	return ps.mk(lo, &Expr{kind: eCase, args: args, hasElse: hasElse})
}

// numLit reads a non-negative number literal (LIMIT / OFFSET).
func (ps *parser) numLit() int64 {
	t := ps.peek()
	if t.kind != tkNum {
		throw("SYNTAX")
	}
	ps.adv()
	v, err := strconv.ParseInt(t.text, 10, 64)
	if err != nil {
		throw("SYNTAX")
	}
	return v
}

type srcRef struct {
	table, alias string
	left         bool
	on           *Expr
}

type orderRef struct {
	e    *Expr
	desc bool
}

type selectStmt struct {
	distinct bool
	star     bool
	items    []*Expr
	aliases  []string
	srcs     []srcRef
	where    *Expr
	groupBy  []*Expr
	having   *Expr
	orderBy  []orderRef
	hasLimit bool
	limit    int64
	offset   int64
}

func (ps *parser) tableRef(left bool) srcRef {
	name := ps.ident()
	alias := name
	if ps.acceptKw("AS") {
		alias = ps.ident()
	}
	return srcRef{table: name, alias: alias, left: left}
}

func parseSelect(toks []tok) *selectStmt {
	ps := &parser{t: toks}
	st := &selectStmt{}
	ps.expectKw("SELECT")
	st.distinct = ps.acceptKw("DISTINCT")
	ps.allowAgg = true
	if ps.acceptOp("*") {
		st.star = true
	} else {
		for {
			e := ps.parseExpr()
			alias := ""
			if ps.acceptKw("AS") {
				alias = ps.ident()
			}
			st.items = append(st.items, e)
			st.aliases = append(st.aliases, alias)
			if !ps.acceptOp(",") {
				break
			}
		}
	}
	ps.allowAgg = false
	ps.expectKw("FROM")
	st.srcs = append(st.srcs, ps.tableRef(false))
	for ps.isKw("JOIN") || ps.isKw("LEFT") {
		left := ps.acceptKw("LEFT")
		ps.expectKw("JOIN")
		ref := ps.tableRef(left)
		ps.expectKw("ON")
		ref.on = ps.parseExpr()
		st.srcs = append(st.srcs, ref)
	}
	if ps.acceptKw("WHERE") {
		st.where = ps.parseExpr()
	}
	if ps.acceptKw("GROUP") {
		ps.expectKw("BY")
		for {
			st.groupBy = append(st.groupBy, ps.parseExpr())
			if !ps.acceptOp(",") {
				break
			}
		}
	}
	if ps.acceptKw("HAVING") {
		ps.allowAgg = true
		st.having = ps.parseExpr()
		ps.allowAgg = false
	}
	if ps.acceptKw("ORDER") {
		ps.expectKw("BY")
		ps.allowAgg = true
		for {
			e := ps.parseExpr()
			desc := false
			if ps.acceptKw("DESC") {
				desc = true
			} else {
				ps.acceptKw("ASC")
			}
			st.orderBy = append(st.orderBy, orderRef{e: e, desc: desc})
			if !ps.acceptOp(",") {
				break
			}
		}
		ps.allowAgg = false
	}
	if ps.acceptKw("LIMIT") {
		st.hasLimit = true
		st.limit = ps.numLit()
		if ps.acceptKw("OFFSET") {
			st.offset = ps.numLit()
		}
	}
	if ps.peek().kind != tkEOF {
		throw("SYNTAX")
	}
	return st
}

// ===================== tables =====================

type Table struct {
	cols []string
	rows [][]Value
}

var tables = map[string]*Table{}

func execTable(toks []tok) {
	ps := &parser{t: toks}
	ps.expectKw("TABLE")
	name := ps.ident()
	ps.expectOp("(")
	var cols []string
	for {
		cols = append(cols, ps.ident())
		if !ps.acceptOp(",") {
			break
		}
	}
	ps.expectOp(")")
	tables[name] = &Table{cols: cols}
}

func (ps *parser) literal() Value {
	neg := ps.acceptOp("-")
	t := ps.peek()
	switch {
	case t.kind == tkNum:
		ps.adv()
		s := t.text
		if neg {
			s = "-" + s
		}
		v, err := strconv.ParseInt(s, 10, 64)
		if err != nil {
			throw("SYNTAX")
		}
		return intV(v)
	case t.kind == tkStr && !neg:
		ps.adv()
		return textV(t.text)
	case t.kind == tkWord && t.text == "NULL" && !neg:
		ps.adv()
		return nullV()
	}
	throw("SYNTAX")
	return nullV()
}

func execInsert(toks []tok) {
	ps := &parser{t: toks}
	ps.expectKw("INSERT")
	name := ps.ident()
	t, ok := tables[name]
	if !ok {
		throw("NAME")
	}
	ps.expectKw("VALUES")
	for {
		ps.expectOp("(")
		var row []Value
		for {
			row = append(row, ps.literal())
			if !ps.acceptOp(",") {
				break
			}
		}
		ps.expectOp(")")
		t.rows = append(t.rows, row)
		if !ps.acceptOp(",") {
			break
		}
	}
}

// ===================== name resolution =====================

type srcInfo struct {
	tab   *Table
	alias string
	off   int
	left  bool
	on    *Expr
}

func colIndex(t *Table, name string) int {
	for i, c := range t.cols {
		if c == name {
			return i
		}
	}
	return -1
}

// resolveExpr binds column references to global indexes; only the first nvis
// sources are visible.
func resolveExpr(srcs []srcInfo, e *Expr, nvis int) {
	if e.kind == eCol {
		if e.qual != "" {
			for i := 0; i < nvis; i++ {
				if srcs[i].alias == e.qual {
					j := colIndex(srcs[i].tab, e.name)
					if j < 0 {
						throw("NAME")
					}
					e.idx = srcs[i].off + j
					return
				}
			}
			throw("NAME")
		}
		found, cnt := -1, 0
		for i := 0; i < nvis; i++ {
			if j := colIndex(srcs[i].tab, e.name); j >= 0 {
				cnt++
				found = srcs[i].off + j
			}
		}
		if cnt != 1 {
			throw("NAME")
		}
		e.idx = found
		return
	}
	for _, a := range e.args {
		resolveExpr(srcs, a, nvis)
	}
}

func hasAgg(e *Expr) bool {
	if e.kind == eAgg {
		return true
	}
	for _, a := range e.args {
		if hasAgg(a) {
			return true
		}
	}
	return false
}

// checkGroup enforces that, in a grouped query, every column outside an
// aggregate sits inside an expression written like a GROUP BY expression.
func checkGroup(e *Expr, keys map[string]bool) {
	if keys[e.key] {
		return
	}
	switch e.kind {
	case eAgg:
		return
	case eCol:
		throw("NAME")
	}
	for _, a := range e.args {
		checkGroup(a, keys)
	}
}

// ===================== evaluation =====================

type Env struct {
	row   []Value
	group [][]Value
}

func eval(e *Expr, env *Env) Value {
	switch e.kind {
	case eLit:
		return e.val
	case eCol:
		return env.row[e.idx]
	case eParen:
		return eval(e.args[0], env)
	case eNeg:
		v := eval(e.args[0], env)
		switch v.k {
		case vNull:
			return nullV()
		case vText:
			throw("VALUE")
		}
		if v.i == math.MinInt64 {
			throw("VALUE")
		}
		return intV(-v.i)
	case eNot:
		return tv(not3(truth(eval(e.args[0], env))))
	case eArith:
		a := eval(e.args[0], env)
		b := eval(e.args[1], env)
		return arith(e.op, a, b)
	case eCmp:
		a := eval(e.args[0], env)
		b := eval(e.args[1], env)
		return compareOp(e.op, a, b)
	case eIsNull:
		v := eval(e.args[0], env)
		r := v.k == vNull
		if e.neg {
			r = !r
		}
		return boolV(r)
	case eIn:
		x := eval(e.args[0], env)
		found, hasNull := false, false
		for _, a := range e.args[1:] {
			v := eval(a, env)
			if v.k == vNull {
				hasNull = true
			} else if x.k != vNull && compareVals(x, v) == 0 {
				found = true
			}
		}
		t := tF
		if found {
			t = tT
		} else if x.k == vNull || hasNull {
			t = tU
		}
		if e.neg {
			t = not3(t)
		}
		return tv(t)
	case eBetween:
		x := eval(e.args[0], env)
		lo := eval(e.args[1], env)
		hi := eval(e.args[2], env)
		t := and3(truth(compareOp(">=", x, lo)), truth(compareOp("<=", x, hi)))
		if e.neg {
			t = not3(t)
		}
		return tv(t)
	case eLike:
		x := eval(e.args[0], env)
		p := eval(e.args[1], env)
		if x.k == vNull || p.k == vNull {
			return nullV()
		}
		m := likeMatch(toText(x), toText(p))
		if e.neg {
			m = !m
		}
		return boolV(m)
	case eAnd:
		a := truth(eval(e.args[0], env))
		b := truth(eval(e.args[1], env))
		return tv(and3(a, b))
	case eOr:
		a := truth(eval(e.args[0], env))
		b := truth(eval(e.args[1], env))
		return tv(or3(a, b))
	case eCase:
		np := len(e.args) / 2
		if e.hasElse {
			np = (len(e.args) - 1) / 2
		}
		for i := 0; i < np; i++ {
			if truth(eval(e.args[2*i], env)) == tT {
				return eval(e.args[2*i+1], env)
			}
		}
		if e.hasElse {
			return eval(e.args[len(e.args)-1], env)
		}
		return nullV()
	case eCoalesce:
		for _, a := range e.args {
			v := eval(a, env)
			if v.k != vNull {
				return v
			}
		}
		return nullV()
	case eFunc:
		v := eval(e.args[0], env)
		if v.k == vNull {
			return nullV()
		}
		switch e.op {
		case "LENGTH":
			return intV(int64(utf8.RuneCountInString(toText(v))))
		case "UPPER":
			return textV(upperASCII(toText(v)))
		}
		// ABS
		if v.k == vText {
			throw("VALUE")
		}
		if v.i == math.MinInt64 {
			throw("VALUE")
		}
		if v.i < 0 {
			return intV(-v.i)
		}
		return v
	case eAgg:
		return evalAgg(e, env)
	}
	throw("SYNTAX")
	return nullV()
}

func evalAgg(e *Expr, env *Env) Value {
	if e.star {
		return intV(int64(len(env.group)))
	}
	var vals []Value
	for _, r := range env.group {
		v := eval(e.args[0], &Env{row: r})
		if v.k != vNull {
			vals = append(vals, v)
		}
	}
	switch e.op {
	case "COUNT":
		if e.distinct {
			seen := map[string]bool{}
			n := 0
			for _, v := range vals {
				k := encodeValue(v)
				if !seen[k] {
					seen[k] = true
					n++
				}
			}
			return intV(int64(n))
		}
		return intV(int64(len(vals)))
	case "SUM":
		if len(vals) == 0 {
			return nullV()
		}
		sum := new(big.Int)
		for _, v := range vals {
			if v.k == vText {
				throw("VALUE")
			}
			sum.Add(sum, big.NewInt(v.i))
		}
		if !sum.IsInt64() {
			throw("VALUE")
		}
		return intV(sum.Int64())
	case "MIN", "MAX":
		if len(vals) == 0 {
			return nullV()
		}
		best := vals[0]
		for _, v := range vals[1:] {
			c := compareVals(v, best)
			if (e.op == "MIN" && c < 0) || (e.op == "MAX" && c > 0) {
				best = v
			}
		}
		return best
	}
	throw("SYNTAX")
	return nullV()
}

// buildRows makes the joined rows (full width, NULL where a source is absent).
func buildRows(srcs []srcInfo, width int) [][]Value {
	var rows [][]Value
	for _, r := range srcs[0].tab.rows {
		row := make([]Value, width)
		copy(row[srcs[0].off:], r)
		rows = append(rows, row)
	}
	for k := 1; k < len(srcs); k++ {
		s := srcs[k]
		var next [][]Value
		scratch := make([]Value, width)
		env := &Env{row: scratch}
		for _, l := range rows {
			matched := false
			for _, r := range s.tab.rows {
				copy(scratch, l)
				copy(scratch[s.off:], r)
				if truth(eval(s.on, env)) == tT {
					row := make([]Value, width)
					copy(row, scratch)
					next = append(next, row)
					matched = true
				}
			}
			if !matched && s.left {
				next = append(next, l)
			}
		}
		rows = next
	}
	return rows
}

type itemInfo struct {
	e       *Expr
	name    string
	hasName bool
}

type okey struct {
	e    *Expr // nil when the key is an item
	desc bool
	item int // index of the item, or -1
}

type outRow struct {
	items []Value
	keys  []Value
}

func execSelect(toks []tok) string {
	st := parseSelect(toks)

	// ---- sources
	var srcs []srcInfo
	aliasSeen := map[string]bool{}
	off := 0
	for _, r := range st.srcs {
		t, ok := tables[r.table]
		if !ok {
			throw("NAME")
		}
		if aliasSeen[r.alias] {
			throw("NAME")
		}
		aliasSeen[r.alias] = true
		srcs = append(srcs, srcInfo{tab: t, alias: r.alias, off: off, left: r.left, on: r.on})
		off += len(t.cols)
	}
	width := off
	nsrc := len(srcs)
	for k := 1; k < nsrc; k++ {
		resolveExpr(srcs, srcs[k].on, k+1)
	}
	if st.where != nil {
		resolveExpr(srcs, st.where, nsrc)
	}
	for _, g := range st.groupBy {
		resolveExpr(srcs, g, nsrc)
	}
	if st.having != nil {
		resolveExpr(srcs, st.having, nsrc)
	}

	// ---- items
	var items []itemInfo
	if st.star {
		for _, s := range srcs {
			for j, c := range s.tab.cols {
				e := &Expr{kind: eCol, qual: s.alias, name: c, idx: s.off + j, key: s.alias + "\x00.\x00" + c}
				items = append(items, itemInfo{e: e, name: c, hasName: true})
			}
		}
	} else {
		for i, e := range st.items {
			resolveExpr(srcs, e, nsrc)
			it := itemInfo{e: e}
			if st.aliases[i] != "" {
				it.name = st.aliases[i]
				it.hasName = true
			} else if e.kind == eCol {
				it.name = e.name
				it.hasName = true
			}
			items = append(items, it)
		}
	}

	// ---- order keys
	var okeys []okey
	for _, o := range st.orderBy {
		k := okey{desc: o.desc, item: -1}
		e := o.e
		if e.kind == eLit && e.val.k == vInt {
			n := e.val.i
			if n < 1 || n > int64(len(items)) {
				throw("NAME")
			}
			k.item = int(n - 1)
		} else if e.kind == eCol && e.qual == "" {
			for i, it := range items {
				if it.hasName && it.name == e.name {
					k.item = i
					break
				}
			}
		}
		if k.item < 0 {
			resolveExpr(srcs, e, nsrc)
			k.e = e
		}
		okeys = append(okeys, k)
	}
	if st.distinct {
		for _, k := range okeys {
			if k.item < 0 {
				throw("NAME")
			}
		}
	}

	// ---- grouping
	grouped := len(st.groupBy) > 0
	for _, it := range items {
		if hasAgg(it.e) {
			grouped = true
		}
	}
	if st.having != nil && hasAgg(st.having) {
		grouped = true
	}
	for _, k := range okeys {
		if k.e != nil && hasAgg(k.e) {
			grouped = true
		}
	}
	if grouped {
		gk := map[string]bool{}
		for _, g := range st.groupBy {
			gk[g.key] = true
		}
		for _, it := range items {
			checkGroup(it.e, gk)
		}
		if st.having != nil {
			checkGroup(st.having, gk)
		}
		for _, k := range okeys {
			if k.e != nil {
				checkGroup(k.e, gk)
			}
		}
	}

	// ---- evaluation
	rows := buildRows(srcs, width)
	var filtered [][]Value
	for _, r := range rows {
		if st.where != nil && truth(eval(st.where, &Env{row: r})) != tT {
			continue
		}
		filtered = append(filtered, r)
	}

	var out []outRow
	emit := func(env *Env) {
		vals := make([]Value, len(items))
		for i, it := range items {
			vals[i] = eval(it.e, env)
		}
		ks := make([]Value, len(okeys))
		for i, k := range okeys {
			if k.item >= 0 {
				ks[i] = vals[k.item]
			} else {
				ks[i] = eval(k.e, env)
			}
		}
		out = append(out, outRow{items: vals, keys: ks})
	}

	if !grouped {
		for _, r := range filtered {
			env := &Env{row: r}
			if st.having != nil && truth(eval(st.having, env)) != tT {
				continue
			}
			emit(env)
		}
	} else {
		var groups [][][]Value
		if len(st.groupBy) == 0 {
			groups = [][][]Value{filtered}
		} else {
			index := map[string]int{}
			for _, r := range filtered {
				env := &Env{row: r}
				var sb strings.Builder
				for _, g := range st.groupBy {
					sb.WriteString(encodeValue(eval(g, env)))
				}
				k := sb.String()
				gi, ok := index[k]
				if !ok {
					gi = len(groups)
					index[k] = gi
					groups = append(groups, nil)
				}
				groups[gi] = append(groups[gi], r)
			}
		}
		for _, g := range groups {
			env := &Env{group: g}
			if len(g) > 0 {
				env.row = g[0]
			}
			if st.having != nil && truth(eval(st.having, env)) != tT {
				continue
			}
			emit(env)
		}
	}

	if st.distinct {
		seen := map[string]bool{}
		var res []outRow
		for _, o := range out {
			var sb strings.Builder
			for _, v := range o.items {
				sb.WriteString(encodeValue(v))
			}
			k := sb.String()
			if !seen[k] {
				seen[k] = true
				res = append(res, o)
			}
		}
		out = res
	}

	if len(okeys) > 0 {
		sort.SliceStable(out, func(i, j int) bool {
			for k := range okeys {
				c := cmpOrder(out[i].keys[k], out[j].keys[k], okeys[k].desc)
				if c != 0 {
					return c < 0
				}
			}
			return false
		})
	}

	if st.hasLimit {
		n := int64(len(out))
		start := st.offset
		if start > n {
			start = n
		}
		end := n
		if st.limit < n-start {
			end = start + st.limit
		}
		out = out[start:end]
	}

	var sb strings.Builder
	for _, o := range out {
		for i, v := range o.items {
			if i > 0 {
				sb.WriteByte('|')
			}
			sb.WriteString(showValue(v))
		}
		sb.WriteByte('\n')
	}
	fmt.Fprintf(&sb, "(%d rows)\n", len(out))
	return sb.String()
}

// ===================== driver =====================

func runStatement(line string) (out string) {
	toks := lex(line)
	first := toks[0]
	isSelect := first.kind == tkWord && first.text == "SELECT"
	defer func() {
		if r := recover(); r != nil {
			q, ok := r.(qerr)
			if !ok {
				panic(r)
			}
			if isSelect {
				out = "ERROR " + q.kind + "\n"
			} else {
				out = ""
			}
		}
	}()
	switch {
	case first.kind == tkWord && first.text == "TABLE":
		execTable(toks)
	case first.kind == tkWord && first.text == "INSERT":
		execInsert(toks)
	case isSelect:
		return execSelect(toks)
	default:
		return "ERROR SYNTAX\n"
	}
	return ""
}

func main() {
	data, err := io.ReadAll(os.Stdin)
	if err != nil {
		return
	}
	w := bufio.NewWriter(os.Stdout)
	defer w.Flush()
	for _, line := range strings.Split(string(data), "\n") {
		line = strings.Trim(line, " \t\r")
		if line == "" {
			continue
		}
		w.WriteString(runStatement(line))
	}
}
