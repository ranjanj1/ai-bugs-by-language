package main

import (
	"bufio"
	"math/big"
	"os"
	"sort"
	"strings"
)

// account holds one account. The big.Int values are never mutated in place,
// only replaced, so a shallow copy of the account map is a valid snapshot.
type account struct {
	cur   string   // currency code
	limit *big.Int // in smallest units of cur, >= 0
	bal   *big.Int // in smallest units of cur
}

type state struct {
	curs  map[string]int         // currency code -> decimals
	accs  map[string]account     // account name -> account
	rates map[[2]string]*big.Rat // {from, to} -> rate
}

func newState() *state {
	return &state{
		curs:  map[string]int{},
		accs:  map[string]account{},
		rates: map[[2]string]*big.Rat{},
	}
}

func (s *state) clone() *state {
	n := &state{
		curs:  make(map[string]int, len(s.curs)),
		accs:  make(map[string]account, len(s.accs)),
		rates: make(map[[2]string]*big.Rat, len(s.rates)),
	}
	for k, v := range s.curs {
		n.curs[k] = v
	}
	for k, v := range s.accs {
		n.accs[k] = v
	}
	for k, v := range s.rates {
		n.rates[k] = v
	}
	return n
}

var (
	st    *state
	stack []*state
)

// ---------- syntax helpers ----------

func isDigits(s string) bool {
	if len(s) == 0 {
		return false
	}
	for i := 0; i < len(s); i++ {
		if s[i] < '0' || s[i] > '9' {
			return false
		}
	}
	return true
}

func isName(s string) bool {
	if len(s) < 1 || len(s) > 12 {
		return false
	}
	for i := 0; i < len(s); i++ {
		c := s[i]
		if !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
			return false
		}
	}
	return true
}

func isCode(s string) bool {
	if len(s) != 3 {
		return false
	}
	for i := 0; i < 3; i++ {
		if s[i] < 'A' || s[i] > 'Z' {
			return false
		}
	}
	return true
}

// parseDec checks the form digits[.digits] and returns the two parts.
func parseDec(s string) (string, string, bool) {
	dot := strings.IndexByte(s, '.')
	if dot < 0 {
		return s, "", isDigits(s)
	}
	ip, fp := s[:dot], s[dot+1:]
	return ip, fp, isDigits(ip) && isDigits(fp)
}

func pow10(n int) *big.Int {
	return new(big.Int).Exp(big.NewInt(10), big.NewInt(int64(n)), nil)
}

// decRat builds the exact rational value of ip.fp (optionally negated).
func decRat(ip, fp string, neg bool) *big.Rat {
	n, _ := new(big.Int).SetString(ip+fp, 10)
	if neg {
		n.Neg(n)
	}
	return new(big.Rat).SetFrac(n, pow10(len(fp)))
}

// amountUnits converts a syntactically valid amount to smallest units of a
// currency with dec decimals. ok is false if the amount is not valid for it.
func amountUnits(s string, dec int) (*big.Int, bool) {
	ip, fp, _ := parseDec(s)
	fp = strings.TrimRight(fp, "0")
	if len(fp) > dec {
		return nil, false
	}
	u, ok := new(big.Int).SetString(ip+fp+strings.Repeat("0", dec-len(fp)), 10)
	return u, ok
}

// roundHalfEven rounds a rational to an integer, ties to the even integer.
func roundHalfEven(r *big.Rat) *big.Int {
	n := r.Num()
	d := r.Denom()
	q := new(big.Int)
	m := new(big.Int)
	q.DivMod(n, d, m) // Euclidean: m in [0, d), q = floor(n/d)
	c := new(big.Int).Lsh(m, 1).Cmp(d)
	switch {
	case c < 0:
		return q
	case c > 0:
		return q.Add(q, big.NewInt(1))
	}
	if new(big.Int).Mod(q, big.NewInt(2)).Sign() == 0 {
		return q
	}
	return q.Add(q, big.NewInt(1))
}

