// Assembler and emulator for the small 32-bit machine described in the task.
// Reads the program from standard input, writes the run's output to standard output.
package main

import (
	"bufio"
	"fmt"
	"io"
	"os"
	"strconv"
	"strings"
	"unicode/utf8"
)

const (
	maxSteps = 200000
	memSize  = 4096
)

func fail(msg string) {
	fmt.Fprintln(os.Stderr, "error: "+msg)
	os.Exit(1)
}

// ===================================================================
// Lexer
// ===================================================================

const (
	tkEOF = iota
	tkIdent
	tkNum
	tkStr
	tkPunct
)

type token struct {
	kind int
	text string
	num  int64
	str  []byte
}

func isLetter(c byte) bool {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'
}

func isDigit(c byte) bool { return c >= '0' && c <= '9' }

func isAlnum(c byte) bool { return isLetter(c) || isDigit(c) }

// parseNumber parses decimal or 0x hex digits; arithmetic wraps at 64 bits.
func parseNumber(s string) (int64, bool) {
	base := int64(10)
	digits := s
	if len(s) > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X') {
		base = 16
		digits = s[2:]
	}
	var v int64
	for i := 0; i < len(digits); i++ {
		c := digits[i]
		var d int64
		switch {
		case c >= '0' && c <= '9':
			d = int64(c - '0')
		case c >= 'a' && c <= 'f':
			d = int64(c-'a') + 10
		case c >= 'A' && c <= 'F':
			d = int64(c-'A') + 10
		default:
			return 0, false
		}
		if d >= base {
			return 0, false
		}
		v = v*base + d
	}
	return v, true
}

// lexLine splits one source line into tokens. A ';' outside a literal ends the line.
func lexLine(s string) []token {
	var toks []token
	n := len(s)
	i := 0
	for i < n {
		c := s[i]
		switch {
		case c == ' ' || c == '\t' || c == '\r':
			i++
		case c == ';':
			return toks
		case isLetter(c) || (c == '.' && i+1 < n && isLetter(s[i+1])):
			j := i + 1
			for j < n && isAlnum(s[j]) {
				j++
			}
			toks = append(toks, token{kind: tkIdent, text: s[i:j]})
			i = j
		case isDigit(c):
			j := i
			for j < n && isAlnum(s[j]) {
				j++
			}
			v, ok := parseNumber(s[i:j])
			if !ok {
				fail("bad number " + s[i:j])
			}
			toks = append(toks, token{kind: tkNum, num: v})
			i = j
		case c == '\'':
			// character literal: one character (or one escape) between quotes
			j := i + 1
			var v int64
			if j < n && s[j] == '\\' && j+1 < n {
				switch s[j+1] {
				case 'n':
					v = '\n'
				case 't':
					v = '\t'
				case '0':
					v = 0
				default:
					v = int64(s[j+1])
				}
				j += 2
			} else if j < n {
				r, size := utf8.DecodeRuneInString(s[j:])
				v = int64(r)
				j += size
			}
			if j < n && s[j] == '\'' {
				j++
			}
			toks = append(toks, token{kind: tkNum, num: v})
			i = j
		case c == '"':
			j := i + 1
			var buf []byte
			for j < n && s[j] != '"' {
				if s[j] == '\\' && j+1 < n {
					switch s[j+1] {
					case 'n':
						buf = append(buf, '\n')
						j += 2
						continue
					case '"':
						buf = append(buf, '"')
						j += 2
						continue
					case '\\':
						buf = append(buf, '\\')
						j += 2
						continue
					}
				}
				buf = append(buf, s[j])
				j++
			}
			j++ // closing quote
			toks = append(toks, token{kind: tkStr, str: buf})
			i = j
		default:
			if i+1 < n && (s[i:i+2] == "<<" || s[i:i+2] == ">>") {
				toks = append(toks, token{kind: tkPunct, text: s[i : i+2]})
				i += 2
			} else {
				if strings.IndexByte(":,[]+-*/%&^|~()#", c) >= 0 {
					toks = append(toks, token{kind: tkPunct, text: s[i : i+1]})
				}
				i++
			}
		}
	}
	return toks
}

// ===================================================================
// Expressions and parser
// ===================================================================

const (
	eNum = iota
	eName
	eUnary
	eBin
)

