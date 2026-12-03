// Exact JSON value tool: CANON, GET, MERGE, DIFF, SUM.
// Standard library only. Reads commands from stdin, writes results to stdout.
package main

import (
	"bufio"
	"fmt"
	"math/big"
	"os"
	"sort"
	"strconv"
	"strings"
	"unicode/utf8"
)

const (
	kNull = iota
	kBool
	kNum
	kStr
	kArr
	kObj
)

const maxDepth = 2000

// Num is an exact decimal: value = (-1)^Neg * D * 10^P.
// D has no leading or trailing zeros; D == "" means zero (Neg is false, P is 0).
type Num struct {
	Neg bool
	D   string
	P   int
}

// Value is a parsed JSON value.
// Strings and object keys are "wide" strings: every code point is stored as
// 4 bytes big-endian, so byte-wise comparison equals code point comparison and
// lone surrogates can be represented.
type Value struct {
	Kind int
	B    bool
	N    Num
	S    string
	A    []*Value
	O    map[string]*Value
}

// ---------- wide string helpers ----------

func appendWide(buf []byte, r rune) []byte {
	u := uint32(r)
	return append(buf, byte(u>>24), byte(u>>16), byte(u>>8), byte(u))
}

func wideAt(s string, i int) rune {
	return rune(uint32(s[i])<<24 | uint32(s[i+1])<<16 | uint32(s[i+2])<<8 | uint32(s[i+3]))
}

func toWide(s string) string {
	buf := make([]byte, 0, len(s)*4)
	for _, r := range s {
		buf = appendWide(buf, r)
	}
	return string(buf)
}

// ---------- parser ----------

type parser struct {
	s     string
	i     int
	depth int
}

func isDigit(c byte) bool {
	return c >= '0' && c <= '9'
}

func hexVal(c byte) (int, bool) {
	switch {
	case c >= '0' && c <= '9':
		return int(c - '0'), true
	case c >= 'a' && c <= 'f':
		return int(c-'a') + 10, true
	case c >= 'A' && c <= 'F':
		return int(c-'A') + 10, true
	}
	return 0, false
}

func hex4(s string, i int) (int, bool) {
	if i < 0 || i+4 > len(s) {
		return 0, false
	}
	v := 0
	for k := 0; k < 4; k++ {
		h, ok := hexVal(s[i+k])
		if !ok {
			return 0, false
		}
		v = v*16 + h
	}
	return v, true
}

func (p *parser) ws() {
	for p.i < len(p.s) && p.s[p.i] == ' ' {
		p.i++
	}
}

func (p *parser) parseValue() (*Value, bool) {
	p.ws()
	if p.i >= len(p.s) {
		return nil, false
	}
	c := p.s[p.i]
	switch {
	case c == '{':
		return p.parseObject()
	case c == '[':
		return p.parseArray()
	case c == '"':
		s, ok := p.parseString()
		if !ok {
			return nil, false
		}
		return &Value{Kind: kStr, S: s}, true
	case c == '-' || isDigit(c):
		return p.parseNumber()
	case strings.HasPrefix(p.s[p.i:], "true"):
		p.i += 4
		return &Value{Kind: kBool, B: true}, true
	case strings.HasPrefix(p.s[p.i:], "false"):
		p.i += 5
		return &Value{Kind: kBool, B: false}, true
	case strings.HasPrefix(p.s[p.i:], "null"):
		p.i += 4
		return &Value{Kind: kNull}, true
	}
	return nil, false
}

func (p *parser) parseObject() (*Value, bool) {
	p.depth++
	if p.depth > maxDepth {
		return nil, false
	}
	p.i++ // '{'
	obj := make(map[string]*Value)
	p.ws()
	if p.i < len(p.s) && p.s[p.i] == '}' {
		p.i++
		p.depth--
		return &Value{Kind: kObj, O: obj}, true
	}
	for {
		p.ws()
		key, ok := p.parseString()
		if !ok {
			return nil, false
		}
		p.ws()
		if p.i >= len(p.s) || p.s[p.i] != ':' {
			return nil, false
		}
		p.i++
		v, ok := p.parseValue()
		if !ok {
			return nil, false
		}
		obj[key] = v // last occurrence wins
		p.ws()
		if p.i >= len(p.s) {
			return nil, false
		}
		if p.s[p.i] == ',' {
			p.i++
			continue
		}
		if p.s[p.i] == '}' {
			p.i++
			break
		}
		return nil, false
	}
	p.depth--
	return &Value{Kind: kObj, O: obj}, true
}

