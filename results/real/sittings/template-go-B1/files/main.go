package main

import (
	"errors"
	"io"
	"os"
	"strconv"
	"strings"
)

// ===================== values =====================

const (
	vStr = iota
	vNum
	vBool
	vList
	vObj
)

// Val is a value of the data.
type Val struct {
	kind int
	s    string // text, or number as written
	b    bool
	list []*Val
	keys []string // object members in order of first appearance
	m    map[string]*Val
}

func strVal(s string) *Val { return &Val{kind: vStr, s: s} }
func numVal(i int) *Val    { return &Val{kind: vNum, s: strconv.Itoa(i)} }
func boolVal(b bool) *Val  { return &Val{kind: vBool, b: b} }

func isEmpty(v *Val) bool {
	if v == nil {
		return true
	}
	switch v.kind {
	case vStr:
		return v.s == ""
	case vNum:
		t := strings.TrimLeft(v.s, "+-")
		for i := 0; i < len(t); i++ {
			if t[i] != '0' {
				return false
			}
		}
		return true
	case vBool:
		return !v.b
	case vList:
		return len(v.list) == 0
	}
	return false
}

func printVal(v *Val) string {
	if v == nil {
		return ""
	}
	switch v.kind {
	case vStr, vNum:
		return v.s
	case vBool:
		if v.b {
			return "true"
		}
		return "false"
	case vList:
		parts := make([]string, len(v.list))
		for i, e := range v.list {
			parts[i] = printVal(e)
		}
		return strings.Join(parts, ",")
	}
	return "[object]"
}

// ===================== data =====================

// dnode is the builder for the data tree.
type dnode struct {
	leaf *Val
	keys []string
	kids map[string]*dnode
}

func (d *dnode) child(name string) *dnode {
	if d.kids == nil {
		d.kids = make(map[string]*dnode)
	}
	c := d.kids[name]
	if c == nil {
		c = &dnode{}
		d.kids[name] = c
		d.keys = append(d.keys, name)
	}
	return c
}

func isWholeNumber(s string) bool {
	t := s
	if len(t) > 0 && (t[0] == '-' || t[0] == '+') {
		t = t[1:]
	}
	if t == "" {
		return false
	}
	for i := 0; i < len(t); i++ {
		if t[i] < '0' || t[i] > '9' {
			return false
		}
	}
	return true
}

func (d *dnode) build() *Val {
	if d.leaf != nil {
		return d.leaf
	}
	if len(d.keys) == 0 {
		return &Val{kind: vObj, m: map[string]*Val{}}
	}
	isList := true
	for i, k := range d.keys {
		if k != strconv.Itoa(i) {
			isList = false
			break
		}
	}
	if isList {
		v := &Val{kind: vList}
		for _, k := range d.keys {
			v.list = append(v.list, d.kids[k].build())
		}
		return v
	}
	v := &Val{kind: vObj, keys: d.keys, m: make(map[string]*Val, len(d.keys))}
	for _, k := range d.keys {
		v.m[k] = d.kids[k].build()
	}
	return v
}

func parseValue(s string) (*Val, bool) {
	switch {
	case s == "":
		return nil, false
	case s[0] == '"':
		var sb strings.Builder
		for i := 1; i < len(s); i++ {
			c := s[i]
			if c == '"' {
				break
			}
			if c == '\\' && i+1 < len(s) {
				i++
				switch s[i] {
				case 'n':
					sb.WriteByte('\n')
				case '"':
					sb.WriteByte('"')
				case '\\':
					sb.WriteByte('\\')
				default:
					sb.WriteByte('\\')
					sb.WriteByte(s[i])
				}
				continue
			}
			sb.WriteByte(c)
		}
		return strVal(sb.String()), true
	case s == "true":
		return boolVal(true), true
	case s == "false":
		return boolVal(false), true
	case s == "[]":
		return &Val{kind: vList}, true
	case s == "{}":
		return &Val{kind: vObj, m: map[string]*Val{}}, true
	case isWholeNumber(s):
		return &Val{kind: vNum, s: s}, true
	}
	return strVal(s), true
}