type Expr struct {
	kind int
	op   string
	val  int64
	name string
	l, r *Expr
}

// Binary levels, loosest first.
var binLevels = [][]string{
	{"|"},
	{"^"},
	{"&"},
	{"<<", ">>"},
	{"+", "-"},
	{"*", "/", "%"},
}

type parser struct {
	toks []token
	pos  int
}

func (p *parser) peek() token {
	if p.pos < len(p.toks) {
		return p.toks[p.pos]
	}
	return token{kind: tkEOF}
}

func (p *parser) atPunct(s string) bool {
	t := p.peek()
	return t.kind == tkPunct && t.text == s
}

func (p *parser) expectPunct(s string) {
	if !p.atPunct(s) {
		fail("expected " + s)
	}
	p.pos++
}

func contains(list []string, s string) bool {
	for _, x := range list {
		if x == s {
			return true
		}
	}
	return false
}

func (p *parser) parseExpr() *Expr { return p.parseLevel(0) }

func (p *parser) parseLevel(level int) *Expr {
	if level == len(binLevels) {
		return p.parseUnary()
	}
	l := p.parseLevel(level + 1)
	for {
		t := p.peek()
		if t.kind != tkPunct || !contains(binLevels[level], t.text) {
			return l
		}
		p.pos++
		r := p.parseLevel(level + 1)
		l = &Expr{kind: eBin, op: t.text, l: l, r: r}
	}
}

func (p *parser) parseUnary() *Expr {
	t := p.peek()
	if t.kind == tkPunct && (t.text == "-" || t.text == "~") {
		p.pos++
		return &Expr{kind: eUnary, op: t.text, l: p.parseUnary()}
	}
	return p.parsePrimary()
}

func (p *parser) parsePrimary() *Expr {
	t := p.peek()
	switch t.kind {
	case tkNum:
		p.pos++
		return &Expr{kind: eNum, val: t.num}
	case tkIdent:
		p.pos++
		return &Expr{kind: eName, name: t.text}
	case tkPunct:
		if t.text == "(" {
			p.pos++
			e := p.parseExpr()
			p.expectPunct(")")
			return e
		}
	}
	fail("bad expression")
	return nil
}

func regIndex(s string) (int, bool) {
	l := strings.ToLower(s)
	if l == "sp" {
		return 7, true
	}
	if len(l) == 2 && l[0] == 'r' && l[1] >= '0' && l[1] <= '7' {
		return int(l[1] - '0'), true
	}
	return 0, false
}

// ===================================================================
// Operands and instructions
// ===================================================================

const (
	okNone = iota
	okReg
	okImm // #e, or a bare expression (jump target, trap target, ...)
	okMem
)

// Opnd is one operand. For okMem: reg is the base register, or -1 for [e];
// minus/hasOff describe [r - e] / [r + e]; e is the offset (or the address for [e]).
type Opnd struct {
	kind   int
	reg    int
	minus  bool
	hasOff bool
	e      *Expr
	val    int64
}

func (p *parser) parseOperand() Opnd {
	t := p.peek()
	if t.kind == tkPunct && t.text == "[" {
		p.pos++
		if t2 := p.peek(); t2.kind == tkIdent {
			if r, ok := regIndex(t2.text); ok {
				p.pos++
				if p.atPunct("]") {
					p.pos++
					return Opnd{kind: okMem, reg: r}
				}
				minus := false
				if p.atPunct("-") {
					minus = true
				} else if !p.atPunct("+") {
					fail("bad memory operand")
				}
				p.pos++
				e := p.parseExpr()
				p.expectPunct("]")
				return Opnd{kind: okMem, reg: r, minus: minus, hasOff: true, e: e}
			}
		}
		e := p.parseExpr()
		p.expectPunct("]")
		return Opnd{kind: okMem, reg: -1, e: e}
	}
	if t.kind == tkPunct && t.text == "#" {
		p.pos++
		return Opnd{kind: okImm, e: p.parseExpr()}
	}
	if t.kind == tkIdent {
		if r, ok := regIndex(t.text); ok {
			p.pos++
			return Opnd{kind: okReg, reg: r}
		}
	}
	return Opnd{kind: okImm, e: p.parseExpr()}
}