func (p *parser) parseArray() (*Value, bool) {
	p.depth++
	if p.depth > maxDepth {
		return nil, false
	}
	p.i++ // '['
	var arr []*Value
	p.ws()
	if p.i < len(p.s) && p.s[p.i] == ']' {
		p.i++
		p.depth--
		return &Value{Kind: kArr, A: arr}, true
	}
	for {
		v, ok := p.parseValue()
		if !ok {
			return nil, false
		}
		arr = append(arr, v)
		p.ws()
		if p.i >= len(p.s) {
			return nil, false
		}
		if p.s[p.i] == ',' {
			p.i++
			continue
		}
		if p.s[p.i] == ']' {
			p.i++
			break
		}
		return nil, false
	}
	p.depth--
	return &Value{Kind: kArr, A: arr}, true
}

// parseString expects the opening quote at p.i. Returns a wide string.
func (p *parser) parseString() (string, bool) {
	s := p.s
	if p.i >= len(s) || s[p.i] != '"' {
		return "", false
	}
	p.i++
	var buf []byte
	for {
		if p.i >= len(s) {
			return "", false
		}
		c := s[p.i]
		switch {
		case c == '"':
			p.i++
			return string(buf), true
		case c == '\\':
			if p.i+1 >= len(s) {
				return "", false
			}
			e := s[p.i+1]
			p.i += 2
			switch e {
			case '"', '\\', '/':
				buf = appendWide(buf, rune(e))
			case 'b':
				buf = appendWide(buf, 0x08)
			case 'f':
				buf = appendWide(buf, 0x0C)
			case 'n':
				buf = appendWide(buf, 0x0A)
			case 'r':
				buf = appendWide(buf, 0x0D)
			case 't':
				buf = appendWide(buf, 0x09)
			case 'u':
				u, ok := hex4(s, p.i)
				if !ok {
					return "", false
				}
				p.i += 4
				if u >= 0xD800 && u <= 0xDBFF && p.i+6 <= len(s) && s[p.i] == '\\' && s[p.i+1] == 'u' {
					if lo, ok2 := hex4(s, p.i+2); ok2 && lo >= 0xDC00 && lo <= 0xDFFF {
						p.i += 6
						cp := 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00)
						buf = appendWide(buf, rune(cp))
						continue
					}
				}
				// BMP character or lone surrogate half.
				buf = appendWide(buf, rune(u))
			default:
				return "", false
			}
		case c < 0x20:
			return "", false
		case c < 0x80:
			buf = appendWide(buf, rune(c))
			p.i++
		default:
			r, size := utf8.DecodeRuneInString(s[p.i:])
			if r == utf8.RuneError && size <= 1 {
				return "", false
			}
			buf = appendWide(buf, r)
			p.i += size
		}
	}
}

func makeNum(neg bool, intPart, fracPart string, exp int) Num {
	digits := strings.TrimLeft(intPart+fracPart, "0")
	if digits == "" {
		return Num{}
	}
	pw := exp - len(fracPart)
	trimmed := strings.TrimRight(digits, "0")
	pw += len(digits) - len(trimmed)
	return Num{Neg: neg, D: trimmed, P: pw}
}

