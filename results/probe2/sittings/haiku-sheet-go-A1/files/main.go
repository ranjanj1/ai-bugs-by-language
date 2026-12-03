package main

import (
	"bufio"
	"math"
	"math/bits"
	"os"
	"sort"
	"strconv"
	"strings"
	"unicode/utf8"
)

// ===================== values =====================

type Kind uint8

const (
	KEmpty Kind = iota
	KNum
	KText
	KBool
	KErr
)

type ECode uint8

const (
	ENone ECode = iota
	ENum
	EValue
	EDiv0
	ESyntax
	ECycle
)

var errNames = [...]string{"", "#NUM!", "#VALUE!", "#DIV/0!", "#SYNTAX!", "#CYCLE!"}

type Value struct {
	K Kind
	N int64
	S string
	B bool
	E ECode
}

var emptyV = Value{K: KEmpty}

func numV(n int64) Value   { return Value{K: KNum, N: n} }
func textV(s string) Value { return Value{K: KText, S: s} }
func boolV(b bool) Value   { return Value{K: KBool, B: b} }
func errV(e ECode) Value   { return Value{K: KErr, E: e} }

// valueString renders a non-error value as text (empty -> "").
func valueString(v Value) string {
	switch v.K {
	case KNum:
		return strconv.FormatInt(v.N, 10)
	case KText:
		return v.S
	case KBool:
		if v.B {
			return "TRUE"
		}
		return "FALSE"
	case KErr:
		return errNames[v.E]
	}
	return ""
}

// isWholeForm: optional minus followed by one or more digits.
func isWholeForm(s string) bool {
	i := 0
	if i < len(s) && s[i] == '-' {
		i++
	}
	if i >= len(s) {
		return false
	}
	for ; i < len(s); i++ {
		if s[i] < '0' || s[i] > '9' {
			return false
		}
	}
	return true
}

// parseWhole converts whole-number-form text to a number.
func parseWhole(s string) (int64, ECode) {
	if !isWholeForm(s) {
		return 0, EValue
	}
	n, err := strconv.ParseInt(s, 10, 64)
	if err != nil {
		return 0, ENum
	}
	return n, ENone
}

// toNumber converts a value to a number as arithmetic does.
func toNumber(v Value) (int64, ECode) {
	switch v.K {
	case KEmpty:
		return 0, ENone
	case KNum:
		return v.N, ENone
	case KBool:
		if v.B {
			return 1, ENone
		}
		return 0, ENone
	case KText:
		return parseWhole(v.S)
	case KErr:
		return 0, v.E
	}
	return 0, ENone
}

// truth converts a value to a truth value as IF does.
func truth(v Value) (bool, ECode) {
	switch v.K {
	case KEmpty:
		return false, ENone
	case KNum:
		return v.N != 0, ENone
	case KBool:
		return v.B, ENone
	case KText:
		return false, EValue
	case KErr:
		return false, v.E
	}
	return false, ENone
}

func emptyLike(k Kind) Value {
	switch k {
	case KNum:
		return numV(0)
	case KText:
		return textV("")
	case KBool:
		return boolV(false)
	}
	return emptyV
}

// compareVals compares two non-error values: -1, 0, 1.
func compareVals(a, b Value) int {
	if a.K == KEmpty && b.K == KEmpty {
		return 0
	}
	if a.K == KEmpty {
		a = emptyLike(b.K)
	}
	if b.K == KEmpty {
		b = emptyLike(a.K)
	}
	if a.K != b.K {
		if a.K < b.K {
			return -1
		}
		return 1
	}
	switch a.K {
	case KNum:
		if a.N < b.N {
			return -1
		}
		if a.N > b.N {
			return 1
		}
		return 0
	case KText:
		return strings.Compare(a.S, b.S)
	case KBool:
		if a.B == b.B {
			return 0
		}
		if !a.B {
			return -1
		}
		return 1
	}
	return 0
}

// ---------- checked integer arithmetic ----------

func addOK(a, b int64) (int64, bool) {
	s := a + b
	if (b > 0 && s < a) || (b < 0 && s > a) {
		return 0, false
	}
	return s, true
}