const (
	opNOP = iota
	opHALT
	opMOV
	opADD
	opSUB
	opADC
	opSBC
	opMUL
	opMULH
	opDIV
	opREM
	opUDIV
	opUREM
	opAND
	opOR
	opXOR
	opNOT
	opNEG
	opSHL
	opSHR
	opSAR
	opROR
	opCMP
	opTST
	opLD
	opLDB
	opLDBS
	opST
	opSTB
	opLEA
	opPUSH
	opPOP
	opJMP
	opJZ
	opJNZ
	opJC
	opJNC
	opJN
	opJNN
	opJV
	opJNV
	opJLT
	opJGE
	opJGT
	opJLE
	opJB
	opJAE
	opJA
	opJBE
	opCALL
	opRET
	opCALLR
	opJMPR
	opTRAP
	opOUT
	opOUTU
	opOUTX
	opOUTC
	opIN
)

var opNames = map[string]int{
	"nop": opNOP, "halt": opHALT, "mov": opMOV,
	"add": opADD, "sub": opSUB, "adc": opADC, "sbc": opSBC,
	"mul": opMUL, "mulh": opMULH, "div": opDIV, "rem": opREM,
	"udiv": opUDIV, "urem": opUREM,
	"and": opAND, "or": opOR, "xor": opXOR, "not": opNOT, "neg": opNEG,
	"shl": opSHL, "shr": opSHR, "sar": opSAR, "ror": opROR,
	"cmp": opCMP, "tst": opTST,
	"ld": opLD, "ldb": opLDB, "ldbs": opLDBS,
	"st": opST, "stb": opSTB, "lea": opLEA,
	"push": opPUSH, "pop": opPOP,
	"jmp": opJMP, "jz": opJZ, "jnz": opJNZ, "jc": opJC, "jnc": opJNC,
	"jn": opJN, "jnn": opJNN, "jv": opJV, "jnv": opJNV,
	"jlt": opJLT, "jge": opJGE, "jgt": opJGT, "jle": opJLE,
	"jb": opJB, "jae": opJAE, "ja": opJA, "jbe": opJBE,
	"call": opCALL, "ret": opRET, "callr": opCALLR, "jmpr": opJMPR,
	"trap": opTRAP,
	"out": opOUT, "outu": opOUTU, "outx": opOUTX, "outc": opOUTC,
	"in": opIN,
}

type Instr struct {
	op   int
	a, b Opnd
}

// ===================================================================
// Assembler (two passes: layout, then evaluation)
// ===================================================================

type dataItem struct {
	kind  byte // 'w' word list, 'b' byte list, 't' raw bytes, 's' zeros
	addr  int64
	exprs []*Expr
	bytes []byte
	n     int64
}

type assembler struct {
	labels   map[string]int64
	consts   map[string]*Expr
	constVal map[string]int64
	frozen   bool // true once all names are known
	addr     int64
	pending  []string
	instrs   []Instr
	data     []dataItem
	inputs   []uint32
}

func (a *assembler) lookup(name string) int64 {
	if v, ok := a.labels[name]; ok {
		return v
	}
	if e, ok := a.consts[name]; ok {
		if a.frozen {
			if v, ok := a.constVal[name]; ok {
				return v
			}
			v := a.eval(e)
			a.constVal[name] = v
			return v
		}
		return a.eval(e)
	}
	return 0
}

func (a *assembler) eval(e *Expr) int64 {
	switch e.kind {
	case eNum:
		return e.val
	case eName:
		return a.lookup(e.name)
	case eUnary:
		v := a.eval(e.l)
		if e.op == "-" {
			return -v
		}
		return ^v
	}
	x := a.eval(e.l)
	y := a.eval(e.r)
	switch e.op {
	case "|":
		return x | y
	case "^":
		return x ^ y
	case "&":
		return x & y
	case "<<":
		return x << uint(y&63)
	case ">>":
		return x >> uint(y&63)
	case "+":
		return x + y
	case "-":
		return x - y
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
	}
	return 0
}

// flush gives all pending labels the value v.
func (a *assembler) flush(v int64) {
	for _, name := range a.pending {
		a.labels[name] = v
	}
	a.pending = a.pending[:0]
}

