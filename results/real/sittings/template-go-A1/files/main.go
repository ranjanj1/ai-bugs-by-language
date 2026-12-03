// Command main fills in text templates.
//
// Input is split into sections: "=== data", "=== part NAME" and "=== main".
// Output is the rendered main template, or "ERROR" if the template is invalid.
package main

import (
	"io"
	"os"
	"strconv"
	"strings"
)

const (
	wsChars         = " \t\r\n"
	maxPartialDepth = 200
)

// ---------------------------------------------------------------
// Data values
// ---------------------------------------------------------------

// Kind is the type of a data value.
type Kind int

const (
	KMissing Kind = iota
	KString
	KNumber // whole number, kept as written in s
	KBool
	KList
	KObject
)

// Value is a data value.
type Value struct {
	kind Kind
	s    string // text of a string, or a number as written
	b    bool
	list []*Value
	obj  *Object
}

// Object keeps its members in the order of first appearance.
type Object struct {
	keys []string
	m    map[string]*Value
}

func newObject() *Object {
	return &Object{m: make(map[string]*Value)}
}

func (o *Object) get(k string) *Value {
	if v, ok := o.m[k]; ok {
		return v
	}
	v := &Value{}
	o.m[k] = v
	o.keys = append(o.keys, k)
	return v
}

// missingValue is returned for anything that does not exist. It is never modified.
var missingValue = &Value{kind: KMissing}

func isDigits(s string) bool {
	if s == "" {
		return false
	}
	for i := 0; i < len(s); i++ {
		if s[i] < '0' || s[i] > '9' {
			return false
		}
	}
	return true
}

func isWholeNumber(s string) bool {
	if strings.HasPrefix(s, "-") {
		return isDigits(s[1:])
	}
	return isDigits(s)
}

// parseValue parses the value part of a data line.
func parseValue(s string) *Value {
	if strings.HasPrefix(s, "\"") {
		var b strings.Builder
		for i := 1; i < len(s); i++ {
			c := s[i]
			if c == '"' {
				break
			}
			if c == '\\' && i+1 < len(s) {
				i++
				switch s[i] {
				case 'n':
					b.WriteByte('\n')
				case '"':
					b.WriteByte('"')
				case '\\':
					b.WriteByte('\\')
				default:
					b.WriteByte('\\')
					b.WriteByte(s[i])
				}
				continue
			}
			b.WriteByte(c)
		}
		return &Value{kind: KString, s: b.String()}
	}
	t := strings.TrimRight(s, " \t\r")
	switch t {
	case "true":
		return &Value{kind: KBool, b: true}
	case "false":
		return &Value{kind: KBool, b: false}
	case "[]":
		return &Value{kind: KList}
	case "{}":
		return &Value{kind: KObject, obj: newObject()}
	}
	if isWholeNumber(t) {
		return &Value{kind: KNumber, s: t}
	}
	return &Value{kind: KString, s: t}
}

// assign stores v at the path segs below root. A numeric segment means the
// container before it is a list.
func assign(root *Value, segs []string, v *Value) {
	cur := root
	for i, seg := range segs {
		var child *Value
		if cur.kind == KList {
			if !isDigits(seg) {
				return
			}
			idx, err := strconv.Atoi(seg)
			if err != nil {
				return
			}
			for len(cur.list) <= idx {
				cur.list = append(cur.list, &Value{})
			}
			child = cur.list[idx]
		} else {
			if cur.kind != KObject || cur.obj == nil {
				cur.kind = KObject
				cur.obj = newObject()
			}
			child = cur.obj.get(seg)
		}
		if i == len(segs)-1 {
			*child = *v
			return
		}
		if child.kind == KMissing {
			if isDigits(segs[i+1]) {
				child.kind = KList
			} else {
				child.kind = KObject
				child.obj = newObject()
			}
		}
		cur = child
	}
}

func buildData(lines []string) *Value {
	root := &Value{kind: KObject, obj: newObject()}
	for _, ln := range lines {
		idx := strings.Index(ln, " = ")
		if idx <= 0 {
			continue
		}
		segs := strings.Split(ln[:idx], ".")
		assign(root, segs, parseValue(ln[idx+3:]))
	}
	return root
}