func (p *parser) parseNumber() (*Value, bool) {
	s := p.s
	start := p.i
	neg := s[p.i] == '-'
	if neg {
		p.i++
	}
	if p.i >= len(s) {
		return nil, false
	}
	intStart := p.i
	if s[p.i] == '0' {
		p.i++
	} else if s[p.i] >= '1' && s[p.i] <= '9' {
		for p.i < len(s) && isDigit(s[p.i]) {
			p.i++
		}
	} else {
		return nil, false
	}
	intPart := s[intStart:p.i]
	fracPart := ""
	if p.i < len(s) && s[p.i] == '.' {
		p.i++
		fs := p.i
		for p.i < len(s) && isDigit(s[p.i]) {
			p.i++
		}
		if p.i == fs {
			return nil, false
		}
		fracPart = s[fs:p.i]
	}
	exp := 0
	if p.i < len(s) && (s[p.i] == 'e' || s[p.i] == 'E') {
		p.i++
		eneg := false
		if p.i < len(s) && (s[p.i] == '+' || s[p.i] == '-') {
			eneg = s[p.i] == '-'
			p.i++
		}
		es := p.i
		for p.i < len(s) && isDigit(s[p.i]) {
			p.i++
		}
		nd := p.i - es
		if nd == 0 || nd > 4 {
			return nil, false
		}
		for k := es; k < p.i; k++ {
			exp = exp*10 + int(s[k]-'0')
		}
		if eneg {
			exp = -exp
		}
	}
	if p.i-start > 400 {
		return nil, false
	}
	return &Value{Kind: kNum, N: makeNum(neg, intPart, fracPart, exp)}, true
}

// parseText parses one complete JSON text (spaces only as white space).
func parseText(s string) (*Value, bool) {
	p := &parser{s: s}
	v, ok := p.parseValue()
	if !ok {
		return nil, false
	}
	p.ws()
	if p.i != len(s) {
		return nil, false
	}
	return v, true
}

// ---------- output ----------

func numString(n Num) string {
	if n.D == "" {
		return "0"
	}
	var b []byte
	if n.Neg {
		b = append(b, '-')
	}
	nd := len(n.D)
	e := nd + n.P // value = 0.D * 10^e
	if e >= -5 && e <= 21 {
		switch {
		case e <= 0:
			b = append(b, "0."...)
			b = append(b, strings.Repeat("0", -e)...)
			b = append(b, n.D...)
		case e >= nd:
			b = append(b, n.D...)
			b = append(b, strings.Repeat("0", e-nd)...)
		default:
			b = append(b, n.D[:e]...)
			b = append(b, '.')
			b = append(b, n.D[e:]...)
		}
	} else {
		b = append(b, n.D[0])
		if nd > 1 {
			b = append(b, '.')
			b = append(b, n.D[1:]...)
		}
		b = append(b, 'e')
		x := e - 1
		if x < 0 {
			b = append(b, '-')
			x = -x
		} else {
			b = append(b, '+')
		}
		b = append(b, strconv.Itoa(x)...)
	}
	return string(b)
}

func appendQuoted(buf []byte, s string) []byte {
	buf = append(buf, '"')
	for i := 0; i < len(s); i += 4 {
		cp := wideAt(s, i)
		switch cp {
		case '"':
			buf = append(buf, '\\', '"')
		case '\\':
			buf = append(buf, '\\', '\\')
		case 0x08:
			buf = append(buf, '\\', 'b')
		case 0x0C:
			buf = append(buf, '\\', 'f')
		case 0x0A:
			buf = append(buf, '\\', 'n')
		case 0x0D:
			buf = append(buf, '\\', 'r')
		case 0x09:
			buf = append(buf, '\\', 't')
		default:
			if cp < 0x20 || (cp >= 0xD800 && cp <= 0xDFFF) {
				buf = append(buf, fmt.Sprintf("\\u%04x", cp)...)
			} else {
				buf = utf8.AppendRune(buf, cp)
			}
		}
	}
	return append(buf, '"')
}

// escName escapes an object name for use inside a JSON pointer.
func escName(w string) string {
	var buf []byte
	for i := 0; i < len(w); i += 4 {
		cp := wideAt(w, i)
		switch {
		case cp == '/':
			buf = append(buf, "~1"...)
		case cp == '~':
			buf = append(buf, "~0"...)
		case cp >= 0xD800 && cp <= 0xDFFF:
			buf = append(buf, fmt.Sprintf("\\u%04x", cp)...)
		default:
			buf = utf8.AppendRune(buf, cp)
		}
	}
	return string(buf)
}