func (a *assembler) line(s string) {
	toks := lexLine(s)
	p := &parser{toks: toks}
	for p.pos+1 < len(toks) && toks[p.pos].kind == tkIdent &&
		toks[p.pos+1].kind == tkPunct && toks[p.pos+1].text == ":" {
		a.pending = append(a.pending, toks[p.pos].text)
		p.pos += 2
	}
	if p.pos >= len(toks) {
		return
	}
	first := toks[p.pos]
	if first.kind != tkIdent {
		fail("bad line: " + s)
	}
	p.pos++
	name := strings.ToLower(first.text)
	if name[0] == '.' {
		a.directive(name, p)
		return
	}
	a.flush(int64(len(a.instrs)))
	a.instrs = append(a.instrs, a.instruction(name, p))
}

func (a *assembler) directive(name string, p *parser) {
	switch name {
	case ".word", ".byte":
		a.flush(a.addr)
		var es []*Expr
		for {
			es = append(es, p.parseExpr())
			if !p.atPunct(",") {
				break
			}
			p.pos++
		}
		kind := byte('w')
		size := int64(4)
		if name == ".byte" {
			kind = 'b'
			size = 1
		}
		a.data = append(a.data, dataItem{kind: kind, addr: a.addr, exprs: es})
		a.addr += size * int64(len(es))
	case ".text":
		a.flush(a.addr)
		var buf []byte
		for {
			t := p.peek()
			if t.kind != tkStr {
				fail("bad .text")
			}
			p.pos++
			buf = append(buf, t.str...)
			if !p.atPunct(",") {
				break
			}
			p.pos++
		}
		a.data = append(a.data, dataItem{kind: 't', addr: a.addr, bytes: buf})
		a.addr += int64(len(buf))
	case ".space":
		a.flush(a.addr)
		n := a.eval(p.parseExpr())
		a.data = append(a.data, dataItem{kind: 's', addr: a.addr, n: n})
		a.addr += n
	case ".org":
		a.flush(a.addr)
		a.addr = a.eval(p.parseExpr())
	case ".const":
		a.flush(a.addr)
		t := p.peek()
		if t.kind != tkIdent {
			fail("bad .const")
		}
		p.pos++
		a.consts[t.text] = p.parseExpr()
	case ".input":
		a.flush(a.addr)
		for {
			v := a.eval(p.parseExpr())
			a.inputs = append(a.inputs, uint32(v))
			if !p.atPunct(",") {
				break
			}
			p.pos++
		}
	default:
		fail("unknown directive " + name)
	}
}

func (a *assembler) instruction(name string, p *parser) Instr {
	op, ok := opNames[name]
	if !ok {
		fail("unknown instruction " + name)
	}
	ins := Instr{op: op}
	if p.peek().kind != tkEOF {
		ins.a = p.parseOperand()
		if p.atPunct(",") {
			p.pos++
			ins.b = p.parseOperand()
		}
	}
	return ins
}

func (a *assembler) resolve(o *Opnd) {
	if o.e != nil {
		o.val = a.eval(o.e)
	}
}

func putByte(mem []byte, addr int64, b byte) {
	if addr >= 0 && addr < int64(len(mem)) {
		mem[addr] = b
	}
}

func (a *assembler) writeData(mem []byte) {
	for _, d := range a.data {
		switch d.kind {
		case 'w':
			for k, e := range d.exprs {
				v := uint32(a.eval(e))
				for j := int64(0); j < 4; j++ {
					putByte(mem, d.addr+4*int64(k)+j, byte(v>>(8*uint(j))))
				}
			}
		case 'b':
			for k, e := range d.exprs {
				putByte(mem, d.addr+int64(k), byte(a.eval(e)))
			}
		case 't':
			for k, c := range d.bytes {
				putByte(mem, d.addr+int64(k), c)
			}
		case 's':
			lo, hi := d.addr, d.addr+d.n
			if lo < 0 {
				lo = 0
			}
			if hi > int64(len(mem)) {
				hi = int64(len(mem))
			}
			for x := lo; x < hi; x++ {
				mem[x] = 0
			}
		}
	}
}

// ===================================================================
// Machine
// ===================================================================

