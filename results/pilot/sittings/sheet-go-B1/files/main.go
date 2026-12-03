package main

import (
	"bufio"
	"io"
	"math"
	"math/bits"
	"os"
	"runtime/debug"
	"sort"
	"strconv"
	"strings"
	"unicode/utf8"
)

// ---------------------------------------------------------------- values

const (
	kEmpty = iota
	kNum
	kText
	kBool
	kErr
)

type Value struct {
	kind uint8
	n    int64  // number, or 0/1 for truth values
	s    string // text, or error name
}

var (
	errNum    = Value{kind: kErr, s: "#NUM!"}
	errSyntax = Value{kind: kErr, s: "#SYNTAX!"}
	errValue  = Value{kind: kErr, s: "#VALUE!"}
	errDiv    = Value{kind: kErr, s: "#DIV/0!"}
	errCycle  = Value{kind: kErr, s: "#CYCLE!"}
)

func num(n int64) Value   { return Value{kind: kNum, n: n} }
func text(s string) Value { return Value{kind: kText, s: s} }
func boolean(b bool) Value {
	if b {
		return Value{kind: kBool, n: 1}
	}
	return Value{kind: kBool}
}

// toText gives the textual form of any value (also used for printing).
func toText(v Value) string {
	switch v.kind {
	case kNum:
		return strconv.FormatInt(v.n, 10)
	case kText, kErr:
		return v.s
	case kBool:
		if v.n != 0 {
			return "TRUE"
		}
		return "FALSE"
	}
	return ""
}

// parseWhole parses the form -?[0-9]+. ok is false if s is not of that form.
func parseWhole(s string) (v Value, ok bool) {
	d := s
	if len(d) > 0 && d[0] == '-' {
		d = d[1:]
	}
	if len(d) == 0 {
		return Value{}, false
	}
	for i := 0; i < len(d); i++ {
		if d[i] < '0' || d[i] > '9' {
			return Value{}, false
		}
	}
	n, err := strconv.ParseInt(s, 10, 64)
	if err != nil {
		return errNum, true
	}
	return num(n), true
}

// toNum converts a non-error value to a number (or an error).
func toNum(v Value) Value {
	switch v.kind {
	case kNum, kErr:
		return v
	case kBool:
		return num(v.n)
	case kText:
		r, ok := parseWhole(v.s)
		if !ok {
			return errValue
		}
		return r
	}
	return num(0)
}

// toBool converts a value to a truth value (or an error).
func toBool(v Value) Value {
	switch v.kind {
	case kNum:
		return boolean(v.n != 0)
	case kBool, kErr:
		return v
	case kText:
		return errValue
	}
	return boolean(false)
}

// ---------------------------------------------------------------- cells

const (
	maxRow = 999
	maxCol = 26 + 26*26
)

type Cell struct {
	row, col int
	formula  *Node // nil for constants
	val      Value
	epoch    int64
	index    int
	low      int
	onStack  bool
	self     bool
}

var (
	grid     [(maxRow + 1) * (maxCol + 1)]*Cell
	rows     [maxRow + 1][]*Cell // sorted by column
	epoch    int64               = 1
	counter  int
	sccStack []*Cell
)

func pos(row, col int) int { return row*(maxCol+1) + col }

// parseCell parses a complete cell name.
func parseCell(s string) (row, col int, ok bool) {
	i := 0
	for i < len(s) && s[i] >= 'A' && s[i] <= 'Z' {
		if i >= 2 {
			return 0, 0, false
		}
		col = col*26 + int(s[i]-'A') + 1
		i++
	}
	d := s[i:]
	if i == 0 || len(d) < 1 || len(d) > 3 || d[0] == '0' {
		return 0, 0, false
	}
	for j := 0; j < len(d); j++ {
		if d[j] < '0' || d[j] > '9' {
			return 0, 0, false
		}
		row = row*10 + int(d[j]-'0')
	}
	return row, col, true
}

func cellName(row, col int) string {
	c := ""
	for col > 0 {
		col--
		c = string(rune('A'+col%26)) + c
		col /= 26
	}
	return c + strconv.Itoa(row)
}

