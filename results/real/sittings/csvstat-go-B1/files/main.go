package main

import (
	"io"
	"math/big"
	"os"
	"sort"
	"strconv"
	"strings"
	"unicode"
)

// fail prints the error line and stops.
func fail(kind string) {
	os.Stdout.WriteString("ERROR " + kind + "\n")
	os.Exit(0)
}

// ---------------------------------------------------------------- request

type itemKind int

const (
	kKey itemKind = iota
	kCount
	kFilled
	kUniq
	kSum
	kMean
	kMin
	kMax
	kMedian
	kPct
	kDev
	kFirst
	kLast
)

type item struct {
	kind itemKind
	name string // column name as written in the request
	n    int    // N for pN
	col  int    // resolved header index (-1 if none)
}

type sortKey struct {
	idx  int // 0-based item index
	desc bool
}

type request struct {
	keys  []string
	items []item
	sorts []sortKey
	top   int // 0 = no limit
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

// validName: letters, digits and underscore only.
func validName(s string) bool {
	if s == "" {
		return false
	}
	for _, r := range s {
		if !(unicode.IsLetter(r) || unicode.IsDigit(r) || r == '_') {
			return false
		}
	}
	return true
}

func parseItem(s string) (item, bool) {
	if s == "count" {
		return item{kind: kCount, col: -1}, true
	}
	if validName(s) {
		return item{kind: kKey, name: s, col: -1}, true
	}
	if len(s) < 3 || s[len(s)-1] != ')' {
		return item{}, false
	}
	open := strings.IndexByte(s, '(')
	if open <= 0 {
		return item{}, false
	}
	fn := s[:open]
	arg := s[open+1 : len(s)-1]
	if !validName(arg) {
		return item{}, false
	}
	it := item{name: arg, col: -1}
	switch fn {
	case "filled":
		it.kind = kFilled
	case "uniq":
		it.kind = kUniq
	case "sum":
		it.kind = kSum
	case "mean":
		it.kind = kMean
	case "min":
		it.kind = kMin
	case "max":
		it.kind = kMax
	case "median":
		it.kind = kMedian
	case "dev":
		it.kind = kDev
	case "first":
		it.kind = kFirst
	case "last":
		it.kind = kLast
	default:
		if fn[0] != 'p' || !isDigits(fn[1:]) {
			return item{}, false
		}
		d := fn[1:]
		if len(d) > 3 || (len(d) > 1 && d[0] == '0') {
			return item{}, false
		}
		v, _ := strconv.Atoi(d)
		if v > 100 {
			return item{}, false
		}
		it.kind = kPct
		it.n = v
	}
	return it, true
}

func parseRequest(line string) (*request, bool) {
	toks := strings.Split(line, " ")
	for _, t := range toks {
		if t == "" {
			return nil, false
		}
	}
	n := len(toks)
	req := &request{}
	pos := 0
	if toks[0] == "KEY" {
		if n < 2 {
			return nil, false
		}
		names := strings.Split(toks[1], ",")
		for _, nm := range names {
			if !validName(nm) {
				return nil, false
			}
		}
		req.keys = names
		pos = 2
	}
	if pos+1 >= n || toks[pos] != "SHOW" {
		return nil, false
	}
	for _, s := range strings.Split(toks[pos+1], ",") {
		it, ok := parseItem(s)
		if !ok {
			return nil, false
		}
		req.items = append(req.items, it)
	}
	pos += 2
	if pos < n && toks[pos] == "SORT" {
		if pos+1 >= n {
			return nil, false
		}
		for _, s := range strings.Split(toks[pos+1], ",") {
			desc := strings.HasPrefix(s, "-")
			d := strings.TrimPrefix(s, "-")
			if !isDigits(d) || len(d) > 9 || (len(d) > 1 && d[0] == '0') {
				return nil, false
			}
			v, _ := strconv.Atoi(d)
			if v < 1 || v > len(req.items) {
				return nil, false
			}
			req.sorts = append(req.sorts, sortKey{v - 1, desc})
		}
		pos += 2
	}
	if pos < n && toks[pos] == "TOP" {
		if pos+1 >= n {
			return nil, false
		}
		d := toks[pos+1]
		if !isDigits(d) || len(d) > 7 || (len(d) > 1 && d[0] == '0') {
			return nil, false
		}
		v, _ := strconv.Atoi(d)
		if v < 1 || v > 1000000 {
			return nil, false
		}
		req.top = v
		pos += 2
	}
	if pos != n {
		return nil, false
	}
	return req, true
}

// ---------------------------------------------------------------- CSV

// parseCSV splits the text into non-empty records. ok is false on a syntax error.
func parseCSV(s string) ([][]string, bool) {
	var recs [][]string
	i, n := 0, len(s)
	for i < n {
		// empty record: skipped
		if s[i] == '\n' {
			i++
			continue
		}
		if s[i] == '\r' && i+1 < n && s[i+1] == '\n' {
			i += 2
			continue
		}
		var fields []string
		for {
			var field string
			if i < n && s[i] == '"' {
				i++
				var sb strings.Builder
				closed := false
				for i < n {
					c := s[i]
					if c == '"' {
						if i+1 < n && s[i+1] == '"' {
							sb.WriteByte('"')
							i += 2
							continue
						}
						i++
						closed = true
						break
					}
					sb.WriteByte(c)
					i++
				}
				if !closed {
					return nil, false
				}
				field = sb.String()
			} else {
				start := i
				for i < n && s[i] != ',' && s[i] != '\n' && !(s[i] == '\r' && i+1 < n && s[i+1] == '\n') {
					i++
				}
				field = s[start:i]
			}
			fields = append(fields, field)
			if i >= n {
				break
			}
			if s[i] == ',' {
				i++
				continue
			}
			if s[i] == '\n' {
				i++
				break
			}
			if s[i] == '\r' && i+1 < n && s[i+1] == '\n' {
				i += 2
				break
			}
			// only reachable after a closing quote
			return nil, false
		}
		recs = append(recs, fields)
	}
	return recs, true
}

// ---------------------------------------------------------------- numbers

// parseUnsigned parses digits with optional grouping, optional dot part and optional trailing %.
func parseUnsigned(t string) *big.Rat {
	pct := false
	if strings.HasSuffix(t, "%") {
		pct = true
		t = t[:len(t)-1]
	}
	intPart, frac := t, ""
	hasDot := false
	if i := strings.IndexByte(t, '.'); i >= 0 {
		intPart = t[:i]
		frac = t[i+1:]
		hasDot = true
	}
	if hasDot && (len(frac) < 1 || len(frac) > 6 || !isDigits(frac)) {
		return nil
	}
	var digits string
	if strings.Contains(intPart, ",") {
		groups := strings.Split(intPart, ",")
		if len(groups[0]) < 1 || len(groups[0]) > 3 {
			return nil
		}
		for j, g := range groups {
			if !isDigits(g) {
				return nil
			}
			if j > 0 && len(g) != 3 {
				return nil
			}
		}
		digits = strings.Join(groups, "")
	} else {
		if !isDigits(intPart) {
			return nil
		}
		digits = intPart
	}
	if len(digits) > 15 {
		return nil
	}
	str := digits
	if hasDot {
		str += "." + frac
	}
	r, ok := new(big.Rat).SetString(str)
	if !ok {
		return nil
	}
	if pct {
		r.Quo(r, big.NewRat(100, 1))
	}
	return r
}

// parseNum returns the exact value of a cell, or nil if it is not a number.
func parseNum(s string) *big.Rat {
	t := strings.Trim(s, " ")
	if len(t) >= 2 && t[0] == '(' && t[len(t)-1] == ')' {
		r := parseUnsigned(t[1 : len(t)-1])
		if r == nil {
			return nil
		}
		return r.Neg(r)
	}
	neg := false
	if len(t) > 0 && (t[0] == '-' || t[0] == '+') {
		neg = t[0] == '-'
		t = t[1:]
	}
	r := parseUnsigned(t)
	if r == nil {
		return nil
	}
	if neg {
		r.Neg(r)
	}
	return r
}

// roundK returns k = round-half-away-from-zero(|x| * 10^4) and the sign of x.
func roundK(x *big.Rat) (*big.Int, bool) {
	num := new(big.Int).Abs(x.Num())
	den := x.Denom()
	p := new(big.Int).Mul(num, big.NewInt(10000))
	p.Lsh(p, 1)
	p.Add(p, den)
	d2 := new(big.Int).Lsh(den, 1)
	k := p.Quo(p, d2)
	return k, x.Sign() < 0
}

// fmtK prints k/10^4 with trailing zeros removed.
func fmtK(k *big.Int, neg bool) string {
	q := new(big.Int)
	r := new(big.Int)
	q.QuoRem(k, big.NewInt(10000), r)
	s := q.String()
	if r.Sign() != 0 {
		fr := strconv.FormatInt(r.Int64(), 10)
		fr = strings.Repeat("0", 4-len(fr)) + fr
		fr = strings.TrimRight(fr, "0")
		s += "." + fr
	}
	if neg && k.Sign() != 0 {
		s = "-" + s
	}
	return s
}

func fmtRat(x *big.Rat) string {
	k, neg := roundK(x)
	return fmtK(k, neg)
}

// devK returns round(sqrt(V) * 10^4) exactly, for V >= 0.
// k = floor(sqrt(V)*10^4 + 1/2) = floor((isqrt(floor(4e8*V)) + 1) / 2).
func devK(V *big.Rat) *big.Int {
	F := new(big.Int).Mul(V.Num(), big.NewInt(400000000))
	F.Quo(F, V.Denom())
	s := new(big.Int).Sqrt(F)
	s.Add(s, big.NewInt(1))
	s.Rsh(s, 1)
	return s
}

// ---------------------------------------------------------------- cells

type cell struct {
	missing bool
	isText  bool
	s       string   // raw text (text cells)
	n       *big.Rat // exact value (numeric cells)
	disp    string   // printed form
}

func isTextKind(k itemKind) bool {
	return k == kKey || k == kFirst || k == kLast
}

func ratInt(v int) *big.Rat {
	return new(big.Rat).SetInt64(int64(v))
}

func numCell(r *big.Rat) cell {
	return cell{n: r, disp: fmtRat(r)}
}

func missingCell(text bool) cell {
	return cell{missing: true, isText: text, disp: "-"}
}

func escape(s string) string {
	if !strings.ContainsAny(s, "\\\n\r|") {
		return s
	}
	var sb strings.Builder
	for i := 0; i < len(s); i++ {
		switch s[i] {
		case '\\':
			sb.WriteString(`\\`)
		case '\n':
			sb.WriteString(`\n`)
		case '\r':
			sb.WriteString(`\r`)
		case '|':
			sb.WriteString(`\|`)
		default:
			sb.WriteByte(s[i])
		}
	}
	return sb.String()
}

// compareCells orders two cells of one item; missing values are last in both directions.
func compareCells(a, b *cell, desc bool, text bool) int {
	if a.missing != b.missing {
		if a.missing {
			return 1
		}
		return -1
	}
	if a.missing {
		return 0
	}
	var c int
	if text {
		c = strings.Compare(a.s, b.s)
	} else {
		c = a.n.Cmp(b.n)
	}
	if desc {
		c = -c
	}
	return c
}

// ---------------------------------------------------------------- groups

type colStat struct {
	vals   []*big.Rat // numbers of the column in the group, row order
	sorted []*big.Rat
	sum    *big.Rat
	sumsq  *big.Rat
}

func (st *colStat) ensureSums() {
	if st.sum != nil {
		return
	}
	st.sum = new(big.Rat)
	st.sumsq = new(big.Rat)
	sq := new(big.Rat)
	for _, v := range st.vals {
		st.sum.Add(st.sum, v)
		sq.Mul(v, v)
		st.sumsq.Add(st.sumsq, sq)
	}
}

func (st *colStat) ensureSorted() {
	if st.sorted != nil {
		return
	}
	st.sorted = make([]*big.Rat, len(st.vals))
	copy(st.sorted, st.vals)
	sort.Slice(st.sorted, func(i, j int) bool {
		return st.sorted[i].Cmp(st.sorted[j]) < 0
	})
}

type engine struct {
	rows     [][]string
	numCache map[int][]*big.Rat
}

func (e *engine) nums(c int) []*big.Rat {
	if v, ok := e.numCache[c]; ok {
		return v
	}
	v := make([]*big.Rat, len(e.rows))
	for r, row := range e.rows {
		v[r] = parseNum(row[c])
	}
	e.numCache[c] = v
	return v
}

func (e *engine) stat(g []int, cache map[int]*colStat, c int) *colStat {
	if st, ok := cache[c]; ok {
		return st
	}
	nv := e.nums(c)
	st := &colStat{}
	for _, r := range g {
		if nv[r] != nil {
			st.vals = append(st.vals, nv[r])
		}
	}
	cache[c] = st
	return st
}

func (e *engine) cell(it item, g []int, cache map[int]*colStat) cell {
	switch it.kind {
	case kKey:
		t := e.rows[g[0]][it.col]
		return cell{isText: true, s: t, disp: escape(t)}
	case kCount:
		return numCell(ratInt(len(g)))
	case kFilled:
		cnt := 0
		for _, r := range g {
			if e.rows[r][it.col] != "" {
				cnt++
			}
		}
		return numCell(ratInt(cnt))
	case kUniq:
		set := make(map[string]struct{})
		for _, r := range g {
			if t := e.rows[r][it.col]; t != "" {
				set[t] = struct{}{}
			}
		}
		return numCell(ratInt(len(set)))
	case kFirst:
		for _, r := range g {
			if t := e.rows[r][it.col]; t != "" {
				return cell{isText: true, s: t, disp: escape(t)}
			}
		}
		return missingCell(true)
	case kLast:
		for i := len(g) - 1; i >= 0; i-- {
			if t := e.rows[g[i]][it.col]; t != "" {
				return cell{isText: true, s: t, disp: escape(t)}
			}
		}
		return missingCell(true)
	}

	st := e.stat(g, cache, it.col)
	m := len(st.vals)
	switch it.kind {
	case kSum:
		if m == 0 {
			return missingCell(false)
		}
		st.ensureSums()
		return numCell(st.sum)
	case kMean:
		if m == 0 {
			return missingCell(false)
		}
		st.ensureSums()
		return numCell(new(big.Rat).Quo(st.sum, ratInt(m)))
	case kMin:
		if m == 0 {
			return missingCell(false)
		}
		best := st.vals[0]
		for _, v := range st.vals[1:] {
			if v.Cmp(best) < 0 {
				best = v
			}
		}
		return numCell(best)
	case kMax:
		if m == 0 {
			return missingCell(false)
		}
		best := st.vals[0]
		for _, v := range st.vals[1:] {
			if v.Cmp(best) > 0 {
				best = v
			}
		}
		return numCell(best)
	case kMedian:
		if m == 0 {
			return missingCell(false)
		}
		st.ensureSorted()
		var r *big.Rat
		if m%2 == 1 {
			r = st.sorted[m/2]
		} else {
			r = new(big.Rat).Add(st.sorted[m/2-1], st.sorted[m/2])
			r.Quo(r, ratInt(2))
		}
		return numCell(r)
	case kPct:
		if m == 0 {
			return missingCell(false)
		}
		st.ensureSorted()
		rk := (it.n*m + 99) / 100
		if rk < 1 {
			rk = 1
		}
		return numCell(st.sorted[rk-1])
	case kDev:
		if m < 2 {
			return missingCell(false)
		}
		st.ensureSums()
		// V = (n*S2 - S1^2) / (n*(n-1)), exact
		t1 := new(big.Rat).Mul(ratInt(m), st.sumsq)
		t2 := new(big.Rat).Mul(st.sum, st.sum)
		V := t1.Sub(t1, t2)
		V.Quo(V, ratInt(m*(m-1)))
		return cell{n: V, disp: fmtK(devK(V), false)}
	}
	return missingCell(false)
}

// ---------------------------------------------------------------- main

func main() {
	data, _ := io.ReadAll(os.Stdin)
	text := string(data)
	reqLine, csvText := text, ""
	if i := strings.IndexByte(text, '\n'); i >= 0 {
		reqLine = text[:i]
		csvText = text[i+1:]
	}
	reqLine = strings.TrimSuffix(reqLine, "\r")

	req, ok := parseRequest(reqLine)
	if !ok {
		fail("REQUEST")
	}
	recs, ok := parseCSV(csvText)
	if !ok || len(recs) == 0 {
		fail("CSV")
	}
	header := recs[0]
	rows := recs[1:]
	W := len(header)

	hidx := make(map[string]int, W)
	for i, h := range header {
		nm := strings.Trim(h, " ")
		if _, dup := hidx[nm]; !dup {
			hidx[nm] = i
		}
	}

	keyCols := make([]int, len(req.keys))
	keySet := make(map[string]bool)
	for i, nm := range req.keys {
		c, found := hidx[nm]
		if !found {
			fail("COLUMN")
		}
		keyCols[i] = c
		keySet[nm] = true
	}
	for i := range req.items {
		it := &req.items[i]
		switch it.kind {
		case kCount:
			it.col = -1
		case kKey:
			if !keySet[it.name] {
				fail("COLUMN")
			}
			it.col = hidx[it.name]
		default:
			c, found := hidx[it.name]
			if !found {
				fail("COLUMN")
			}
			it.col = c
		}
	}

	for _, r := range rows {
		if len(r) > W {
			fail("FIELDS")
		}
	}
	for i, r := range rows {
		if len(r) < W {
			rows[i] = append(r, make([]string, W-len(r))...)
		}
	}

	// groups: lists of row indices, in order of first appearance
	var groups [][]int
	if len(keyCols) == 0 {
		all := make([]int, len(rows))
		for i := range all {
			all[i] = i
		}
		groups = append(groups, all)
	} else {
		index := make(map[string]int)
		var sb strings.Builder
		for r, row := range rows {
			sb.Reset()
			for _, c := range keyCols {
				t := row[c]
				sb.WriteString(strconv.Itoa(len(t)))
				sb.WriteByte(':')
				sb.WriteString(t)
			}
			k := sb.String()
			gi, exists := index[k]
			if !exists {
				gi = len(groups)
				index[k] = gi
				groups = append(groups, nil)
			}
			groups[gi] = append(groups[gi], r)
		}
	}

	e := &engine{rows: rows, numCache: make(map[int][]*big.Rat)}
	cells := make([][]cell, len(groups))
	for gi, g := range groups {
		cache := make(map[int]*colStat)
		cs := make([]cell, len(req.items))
		for j, it := range req.items {
			cs[j] = e.cell(it, g, cache)
		}
		cells[gi] = cs
	}

	order := make([]int, len(groups))
	for i := range order {
		order[i] = i
	}
	if len(req.sorts) > 0 {
		sort.SliceStable(order, func(a, b int) bool {
			ca, cb := cells[order[a]], cells[order[b]]
			for _, sk := range req.sorts {
				c := compareCells(&ca[sk.idx], &cb[sk.idx], sk.desc, isTextKind(req.items[sk.idx].kind))
				if c != 0 {
					return c < 0
				}
			}
			return false
		})
	}
	if req.top > 0 && req.top < len(order) {
		order = order[:req.top]
	}

	var out strings.Builder
	for _, gi := range order {
		for j, c := range cells[gi] {
			if j > 0 {
				out.WriteByte('|')
			}
			out.WriteString(c.disp)
		}
		out.WriteByte('\n')
	}
	os.Stdout.WriteString(out.String())
}