type machine struct {
	regs     [8]uint32
	z, n, c  bool
	v        bool
	mem      []byte
	pc       int
	steps    int
	hasH     bool
	handler  int64
	instrs   []Instr
	nInstr   int
	inputs   []uint32
	inPos    int
	out      *bufio.Writer
	needNL   bool
	lastExec int
}

func (m *machine) setZN(r uint32) {
	m.z = r == 0
	m.n = r&0x80000000 != 0
}

// addc returns x + y + cin with carry out and signed overflow.
func addc(x, y, cin uint32) (uint32, bool, bool) {
	s := uint64(x) + uint64(y) + uint64(cin)
	r := uint32(s)
	c := s>>32 != 0
	v := ((x^r)&(y^r))>>31 != 0
	return r, c, v
}

// subc returns x - y - cin with borrow and signed overflow.
func subc(x, y, cin uint32) (uint32, bool, bool) {
	r := x - y - cin
	borrow := uint64(x) < uint64(y)+uint64(cin)
	v := ((x^y)&(x^r))>>31 != 0
	return r, borrow, v
}

// src returns the value of a register or immediate operand (lowest 32 bits).
func (m *machine) src(o *Opnd) uint32 {
	if o.kind == okReg {
		return m.regs[o.reg]
	}
	return uint32(o.val)
}

// ea computes the effective address of a memory operand.
func (m *machine) ea(o *Opnd) uint32 {
	if o.reg < 0 {
		return uint32(o.val)
	}
	base := m.regs[o.reg]
	if !o.hasOff {
		return base
	}
	off := uint32(o.val)
	if o.minus {
		return base - off
	}
	return base + off
}

func (m *machine) read(addr uint32, size int) (uint32, bool) {
	if uint64(addr)+uint64(size) > memSize {
		return 0, false
	}
	var w uint32
	for k := size - 1; k >= 0; k-- {
		w = w<<8 | uint32(m.mem[int(addr)+k])
	}
	return w, true
}

func (m *machine) write(addr uint32, v uint32, size int) bool {
	if uint64(addr)+uint64(size) > memSize {
		return false
	}
	for k := 0; k < size; k++ {
		m.mem[int(addr)+k] = byte(v >> (8 * uint(k)))
	}
	return true
}

// target checks a jump target (lowest 32 bits, signed) and returns the instruction number.
func (m *machine) target(v int64) (int, bool) {
	t := int64(int32(uint32(v)))
	if t < 0 || t >= int64(m.nInstr) {
		return 0, false
	}
	return int(t), true
}

func (m *machine) cond(op int) bool {
	switch op {
	case opJMP:
		return true
	case opJZ:
		return m.z
	case opJNZ:
		return !m.z
	case opJC, opJB:
		return m.c
	case opJNC, opJAE:
		return !m.c
	case opJN:
		return m.n
	case opJNN:
		return !m.n
	case opJV:
		return m.v
	case opJNV:
		return !m.v
	case opJLT:
		return m.n != m.v
	case opJGE:
		return m.n == m.v
	case opJGT:
		return !m.z && m.n == m.v
	case opJLE:
		return m.z || m.n != m.v
	case opJA:
		return !m.c && !m.z
	case opJBE:
		return m.c || m.z
	}
	return false
}

func (m *machine) writeLine(s string) {
	m.out.WriteString(s)
	m.out.WriteByte('\n')
	m.needNL = false
}

