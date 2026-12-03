package main

import (
	"bufio"
	"fmt"
	"io"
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

const (
	maxDepth  = 2000
	maxNumLen = 400
)

// Num is an exact decimal: value = (-1)^neg * coef * 10^exp, coef >= 0.
type Num struct {
	neg  bool
	coef *big.Int
	exp  int
}

// Value is a parsed JSON value. Strings and names are stored as WTF-8
// (UTF-8 that may also encode lone surrogate code points), so that byte
// order equals code point order and equal strings have equal bytes.
type Value struct {
	kind int
	b    bool
	num  Num
	str  string
	arr  []*Value
	obj  []Member // sorted by name, names unique
}

type Member struct {
	name string
	val  *Value
}

// ---------- WTF-8 helpers ----------

func appendWTF8(buf []byte, r rune) []byte {
	switch {
	case r < 0x80:
		return append(buf, byte(r))
	case r < 0x800:
		return append(buf, byte(0xC0|r>>6), byte(0x80|r&0x3F))
	case r < 0x10000:
		return append(buf, byte(0xE0|r>>12), byte(0x80|(r>>6)&0x3F), byte(0x80|r&0x3F))
	default:
		return append(buf, byte(0xF0|r>>18), byte(0x80|(r>>12)&0x3F), byte(0x80|(r>>6)&0x3F), byte(0x80|r&0x3F))
	}
}

func decodeRune(s string, i int) (rune, int) {
	c := s[i]
	if c < 0x80 {
		return rune(c), 1
	}
	if c == 0xED && i+2 < len(s) && s[i+1] >= 0xA0 && s[i+1] <= 0xBF && s[i+2] >= 0x80 && s[i+2] <= 0xBF {
		return rune(0xD000) | rune(s[i+1]&0x3F)<<6 | rune(s[i+2]&0x3F), 3
	}
	return utf8.DecodeRuneInString(s[i:])
}

func isSurrogate(r rune) bool { return r >= 0xD800 && r <= 0xDFFF }

// ---------- Parser ----------

type parser struct {
	s string
	i int
}

func hex4(s string, pos int) (rune, bool) {
	if pos < 0 || pos+4 > len(s) {
		return 0, false
	}
	var r rune
	for k := 0; k < 4; k++ {
		c := s[pos+k]
		var d byte
		switch {
		case c >= '0' && c <= '9':
			d = c - '0'
		case c >= 'a' && c <= 'f':
			d = c - 'a' + 10
		case c >= 'A' && c <= 'F':
			d = c - 'A' + 10
		default:
			return 0, false
		}
		r = r*16 + rune(d)
	}
	return r, true
}

func (p *parser) ws() {
	for p.i < len(p.s) && p.s[p.i] == ' ' {
		p.i++
	}
}

func isDigit(c byte) bool { return c >= '0' && c <= '9' }

// str parses a string starting at the opening quote.
func (p *parser) str() (string, bool) {
	s := p.s
	p.i++ // opening quote
	var buf []byte
	for {
		if p.i >= len(s) {
			return "", false
		}
		c := s[p.i]
		if c == '"' {
			p.i++
			return string(buf), true
		}
		if c < 0x20 {
			return "", false
		}
		if c != '\\' {
			buf = append(buf, c)
			p.i++
			continue
		}
		p.i++
		if p.i >= len(s) {
			return "", false
		}
		e := s[p.i]
		p.i++
		switch e {
		case '"', '\\', '/':
			buf = append(buf, e)
		case 'b':
			buf = append(buf, 8)
		case 'f':
			buf = append(buf, 12)
		case 'n':
			buf = append(buf, '\n')
		case 'r':
			buf = append(buf, '\r')
		case 't':
			buf = append(buf, '\t')
		case 'u':
			r, ok := hex4(s, p.i)
			if !ok {
				return "", false
			}
			p.i += 4
			if r >= 0xD800 && r <= 0xDBFF && p.i+1 < len(s) && s[p.i] == '\\' && s[p.i+1] == 'u' {
				if lo, ok := hex4(s, p.i+2); ok && lo >= 0xDC00 && lo <= 0xDFFF {
					r = 0x10000 + (r-0xD800)<<10 + (lo - 0xDC00)
					p.i += 6
				}
			}
			buf = appendWTF8(buf, r)
		default:
			return "", false
		}
	}
}

func (p *parser) number() (*Value, bool) {
	s := p.s
	start := p.i
	neg := false
	if s[p.i] == '-' {
		neg = true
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
	intDigits := s[intStart:p.i]
	frac := ""
	if p.i < len(s) && s[p.i] == '.' {
		p.i++
		fs := p.i
		for p.i < len(s) && isDigit(s[p.i]) {
			p.i++
		}
		if p.i == fs {
			return nil, false
		}
		frac = s[fs:p.i]
	}
	expVal := 0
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
		ne := p.i - es
		if ne == 0 || ne > 4 {
			return nil, false
		}
		v, err := strconv.Atoi(s[es:p.i])
		if err != nil {
			return nil, false
		}
		if eneg {
			v = -v
		}
		expVal = v
	}
	if p.i-start > maxNumLen {
		return nil, false
	}
	coef := new(big.Int)
	if _, ok := coef.SetString(intDigits+frac, 10); !ok {
		return nil, false
	}
	return &Value{kind: kNum, num: Num{neg: neg, coef: coef, exp: expVal - len(frac)}}, true
}

func (p *parser) value(depth int) (*Value, bool) {
	s := p.s
	if p.i >= len(s) {
		return nil, false
	}
	c := s[p.i]
	switch {
	case c == '{':
		nd := depth + 1
		if nd > maxDepth {
			return nil, false
		}
		p.i++
		p.ws()
		obj := &Value{kind: kObj}
		if p.i < len(s) && s[p.i] == '}' {
			p.i++
			return obj, true
		}
		idx := map[string]int{}
		for {
			if p.i >= len(s) || s[p.i] != '"' {
				return nil, false
			}
			name, ok := p.str()
			if !ok {
				return nil, false
			}
			p.ws()
			if p.i >= len(s) || s[p.i] != ':' {
				return nil, false
			}
			p.i++
			p.ws()
			v, ok := p.value(nd)
			if !ok {
				return nil, false
			}
			if k, found := idx[name]; found {
				obj.obj[k].val = v
			} else {
				idx[name] = len(obj.obj)
				obj.obj = append(obj.obj, Member{name: name, val: v})
			}
			p.ws()
			if p.i >= len(s) {
				return nil, false
			}
			if s[p.i] == ',' {
				p.i++
				p.ws()
				continue
			}
			if s[p.i] == '}' {
				p.i++
				break
			}
			return nil, false
		}
		sort.Slice(obj.obj, func(a, b int) bool { return obj.obj[a].name < obj.obj[b].name })
		return obj, true

	case c == '[':
		nd := depth + 1
		if nd > maxDepth {
			return nil, false
		}
		p.i++
		p.ws()
		arr := &Value{kind: kArr}
		if p.i < len(s) && s[p.i] == ']' {
			p.i++
			return arr, true
		}
		for {
			v, ok := p.value(nd)
			if !ok {
				return nil, false
			}
			arr.arr = append(arr.arr, v)
			p.ws()
			if p.i >= len(s) {
				return nil, false
			}
			if s[p.i] == ',' {
				p.i++
				p.ws()
				continue
			}
			if s[p.i] == ']' {
				p.i++
				break
			}
			return nil, false
		}
		return arr, true

	case c == '"':
		str, ok := p.str()
		if !ok {
			return nil, false
		}
		return &Value{kind: kStr, str: str}, true

	case c == 't':
		if strings.HasPrefix(s[p.i:], "true") {
			p.i += 4
			return &Value{kind: kBool, b: true}, true
		}
		return nil, false

	case c == 'f':
		if strings.HasPrefix(s[p.i:], "false") {
			p.i += 5
			return &Value{kind: kBool, b: false}, true
		}
		return nil, false

	case c == 'n':
		if strings.HasPrefix(s[p.i:], "null") {
			p.i += 4
			return &Value{kind: kNull}, true
		}
		return nil, false

	case c == '-' || isDigit(c):
		return p.number()
	}
	return nil, false
}

// parseText parses one complete JSON text (spaces only as white space).
func parseText(s string) (*Value, bool) {
	p := &parser{s: s}
	p.ws()
	v, ok := p.value(0)
	if !ok {
		return nil, false
	}
	p.ws()
	if p.i != len(s) {
		return nil, false
	}
	return v, true
}

// ---------- Canonical output ----------

func canonNum(n Num) string {
	if n.coef.Sign() == 0 {
		return "0"
	}
	s := n.coef.String()
	exp := n.exp
	t := len(s)
	for t > 0 && s[t-1] == '0' {
		t--
	}
	exp += len(s) - t
	s = s[:t]
	digits := len(s)
	e := exp + digits // value = 0.DDD * 10^e

	var sb strings.Builder
	if n.neg {
		sb.WriteByte('-')
	}
	if e >= -5 && e <= 21 {
		switch {
		case e <= 0:
			sb.WriteString("0.")
			sb.WriteString(strings.Repeat("0", -e))
			sb.WriteString(s)
		case e < digits:
			sb.WriteString(s[:e])
			sb.WriteByte('.')
			sb.WriteString(s[e:])
		default:
			sb.WriteString(s)
			sb.WriteString(strings.Repeat("0", e-digits))
		}
	} else {
		sb.WriteByte(s[0])
		if digits > 1 {
			sb.WriteByte('.')
			sb.WriteString(s[1:])
		}
		sb.WriteByte('e')
		x := e - 1
		if x < 0 {
			sb.WriteByte('-')
			x = -x
		} else {
			sb.WriteByte('+')
		}
		sb.WriteString(strconv.Itoa(x))
	}
	return sb.String()
}

func writeStr(buf []byte, s string) []byte {
	buf = append(buf, '"')
	for i := 0; i < len(s); {
		r, sz := decodeRune(s, i)
		switch {
		case r == '"':
			buf = append(buf, '\\', '"')
		case r == '\\':
			buf = append(buf, '\\', '\\')
		case r == 8:
			buf = append(buf, '\\', 'b')
		case r == 12:
			buf = append(buf, '\\', 'f')
		case r == '\n':
			buf = append(buf, '\\', 'n')
		case r == '\r':
			buf = append(buf, '\\', 'r')
		case r == '\t':
			buf = append(buf, '\\', 't')
		case r < 0x20 || isSurrogate(r):
			buf = append(buf, fmt.Sprintf(`\u%04x`, r)...)
		default:
			buf = append(buf, s[i:i+sz]...)
		}
		i += sz
	}
	return append(buf, '"')
}

func writeCanon(buf []byte, v *Value) []byte {
	switch v.kind {
	case kNull:
		return append(buf, "null"...)
	case kBool:
		if v.b {
			return append(buf, "true"...)
		}
		return append(buf, "false"...)
	case kNum:
		return append(buf, canonNum(v.num)...)
	case kStr:
		return writeStr(buf, v.str)
	case kArr:
		buf = append(buf, '[')
		for i, e := range v.arr {
			if i > 0 {
				buf = append(buf, ',')
			}
			buf = writeCanon(buf, e)
		}
		return append(buf, ']')
	case kObj:
		buf = append(buf, '{')
		for i, m := range v.obj {
			if i > 0 {
				buf = append(buf, ',')
			}
			buf = writeStr(buf, m.name)
			buf = append(buf, ':')
			buf = writeCanon(buf, m.val)
		}
		return append(buf, '}')
	}
	return buf
}

func canon(v *Value) string {
	return string(writeCanon(nil, v))
}

// ---------- GET ----------

// unescapeSeg decodes ~1 and ~0 in a pointer segment; other uses of ~ are invalid.
func unescapeSeg(seg string) (string, bool) {
	if strings.IndexByte(seg, '~') < 0 {
		return seg, true
	}
	var buf []byte
	for i := 0; i < len(seg); i++ {
		c := seg[i]
		if c != '~' {
			buf = append(buf, c)
			continue
		}
		if i+1 >= len(seg) {
			return "", false
		}
		switch seg[i+1] {
		case '0':
			buf = append(buf, '~')
		case '1':
			buf = append(buf, '/')
		default:
			return "", false
		}
		i++
	}
	return string(buf), true
}

func getPtr(root *Value, p string) (*Value, bool) {
	if p == "" {
		return root, true
	}
	if p[0] != '/' {
		return nil, false
	}
	cur := root
	for _, seg := range strings.Split(p[1:], "/") {
		name, ok := unescapeSeg(seg)
		if !ok {
			return nil, false
		}
		switch cur.kind {
		case kObj:
			i := sort.Search(len(cur.obj), func(i int) bool { return cur.obj[i].name >= name })
			if i < len(cur.obj) && cur.obj[i].name == name {
				cur = cur.obj[i].val
			} else {
				return nil, false
			}
		case kArr:
			if len(name) == 0 || len(name) > 18 {
				return nil, false
			}
			if name[0] == '0' && len(name) > 1 {
				return nil, false
			}
			for k := 0; k < len(name); k++ {
				if !isDigit(name[k]) {
					return nil, false
				}
			}
			idx, err := strconv.Atoi(name)
			if err != nil || idx >= len(cur.arr) {
				return nil, false
			}
			cur = cur.arr[idx]
		default:
			return nil, false
		}
	}
	return cur, true
}

// ---------- MERGE ----------

func mergeVal(j *Value, k *Value) *Value {
	if k.kind != kObj {
		return k
	}
	res := map[string]*Value{}
	if j != nil && j.kind == kObj {
		for _, m := range j.obj {
			res[m.name] = m.val
		}
	}
	for _, m := range k.obj {
		if m.val.kind == kNull {
			delete(res, m.name)
			continue
		}
		res[m.name] = mergeVal(res[m.name], m.val)
	}
	names := make([]string, 0, len(res))
	for n := range res {
		names = append(names, n)
	}
	sort.Strings(names)
	obj := &Value{kind: kObj}
	for _, n := range names {
		obj.obj = append(obj.obj, Member{name: n, val: res[n]})
	}
	return obj
}

// ---------- DIFF ----------

func escPtr(name string) string {
	var buf []byte
	for i := 0; i < len(name); {
		r, sz := decodeRune(name, i)
		switch {
		case r == '~':
			buf = append(buf, '~', '0')
		case r == '/':
			buf = append(buf, '~', '1')
		case isSurrogate(r):
			buf = append(buf, fmt.Sprintf(`\u%04x`, r)...)
		default:
			buf = append(buf, name[i:i+sz]...)
		}
		i += sz
	}
	return string(buf)
}

func scalarEqual(j, k *Value) bool {
	if j.kind != k.kind {
		return false
	}
	switch j.kind {
	case kNull:
		return true
	case kBool:
		return j.b == k.b
	case kNum:
		return canonNum(j.num) == canonNum(k.num)
	case kStr:
		return j.str == k.str
	}
	return false
}

func diffVals(j, k *Value, ptr string, out *[]string) {
	if j.kind == kObj && k.kind == kObj {
		a, b := j.obj, k.obj
		i, l := 0, 0
		for i < len(a) || l < len(b) {
			switch {
			case l >= len(b):
				*out = append(*out, "-"+ptr+"/"+escPtr(a[i].name))
				i++
			case i >= len(a):
				*out = append(*out, "+"+ptr+"/"+escPtr(b[l].name))
				l++
			case a[i].name < b[l].name:
				*out = append(*out, "-"+ptr+"/"+escPtr(a[i].name))
				i++
			case b[l].name < a[i].name:
				*out = append(*out, "+"+ptr+"/"+escPtr(b[l].name))
				l++
			default:
				diffVals(a[i].val, b[l].val, ptr+"/"+escPtr(a[i].name), out)
				i++
				l++
			}
		}
		return
	}
	if j.kind == kArr && k.kind == kArr {
		a, b := j.arr, k.arr
		n := len(a)
		if len(b) > n {
			n = len(b)
		}
		for x := 0; x < n; x++ {
			p := ptr + "/" + strconv.Itoa(x)
			switch {
			case x >= len(a):
				*out = append(*out, "+"+p)
			case x >= len(b):
				*out = append(*out, "-"+p)
			default:
				diffVals(a[x], b[x], p, out)
			}
		}
		return
	}
	if !scalarEqual(j, k) {
		*out = append(*out, "*"+ptr)
	}
}

// ---------- SUM ----------

func sumVisit(v *Value, acc map[int]*big.Int) {
	switch v.kind {
	case kNum:
		if v.num.coef.Sign() == 0 {
			return
		}
		c := new(big.Int).Set(v.num.coef)
		if v.num.neg {
			c.Neg(c)
		}
		if t, ok := acc[v.num.exp]; ok {
			t.Add(t, c)
		} else {
			acc[v.num.exp] = c
		}
	case kArr:
		for _, e := range v.arr {
			sumVisit(e, acc)
		}
	case kObj:
		for _, m := range v.obj {
			sumVisit(m.val, acc)
		}
	}
}

func pow10(n int) *big.Int {
	return new(big.Int).Exp(big.NewInt(10), big.NewInt(int64(n)), nil)
}

func sumAll(root *Value) string {
	acc := map[int]*big.Int{}
	sumVisit(root, acc)
	if len(acc) == 0 {
		return "0"
	}
	keys := make([]int, 0, len(acc))
	for e := range acc {
		keys = append(keys, e)
	}
	sort.Sort(sort.Reverse(sort.IntSlice(keys)))
	// Horner evaluation over decreasing exponents:
	// total = sum c_e * 10^e = (...((c1 * 10^(e1-e2) + c2) * 10^(e2-e3) + ...) * 10^(em)
	total := new(big.Int)
	prev := keys[0]
	for _, e := range keys {
		if gap := prev - e; gap > 0 {
			total.Mul(total, pow10(gap))
		}
		total.Add(total, acc[e])
		prev = e
	}
	neg := total.Sign() < 0
	total.Abs(total)
	return canonNum(Num{neg: neg, coef: total, exp: prev})
}

// ---------- Commands ----------

func process(line string) string {
	fields := strings.Split(line, "\t")
	switch fields[0] {
	case "CANON":
		if len(fields) != 2 {
			return "ERROR"
		}
		v, ok := parseText(fields[1])
		if !ok {
			return "ERROR"
		}
		return canon(v)

	case "GET":
		if len(fields) != 3 {
			return "ERROR"
		}
		v, ok := parseText(fields[2])
		if !ok {
			return "ERROR"
		}
		node, ok := getPtr(v, fields[1])
		if !ok {
			return "NONE"
		}
		return canon(node)

	case "MERGE":
		if len(fields) != 3 {
			return "ERROR"
		}
		j, ok := parseText(fields[1])
		if !ok {
			return "ERROR"
		}
		k, ok := parseText(fields[2])
		if !ok {
			return "ERROR"
		}
		return canon(mergeVal(j, k))

	case "DIFF":
		if len(fields) != 3 {
			return "ERROR"
		}
		j, ok := parseText(fields[1])
		if !ok {
			return "ERROR"
		}
		k, ok := parseText(fields[2])
		if !ok {
			return "ERROR"
		}
		var out []string
		diffVals(j, k, "", &out)
		if len(out) == 0 {
			return "SAME"
		}
		return strings.Join(out, "\n")

	case "SUM":
		if len(fields) != 2 {
			return "ERROR"
		}
		v, ok := parseText(fields[1])
		if !ok {
			return "ERROR"
		}
		return sumAll(v)
	}
	return "ERROR"
}

func main() {
	data, _ := io.ReadAll(os.Stdin)
	w := bufio.NewWriterSize(os.Stdout, 1<<20)
	defer w.Flush()
	for _, line := range strings.Split(string(data), "\n") {
		line = strings.TrimSuffix(line, "\r")
		if line == "" {
			continue
		}
		w.WriteString(process(line))
		w.WriteByte('\n')
	}
}
