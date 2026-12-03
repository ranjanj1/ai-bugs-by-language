// Spreadsheet evaluator: reads commands from standard input and writes the
// requested values to standard output.
package main

import (
	"bufio"
	"math/big"
	"os"
	"sort"
	"strconv"
	"strings"
	"unicode/utf8"
)

// ---------------------------------------------------------------------------
// Values
// ---------------------------------------------------------------------------

type kind uint8

const (
	kEmpty kind = iota
	kNum
	kText
	kBool
	kErr
)

type errCode uint8

const (
	eNone errCode = iota
	eNum
	eValue
	eDiv0
	eSyntax
	eCycle
)

var errNames = [...]string{"", "#NUM!", "#VALUE!", "#DIV/0!", "#SYNTAX!", "#CYCLE!"}

type value struct {
	k kind
	n int64  // number, or 1/0 for truth values
	s string // text
	e errCode
}

var emptyV = value{}

func numV(n int64) value   { return value{k: kNum, n: n} }
func textV(s string) value { return value{k: kText, s: s} }
func errV(e errCode) value { return value{k: kErr, e: e} }

func boolV(b bool) value {
	if b {
		return value{k: kBool, n: 1}
	}
	return value{k: kBool}
}

// fromBig turns an exact integer into a number, or #NUM! if it does not fit
// in 64 bits.
func fromBig(b *big.Int) value {
	if b.IsInt64() {
		return numV(b.Int64())
	}
	return errV(eNum)
}

func allDigits(s string) bool {
	if len(s) == 0 {
		return false
	}
	for i := 0; i < len(s); i++ {
		if s[i] < '0' || s[i] > '9' {
			return false
		}
	}
	return true
}

// toNum converts a value to a number as arithmetic does.
func toNum(v value) (int64, errCode) {
	switch v.k {
	case kEmpty:
		return 0, eNone
	case kNum, kBool:
		return v.n, eNone
	case kText:
		if !allDigits(strings.TrimPrefix(v.s, "-")) {
			return 0, eValue
		}
		n, err := strconv.ParseInt(v.s, 10, 64)
		if err != nil {
			return 0, eNum
		}
		return n, eNone
	}
	return 0, v.e
}

// toText converts a non-error value to text.
func toText(v value) string {
	switch v.k {
	case kNum:
		return strconv.FormatInt(v.n, 10)
	case kText:
		return v.s
	case kBool:
		if v.n != 0 {
			return "TRUE"
		}
		return "FALSE"
	}
	return ""
}

// valueText is how a value is printed by GET and DUMP.
func valueText(v value) string {
	if v.k == kErr {
		return errNames[v.e]
	}
	return toText(v)
}

// truth converts a value to a truth value as IF, AND, OR and NOT do.
func truth(v value) (bool, errCode) {
	switch v.k {
	case kBool, kNum:
		return v.n != 0, eNone
	case kEmpty:
		return false, eNone
	case kText:
		return false, eValue
	}
	return false, v.e
}

func zeroLike(k kind) value {
	switch k {
	case kNum:
		return numV(0)
	case kText:
		return textV("")
	}
	return boolV(false)
}

// kindRank orders kinds: number < text < truth value.
func kindRank(k kind) int {
	switch k {
	case kNum:
		return 0
	case kText:
		return 1
	}
	return 2
}

// compareV orders two non-error values.
func compareV(a, b value) int {
	if a.k == kEmpty && b.k == kEmpty {
		return 0
	}
	if a.k == kEmpty {
		a = zeroLike(b.k)
	}
	if b.k == kEmpty {
		b = zeroLike(a.k)
	}
	if a.k != b.k {
		return kindRank(a.k) - kindRank(b.k)
	}
	if a.k == kText {
		return strings.Compare(a.s, b.s)
	}
	switch {
	case a.n < b.n:
		return -1
	case a.n > b.n:
		return 1
	}
	return 0
}

// ---------------------------------------------------------------------------
// Cell names. A cell key is row<<10 | column, so ascending keys are in
// row-major order (row first, then column).
// ---------------------------------------------------------------------------

func isDigit(c byte) bool  { return c >= '0' && c <= '9' }
func isUpper(c byte) bool  { return c >= 'A' && c <= 'Z' }
func isLetter(c byte) bool { return isUpper(c) || (c >= 'a' && c <= 'z') }

