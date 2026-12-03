package main

import (
	"bufio"
	"math/big"
	"os"
	"sort"
	"strconv"
	"strings"
)

// ---------------------------------------------------------------------------
// Versions
// ---------------------------------------------------------------------------

var zeroB = big.NewInt(0)

// Ver is a full version. pre == nil means no pre-release.
type Ver struct {
	n    [3]*big.Int
	pre  []string
	orig string
}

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

func cmpPre(a, b []string) int {
	m := len(a)
	if len(b) < m {
		m = len(b)
	}
	for i := 0; i < m; i++ {
		x, y := a[i], b[i]
		xd, yd := isDigits(x), isDigits(y)
		switch {
		case xd && yd:
			if len(x) != len(y) {
				if len(x) < len(y) {
					return -1
				}
				return 1
			}
			if c := strings.Compare(x, y); c != 0 {
				return c
			}
		case xd:
			return -1
		case yd:
			return 1
		default:
			if c := strings.Compare(x, y); c != 0 {
				return c
			}
		}
	}
	switch {
	case len(a) < len(b):
		return -1
	case len(a) > len(b):
		return 1
	}
	return 0
}

// cmpVer compares two versions; build metadata is ignored.
func cmpVer(a, b *Ver) int {
	for i := 0; i < 3; i++ {
		if c := a.n[i].Cmp(b.n[i]); c != 0 {
			return c
		}
	}
	switch {
	case a.pre == nil && b.pre == nil:
		return 0
	case a.pre == nil:
		return 1
	case b.pre == nil:
		return -1
	}
	return cmpPre(a.pre, b.pre)
}

func isIdentChar(c byte) bool {
	return c == '-' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
}

// parseIdents parses a dot-separated pre-release or build list.
func parseIdents(s string, noLeadingZero bool) ([]string, bool) {
	parts := strings.Split(s, ".")
	for _, p := range parts {
		if p == "" {
			return nil, false
		}
		for i := 0; i < len(p); i++ {
			if !isIdentChar(p[i]) {
				return nil, false
			}
		}
		if noLeadingZero && isDigits(p) && len(p) > 1 && p[0] == '0' {
			return nil, false
		}
	}
	return parts, true
}

// Partial is a version with 0..3 leading numbers given (n), the rest missing
// or wildcards. pre is only set when n == 3.
type Partial struct {
	n   int
	v   [3]*big.Int
	pre []string
}

func parsePartial(s string, allowV bool) (*Partial, bool) {
	if allowV && strings.HasPrefix(s, "v") {
		s = s[1:]
	}
	hasBuild := false
	if i := strings.IndexByte(s, '+'); i >= 0 {
		if _, ok := parseIdents(s[i+1:], false); !ok {
			return nil, false
		}
		s = s[:i]
		hasBuild = true
	}
	var pre []string
	hasPre := false
	if i := strings.IndexByte(s, '-'); i >= 0 {
		var ok bool
		pre, ok = parseIdents(s[i+1:], true)
		if !ok {
			return nil, false
		}
		s = s[:i]
		hasPre = true
	}
	core := strings.Split(s, ".")
	if len(core) > 3 {
		return nil, false
	}
	p := &Partial{n: -1}
	for i, c := range core {
		if c == "x" || c == "X" || c == "*" {
			if p.n < 0 {
				p.n = i
			}
			continue
		}
		if !isDigits(c) || len(c) > 30 || (len(c) > 1 && c[0] == '0') {
			return nil, false
		}
		if p.n < 0 {
			p.v[i], _ = new(big.Int).SetString(c, 10)
		}
	}
	if p.n < 0 {
		p.n = len(core)
	}
	if hasPre || hasBuild {
		if p.n != 3 {
			return nil, false
		}
	}
	if hasPre {
		p.pre = pre
	}
	return p, true
}

func parseVersion(s string) (*Ver, bool) {
	p, ok := parsePartial(s, false)
	if !ok || p.n != 3 {
		return nil, false
	}
	return &Ver{n: p.v, pre: p.pre, orig: s}, true
}

func inc(x *big.Int) *big.Int {
	return new(big.Int).Add(x, big.NewInt(1))
}

func zeroPre() []string { return []string{"0"} }