// convert moves units of a currency with da decimals into a currency with db
// decimals using rate (multiply if direct, divide otherwise), rounded.
func convert(u *big.Int, da, db int, rate *big.Rat, direct bool) *big.Int {
	num := new(big.Int).Set(u)
	den := big.NewInt(1)
	if db >= da {
		num.Mul(num, pow10(db-da))
	} else {
		den.Mul(den, pow10(da-db))
	}
	rn, rd := rate.Num(), rate.Denom()
	if direct {
		num.Mul(num, rn)
		den.Mul(den, rd)
	} else {
		num.Mul(num, rd)
		den.Mul(den, rn)
	}
	return roundHalfEven(new(big.Rat).SetFrac(num, den))
}

// fmtAmt prints units with exactly dec decimals.
func fmtAmt(u *big.Int, dec int) string {
	neg := u.Sign() < 0
	s := new(big.Int).Abs(u).String()
	if dec > 0 {
		for len(s) < dec+1 {
			s = "0" + s
		}
		s = s[:len(s)-dec] + "." + s[len(s)-dec:]
	}
	if neg {
		s = "-" + s
	}
	return s
}

func addBal(name string, delta *big.Int) {
	a := st.accs[name]
	a.bal = new(big.Int).Add(a.bal, delta)
	st.accs[name] = a
}

// ---------- commands ----------
// Each command returns (output, errReason). errReason "" means success.

func cmdCur(f []string) (string, string) {
	if len(f) != 3 {
		return "", "SYNTAX"
	}
	code, ds := f[1], f[2]
	if !isCode(code) || len(ds) != 1 || ds[0] < '0' || ds[0] > '8' {
		return "", "SYNTAX"
	}
	if _, ok := st.curs[code]; ok {
		return "", "EXISTS"
	}
	st.curs[code] = int(ds[0] - '0')
	return "", ""
}

func cmdAcc(f []string) (string, string) {
	if len(f) != 3 && len(f) != 4 {
		return "", "SYNTAX"
	}
	name, code := f[1], f[2]
	limStr := "0"
	if len(f) == 4 {
		limStr = f[3]
	}
	if _, _, ok := parseDec(limStr); !ok || !isName(name) || !isCode(code) {
		return "", "SYNTAX"
	}
	if _, ok := st.accs[name]; ok {
		return "", "EXISTS"
	}
	dec, ok := st.curs[code]
	if !ok {
		return "", "UNKNOWN"
	}
	lim, valid := amountUnits(limStr, dec)
	if !valid {
		return "", "AMOUNT"
	}
	st.accs[name] = account{cur: code, limit: lim, bal: new(big.Int)}
	return "", ""
}

func cmdRate(f []string) (string, string) {
	if len(f) != 4 {
		return "", "SYNTAX"
	}
	from, to, rs := f[1], f[2], f[3]
	if !isCode(from) || !isCode(to) {
		return "", "SYNTAX"
	}
	ip, fp, ok := parseDec(rs)
	if !ok || len(fp) > 20 {
		return "", "SYNTAX"
	}
	r := decRat(ip, fp, false)
	if r.Sign() <= 0 {
		return "", "SYNTAX"
	}
	if _, ok := st.curs[from]; !ok {
		return "", "UNKNOWN"
	}
	if _, ok := st.curs[to]; !ok {
		return "", "UNKNOWN"
	}
	st.rates[[2]string{from, to}] = r
	return "", ""
}

func cmdDep(f []string) (string, string) {
	if len(f) != 3 {
		return "", "SYNTAX"
	}
	name, as := f[1], f[2]
	if _, _, ok := parseDec(as); !ok || !isName(name) {
		return "", "SYNTAX"
	}
	a, ok := st.accs[name]
	if !ok {
		return "", "UNKNOWN"
	}
	u, valid := amountUnits(as, st.curs[a.cur])
	if !valid || u.Sign() == 0 {
		return "", "AMOUNT"
	}
	addBal(name, u)
	return "", ""
}