// colIndex maps capital letters (A=0, Z=25, AA=26, ..., ZZ=701) to an index.
func colIndex(letters string) int {
	v := 0
	for i := 0; i < len(letters); i++ {
		v = v*26 + int(letters[i]-'A') + 1
	}
	return v - 1
}

func colName(col int) string {
	var buf []byte
	for n := col + 1; n > 0; n /= 26 {
		n--
		buf = append([]byte{byte('A' + n%26)}, buf...)
	}
	return string(buf)
}

func cellName(key int) string {
	return colName(key&1023) + strconv.Itoa(key>>10)
}

func parseCellName(s string) (int, bool) {
	i := 0
	for i < len(s) && isUpper(s[i]) {
		i++
	}
	letters, digits := s[:i], s[i:]
	if len(letters) < 1 || len(letters) > 2 || !allDigits(digits) || len(digits) > 3 || digits[0] == '0' {
		return 0, false
	}
	row, _ := strconv.Atoi(digits)
	if row < 1 || row > 999 {
		return 0, false
	}
	return row<<10 | colIndex(letters), true
}

// ---------------------------------------------------------------------------
// Lexer
// ---------------------------------------------------------------------------

type tokKind uint8

const (
	tEOF tokKind = iota
	tNum
	tStr
	tCell
	tIdent
	tOp
	tLParen
	tRParen
	tComma
	tColon
)

type token struct {
	kind tokKind
	s    string // digits, string contents, identifier or operator
	key  int    // cell key for tCell
}

// lexFormula splits formula text into tokens. It reports false if the text
// contains something that cannot be a token.
func lexFormula(src string) ([]token, bool) {
	var out []token
	n := len(src)
	i := 0
	for {
		for i < n && (src[i] == ' ' || src[i] == '\t') {
			i++
		}
		if i >= n {
			return append(out, token{kind: tEOF}), true
		}
		c := src[i]
		switch {
		case isDigit(c):
			j := i
			for j < n && isDigit(src[j]) {
				j++
			}
			out = append(out, token{kind: tNum, s: src[i:j]})
			i = j
		case c == '"':
			var sb strings.Builder
			j := i + 1
			closed := false
			for j < n && !closed {
				if src[j] != '"' {
					sb.WriteByte(src[j])
					j++
				} else if j+1 < n && src[j+1] == '"' {
					sb.WriteByte('"')
					j += 2
				} else {
					closed = true
					j++
				}
			}
			if !closed {
				return nil, false
			}
			out = append(out, token{kind: tStr, s: sb.String()})
			i = j
		case isLetter(c):
			j := i
			for j < n && isLetter(src[j]) {
				j++
			}
			letters := src[i:j]
			k := j
			for k < n && isDigit(src[k]) {
				k++
			}
			if k == j {
				out = append(out, token{kind: tIdent, s: letters})
			} else {
				// Letters followed by digits must be a cell name.
				digits := src[j:k]
				if len(letters) > 2 || len(digits) > 3 || digits[0] == '0' {
					return nil, false
				}
				for x := 0; x < len(letters); x++ {
					if !isUpper(letters[x]) {
						return nil, false
					}
				}
				row, _ := strconv.Atoi(digits)
				if row < 1 || row > 999 {
					return nil, false
				}
				out = append(out, token{kind: tCell, key: row<<10 | colIndex(letters)})
			}
			i = k
		default:
			switch c {
			case '(':
				out = append(out, token{kind: tLParen})
			case ')':
				out = append(out, token{kind: tRParen})
			case ',':
				out = append(out, token{kind: tComma})
			case ':':
				out = append(out, token{kind: tColon})
			case '+', '-', '*', '/', '%', '^', '&', '=':
				out = append(out, token{kind: tOp, s: src[i : i+1]})
			case '<', '>':
				op := src[i : i+1]
				if i+1 < n && (src[i+1] == '=' || (c == '<' && src[i+1] == '>')) {
					op = src[i : i+2]
				}
				out = append(out, token{kind: tOp, s: op})
				i += len(op)
				continue
			default:
				return nil, false
			}
			i++
		}
	}
}

// ---------------------------------------------------------------------------
// Parser
// ---------------------------------------------------------------------------