// isEmpty reports whether a value counts as empty for sections and if.
func isEmpty(v *Value) bool {
	switch v.kind {
	case KMissing:
		return true
	case KString:
		return v.s == ""
	case KNumber:
		t := strings.TrimPrefix(v.s, "-")
		return strings.Trim(t, "0") == ""
	case KBool:
		return !v.b
	case KList:
		return len(v.list) == 0
	}
	return false
}

// printValue gives the text printed for a value (before escaping).
func printValue(v *Value) string {
	switch v.kind {
	case KString, KNumber:
		return v.s
	case KBool:
		if v.b {
			return "true"
		}
		return "false"
	case KList:
		parts := make([]string, len(v.list))
		for i, e := range v.list {
			parts[i] = printValue(e)
		}
		return strings.Join(parts, ",")
	case KObject:
		return "[object]"
	}
	return ""
}

func escapeHTML(s string) string {
	if !strings.ContainsAny(s, "&<>\"'") {
		return s
	}
	var b strings.Builder
	for i := 0; i < len(s); i++ {
		switch s[i] {
		case '&':
			b.WriteString("&amp;")
		case '<':
			b.WriteString("&lt;")
		case '>':
			b.WriteString("&gt;")
		case '"':
			b.WriteString("&quot;")
		case '\'':
			b.WriteString("&#39;")
		default:
			b.WriteByte(s[i])
		}
	}
	return b.String()
}

// child follows one path segment from v.
func child(v *Value, s string) *Value {
	switch v.kind {
	case KObject:
		if v.obj != nil {
			if c, ok := v.obj.m[s]; ok {
				return c
			}
		}
	case KList:
		if isDigits(s) {
			idx, err := strconv.Atoi(s)
			if err == nil && idx < len(v.list) {
				return v.list[idx]
			}
		}
	}
	return nil
}

// ---------------------------------------------------------------
// Template parsing
// ---------------------------------------------------------------

const (
	nText = iota
	nVar
	nSection
	nPartial
)

const (
	skSection = iota
	skInverted
	skEach
	skIf
)

// Node is a parsed template element.
type Node struct {
	kind     int
	text     string // nText
	name     string // nVar, nSection, nPartial
	raw      bool   // nVar: not escaped
	sk       int    // nSection: kind of section
	key      string // nSection: what a closing tag must name
	body     []*Node
	elseBody []*Node
	hasElse  bool
	inElse   bool   // parser only: currently filling elseBody
	indent   string // nPartial: spaces and tabs before a standalone partial tag
}

const (
	tagVar = iota
	tagRaw
	tagOpen
	tagClose
	tagElse
	tagPartial
	tagComment
	tagDelim
)

type tag struct {
	kind   int
	sk     int
	key    string
	name   string
	dOpen  string
	dClose string
}

// tmplError is panicked when a template is invalid; run turns it into ERROR.
type tmplError struct{}

func fail() {
	panic(tmplError{})
}

func splitWord(s string) (string, string) {
	i := strings.IndexAny(s, wsChars)
	if i < 0 {
		return s, ""
	}
	return s[:i], strings.Trim(s[i:], wsChars)
}

// checkName fails when a name is empty once leading "../" are removed.
func checkName(name string) {
	n := name
	for strings.HasPrefix(n, "../") {
		n = n[3:]
	}
	if n == "" {
		fail()
	}
}