// exec runs instruction i. It returns a fault code (0 if none), or halted=true.
// Every faulting path returns before changing any state.
func (m *machine) exec(i int) (int, bool) {
	ins := &m.instrs[i]
	a := &ins.a
	b := &ins.b
	switch ins.op {
	case opNOP:
	case opHALT:
		return 0, true

	case opMOV:
		y := m.src(b)
		m.regs[a.reg] = y
		m.setZN(y)

	case opADD, opADC, opSUB, opSBC, opCMP:
		x := m.regs[a.reg]
		y := m.src(b)
		var cin uint32
		if (ins.op == opADC || ins.op == opSBC) && m.c {
			cin = 1
		}
		var r uint32
		var c, ov bool
		if ins.op == opADD || ins.op == opADC {
			r, c, ov = addc(x, y, cin)
		} else {
			r, c, ov = subc(x, y, cin)
		}
		if ins.op != opCMP {
			m.regs[a.reg] = r
		}
		m.setZN(r)
		m.c = c
		m.v = ov

	case opMUL:
		r := m.regs[a.reg] * m.src(b)
		m.regs[a.reg] = r
		m.setZN(r)

	case opMULH:
		p := int64(int32(m.regs[a.reg])) * int64(int32(m.src(b)))
		r := uint32(p >> 32)
		m.regs[a.reg] = r
		m.setZN(r)

	case opDIV, opREM:
		x := int32(m.regs[a.reg])
		y := int32(m.src(b))
		if y == 0 {
			return 1, false
		}
		if x == -2147483648 && y == -1 {
			return 2, false
		}
		var r int32
		if ins.op == opDIV {
			r = x / y
		} else {
			r = x % y
		}
		m.regs[a.reg] = uint32(r)
		m.setZN(uint32(r))

	case opUDIV, opUREM:
		x := m.regs[a.reg]
		y := m.src(b)
		if y == 0 {
			return 1, false
		}
		var r uint32
		if ins.op == opUDIV {
			r = x / y
		} else {
			r = x % y
		}
		m.regs[a.reg] = r
		m.setZN(r)

	case opAND, opOR, opXOR, opTST:
		x := m.regs[a.reg]
		y := m.src(b)
		var r uint32
		switch ins.op {
		case opOR:
			r = x | y
		case opXOR:
			r = x ^ y
		default:
			r = x & y
		}
		if ins.op != opTST {
			m.regs[a.reg] = r
		}
		m.setZN(r)

	case opNOT:
		r := ^m.regs[a.reg]
		m.regs[a.reg] = r
		m.setZN(r)

	case opNEG:
		r, c, ov := subc(0, m.regs[a.reg], 0)
		m.regs[a.reg] = r
		m.setZN(r)
		m.c = c
		m.v = ov

	case opSHL, opSHR, opSAR, opROR:
		x := m.regs[a.reg]
		n := m.src(b) & 31
		r := x
		if n != 0 {
			var c uint32
			switch ins.op {
			case opSHL:
				r = x << n
				c = (x >> (32 - n)) & 1
			case opSHR:
				r = x >> n
				c = (x >> (n - 1)) & 1
			case opSAR:
				r = uint32(int32(x) >> n)
				c = (x >> (n - 1)) & 1
			case opROR:
				r = (x >> n) | (x << (32 - n))
				c = (x >> (n - 1)) & 1
			}
			m.c = c == 1
		}
		m.regs[a.reg] = r
		m.setZN(r)

	case opLD, opLDB, opLDBS:
		addr := m.ea(b)
		size := 4
		if ins.op != opLD {
			size = 1
		}
		w, ok := m.read(addr, size)
		if !ok {
			return 3, false
		}
		if ins.op == opLDBS {
			w = uint32(int32(int8(w)))
		}
		m.regs[a.reg] = w

	case opST, opSTB:
		addr := m.ea(b)
		size := 4
		if ins.op == opSTB {
			size = 1
		}
		if !m.write(addr, m.regs[a.reg], size) {
			return 3, false
		}

	case opLEA:
		m.regs[a.reg] = m.ea(b)

	case opPUSH:
		v := m.src(a)
		sp := m.regs[7] - 4
		if !m.write(sp, v, 4) {
			return 3, false
		}
		m.regs[7] = sp

	case opPOP:
		v, ok := m.read(m.regs[7], 4)
		if !ok {
			return 3, false
		}
		m.regs[7] += 4
		m.regs[a.reg] = v

	case opJMP, opJZ, opJNZ, opJC, opJNC, opJN, opJNN, opJV, opJNV,
		opJLT, opJGE, opJGT, opJLE, opJB, opJAE, opJA, opJBE:
		if m.cond(ins.op) {
			t, ok := m.target(a.val)
			if !ok {
				return 4, false
			}
			m.pc = t
		}

	case opCALL, opCALLR:
		var v int64
		if ins.op == opCALL {
			v = a.val
		} else {
			v = int64(m.regs[a.reg])
		}
		t, ok := m.target(v)
		if !ok {
			return 4, false
		}
		sp := m.regs[7] - 4
		if !m.write(sp, uint32(i+1), 4) {
			return 3, false
		}
		m.regs[7] = sp
		m.pc = t

	case opJMPR:
		t, ok := m.target(int64(m.regs[a.reg]))
		if !ok {
			return 4, false
		}
		m.pc = t

	case opRET:
		v, ok := m.read(m.regs[7], 4)
		if !ok {
			return 3, false
		}
		t, ok2 := m.target(int64(v))
		if !ok2 {
			return 4, false
		}
		m.regs[7] += 4
		m.pc = t

	case opTRAP:
		v := int32(uint32(a.val))
		if v == -1 {
			m.hasH = false
		} else {
			m.hasH = true
			m.handler = int64(v)
		}

	case opOUT:
		m.writeLine(strconv.FormatInt(int64(int32(m.src(a))), 10))

	case opOUTU:
		m.writeLine(strconv.FormatUint(uint64(m.src(a)), 10))

	case opOUTX:
		m.writeLine(fmt.Sprintf("%08x", m.src(a)))

	case opOUTC:
		v := m.src(a)
		if v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF) {
			return 5, false
		}
		m.out.WriteRune(rune(v))
		m.needNL = v != '\n'

	case opIN:
		if m.inPos < len(m.inputs) {
			m.regs[a.reg] = m.inputs[m.inPos]
			m.inPos++
			m.c = false
		} else {
			m.regs[a.reg] = 0
			m.c = true
		}
	}
	return 0, false
}