type expr interface{}

type litNode struct{ v value }
type refNode struct{ key int }
type rangeNode struct{ r1, r2, c1, c2 int } // normalized corners
type unNode struct {
	op byte // '+' or '-'
	x  expr
}
type binNode struct {
	op   string
	l, r expr
}
type callNode struct {
	fn   string // upper case
	args []expr
}

type parseFail struct{}

type parser struct {
	toks []token
	pos  int
}

func (p *parser) peek() token { return p.toks[p.pos] }

func (p *parser) advance() token {
	t := p.toks[p.pos]
	if p.pos < len(p.toks)-1 {
		p.pos++
	}
	return t
}

func (p *parser) fail() { panic(parseFail{}) }

func (p *parser) isOp(ops ...string) bool {
	t := p.peek()
	if t.kind != tOp {
		return false
	}
	for _, o := range ops {
		if t.s == o {
			return true
		}
	}
	return false
}

// comparison: = <> < <= > >=   (lowest, left to right)
func (p *parser) parseComparison() expr {
	l := p.parseConcat()
	for p.isOp("=", "<>", "<", "<=", ">", ">=") {
		op := p.advance().s
		r := p.parseConcat()
		l = &binNode{op: op, l: l, r: r}
	}
	return l
}

// joining: &
func (p *parser) parseConcat() expr {
	l := p.parseAdd()
	for p.isOp("&") {
		p.advance()
		r := p.parseAdd()
		l = &binNode{op: "&", l: l, r: r}
	}
	return l
}

// sums: + -
func (p *parser) parseAdd() expr {
	l := p.parseMul()
	for p.isOp("+", "-") {
		op := p.advance().s
		r := p.parseMul()
		l = &binNode{op: op, l: l, r: r}
	}
	return l
}

// products: * / %
func (p *parser) parseMul() expr {
	l := p.parseUnary()
	for p.isOp("*", "/", "%") {
		op := p.advance().s
		r := p.parseUnary()
		l = &binNode{op: op, l: l, r: r}
	}
	return l
}

// sign: - + in front (may repeat)
func (p *parser) parseUnary() expr {
	if p.isOp("+", "-") {
		op := p.advance().s[0]
		return &unNode{op: op, x: p.parseUnary()}
	}
	return p.parsePower()
}

// power: ^ (right to left). The exponent may carry signs.
func (p *parser) parsePower() expr {
	b := p.parsePrimary()
	if p.isOp("^") {
		p.advance()
		e := p.parseUnary()
		return &binNode{op: "^", l: b, r: e}
	}
	return b
}

func (p *parser) parsePrimary() expr {
	t := p.advance()
	switch t.kind {
	case tNum:
		n, err := strconv.ParseInt(t.s, 10, 64)
		if err != nil {
			return &litNode{errV(eNum)}
		}
		return &litNode{numV(n)}
	case tStr:
		return &litNode{textV(t.s)}
	case tCell:
		if p.peek().kind == tColon {
			p.advance()
			t2 := p.advance()
			if t2.kind != tCell {
				p.fail()
			}
			return makeRange(t.key, t2.key)
		}
		return &refNode{key: t.key}
	case tIdent:
		if p.peek().kind == tLParen {
			p.advance()
			name := strings.ToUpper(t.s)
			args := p.parseArgs()
			if !validArity(name, len(args)) {
				p.fail()
			}
			return &callNode{fn: name, args: args}
		}
		switch strings.ToUpper(t.s) {
		case "TRUE":
			return &litNode{boolV(true)}
		case "FALSE":
			return &litNode{boolV(false)}
		}
	case tLParen:
		e := p.parseComparison()
		if p.advance().kind != tRParen {
			p.fail()
		}
		return e
	}
	p.fail()
	return nil
}

func (p *parser) parseArgs() []expr {
	var args []expr
	if p.peek().kind == tRParen {
		p.advance()
		return args
	}
	for {
		args = append(args, p.parseComparison())
		if p.peek().kind != tComma {
			break
		}
		p.advance()
	}
	if p.advance().kind != tRParen {
		p.fail()
	}
	return args
}