func setCell(row, col int, content string) {
	epoch++
	p := pos(row, col)
	c := grid[p]
	list := rows[row]
	if content == "" {
		if c != nil {
			i := sort.Search(len(list), func(i int) bool { return list[i].col >= col })
			rows[row] = append(list[:i], list[i+1:]...)
			grid[p] = nil
		}
		return
	}
	if c == nil {
		c = &Cell{row: row, col: col}
		grid[p] = c
		i := sort.Search(len(list), func(i int) bool { return list[i].col >= col })
		list = append(list, nil)
		copy(list[i+1:], list[i:])
		list[i] = c
		rows[row] = list
	}
	c.formula = nil
	c.epoch = 0
	if content[0] == '=' {
		n := parseFormula(content[1:])
		if n == nil {
			c.val = errSyntax
		} else {
			c.formula = n
			c.val = Value{}
		}
		return
	}
	if v, ok := parseWhole(content); ok {
		c.val = v
	} else {
		c.val = text(content)
	}
}

// ---------------------------------------------------------------- parser

const (
	nConst = iota
	nRef
	nParenRef // a cell name in parentheses: not "just a cell name"
	nRange
	nSign
	nArith
	nJoin
	nCmp
	nCall
)

const (
	opEq = iota
	opNe
	opLt
	opLe
	opGt
	opGe
)

const (
	fSum = iota
	fMin
	fMax
	fCount
	fIf
	fIfError
	fAnd
	fOr
	fNot
	fAbs
	fLen
	fUpper
	fMid
	fTextJoin
)

type funcInfo struct {
	id       int
	min, max int
}

const many = 1 << 30

var funcs = map[string]funcInfo{
	"SUM":      {fSum, 1, many},
	"MIN":      {fMin, 1, many},
	"MAX":      {fMax, 1, many},
	"COUNT":    {fCount, 1, many},
	"IF":       {fIf, 2, 3},
	"IFERROR":  {fIfError, 2, 2},
	"AND":      {fAnd, 1, many},
	"OR":       {fOr, 1, many},
	"NOT":      {fNot, 1, 1},
	"ABS":      {fAbs, 1, 1},
	"LEN":      {fLen, 1, 1},
	"UPPER":    {fUpper, 1, 1},
	"MID":      {fMid, 3, 3},
	"TEXTJOIN": {fTextJoin, 2, many},
}

type Node struct {
	kind  uint8
	op    int
	a, b  *Node
	args  []*Node
	val   Value
	signs string
	pos   int
	rng   *Range
}

const (
	tEnd = iota
	tNum
	tStr
	tIdent
	tOp
)

type token struct {
	kind int
	s    string
}

func isAlpha(c byte) bool { return c >= 'A' && c <= 'Z' || c >= 'a' && c <= 'z' }
func isDigit(c byte) bool { return c >= '0' && c <= '9' }

func tokenize(s string) ([]token, bool) {
	var ts []token
	i := 0
	for i < len(s) {
		c := s[i]
		switch {
		case c == ' ':
			i++
		case isDigit(c):
			j := i
			for j < len(s) && isDigit(s[j]) {
				j++
			}
			ts = append(ts, token{tNum, s[i:j]})
			i = j
		case isAlpha(c):
			j := i
			for j < len(s) && (isAlpha(s[j]) || isDigit(s[j])) {
				j++
			}
			ts = append(ts, token{tIdent, s[i:j]})
			i = j
		case c == '"':
			var sb strings.Builder
			j := i + 1
			closed := false
			for j < len(s) {
				if s[j] == '"' {
					if j+1 < len(s) && s[j+1] == '"' {
						sb.WriteByte('"')
						j += 2
						continue
					}
					closed = true
					j++
					break
				}
				sb.WriteByte(s[j])
				j++
			}
			if !closed {
				return nil, false
			}
			ts = append(ts, token{tStr, sb.String()})
			i = j
		case c == '<' || c == '>':
			n := 1
			if i+1 < len(s) && (s[i+1] == '=' || c == '<' && s[i+1] == '>') {
				n = 2
			}
			ts = append(ts, token{tOp, s[i : i+n]})
			i += n
		case strings.IndexByte("=&+-*/%^(),:", c) >= 0:
			ts = append(ts, token{tOp, s[i : i+1]})
			i++
		default:
			return nil, false
		}
	}
	return append(ts, token{tEnd, ""}), true
}

