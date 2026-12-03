package main

import (
	"bufio"
	"math"
	"math/big"
	"os"
	"sort"
	"strconv"
	"strings"
	"unicode/utf8"
)

// ===================== errors =====================

type sqlErr struct{ kind string }

func throw(kind string) {
	panic(sqlErr{kind})
}

// ===================== values =====================

const (
	vNull = 0
	vInt  = 1
	vText = 2
)

type Value struct {
	kind int
	i    int64
	s    string
}

var nullVal = Value{kind: vNull}

func intVal(i int64) Value   { return Value{kind: vInt, i: i} }
func textVal(s string) Value { return Value{kind: vText, s: s} }

func boolVal(b bool) Value {
	if b {
		return intVal(1)
	}
	return intVal(0)
}

// valString is the output form of a value.
func valString(v Value) string {
	switch v.kind {
	case vNull:
		return "NULL"
	case vInt:
		return strconv.FormatInt(v.i, 10)
	}
	return v.s
}

// toText converts a value to text (numbers become decimal text).
func toText(v Value) string {
	if v.kind == vInt {
		return strconv.FormatInt(v.i, 10)
	}
	return v.s
}

// appendKey writes a self-delimiting canonical form of a value; equal keys
// mean equal values for grouping and DISTINCT (NULL equals NULL).
func appendKey(sb *strings.Builder, v Value) {
	switch v.kind {
	case vNull:
		sb.WriteString("N")
	case vInt:
		sb.WriteString("I")
		sb.WriteString(strconv.FormatInt(v.i, 10))
		sb.WriteString(";")
	default:
		sb.WriteString("T")
		sb.WriteString(strconv.Itoa(len(v.s)))
		sb.WriteString(":")
		sb.WriteString(v.s)
	}
}

// compareVals compares two non-NULL values: numbers numerically, texts by
// code point, and every number is smaller than every text.
func compareVals(a, b Value) int {
	if a.kind == vInt && b.kind == vInt {
		if a.i < b.i {
			return -1
		}
		if a.i > b.i {
			return 1
		}
		return 0
	}
	if a.kind == vText && b.kind == vText {
		return strings.Compare(a.s, b.s)
	}
	if a.kind == vInt {
		return -1
	}
	return 1
}

// cmpNullable is the sort order: NULL before everything.
func cmpNullable(a, b Value) int {
	if a.kind == vNull {
		if b.kind == vNull {
			return 0
		}
		return -1
	}
	if b.kind == vNull {
		return 1
	}
	return compareVals(a, b)
}

// ===================== truth values =====================

const (
	tFalse   = 0
	tTrue    = 1
	tUnknown = 2
)

// truthOf is the truth of a condition; a text is a value error.
func truthOf(v Value) int {
	switch v.kind {
	case vNull:
		return tUnknown
	case vInt:
		if v.i != 0 {
			return tTrue
		}
		return tFalse
	}
	throw("VALUE")
	return tUnknown
}

func and3(a, b int) int {
	if a == tFalse || b == tFalse {
		return tFalse
	}
	if a == tUnknown || b == tUnknown {
		return tUnknown
	}
	return tTrue
}

func or3(a, b int) int {
	if a == tTrue || b == tTrue {
		return tTrue
	}
	if a == tUnknown || b == tUnknown {
		return tUnknown
	}
	return tFalse
}

func not3(a int) int {
	switch a {
	case tTrue:
		return tFalse
	case tFalse:
		return tTrue
	}
	return tUnknown
}

func triVal(t int) Value {
	switch t {
	case tTrue:
		return intVal(1)
	case tFalse:
		return intVal(0)
	}
	return nullVal
}

// cmpTri evaluates a comparison operator with NULL propagation.
func cmpTri(op string, a, b Value) int {
	if a.kind == vNull || b.kind == vNull {
		return tUnknown
	}
	r := compareVals(a, b)
	ok := false
	switch op {
	case "=":
		ok = r == 0
	case "<>":
		ok = r != 0
	case "<":
		ok = r < 0
	case "<=":
		ok = r <= 0
	case ">":
		ok = r > 0
	case ">=":
		ok = r >= 0
	}
	if ok {
		return tTrue
	}
	return tFalse
}

// ===================== lexer =====================

const (
	tkEOF = iota
	tkKW
	tkIdent
	tkNum
	tkStr
	tkSym
)

type token struct {
	kind int
	text string // keywords upper-cased, strings raw (with quotes)
	val  string // digits for numbers, decoded content for strings
}

var keywords = map[string]bool{
	"TABLE": true, "INSERT": true, "VALUES": true, "SELECT": true, "DISTINCT": true,
	"FROM": true, "WHERE": true, "GROUP": true, "BY": true, "HAVING": true,
	"ORDER": true, "LIMIT": true, "OFFSET": true, "JOIN": true, "LEFT": true,
	"ON": true, "AS": true, "AND": true, "OR": true, "NOT": true, "IS": true,
	"NULL": true, "IN": true, "BETWEEN": true, "LIKE": true, "CASE": true,
	"WHEN": true, "THEN": true, "ELSE": true, "END": true, "ASC": true,
	"DESC": true, "COUNT": true, "SUM": true, "MIN": true, "MAX": true,
	"COALESCE": true, "LENGTH": true, "UPPER": true, "ABS": true,
}

