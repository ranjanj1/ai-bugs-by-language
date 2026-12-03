// Assembler and simulator for a small 32-bit machine.
//
// The input is one assembly program; the output is the result of running it.
// Only the Go standard library is used.
package main

import (
	"bufio"
	"fmt"
	"io"
	"math/bits"
	"os"
	"strings"
	"unicode/utf8"
)

const (
	memSize   = 4096
	stepLimit = 200000
	minInt32  = -1 << 31
)

// ============================================================ expressions

// Node is a node of an expression tree.
type Node struct {
	kind byte // 'n' number, 'v' name, '-' negation, '~' complement, 'b' binary
	op   string
	num  int64
	name string
	l, r *Node
}

// parser reads a single line of source text.
type parser struct {
	s   string
	pos int
}

// ws skips spaces and tabs.
func (p *parser) ws() {
	for p.pos < len(p.s) && (p.s[p.pos] == ' ' || p.s[p.pos] == '\t' || p.s[p.pos] == '\r') {
		p.pos++
	}
}

// peek skips blanks and returns the next byte, or 0 at the end of the line.
func (p *parser) peek() byte {
	p.ws()
	if p.pos < len(p.s) {
		return p.s[p.pos]
	}
	return 0
}

// atEnd skips blanks and reports whether the line is used up.
func (p *parser) atEnd() bool {
	p.ws()
	return p.pos >= len(p.s)
}