func makeRange(a, b int) *rangeNode {
	ra, ca := a>>10, a&1023
	rb, cb := b>>10, b&1023
	return &rangeNode{
		r1: min(ra, rb), r2: max(ra, rb),
		c1: min(ca, cb), c2: max(ca, cb),
	}
}

func validArity(name string, n int) bool {
	switch name {
	case "SUM", "MIN", "MAX", "COUNT", "AND", "OR":
		return n >= 1
	case "TEXTJOIN":
		return n >= 2
	case "IF":
		return n == 2 || n == 3
	case "IFERROR":
		return n == 2
	case "NOT", "ABS", "LEN", "UPPER":
		return n == 1
	case "MID":
		return n == 3
	}
	return false
}

// rangeAllowed reports whether argument i of the named function may be a range.
func rangeAllowed(fn string, i int) bool {
	switch fn {
	case "SUM", "MIN", "MAX", "COUNT":
		return true
	case "TEXTJOIN":
		return i >= 1
	}
	return false
}

// rangesOK reports whether every range sits directly in an allowed argument.
func rangesOK(e expr) bool {
	switch x := e.(type) {
	case *rangeNode:
		return false
	case *unNode:
		return rangesOK(x.x)
	case *binNode:
		return rangesOK(x.l) && rangesOK(x.r)
	case *callNode:
		for i, a := range x.args {
			if _, ok := a.(*rangeNode); ok {
				if !rangeAllowed(x.fn, i) {
					return false
				}
				continue
			}
			if !rangesOK(a) {
				return false
			}
		}
	}
	return true
}

// parseFormula parses the text after '='. ok is false for a syntax error.
func parseFormula(src string) (root expr, ok bool) {
	toks, good := lexFormula(src)
	if !good {
		return nil, false
	}
	p := &parser{toks: toks}
	defer func() {
		if r := recover(); r != nil {
			if _, isFail := r.(parseFail); !isFail {
				panic(r)
			}
			root, ok = nil, false
		}
	}()
	root = p.parseComparison()
	if p.peek().kind != tEOF {
		return nil, false
	}
	if !rangesOK(root) {
		return nil, false
	}
	return root, true
}

// ---------------------------------------------------------------------------
// Sheet state and evaluation
// ---------------------------------------------------------------------------

type cell struct {
	lit    bool  // literal content; val holds the value
	val    value //
	synErr bool  // formula that does not parse
	root   expr  // parsed formula
}

// nodeState is the per-cell bookkeeping for the Tarjan strongly-connected-
// component search that finds cells on cycles. It is valid until the next SET.
type nodeState struct {
	visited, onStack, done, selfRef bool
	idx, low                        int
	val                             value
}

type sheet struct {
	cells   map[int]*cell
	states  map[int]*nodeState
	counter int
	tstack  []*nodeState
	cur     *nodeState // formula currently being evaluated
}

func makeCell(content string) *cell {
	if content[0] == '=' {
		root, ok := parseFormula(content[1:])
		if !ok {
			return &cell{synErr: true}
		}
		return &cell{root: root}
	}
	if allDigits(strings.TrimPrefix(content, "-")) {
		n, err := strconv.ParseInt(content, 10, 64)
		if err != nil {
			return &cell{lit: true, val: errV(eNum)}
		}
		return &cell{lit: true, val: numV(n)}
	}
	return &cell{lit: true, val: textV(content)}
}

func (s *sheet) set(key int, content string) {
	if content == "" {
		delete(s.cells, key)
	} else {
		s.cells[key] = makeCell(content)
	}
	// Any change can alter results, so drop all computed values.
	s.states = make(map[int]*nodeState)
}

