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
	"unicode"
)

// fail prints the error line and exits.
func fail(kind string) {
	os.Stdout.WriteString("ERROR " + kind + "\n")
	os.Exit(0)
}

// ---------- request ----------

type itemSpec struct {
	fn   string // "key", "count", "filled", "uniq", "sum", "mean", "min", "max", "median", "dev", "first", "last", "pct"
	name string // column name (plain item or function argument)
	pn   int    // N of pN
	col  int    // header column index (set after header is known)
}

type sortSpec struct {
	idx  int // 0-based item index
	desc bool
}

type request struct {
	keys  []string
	items []itemSpec
	sorts []sortSpec
	top   int // 0 = no TOP
}

// isName: non-empty, only letters, digits and '_'.
func isName(s string) bool {
	if s == "" {
		return false
	}
	for _, r := range s {
		if r != '_' && !unicode.IsLetter(r) && !unicode.IsDigit(r) {
			return false
		}
	}
	return true
}

// isDigits: non-empty, only ASCII digits.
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

// parseReqNumber parses a request number: digits, no leading zeros, value <= limit.
func parseReqNumber(s string, limit int) (int, bool) {
	if !isDigits(s) || len(s) > 7 || (len(s) > 1 && s[0] == '0') {
		return 0, false
	}
	v, err := strconv.Atoi(s)
	if err != nil || v > limit {
		return 0, false
	}
	return v, true
}

func parseItem(s string) itemSpec {
	if s == "count" {
		return itemSpec{fn: "count"}
	}
	p := strings.IndexByte(s, '(')
	if p < 0 {
		if !isName(s) {
			fail("REQUEST")
		}
		return itemSpec{fn: "key", name: s}
	}
	if s[len(s)-1] != ')' {
		fail("REQUEST")
	}
	fn := s[:p]
	col := s[p+1 : len(s)-1]
	if !isName(col) {
		fail("REQUEST")
	}
	switch fn {
	case "filled", "uniq", "sum", "mean", "min", "max", "median", "dev", "first", "last":
		return itemSpec{fn: fn, name: col}
	}
	if len(fn) > 1 && fn[0] == 'p' && isDigits(fn[1:]) {
		n, ok := parseReqNumber(fn[1:], 100)
		if !ok {
			fail("REQUEST")
		}
		return itemSpec{fn: "pct", name: col, pn: n}
	}
	fail("REQUEST")
	return itemSpec{}
}

func parseItemList(s string) []itemSpec {
	var res []itemSpec
	for _, p := range strings.Split(s, ",") {
		res = append(res, parseItem(p))
	}
	return res
}

func parseNameList(s string) []string {
	parts := strings.Split(s, ",")
	for _, p := range parts {
		if !isName(p) {
			fail("REQUEST")
		}
	}
	return parts
}

func parseSortList(s string, nItems int) []sortSpec {
	var res []sortSpec
	for _, p := range strings.Split(s, ",") {
		desc := false
		if strings.HasPrefix(p, "-") {
			desc = true
			p = p[1:]
		}
		v, ok := parseReqNumber(p, nItems)
		if !ok || v < 1 {
			fail("REQUEST")
		}
		res = append(res, sortSpec{idx: v - 1, desc: desc})
	}
	return res
}

// parseRequest: KEY names SHOW items SORT keys TOP n (KEY, SORT, TOP optional; SHOW required).
func parseRequest(line string) request {
	toks := strings.Split(line, " ")
	var req request
	pos := 0
	if pos < len(toks) && toks[pos] == "KEY" {
		if pos+1 >= len(toks) {
			fail("REQUEST")
		}
		req.keys = parseNameList(toks[pos+1])
		pos += 2
	}
	if pos >= len(toks) || toks[pos] != "SHOW" {
		fail("REQUEST")
	}
	pos++
	if pos >= len(toks) {
		fail("REQUEST")
	}
	req.items = parseItemList(toks[pos])
	pos++
	if pos < len(toks) && toks[pos] == "SORT" {
		pos++
		if pos >= len(toks) {
			fail("REQUEST")
		}
		req.sorts = parseSortList(toks[pos], len(req.items))
		pos++
	}
	if pos < len(toks) && toks[pos] == "TOP" {
		pos++
		if pos >= len(toks) {
			fail("REQUEST")
		}
		v, ok := parseReqNumber(toks[pos], 1000000)
		if !ok || v < 1 {
			fail("REQUEST")
		}
		req.top = v
		pos++
	}
	if pos != len(toks) {
		fail("REQUEST")
	}
	return req
}