func isLetter(c byte) bool { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') }
func isDigit(c byte) bool  { return c >= '0' && c <= '9' }

func lex(s string) []token {
	var toks []token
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
				toks = append(toks, token{kind: tkKW, text: up})
			} else {
				toks = append(toks, token{kind: tkIdent, text: w})
			}
			i = j
		case isDigit(c):
			j := i
			for j < n && isDigit(s[j]) {
				j++
			}
			toks = append(toks, token{kind: tkNum, text: s[i:j], val: s[i:j]})
			i = j
		case c == '\'':
			j := i + 1
			var sb strings.Builder
			closed := false
			for j < n {
				if s[j] == '\'' {
					if j+1 < n && s[j+1] == '\'' {
						sb.WriteByte('\'')
						j += 2
						continue
					}
					j++
					closed = true
					break
				}
				sb.WriteByte(s[j])
				j++
			}
			if !closed {
				throw("SYNTAX")
			}
			toks = append(toks, token{kind: tkStr, text: s[i:j], val: sb.String()})
			i = j
		default:
			two := ""
			if i+1 < n {
				two = s[i : i+2]
			}
			if two == "<>" || two == "<=" || two == ">=" || two == "||" {
				toks = append(toks, token{kind: tkSym, text: two})
				i += 2
			} else if strings.IndexByte("(),.*+-/%=<>", c) >= 0 {
				toks = append(toks, token{kind: tkSym, text: string(c)})
				i++
			} else {
				throw("SYNTAX")
			}
		}
	}
	toks = append(toks, token{kind: tkEOF, text: "<EOF>"})
	return toks
}

// parseIntLit converts digits to an int64; neg applies a leading minus, so
// -9223372036854775808 is accepted. Out of range is a syntax error.
func parseIntLit(d string, neg bool) int64 {
	if neg && d == "9223372036854775808" {
		return math.MinInt64
	}
	v, err := strconv.ParseInt(d, 10, 64)
	if err != nil {
		throw("SYNTAX")
	}
	if neg {
		return -v
	}
	return v
}

// ===================== AST =====================

const (
	eLit = iota
	eCol
	eParen
	eNeg
	eArith // op: + - * / % ||
	eCmp   // op: = <> < <= > >=
	eIsNull
	eIn
	eBetween
	eLike
	eNot
	eAnd
	eOr
	eFunc // COALESCE LENGTH UPPER ABS
	eAgg  // COUNT SUM MIN MAX
	eCase
)

type Expr struct {
	kind     int
	key      string // normalized tokens of the expression (for GROUP BY matching)
	op       string
	name     string // function name, or column name
	qual     string // table alias qualifier, or ""
	val      Value  // literal value
	posLit   bool   // plain number token (for ORDER BY n)
	neg      bool   // NOT variant of IS NULL / IN / BETWEEN / LIKE
	star     bool   // COUNT(*)
	distinct bool   // COUNT(DISTINCT x)
	args     []*Expr
	elseE    *Expr
	idx      int // resolved column index, or aggregate id
}

// ===================== parser =====================

type parser struct {
	toks  []token
	pos   int
	aggOK bool // aggregates allowed here
	nAggs int
}

func (p *parser) peek() token { return p.toks[p.pos] }

func (p *parser) peekAt(k int) token {
	if p.pos+k < len(p.toks) {
		return p.toks[p.pos+k]
	}
	return p.toks[len(p.toks)-1]
}

func (p *parser) isKW(w string) bool {
	t := p.toks[p.pos]
	return t.kind == tkKW && t.text == w
}

func (p *parser) isSym(s string) bool {
	t := p.toks[p.pos]
	return t.kind == tkSym && t.text == s
}

func (p *parser) expectKW(w string) {
	if !p.isKW(w) {
		throw("SYNTAX")
	}
	p.pos++
}

func (p *parser) expectSym(s string) {
	if !p.isSym(s) {
		throw("SYNTAX")
	}
	p.pos++
}

func (p *parser) ident() string {
	t := p.toks[p.pos]
	if t.kind != tkIdent {
		throw("SYNTAX")
	}
	p.pos++
	return t.text
}

func (p *parser) expectEOF() {
	if p.peek().kind != tkEOF {
		throw("SYNTAX")
	}
}

func (p *parser) numLit() int64 {
	t := p.peek()
	if t.kind != tkNum {
		throw("SYNTAX")
	}
	p.pos++
	return parseIntLit(t.val, false)
}

// span returns the normalized tokens from start to the current position.
func (p *parser) span(start int) string {
	parts := make([]string, 0, p.pos-start)
	for _, t := range p.toks[start:p.pos] {
		parts = append(parts, t.text)
	}
	return strings.Join(parts, " ")
}

func (p *parser) parseExpr() *Expr { return p.parseOr() }

func (p *parser) parseOr() *Expr {
	start := p.pos
	left := p.parseAnd()
	for p.isKW("OR") {
		p.pos++
		right := p.parseAnd()
		left = &Expr{kind: eOr, args: []*Expr{left, right}, key: p.span(start)}
	}
	return left
}