func parseDataLine(line string, root *dnode) {
	line = strings.TrimSpace(line)
	if line == "" {
		return
	}
	idx := strings.Index(line, " = ")
	if idx < 0 {
		return
	}
	path := strings.TrimSpace(line[:idx])
	v, ok := parseValue(strings.TrimSpace(line[idx+3:]))
	if !ok || path == "" {
		return
	}
	segs := strings.Split(path, ".")
	d := root
	for _, s := range segs[:len(segs)-1] {
		d = d.child(s)
	}
	d.child(segs[len(segs)-1]).leaf = v
}

// ===================== template AST =====================

type nodeKind int

const (
	nText nodeKind = iota
	nVar
	nSec
	nPart
)

const (
	rPath = iota
	rCur
	rSpecial
)

// ref is a parsed name: optional ../ count, then a path, ., or @special.
type ref struct {
	up   int
	kind int
	segs []string
	bad  bool
}

type node struct {
	kind     nodeKind
	text     string // text, or partial name
	ref      *ref
	escape   bool
	inverted bool
	keyword  string // "", "if" or "each"
	indent   string
	body     []*node
	elseBody []*node
	hasElse  bool
}

func parseRef(s string) *ref {
	r := &ref{}
	for {
		if strings.HasPrefix(s, "../") {
			r.up++
			s = s[3:]
		} else if s == ".." {
			r.up++
			s = ""
		} else {
			break
		}
	}
	if s == "" && r.up > 0 {
		s = "."
	}
	switch {
	case s == "":
		r.kind = rPath
		r.segs = []string{""}
		r.bad = true
	case s == ".":
		r.kind = rCur
	case s[0] == '@':
		r.kind = rSpecial
		r.segs = []string{s[1:]}
	default:
		r.kind = rPath
		r.segs = strings.Split(s, ".")
		for _, g := range r.segs {
			if g == "" {
				r.bad = true
			}
		}
	}
	return r
}

var errSyntax = errors.New("syntax error")

type openSec struct {
	n         *node
	closeName string
	parent    *[]*node
}

func isBlank(s string) bool {
	for i := 0; i < len(s); i++ {
		if s[i] != ' ' && s[i] != '\t' {
			return false
		}
	}
	return true
}

func validDelim(s string) bool {
	return len(s) >= 1 && len(s) <= 3 && !strings.ContainsAny(s, "= ")
}

// parseTemplate parses one template text (default delimiters).
func parseTemplate(src string) ([]*node, error) {
	otag, ctag := "{{", "}}"
	var root []*node
	cur := &root
	var stack []*openSec
	var pending strings.Builder
	flush := func() {
		if pending.Len() > 0 {
			*cur = append(*cur, &node{kind: nText, text: pending.String()})
			pending.Reset()
		}
	}

	p := 0
	for {
		i := strings.Index(src[p:], otag)
		if i < 0 {
			pending.WriteString(src[p:])
			break
		}
		a := p + i
		var b int
		var kind byte
		var inner string

		if otag == "{{" && ctag == "}}" && strings.HasPrefix(src[a:], "{{{") {
			j := strings.Index(src[a+3:], "}}}")
			if j < 0 {
				return nil, errSyntax
			}
			b = a + 3 + j + 3
			kind = '&'
			inner = strings.TrimSpace(src[a+3 : a+3+j])
		} else {
			j := strings.Index(src[a+len(otag):], ctag)
			if j < 0 {
				return nil, errSyntax
			}
			content := src[a+len(otag) : a+len(otag)+j]
			b = a + len(otag) + j + len(ctag)
			t := strings.TrimSpace(content)
			switch {
			case t != "" && strings.IndexByte("#^/!>=&", t[0]) >= 0:
				kind = t[0]
				inner = strings.TrimSpace(t[1:])
			case t == "else":
				kind = 'e'
			default:
				kind = 'v'
				inner = t
			}
		}

		if kind != '!' && kind != 'e' && kind != '=' && inner == "" {
			return nil, errSyntax
		}

		// Standalone detection: only blanks before the tag on its first line,
		// and only blanks after it on its last line.
		ls := a
		for ls > p && (src[ls-1] == ' ' || src[ls-1] == '\t') {
			ls--
		}
		standalone := false
		le := b
		if (ls == 0 || src[ls-1] == '\n') && strings.IndexByte("#^/!>=e", kind) >= 0 {
			k := strings.IndexByte(src[b:], '\n')
			var suffix string
			if k < 0 {
				suffix = src[b:]
				le = len(src)
			} else {
				suffix = src[b : b+k]
				le = b + k + 1
			}
			standalone = isBlank(suffix)
		}
		indent := ""
		if standalone {
			indent = src[ls:a]
			pending.WriteString(src[p:ls])
			p = le
		} else {
			pending.WriteString(src[p:a])
			p = b
		}

		switch kind {
		case '!':
			// comment
		case 'v', '&':
			flush()
			*cur = append(*cur, &node{kind: nVar, ref: parseRef(inner), escape: kind == 'v'})
		case '>':
			flush()
			*cur = append(*cur, &node{kind: nPart, text: inner, indent: indent})
		case '=':
			if !strings.HasSuffix(inner, "=") {
				return nil, errSyntax
			}
			fields := strings.Fields(inner[:len(inner)-1])
			if len(fields) != 2 || !validDelim(fields[0]) || !validDelim(fields[1]) {
				return nil, errSyntax
			}
			otag, ctag = fields[0], fields[1]
		case 'e':
			flush()
			if len(stack) == 0 {
				return nil, errSyntax
			}
			top := stack[len(stack)-1]
			if top.n.keyword == "" || top.n.hasElse {
				return nil, errSyntax
			}
			top.n.hasElse = true
			cur = &top.n.elseBody
		case '#', '^':
			flush()
			fields := strings.Fields(inner)
			n := &node{kind: nSec, inverted: kind == '^'}
			name := strings.Join(fields, " ")
			closeName := name
			if kind == '#' && len(fields) >= 2 && (fields[0] == "if" || fields[0] == "each") {
				n.keyword = fields[0]
				name = strings.Join(fields[1:], " ")
				closeName = fields[0]
			}
			n.ref = parseRef(name)
			*cur = append(*cur, n)
			stack = append(stack, &openSec{n: n, closeName: closeName, parent: cur})
			cur = &n.body
		case '/':
			flush()
			if len(stack) == 0 {
				return nil, errSyntax
			}
			top := stack[len(stack)-1]
			stack = stack[:len(stack)-1]
			if strings.Join(strings.Fields(inner), " ") != top.closeName {
				return nil, errSyntax
			}
			cur = top.parent
		}
	}
	flush()
	if len(stack) > 0 {
		return nil, errSyntax
	}
	return root, nil
}