func cmdWd(f []string) (string, string) {
	if len(f) != 3 {
		return "", "SYNTAX"
	}
	name, as := f[1], f[2]
	if _, _, ok := parseDec(as); !ok || !isName(name) {
		return "", "SYNTAX"
	}
	a, ok := st.accs[name]
	if !ok {
		return "", "UNKNOWN"
	}
	u, valid := amountUnits(as, st.curs[a.cur])
	if !valid || u.Sign() == 0 {
		return "", "AMOUNT"
	}
	after := new(big.Int).Sub(a.bal, u)
	if new(big.Int).Add(after, a.limit).Sign() < 0 {
		return "", "FUNDS"
	}
	addBal(name, new(big.Int).Neg(u))
	return "", ""
}

func cmdXfer(f []string) (string, string) {
	if len(f) != 4 {
		return "", "SYNTAX"
	}
	an, bn, as := f[1], f[2], f[3]
	if _, _, ok := parseDec(as); !ok || !isName(an) || !isName(bn) {
		return "", "SYNTAX"
	}
	a, okA := st.accs[an]
	b, okB := st.accs[bn]
	if !okA || !okB {
		return "", "UNKNOWN"
	}
	var rate *big.Rat
	direct := false
	if a.cur != b.cur {
		if r, ok := st.rates[[2]string{a.cur, b.cur}]; ok {
			rate, direct = r, true
		} else if r, ok := st.rates[[2]string{b.cur, a.cur}]; ok {
			rate = r
		} else {
			return "", "NORATE"
		}
	}
	u, valid := amountUnits(as, st.curs[a.cur])
	if !valid || u.Sign() == 0 {
		return "", "AMOUNT"
	}
	after := new(big.Int).Sub(a.bal, u)
	if new(big.Int).Add(after, a.limit).Sign() < 0 {
		return "", "FUNDS"
	}
	cv := u
	if a.cur != b.cur {
		cv = convert(u, st.curs[a.cur], st.curs[b.cur], rate, direct)
	}
	addBal(an, new(big.Int).Neg(u))
	addBal(bn, cv)
	return "", ""
}

func cmdSplit(f []string) (string, string) {
	if len(f) < 4 {
		return "", "SYNTAX"
	}
	an, as := f[1], f[2]
	if _, _, ok := parseDec(as); !ok || !isName(an) {
		return "", "SYNTAX"
	}
	n := len(f) - 3
	names := make([]string, n)
	ws := make([]*big.Int, n)
	for i, p := range f[3:] {
		c := strings.IndexByte(p, ':')
		if c < 0 {
			return "", "SYNTAX"
		}
		bn, wstr := p[:c], p[c+1:]
		if !isName(bn) || !isDigits(wstr) || len(wstr) > 12 {
			return "", "SYNTAX"
		}
		w, _ := new(big.Int).SetString(wstr, 10)
		names[i] = bn
		ws[i] = w
	}
	a, ok := st.accs[an]
	if !ok {
		return "", "UNKNOWN"
	}
	for _, bn := range names {
		if _, ok := st.accs[bn]; !ok {
			return "", "UNKNOWN"
		}
	}
	for _, bn := range names {
		if st.accs[bn].cur != a.cur {
			return "", "CURRENCY"
		}
	}
	t, valid := amountUnits(as, st.curs[a.cur])
	if !valid || t.Sign() == 0 {
		return "", "AMOUNT"
	}
	W := new(big.Int)
	for _, w := range ws {
		W.Add(W, w)
	}
	if W.Sign() == 0 {
		return "", "WEIGHT"
	}
	after := new(big.Int).Sub(a.bal, t)
	if new(big.Int).Add(after, a.limit).Sign() < 0 {
		return "", "FUNDS"
	}

	// Floor shares and remainders (remainder/W is the fractional part).
	q := make([]*big.Int, n)
	r := make([]*big.Int, n)
	sumQ := new(big.Int)
	for i, w := range ws {
		prod := new(big.Int).Mul(t, w)
		q[i] = new(big.Int)
		r[i] = new(big.Int)
		q[i].DivMod(prod, W, r[i])
		sumQ.Add(sumQ, q[i])
	}
	left := new(big.Int).Sub(t, sumQ).Int64() // always < n
	idx := make([]int, n)
	for i := range idx {
		idx[i] = i
	}
	// Largest remainder first; equal remainders keep listing order.
	sort.SliceStable(idx, func(x, y int) bool {
		return r[idx[x]].Cmp(r[idx[y]]) > 0
	})
	share := make([]*big.Int, n)
	for i := range share {
		share[i] = new(big.Int).Set(q[i])
	}
	for k := int64(0); k < left && k < int64(n); k++ {
		share[idx[k]].Add(share[idx[k]], big.NewInt(1))
	}

	addBal(an, new(big.Int).Neg(t))
	for i, bn := range names {
		addBal(bn, share[i])
	}
	return "", ""
}