func (p *parser) parseAnd() *Expr {
	start := p.pos
	left := p.parseNot()
	for p.isKW("AND") {
		p.pos++
		right := p.parseNot()
		left = &Expr{kind: eAnd, args: []*Expr{left, right}, key: p.span(start)}
	}
	return left
}

func (p *parser) parseNot() *Expr {
	start := p.pos
	if p.isKW("NOT") {
		p.pos++
		c := p.parseNot()
		return &Expr{kind: eNot, args: []*Expr{c}, key: p.span(start)}
	}
	return p.parseCmp()
}

func (p *parser) parseCmp() *Expr {
	start := p.pos
	left := p.parseAdd()
	t := p.peek()
	if t.kind == tkSym {
		switch t.text {
		case "=", "<>", "<", "<=", ">", ">=":
			p.pos++
			right := p.parseAdd()
			return &Expr{kind: eCmp, op: t.text, args: []*Expr{left, right}, key: p.span(start)}
		}
	}
	if p.isKW("IS") {
		p.pos++
		neg := false
		if p.isKW("NOT") {
			p.pos++
			neg = true
		}
		p.expectKW("NULL")
		return &Expr{kind: eIsNull, neg: neg, args: []*Expr{left}, key: p.span(start)}
	}
	neg := false
	if p.isKW("NOT") {
		nx := p.peekAt(1)
		if nx.kind == tkKW && (nx.text == "IN" || nx.text == "BETWEEN" || nx.text == "LIKE") {
			p.pos++
			neg = true
		} else {
			return left
		}
	}
	switch {
	case p.isKW("IN"):
		p.pos++
		p.expectSym("(")
		args := []*Expr{left, p.parseExpr()}
		for p.isSym(",") {
			p.pos++
			args = append(args, p.parseExpr())
		}
		p.expectSym(")")
		return &Expr{kind: eIn, neg: neg, args: args, key: p.span(start)}
	case p.isKW("BETWEEN"):
		p.pos++
		lo := p.parseAdd()
		p.expectKW("AND")
		hi := p.parseAdd()
		return &Expr{kind: eBetween, neg: neg, args: []*Expr{left, lo, hi}, key: p.span(start)}
	case p.isKW("LIKE"):
		p.pos++
		pat := p.parseAdd()
		return &Expr{kind: eLike, neg: neg, args: []*Expr{left, pat}, key: p.span(start)}
	}
	if neg {
		throw("SYNTAX")
	}
	return left
}

func (p *parser) parseAdd() *Expr {
	start := p.pos
	left := p.parseMul()
	for {
		t := p.peek()
		if t.kind == tkSym && (t.text == "+" || t.text == "-" || t.text == "||") {
			p.pos++
			right := p.parseMul()
			left = &Expr{kind: eArith, op: t.text, args: []*Expr{left, right}, key: p.span(start)}
		} else {
			break
		}
	}
	return left
}

func (p *parser) parseMul() *Expr {
	start := p.pos
	left := p.parseUnary()
	for {
		t := p.peek()
		if t.kind == tkSym && (t.text == "*" || t.text == "/" || t.text == "%") {
			p.pos++
			right := p.parseUnary()
			left = &Expr{kind: eArith, op: t.text, args: []*Expr{left, right}, key: p.span(start)}
		} else {
			break
		}
	}
	return left
}

func (p *parser) parseUnary() *Expr {
	start := p.pos
	if p.isSym("-") {
		p.pos++
		if p.peek().kind == tkNum {
			t := p.peek()
			p.pos++
			return &Expr{kind: eLit, val: intVal(parseIntLit(t.val, true)), key: p.span(start)}
		}
		c := p.parseUnary()
		return &Expr{kind: eNeg, args: []*Expr{c}, key: p.span(start)}
	}
	return p.parsePrimary()
}

func (p *parser) parsePrimary() *Expr {
	start := p.pos
	t := p.peek()
	switch t.kind {
	case tkNum:
		p.pos++
		return &Expr{kind: eLit, val: intVal(parseIntLit(t.val, false)), posLit: true, key: p.span(start)}
	case tkStr:
		p.pos++
		return &Expr{kind: eLit, val: textVal(t.val), key: p.span(start)}
	case tkKW:
		switch t.text {
		case "NULL":
			p.pos++
			return &Expr{kind: eLit, val: nullVal, key: p.span(start)}
		case "CASE":
			return p.parseCase()
		case "COUNT", "SUM", "MIN", "MAX", "COALESCE", "LENGTH", "UPPER", "ABS":
			return p.parseCall()
		}
	case tkSym:
		if t.text == "(" {
			p.pos++
			e := p.parseExpr()
			p.expectSym(")")
			return &Expr{kind: eParen, args: []*Expr{e}, key: p.span(start)}
		}
	case tkIdent:
		p.pos++
		if p.isSym(".") {
			p.pos++
			name := p.ident()
			return &Expr{kind: eCol, qual: t.text, name: name, key: p.span(start)}
		}
		if p.isSym("(") {
			// unknown function: not in the grammar
			throw("SYNTAX")
		}
		return &Expr{kind: eCol, name: t.text, key: p.span(start)}
	}
	throw("SYNTAX")
	return nil
}

