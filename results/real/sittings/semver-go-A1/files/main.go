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

// Version is a full version. Build metadata is dropped (it never matters).
type Version struct {
	maj, min, pat *big.Int
	pre           []string // nil when there is no pre-release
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

// cmpNumStr compares two digit strings without leading zeros as numbers.
func cmpNumStr(a, b string) int {
	if len(a) != len(b) {
		if len(a) < len(b) {
			return -1
		}
		return 1
	}
	return strings.Compare(a, b)
}

func cmpPreID(a, b string) int {
	ad, bd := isDigits(a), isDigits(b)
	switch {
	case ad && bd:
		return cmpNumStr(a, b)
	case ad:
		return -1
	case bd:
		return 1
	}
	return strings.Compare(a, b)
}

func cmpPre(a, b []string) int {
	n := len(a)
	if len(b) < n {
		n = len(b)
	}
	for i := 0; i < n; i++ {
		if c := cmpPreID(a[i], b[i]); c != 0 {
			return c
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

func cmpVersion(a, b Version) int {
	if c := a.maj.Cmp(b.maj); c != 0 {
		return c
	}
	if c := a.min.Cmp(b.min); c != 0 {
		return c
	}
	if c := a.pat.Cmp(b.pat); c != 0 {
		return c
	}
	ap, bp := len(a.pre) > 0, len(b.pre) > 0
	switch {
	case !ap && !bp:
		return 0
	case !ap:
		return 1
	case !bp:
		return -1
	}
	return cmpPre(a.pre, b.pre)
}

func sameMMP(a, b Version) bool {
	return a.maj.Cmp(b.maj) == 0 && a.min.Cmp(b.min) == 0 && a.pat.Cmp(b.pat) == 0
}

// validNum: digits only, 1..30 digits, no leading zero.
func validNum(p string) bool {
	if len(p) < 1 || len(p) > 30 || !isDigits(p) {
		return false
	}
	return len(p) == 1 || p[0] != '0'
}

// validIdents checks a dot-separated list of identifiers (pre or build).
func validIdents(s string, allowZeros bool) bool {
	for _, p := range strings.Split(s, ".") {
		if p == "" {
			return false
		}
		for i := 0; i < len(p); i++ {
			c := p[i]
			if !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-') {
				return false
			}
		}
		if !allowZeros && isDigits(p) && len(p) > 1 && p[0] == '0' {
			return false
		}
	}
	return true
}

func parseNum(p string) *big.Int {
	n, _ := new(big.Int).SetString(p, 10)
	return n
}

// parseVersion parses a full version: no v prefix, no wildcards.
func parseVersion(s string) (Version, bool) {
	var v Version
	build, pre := "", ""
	hasBuild, hasPre := false, false
	if i := strings.IndexByte(s, '+'); i >= 0 {
		build, s, hasBuild = s[i+1:], s[:i], true
	}
	if i := strings.IndexByte(s, '-'); i >= 0 {
		pre, s, hasPre = s[i+1:], s[:i], true
	}
	parts := strings.Split(s, ".")
	if len(parts) != 3 {
		return v, false
	}
	for _, p := range parts {
		if !validNum(p) {
			return v, false
		}
	}
	if hasPre && !validIdents(pre, false) {
		return v, false
	}
	if hasBuild && !validIdents(build, true) {
		return v, false
	}
	v.maj = parseNum(parts[0])
	v.min = parseNum(parts[1])
	v.pat = parseNum(parts[2])
	if hasPre {
		v.pre = strings.Split(pre, ".")
	}
	return v, true
}

// ---------------------------------------------------------------------------
// Partial versions and conditions
// ---------------------------------------------------------------------------

// Partial is a partial version in a range.
// n = number of leading numeric parts (0..3); missing/wildcard parts are zero.
type Partial struct {
	n   int
	v   [3]*big.Int
	pre []string // only when n == 3
}

func (p Partial) lower() Version {
	return Version{p.v[0], p.v[1], p.v[2], p.pre}
}

// parsePartial parses a partial version (optional v prefix, wildcards allowed).
func parsePartial(s string) (Partial, bool) {
	var p Partial
	for i := range p.v {
		p.v[i] = new(big.Int)
	}
	if strings.HasPrefix(s, "v") {
		s = s[1:]
	}
	hasBuild, hasPre := false, false
	pre := ""
	if i := strings.IndexByte(s, '+'); i >= 0 {
		if !validIdents(s[i+1:], true) {
			return p, false
		}
		s, hasBuild = s[:i], true
	}
	if i := strings.IndexByte(s, '-'); i >= 0 {
		pre = s[i+1:]
		if !validIdents(pre, false) {
			return p, false
		}
		s, hasPre = s[:i], true
	}
	parts := strings.Split(s, ".")
	if len(parts) > 3 {
		return p, false
	}
	wild := false
	for i, q := range parts {
		if q == "x" || q == "X" || q == "*" {
			wild = true
			continue
		}
		if !validNum(q) {
			return p, false
		}
		if !wild {
			p.v[i] = parseNum(q)
			p.n = i + 1
		}
	}
	if (hasPre || hasBuild) && p.n != 3 {
		return p, false
	}
	if hasPre {
		p.pre = strings.Split(pre, ".")
	}
	return p, true
}

const (
	opGE = iota
	opGT
	opLE
	opLT
	opEQ
)

type bound struct {
	op int
	v  Version
}

// Cond is one condition of an alternative.
type Cond struct {
	never   bool
	bounds  []bound
	written []Version // versions written with a pre-release (both ends of a hyphen)
}

func (c Cond) holds(v Version) bool {
	if c.never {
		return false
	}
	for _, b := range c.bounds {
		r := cmpVersion(v, b.v)
		ok := false
		switch b.op {
		case opGE:
			ok = r >= 0
		case opGT:
			ok = r > 0
		case opLE:
			ok = r <= 0
		case opLT:
			ok = r < 0
		case opEQ:
			ok = r == 0
		}
		if !ok {
			return false
		}
	}
	return true
}

func zeroBig() *big.Int { return new(big.Int) }

func incBig(x *big.Int) *big.Int { return new(big.Int).Add(x, big.NewInt(1)) }

// preZero is x.y.z-0, the lowest pre-release of x.y.z.
func preZero(a, b, c *big.Int) Version { return Version{a, b, c, []string{"0"}} }

func plainVer(a, b, c *big.Int) Version { return Version{a, b, c, nil} }

func buildCond(op string, p Partial) Cond {
	var c Cond
	n := p.n
	M, m, pt := p.v[0], p.v[1], p.v[2]
	L := p.lower()
	if n == 3 && p.pre != nil {
		c.written = append(c.written, L)
	}
	add := func(k int, v Version) {
		c.bounds = append(c.bounds, bound{k, v})
	}
	switch op {
	case "", "=":
		switch n {
		case 3:
			add(opEQ, L)
		case 1:
			add(opGE, L)
			add(opLT, preZero(incBig(M), zeroBig(), zeroBig()))
		case 2:
			add(opGE, L)
			add(opLT, preZero(M, incBig(m), zeroBig()))
		}
	case ">=":
		if n > 0 {
			add(opGE, L)
		}
	case "<=":
		switch n {
		case 3:
			add(opLE, L)
		case 1:
			add(opLT, preZero(incBig(M), zeroBig(), zeroBig()))
		case 2:
			add(opLT, preZero(M, incBig(m), zeroBig()))
		}
	case ">":
		switch n {
		case 0:
			c.never = true
		case 3:
			add(opGT, L)
		case 1:
			add(opGE, plainVer(incBig(M), zeroBig(), zeroBig()))
		case 2:
			add(opGE, plainVer(M, incBig(m), zeroBig()))
		}
	case "<":
		switch n {
		case 0:
			c.never = true
		case 3:
			add(opLT, L)
		default:
			add(opLT, preZero(M, m, pt))
		}
	case "~":
		if n == 1 {
			add(opGE, L)
			add(opLT, preZero(incBig(M), zeroBig(), zeroBig()))
		} else if n > 1 {
			add(opGE, L)
			add(opLT, preZero(M, incBig(m), zeroBig()))
		}
	case "^":
		if n > 0 {
			add(opGE, L)
			var up Version
			switch n {
			case 1:
				up = preZero(incBig(M), zeroBig(), zeroBig())
			case 2:
				if M.Sign() > 0 {
					up = preZero(incBig(M), zeroBig(), zeroBig())
				} else {
					up = preZero(zeroBig(), incBig(m), zeroBig())
				}
			default:
				if M.Sign() > 0 {
					up = preZero(incBig(M), zeroBig(), zeroBig())
				} else if m.Sign() > 0 {
					up = preZero(zeroBig(), incBig(m), zeroBig())
				} else {
					up = preZero(zeroBig(), zeroBig(), incBig(pt))
				}
			}
			add(opLT, up)
		}
	}
	return c
}

func hyphenCond(a, b Partial) Cond {
	var c Cond
	add := func(k int, v Version) {
		c.bounds = append(c.bounds, bound{k, v})
	}
	if a.n > 0 {
		add(opGE, a.lower())
	}
	switch b.n {
	case 3:
		add(opLE, b.lower())
	case 2:
		add(opLT, preZero(b.v[0], incBig(b.v[1]), zeroBig()))
	case 1:
		add(opLT, preZero(incBig(b.v[0]), zeroBig(), zeroBig()))
	}
	if a.n == 3 && a.pre != nil {
		c.written = append(c.written, a.lower())
	}
	if b.n == 3 && b.pre != nil {
		c.written = append(c.written, b.lower())
	}
	return c
}

// ---------------------------------------------------------------------------
// Ranges
// ---------------------------------------------------------------------------

// Range is a list of alternatives; each alternative is a list of conditions.
type Range struct {
	alts [][]Cond
}

func altFits(alt []Cond, v Version) bool {
	for _, c := range alt {
		if !c.holds(v) {
			return false
		}
	}
	if len(v.pre) == 0 {
		return true
	}
	for _, c := range alt {
		for _, w := range c.written {
			if sameMMP(w, v) {
				return true
			}
		}
	}
	return false
}

func (r Range) fits(v Version) bool {
	for _, alt := range r.alts {
		if altFits(alt, v) {
			return true
		}
	}
	return false
}

// splitOp returns the leading operator characters and the rest of the token.
func splitOp(t string) (string, string) {
	i := 0
	for i < len(t) && strings.IndexByte("<>=~^", t[i]) >= 0 {
		i++
	}
	return t[:i], t[i:]
}

func validOp(op string) bool {
	switch op {
	case "", "=", ">", ">=", "<", "<=", "~", "^":
		return true
	}
	return false
}

// parseAlt parses one alternative (conditions separated by spaces).
// An empty alternative gives no conditions, which means "*".
func parseAlt(s string) ([]Cond, bool) {
	toks := strings.Fields(s)
	var conds []Cond
	i := 0
	for i < len(toks) {
		t := toks[i]
		if i+1 < len(toks) && toks[i+1] == "-" {
			// hyphen range: a - b
			if i+2 >= len(toks) {
				return nil, false
			}
			oa, ra := splitOp(t)
			ob, rb := splitOp(toks[i+2])
			if oa != "" || ob != "" {
				return nil, false
			}
			a, ok1 := parsePartial(ra)
			b, ok2 := parsePartial(rb)
			if !ok1 || !ok2 {
				return nil, false
			}
			conds = append(conds, hyphenCond(a, b))
			i += 3
			continue
		}
		op, rest := splitOp(t)
		if rest == "" {
			// operator separated from its version by spaces
			if i+1 >= len(toks) {
				return nil, false
			}
			i++
			rest = toks[i]
		}
		if !validOp(op) {
			return nil, false
		}
		p, ok := parsePartial(rest)
		if !ok {
			return nil, false
		}
		conds = append(conds, buildCond(op, p))
		i++
	}
	return conds, true
}

// parseRange parses alternatives separated by "||". An empty range is "*".
func parseRange(s string) (Range, bool) {
	var r Range
	for _, part := range strings.Split(s, "||") {
		conds, ok := parseAlt(part)
		if !ok {
			return Range{}, false
		}
		r.alts = append(r.alts, conds)
	}
	return r, true
}

// ---------------------------------------------------------------------------
// Package registry
// ---------------------------------------------------------------------------

type Dep struct {
	id  int
	rng Range
}

type Entry struct {
	str  string // version text as added
	ver  Version
	deps []Dep
}

type Pkg struct {
	name    string
	entries []*Entry
}

var pkgs []*Pkg
var pkgIdx = map[string]int{}

func getPkg(name string) int {
	if id, ok := pkgIdx[name]; ok {
		return id
	}
	pkgs = append(pkgs, &Pkg{name: name})
	id := len(pkgs) - 1
	pkgIdx[name] = id
	return id
}

// splitTok returns the first whitespace-separated token and the trimmed rest.
func splitTok(s string) (string, string) {
	s = strings.TrimSpace(s)
	i := strings.IndexAny(s, " \t")
	if i < 0 {
		return s, ""
	}
	return s[:i], strings.TrimSpace(s[i:])
}

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

type depSpec struct {
	name string
	rng  Range
}

func cmdAdd(rest string) bool {
	name, r := splitTok(rest)
	if name == "" {
		return false
	}
	verStr, r2 := splitTok(r)
	if verStr == "" {
		return false
	}
	ver, ok := parseVersion(verStr)
	if !ok {
		return false
	}
	var specs []depSpec
	if r2 != "" {
		for _, seg := range strings.Split(r2, ";") {
			dn, dr := splitTok(seg)
			if dn == "" || dr == "" {
				return false
			}
			rg, ok2 := parseRange(dr)
			if !ok2 {
				return false
			}
			specs = append(specs, depSpec{dn, rg})
		}
	}
	id := getPkg(name)
	e := &Entry{str: verStr, ver: ver}
	for _, s := range specs {
		e.deps = append(e.deps, Dep{getPkg(s.name), s.rng})
	}
	pkgs[id].entries = append(pkgs[id].entries, e)
	return true
}

func cmdCmp(rest string) string {
	f := strings.Fields(rest)
	if len(f) != 2 {
		return "BAD"
	}
	a, ok1 := parseVersion(f[0])
	b, ok2 := parseVersion(f[1])
	if !ok1 || !ok2 {
		return "BAD"
	}
	c := cmpVersion(a, b)
	switch {
	case c < 0:
		return "-1"
	case c > 0:
		return "1"
	}
	return "0"
}

func cmdSort(rest string) string {
	type item struct {
		s string
		v Version
	}
	f := strings.Fields(rest)
	items := make([]item, 0, len(f))
	for _, x := range f {
		v, ok := parseVersion(x)
		if !ok {
			return "BAD"
		}
		items = append(items, item{x, v})
	}
	sort.SliceStable(items, func(i, j int) bool {
		return cmpVersion(items[i].v, items[j].v) < 0
	})
	strs := make([]string, len(items))
	for i, it := range items {
		strs[i] = it.s
	}
	return strings.Join(strs, " ")
}

func cmdFit(rest string) string {
	idx := strings.IndexByte(rest, ':')
	if idx < 0 {
		return "BAD"
	}
	r, ok := parseRange(strings.TrimSpace(rest[:idx]))
	if !ok {
		return "BAD"
	}
	var res []string
	for _, x := range strings.Fields(rest[idx+1:]) {
		v, ok2 := parseVersion(x)
		if !ok2 {
			return "BAD"
		}
		if r.fits(v) {
			res = append(res, x)
		}
	}
	if len(res) == 0 {
		return "-"
	}
	return strings.Join(res, " ")
}

func cmdBest(rest string) string {
	name, rg := splitTok(rest)
	if name == "" || rg == "" {
		return "BAD"
	}
	r, ok := parseRange(rg)
	if !ok {
		return "BAD"
	}
	id, found := pkgIdx[name]
	if !found {
		return "-"
	}
	ents := pkgs[id].entries
	best := -1
	for k, e := range ents {
		if r.fits(e.ver) && (best < 0 || cmpVersion(e.ver, ents[best].ver) >= 0) {
			best = k
		}
	}
	if best < 0 {
		return "-"
	}
	return ents[best].str
}

// ---------------------------------------------------------------------------
// SOLVE
// ---------------------------------------------------------------------------

var qIDs []int             // packages named by the question, in order
var qRanges map[int][]Range // ranges asked by the question, per package
var memo map[string]bool    // feasibility results by state key

// reachedSet: packages needed by the question or by the decided packages.
func reachedSet(D []int) []bool {
	reached := make([]bool, len(pkgs))
	var queue []int
	for _, id := range qIDs {
		if !reached[id] {
			reached[id] = true
			queue = append(queue, id)
		}
	}
	for len(queue) > 0 {
		id := queue[0]
		queue = queue[1:]
		if D[id] < 0 {
			continue
		}
		for _, d := range pkgs[id].entries[D[id]].deps {
			if !reached[d.id] {
				reached[d.id] = true
				queue = append(queue, d.id)
			}
		}
	}
	return reached
}

func fitsAll(rs []Range, v Version) bool {
	for _, r := range rs {
		if !r.fits(v) {
			return false
		}
	}
	return true
}

// domain: versions of package id that can be chosen given decisions D.
func domain(id int, D []int) []int {
	cons := append([]Range{}, qRanges[id]...)
	for j := range pkgs {
		if D[j] < 0 {
			continue
		}
		for _, d := range pkgs[j].entries[D[j]].deps {
			if d.id == id {
				cons = append(cons, d.rng)
			}
		}
	}
	var dom []int
	for k, e := range pkgs[id].entries {
		if !fitsAll(cons, e.ver) {
			continue
		}
		ok := true
		for _, d := range e.deps {
			if d.id == id {
				if !d.rng.fits(e.ver) {
					ok = false
					break
				}
				continue
			}
			t := pkgs[d.id]
			if len(t.entries) == 0 {
				ok = false
				break
			}
			if D[d.id] >= 0 && !d.rng.fits(t.entries[D[d.id]].ver) {
				ok = false
				break
			}
		}
		if ok {
			dom = append(dom, k)
		}
	}
	return dom
}

// stateKey describes everything that the future of a partial assignment
// depends on, so that feasibility results can be memoized.
func stateKey(D []int, reached []bool, doms [][]int) string {
	n := len(pkgs)
	relevant := make([]bool, n)
	for z := 0; z < n; z++ {
		if D[z] < 0 {
			for _, e := range pkgs[z].entries {
				for _, d := range e.deps {
					relevant[d.id] = true
				}
			}
		}
	}
	var sb strings.Builder
	for id := 0; id < n; id++ {
		switch {
		case D[id] >= 0:
			sb.WriteString("D")
			if relevant[id] {
				sb.WriteString(strconv.Itoa(D[id]))
			} else {
				sb.WriteString("*")
			}
		case reached[id]:
			sb.WriteString("U")
			for _, k := range doms[id] {
				sb.WriteString(strconv.Itoa(k))
				sb.WriteString(",")
			}
		default:
			sb.WriteString("-")
		}
		sb.WriteString(";")
	}
	return sb.String()
}

// feasible reports whether a complete consistent choice extends D.
func feasible(D []int) bool {
	n := len(pkgs)
	reached := reachedSet(D)
	doms := make([][]int, n)
	best := -1
	for id := 0; id < n; id++ {
		if reached[id] && D[id] < 0 {
			dom := domain(id, D)
			if len(dom) == 0 {
				return false
			}
			doms[id] = dom
			if best < 0 || len(dom) < len(doms[best]) {
				best = id
			}
		}
	}
	if best < 0 {
		return true
	}
	key := stateKey(D, reached, doms)
	if r, ok := memo[key]; ok {
		return r
	}
	res := false
	for _, c := range doms[best] {
		nd := make([]int, n)
		copy(nd, D)
		nd[best] = c
		if feasible(nd) {
			res = true
			break
		}
	}
	memo[key] = res
	return res
}

func solve() string {
	n := len(pkgs)
	D := make([]int, n)
	for i := range D {
		D[i] = -1
	}
	if !feasible(D) {
		return "NONE"
	}
	for {
		reached := reachedSet(D)
		best := -1
		for id := 0; id < n; id++ {
			if reached[id] && D[id] < 0 {
				if best < 0 || pkgs[id].name < pkgs[best].name {
					best = id
				}
			}
		}
		if best < 0 {
			break
		}
		dom := domain(best, D)
		ents := pkgs[best].entries
		// highest version first; among equal versions the one added last
		sort.Slice(dom, func(i, j int) bool {
			c := cmpVersion(ents[dom[i]].ver, ents[dom[j]].ver)
			if c != 0 {
				return c > 0
			}
			return dom[i] > dom[j]
		})
		chosen := false
		for _, c := range dom {
			nd := make([]int, n)
			copy(nd, D)
			nd[best] = c
			if feasible(nd) {
				D = nd
				chosen = true
				break
			}
		}
		if !chosen {
			return "NONE"
		}
	}
	type item struct{ name, str string }
	var items []item
	for id := 0; id < n; id++ {
		if D[id] >= 0 {
			items = append(items, item{pkgs[id].name, pkgs[id].entries[D[id]].str})
		}
	}
	sort.Slice(items, func(i, j int) bool { return items[i].name < items[j].name })
	parts := make([]string, len(items))
	for i, it := range items {
		parts[i] = it.name + " " + it.str
	}
	return strings.Join(parts, ", ")
}

func cmdSolve(rest string) string {
	qRanges = map[int][]Range{}
	qIDs = nil
	for _, seg := range strings.Split(rest, ";") {
		name, rg := splitTok(seg)
		if name == "" || rg == "" {
			return "BAD"
		}
		r, ok := parseRange(rg)
		if !ok {
			return "BAD"
		}
		id := getPkg(name)
		if _, seen := qRanges[id]; !seen {
			qIDs = append(qIDs, id)
		}
		qRanges[id] = append(qRanges[id], r)
	}
	memo = map[string]bool{}
	return solve()
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------

func main() {
	out := bufio.NewWriter(os.Stdout)
	sc := bufio.NewScanner(os.Stdin)
	sc.Buffer(make([]byte, 1<<20), 1<<26)
	for sc.Scan() {
		line := strings.TrimSpace(sc.Text())
		if line == "" {
			continue
		}
		cmd, rest := splitTok(line)
		switch cmd {
		case "ADD":
			if !cmdAdd(rest) {
				out.WriteString("BAD\n")
			}
		case "CMP":
			out.WriteString(cmdCmp(rest) + "\n")
		case "SORT":
			out.WriteString(cmdSort(rest) + "\n")
		case "FIT":
			out.WriteString(cmdFit(rest) + "\n")
		case "BEST":
			out.WriteString(cmdBest(rest) + "\n")
		case "SOLVE":
			out.WriteString(cmdSolve(rest) + "\n")
		default:
			out.WriteString("BAD\n")
		}
	}
	out.Flush()
}