// lower is the lowest version of a partial (missing parts are 0).
func (p *Partial) lower() Ver {
	switch p.n {
	case 3:
		return Ver{n: p.v, pre: p.pre}
	case 2:
		return Ver{n: [3]*big.Int{p.v[0], p.v[1], zeroB}}
	case 1:
		return Ver{n: [3]*big.Int{p.v[0], zeroB, zeroB}}
	}
	return Ver{n: [3]*big.Int{zeroB, zeroB, zeroB}}
}

// nextUp is the first version after a partial with 1..3 numbers, when only
// the first 1 or 2 numbers matter: 1 -> 2.0.0, 1.2 (or 1.2.x) -> 1.3.0.
func (p *Partial) nextUp(pre []string) Ver {
	if p.n == 1 {
		return Ver{n: [3]*big.Int{inc(p.v[0]), zeroB, zeroB}, pre: pre}
	}
	return Ver{n: [3]*big.Int{p.v[0], inc(p.v[1]), zeroB}, pre: pre}
}

// caretUpper is the exclusive upper bound (with -0) of a caret range.
func (p *Partial) caretUpper() Ver {
	M := p.v[0]
	z := zeroPre()
	switch {
	case p.n == 1 || M.Sign() > 0:
		return Ver{n: [3]*big.Int{inc(M), zeroB, zeroB}, pre: z}
	case p.n == 2 || p.v[1].Sign() > 0:
		return Ver{n: [3]*big.Int{zeroB, inc(p.v[1]), zeroB}, pre: z}
	default:
		return Ver{n: [3]*big.Int{zeroB, zeroB, inc(p.v[2])}, pre: z}
	}
}

// ---------------------------------------------------------------------------
// Ranges
// ---------------------------------------------------------------------------

const (
	opLT = iota
	opLE
	opGT
	opGE
	opEQ
)

// Comp is one comparator. wpre is true when it comes from a version written
// in the range with a pre-release (as it is written).
type Comp struct {
	op   int
	v    Ver
	wpre bool
}

func (c *Comp) holds(v *Ver) bool {
	r := cmpVer(v, &c.v)
	switch c.op {
	case opLT:
		return r < 0
	case opLE:
		return r <= 0
	case opGT:
		return r > 0
	case opGE:
		return r >= 0
	}
	return r == 0
}

// compileCond turns "op partial" into comparators. never is true when the
// condition holds for nothing.
func compileCond(op string, p *Partial) ([]Comp, bool) {
	n := p.n
	wpre := n == 3 && p.pre != nil
	full := Ver{n: p.v, pre: p.pre}
	low := p.lower()
	lowZ := low
	lowZ.pre = zeroPre()
	switch op {
	case "", "=":
		if n == 0 {
			return nil, false
		}
		if n == 3 {
			return []Comp{{opEQ, full, wpre}}, false
		}
		return []Comp{{opGE, low, false}, {opLT, p.nextUp(zeroPre()), false}}, false
	case ">=":
		if n == 0 {
			return nil, false
		}
		if n == 3 {
			return []Comp{{opGE, full, wpre}}, false
		}
		return []Comp{{opGE, low, false}}, false
	case "<":
		if n == 0 {
			return nil, true
		}
		if n == 3 {
			return []Comp{{opLT, full, wpre}}, false
		}
		return []Comp{{opLT, lowZ, false}}, false
	case ">":
		if n == 0 {
			return nil, true
		}
		if n == 3 {
			return []Comp{{opGT, full, wpre}}, false
		}
		return []Comp{{opGE, p.nextUp(nil), false}}, false
	case "<=":
		if n == 0 {
			return nil, false
		}
		if n == 3 {
			return []Comp{{opLE, full, wpre}}, false
		}
		return []Comp{{opLT, p.nextUp(zeroPre()), false}}, false
	case "~":
		if n == 0 {
			return nil, false
		}
		up := p.nextUp(zeroPre())
		if n == 3 {
			return []Comp{{opGE, full, wpre}, {opLT, up, false}}, false
		}
		return []Comp{{opGE, low, false}, {opLT, up, false}}, false
	case "^":
		if n == 0 {
			return nil, false
		}
		up := p.caretUpper()
		if n == 3 {
			return []Comp{{opGE, full, wpre}, {opLT, up, false}}, false
		}
		return []Comp{{opGE, low, false}, {opLT, up, false}}, false
	}
	return nil, true
}