func (p *parser) parseCall() *Expr {
	start := p.pos
	name := p.peek().text
	p.pos++
	p.expectSym("(")
	n := &Expr{name: name}
	switch name {
	case "COUNT", "SUM", "MIN", "MAX":
		if !p.aggOK {
			throw("SYNTAX")
		}
		n.kind = eAgg
		n.idx = p.nAggs
		p.nAggs++
		if name == "COUNT" && p.isSym("*") {
			p.pos++
			n.star = true
		} else {
			if name == "COUNT" && p.isKW("DISTINCT") {
				p.pos++
				n.distinct = true
			}
			saved := p.aggOK
			p.aggOK = false
			n.args = []*Expr{p.parseExpr()}
			p.aggOK = saved
		}
		p.expectSym(")")
	case "LENGTH", "UPPER", "ABS":
		n.kind = eFunc
		n.args = []*Expr{p.parseExpr()}
		p.expectSym(")")
	case "COALESCE":
		n.kind = eFunc
		n.args = []*Expr{p.parseExpr()}
		for p.isSym(",") {
			p.pos++
			n.args = append(n.args, p.parseExpr())
		}
		p.expectSym(")")
	default:
		throw("SYNTAX")
	}
	n.key = p.span(start)
	return n
}

func (p *parser) parseCase() *Expr {
	start := p.pos
	p.pos++ // CASE
	if !p.isKW("WHEN") {
		throw("SYNTAX")
	}
	n := &Expr{kind: eCase}
	for p.isKW("WHEN") {
		p.pos++
		c := p.parseExpr()
		p.expectKW("THEN")
		r := p.parseExpr()
		n.args = append(n.args, c, r)
	}
	if p.isKW("ELSE") {
		p.pos++
		n.elseE = p.parseExpr()
	}
	p.expectKW("END")
	n.key = p.span(start)
	return n
}

// ===================== statements =====================

type Table struct {
	cols []string
	rows [][]Value
}

var tables = map[string]*Table{}

type selItem struct {
	expr     *Expr
	hasAlias bool
	alias    string
	isCol    bool
	colName  string
}

type source struct {
	tname string
	alias string
	left  bool
	on    *Expr
	tab   *Table
	off   int
}

type orderKey struct {
	expr    *Expr
	desc    bool
	itemIdx int // >= 0 when the key refers to an item
}

type selectStmt struct {
	distinct bool
	star     bool
	items    []*selItem
	sources  []*source
	where    *Expr
	groupBy  []*Expr
	having   *Expr
	orderBy  []*orderKey
	hasLimit bool
	limit    int64
	offset   int64
	nAggs    int
	width    int
	grouped  bool
}

func (p *parser) parseSource(left bool) *source {
	name := p.ident()
	alias := name
	if p.isKW("AS") {
		p.pos++
		alias = p.ident()
	}
	return &source{tname: name, alias: alias, left: left}
}

func (p *parser) parseSelect() *selectStmt {
	s := &selectStmt{}
	p.expectKW("SELECT")
	if p.isKW("DISTINCT") {
		p.pos++
		s.distinct = true
	}
	if p.isSym("*") {
		p.pos++
		s.star = true
	} else {
		for {
			p.aggOK = true
			e := p.parseExpr()
			it := &selItem{expr: e}
			if e.kind == eCol {
				it.isCol = true
				it.colName = e.name
			}
			if p.isKW("AS") {
				p.pos++
				it.hasAlias = true
				it.alias = p.ident()
			}
			s.items = append(s.items, it)
			if p.isSym(",") {
				p.pos++
				continue
			}
			break
		}
	}
	p.expectKW("FROM")
	s.sources = append(s.sources, p.parseSource(false))
	for {
		left := false
		if p.isKW("JOIN") {
			p.pos++
		} else if p.isKW("LEFT") {
			p.pos++
			p.expectKW("JOIN")
			left = true
		} else {
			break
		}
		src := p.parseSource(left)
		p.expectKW("ON")
		p.aggOK = false
		src.on = p.parseExpr()
		s.sources = append(s.sources, src)
	}
	if p.isKW("WHERE") {
		p.pos++
		p.aggOK = false
		s.where = p.parseExpr()
	}
	if p.isKW("GROUP") {
		p.pos++
		p.expectKW("BY")
		p.aggOK = false
		for {
			s.groupBy = append(s.groupBy, p.parseExpr())
			if p.isSym(",") {
				p.pos++
				continue
			}
			break
		}
	}
	if p.isKW("HAVING") {
		p.pos++
		p.aggOK = true
		s.having = p.parseExpr()
	}
	if p.isKW("ORDER") {
		p.pos++
		p.expectKW("BY")
		p.aggOK = true
		for {
			k := &orderKey{expr: p.parseExpr(), itemIdx: -1}
			if p.isKW("ASC") {
				p.pos++
			} else if p.isKW("DESC") {
				p.pos++
				k.desc = true
			}
			s.orderBy = append(s.orderBy, k)
			if p.isSym(",") {
				p.pos++
				continue
			}
			break
		}
	}
	if p.isKW("LIMIT") {
		p.pos++
		s.hasLimit = true
		s.limit = p.numLit()
		if p.isKW("OFFSET") {
			p.pos++
			s.offset = p.numLit()
		}
	}
	p.expectEOF()
	s.nAggs = p.nAggs
	return s
}