// evalCell returns the value of a cell.
//
// Cells are evaluated depth-first. A read of a cell that is still being
// evaluated, or that belongs to a pending cycle, gives #CYCLE!. Tarjan's
// algorithm finds the strongly connected components; a cell is #CYCLE! exactly
// when it lies on a cycle, which is when its component has more than one cell
// or the cell refers to itself.
func (s *sheet) evalCell(key int) value {
	c := s.cells[key]
	if c == nil {
		return emptyV
	}
	if c.lit {
		return c.val
	}
	if c.synErr {
		return errV(eSyntax)
	}
	st := s.states[key]
	if st == nil {
		st = &nodeState{}
		s.states[key] = st
	}
	if st.done {
		return st.val
	}
	if st.visited {
		if st.onStack && s.cur != nil {
			if st == s.cur {
				st.selfRef = true
			}
			if st.idx < s.cur.low {
				s.cur.low = st.idx
			}
		}
		return errV(eCycle)
	}

	st.visited = true
	st.onStack = true
	st.idx = s.counter
	st.low = s.counter
	s.counter++
	s.tstack = append(s.tstack, st)

	parent := s.cur
	s.cur = st
	raw := s.eval(c.root)
	s.cur = parent

	if st.low == st.idx {
		// st is the root of its component: pop the component.
		cyc := st.selfRef
		var members []*nodeState
		for {
			top := s.tstack[len(s.tstack)-1]
			s.tstack = s.tstack[:len(s.tstack)-1]
			top.onStack = false
			members = append(members, top)
			if top == st {
				break
			}
		}
		if len(members) > 1 {
			cyc = true
		}
		v := raw
		if cyc {
			v = errV(eCycle)
		} else if v.k == kEmpty {
			v = numV(0) // a formula whose final result is empty is 0
		}
		for _, m := range members {
			m.done = true
			m.val = v
		}
		return v
	}
	// st belongs to a component whose root is still being evaluated, so it
	// is on a cycle and its final value is #CYCLE!.
	if parent != nil && st.low < parent.low {
		parent.low = st.low
	}
	return errV(eCycle)
}

func (s *sheet) eval(e expr) value {
	switch x := e.(type) {
	case *litNode:
		return x.v
	case *refNode:
		return s.evalCell(x.key)
	case *unNode:
		v := s.eval(x.x)
		if v.k == kErr {
			return v
		}
		n, err := toNum(v)
		if err != eNone {
			return errV(err)
		}
		if x.op == '+' {
			return numV(n)
		}
		return fromBig(new(big.Int).Neg(big.NewInt(n)))
	case *binNode:
		return s.evalBin(x)
	case *callNode:
		return s.evalCall(x)
	}
	return errV(eSyntax)
}

func (s *sheet) evalBin(x *binNode) value {
	l := s.eval(x.l)
	r := s.eval(x.r)
	if l.k == kErr {
		return l
	}
	if r.k == kErr {
		return r
	}
	switch x.op {
	case "=":
		return boolV(compareV(l, r) == 0)
	case "<>":
		return boolV(compareV(l, r) != 0)
	case "<":
		return boolV(compareV(l, r) < 0)
	case "<=":
		return boolV(compareV(l, r) <= 0)
	case ">":
		return boolV(compareV(l, r) > 0)
	case ">=":
		return boolV(compareV(l, r) >= 0)
	case "&":
		return textV(toText(l) + toText(r))
	}
	a, err := toNum(l)
	if err != eNone {
		return errV(err)
	}
	b, err := toNum(r)
	if err != eNone {
		return errV(err)
	}
	return arith(x.op, a, b)
}

// floorDiv returns floor(A/B) exactly. B must not be zero.
func floorDiv(A, B *big.Int) *big.Int {
	q, m := new(big.Int).QuoRem(A, B, new(big.Int))
	if m.Sign() != 0 && (A.Sign() < 0) != (B.Sign() < 0) {
		q.Sub(q, big.NewInt(1))
	}
	return q
}

func arith(op string, a, b int64) value {
	A := big.NewInt(a)
	B := big.NewInt(b)
	switch op {
	case "+":
		return fromBig(new(big.Int).Add(A, B))
	case "-":
		return fromBig(new(big.Int).Sub(A, B))
	case "*":
		return fromBig(new(big.Int).Mul(A, B))
	case "/":
		if b == 0 {
			return errV(eDiv0)
		}
		return fromBig(floorDiv(A, B))
	case "%":
		if b == 0 {
			return errV(eDiv0)
		}
		r := new(big.Int).Mul(B, floorDiv(A, B))
		r.Sub(A, r)
		return fromBig(r)
	case "^":
		return power(a, b)
	}
	return errV(eSyntax)
}