// compileHyphen compiles "a - b".
func compileHyphen(a, b *Partial) []Comp {
	var comps []Comp
	if a.n > 0 {
		comps = append(comps, Comp{opGE, a.lower(), a.n == 3 && a.pre != nil})
	}
	switch b.n {
	case 3:
		comps = append(comps, Comp{opLE, b.lower(), b.pre != nil})
	case 2, 1:
		comps = append(comps, Comp{opLT, b.nextUp(zeroPre()), false})
	}
	return comps
}

// Alt is one alternative: all comparators must hold.
type Alt struct {
	never bool
	comps []Comp
}

// Range is a list of alternatives.
type Range struct {
	alts []Alt
}

func splitOp(tok string) (string, string) {
	for _, o := range []string{">=", "<=", ">", "<", "=", "~", "^"} {
		if strings.HasPrefix(tok, o) {
			return o, tok[len(o):]
		}
	}
	return "", tok
}

func isOpOnly(tok string) bool {
	switch tok {
	case ">=", "<=", ">", "<", "=", "~", "^":
		return true
	}
	return false
}

func parseAlt(text string) (Alt, bool) {
	var alt Alt
	toks := strings.Fields(text)
	for i := 0; i < len(toks); {
		if i+1 < len(toks) && toks[i+1] == "-" {
			if i+2 >= len(toks) {
				return alt, false
			}
			a, ok1 := parsePartial(toks[i], true)
			b, ok2 := parsePartial(toks[i+2], true)
			if !ok1 || !ok2 {
				return alt, false
			}
			alt.comps = append(alt.comps, compileHyphen(a, b)...)
			i += 3
			continue
		}
		tok := toks[i]
		i++
		if isOpOnly(tok) {
			if i >= len(toks) {
				return alt, false
			}
			tok += toks[i]
			i++
		}
		op, rest := splitOp(tok)
		p, ok := parsePartial(rest, true)
		if !ok {
			return alt, false
		}
		comps, never := compileCond(op, p)
		if never {
			alt.never = true
		}
		alt.comps = append(alt.comps, comps...)
	}
	return alt, true
}

func parseRange(s string) (*Range, bool) {
	r := &Range{}
	for _, t := range strings.Split(s, "||") {
		alt, ok := parseAlt(t)
		if !ok {
			return nil, false
		}
		r.alts = append(r.alts, alt)
	}
	return r, true
}

func mmpEqual(a, b *Ver) bool {
	for i := 0; i < 3; i++ {
		if a.n[i].Cmp(b.n[i]) != 0 {
			return false
		}
	}
	return true
}

// fits reports whether v fits the range.
func (r *Range) fits(v *Ver) bool {
	for i := range r.alts {
		alt := &r.alts[i]
		if alt.never {
			continue
		}
		ok := true
		for j := range alt.comps {
			if !alt.comps[j].holds(v) {
				ok = false
				break
			}
		}
		if !ok {
			continue
		}
		if v.pre != nil {
			found := false
			for j := range alt.comps {
				c := &alt.comps[j]
				if c.wpre && mmpEqual(&c.v, v) {
					found = true
					break
				}
			}
			if !found {
				continue
			}
		}
		return true
	}
	return false
}

// ---------------------------------------------------------------------------
// Database
// ---------------------------------------------------------------------------

type Dep struct {
	name string
	rng  *Range
}

type Entry struct {
	ver  *Ver
	deps []Dep
}

var db = map[string][]*Entry{}

// splitWord returns the first whitespace-separated word and the trimmed rest.
func splitWord(s string) (string, string) {
	s = strings.TrimSpace(s)
	i := strings.IndexAny(s, " \t")
	if i < 0 {
		return s, ""
	}
	return s[:i], strings.TrimSpace(s[i:])
}

func cmdAdd(rest string) bool {
	name, rem := splitWord(rest)
	if name == "" {
		return false
	}
	vs, rem := splitWord(rem)
	if vs == "" {
		return false
	}
	ver, ok := parseVersion(vs)
	if !ok {
		return false
	}
	var deps []Dep
	if rem != "" {
		for _, chunk := range strings.Split(rem, ";") {
			dn, dr := splitWord(chunk)
			if dn == "" || dr == "" {
				return false
			}
			rng, ok := parseRange(dr)
			if !ok {
				return false
			}
			deps = append(deps, Dep{dn, rng})
		}
	}
	db[name] = append(db[name], &Entry{ver: ver, deps: deps})
	return true
}