func parseLit(p *parser) Value {
	if p.isSym("-") {
		p.pos++
		t := p.peek()
		if t.kind != tkNum {
			throw("SYNTAX")
		}
		p.pos++
		return intVal(parseIntLit(t.val, true))
	}
	t := p.peek()
	switch t.kind {
	case tkNum:
		p.pos++
		return intVal(parseIntLit(t.val, false))
	case tkStr:
		p.pos++
		return textVal(t.val)
	}
	if p.isKW("NULL") {
		p.pos++
		return nullVal
	}
	throw("SYNTAX")
	return nullVal
}

// ===================== name resolution =====================

// resolveExpr binds column references to flattened row indexes within scope.
func resolveExpr(e *Expr, scope []*source) {
	if e == nil {
		return
	}
	if e.kind == eCol {
		if e.qual != "" {
			var src *source
			for _, s := range scope {
				if s.alias == e.qual {
					src = s
					break
				}
			}
			if src == nil {
				throw("NAME")
			}
			idx, cnt := -1, 0
			for j, c := range src.tab.cols {
				if c == e.name {
					idx = j
					cnt++
				}
			}
			if cnt != 1 {
				throw("NAME")
			}
			e.idx = src.off + idx
		} else {
			idx, cnt := -1, 0
			for _, s := range scope {
				for j, c := range s.tab.cols {
					if c == e.name {
						idx = s.off + j
						cnt++
					}
				}
			}
			if cnt != 1 {
				throw("NAME")
			}
			e.idx = idx
		}
		return
	}
	for _, a := range e.args {
		resolveExpr(a, scope)
	}
	resolveExpr(e.elseE, scope)
}

func hasAgg(e *Expr) bool {
	if e == nil {
		return false
	}
	if e.kind == eAgg {
		return true
	}
	for _, a := range e.args {
		if hasAgg(a) {
			return true
		}
	}
	return hasAgg(e.elseE)
}

// checkGroup: in a grouped query every column outside an aggregate must be
// inside an expression written the same as a GROUP BY expression.
func checkGroup(e *Expr, gk map[string]bool) {
	if e == nil || gk[e.key] {
		return
	}
	switch e.kind {
	case eAgg:
		return
	case eCol:
		throw("NAME")
	}
	for _, a := range e.args {
		checkGroup(a, gk)
	}
	checkGroup(e.elseE, gk)
}

func (s *selectStmt) resolve() {
	seen := map[string]bool{}
	off := 0
	for _, src := range s.sources {
		tab, ok := tables[src.tname]
		if !ok {
			throw("NAME")
		}
		if seen[src.alias] {
			throw("NAME")
		}
		seen[src.alias] = true
		src.tab = tab
		src.off = off
		off += len(tab.cols)
	}
	s.width = off

	for k := 1; k < len(s.sources); k++ {
		resolveExpr(s.sources[k].on, s.sources[:k+1])
	}
	resolveExpr(s.where, s.sources)
	for _, g := range s.groupBy {
		resolveExpr(g, s.sources)
	}
	if s.star {
		for _, src := range s.sources {
			for j, c := range src.tab.cols {
				e := &Expr{kind: eCol, name: c, idx: src.off + j, key: c}
				s.items = append(s.items, &selItem{expr: e, isCol: true, colName: c})
			}
		}
	} else {
		for _, it := range s.items {
			resolveExpr(it.expr, s.sources)
		}
	}
	resolveExpr(s.having, s.sources)

	for _, k := range s.orderBy {
		if k.expr.kind == eLit && k.expr.posLit {
			n := k.expr.val.i
			if n < 1 || n > int64(len(s.items)) {
				throw("NAME")
			}
			k.itemIdx = int(n - 1)
			continue
		}
		if k.expr.kind == eCol && k.expr.qual == "" {
			for i, it := range s.items {
				if (it.hasAlias && it.alias == k.expr.name) || (it.isCol && it.colName == k.expr.name) {
					k.itemIdx = i
					break
				}
			}
			if k.itemIdx >= 0 {
				continue
			}
		}
		resolveExpr(k.expr, s.sources)
	}

	if s.distinct {
		for _, k := range s.orderBy {
			if k.itemIdx < 0 {
				throw("NAME")
			}
		}
	}

	grouped := len(s.groupBy) > 0 || hasAgg(s.having)
	for _, it := range s.items {
		if hasAgg(it.expr) {
			grouped = true
		}
	}
	for _, k := range s.orderBy {
		if k.itemIdx < 0 && hasAgg(k.expr) {
			grouped = true
		}
	}
	s.grouped = grouped
	if grouped {
		gk := map[string]bool{}
		for _, g := range s.groupBy {
			gk[g.key] = true
		}
		for _, it := range s.items {
			checkGroup(it.expr, gk)
		}
		checkGroup(s.having, gk)
		for _, k := range s.orderBy {
			if k.itemIdx < 0 {
				checkGroup(k.expr, gk)
			}
		}
	}
}