func subOK(a, b int64) (int64, bool) {
	s := a - b
	if (b > 0 && s > a) || (b < 0 && s < a) {
		return 0, false
	}
	return s, true
}

func mulOK(a, b int64) (int64, bool) {
	if a == 0 || b == 0 {
		return 0, true
	}
	if (a == -1 && b == math.MinInt64) || (b == -1 && a == math.MinInt64) {
		return 0, false
	}
	p := a * b
	if p/b != a {
		return 0, false
	}
	return p, true
}

// powOK computes a^b for b >= 0.
func powOK(a, b int64) (int64, bool) {
	if b == 0 {
		return 1, true
	}
	if a == 0 {
		return 0, true
	}
	if a == 1 {
		return 1, true
	}
	if a == -1 {
		if b%2 == 0 {
			return 1, true
		}
		return -1, true
	}
	if b >= 64 {
		return 0, false
	}
	r := int64(1)
	for i := int64(0); i < b; i++ {
		var ok bool
		r, ok = mulOK(r, a)
		if !ok {
			return 0, false
		}
	}
	return r, true
}

// arith applies a binary arithmetic operator to two numbers.
func arith(op string, a, b int64) Value {
	switch op {
	case "+":
		if s, ok := addOK(a, b); ok {
			return numV(s)
		}
		return errV(ENum)
	case "-":
		if s, ok := subOK(a, b); ok {
			return numV(s)
		}
		return errV(ENum)
	case "*":
		if p, ok := mulOK(a, b); ok {
			return numV(p)
		}
		return errV(ENum)
	case "/":
		if b == 0 {
			return errV(EDiv0)
		}
		if a == math.MinInt64 && b == -1 {
			return errV(ENum)
		}
		q := a / b
		if a%b != 0 && (a < 0) != (b < 0) {
			q--
		}
		return numV(q)
	case "%":
		if b == 0 {
			return errV(EDiv0)
		}
		if b == -1 {
			return numV(0)
		}
		r := a % b
		if r != 0 && (r < 0) != (b < 0) {
			r += b
		}
		return numV(r)
	case "^":
		if b < 0 {
			return errV(ENum)
		}
		if p, ok := powOK(a, b); ok {
			return numV(p)
		}
		return errV(ENum)
	}
	return errV(ESyntax)
}

// ===================== cell names =====================

const colStride = 1000

func makeKey(col, row int) int { return row*colStride + col }

// parseCellName parses a cell name such as A1 or ZZ999.
func parseCellName(s string) (int, int, bool) {
	L := 0
	for L < len(s) && s[L] >= 'A' && s[L] <= 'Z' {
		L++
	}
	if L < 1 || L > 2 {
		return 0, 0, false
	}
	d := s[L:]
	if len(d) < 1 || len(d) > 3 || d[0] == '0' {
		return 0, 0, false
	}
	row := 0
	for i := 0; i < len(d); i++ {
		if d[i] < '0' || d[i] > '9' {
			return 0, 0, false
		}
		row = row*10 + int(d[i]-'0')
	}
	if row < 1 || row > 999 {
		return 0, 0, false
	}
	var col int
	if L == 1 {
		col = int(s[0]-'A') + 1
	} else {
		col = (int(s[0]-'A')+1)*26 + int(s[1]-'A') + 1
	}
	return col, row, true
}

// cellName renders a key back as a cell name.
func cellName(key int) string {
	row := key / colStride
	col := key % colStride
	x := col - 1
	var b []byte
	if x < 26 {
		b = append(b, byte('A'+x))
	} else {
		x -= 26
		b = append(b, byte('A'+x/26), byte('A'+x%26))
	}
	return string(b) + strconv.Itoa(row)
}

// ===================== lexer and parser =====================

type tokKind uint8

const (
	tEOF tokKind = iota
	tNum
	tStr
	tID
	tOp
)

type token struct {
	k tokKind
	s string
}

type syntaxFail struct{}