func isDigit(c byte) bool      { return c >= '0' && c <= '9' }
func isHex(c byte) bool        { return isDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F') }
func isIdentStart(c byte) bool { return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') }
func isIdentChar(c byte) bool  { return isIdentStart(c) || isDigit(c) }

func hexVal(c byte) uint64 {
	switch {
	case isDigit(c):
		return uint64(c - '0')
	case c >= 'a' && c <= 'f':
		return uint64(c-'a') + 10
	default:
		return uint64(c-'A') + 10
	}
}

// ident reads an identifier (letters, digits, underscore; not starting with a digit).
func (p *parser) ident() (string, bool) {
	p.ws()
	if p.pos < len(p.s) && isIdentStart(p.s[p.pos]) {
		st := p.pos
		for p.pos < len(p.s) && isIdentChar(p.s[p.pos]) {
			p.pos++
		}
		return p.s[st:p.pos], true
	}
	return "", false
}

// binLevels lists the binary operators from the loosest group to the tightest.
var binLevels = [][]string{
	{"|"},
	{"^"},
	{"&"},
	{"<<", ">>"},
	{"+", "-"},
	{"*", "/", "%"},
}

func (p *parser) expr() *Node { return p.binary(0) }

func (p *parser) binary(level int) *Node {
	if level == len(binLevels) {
		return p.unary()
	}
	x := p.binary(level + 1)
	for {
		p.ws()
		if p.pos >= len(p.s) {
			return x
		}
		op := ""
		for _, o := range binLevels[level] {
			if strings.HasPrefix(p.s[p.pos:], o) {
				op = o
				break
			}
		}
		if op == "" {
			return x
		}
		p.pos += len(op)
		y := p.binary(level + 1)
		x = &Node{kind: 'b', op: op, l: x, r: y}
	}
}

func (p *parser) unary() *Node {
	switch p.peek() {
	case '-':
		p.pos++
		return &Node{kind: '-', l: p.unary()}
	case '~':
		p.pos++
		return &Node{kind: '~', l: p.unary()}
	case '+':
		p.pos++
		return p.unary()
	}
	return p.primary()
}

func (p *parser) primary() *Node {
	c := p.peek()
	switch {
	case c == '(':
		p.pos++
		x := p.expr()
		if p.peek() == ')' {
			p.pos++
		}
		return x
	case isDigit(c):
		return &Node{kind: 'n', num: p.number()}
	case c == '\'':
		return &Node{kind: 'n', num: p.charLit()}
	case isIdentStart(c):
		id, _ := p.ident()
		return &Node{kind: 'v', name: id}
	}
	// Not reachable for correct programs.
	return &Node{kind: 'n'}
}

// number reads a decimal or 0x hexadecimal number, wrapping to 64 bits.
func (p *parser) number() int64 {
	var v uint64
	if p.pos+1 < len(p.s) && p.s[p.pos] == '0' && (p.s[p.pos+1] == 'x' || p.s[p.pos+1] == 'X') {
		p.pos += 2
		for p.pos < len(p.s) && isHex(p.s[p.pos]) {
			v = v*16 + hexVal(p.s[p.pos])
			p.pos++
		}
	} else {
		for p.pos < len(p.s) && isDigit(p.s[p.pos]) {
			v = v*10 + uint64(p.s[p.pos]-'0')
			p.pos++
		}
	}
	return int64(v)
}

// charLit reads a character literal 'c' (or an escaped one) at the current position.
func (p *parser) charLit() int64 {
	p.pos++ // opening quote
	var v int64
	if p.pos+1 < len(p.s) && p.s[p.pos] == '\\' {
		v = int64(unescape(p.s[p.pos+1]))
		p.pos += 2
	} else if p.pos < len(p.s) {
		v = int64(p.s[p.pos])
		p.pos++
	}
	if p.pos < len(p.s) && p.s[p.pos] == '\'' {
		p.pos++
	}
	return v
}

func unescape(c byte) byte {
	switch c {
	case 'n':
		return '\n'
	case 't':
		return '\t'
	case 'r':
		return '\r'
	case '0':
		return 0
	}
	return c
}

// strLit reads a text literal "..." with the escapes \n, \" and \\.
// Any other backslash is kept as it is.
func (p *parser) strLit() ([]byte, bool) {
	if p.peek() != '"' {
		return nil, false
	}
	p.pos++
	out := []byte{}
	for p.pos < len(p.s) {
		c := p.s[p.pos]
		p.pos++
		switch {
		case c == '"':
			return out, true
		case c == '\\' && p.pos < len(p.s) && (p.s[p.pos] == 'n' || p.s[p.pos] == '"' || p.s[p.pos] == '\\'):
			out = append(out, unescape(p.s[p.pos]))
			p.pos++
		default:
			out = append(out, c)
		}
	}
	return out, true
}

// stripComment removes a ';' comment, ignoring ';' inside text literals.
// Character literals such as ';' or '"' are skipped as a whole.
func stripComment(line string) string {
	inStr := false
	for i := 0; i < len(line); i++ {
		c := line[i]
		if inStr {
			if c == '\\' {
				i++
			} else if c == '"' {
				inStr = false
			}
			continue
		}
		switch c {
		case '"':
			inStr = true
		case '\'':
			if i+2 < len(line) && line[i+1] != '\\' && line[i+2] == '\'' {
				i += 2
			} else if i+3 < len(line) && line[i+1] == '\\' && line[i+3] == '\'' {
				i += 3
			}
		case ';':
			return line[:i]
		}
	}
	return line
}

// ============================================================ assembler

// Sym is a label (value known once defined) or a constant (value computed on demand).
type Sym struct {
	isConst bool
	expr    *Node
	val     int64
	done    bool
	busy    bool
}

// dataWrite is one piece of data placed in memory.
type dataWrite struct {
	addr  int64
	width int64 // 1 or 4 for an expression value (lowest bytes, little endian)
	expr  *Node
	bytes []byte // literal bytes (.text)
	zeros int64  // zero fill (.space)
}

// Operand formats of the instructions.
const (
	fNone = iota
	fD    // d
	fDS   // d, s
	fDM   // d, m
	fS    // s
	fT    // t
)

// Instruction operations. The jumps form one contiguous block (opJmp..opJbe).
const (
	opMov = iota
	opAdd
	opSub
	opAdc
	opSbc
	opMul
	opMulh
	opDiv
	opRem
	opUdiv
	opUrem
	opAnd
	opOr
	opXor
	opNot
	opNeg
	opShl
	opShr
	opSar
	opRor
	opCmp
	opTst
	opLd
	opLdb
	opLdbs
	opSt
	opStb
	opLea
	opPush
	opPop
	opJmp
	opJz
	opJnz
	opJc
	opJnc
	opJn
	opJnn
	opJv
	opJnv
	opJlt
	opJge
	opJgt
	opJle
	opJb
	opJae
	opJa
	opJbe
	opCall
	opRet
	opCallr
	opJmpr
	opTrap
	opOut
	opOutu
	opOutx
	opOutc
	opIn
	opNop
	opHalt
)

type opDef struct {
	op   int
	form int
}

var opTable = map[string]opDef{
	"mov": {opMov, fDS}, "add": {opAdd, fDS}, "sub": {opSub, fDS}, "adc": {opAdc, fDS}, "sbc": {opSbc, fDS},
	"mul": {opMul, fDS}, "mulh": {opMulh, fDS}, "div": {opDiv, fDS}, "rem": {opRem, fDS},
	"udiv": {opUdiv, fDS}, "urem": {opUrem, fDS},
	"and": {opAnd, fDS}, "or": {opOr, fDS}, "xor": {opXor, fDS}, "not": {opNot, fD}, "neg": {opNeg, fD},
	"shl": {opShl, fDS}, "shr": {opShr, fDS}, "sar": {opSar, fDS}, "ror": {opRor, fDS},
	"cmp": {opCmp, fDS}, "tst": {opTst, fDS},
	"ld": {opLd, fDM}, "ldb": {opLdb, fDM}, "ldbs": {opLdbs, fDM},
	"st": {opSt, fDM}, "stb": {opStb, fDM}, "lea": {opLea, fDM},
	"push": {opPush, fS}, "pop": {opPop, fD},
	"jmp": {opJmp, fT}, "jz": {opJz, fT}, "jnz": {opJnz, fT}, "jc": {opJc, fT}, "jnc": {opJnc, fT},
	"jn": {opJn, fT}, "jnn": {opJnn, fT}, "jv": {opJv, fT}, "jnv": {opJnv, fT},
	"jlt": {opJlt, fT}, "jge": {opJge, fT}, "jgt": {opJgt, fT}, "jle": {opJle, fT},
	"jb": {opJb, fT}, "jae": {opJae, fT}, "ja": {opJa, fT}, "jbe": {opJbe, fT},
	"call": {opCall, fT}, "ret": {opRet, fNone}, "callr": {opCallr, fD}, "jmpr": {opJmpr, fD},
	"trap": {opTrap, fT},
	"out":  {opOut, fD}, "outu": {opOutu, fD}, "outx": {opOutx, fD}, "outc": {opOutc, fD},
	"in":   {opIn, fD},
	"nop":  {opNop, fNone},
	"halt": {opHalt, fNone},
}

var regNames = map[string]int{
	"r0": 0, "r1": 1, "r2": 2, "r3": 3, "r4": 4, "r5": 5, "r6": 6, "r7": 7, "sp": 7,
}

// Instr is one assembled instruction. Expressions are resolved after assembly.
type Instr struct {
	op    int
	rd    int   // register of the d operand
	rs    int   // register of the s operand, -1 when it is an immediate
	sExpr *Node // immediate of the s operand
	mBase int   // base register of a memory operand, -1 for an absolute address
	mExpr *Node // offset (or absolute address) of a memory operand
	mNeg  bool  // the offset is subtracted: [r - e]
	tExpr *Node // target expression t

	sVal uint32 // resolved immediate
	mOff uint32 // resolved offset, already negated when needed
	tVal uint32 // resolved target
}

// Asm holds the state of the assembler.
type Asm struct {
	syms    map[string]*Sym
	pending []string // labels waiting for the next directive or instruction
	addr    int64    // current data address
	writes  []dataWrite
	prog    []Instr
	inputs  []*Node
}

// lookup returns the value of a label or constant. Unknown names give 0.
func (a *Asm) lookup(name string) int64 {
	s, ok := a.syms[name]
	if !ok {
		return 0
	}
	if !s.isConst || s.done {
		return s.val
	}
	if s.busy {
		return 0 // cyclic definition; not allowed by the task
	}
	s.busy = true
	s.val = a.eval(s.expr)
	s.busy = false
	s.done = true
	return s.val
}

// eval computes an expression with 64-bit wrap-around arithmetic.
func (a *Asm) eval(n *Node) int64 {
	if n == nil {
		return 0
	}
	switch n.kind {
	case 'n':
		return n.num
	case 'v':
		return a.lookup(n.name)
	case '-':
		return -a.eval(n.l)
	case '~':
		return ^a.eval(n.l)
	}
	x := a.eval(n.l)
	y := a.eval(n.r)
	switch n.op {
	case "*":
		return x * y
	case "/":
		if y == 0 {
			return 0
		}
		return x / y
	case "%":
		if y == 0 {
			return 0
		}
		return x % y
	case "+":
		return x + y
	case "-":
		return x - y
	case "<<":
		return x << (uint64(y) & 63)
	case ">>":
		return x >> (uint64(y) & 63)
	case "&":
		return x & y
	case "^":
		return x ^ y
	case "|":
		return x | y
	}
	return 0
}

// assignPending gives the waiting labels the value v.
func (a *Asm) assignPending(v int64) {
	for _, name := range a.pending {
		a.syms[name] = &Sym{val: v, done: true}
	}
	a.pending = a.pending[:0]
}

// line processes one source line (comment already removed).
func (a *Asm) line(s string) {
	p := &parser{s: s}
	for {
		save := p.pos
		if id, ok := p.ident(); ok && p.peek() == ':' {
			p.pos++
			a.pending = append(a.pending, id)
			continue
		}
		p.pos = save
		break
	}
	if p.atEnd() {
		return
	}
	if p.s[p.pos] == '.' {
		p.pos++
		name, _ := p.ident()
		a.directive(strings.ToLower(name), p)
		return
	}
	name, ok := p.ident()
	if !ok {
		return
	}
	a.assignPending(int64(len(a.prog)))
	a.instruction(strings.ToLower(name), p)
}

func (a *Asm) directive(name string, p *parser) {
	switch name {
	case "word", "byte":
		a.assignPending(a.addr)
		width := int64(4)
		if name == "byte" {
			width = 1
		}
		for {
			e := p.expr()
			a.writes = append(a.writes, dataWrite{addr: a.addr, width: width, expr: e})
			a.addr += width
			if p.peek() != ',' {
				break
			}
			p.pos++
		}
	case "text":
		a.assignPending(a.addr)
		for {
			bs, ok := p.strLit()
			if !ok {
				break
			}
			a.writes = append(a.writes, dataWrite{addr: a.addr, bytes: bs})
			a.addr += int64(len(bs))
			if p.peek() != ',' {
				break
			}
			p.pos++
		}
	case "space":
		a.assignPending(a.addr)
		n := a.eval(p.expr())
		if n > 0 {
			a.writes = append(a.writes, dataWrite{addr: a.addr, zeros: n})
			a.addr += n
		}
	case "org":
		a.assignPending(a.addr)
		a.addr = a.eval(p.expr())
	case "const":
		a.assignPending(a.addr)
		id, _ := p.ident()
		a.syms[id] = &Sym{isConst: true, expr: p.expr()}
	case "input":
		a.assignPending(a.addr)
		for {
			a.inputs = append(a.inputs, p.expr())
			if p.peek() != ',' {
				break
			}
			p.pos++
		}
	}
}

// regOperand reads a register name (r0..r7 or sp).
func (p *parser) regOperand() int {
	id, ok := p.ident()
	if !ok {
		return 0
	}
	if r, ok := regNames[strings.ToLower(id)]; ok {
		return r
	}
	return 0
}

func (p *parser) comma() {
	if p.peek() == ',' {
		p.pos++
	}
}

// srcOperand reads s: a register or #expression.
func (p *parser) srcOperand(ins *Instr) {
	if p.peek() == '#' {
		p.pos++
		ins.sExpr = p.expr()
		ins.rs = -1
		return
	}
	ins.rs = p.regOperand()
}

// memOperand reads m: [r], [r + e], [r - e] or [e].
func (p *parser) memOperand(ins *Instr) {
	if p.peek() == '[' {
		p.pos++
	}
	ins.mBase = -1
	save := p.pos
	if id, ok := p.ident(); ok {
		if r, isReg := regNames[strings.ToLower(id)]; isReg {
			ins.mBase = r
			switch p.peek() {
			case '+':
				p.pos++
				ins.mExpr = p.expr()
			case '-':
				p.pos++
				ins.mExpr = p.expr()
				ins.mNeg = true
			}
			if p.peek() == ']' {
				p.pos++
			}
			return
		}
	}
	p.pos = save
	ins.mExpr = p.expr()
	if p.peek() == ']' {
		p.pos++
	}
}

func (a *Asm) instruction(name string, p *parser) {
	def, ok := opTable[name]
	if !ok {
		return
	}
	ins := Instr{op: def.op, rd: 0, rs: -1, mBase: -1}
	switch def.form {
	case fD:
		ins.rd = p.regOperand()
	case fDS:
		ins.rd = p.regOperand()
		p.comma()
		p.srcOperand(&ins)
	case fDM:
		ins.rd = p.regOperand()
		p.comma()
		p.memOperand(&ins)
	case fS:
		p.srcOperand(&ins)
	case fT:
		ins.tExpr = p.expr()
	}
	a.prog = append(a.prog, ins)
}

// build places the data in memory and resolves every expression.
func (a *Asm) build() *machine {
	m := &machine{}
	m.reg[7] = memSize
	for _, w := range a.writes {
		if w.expr != nil {
			v := a.eval(w.expr)
			for i := int64(0); i < w.width; i++ {
				m.poke(w.addr+i, byte(v>>(8*uint(i))))
			}
			continue
		}
		for i := int64(0); i < w.zeros && i < memSize; i++ {
			m.poke(w.addr+i, 0)
		}
		for i, b := range w.bytes {
			m.poke(w.addr+int64(i), b)
		}
	}
	for i := range a.prog {
		ins := &a.prog[i]
		if ins.sExpr != nil {
			ins.sVal = uint32(a.eval(ins.sExpr))
		}
		if ins.mExpr != nil {
			v := a.eval(ins.mExpr)
			if ins.mNeg {
				v = -v
			}
			ins.mOff = uint32(v)
		}
		if ins.tExpr != nil {
			ins.tVal = uint32(a.eval(ins.tExpr))
		}
	}
	for _, e := range a.inputs {
		m.inputs = append(m.inputs, uint32(a.eval(e)))
	}
	m.prog = a.prog
	return m
}

// ============================================================ machine

type machine struct {
	prog       []Instr
	reg        [8]uint32
	zf, nf     bool
	cf, vf     bool
	mem        [memSize]byte
	hasHandler bool
	handler    uint32
	inputs     []uint32
	inPos      int
	steps      int
	pc         int
	out        *bufio.Writer
	needNL     bool // last output was outc of a character other than newline
}

func (m *machine) poke(addr int64, b byte) {
	if addr >= 0 && addr < memSize {
		m.mem[addr] = b
	}
}

func (m *machine) src(ins *Instr) uint32 {
	if ins.rs >= 0 {
		return m.reg[ins.rs]
	}
	return ins.sVal
}

func (m *machine) setZN(v uint32) {
	m.zf = v == 0
	m.nf = v&0x80000000 != 0
}

// inRange reports whether the n bytes at addr are all inside memory.
func (m *machine) inRange(addr, n uint32) bool {
	return uint64(addr)+uint64(n) <= memSize
}

func (m *machine) load32(addr uint32) uint32 {
	b := m.mem[addr : addr+4]
	return uint32(b[0]) | uint32(b[1])<<8 | uint32(b[2])<<16 | uint32(b[3])<<24
}

func (m *machine) store32(addr, v uint32) {
	m.mem[addr] = byte(v)
	m.mem[addr+1] = byte(v >> 8)
	m.mem[addr+2] = byte(v >> 16)
	m.mem[addr+3] = byte(v >> 24)
}

// ea returns the effective address of a memory operand.
func (m *machine) ea(ins *Instr) uint32 {
	a := ins.mOff
	if ins.mBase >= 0 {
		a += m.reg[ins.mBase]
	}
	return a
}

// cond reports whether a jump instruction is taken.
func (m *machine) cond(op int) bool {
	z, n, c, v := m.zf, m.nf, m.cf, m.vf
	switch op {
	case opJmp:
		return true
	case opJz:
		return z
	case opJnz:
		return !z
	case opJc, opJb:
		return c
	case opJnc, opJae:
		return !c
	case opJn:
		return n
	case opJnn:
		return !n
	case opJv:
		return v
	case opJnv:
		return !v
	case opJlt:
		return n != v
	case opJge:
		return n == v
	case opJgt:
		return !z && n == v
	case opJle:
		return z || n != v
	case opJa:
		return !c && !z
	case opJbe:
		return c || z
	}
	return false
}

// exec runs one instruction, which has index idx. It returns the index of the
// next instruction, a fault code (0 for none) and whether the program halted.
// On a fault nothing has been changed.
func (m *machine) exec(ins *Instr, idx int) (next int, fault int, halt bool) {
	next = idx + 1
	n := len(m.prog)
	R := &m.reg
	d := ins.rd
	switch ins.op {
	case opMov:
		v := m.src(ins)
		R[d] = v
		m.setZN(v)

	case opAdd, opAdc:
		a, b := R[d], m.src(ins)
		var cin uint64
		if ins.op == opAdc && m.cf {
			cin = 1
		}
		sum := uint64(a) + uint64(b) + cin
		res := uint32(sum)
		R[d] = res
		m.setZN(res)
		m.cf = sum>>32 != 0
		m.vf = (a^res)&(b^res)&0x80000000 != 0

	case opSub, opSbc, opCmp:
		a, b := R[d], m.src(ins)
		var cin uint32
		if ins.op == opSbc && m.cf {
			cin = 1
		}
		res := a - b - cin
		m.cf = uint64(a) < uint64(b)+uint64(cin)
		m.vf = (a^b)&(a^res)&0x80000000 != 0
		m.setZN(res)
		if ins.op != opCmp {
			R[d] = res
		}

	case opMul:
		res := R[d] * m.src(ins)
		R[d] = res
		m.setZN(res)

	case opMulh:
		p := int64(int32(R[d])) * int64(int32(m.src(ins)))
		res := uint32(uint64(p) >> 32)
		R[d] = res
		m.setZN(res)

	case opDiv, opRem:
		sa, sb := int32(R[d]), int32(m.src(ins))
		if sb == 0 {
			return next, 1, false
		}
		if sa == minInt32 && sb == -1 {
			return next, 2, false
		}
		var res int32
		if ins.op == opDiv {
			res = sa / sb
		} else {
			res = sa % sb
		}
		R[d] = uint32(res)
		m.setZN(R[d])

	case opUdiv, opUrem:
		a, b := R[d], m.src(ins)
		if b == 0 {
			return next, 1, false
		}
		var res uint32
		if ins.op == opUdiv {
			res = a / b
		} else {
			res = a % b
		}
		R[d] = res
		m.setZN(res)

	case opAnd, opOr, opXor, opTst:
		a, b := R[d], m.src(ins)
		var res uint32
		switch ins.op {
		case opOr:
			res = a | b
		case opXor:
			res = a ^ b
		default:
			res = a & b
		}
		if ins.op != opTst {
			R[d] = res
		}
		m.setZN(res)

	case opNot:
		res := ^R[d]
		R[d] = res
		m.setZN(res)

	case opNeg:
		b := R[d]
		res := -b
		R[d] = res
		m.setZN(res)
		m.cf = b != 0
		m.vf = b&res&0x80000000 != 0

	case opShl, opShr, opSar, opRor:
		a := R[d]
		k := m.src(ins) & 31
		res := a
		if k != 0 {
			switch ins.op {
			case opShl:
				res = a << k
				m.cf = (a>>(32-k))&1 != 0
			case opShr:
				res = a >> k
				m.cf = (a>>(k-1))&1 != 0
			case opSar:
				res = uint32(int32(a) >> k)
				m.cf = (a>>(k-1))&1 != 0
			default: // opRor
				res = bits.RotateLeft32(a, -int(k))
				m.cf = (a>>(k-1))&1 != 0
			}
		}
		R[d] = res
		m.setZN(res)

	case opLd, opLdb, opLdbs:
		a := m.ea(ins)
		size := uint32(1)
		if ins.op == opLd {
			size = 4
		}
		if !m.inRange(a, size) {
			return next, 3, false
		}
		switch ins.op {
		case opLd:
			R[d] = m.load32(a)
		case opLdb:
			R[d] = uint32(m.mem[a])
		default:
			R[d] = uint32(int32(int8(m.mem[a])))
		}

	case opSt:
		a := m.ea(ins)
		if !m.inRange(a, 4) {
			return next, 3, false
		}
		m.store32(a, R[d])

	case opStb:
		a := m.ea(ins)
		if !m.inRange(a, 1) {
			return next, 3, false
		}
		m.mem[a] = byte(R[d])

	case opLea:
		R[d] = m.ea(ins)

	case opPush:
		v := m.src(ins)
		nsp := R[7] - 4
		if !m.inRange(nsp, 4) {
			return next, 3, false
		}
		m.store32(nsp, v)
		R[7] = nsp

	case opPop:
		sp := R[7]
		if !m.inRange(sp, 4) {
			return next, 3, false
		}
		v := m.load32(sp)
		R[7] = sp + 4
		R[d] = v

	case opCall, opCallr:
		t := ins.tVal
		if ins.op == opCallr {
			t = R[d]
		}
		if uint64(t) >= uint64(n) {
			return next, 4, false
		}
		nsp := R[7] - 4
		if !m.inRange(nsp, 4) {
			return next, 3, false
		}
		m.store32(nsp, uint32(idx+1))
		R[7] = nsp
		next = int(t)

	case opRet:
		sp := R[7]
		if !m.inRange(sp, 4) {
			return next, 3, false
		}
		t := m.load32(sp)
		if uint64(t) >= uint64(n) {
			return next, 4, false
		}
		R[7] = sp + 4
		next = int(t)

	case opJmpr:
		t := R[d]
		if uint64(t) >= uint64(n) {
			return next, 4, false
		}
		next = int(t)

	case opTrap:
		if ins.tVal == 0xFFFFFFFF {
			m.hasHandler = false
		} else {
			m.hasHandler = true
			m.handler = ins.tVal
		}

	case opOut:
		fmt.Fprintf(m.out, "%d\n", int32(R[d]))
		m.needNL = false

	case opOutu:
		fmt.Fprintf(m.out, "%d\n", R[d])
		m.needNL = false

	case opOutx:
		fmt.Fprintf(m.out, "%08x\n", R[d])
		m.needNL = false

	case opOutc:
		v := R[d]
		if v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF) {
			return next, 5, false
		}
		var buf [utf8.UTFMax]byte
		k := utf8.EncodeRune(buf[:], rune(v))
		m.out.Write(buf[:k])
		m.needNL = v != '\n'

	case opIn:
		if m.inPos < len(m.inputs) {
			R[d] = m.inputs[m.inPos]
			m.inPos++
			m.cf = false
		} else {
			R[d] = 0
			m.cf = true
		}

	case opNop:

	case opHalt:
		return next, 0, true

	default:
		if ins.op >= opJmp && ins.op <= opJbe && m.cond(ins.op) {
			if uint64(ins.tVal) >= uint64(n) {
				return next, 4, false
			}
			next = int(ins.tVal)
		}
	}
	return next, 0, false
}

// raise handles a fault with code at instruction idx. It returns the final
// status line and true if the program stops, otherwise it sets up the handler.
func (m *machine) raise(code, idx int) (string, bool) {
	if m.hasHandler {
		h := m.handler
		m.hasHandler = false
		if uint64(h) >= uint64(len(m.prog)) {
			return fmt.Sprintf("FAULT 4 at %d", idx), true
		}
		m.reg[0] = uint32(code)
		m.reg[1] = uint32(idx)
		m.pc = int(h)
		return "", false
	}
	return fmt.Sprintf("FAULT %d at %d", code, idx), true
}

// run executes the program and returns the status line (HALT, FAULT n at i, LIMIT).
func (m *machine) run() string {
	n := len(m.prog)
	last := -1 // last executed instruction
	for {
		if m.steps >= stepLimit {
			return "LIMIT"
		}
		if m.pc >= n {
			// Running past the last instruction is fault 4 at the last executed one.
			if s, stop := m.raise(4, last); stop {
				return s
			}
			continue
		}
		idx := m.pc
		m.steps++
		last = idx
		next, fault, halt := m.exec(&m.prog[idx], idx)
		if halt {
			return "HALT"
		}
		if fault != 0 {
			if s, stop := m.raise(fault, idx); stop {
				return s
			}
			continue
		}
		m.pc = next
	}
}

// ============================================================ main

func main() {
	src, _ := io.ReadAll(os.Stdin)
	a := &Asm{syms: map[string]*Sym{}}
	for _, line := range strings.Split(string(src), "\n") {
		a.line(stripComment(line))
	}
	a.assignPending(int64(len(a.prog)))
	m := a.build()

	w := bufio.NewWriter(os.Stdout)
	defer w.Flush()
	m.out = w

	status := m.run()
	if m.needNL {
		w.WriteByte('\n')
	}
	w.WriteString(status)
	w.WriteByte('\n')

	var sb strings.Builder
	for i := 0; i < 8; i++ {
		if i > 0 {
			sb.WriteByte(' ')
		}
		fmt.Fprintf(&sb, "r%d=%d", i, int32(m.reg[i]))
	}
	w.WriteString(sb.String())
	w.WriteByte('\n')

	f := []byte("----")
	if m.zf {
		f[0] = 'Z'
	}
	if m.nf {
		f[1] = 'N'
	}
	if m.cf {
		f[2] = 'C'
	}
	if m.vf {
		f[3] = 'V'
	}
	w.WriteString("flags=")
	w.Write(f)
	w.WriteByte('\n')
}