// ===================== evaluation =====================

type group struct {
	rows  [][]Value
	cache []Value
	done  []bool
}

func newGroup(rows [][]Value, n int) *group {
	return &group{rows: rows, cache: make([]Value, n), done: make([]bool, n)}
}

type evalCtx struct {
	row []Value
	grp *group
}

func arith(op string, a, b int64) Value {
	switch op {
	case "+":
		r := a + b
		if ((a ^ r) & (b ^ r)) < 0 {
			throw("VALUE")
		}
		return intVal(r)
	case "-":
		r := a - b
		if ((a ^ b) & (a ^ r)) < 0 {
			throw("VALUE")
		}
		return intVal(r)
	case "*":
		if a == 0 || b == 0 {
			return intVal(0)
		}
		if (a == -1 && b == math.MinInt64) || (b == -1 && a == math.MinInt64) {
			throw("VALUE")
		}
		r := a * b
		if r/b != a {
			throw("VALUE")
		}
		return intVal(r)
	case "/":
		if b == 0 {
			return nullVal
		}
		if a == math.MinInt64 && b == -1 {
			throw("VALUE")
		}
		return intVal(a / b)
	case "%":
		if b == 0 {
			return nullVal
		}
		if b == -1 {
			return intVal(0)
		}
		return intVal(a % b)
	}
	throw("SYNTAX")
	return nullVal
}

func asciiUpper(s string) string {
	b := []byte(s)
	for i, c := range b {
		if c >= 'a' && c <= 'z' {
			b[i] = c - 32
		}
	}
	return string(b)
}

// likeMatch: % matches any sequence, _ exactly one code point.
func likeMatch(s, pat string) bool {
	sr := []rune(s)
	pr := []rune(pat)
	i, j := 0, 0
	star, mark := -1, 0
	for i < len(sr) {
		if j < len(pr) && pr[j] == '%' {
			star = j
			mark = i
			j++
		} else if j < len(pr) && (pr[j] == '_' || pr[j] == sr[i]) {
			i++
			j++
		} else if star >= 0 {
			j = star + 1
			mark++
			i = mark
		} else {
			return false
		}
	}
	for j < len(pr) && pr[j] == '%' {
		j++
	}
	return j == len(pr)
}

// aggValue computes an aggregate over the group (cached per group).
func aggValue(e *Expr, g *group) Value {
	if g == nil {
		return nullVal
	}
	if g.done[e.idx] {
		return g.cache[e.idx]
	}
	var res Value
	switch e.name {
	case "COUNT":
		if e.star {
			res = intVal(int64(len(g.rows)))
		} else {
			seen := map[string]bool{}
			var cnt int64
			for _, r := range g.rows {
				v := eval(e.args[0], &evalCtx{row: r})
				if v.kind == vNull {
					continue
				}
				if e.distinct {
					var sb strings.Builder
					appendKey(&sb, v)
					k := sb.String()
					if seen[k] {
						continue
					}
					seen[k] = true
				}
				cnt++
			}
			res = intVal(cnt)
		}
	case "SUM":
		sum := new(big.Int)
		any := false
		for _, r := range g.rows {
			v := eval(e.args[0], &evalCtx{row: r})
			if v.kind == vNull {
				continue
			}
			if v.kind == vText {
				throw("VALUE")
			}
			any = true
			sum.Add(sum, big.NewInt(v.i))
		}
		if !any {
			res = nullVal
		} else {
			if !sum.IsInt64() {
				throw("VALUE")
			}
			res = intVal(sum.Int64())
		}
	case "MIN", "MAX":
		any := false
		var best Value
		for _, r := range g.rows {
			v := eval(e.args[0], &evalCtx{row: r})
			if v.kind == vNull {
				continue
			}
			if !any {
				best = v
				any = true
				continue
			}
			c := compareVals(v, best)
			if (e.name == "MIN" && c < 0) || (e.name == "MAX" && c > 0) {
				best = v
			}
		}
		if any {
			res = best
		} else {
			res = nullVal
		}
	}
	g.done[e.idx] = true
	g.cache[e.idx] = res
	return res
}