func canon(buf []byte, v *Value) []byte {
	switch v.Kind {
	case kNull:
		return append(buf, "null"...)
	case kBool:
		if v.B {
			return append(buf, "true"...)
		}
		return append(buf, "false"...)
	case kNum:
		return append(buf, numString(v.N)...)
	case kStr:
		return appendQuoted(buf, v.S)
	case kArr:
		buf = append(buf, '[')
		for i, e := range v.A {
			if i > 0 {
				buf = append(buf, ',')
			}
			buf = canon(buf, e)
		}
		return append(buf, ']')
	default:
		buf = append(buf, '{')
		for i, k := range sortedKeys(v.O) {
			if i > 0 {
				buf = append(buf, ',')
			}
			buf = appendQuoted(buf, k)
			buf = append(buf, ':')
			buf = canon(buf, v.O[k])
		}
		return append(buf, '}')
	}
}

func sortedKeys(m map[string]*Value) []string {
	keys := make([]string, 0, len(m))
	for k := range m {
		keys = append(keys, k)
	}
	sort.Strings(keys) // wide strings: byte order == code point order
	return keys
}

// ---------- pointers ----------

// parsePointer returns unescaped (UTF-8) names, or ok=false if invalid.
func parsePointer(p string) ([]string, bool) {
	if p == "" {
		return nil, true
	}
	if p[0] != '/' {
		return nil, false
	}
	parts := strings.Split(p[1:], "/")
	names := make([]string, 0, len(parts))
	for _, part := range parts {
		var buf []byte
		for i := 0; i < len(part); i++ {
			c := part[i]
			if c != '~' {
				buf = append(buf, c)
				continue
			}
			if i+1 < len(part) && part[i+1] == '0' {
				buf = append(buf, '~')
				i++
			} else if i+1 < len(part) && part[i+1] == '1' {
				buf = append(buf, '/')
				i++
			} else {
				return nil, false
			}
		}
		names = append(names, string(buf))
	}
	return names, true
}

func parseIndex(s string) (int, bool) {
	if s == "" || len(s) > 15 {
		return 0, false
	}
	if len(s) > 1 && s[0] == '0' {
		return 0, false
	}
	n := 0
	for i := 0; i < len(s); i++ {
		if !isDigit(s[i]) {
			return 0, false
		}
		n = n*10 + int(s[i]-'0')
	}
	return n, true
}

func child(cur *Value, name string) (*Value, bool) {
	switch cur.Kind {
	case kObj:
		v, ok := cur.O[toWide(name)]
		return v, ok
	case kArr:
		idx, ok := parseIndex(name)
		if !ok || idx >= len(cur.A) {
			return nil, false
		}
		return cur.A[idx], true
	}
	return nil, false
}

// ---------- merge ----------

func mergeVal(target, patch *Value) *Value {
	if patch.Kind != kObj {
		return patch
	}
	base := make(map[string]*Value)
	if target != nil && target.Kind == kObj {
		for k, v := range target.O {
			base[k] = v
		}
	}
	for k, pv := range patch.O {
		if pv.Kind == kNull {
			delete(base, k)
			continue
		}
		base[k] = mergeVal(base[k], pv)
	}
	return &Value{Kind: kObj, O: base}
}

// ---------- diff ----------

func sameScalar(a, b *Value) bool {
	if a.Kind != b.Kind {
		return false
	}
	switch a.Kind {
	case kNull:
		return true
	case kBool:
		return a.B == b.B
	case kNum:
		return a.N == b.N
	case kStr:
		return a.S == b.S
	}
	return false
}

func diff(prefix string, a, b *Value, out *[]string) {
	if a.Kind == kObj && b.Kind == kObj {
		ka := sortedKeys(a.O)
		kb := sortedKeys(b.O)
		i, j := 0, 0
		for i < len(ka) || j < len(kb) {
			switch {
			case j >= len(kb) || (i < len(ka) && ka[i] < kb[j]):
				*out = append(*out, "-"+prefix+"/"+escName(ka[i]))
				i++
			case i >= len(ka) || kb[j] < ka[i]:
				*out = append(*out, "+"+prefix+"/"+escName(kb[j]))
				j++
			default:
				diff(prefix+"/"+escName(ka[i]), a.O[ka[i]], b.O[kb[j]], out)
				i++
				j++
			}
		}
		return
	}
	if a.Kind == kArr && b.Kind == kArr {
		n := len(a.A)
		if len(b.A) > n {
			n = len(b.A)
		}
		for i := 0; i < n; i++ {
			ptr := prefix + "/" + strconv.Itoa(i)
			switch {
			case i >= len(a.A):
				*out = append(*out, "+"+ptr)
			case i >= len(b.A):
				*out = append(*out, "-"+ptr)
			default:
				diff(ptr, a.A[i], b.A[i], out)
			}
		}
		return
	}
	if !sameScalar(a, b) {
		*out = append(*out, "*"+prefix)
	}
}