type parser struct {
	ts []token
	i  int
}

// parseFormula returns nil on a syntax error.
func parseFormula(s string) *Node {
	ts, ok := tokenize(s)
	if !ok {
		return nil
	}
	p := &parser{ts: ts}
	n := p.comparison()
	if n == nil || p.ts[p.i].kind != tEnd {
		return nil
	}
	return n
}

func (p *parser) isOp(s string) bool {
	t := p.ts[p.i]
	return t.kind == tOp && t.s == s
}

func (p *parser) accept(s string) bool {
	if p.isOp(s) {
		p.i++
		return true
	}
	return false
}

// opIn returns the current token's text if it is one of the operators listed.
func (p *parser) opIn(ops ...string) string {
	t := p.ts[p.i]
	if t.kind == tOp {
		for _, o := range ops {
			if o == t.s {
				p.i++
				return o
			}
		}
	}
	return ""
}

func (p *parser) comparison() *Node {
	l := p.joining()
	for l != nil {
		o := p.opIn("=", "<>", "<", "<=", ">", ">=")
		if o == "" {
			return l
		}
		r := p.joining()
		if r == nil {
			return nil
		}
		op := opEq
		switch o {
		case "<>":
			op = opNe
		case "<":
			op = opLt
		case "<=":
			op = opLe
		case ">":
			op = opGt
		case ">=":
			op = opGe
		}
		l = &Node{kind: nCmp, op: op, a: l, b: r}
	}
	return nil
}

func (p *parser) joining() *Node {
	l := p.sums()
	for l != nil {
		if !p.accept("&") {
			return l
		}
		r := p.sums()
		if r == nil {
			return nil
		}
		l = &Node{kind: nJoin, a: l, b: r}
	}
	return nil
}

func (p *parser) sums() *Node {
	l := p.products()
	for l != nil {
		o := p.opIn("+", "-")
		if o == "" {
			return l
		}
		r := p.products()
		if r == nil {
			return nil
		}
		l = &Node{kind: nArith, op: int(o[0]), a: l, b: r}
	}
	return nil
}

func (p *parser) products() *Node {
	l := p.sign()
	for l != nil {
		o := p.opIn("*", "/", "%")
		if o == "" {
			return l
		}
		r := p.sign()
		if r == nil {
			return nil
		}
		l = &Node{kind: nArith, op: int(o[0]), a: l, b: r}
	}
	return nil
}

func (p *parser) sign() *Node {
	signs := ""
	for {
		o := p.opIn("+", "-")
		if o == "" {
			break
		}
		signs += o
	}
	n := p.power()
	if n == nil || signs == "" {
		return n
	}
	return &Node{kind: nSign, signs: signs, a: n}
}

func (p *parser) power() *Node {
	l := p.primary()
	if l == nil || !p.accept("^") {
		return l
	}
	r := p.sign()
	if r == nil {
		return nil
	}
	return &Node{kind: nArith, op: '^', a: l, b: r}
}

func (p *parser) primary() *Node {
	t := p.ts[p.i]
	switch t.kind {
	case tNum:
		p.i++
		v, _ := parseWhole(t.s)
		return &Node{kind: nConst, val: v}
	case tStr:
		p.i++
		return &Node{kind: nConst, val: text(t.s)}
	case tIdent:
		p.i++
		if row, col, ok := parseCell(t.s); ok {
			return &Node{kind: nRef, pos: pos(row, col)}
		}
		name := strings.ToUpper(t.s)
		if name == "TRUE" || name == "FALSE" {
			return &Node{kind: nConst, val: boolean(name == "TRUE")}
		}
		f, ok := funcs[name]
		if !ok || !p.accept("(") {
			return nil
		}
		return p.call(f)
	case tOp:
		if !p.accept("(") {
			return nil
		}
		n := p.comparison()
		if n == nil || !p.accept(")") {
			return nil
		}
		if n.kind == nRef {
			n.kind = nParenRef
		}
		return n
	}
	return nil
}