// classify works out what a tag's content means.
func classify(content string, triple bool) tag {
	t := strings.Trim(content, wsChars)
	if triple {
		checkName(t)
		return tag{kind: tagRaw, name: t}
	}
	if t == "" {
		fail()
	}
	switch t[0] {
	case '!':
		return tag{kind: tagComment}
	case '#':
		rest := strings.Trim(t[1:], wsChars)
		w, r := splitWord(rest)
		if (w == "each" || w == "if") && r != "" {
			sk := skEach
			if w == "if" {
				sk = skIf
			}
			checkName(r)
			return tag{kind: tagOpen, sk: sk, key: w, name: r}
		}
		checkName(rest)
		return tag{kind: tagOpen, sk: skSection, key: rest, name: rest}
	case '^':
		rest := strings.Trim(t[1:], wsChars)
		checkName(rest)
		return tag{kind: tagOpen, sk: skInverted, key: rest, name: rest}
	case '/':
		rest := strings.Trim(t[1:], wsChars)
		if rest == "" {
			fail()
		}
		return tag{kind: tagClose, key: rest}
	case '>':
		rest := strings.Trim(t[1:], wsChars)
		if rest == "" {
			fail()
		}
		return tag{kind: tagPartial, name: rest}
	case '=':
		if len(t) < 2 || t[len(t)-1] != '=' {
			fail()
		}
		fields := strings.Fields(t[1 : len(t)-1])
		if len(fields) != 2 {
			fail()
		}
		for _, f := range fields {
			if len(f) > 3 || strings.Contains(f, "=") {
				fail()
			}
		}
		return tag{kind: tagDelim, dOpen: fields[0], dClose: fields[1]}
	case '&':
		rest := strings.Trim(t[1:], wsChars)
		checkName(rest)
		return tag{kind: tagRaw, name: rest}
	}
	if t == "else" {
		return tag{kind: tagElse}
	}
	checkName(t)
	return tag{kind: tagVar, name: t}
}

// parseTemplate parses template text. It starts with the delimiters {{ }}.
// Lines holding only a standalone tag are removed here.
func parseTemplate(src string) []*Node {
	open, closeD := "{{", "}}"
	var root []*Node
	var stack []*Node
	textStart, pos := 0, 0

	bodyOf := func() *[]*Node {
		if len(stack) == 0 {
			return &root
		}
		top := stack[len(stack)-1]
		if top.inElse {
			return &top.elseBody
		}
		return &top.body
	}
	addNode := func(n *Node) {
		dst := bodyOf()
		*dst = append(*dst, n)
	}
	addText := func(s string) {
		if s != "" {
			addNode(&Node{kind: nText, text: s})
		}
	}

	for {
		i := strings.Index(src[pos:], open)
		if i < 0 {
			break
		}
		p := pos + i
		cstart := p + len(open)
		closeNow := closeD
		triple := false
		if open == "{{" && closeD == "}}" && cstart < len(src) && src[cstart] == '{' {
			triple = true
			cstart++
			closeNow = "}}}"
		}
		j := strings.Index(src[cstart:], closeNow)
		if j < 0 {
			fail()
		}
		e := cstart + j + len(closeNow)
		tg := classify(src[cstart:cstart+j], triple)

		// A tag alone on its line (only spaces and tabs around it) is standalone.
		standalone := false
		lineEnd := 0
		lineStart := p
		indent := ""
		if tg.kind != tagVar && tg.kind != tagRaw {
			for lineStart > textStart && (src[lineStart-1] == ' ' || src[lineStart-1] == '\t') {
				lineStart--
			}
			if lineStart == 0 || src[lineStart-1] == '\n' {
				k := e
				for k < len(src) && (src[k] == ' ' || src[k] == '\t') {
					k++
				}
				if k == len(src) {
					standalone, lineEnd = true, k
				} else if src[k] == '\n' {
					standalone, lineEnd = true, k+1
				}
			}
		}

		if standalone {
			if lineStart > textStart {
				addText(src[textStart:lineStart])
			}
			indent = src[lineStart:p]
			textStart = lineEnd
			pos = lineEnd
		} else {
			if p > textStart {
				addText(src[textStart:p])
			}
			textStart = e
			pos = e
		}

		switch tg.kind {
		case tagVar:
			addNode(&Node{kind: nVar, name: tg.name})
		case tagRaw:
			addNode(&Node{kind: nVar, name: tg.name, raw: true})
		case tagOpen:
			n := &Node{kind: nSection, sk: tg.sk, name: tg.name, key: tg.key}
			addNode(n)
			stack = append(stack, n)
		case tagClose:
			if len(stack) == 0 {
				fail()
			}
			top := stack[len(stack)-1]
			if top.key != tg.key {
				fail()
			}
			stack = stack[:len(stack)-1]
		case tagElse:
			if len(stack) == 0 {
				fail()
			}
			top := stack[len(stack)-1]
			if (top.sk != skEach && top.sk != skIf) || top.hasElse {
				fail()
			}
			top.hasElse = true
			top.inElse = true
		case tagPartial:
			addNode(&Node{kind: nPartial, name: tg.name, indent: indent})
		case tagDelim:
			open, closeD = tg.dOpen, tg.dClose
		case tagComment:
			// nothing to output
		}
	}
	if textStart < len(src) {
		addText(src[textStart:])
	}
	if len(stack) > 0 {
		fail()
	}
	return root
}