func cmdCmp(rest string) (string, bool) {
	f := strings.Fields(rest)
	if len(f) != 2 {
		return "", false
	}
	a, ok1 := parseVersion(f[0])
	b, ok2 := parseVersion(f[1])
	if !ok1 || !ok2 {
		return "", false
	}
	return strconv.Itoa(cmpVer(a, b)), true
}

func cmdSort(rest string) (string, bool) {
	var vers []*Ver
	for _, f := range strings.Fields(rest) {
		v, ok := parseVersion(f)
		if !ok {
			return "", false
		}
		vers = append(vers, v)
	}
	sort.SliceStable(vers, func(i, j int) bool {
		return cmpVer(vers[i], vers[j]) < 0
	})
	out := make([]string, len(vers))
	for i, v := range vers {
		out[i] = v.orig
	}
	return strings.Join(out, " "), true
}

func cmdFit(rest string) (string, bool) {
	i := strings.IndexByte(rest, ':')
	if i < 0 {
		return "", false
	}
	r, ok := parseRange(strings.TrimSpace(rest[:i]))
	if !ok {
		return "", false
	}
	var vers []*Ver
	for _, f := range strings.Fields(rest[i+1:]) {
		v, ok := parseVersion(f)
		if !ok {
			return "", false
		}
		vers = append(vers, v)
	}
	var out []string
	for _, v := range vers {
		if r.fits(v) {
			out = append(out, v.orig)
		}
	}
	if len(out) == 0 {
		return "-", true
	}
	return strings.Join(out, " "), true
}

func cmdBest(rest string) (string, bool) {
	name, rt := splitWord(rest)
	if name == "" {
		return "", false
	}
	r, ok := parseRange(rt)
	if !ok {
		return "", false
	}
	var best *Entry
	for _, e := range db[name] {
		if r.fits(e.ver) && (best == nil || cmpVer(e.ver, best.ver) >= 0) {
			best = e
		}
	}
	if best == nil {
		return "-", true
	}
	return best.ver.orig, true
}

// ---------------------------------------------------------------------------
// SOLVE
// ---------------------------------------------------------------------------

type Root struct {
	name string
	rng  *Range
}

type solver struct {
	roots []Root
	cands map[string][]int // entry indices, best first
	memo  map[string]bool  // assignment -> does a complete solution extend it
}

// candidates lists the entry indices of a package, highest version first;
// among equal versions the one added last comes first.
func (s *solver) candidates(name string) []int {
	if c, ok := s.cands[name]; ok {
		return c
	}
	entries := db[name]
	idx := make([]int, len(entries))
	for i := range idx {
		idx[i] = i
	}
	sort.Slice(idx, func(a, b int) bool {
		c := cmpVer(entries[idx[a]].ver, entries[idx[b]].ver)
		if c != 0 {
			return c > 0
		}
		return idx[a] > idx[b]
	})
	s.cands[name] = idx
	return idx
}

func fitsAll(v *Ver, rs []*Range) bool {
	for _, r := range rs {
		if !r.fits(v) {
			return false
		}
	}
	return true
}

func stateKey(assign map[string]int) string {
	keys := make([]string, 0, len(assign))
	for k := range assign {
		keys = append(keys, k)
	}
	sort.Strings(keys)
	var b strings.Builder
	for _, k := range keys {
		b.WriteString(k)
		b.WriteByte(0)
		b.WriteString(strconv.Itoa(assign[k]))
		b.WriteByte(1)
	}
	return b.String()
}

// requirements collects, for every needed package, the ranges asked for it by
// the question and by the assigned packages.
func (s *solver) requirements(assign map[string]int) map[string][]*Range {
	reqs := map[string][]*Range{}
	for _, r := range s.roots {
		reqs[r.name] = append(reqs[r.name], r.rng)
	}
	for name, idx := range assign {
		for _, d := range db[name][idx].deps {
			reqs[d.name] = append(reqs[d.name], d.rng)
		}
	}
	return reqs
}