func power(a, b int64) value {
	if b < 0 {
		return errV(eNum)
	}
	if a == 0 {
		if b == 0 {
			return numV(1)
		}
		return numV(0)
	}
	if a == 1 {
		return numV(1)
	}
	if a == -1 {
		if b%2 == 0 {
			return numV(1)
		}
		return numV(-1)
	}
	if b > 63 {
		return errV(eNum) // |a| >= 2 cannot stay in 64 bits
	}
	A := big.NewInt(a)
	r := big.NewInt(1)
	for i := int64(0); i < b; i++ {
		r.Mul(r, A)
	}
	return fromBig(r)
}

// item is one value taken from an argument. ref marks values that came from a
// range or a bare cell name, which SUM, MIN, MAX and COUNT treat differently.
type item struct {
	v   value
	ref bool
}

// gather evaluates every argument, expanding ranges in row-major order.
func (s *sheet) gather(args []expr) []item {
	var items []item
	for _, a := range args {
		switch x := a.(type) {
		case *rangeNode:
			s.forRange(x, func(v value) {
				items = append(items, item{v: v, ref: true})
			})
		case *refNode:
			items = append(items, item{v: s.evalCell(x.key), ref: true})
		default:
			items = append(items, item{v: s.eval(a), ref: false})
		}
	}
	return items
}

// forRange visits the non-empty cells of a range in row-major order.
func (s *sheet) forRange(r *rangeNode, visit func(value)) {
	area := (r.r2 - r.r1 + 1) * (r.c2 - r.c1 + 1)
	if area <= len(s.cells) {
		for row := r.r1; row <= r.r2; row++ {
			for col := r.c1; col <= r.c2; col++ {
				key := row<<10 | col
				if s.cells[key] != nil {
					visit(s.evalCell(key))
				}
			}
		}
		return
	}
	var keys []int
	for key := range s.cells {
		row, col := key>>10, key&1023
		if row >= r.r1 && row <= r.r2 && col >= r.c1 && col <= r.c2 {
			keys = append(keys, key)
		}
	}
	sort.Ints(keys)
	for _, key := range keys {
		visit(s.evalCell(key))
	}
}

// numericItem gives the number an item contributes to SUM, MIN, MAX and COUNT.
// ok is false if the item contributes nothing; e is set if an expression
// cannot be turned into a number.
func numericItem(it item) (n int64, ok bool, e errCode) {
	if it.ref {
		if it.v.k == kNum {
			return it.v.n, true, eNone
		}
		return 0, false, eNone
	}
	n, e = toNum(it.v)
	if e != eNone {
		return 0, false, e
	}
	return n, true, eNone
}

func (s *sheet) evalAgg(fn string, args []expr) value {
	items := s.gather(args)
	if fn != "COUNT" {
		for _, it := range items {
			if it.v.k == kErr {
				return it.v
			}
		}
	}
	switch fn {
	case "SUM":
		total := new(big.Int)
		for _, it := range items {
			n, ok, e := numericItem(it)
			if e != eNone {
				return errV(e)
			}
			if ok {
				total.Add(total, big.NewInt(n))
			}
		}
		return fromBig(total)
	case "MIN", "MAX":
		var best int64
		have := false
		for _, it := range items {
			n, ok, e := numericItem(it)
			if e != eNone {
				return errV(e)
			}
			if !ok {
				continue
			}
			if !have || (fn == "MIN" && n < best) || (fn == "MAX" && n > best) {
				best = n
			}
			have = true
		}
		return numV(best)
	case "COUNT":
		count := int64(0)
		for _, it := range items {
			if _, ok, _ := numericItem(it); ok {
				count++
			}
		}
		return numV(count)
	}
	return errV(eSyntax)
}

func (s *sheet) evalMid(args []expr) value {
	t := s.eval(args[0])
	st := s.eval(args[1])
	cn := s.eval(args[2])
	for _, v := range []value{t, st, cn} {
		if v.k == kErr {
			return v
		}
	}
	start, err := toNum(st)
	if err != eNone {
		return errV(err)
	}
	count, err := toNum(cn)
	if err != eNone {
		return errV(err)
	}
	if start < 1 || count < 0 {
		return errV(eValue)
	}
	runes := []rune(toText(t))
	n := int64(len(runes))
	s0 := start - 1
	if s0 >= n {
		return textV("")
	}
	if rem := n - s0; count > rem {
		count = rem
	}
	return textV(string(runes[int(s0) : int(s0+count)]))
}