// indentText puts ind before every line of t that has any characters in it.
func indentText(t, ind string) string {
	var b strings.Builder
	for _, ln := range strings.SplitAfter(t, "\n") {
		if strings.TrimSuffix(ln, "\n") != "" {
			b.WriteString(ind)
		}
		b.WriteString(ln)
	}
	return b.String()
}

// ---------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------

// frame is one context on the context stack.
type frame struct {
	val    *Value
	isList bool // a turn of a list section or each: has @index, @first, @last
	hasKey bool // has @key
	keyNum bool // @key is a list index (a number)
	key    string
	index  int
	count  int
}

type renderer struct {
	ctx      []frame
	partials map[string]string
	cache    map[string][]*Node
	out      strings.Builder
}

func (r *renderer) render(nodes []*Node, depth int) {
	for _, n := range nodes {
		switch n.kind {
		case nText:
			r.out.WriteString(n.text)
		case nVar:
			s := printValue(r.lookup(n.name))
			if !n.raw {
				s = escapeHTML(s)
			}
			r.out.WriteString(s)
		case nPartial:
			r.partial(n, depth)
		case nSection:
			r.section(n, depth)
		}
	}
}

func (r *renderer) withFrame(f frame, body []*Node, depth int) {
	r.ctx = append(r.ctx, f)
	r.render(body, depth)
	r.ctx = r.ctx[:len(r.ctx)-1]
}

func (r *renderer) partial(n *Node, depth int) {
	raw, ok := r.partials[n.name]
	if !ok {
		return
	}
	if depth+1 > maxPartialDepth {
		fail()
	}
	key := n.indent + "\x00" + n.name
	nodes, ok := r.cache[key]
	if !ok {
		text := raw
		if n.indent != "" {
			text = indentText(raw, n.indent)
		}
		nodes = parseTemplate(text)
		r.cache[key] = nodes
	}
	r.render(nodes, depth+1)
}

func (r *renderer) section(n *Node, depth int) {
	switch n.sk {
	case skSection:
		v := r.lookup(n.name)
		if isEmpty(v) {
			return
		}
		if v.kind == KList {
			cnt := len(v.list)
			for i, el := range v.list {
				r.withFrame(frame{val: el, isList: true, hasKey: true, keyNum: true,
					key: strconv.Itoa(i), index: i, count: cnt}, n.body, depth)
			}
			return
		}
		r.withFrame(frame{val: v}, n.body, depth)
	case skInverted:
		if isEmpty(r.lookup(n.name)) {
			r.render(n.body, depth)
		}
	case skIf:
		if !isEmpty(r.lookup(n.name)) {
			r.render(n.body, depth)
		} else if n.hasElse {
			r.render(n.elseBody, depth)
		}
	case skEach:
		v := r.lookup(n.name)
		if v.kind == KList && len(v.list) > 0 {
			cnt := len(v.list)
			for i, el := range v.list {
				r.withFrame(frame{val: el, isList: true, hasKey: true, keyNum: true,
					key: strconv.Itoa(i), index: i, count: cnt}, n.body, depth)
			}
		} else if v.kind == KObject && v.obj != nil && len(v.obj.keys) > 0 {
			for _, k := range v.obj.keys {
				r.withFrame(frame{val: v.obj.m[k], hasKey: true, key: k}, n.body, depth)
			}
		} else if n.hasElse {
			r.render(n.elseBody, depth)
		}
	}
}