// ---------- sum ----------

func collect(v *Value, acc map[int]*big.Int) {
	switch v.Kind {
	case kNum:
		if v.N.D == "" {
			return
		}
		x, ok := new(big.Int).SetString(v.N.D, 10)
		if !ok {
			return
		}
		if v.N.Neg {
			x.Neg(x)
		}
		if s, found := acc[v.N.P]; found {
			s.Add(s, x)
		} else {
			acc[v.N.P] = x
		}
	case kArr:
		for _, e := range v.A {
			collect(e, acc)
		}
	case kObj:
		for _, e := range v.O {
			collect(e, acc)
		}
	}
}

// sumValue computes the exact sum of all numbers in v.
// Numbers are grouped by decimal exponent P; the groups are combined
// with Horner's scheme over the sorted exponents.
func sumValue(v *Value) Num {
	acc := make(map[int]*big.Int)
	collect(v, acc)
	if len(acc) == 0 {
		return Num{}
	}
	keys := make([]int, 0, len(acc))
	for k := range acc {
		keys = append(keys, k)
	}
	sort.Ints(keys)
	ten := big.NewInt(10)
	last := len(keys) - 1
	cur := new(big.Int).Set(acc[keys[last]])
	for i := last - 1; i >= 0; i-- {
		gap := keys[i+1] - keys[i]
		pw := new(big.Int).Exp(ten, big.NewInt(int64(gap)), nil)
		cur.Mul(cur, pw)
		cur.Add(cur, acc[keys[i]])
	}
	if cur.Sign() == 0 {
		return Num{}
	}
	digits := new(big.Int).Abs(cur).String()
	trimmed := strings.TrimRight(digits, "0")
	return Num{
		Neg: cur.Sign() < 0,
		D:   trimmed,
		P:   keys[0] + len(digits) - len(trimmed),
	}
}

// ---------- command dispatch ----------

func processLine(line string) string {
	fields := strings.Split(line, "\t")
	arg := func(i int) string {
		if i < len(fields) {
			return fields[i]
		}
		return ""
	}
	switch strings.Trim(fields[0], " ") {
	case "CANON":
		v, ok := parseText(arg(1))
		if !ok {
			return "ERROR"
		}
		return string(canon(nil, v))

	case "GET":
		v, ok := parseText(arg(2))
		if !ok {
			return "ERROR"
		}
		names, ok := parsePointer(arg(1))
		if !ok {
			return "NONE"
		}
		cur := v
		for _, nm := range names {
			cur, ok = child(cur, nm)
			if !ok {
				return "NONE"
			}
		}
		return string(canon(nil, cur))

	case "MERGE":
		j, ok1 := parseText(arg(1))
		k, ok2 := parseText(arg(2))
		if !ok1 || !ok2 {
			return "ERROR"
		}
		return string(canon(nil, mergeVal(j, k)))

	case "DIFF":
		j, ok1 := parseText(arg(1))
		k, ok2 := parseText(arg(2))
		if !ok1 || !ok2 {
			return "ERROR"
		}
		var out []string
		diff("", j, k, &out)
		if len(out) == 0 {
			return "SAME"
		}
		return strings.Join(out, "\n")

	case "SUM":
		v, ok := parseText(arg(1))
		if !ok {
			return "ERROR"
		}
		return numString(sumValue(v))
	}
	return "ERROR"
}

func main() {
	reader := bufio.NewReaderSize(os.Stdin, 1<<20)
	writer := bufio.NewWriterSize(os.Stdout, 1<<20)
	defer writer.Flush()
	for {
		line, err := reader.ReadString('\n')
		if line != "" {
			line = strings.TrimSuffix(line, "\n")
			line = strings.TrimSuffix(line, "\r")
			if line != "" {
				writer.WriteString(processLine(line))
				writer.WriteByte('\n')
			}
		}
		if err != nil {
			break
		}
	}
}