func eval(e *Expr, c *evalCtx) Value {
	switch e.kind {
	case eLit:
		return e.val
	case eCol:
		if c.row == nil {
			return nullVal
		}
		return c.row[e.idx]
	case eParen:
		return eval(e.args[0], c)
	case eNeg:
		v := eval(e.args[0], c)
		if v.kind == vNull {
			return nullVal
		}
		if v.kind == vText || v.i == math.MinInt64 {
			throw("VALUE")
		}
		return intVal(-v.i)
	case eArith:
		a := eval(e.args[0], c)
		b := eval(e.args[1], c)
		if a.kind == vNull || b.kind == vNull {
			return nullVal
		}
		if e.op == "||" {
			return textVal(toText(a) + toText(b))
		}
		if a.kind == vText || b.kind == vText {
			throw("VALUE")
		}
		return arith(e.op, a.i, b.i)
	case eCmp:
		a := eval(e.args[0], c)
		b := eval(e.args[1], c)
		return triVal(cmpTri(e.op, a, b))
	case eIsNull:
		v := eval(e.args[0], c)
		isn := v.kind == vNull
		if e.neg {
			isn = !isn
		}
		return boolVal(isn)
	case eIn:
		x := eval(e.args[0], c)
		list := make([]Value, len(e.args)-1)
		for i, a := range e.args[1:] {
			list[i] = eval(a, c)
		}
		t := tUnknown
		if x.kind != vNull {
			found, sawNull := false, false
			for _, v := range list {
				if v.kind == vNull {
					sawNull = true
				} else if compareVals(x, v) == 0 {
					found = true
					break
				}
			}
			if found {
				t = tTrue
			} else if sawNull {
				t = tUnknown
			} else {
				t = tFalse
			}
		}
		if e.neg {
			t = not3(t)
		}
		return triVal(t)
	case eBetween:
		x := eval(e.args[0], c)
		lo := eval(e.args[1], c)
		hi := eval(e.args[2], c)
		t := and3(cmpTri(">=", x, lo), cmpTri("<=", x, hi))
		if e.neg {
			t = not3(t)
		}
		return triVal(t)
	case eLike:
		x := eval(e.args[0], c)
		pat := eval(e.args[1], c)
		t := tUnknown
		if x.kind != vNull && pat.kind != vNull {
			t = tFalse
			if likeMatch(toText(x), toText(pat)) {
				t = tTrue
			}
		}
		if e.neg {
			t = not3(t)
		}
		return triVal(t)
	case eNot:
		return triVal(not3(truthOf(eval(e.args[0], c))))
	case eAnd:
		a := truthOf(eval(e.args[0], c))
		b := truthOf(eval(e.args[1], c))
		return triVal(and3(a, b))
	case eOr:
		a := truthOf(eval(e.args[0], c))
		b := truthOf(eval(e.args[1], c))
		return triVal(or3(a, b))
	case eFunc:
		switch e.name {
		case "COALESCE":
			for _, a := range e.args {
				v := eval(a, c)
				if v.kind != vNull {
					return v
				}
			}
			return nullVal
		case "LENGTH":
			v := eval(e.args[0], c)
			switch v.kind {
			case vNull:
				return nullVal
			case vInt:
				return intVal(int64(len(strconv.FormatInt(v.i, 10))))
			}
			return intVal(int64(utf8.RuneCountInString(v.s)))
		case "UPPER":
			v := eval(e.args[0], c)
			if v.kind == vNull {
				return nullVal
			}
			return textVal(asciiUpper(toText(v)))
		case "ABS":
			v := eval(e.args[0], c)
			if v.kind == vNull {
				return nullVal
			}
			if v.kind == vText || v.i == math.MinInt64 {
				throw("VALUE")
			}
			if v.i < 0 {
				return intVal(-v.i)
			}
			return v
		}
		return nullVal
	case eAgg:
		return aggValue(e, c.grp)
	case eCase:
		for i := 0; i+1 < len(e.args); i += 2 {
			if truthOf(eval(e.args[i], c)) == tTrue {
				return eval(e.args[i+1], c)
			}
		}
		if e.elseE != nil {
			return eval(e.elseE, c)
		}
		return nullVal
	}
	return nullVal
}

// buildRows makes the joined rows; each row holds all columns of all sources.
func buildRows(s *selectStmt) [][]Value {
	W := s.width
	first := s.sources[0]
	cur := make([][]Value, 0, len(first.tab.rows))
	for _, r := range first.tab.rows {
		row := make([]Value, W)
		copy(row[first.off:], r)
		cur = append(cur, row)
	}
	for k := 1; k < len(s.sources); k++ {
		src := s.sources[k]
		var next [][]Value
		for _, L := range cur {
			matched := false
			for _, R := range src.tab.rows {
				cand := make([]Value, W)
				copy(cand, L)
				copy(cand[src.off:], R)
				if truthOf(eval(src.on, &evalCtx{row: cand})) == tTrue {
					next = append(next, cand)
					matched = true
				}
			}
			if !matched && src.left {
				next = append(next, L)
			}
		}
		cur = next
	}
	return cur
}