// feasible reports whether some complete solution extends assign. It is exact:
// it tries every candidate of the most constrained undecided package and uses
// a memo keyed by the assignment, which does not depend on the search order.
func (s *solver) feasible(assign map[string]int) bool {
	key := stateKey(assign)
	if v, ok := s.memo[key]; ok {
		return v
	}
	res := s.search(assign)
	s.memo[key] = res
	return res
}

func (s *solver) search(assign map[string]int) bool {
	reqs := s.requirements(assign)
	for name, idx := range assign {
		if !fitsAll(db[name][idx].ver, reqs[name]) {
			return false
		}
	}
	// Undecided needed packages and their still-possible versions.
	var bestName string
	var bestIdx []int
	for name, rs := range reqs {
		if _, done := assign[name]; done {
			continue
		}
		var fit []int
		for _, idx := range s.candidates(name) {
			if fitsAll(db[name][idx].ver, rs) {
				fit = append(fit, idx)
			}
		}
		if len(fit) == 0 {
			return false
		}
		if bestName == "" || len(fit) < len(bestIdx) || (len(fit) == len(bestIdx) && name < bestName) {
			bestName, bestIdx = name, fit
		}
	}
	if bestName == "" {
		return true
	}
	for _, idx := range bestIdx {
		child := make(map[string]int, len(assign)+1)
		for k, v := range assign {
			child[k] = v
		}
		child[bestName] = idx
		if s.feasible(child) {
			return true
		}
	}
	return false
}

func cmdSolve(rest string) (string, bool) {
	rest = strings.TrimSpace(rest)
	if rest == "" {
		return "", false
	}
	var roots []Root
	for _, chunk := range strings.Split(rest, ";") {
		c := strings.TrimSpace(chunk)
		if c == "" {
			return "", false
		}
		name, rt := splitWord(c)
		r, ok := parseRange(rt)
		if !ok {
			return "", false
		}
		roots = append(roots, Root{name, r})
	}
	s := &solver{
		roots: roots,
		cands: map[string][]int{},
		memo:  map[string]bool{},
	}
	assign := map[string]int{}
	if !s.feasible(assign) {
		return "NONE", true
	}
	// Greedy rule of the task: take the smallest undecided needed name, and
	// give it the highest version that still allows a complete solution.
	for {
		reqs := s.requirements(assign)
		next := ""
		for name := range reqs {
			if _, done := assign[name]; !done && (next == "" || name < next) {
				next = name
			}
		}
		if next == "" {
			break
		}
		chosen := -1
		for _, idx := range s.candidates(next) {
			child := make(map[string]int, len(assign)+1)
			for k, v := range assign {
				child[k] = v
			}
			child[next] = idx
			if s.feasible(child) {
				chosen = idx
				break
			}
		}
		if chosen < 0 {
			return "NONE", true // cannot happen: assign is feasible
		}
		assign[next] = chosen
	}
	names := make([]string, 0, len(assign))
	for k := range assign {
		names = append(names, k)
	}
	sort.Strings(names)
	parts := make([]string, len(names))
	for i, name := range names {
		parts[i] = name + " " + db[name][assign[name]].ver.orig
	}
	return strings.Join(parts, ", "), true
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

// handle processes one line. emit is false when nothing is printed.
func handle(line string) (string, bool) {
	cmd, rest := splitWord(line)
	var out string
	var ok bool
	switch cmd {
	case "ADD":
		if cmdAdd(rest) {
			return "", false
		}
		return "BAD", true
	case "CMP":
		out, ok = cmdCmp(rest)
	case "SORT":
		out, ok = cmdSort(rest)
	case "FIT":
		out, ok = cmdFit(rest)
	case "BEST":
		out, ok = cmdBest(rest)
	case "SOLVE":
		out, ok = cmdSolve(rest)
	default:
		return "BAD", true
	}
	if !ok {
		return "BAD", true
	}
	return out, true
}

func main() {
	sc := bufio.NewScanner(os.Stdin)
	sc.Buffer(make([]byte, 64*1024), 64*1024*1024)
	w := bufio.NewWriter(os.Stdout)
	defer w.Flush()
	for sc.Scan() {
		line := strings.TrimSpace(sc.Text())
		if line == "" {
			continue
		}
		if out, emit := handle(line); emit {
			w.WriteString(out)
			w.WriteByte('\n')
		}
	}
}