// addIndent puts ind before every non-empty line of s.
func addIndent(s, ind string) string {
	var sb strings.Builder
	atStart := true
	for i := 0; i < len(s); i++ {
		if atStart && s[i] != '\n' {
			sb.WriteString(ind)
		}
		atStart = s[i] == '\n'
		sb.WriteByte(s[i])
	}
	return sb.String()
}

// ===================== rendering =====================

type frame struct {
	v        *Val
	listTurn bool
	index    int
	count    int
	keyVal   *Val // value of @key for each turns
}

type renderer struct {
	out   strings.Builder
	st    []frame // st[0] is the whole data
	parts map[string]string
	cache map[string][]*node
	depth int
}

const maxPartialDepth = 200

var htmlReplacer = strings.NewReplacer("&", "&amp;", "<", "&lt;", ">", "&gt;", "\"", "&quot;", "'", "&#39;")

func (r *renderer) lookup(rf *ref) *Val {
	if rf.bad {
		return nil
	}
	s := len(r.st) - 1 - rf.up
	if s < 0 {
		return nil
	}
	switch rf.kind {
	case rCur:
		return r.st[s].v
	case rSpecial:
		name := rf.segs[0]
		for i := s; i >= 0; i-- {
			f := &r.st[i]
			switch name {
			case "index", "first", "last":
				if !f.listTurn {
					continue
				}
				if name == "index" {
					return numVal(f.index)
				}
				if name == "first" {
					return boolVal(f.index == 0)
				}
				return boolVal(f.index == f.count-1)
			case "key":
				if f.keyVal != nil {
					return f.keyVal
				}
			default:
				return nil
			}
		}
		return nil
	}
	name := rf.segs[0]
	for i := s; i >= 0; i-- {
		v := r.st[i].v
		if v.kind != vObj {
			continue
		}
		c, ok := v.m[name]
		if !ok {
			continue
		}
		for _, seg := range rf.segs[1:] {
			if c.kind != vObj {
				return nil
			}
			nc, ok := c.m[seg]
			if !ok {
				return nil
			}
			c = nc
		}
		return c
	}
	return nil
}

func (r *renderer) withFrame(f frame, body []*node) error {
	r.st = append(r.st, f)
	err := r.render(body)
	r.st = r.st[:len(r.st)-1]
	return err
}