func execSelect(s *selectStmt) string {
	s.resolve()
	rows := buildRows(s)

	// WHERE, then grouping; ctxs holds one evaluation context per row/group.
	var ctxs []*evalCtx
	if s.grouped {
		var kept [][]Value
		for _, r := range rows {
			if s.where != nil && truthOf(eval(s.where, &evalCtx{row: r})) != tTrue {
				continue
			}
			kept = append(kept, r)
		}
		if len(s.groupBy) == 0 {
			var rep []Value
			if len(kept) > 0 {
				rep = kept[0]
			}
			ctxs = append(ctxs, &evalCtx{row: rep, grp: newGroup(kept, s.nAggs)})
		} else {
			index := map[string]int{}
			var groups []*group
			var reps [][]Value
			for _, r := range kept {
				rc := &evalCtx{row: r}
				var sb strings.Builder
				for _, ge := range s.groupBy {
					appendKey(&sb, eval(ge, rc))
				}
				k := sb.String()
				gi, ok := index[k]
				if !ok {
					gi = len(groups)
					index[k] = gi
					groups = append(groups, newGroup(nil, s.nAggs))
					reps = append(reps, r)
				}
				groups[gi].rows = append(groups[gi].rows, r)
			}
			for i, g := range groups {
				ctxs = append(ctxs, &evalCtx{row: reps[i], grp: g})
			}
		}
	} else {
		for _, r := range rows {
			c := &evalCtx{row: r}
			if s.where != nil && truthOf(eval(s.where, c)) != tTrue {
				continue
			}
			ctxs = append(ctxs, c)
		}
	}

	if s.having != nil {
		var kept []*evalCtx
		for _, c := range ctxs {
			if truthOf(eval(s.having, c)) == tTrue {
				kept = append(kept, c)
			}
		}
		ctxs = kept
	}

	// items
	outs := make([][]Value, len(ctxs))
	for i, c := range ctxs {
		vals := make([]Value, len(s.items))
		for j, it := range s.items {
			vals[j] = eval(it.expr, c)
		}
		outs[i] = vals
	}

	// DISTINCT
	if s.distinct {
		seen := map[string]bool{}
		var nOuts [][]Value
		var nCtxs []*evalCtx
		for i, vals := range outs {
			var sb strings.Builder
			for _, v := range vals {
				appendKey(&sb, v)
			}
			k := sb.String()
			if seen[k] {
				continue
			}
			seen[k] = true
			nOuts = append(nOuts, vals)
			nCtxs = append(nCtxs, ctxs[i])
		}
		outs, ctxs = nOuts, nCtxs
	}

	// ORDER BY
	if len(s.orderBy) > 0 {
		type sortRow struct {
			keys []Value
			out  []Value
		}
		srs := make([]sortRow, len(outs))
		for i := range outs {
			keys := make([]Value, len(s.orderBy))
			for j, k := range s.orderBy {
				if k.itemIdx >= 0 {
					keys[j] = outs[i][k.itemIdx]
				} else {
					keys[j] = eval(k.expr, ctxs[i])
				}
			}
			srs[i] = sortRow{keys: keys, out: outs[i]}
		}
		sort.SliceStable(srs, func(a, b int) bool {
			for j, k := range s.orderBy {
				c := cmpNullable(srs[a].keys[j], srs[b].keys[j])
				if k.desc {
					c = -c
				}
				if c != 0 {
					return c < 0
				}
			}
			return false
		})
		outs = make([][]Value, len(srs))
		for i := range srs {
			outs[i] = srs[i].out
		}
	}

	// LIMIT / OFFSET
	if s.hasLimit {
		n := int64(len(outs))
		off := s.offset
		if off > n {
			off = n
		}
		lim := s.limit
		if lim > n-off {
			lim = n - off
		}
		outs = outs[int(off) : int(off)+int(lim)]
	}

	var sb strings.Builder
	for _, vals := range outs {
		for j, v := range vals {
			if j > 0 {
				sb.WriteByte('|')
			}
			sb.WriteString(valString(v))
		}
		sb.WriteByte('\n')
	}
	sb.WriteString("(" + strconv.Itoa(len(outs)) + " rows)\n")
	return sb.String()
}

// ===================== driver =====================

// runStatement executes one input line and returns its output text.
func runStatement(line string) (out string) {
	defer func() {
		if r := recover(); r != nil {
			if se, ok := r.(sqlErr); ok {
				out = "ERROR " + se.kind + "\n"
			} else {
				out = "ERROR VALUE\n"
			}
		}
	}()
	p := &parser{toks: lex(line)}
	if p.peek().kind == tkEOF {
		return ""
	}
	t := p.peek()
	if t.kind == tkKW {
		switch t.text {
		case "TABLE":
			p.pos++
			name := p.ident()
			p.expectSym("(")
			cols := []string{p.ident()}
			for p.isSym(",") {
				p.pos++
				cols = append(cols, p.ident())
			}
			p.expectSym(")")
			p.expectEOF()
			tables[name] = &Table{cols: cols}
			return ""
		case "INSERT":
			p.pos++
			name := p.ident()
			p.expectKW("VALUES")
			tab, ok := tables[name]
			if !ok {
				throw("NAME")
			}
			for {
				p.expectSym("(")
				row := []Value{parseLit(p)}
				for p.isSym(",") {
					p.pos++
					row = append(row, parseLit(p))
				}
				p.expectSym(")")
				tab.rows = append(tab.rows, row)
				if p.isSym(",") {
					p.pos++
					continue
				}
				break
			}
			p.expectEOF()
			return ""
		case "SELECT":
			s := p.parseSelect()
			return execSelect(s)
		}
	}
	throw("SYNTAX")
	return ""
}

func main() {
	reader := bufio.NewReaderSize(os.Stdin, 1<<20)
	writer := bufio.NewWriterSize(os.Stdout, 1<<20)
	defer writer.Flush()
	for {
		line, err := reader.ReadString('\n')
		if len(line) > 0 {
			line = strings.TrimRight(line, "\r\n")
			if strings.TrimSpace(line) != "" {
				writer.WriteString(runStatement(line))
			}
		}
		if err != nil {
			break
		}
	}
}