// lookup resolves a tag name in the current context stack.
func (r *renderer) lookup(name string) *Value {
	rest := name
	k := 0
	for strings.HasPrefix(rest, "../") {
		k++
		rest = rest[3:]
	}
	cur := len(r.ctx) - 1 - k
	if cur < 0 {
		return missingValue
	}
	if rest == "." {
		return r.ctx[cur].val
	}
	if strings.HasPrefix(rest, "@") {
		return r.special(rest, cur)
	}
	segs := strings.Split(rest, ".")
	var base *Value
	for j := cur; j >= 0 && base == nil; j-- {
		v := r.ctx[j].val
		if v.kind == KObject && v.obj != nil {
			if c, ok := v.obj.m[segs[0]]; ok {
				base = c
			}
		}
	}
	if base == nil {
		return missingValue
	}
	for _, s := range segs[1:] {
		base = child(base, s)
		if base == nil {
			return missingValue
		}
	}
	return base
}

// special resolves @index, @first, @last and @key from cur going outward.
func (r *renderer) special(name string, cur int) *Value {
	switch name {
	case "@index", "@first", "@last":
		for j := cur; j >= 0; j-- {
			f := r.ctx[j]
			if !f.isList {
				continue
			}
			switch name {
			case "@index":
				return &Value{kind: KNumber, s: strconv.Itoa(f.index)}
			case "@first":
				return &Value{kind: KBool, b: f.index == 0}
			default:
				return &Value{kind: KBool, b: f.index == f.count-1}
			}
		}
	case "@key":
		for j := cur; j >= 0; j-- {
			f := r.ctx[j]
			if !f.hasKey {
				continue
			}
			if f.keyNum {
				return &Value{kind: KNumber, s: f.key}
			}
			return &Value{kind: KString, s: f.key}
		}
	}
	return missingValue
}

// ---------------------------------------------------------------
// Input and driver
// ---------------------------------------------------------------

func joinLines(lines []string) string {
	var b strings.Builder
	for _, ln := range lines {
		b.WriteString(ln)
		b.WriteByte('\n')
	}
	return b.String()
}

// splitSections returns the data lines, the partials by name and the main template text.
func splitSections(input string) ([]string, map[string]string, string) {
	lines := strings.Split(input, "\n")
	if len(lines) > 0 && lines[len(lines)-1] == "" {
		lines = lines[:len(lines)-1]
	}
	var dataLines []string
	partials := make(map[string]string)
	mainText := ""
	kind, name := "", ""
	var cur []string
	flush := func() {
		switch kind {
		case "data":
			dataLines = append(dataLines, cur...)
		case "main":
			mainText = joinLines(cur)
		case "part":
			partials[name] = joinLines(cur)
		}
	}
	for _, ln := range lines {
		if strings.HasPrefix(ln, "=== ") {
			flush()
			cur = nil
			kind, name = "", ""
			fields := strings.Fields(ln[4:])
			if len(fields) == 1 && fields[0] == "data" {
				kind = "data"
			} else if len(fields) == 1 && fields[0] == "main" {
				kind = "main"
			} else if len(fields) >= 2 && fields[0] == "part" {
				kind = "part"
				name = fields[1]
			}
			continue
		}
		cur = append(cur, ln)
	}
	flush()
	return dataLines, partials, mainText
}

// run returns the output, or ok false when the output is ERROR.
func run(input string) (result string, ok bool) {
	defer func() {
		if rec := recover(); rec != nil {
			if _, isTmpl := rec.(tmplError); isTmpl {
				result, ok = "", false
				return
			}
			panic(rec)
		}
	}()
	dataLines, partials, mainText := splitSections(input)
	root := buildData(dataLines)
	mainNodes := parseTemplate(mainText)
	r := &renderer{
		ctx:      []frame{{val: root}},
		partials: partials,
		cache:    make(map[string][]*Node),
	}
	r.render(mainNodes, 0)
	return r.out.String(), true
}

func main() {
	data, _ := io.ReadAll(os.Stdin)
	out, ok := run(string(data))
	if !ok {
		os.Stdout.WriteString("ERROR\n")
		return
	}
	os.Stdout.WriteString(out)
}