// fault handles a fault raised by instruction at (or by running past the end).
// It returns the final status line and true when the program stops.
func (m *machine) fault(code int, at int) (string, bool) {
	if m.hasH {
		h := m.handler
		m.hasH = false
		if h >= 0 && h < int64(m.nInstr) {
			m.regs[0] = uint32(code)
			m.regs[1] = uint32(int64(at))
			m.pc = int(h)
			return "", false
		}
		code = 4
	}
	return "FAULT " + strconv.Itoa(code) + " at " + strconv.Itoa(at), true
}

func (m *machine) run() string {
	for {
		if m.steps >= maxSteps {
			return "LIMIT"
		}
		if m.pc < 0 || m.pc >= m.nInstr {
			if st, stop := m.fault(4, m.lastExec); stop {
				return st
			}
			continue
		}
		i := m.pc
		m.steps++
		m.lastExec = i
		m.pc = i + 1
		code, halted := m.exec(i)
		if halted {
			return "HALT"
		}
		if code != 0 {
			if st, stop := m.fault(code, i); stop {
				return st
			}
		}
	}
}

// ===================================================================
// main
// ===================================================================

func main() {
	src, err := io.ReadAll(os.Stdin)
	if err != nil {
		fail(err.Error())
	}

	a := &assembler{
		labels:   map[string]int64{},
		consts:   map[string]*Expr{},
		constVal: map[string]int64{},
	}
	for _, line := range strings.Split(string(src), "\n") {
		a.line(line)
	}
	a.flush(int64(len(a.instrs)))
	a.frozen = true
	for i := range a.instrs {
		a.resolve(&a.instrs[i].a)
		a.resolve(&a.instrs[i].b)
	}

	mem := make([]byte, memSize)
	a.writeData(mem)

	m := &machine{
		mem:      mem,
		instrs:   a.instrs,
		nInstr:   len(a.instrs),
		inputs:   a.inputs,
		out:      bufio.NewWriterSize(os.Stdout, 1<<16),
		lastExec: -1,
	}
	m.regs[7] = memSize

	status := m.run()

	if m.needNL {
		m.out.WriteByte('\n')
	}
	m.out.WriteString(status)
	m.out.WriteByte('\n')
	for i := 0; i < 8; i++ {
		if i > 0 {
			m.out.WriteByte(' ')
		}
		m.out.WriteString("r" + strconv.Itoa(i) + "=" + strconv.FormatInt(int64(int32(m.regs[i])), 10))
	}
	m.out.WriteByte('\n')
	flags := []byte{'-', '-', '-', '-'}
	if m.z {
		flags[0] = 'Z'
	}
	if m.n {
		flags[1] = 'N'
	}
	if m.c {
		flags[2] = 'C'
	}
	if m.v {
		flags[3] = 'V'
	}
	m.out.WriteString("flags=" + string(flags) + "\n")
	m.out.Flush()
}