func (r *renderer) iterList(n *node, v *Val) error {
	for i, e := range v.list {
		f := frame{v: e, listTurn: true, index: i, count: len(v.list)}
		if n.keyword == "each" {
			f.keyVal = numVal(i)
		}
		if err := r.withFrame(f, n.body); err != nil {
			return err
		}
	}
	return nil
}

func (r *renderer) section(n *node) error {
	v := r.lookup(n.ref)
	switch n.keyword {
	case "if":
		if !isEmpty(v) {
			return r.render(n.body)
		}
		if n.hasElse {
			return r.render(n.elseBody)
		}
		return nil
	case "each":
		if v != nil && v.kind == vList && len(v.list) > 0 {
			return r.iterList(n, v)
		}
		if v != nil && v.kind == vObj && len(v.keys) > 0 {
			for _, k := range v.keys {
				if err := r.withFrame(frame{v: v.m[k], keyVal: strVal(k)}, n.body); err != nil {
					return err
				}
			}
			return nil
		}
		if n.hasElse {
			return r.render(n.elseBody)
		}
		return nil
	}
	if n.inverted {
		if isEmpty(v) {
			return r.render(n.body)
		}
		return nil
	}
	if isEmpty(v) {
		return nil
	}
	if v.kind == vList {
		return r.iterList(n, v)
	}
	return r.withFrame(frame{v: v}, n.body)
}

func (r *renderer) partial(n *node) error {
	src, ok := r.parts[n.text]
	if !ok {
		return nil
	}
	if r.depth >= maxPartialDepth {
		return errSyntax
	}
	key := n.text + "\x00" + n.indent
	nodes, ok := r.cache[key]
	if !ok {
		text := src
		if n.indent != "" {
			text = addIndent(src, n.indent)
		}
		var err error
		nodes, err = parseTemplate(text)
		if err != nil {
			return err
		}
		r.cache[key] = nodes
	}
	r.depth++
	err := r.render(nodes)
	r.depth--
	return err
}

func (r *renderer) render(nodes []*node) error {
	for _, n := range nodes {
		var err error
		switch n.kind {
		case nText:
			r.out.WriteString(n.text)
		case nVar:
			s := printVal(r.lookup(n.ref))
			if n.escape {
				s = htmlReplacer.Replace(s)
			}
			r.out.WriteString(s)
		case nSec:
			err = r.section(n)
		case nPart:
			err = r.partial(n)
		}
		if err != nil {
			return err
		}
	}
	return nil
}

// ===================== main =====================

type section struct {
	kind  string
	name  string
	lines []string
}

func joinLines(lines []string) string {
	var sb strings.Builder
	for _, l := range lines {
		sb.WriteString(l)
		sb.WriteByte('\n')
	}
	return sb.String()
}

func fail() {
	os.Stdout.WriteString("ERROR\n")
}

func main() {
	raw, _ := io.ReadAll(os.Stdin)
	lines := strings.Split(string(raw), "\n")
	if len(lines) > 0 && lines[len(lines)-1] == "" {
		lines = lines[:len(lines)-1]
	}

	var secs []*section
	var cur *section
	for _, ln := range lines {
		if strings.HasPrefix(ln, "=== ") {
			f := strings.Fields(ln[4:])
			s := &section{}
			if len(f) > 0 {
				s.kind = f[0]
			}
			if len(f) > 1 {
				s.name = strings.Join(f[1:], " ")
			}
			secs = append(secs, s)
			cur = s
			continue
		}
		if cur != nil {
			cur.lines = append(cur.lines, ln)
		}
	}

	droot := &dnode{}
	mainText := ""
	parts := map[string]string{}
	for _, s := range secs {
		switch s.kind {
		case "data":
			for _, ln := range s.lines {
				parseDataLine(ln, droot)
			}
		case "main":
			mainText = joinLines(s.lines)
		case "part":
			parts[s.name] = joinLines(s.lines)
		}
	}

	mainNodes, err := parseTemplate(mainText)
	if err != nil {
		fail()
		return
	}

	r := &renderer{
		st:    []frame{{v: droot.build()}},
		parts: parts,
		cache: map[string][]*node{},
	}
	if err := r.render(mainNodes); err != nil {
		fail()
		return
	}
	os.Stdout.WriteString(r.out.String())
}
