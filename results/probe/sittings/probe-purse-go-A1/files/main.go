package main

import (
	"bufio"
	"math/big"
	"os"
	"sort"
	"strings"
)

const (
	rateDecimals    = 20
	percentDecimals = 10
)

// Balances are treated as immutable big.Ints: every change stores a new value.
type account struct {
	cur   string
	bal   *big.Int
	limit *big.Int
}

type target struct {
	name   string
	weight *big.Int
}

var (
	currencies = map[string]int{}
	accounts   = map[string]*account{}
	rates      = map[[2]string]*big.Int{}
	undoLog    []func()
	marks      []int
)

func record(f func()) {
	if len(marks) > 0 {
		undoLog = append(undoLog, f)
	}
}

func setBal(a *account, v *big.Int) {
	old := a.bal
	record(func() { a.bal = old })
	a.bal = v
}

func pow10(n int) *big.Int {
	return new(big.Int).Exp(big.NewInt(10), big.NewInt(int64(n)), nil)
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

func isName(s string) bool {
	if len(s) < 1 || len(s) > 12 {
		return false
	}
	for i := 0; i < len(s); i++ {
		c := s[i]
		if !(c >= '0' && c <= '9' || c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z') {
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

// splitNum splits an unsigned decimal into its integer and fraction digits.
func splitNum(s string) (ip, fp string, ok bool) {
	ip, fp, dot := strings.Cut(s, ".")
	if !isDigits(ip) || (dot && !isDigits(fp)) {
		return "", "", false
	}
	return ip, fp, true
}

func isAmount(s string) bool {
	_, _, ok := splitNum(s)
	return ok
}

// scaled returns the number (ip.fp) * 10^d; len(fp) must be at most d.
func scaled(ip, fp string, d int) *big.Int {
	v, _ := new(big.Int).SetString(ip+fp+strings.Repeat("0", d-len(fp)), 10)
	return v
}

// toUnits converts a syntactically correct amount to smallest units.
func toUnits(s string, d int) (*big.Int, bool) {
	ip, fp, _ := splitNum(s)
	fp = strings.TrimRight(fp, "0")
	if len(fp) > d {
		return nil, false
	}
	return scaled(ip, fp, d), true
}

// posUnits is toUnits that also rejects zero.
func posUnits(s string, d int) (*big.Int, bool) {
	v, ok := toUnits(s, d)
	if !ok || v.Sign() == 0 {
		return nil, false
	}
	return v, true
}

// parseFixed parses a decimal with at most d decimals, scaled by 10^d.
func parseFixed(s string, d int) (*big.Int, bool) {
	ip, fp, ok := splitNum(s)
	if !ok || len(fp) > d {
		return nil, false
	}
	return scaled(ip, fp, d), true
}

// divRound computes n/d rounded half-even, d > 0.
func divRound(n, d *big.Int) *big.Int {
	q, r := new(big.Int).QuoRem(new(big.Int).Abs(n), d, new(big.Int))
	r.Lsh(r, 1)
	c := r.Cmp(d)
	if c > 0 || (c == 0 && q.Bit(0) == 1) {
		q.Add(q, big.NewInt(1))
	}
	if n.Sign() < 0 {
		q.Neg(q)
	}
	return q
}

func format(v *big.Int, d int) string {
	s := new(big.Int).Abs(v).String()
	if d > 0 {
		if len(s) <= d {
			s = strings.Repeat("0", d+1-len(s)) + s
		}
		s = s[:len(s)-d] + "." + s[len(s)-d:]
	}
	if v.Sign() < 0 {
		s = "-" + s
	}
	return s
}

// take returns the balance after removing amt, and whether that is allowed.
func take(a *account, amt *big.Int) (*big.Int, bool) {
	nb := new(big.Int).Sub(a.bal, amt)
	if new(big.Int).Add(nb, a.limit).Sign() < 0 {
		return nil, false
	}
	return nb, true
}

const (
	ok           = "OK"
	errSyntax    = "ERR SYNTAX"
	errExists    = "ERR EXISTS"
	errUnknown   = "ERR UNKNOWN"
	errCurrency  = "ERR CURRENCY"
	errNoRate    = "ERR NORATE"
	errAmount    = "ERR AMOUNT"
	errWeight    = "ERR WEIGHT"
	errFunds     = "ERR FUNDS"
	maxWeightLen = 12
)

func doCur(f []string) string {
	if len(f) != 3 || !isCode(f[1]) || len(f[2]) != 1 || f[2][0] < '0' || f[2][0] > '8' {
		return errSyntax
	}
	code := f[1]
	if _, found := currencies[code]; found {
		return errExists
	}
	currencies[code] = int(f[2][0] - '0')
	record(func() { delete(currencies, code) })
	return ok
}

func doAcc(f []string) string {
	if len(f) != 3 && len(f) != 4 {
		return errSyntax
	}
	if !isName(f[1]) || !isCode(f[2]) || (len(f) == 4 && !isAmount(f[3])) {
		return errSyntax
	}
	name := f[1]
	if _, found := accounts[name]; found {
		return errExists
	}
	d, found := currencies[f[2]]
	if !found {
		return errUnknown
	}
	limit := new(big.Int)
	if len(f) == 4 {
		v, valid := toUnits(f[3], d)
		if !valid {
			return errAmount
		}
		limit = v
	}
	accounts[name] = &account{cur: f[2], bal: new(big.Int), limit: limit}
	record(func() { delete(accounts, name) })
	return ok
}

func doRate(f []string) string {
	if len(f) != 4 || !isCode(f[1]) || !isCode(f[2]) {
		return errSyntax
	}
	r, valid := parseFixed(f[3], rateDecimals)
	if !valid || r.Sign() == 0 {
		return errSyntax
	}
	if _, found := currencies[f[1]]; !found {
		return errUnknown
	}
	if _, found := currencies[f[2]]; !found {
		return errUnknown
	}
	key := [2]string{f[1], f[2]}
	old, had := rates[key]
	record(func() {
		if had {
			rates[key] = old
		} else {
			delete(rates, key)
		}
	})
	rates[key] = r
	return ok
}

func doDepWd(f []string) string {
	if len(f) != 3 || !isName(f[1]) || !isAmount(f[2]) {
		return errSyntax
	}
	a, found := accounts[f[1]]
	if !found {
		return errUnknown
	}
	amt, valid := posUnits(f[2], currencies[a.cur])
	if !valid {
		return errAmount
	}
	if f[0] == "DEP" {
		setBal(a, new(big.Int).Add(a.bal, amt))
		return ok
	}
	nb, enough := take(a, amt)
	if !enough {
		return errFunds
	}
	setBal(a, nb)
	return ok
}

func doXfer(f []string) string {
	if len(f) != 4 || !isName(f[1]) || !isName(f[2]) || !isAmount(f[3]) {
		return errSyntax
	}
	a, foundA := accounts[f[1]]
	b, foundB := accounts[f[2]]
	if !foundA || !foundB {
		return errUnknown
	}
	var direct, inverse *big.Int
	if a.cur != b.cur {
		direct = rates[[2]string{a.cur, b.cur}]
		inverse = rates[[2]string{b.cur, a.cur}]
		if direct == nil && inverse == nil {
			return errNoRate
		}
	}
	da, db := currencies[a.cur], currencies[b.cur]
	amt, valid := posUnits(f[3], da)
	if !valid {
		return errAmount
	}
	nb, enough := take(a, amt)
	if !enough {
		return errFunds
	}
	got := amt
	if a.cur != b.cur {
		if direct != nil {
			n := new(big.Int).Mul(amt, direct)
			n.Mul(n, pow10(db))
			got = divRound(n, pow10(da+rateDecimals))
		} else {
			n := new(big.Int).Mul(amt, pow10(db+rateDecimals))
			got = divRound(n, new(big.Int).Mul(inverse, pow10(da)))
		}
	}
	setBal(a, nb)
	setBal(b, new(big.Int).Add(b.bal, got))
	return ok
}

func doSplit(f []string) string {
	if len(f) < 4 || !isName(f[1]) || !isAmount(f[2]) {
		return errSyntax
	}
	targets := make([]target, 0, len(f)-3)
	sum := new(big.Int)
	for _, s := range f[3:] {
		name, w, colon := strings.Cut(s, ":")
		if !colon || !isName(name) || !isDigits(w) || len(w) > maxWeightLen {
			return errSyntax
		}
		v, _ := new(big.Int).SetString(w, 10)
		targets = append(targets, target{name, v})
		sum.Add(sum, v)
	}
	a, found := accounts[f[1]]
	if !found {
		return errUnknown
	}
	for _, t := range targets {
		if _, found := accounts[t.name]; !found {
			return errUnknown
		}
	}
	for _, t := range targets {
		if accounts[t.name].cur != a.cur {
			return errCurrency
		}
	}
	amt, valid := posUnits(f[2], currencies[a.cur])
	if !valid {
		return errAmount
	}
	if sum.Sign() == 0 {
		return errWeight
	}
	nb, enough := take(a, amt)
	if !enough {
		return errFunds
	}
	n := len(targets)
	shares := make([]*big.Int, n)
	rems := make([]*big.Int, n)
	order := make([]int, n)
	left := new(big.Int).Set(amt)
	for i, t := range targets {
		p := new(big.Int).Mul(amt, t.weight)
		shares[i], rems[i] = new(big.Int).QuoRem(p, sum, new(big.Int))
		left.Sub(left, shares[i])
		order[i] = i
	}
	sort.SliceStable(order, func(x, y int) bool {
		return rems[order[x]].Cmp(rems[order[y]]) > 0
	})
	// The leftover is always smaller than the number of nonzero remainders.
	for i := 0; i < int(left.Int64()); i++ {
		s := shares[order[i]]
		s.Add(s, big.NewInt(1))
	}
	setBal(a, nb)
	for i, t := range targets {
		b := accounts[t.name]
		setBal(b, new(big.Int).Add(b.bal, shares[i]))
	}
	return ok
}

func doInt(f []string) string {
	if len(f) != 3 || !isName(f[1]) {
		return errSyntax
	}
	s, neg := strings.CutPrefix(f[2], "-")
	p, valid := parseFixed(s, percentDecimals)
	if !valid {
		return errSyntax
	}
	if neg {
		p.Neg(p)
	}
	a, found := accounts[f[1]]
	if !found {
		return errUnknown
	}
	interest := divRound(new(big.Int).Mul(a.bal, p), pow10(percentDecimals+2))
	setBal(a, new(big.Int).Add(a.bal, interest))
	return ok
}

func doBal(f []string) string {
	if len(f) != 2 || !isName(f[1]) {
		return errSyntax
	}
	a, found := accounts[f[1]]
	if !found {
		return errUnknown
	}
	return format(a.bal, currencies[a.cur])
}

func doTotal(f []string) string {
	if len(f) != 2 || !isCode(f[1]) {
		return errSyntax
	}
	d, found := currencies[f[1]]
	if !found {
		return errUnknown
	}
	sum := new(big.Int)
	for _, a := range accounts {
		if a.cur == f[1] {
			sum.Add(sum, a.bal)
		}
	}
	return format(sum, d)
}

func doTx(f []string) string {
	if len(f) != 1 {
		return errSyntax
	}
	if f[0] == "BEGIN" {
		marks = append(marks, len(undoLog))
		return ok
	}
	if len(marks) == 0 {
		return errUnknown
	}
	mark := marks[len(marks)-1]
	marks = marks[:len(marks)-1]
	if f[0] == "ROLLBACK" {
		for i := len(undoLog) - 1; i >= mark; i-- {
			undoLog[i]()
		}
		undoLog = undoLog[:mark]
	} else if len(marks) == 0 {
		undoLog = nil
	}
	return ok
}

func run(line string) string {
	f := strings.Split(line, " ")
	switch f[0] {
	case "CUR":
		return doCur(f)
	case "ACC":
		return doAcc(f)
	case "RATE":
		return doRate(f)
	case "DEP", "WD":
		return doDepWd(f)
	case "XFER":
		return doXfer(f)
	case "SPLIT":
		return doSplit(f)
	case "INT":
		return doInt(f)
	case "BAL":
		return doBal(f)
	case "TOTAL":
		return doTotal(f)
	case "BEGIN", "COMMIT", "ROLLBACK":
		return doTx(f)
	}
	return errSyntax
}

func main() {
	in := bufio.NewReaderSize(os.Stdin, 1<<16)
	out := bufio.NewWriter(os.Stdout)
	defer out.Flush()
	for {
		line, err := in.ReadString('\n')
		line = strings.TrimSuffix(line, "\n")
		line = strings.TrimSuffix(line, "\r")
		if line != "" {
			out.WriteString(run(line))
			out.WriteByte('\n')
		}
		if err != nil {
			return
		}
	}
}