func (s *sheet) evalTextJoin(args []expr) value {
	sep := s.eval(args[0])
	items := s.gather(args[1:])
	if sep.k == kErr {
		return sep
	}
	for _, it := range items {
		if it.v.k == kErr {
			return it.v
		}
	}
	var parts []string
	for _, it := range items {
		if it.v.k != kEmpty {
			parts = append(parts, toText(it.v))
		}
	}
	return textV(strings.Join(parts, toText(sep)))
}

func asciiUpper(s string) string {
	b := []byte(s)
	for i, c := range b {
		if c >= 'a' && c <= 'z' {
			b[i] = c - 'a' + 'A'
		}
	}
	return string(b)
}

func (s *sheet) evalCall(c *callNode) value {
	switch c.fn {
	case "IF":
		b, err := truth(s.eval(c.args[0]))
		if err != eNone {
			return errV(err)
		}
		if b {
			return s.eval(c.args[1])
		}
		if len(c.args) == 3 {
			return s.eval(c.args[2])
		}
		return boolV(false)
	case "IFERROR":
		x := s.eval(c.args[0])
		if x.k != kErr {
			return x
		}
		return s.eval(c.args[1])
	case "AND", "OR":
		isAnd := c.fn == "AND"
		for _, a := range c.args {
			v := s.eval(a)
			if v.k == kErr {
				return v
			}
			b, err := truth(v)
			if err != eNone {
				return errV(err)
			}
			if isAnd && !b {
				return boolV(false)
			}
			if !isAnd && b {
				return boolV(true)
			}
		}
		return boolV(isAnd)
	case "NOT":
		v := s.eval(c.args[0])
		if v.k == kErr {
			return v
		}
		b, err := truth(v)
		if err != eNone {
			return errV(err)
		}
		return boolV(!b)
	case "ABS":
		v := s.eval(c.args[0])
		if v.k == kErr {
			return v
		}
		n, err := toNum(v)
		if err != eNone {
			return errV(err)
		}
		return fromBig(new(big.Int).Abs(big.NewInt(n)))
	case "LEN":
		v := s.eval(c.args[0])
		if v.k == kErr {
			return v
		}
		return numV(int64(utf8.RuneCountInString(toText(v))))
	case "UPPER":
		v := s.eval(c.args[0])
		if v.k == kErr {
			return v
		}
		return textV(asciiUpper(toText(v)))
	case "MID":
		return s.evalMid(c.args)
	case "TEXTJOIN":
		return s.evalTextJoin(c.args)
	case "SUM", "MIN", "MAX", "COUNT":
		return s.evalAgg(c.fn, c.args)
	}
	return errV(eSyntax)
}

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

func (s *sheet) process(line string, w *bufio.Writer) {
	switch {
	case strings.HasPrefix(line, "SET "):
		rest := line[4:]
		name, content := rest, ""
		if i := strings.IndexByte(rest, ' '); i >= 0 {
			name, content = rest[:i], rest[i+1:]
		}
		if key, ok := parseCellName(name); ok {
			s.set(key, content)
		}
	case strings.HasPrefix(line, "GET "):
		if key, ok := parseCellName(strings.TrimSpace(line[4:])); ok {
			w.WriteString(valueText(s.evalCell(key)))
			w.WriteByte('\n')
		}
	case strings.TrimSpace(line) == "DUMP":
		keys := make([]int, 0, len(s.cells))
		for key := range s.cells {
			keys = append(keys, key)
		}
		sort.Ints(keys)
		for _, key := range keys {
			w.WriteString(cellName(key))
			w.WriteString(": ")
			w.WriteString(valueText(s.evalCell(key)))
			w.WriteByte('\n')
		}
	}
}

func main() {
	reader := bufio.NewReaderSize(os.Stdin, 1<<16)
	w := bufio.NewWriterSize(os.Stdout, 1<<16)
	defer w.Flush()

	s := &sheet{cells: map[int]*cell{}, states: map[int]*nodeState{}}
	for {
		line, err := reader.ReadString('\n')
		if len(line) > 0 {
			line = strings.TrimSuffix(line, "\n")
			line = strings.TrimSuffix(line, "\r")
			s.process(line, w)
		}
		if err != nil {
			break
		}
	}
}