// ---------- CSV ----------

// parseCSV returns the records, or bad=true on a CSV error.
// Empty records (empty lines) are skipped.
func parseCSV(s string) ([][]string, bool) {
	var recs [][]string
	n := len(s)
	i := 0
	for i < n {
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
					return nil, true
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
			// what follows the field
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
			// only possible after a closing quote
			return nil, true
		}
		recs = append(recs, fields)
	}
	return recs, false
}

// ---------- numbers ----------

// parseNumber returns the exact value, or nil if the text is not a number.
func parseNumber(s string) *big.Rat {
	t := strings.Trim(s, " ")
	if t == "" {
		return nil
	}
	neg := false
	body := t
	if t[0] == '(' {
		if len(t) < 2 || t[len(t)-1] != ')' {
			return nil
		}
		neg = true
		body = t[1 : len(t)-1]
	} else if t[0] == '-' || t[0] == '+' {
		neg = t[0] == '-'
		body = t[1:]
	}
	pct := false
	if strings.HasSuffix(body, "%") {
		pct = true
		body = body[:len(body)-1]
	}
	intPart := body
	frac := ""
	if d := strings.IndexByte(body, '.'); d >= 0 {
		intPart = body[:d]
		frac = body[d+1:]
		if len(frac) < 1 || len(frac) > 6 || !isDigits(frac) {
			return nil
		}
	}
	var digits string
	if strings.IndexByte(intPart, ',') >= 0 {
		groups := strings.Split(intPart, ",")
		if len(groups[0]) < 1 || len(groups[0]) > 3 {
			return nil
		}
		for _, g := range groups {
			if !isDigits(g) {
				return nil
			}
		}
		for _, g := range groups[1:] {
			if len(g) != 3 {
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
	num, ok := new(big.Int).SetString(digits+frac, 10)
	if !ok {
		return nil
	}
	den := new(big.Int).Exp(big.NewInt(10), big.NewInt(int64(len(frac))), nil)
	r := new(big.Rat).SetFrac(num, den)
	if pct {
		r.Quo(r, big.NewRat(100, 1))
	}
	if neg {
		r.Neg(r)
	}
	return r
}

// formatRat rounds half away from zero to 4 decimals and prints without trailing zeros.
func formatRat(r *big.Rat) string {
	a := new(big.Rat).Abs(r)
	// k = floor(a*10^4 + 1/2) = floor((2*num*10^4 + den) / (2*den))
	num := new(big.Int).Mul(a.Num(), big.NewInt(20000))
	num.Add(num, a.Denom())
	den := new(big.Int).Mul(a.Denom(), big.NewInt(2))
	k := new(big.Int).Quo(num, den)
	if k.Sign() == 0 {
		return "0"
	}
	q := new(big.Int)
	m := new(big.Int)
	q.QuoRem(k, big.NewInt(10000), m)
	s := q.String()
	if m.Sign() != 0 {
		f := fmt.Sprintf("%04d", m.Int64())
		s += "." + strings.TrimRight(f, "0")
	}
	if r.Sign() < 0 {
		s = "-" + s
	}
	return s
}

func sumOf(vals []*big.Rat) *big.Rat {
	s := new(big.Rat)
	for _, v := range vals {
		s.Add(s, v)
	}
	return s
}

func sortRats(v []*big.Rat) {
	sort.Slice(v, func(a, b int) bool { return v[a].Cmp(v[b]) < 0 })
}

// devValue: sample standard deviation (n-1), rounded half away from zero to 4 decimals.
// The sort key is the exact variance.
func devValue(vals []*big.Rat) value {
	n := int64(len(vals))
	s := sumOf(vals)
	q := new(big.Rat)
	for _, x := range vals {
		q.Add(q, new(big.Rat).Mul(x, x))
	}
	numer := new(big.Rat).Mul(new(big.Rat).SetInt64(n), q)
	numer.Sub(numer, new(big.Rat).Mul(s, s))
	variance := numer.Quo(numer, new(big.Rat).SetInt64(n*(n-1)))

	// k = floor(sqrt(V)*10^4 + 1/2) = max K >= 0 with (2K-1)^2 <= 4*10^8*V (K >= 1)
	f := new(big.Int).Mul(variance.Num(), big.NewInt(400000000))
	f.Quo(f, variance.Denom())
	root := new(big.Int).Sqrt(f)
	if root.Bit(0) == 0 {
		root.Sub(root, big.NewInt(1))
	}
	k := new(big.Int)
	if root.Sign() > 0 {
		k.Add(root, big.NewInt(1))
		k.Quo(k, big.NewInt(2))
	}
	disp := new(big.Rat).SetFrac(k, big.NewInt(10000))
	return value{kind: vNum, cmp: variance, disp: disp}
}

// ---------- values ----------

const (
	vMissing = iota
	vNum
	vText
)

type value struct {
	kind int
	cmp  *big.Rat // exact value used for sorting (numbers)
	disp *big.Rat // value printed (numbers)
	txt  string   // text
}

func numVal(r *big.Rat) value {
	return value{kind: vNum, cmp: r, disp: r}
}

func textVal(s string) value {
	return value{kind: vText, txt: s}
}

var rows [][]string
var numCache = map[int][]*big.Rat{}

// numsOf returns, for each row, the number in column col (nil if not a number).
func numsOf(col int) []*big.Rat {
	if v, ok := numCache[col]; ok {
		return v
	}
	res := make([]*big.Rat, len(rows))
	for i := range rows {
		res[i] = parseNumber(rows[i][col])
	}
	numCache[col] = res
	return res
}

func numericValue(it itemSpec, g []int) value {
	ns := numsOf(it.col)
	vals := make([]*big.Rat, 0, len(g))
	for _, i := range g {
		if ns[i] != nil {
			vals = append(vals, ns[i])
		}
	}
	n := len(vals)
	switch it.fn {
	case "sum", "mean":
		if n == 0 {
			return value{}
		}
		s := sumOf(vals)
		if it.fn == "mean" {
			s.Quo(s, new(big.Rat).SetInt64(int64(n)))
		}
		return numVal(s)
	case "min", "max":
		if n == 0 {
			return value{}
		}
		best := vals[0]
		for _, v := range vals[1:] {
			c := v.Cmp(best)
			if (it.fn == "min" && c < 0) || (it.fn == "max" && c > 0) {
				best = v
			}
		}
		return numVal(best)
	case "median":
		if n == 0 {
			return value{}
		}
		sortRats(vals)
		if n%2 == 1 {
			return numVal(vals[n/2])
		}
		m := new(big.Rat).Add(vals[n/2-1], vals[n/2])
		m.Quo(m, big.NewRat(2, 1))
		return numVal(m)
	case "pct":
		if n == 0 {
			return value{}
		}
		sortRats(vals)
		r := (it.pn*n + 99) / 100
		if r < 1 {
			r = 1
		}
		return numVal(vals[r-1])
	case "dev":
		if n < 2 {
			return value{}
		}
		return devValue(vals)
	}
	return value{}
}

func computeValue(it itemSpec, g []int) value {
	switch it.fn {
	case "key":
		return textVal(rows[g[0]][it.col])
	case "count":
		return numVal(new(big.Rat).SetInt64(int64(len(g))))
	case "filled":
		c := 0
		for _, i := range g {
			if rows[i][it.col] != "" {
				c++
			}
		}
		return numVal(new(big.Rat).SetInt64(int64(c)))
	case "uniq":
		seen := make(map[string]struct{})
		for _, i := range g {
			if s := rows[i][it.col]; s != "" {
				seen[s] = struct{}{}
			}
		}
		return numVal(new(big.Rat).SetInt64(int64(len(seen))))
	case "first":
		for _, i := range g {
			if s := rows[i][it.col]; s != "" {
				return textVal(s)
			}
		}
		return value{}
	case "last":
		for k := len(g) - 1; k >= 0; k-- {
			if s := rows[g[k]][it.col]; s != "" {
				return textVal(s)
			}
		}
		return value{}
	}
	return numericValue(it, g)
}

func cmpValues(a, b value) int {
	if a.kind == vText {
		return strings.Compare(a.txt, b.txt)
	}
	return a.cmp.Cmp(b.cmp)
}

// esc escapes newlines, carriage returns, backslashes and pipes.
func esc(s string) string {
	if !strings.ContainsAny(s, "\\|\n\r") {
		return s
	}
	var sb strings.Builder
	for i := 0; i < len(s); i++ {
		switch c := s[i]; c {
		case '\n':
			sb.WriteString(`\n`)
		case '\r':
			sb.WriteString(`\r`)
		case '\\':
			sb.WriteString(`\\`)
		case '|':
			sb.WriteString(`\|`)
		default:
			sb.WriteByte(c)
		}
	}
	return sb.String()
}

func renderValue(v value) string {
	switch v.kind {
	case vNum:
		return formatRat(v.disp)
	case vText:
		return esc(v.txt)
	}
	return "-"
}

// ---------- main ----------

func main() {
	data, _ := io.ReadAll(os.Stdin)
	text := string(data)
	reqLine := text
	rest := ""
	if i := strings.IndexByte(text, '\n'); i >= 0 {
		reqLine = text[:i]
		rest = text[i+1:]
	}
	reqLine = strings.TrimSuffix(reqLine, "\r")
	req := parseRequest(reqLine)

	recs, bad := parseCSV(rest)
	if bad || len(recs) == 0 {
		fail("CSV")
	}

	header := recs[0]
	colOf := make(map[string]int, len(header))
	for j, h := range header {
		name := strings.Trim(h, " ")
		if _, ok := colOf[name]; !ok {
			colOf[name] = j
		}
	}

	keyCols := make([]int, len(req.keys))
	keyNames := make(map[string]bool, len(req.keys))
	for k, name := range req.keys {
		c, ok := colOf[name]
		if !ok {
			fail("COLUMN")
		}
		keyCols[k] = c
		keyNames[name] = true
	}
	for i := range req.items {
		it := &req.items[i]
		switch it.fn {
		case "count":
		case "key":
			if !keyNames[it.name] {
				fail("COLUMN")
			}
			it.col = colOf[it.name]
		default:
			c, ok := colOf[it.name]
			if !ok {
				fail("COLUMN")
			}
			it.col = c
		}
	}

	rows = recs[1:]
	for _, r := range rows {
		if len(r) > len(header) {
			fail("FIELDS")
		}
	}
	for i, r := range rows {
		if len(r) < len(header) {
			full := make([]string, len(header))
			copy(full, r)
			rows[i] = full
		}
	}

	// groups: lists of row indices, in order of first row
	var groups [][]int
	if len(keyCols) == 0 {
		all := make([]int, len(rows))
		for i := range all {
			all[i] = i
		}
		groups = [][]int{all}
	} else {
		index := make(map[string]int)
		for i, r := range rows {
			var sb strings.Builder
			for _, c := range keyCols {
				sb.WriteString(strconv.Itoa(len(r[c])))
				sb.WriteByte(':')
				sb.WriteString(r[c])
			}
			k := sb.String()
			gi, ok := index[k]
			if !ok {
				gi = len(groups)
				index[k] = gi
				groups = append(groups, nil)
			}
			groups[gi] = append(groups[gi], i)
		}
	}

	gv := make([][]value, len(groups))
	for gi, g := range groups {
		row := make([]value, len(req.items))
		for k, it := range req.items {
			row[k] = computeValue(it, g)
		}
		gv[gi] = row
	}

	order := make([]int, len(groups))
	for i := range order {
		order[i] = i
	}
	if len(req.sorts) > 0 {
		sort.SliceStable(order, func(x, y int) bool {
			a := gv[order[x]]
			b := gv[order[y]]
			for _, sk := range req.sorts {
				va, vb := a[sk.idx], b[sk.idx]
				if va.kind == vMissing && vb.kind == vMissing {
					continue
				}
				if va.kind == vMissing {
					return false // missing comes last
				}
				if vb.kind == vMissing {
					return true
				}
				c := cmpValues(va, vb)
				if sk.desc {
					c = -c
				}
				if c != 0 {
					return c < 0
				}
			}
			return false
		})
	}

	limit := len(order)
	if req.top > 0 && req.top < limit {
		limit = req.top
	}
	w := bufio.NewWriter(os.Stdout)
	for _, gi := range order[:limit] {
		parts := make([]string, len(req.items))
		for k := range req.items {
			parts[k] = renderValue(gv[gi][k])
		}
		w.WriteString(strings.Join(parts, "|"))
		w.WriteByte('\n')
	}
	w.Flush()
}