func isLetter(c byte) bool { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') }
func isDigit(c byte) bool  { return c >= '0' && c <= '9' }

func lex(s string) []token {
	var toks []token
	n := len(s)
	i := 0
	for i < n {
		c := s[i]
		switch {
		case c == ' ':
			i++
		case isDigit(c):
			j := i
			for j < n && isDigit(s[j]) {
				j++
			}
			toks = append(toks, token{tNum, s[i:j]})
			i = j
		case isLetter(c):
			j := i
			for j < n && (isLetter(s[j]) || isDigit(s[j])) {
				j++
			}
			toks = append(toks, token{tID, s[i:j]})
			i = j
		case c == '"':
			var sb strings.Builder
			j := i + 1
			closed := false
			for j < n {
				if s[j] == '"' {
					if j+1 < n && s[j+1] == '"' {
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
				panic(syntaxFail{})
			}
			toks = append(toks, token{tStr, sb.String()})
			i = j
		default:
			if i+1 < n {
				two := s[i : i+2]
				if two == "<>" || two == "<=" || two == ">=" {
					toks = append(toks, token{tOp, two})
					i += 2
					continue
				}
			}
			if strings.IndexByte("+-*/%^&=<>(),:", c) < 0 {
				panic(syntaxFail{})
			}
			toks = append(toks, token{tOp, string(c)})
			i++
		}
	}
	return toks
}

// AST nodes
type Node interface{}

type litNode struct{ v Value }
type cellNode struct{ key int }
type rangeNode struct {
	c1, r1, c2, r2 int
}
type unaryNode struct {
	op string
	x  Node
}
type binNode struct {
	op   string
	l, r Node
}
type callNode struct {
	name string
	args []Node
}

// arity returns the allowed argument count range (hi < 0 means unlimited).
func arity(name string) (int, int, bool) {
	switch name {
	case "SUM", "MIN", "MAX", "COUNT", "AND", "OR":
		return 1, -1, true
	case "TEXTJOIN":
		return 2, -1, true
	case "IF":
		return 2, 3, true
	case "IFERROR":
		return 2, 2, true
	case "NOT", "ABS", "LEN", "UPPER":
		return 1, 1, true
	case "MID":
		return 3, 3, true
	}
	return 0, 0, false
}

type parser struct {
	toks []token
	p    int
}

func (ps *parser) peek() token {
	if ps.p < len(ps.toks) {
		return ps.toks[ps.p]
	}
	return token{k: tEOF}
}

func (ps *parser) isOp(s string) bool {
	t := ps.peek()
	return t.k == tOp && t.s == s
}

func (ps *parser) expectOp(s string) {
	if !ps.isOp(s) {
		panic(syntaxFail{})
	}
	ps.p++
}

// expr: comparison (lowest precedence), left to right.
func (ps *parser) parseExpr() Node {
	left := ps.parseConcat()
	for {
		t := ps.peek()
		if t.k != tOp {
			return left
		}
		switch t.s {
		case "=", "<>", "<", "<=", ">", ">=":
			ps.p++
			right := ps.parseConcat()
			left = binNode{t.s, left, right}
		default:
			return left
		}
	}
}

// joining: &
func (ps *parser) parseConcat() Node {
	left := ps.parseSum()
	for ps.isOp("&") {
		ps.p++
		right := ps.parseSum()
		left = binNode{"&", left, right}
	}
	return left
}

// sums: + -
func (ps *parser) parseSum() Node {
	left := ps.parseProd()
	for ps.isOp("+") || ps.isOp("-") {
		op := ps.peek().s
		ps.p++
		right := ps.parseProd()
		left = binNode{op, left, right}
	}
	return left
}

// products: * / %
func (ps *parser) parseProd() Node {
	left := ps.parseUnary()
	for ps.isOp("*") || ps.isOp("/") || ps.isOp("%") {
		op := ps.peek().s
		ps.p++
		right := ps.parseUnary()
		left = binNode{op, left, right}
	}
	return left
}

// sign in front (repeatable)
func (ps *parser) parseUnary() Node {
	if ps.isOp("+") || ps.isOp("-") {
		op := ps.peek().s
		ps.p++
		x := ps.parseUnary()
		return unaryNode{op, x}
	}
	return ps.parsePow()
}

// power: right to left; right operand may carry a sign.
func (ps *parser) parsePow() Node {
	base := ps.parsePrimary()
	if ps.isOp("^") {
		ps.p++
		exp := ps.parseUnary()
		return binNode{"^", base, exp}
	}
	return base
}

func (ps *parser) parsePrimary() Node {
	t := ps.peek()
	switch t.k {
	case tNum:
		ps.p++
		n, err := strconv.ParseInt(t.s, 10, 64)
		if err != nil {
			return litNode{errV(ENum)}
		}
		return litNode{numV(n)}
	case tStr:
		ps.p++
		return litNode{textV(t.s)}
	case tID:
		ps.p++
		if ps.isOp("(") {
			ps.p++
			return ps.parseCall(strings.ToUpper(t.s))
		}
		if strings.EqualFold(t.s, "TRUE") {
			return litNode{boolV(true)}
		}
		if strings.EqualFold(t.s, "FALSE") {
			return litNode{boolV(false)}
		}
		c1, r1, ok := parseCellName(t.s)
		if !ok {
			panic(syntaxFail{})
		}
		if ps.isOp(":") {
			ps.p++
			t2 := ps.peek()
			if t2.k != tID {
				panic(syntaxFail{})
			}
			ps.p++
			c2, r2, ok2 := parseCellName(t2.s)
			if !ok2 {
				panic(syntaxFail{})
			}
			return rangeNode{
				c1: min(c1, c2), r1: min(r1, r2),
				c2: max(c1, c2), r2: max(r1, r2),
			}
		}
		return cellNode{makeKey(c1, r1)}
	case tOp:
		if t.s == "(" {
			ps.p++
			x := ps.parseExpr()
			ps.expectOp(")")
			return x
		}
	}
	panic(syntaxFail{})
}

func (ps *parser) parseCall(name string) Node {
	var args []Node
	if ps.isOp(")") {
		ps.p++
	} else {
		for {
			args = append(args, ps.parseExpr())
			if ps.isOp(",") {
				ps.p++
				continue
			}
			ps.expectOp(")")
			break
		}
	}
	lo, hi, ok := arity(name)
	if !ok || len(args) < lo || (hi >= 0 && len(args) > hi) {
		panic(syntaxFail{})
	}
	return callNode{name, args}
}

// checkNode rejects ranges outside the allowed function arguments.
func checkNode(n Node) bool {
	switch x := n.(type) {
	case rangeNode:
		return false
	case unaryNode:
		return checkNode(x.x)
	case binNode:
		return checkNode(x.l) && checkNode(x.r)
	case callNode:
		for i, a := range x.args {
			if _, isR := a.(rangeNode); isR {
				if x.name == "SUM" || x.name == "MIN" || x.name == "MAX" || x.name == "COUNT" {
					continue
				}
				if x.name == "TEXTJOIN" && i >= 1 {
					continue
				}
				return false
			}
			if !checkNode(a) {
				return false
			}
		}
	}
	return true
}

// parseFormula parses the text after '='. ok is false on any syntax problem.
func parseFormula(s string) (node Node, ok bool) {
	defer func() {
		if r := recover(); r != nil {
			node, ok = nil, false
		}
	}()
	ps := &parser{toks: lex(s)}
	node = ps.parseExpr()
	if ps.peek().k != tEOF {
		panic(syntaxFail{})
	}
	if !checkNode(node) {
		panic(syntaxFail{})
	}
	return node, true
}

// ===================== sheet =====================

type Cell struct {
	formula  bool
	syntax   bool
	ast      Node
	cval     Value
	done     bool
	epoch    int
	val      Value
	inStack  bool
	stackIdx int
	forced   bool
}

type Sheet struct {
	grid  []*Cell // indexed by makeKey(col,row)
	keys  []int   // sorted keys of non-empty cells (row-major)
	epoch int     // incremented on every SET; memoised values are valid only in their epoch
	stack []*Cell // cells currently being evaluated
}

func makeCell(content string) *Cell {
	c := &Cell{}
	if content[0] == '=' {
		c.formula = true
		node, ok := parseFormula(content[1:])
		if ok {
			c.ast = node
		} else {
			c.syntax = true
		}
		return c
	}
	if isWholeForm(content) {
		n, ec := parseWhole(content)
		if ec != ENone {
			c.cval = errV(ec)
		} else {
			c.cval = numV(n)
		}
		return c
	}
	c.cval = textV(content)
	return c
}

func (sh *Sheet) setCell(key int, content string) {
	sh.epoch++
	idx := sort.SearchInts(sh.keys, key)
	exists := idx < len(sh.keys) && sh.keys[idx] == key
	if content == "" {
		if exists {
			sh.keys = append(sh.keys[:idx], sh.keys[idx+1:]...)
			sh.grid[key] = nil
		}
		return
	}
	sh.grid[key] = makeCell(content)
	if !exists {
		sh.keys = append(sh.keys, 0)
		copy(sh.keys[idx+1:], sh.keys[idx:])
		sh.keys[idx] = key
	}
}

// forEachCell visits the non-empty cells of a rectangle in row-major order.
func (sh *Sheet) forEachCell(r rangeNode, visit func(c *Cell)) {
	lo := makeKey(r.c1, r.r1)
	hi := makeKey(r.c2, r.r2)
	i := sort.SearchInts(sh.keys, lo)
	for ; i < len(sh.keys) && sh.keys[i] <= hi; i++ {
		k := sh.keys[i]
		col := k % colStride
		if col < r.c1 || col > r.c2 {
			continue
		}
		visit(sh.grid[k])
	}
}

// cellValue returns the (final) value of a cell, evaluating it if needed.
func (sh *Sheet) cellValue(c *Cell) Value {
	if c == nil {
		return emptyV
	}
	if !c.formula {
		return c.cval
	}
	if c.syntax {
		return errV(ESyntax)
	}
	if c.done && c.epoch == sh.epoch {
		return c.val
	}
	if c.inStack {
		// c needs its own value: every cell from c up to the top of the stack lies on the cycle.
		for i := c.stackIdx; i < len(sh.stack); i++ {
			sh.stack[i].forced = true
		}
		return errV(ECycle)
	}
	c.inStack = true
	c.stackIdx = len(sh.stack)
	c.forced = false
	sh.stack = append(sh.stack, c)
	v := sh.eval(c.ast)
	sh.stack = sh.stack[:len(sh.stack)-1]
	c.inStack = false
	if c.forced {
		v = errV(ECycle)
	}
	c.forced = false
	if v.K == KEmpty {
		v = numV(0)
	}
	c.val = v
	c.done = true
	c.epoch = sh.epoch
	return v
}

func (sh *Sheet) eval(n Node) Value {
	switch x := n.(type) {
	case litNode:
		return x.v
	case cellNode:
		return sh.cellValue(sh.grid[x.key])
	case unaryNode:
		v := sh.eval(x.x)
		if v.K == KErr {
			return v
		}
		num, ec := toNumber(v)
		if ec != ENone {
			return errV(ec)
		}
		if x.op == "+" {
			return numV(num)
		}
		if num == math.MinInt64 {
			return errV(ENum)
		}
		return numV(-num)
	case binNode:
		return sh.evalBin(x)
	case callNode:
		return sh.evalCall(x)
	}
	return errV(ESyntax)
}

func (sh *Sheet) evalBin(x binNode) Value {
	l := sh.eval(x.l)
	r := sh.eval(x.r)
	if l.K == KErr {
		return l
	}
	if r.K == KErr {
		return r
	}
	switch x.op {
	case "=":
		return boolV(compareVals(l, r) == 0)
	case "<>":
		return boolV(compareVals(l, r) != 0)
	case "<":
		return boolV(compareVals(l, r) < 0)
	case "<=":
		return boolV(compareVals(l, r) <= 0)
	case ">":
		return boolV(compareVals(l, r) > 0)
	case ">=":
		return boolV(compareVals(l, r) >= 0)
	case "&":
		return textV(valueString(l) + valueString(r))
	}
	a, ec := toNumber(l)
	if ec != ENone {
		return errV(ec)
	}
	b, ec2 := toNumber(r)
	if ec2 != ENone {
		return errV(ec2)
	}
	return arith(x.op, a, b)
}

func (sh *Sheet) evalCall(c callNode) Value {
	switch c.name {
	case "SUM", "MIN", "MAX", "COUNT":
		return sh.aggregate(c.name, c.args)
	case "IF":
		cv := sh.eval(c.args[0])
		if cv.K == KErr {
			return cv
		}
		t, ec := truth(cv)
		if ec != ENone {
			return errV(ec)
		}
		if t {
			return sh.eval(c.args[1])
		}
		if len(c.args) == 3 {
			return sh.eval(c.args[2])
		}
		return boolV(false)
	case "IFERROR":
		v := sh.eval(c.args[0])
		if v.K != KErr {
			return v
		}
		return sh.eval(c.args[1])
	case "AND", "OR":
		isAnd := c.name == "AND"
		for _, a := range c.args {
			v := sh.eval(a)
			if v.K == KErr {
				return v
			}
			t, ec := truth(v)
			if ec != ENone {
				return errV(ec)
			}
			if isAnd && !t {
				return boolV(false)
			}
			if !isAnd && t {
				return boolV(true)
			}
		}
		return boolV(isAnd)
	case "NOT":
		v := sh.eval(c.args[0])
		if v.K == KErr {
			return v
		}
		t, ec := truth(v)
		if ec != ENone {
			return errV(ec)
		}
		return boolV(!t)
	case "ABS":
		v := sh.eval(c.args[0])
		if v.K == KErr {
			return v
		}
		n, ec := toNumber(v)
		if ec != ENone {
			return errV(ec)
		}
		if n == math.MinInt64 {
			return errV(ENum)
		}
		if n < 0 {
			n = -n
		}
		return numV(n)
	case "LEN":
		v := sh.eval(c.args[0])
		if v.K == KErr {
			return v
		}
		return numV(int64(utf8.RuneCountInString(valueString(v))))
	case "UPPER":
		v := sh.eval(c.args[0])
		if v.K == KErr {
			return v
		}
		b := []byte(valueString(v))
		for i := range b {
			if b[i] >= 'a' && b[i] <= 'z' {
				b[i] -= 'a' - 'A'
			}
		}
		return textV(string(b))
	case "MID":
		return sh.evalMid(c.args)
	case "TEXTJOIN":
		return sh.evalTextJoin(c.args)
	}
	return errV(ESyntax)
}

func (sh *Sheet) evalMid(args []Node) Value {
	v0 := sh.eval(args[0])
	v1 := sh.eval(args[1])
	v2 := sh.eval(args[2])
	for _, v := range [...]Value{v0, v1, v2} {
		if v.K == KErr {
			return v
		}
	}
	s := valueString(v0)
	start, e1 := toNumber(v1)
	cnt, e2 := toNumber(v2)
	if e1 != ENone {
		return errV(e1)
	}
	if e2 != ENone {
		return errV(e2)
	}
	if start < 1 || cnt < 0 {
		return errV(EValue)
	}
	runes := []rune(s)
	n := int64(len(runes))
	from := start - 1
	if from >= n {
		return textV("")
	}
	if rem := n - from; cnt > rem {
		cnt = rem
	}
	return textV(string(runes[from : from+cnt]))
}

func (sh *Sheet) evalTextJoin(args []Node) Value {
	sepV := sh.eval(args[0])
	hasErr := false
	var firstErr Value
	if sepV.K == KErr {
		hasErr = true
		firstErr = sepV
	}
	sep := valueString(sepV)
	var parts []string
	add := func(v Value) {
		if v.K == KErr {
			if !hasErr {
				hasErr = true
				firstErr = v
			}
			return
		}
		if v.K == KEmpty {
			return
		}
		parts = append(parts, valueString(v))
	}
	for _, a := range args[1:] {
		switch x := a.(type) {
		case rangeNode:
			sh.forEachCell(x, func(c *Cell) { add(sh.cellValue(c)) })
		case cellNode:
			add(sh.cellValue(sh.grid[x.key]))
		default:
			add(sh.eval(a))
		}
	}
	if hasErr {
		return firstErr
	}
	return textV(strings.Join(parts, sep))
}

// aggregate implements SUM, MIN, MAX and COUNT.
func (sh *Sheet) aggregate(name string, args []Node) Value {
	countMode := name == "COUNT"
	var nums []int64
	hasErr, hasConv := false, false
	var errc, convc ECode
	add := func(v Value, bare bool) {
		switch {
		case v.K == KErr:
			if countMode {
				return
			}
			if !hasErr {
				hasErr, errc = true, v.E
			}
		case v.K == KNum:
			nums = append(nums, v.N)
		case bare:
			// texts, truth values and empties are ignored for bare cells and range cells
		default:
			n, ec := toNumber(v)
			if ec != ENone {
				if !countMode && !hasConv {
					hasConv, convc = true, ec
				}
				return
			}
			nums = append(nums, n)
		}
	}
	for _, a := range args {
		switch x := a.(type) {
		case rangeNode:
			sh.forEachCell(x, func(c *Cell) { add(sh.cellValue(c), true) })
		case cellNode:
			add(sh.cellValue(sh.grid[x.key]), true)
		default:
			add(sh.eval(a), false)
		}
	}
	if countMode {
		return numV(int64(len(nums)))
	}
	if hasErr {
		return errV(errc)
	}
	if hasConv {
		return errV(convc)
	}
	if name == "MIN" || name == "MAX" {
		if len(nums) == 0 {
			return numV(0)
		}
		best := nums[0]
		for _, n := range nums[1:] {
			if (name == "MIN" && n < best) || (name == "MAX" && n > best) {
				best = n
			}
		}
		return numV(best)
	}
	// SUM with a 128-bit accumulator: partial sums may leave the 64-bit range.
	var hi int64
	var lo uint64
	for _, n := range nums {
		var ext uint64
		if n < 0 {
			ext = ^uint64(0)
		}
		var carry uint64
		lo, carry = bits.Add64(lo, uint64(n), 0)
		hi = int64(uint64(hi) + ext + carry)
	}
	if hi != int64(lo)>>63 {
		return errV(ENum)
	}
	return numV(int64(lo))
}

// ===================== commands =====================

func splitFirst(s string) (string, string) {
	i := strings.IndexByte(s, ' ')
	if i < 0 {
		return s, ""
	}
	return s[:i], s[i+1:]
}

func (sh *Sheet) run(line string, w *bufio.Writer) {
	cmd, rest := splitFirst(line)
	switch cmd {
	case "SET":
		name, content := splitFirst(rest)
		col, row, ok := parseCellName(name)
		if !ok {
			return
		}
		sh.setCell(makeKey(col, row), content)
	case "GET":
		name, _ := splitFirst(rest)
		col, row, ok := parseCellName(name)
		if !ok {
			return
		}
		v := sh.cellValue(sh.grid[makeKey(col, row)])
		w.WriteString(valueString(v))
		w.WriteByte('\n')
	case "DUMP":
		for _, k := range sh.keys {
			v := sh.cellValue(sh.grid[k])
			w.WriteString(cellName(k))
			w.WriteString(": ")
			w.WriteString(valueString(v))
			w.WriteByte('\n')
		}
	}
}

func main() {
	sh := &Sheet{grid: make([]*Cell, 1000*colStride)}
	in := bufio.NewReaderSize(os.Stdin, 1<<16)
	out := bufio.NewWriterSize(os.Stdout, 1<<16)
	defer out.Flush()
	for {
		line, err := in.ReadString('\n')
		if len(line) == 0 && err != nil {
			break
		}
		line = strings.TrimSuffix(line, "\n")
		line = strings.TrimSuffix(line, "\r")
		sh.run(line, out)
		if err != nil {
			break
		}
	}
}