func (p *parser) call(f funcInfo) *Node {
	n := &Node{kind: nCall, op: f.id}
	if p.accept(")") {
		return nil // every function needs at least one argument
	}
	for {
		var a *Node
		ranges := f.id == fSum || f.id == fMin || f.id == fMax || f.id == fCount ||
			f.id == fTextJoin && len(n.args) > 0
		if ranges {
			a = p.rangeArg()
		}
		if a == nil {
			a = p.comparison()
		}
		if a == nil {
			return nil
		}
		n.args = append(n.args, a)
		if p.accept(",") {
			continue
		}
		if p.accept(")") {
			break
		}
		return nil
	}
	if len(n.args) < f.min || len(n.args) > f.max {
		return nil
	}
	return n
}

// rangeArg parses cell:cell if it is next, otherwise consumes nothing.
func (p *parser) rangeArg() *Node {
	if p.i+2 >= len(p.ts) {
		return nil
	}
	a, b, c := p.ts[p.i], p.ts[p.i+1], p.ts[p.i+2]
	if a.kind != tIdent || b.kind != tOp || b.s != ":" || c.kind != tIdent {
		return nil
	}
	r1, c1, ok1 := parseCell(a.s)
	r2, c2, ok2 := parseCell(c.s)
	if !ok1 || !ok2 {
		return nil
	}
	p.i += 3
	if r1 > r2 {
		r1, r2 = r2, r1
	}
	if c1 > c2 {
		c1, c2 = c2, c1
	}
	return &Node{kind: nRange, rng: internRange(rect{r1, c1, r2, c2})}
}

// ---------------------------------------------------------------- ranges

type rect struct{ r1, c1, r2, c2 int }

type agg struct {
	lo       uint64 // 128-bit sum
	hi       int64
	count    int64
	min, max int64
	err      string // first error
}

func (g *agg) add(n int64) {
	var carry uint64
	g.lo, carry = bits.Add64(g.lo, uint64(n), 0)
	g.hi += (n >> 63) + int64(carry)
	if g.count == 0 || n < g.min {
		g.min = n
	}
	if g.count == 0 || n > g.max {
		g.max = n
	}
	g.count++
}

func (g *agg) merge(o *agg) {
	if g.err == "" {
		g.err = o.err
	}
	if o.count == 0 {
		return
	}
	var carry uint64
	g.lo, carry = bits.Add64(g.lo, o.lo, 0)
	g.hi += o.hi + int64(carry)
	if g.count == 0 || o.min < g.min {
		g.min = o.min
	}
	if g.count == 0 || o.max > g.max {
		g.max = o.max
	}
	g.count += o.count
}

// Range is shared between all formulas that mention the same rectangle. Its
// aggregate is remembered for the current epoch: values handed out by need()
// are final, so only the dependency on cells whose cycle is still being
// explored (represented by the oldest one, open) must be replayed.
type Range struct {
	rect
	epoch int64
	open  *Cell
	g     agg
}

var ranges = map[rect]*Range{}

func internRange(r rect) *Range {
	if x, ok := ranges[r]; ok {
		return x
	}
	x := &Range{rect: r}
	ranges[r] = x
	return x
}

func firstAt(list []*Cell, col int) int {
	lo, hi := 0, len(list)
	for lo < hi {
		m := (lo + hi) >> 1
		if list[m].col < col {
			lo = m + 1
		} else {
			hi = m
		}
	}
	return lo
}

func (r *Range) aggregate(by *Cell) *agg {
	if r.epoch == epoch {
		if r.open != nil && r.open.onStack && r.open.index < by.low {
			by.low = r.open.index
		}
		return &r.g
	}
	g := new(agg)
	var open *Cell
	for row := r.r1; row <= r.r2; row++ {
		list := rows[row]
		if len(list) == 0 {
			continue
		}
		for _, c := range list[firstAt(list, r.c1):] {
			if c.col > r.c2 {
				break
			}
			if c.formula != nil {
				if c.epoch != epoch || c.onStack {
					need(c, by)
				}
				if c.onStack {
					if open == nil || c.index < open.index {
						open = c
					}
					if g.err == "" {
						g.err = errCycle.s
					}
					continue
				}
			}
			switch c.val.kind {
			case kNum:
				g.add(c.val.n)
			case kErr:
				if g.err == "" {
					g.err = c.val.s
				}
			}
		}
	}
	r.epoch = epoch
	r.open = open
	r.g = *g
	return &r.g
}