func cmdInt(f []string) (string, string) {
	if len(f) != 3 {
		return "", "SYNTAX"
	}
	name, ps := f[1], f[2]
	if !isName(name) {
		return "", "SYNTAX"
	}
	neg := strings.HasPrefix(ps, "-")
	body := ps
	if neg {
		body = ps[1:]
	}
	ip, fp, ok := parseDec(body)
	if !ok || len(fp) > 10 {
		return "", "SYNTAX"
	}
	p := decRat(ip, fp, neg)
	a, ok := st.accs[name]
	if !ok {
		return "", "UNKNOWN"
	}
	x := new(big.Rat).SetFrac(
		new(big.Int).Mul(a.bal, p.Num()),
		new(big.Int).Mul(p.Denom(), big.NewInt(100)),
	)
	addBal(name, roundHalfEven(x))
	return "", ""
}

func cmdBal(f []string) (string, string) {
	if len(f) != 2 || !isName(f[1]) {
		return "", "SYNTAX"
	}
	a, ok := st.accs[f[1]]
	if !ok {
		return "", "UNKNOWN"
	}
	return fmtAmt(a.bal, st.curs[a.cur]), ""
}

func cmdTotal(f []string) (string, string) {
	if len(f) != 2 || !isCode(f[1]) {
		return "", "SYNTAX"
	}
	dec, ok := st.curs[f[1]]
	if !ok {
		return "", "UNKNOWN"
	}
	sum := new(big.Int)
	for _, a := range st.accs {
		if a.cur == f[1] {
			sum.Add(sum, a.bal)
		}
	}
	return fmtAmt(sum, dec), ""
}

func process(f []string) (string, string) {
	if len(f) == 0 {
		return "", "SYNTAX"
	}
	switch f[0] {
	case "CUR":
		return cmdCur(f)
	case "ACC":
		return cmdAcc(f)
	case "RATE":
		return cmdRate(f)
	case "DEP":
		return cmdDep(f)
	case "WD":
		return cmdWd(f)
	case "XFER":
		return cmdXfer(f)
	case "SPLIT":
		return cmdSplit(f)
	case "INT":
		return cmdInt(f)
	case "BAL":
		return cmdBal(f)
	case "TOTAL":
		return cmdTotal(f)
	case "BEGIN":
		if len(f) != 1 {
			return "", "SYNTAX"
		}
		stack = append(stack, st.clone())
		return "", ""
	case "ROLLBACK":
		if len(f) != 1 {
			return "", "SYNTAX"
		}
		if len(stack) == 0 {
			return "", "UNKNOWN"
		}
		top := len(stack) - 1
		st = stack[top]
		stack = stack[:top]
		return "", ""
	case "COMMIT":
		if len(f) != 1 {
			return "", "SYNTAX"
		}
		if len(stack) == 0 {
			return "", "UNKNOWN"
		}
		stack = stack[:len(stack)-1]
		return "", ""
	}
	return "", "SYNTAX"
}

func main() {
	st = newState()
	w := bufio.NewWriterSize(os.Stdout, 1<<16)
	defer w.Flush()

	sc := bufio.NewScanner(os.Stdin)
	sc.Buffer(make([]byte, 1<<20), 1<<28)
	for sc.Scan() {
		line := strings.TrimSuffix(sc.Text(), "\r")
		if line == "" {
			continue
		}
		out, e := process(strings.Split(line, " "))
		switch {
		case e != "":
			w.WriteString("ERR " + e + "\n")
		case out != "":
			w.WriteString(out + "\n")
		default:
			w.WriteString("OK\n")
		}
	}
}