// ---------------------------------------------------------------- evaluation

// need returns the value of cell c as seen by cell by (nil for a command).
// This is Tarjan's algorithm running on the references actually evaluated: a
// cell still on the SCC stack is certainly on a cycle together with by.
func need(c, by *Cell) Value {
	if c.formula == nil {
		return c.val
	}
	if c.epoch == epoch {
		if !c.onStack {
			return c.val
		}
		if c == by {
			c.self = true
		}
		if c.index < by.low {
			by.low = c.index
		}
		return errCycle
	}
	c.epoch = epoch
	counter++
	c.index = counter
	c.low = counter
	c.self = false
	c.onStack = true
	sccStack = append(sccStack, c)
	c.val = eval(c.formula, c)
	if c.low < c.index {
		if c.low < by.low {
			by.low = c.low
		}
		return errCycle
	}
	closeSCC(c)
	return c.val
}

func closeSCC(c *Cell) {
	top := len(sccStack) - 1
	if sccStack[top] == c {
		sccStack = sccStack[:top]
		c.onStack = false
		if c.self {
			c.val = errCycle
		} else if c.val.kind == kEmpty {
			c.val = num(0)
		}
		return
	}
	for {
		x := sccStack[top]
		x.onStack = false
		x.val = errCycle
		sccStack = sccStack[:top]
		top--
		if x == c {
			return
		}
	}
}

func eval(n *Node, by *Cell) Value {
	switch n.kind {
	case nConst:
		return n.val
	case nRef, nParenRef:
		c := grid[n.pos]
		if c == nil {
			return Value{}
		}
		return need(c, by)
	case nSign:
		return evalSign(n, by)
	case nCall:
		return evalCall(n, by)
	}
	return evalBinary(n, by)
}

func evalSign(n *Node, by *Cell) Value {
	v := toNum(eval(n.a, by))
	if v.kind == kErr {
		return v
	}
	for i := len(n.signs) - 1; i >= 0; i-- {
		if n.signs[i] == '-' {
			if v.n == math.MinInt64 {
				return errNum
			}
			v.n = -v.n
		}
	}
	return v
}

func evalBinary(n *Node, by *Cell) Value {
	a := eval(n.a, by)
	b := eval(n.b, by)
	if a.kind == kErr {
		return a
	}
	if b.kind == kErr {
		return b
	}
	switch n.kind {
	case nJoin:
		return text(toText(a) + toText(b))
	case nCmp:
		return compare(n.op, a, b)
	}
	return arith(n.op, a, b)
}

func compare(op int, a, b Value) Value {
	if a.kind == kEmpty {
		a.kind = b.kind // n is 0 and s is ""
	} else if b.kind == kEmpty {
		b.kind = a.kind
	}
	d := 0
	switch {
	case a.kind != b.kind:
		d = int(a.kind) - int(b.kind)
	case a.kind == kText:
		d = strings.Compare(a.s, b.s)
	case a.n < b.n:
		d = -1
	case a.n > b.n:
		d = 1
	}
	switch op {
	case opEq:
		return boolean(d == 0)
	case opNe:
		return boolean(d != 0)
	case opLt:
		return boolean(d < 0)
	case opLe:
		return boolean(d <= 0)
	case opGt:
		return boolean(d > 0)
	}
	return boolean(d >= 0)
}

func mul(a, b int64) (int64, bool) {
	if a == 0 || b == 0 {
		return 0, true
	}
	if a == -1 && b == math.MinInt64 || b == -1 && a == math.MinInt64 {
		return 0, false
	}
	c := a * b
	return c, c/b == a
}

func arith(op int, av, bv Value) Value {
	av = toNum(av)
	if av.kind == kErr {
		return av
	}
	bv = toNum(bv)
	if bv.kind == kErr {
		return bv
	}
	a, b := av.n, bv.n
	switch op {
	case '+':
		c := a + b
		if (a^c)&(b^c) < 0 {
			return errNum
		}
		return num(c)
	case '-':
		c := a - b
		if (a^b)&(a^c) < 0 {
			return errNum
		}
		return num(c)
	case '*':
		c, ok := mul(a, b)
		if !ok {
			return errNum
		}
		return num(c)
	case '/':
		if b == 0 {
			return errDiv
		}
		if a == math.MinInt64 && b == -1 {
			return errNum
		}
		q := a / b
		if a%b != 0 && (a < 0) != (b < 0) {
			q--
		}
		return num(q)
	case '%':
		if b == 0 {
			return errDiv
		}
		if b == -1 {
			return num(0)
		}
		m := a % b
		if m != 0 && (m < 0) != (b < 0) {
			m += b
		}
		return num(m)
	}
	// power
	if b < 0 {
		return errNum
	}
	if b == 0 || a == 1 {
		return num(1)
	}
	if a == 0 {
		return num(0)
	}
	if a == -1 {
		if b%2 == 0 {
			return num(1)
		}
		return num(-1)
	}
	if b > 63 {
		return errNum
	}
	r := int64(1)
	for ; b > 0; b-- {
		var ok bool
		if r, ok = mul(r, a); !ok {
			return errNum
		}
	}
	return num(r)
}

func evalCall(n *Node, by *Cell) Value {
	switch n.op {
	case fSum, fMin, fMax, fCount:
		return evalAggregate(n, by)
	case fIf:
		c := toBool(eval(n.args[0], by))
		if c.kind == kErr {
			return c
		}
		if c.n != 0 {
			return eval(n.args[1], by)
		}
		if len(n.args) == 3 {
			return eval(n.args[2], by)
		}
		return boolean(false)
	case fIfError:
		v := eval(n.args[0], by)
		if v.kind != kErr {
			return v
		}
		return eval(n.args[1], by)
	case fAnd, fOr:
		for _, a := range n.args {
			v := toBool(eval(a, by))
			if v.kind == kErr || (v.n != 0) == (n.op == fOr) {
				return v
			}
		}
		return boolean(n.op == fAnd)
	case fMid:
		return evalMid(n, by)
	case fTextJoin:
		return evalTextJoin(n, by)
	}
	return unaryFunc(n.op, eval(n.args[0], by))
}

func unaryFunc(op int, v Value) Value {
	if v.kind == kErr {
		return v
	}
	switch op {
	case fNot:
		v = toBool(v)
		if v.kind == kErr {
			return v
		}
		return boolean(v.n == 0)
	case fAbs:
		v = toNum(v)
		if v.kind == kErr {
			return v
		}
		if v.n == math.MinInt64 {
			return errNum
		}
		if v.n < 0 {
			v.n = -v.n
		}
		return v
	case fLen:
		return num(int64(utf8.RuneCountInString(toText(v))))
	}
	// UPPER
	b := []byte(toText(v))
	for i, c := range b {
		if c >= 'a' && c <= 'z' {
			b[i] = c - 32
		}
	}
	return text(string(b))
}

func evalMid(n *Node, by *Cell) Value {
	t := eval(n.args[0], by)
	s := eval(n.args[1], by)
	c := eval(n.args[2], by)
	return mid(t, s, c)
}

func mid(t, s, c Value) Value {
	if t.kind == kErr {
		return t
	}
	if s.kind == kErr {
		return s
	}
	if c.kind == kErr {
		return c
	}
	if s = toNum(s); s.kind == kErr {
		return s
	}
	if c = toNum(c); c.kind == kErr {
		return c
	}
	if s.n < 1 || c.n < 0 {
		return errValue
	}
	str := toText(t)
	return text(takeRunes(str[runeOffset(str, s.n-1):], c.n))
}

// runeOffset returns the byte offset of the k-th code point (or len(s)).
func runeOffset(s string, k int64) int {
	if k >= int64(len(s)) {
		return len(s)
	}
	for i := range s {
		if k == 0 {
			return i
		}
		k--
	}
	return len(s)
}

func takeRunes(s string, k int64) string { return s[:runeOffset(s, k)] }

func evalAggregate(n *Node, by *Cell) Value {
	g := new(agg)
	var conv Value // leftmost conversion error
	for _, a := range n.args {
		aggregateArg(a, by, g, &conv)
	}
	if n.op == fCount {
		return num(g.count)
	}
	if g.err != "" {
		return Value{kind: kErr, s: g.err}
	}
	if conv.kind == kErr {
		return conv
	}
	switch n.op {
	case fMin:
		return num(g.min)
	case fMax:
		return num(g.max)
	}
	if g.hi != int64(g.lo)>>63 {
		return errNum
	}
	return num(int64(g.lo))
}

func aggregateArg(a *Node, by *Cell, g *agg, conv *Value) {
	if a.kind == nRange {
		g.merge(a.rng.aggregate(by))
		return
	}
	v := eval(a, by)
	if v.kind == kErr {
		if g.err == "" {
			g.err = v.s
		}
		return
	}
	if a.kind != nRef {
		v = toNum(v)
		if v.kind == kErr {
			if conv.kind != kErr {
				*conv = v
			}
			return
		}
	}
	if v.kind == kNum {
		g.add(v.n)
	}
}

type joiner struct {
	sb    strings.Builder
	sep   string
	first bool
	err   Value
}

func (j *joiner) put(v Value) {
	if j.err.kind == kErr || v.kind == kEmpty {
		return
	}
	if v.kind == kErr {
		j.err = v
		return
	}
	if !j.first {
		j.sb.WriteString(j.sep)
	}
	j.first = false
	j.sb.WriteString(toText(v))
}

func evalTextJoin(n *Node, by *Cell) Value {
	sep := eval(n.args[0], by)
	j := &joiner{first: true}
	if sep.kind == kErr {
		j.err = sep
	} else {
		j.sep = toText(sep)
	}
	for _, a := range n.args[1:] {
		if a.kind != nRange {
			j.put(eval(a, by))
			continue
		}
		r := a.rng
		for row := r.r1; row <= r.r2; row++ {
			list := rows[row]
			if len(list) == 0 {
				continue
			}
			for _, c := range list[firstAt(list, r.c1):] {
				if c.col > r.c2 {
					break
				}
				j.put(need(c, by))
			}
		}
	}
	if j.err.kind == kErr {
		return j.err
	}
	return text(j.sb.String())
}

// ---------------------------------------------------------------- main

var cleared int64

// top evaluates a cell for a command. The first evaluation after a change
// drops all outdated results so that they can be garbage collected.
func top(c *Cell) Value {
	if cleared != epoch {
		cleared = epoch
		for row := range rows {
			for _, x := range rows[row] {
				if x.formula != nil {
					x.val = Value{}
				}
			}
		}
	}
	var dummy Cell
	return need(c, &dummy)
}

func main() {
	debug.SetMemoryLimit(1400 << 20)
	in := bufio.NewReaderSize(os.Stdin, 1<<16)
	out := bufio.NewWriterSize(os.Stdout, 1<<16)
	defer out.Flush()
	for {
		line, err := in.ReadString('\n')
		if err != nil && line == "" {
			return
		}
		line = strings.TrimSuffix(line, "\n")
		switch {
		case strings.HasPrefix(line, "SET "):
			name, content, _ := strings.Cut(line[4:], " ")
			name = strings.TrimSuffix(name, "\r")
			if row, col, ok := parseCell(name); ok {
				setCell(row, col, content)
			}
		case strings.HasPrefix(line, "GET "):
			if row, col, ok := parseCell(strings.TrimSpace(line[4:])); ok {
				if c := grid[pos(row, col)]; c != nil {
					out.WriteString(toText(top(c)))
				}
				out.WriteByte('\n')
			}
		case strings.TrimSpace(line) == "DUMP":
			for row := 1; row <= maxRow; row++ {
				for _, c := range rows[row] {
					out.WriteString(cellName(c.row, c.col))
					out.WriteString(": ")
					io.WriteString(out, toText(top(c)))
					out.WriteByte('\n')
				}
			}
		}
	}
}
