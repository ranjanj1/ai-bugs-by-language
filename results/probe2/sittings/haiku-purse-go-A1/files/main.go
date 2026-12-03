package main

import (
	"bufio"
	"math/big"
	"os"
	"sort"
	"strings"
)

const (
	errSyntax   = "ERR SYNTAX"
	errExists   = "ERR EXISTS"
	errUnknown  = "ERR UNKNOWN"
	errCurrency = "ERR CURRENCY"
	errNoRate   = "ERR NORATE"
	errAmount   = "ERR AMOUNT"
	errWeight   = "ERR WEIGHT"
	errFunds    = "ERR FUNDS"
)

// Account balances and limits are stored as integers in the smallest
// units of the account's currency.
type Account struct {
	cur   string
	limit *big.Int // >= 0, units of cur
	bal   *big.Int // units of cur
}

type rateKey struct {
	from, to string
}

var (
	currencies = map[string]int{} // code -> decimals
	accounts   = map[string]*Account{}
	rates      = map[rateKey]*big.Rat{}
	journal    []func() // undo log, only written while a transaction is open
	marks      []int    // journal length at each open BEGIN
)

var (
	bigOne     = big.NewInt(1)
	bigHundred = big.NewRat(100, 1)
)

// ---------- undo log ----------

func logging() bool {
	return len(marks) > 0
}

// Every mutation goes through these helpers. Values are never modified in
// place: a new big.Int is always stored, so saved old pointers stay valid.

func setBal(acc *Account, v *big.Int) {
	if logging() {
		old := acc.bal
		journal = append(journal, func() { acc.bal = old })
	}
	acc.bal = v
}

func addCurrency(code string, dec int) {
	if logging() {
		journal = append(journal, func() { delete(currencies, code) })
	}
	currencies[code] = dec
}

func addAccount(name string, acc *Account) {
	if logging() {
		journal = append(journal, func() { delete(accounts, name) })
	}
	accounts[name] = acc
}

func setRate(k rateKey, r *big.Rat) {
	if logging() {
		old, existed := rates[k]
		journal = append(journal, func() {
			if existed {
				rates[k] = old
			} else {
				delete(rates, k)
			}
		})
	}
	rates[k] = r
}

func rollbackTo(mark int) {
	for i := len(journal) - 1; i >= mark; i-- {
		journal[i]()
	}
	journal = journal[:mark]
}

// ---------- syntax helpers ----------

func allDigits(s string) bool {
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
		if !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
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

// splitDecimal checks the form digits[.digits] where a dot needs digits on
// both sides. It returns the integer part, the fraction part and whether the
// form is valid.
func splitDecimal(s string) (string, string, bool) {
	dot := strings.IndexByte(s, '.')
	if dot < 0 {
		return s, "", allDigits(s)
	}
	ip, fp := s[:dot], s[dot+1:]
	return ip, fp, allDigits(ip) && allDigits(fp)
}

func isAmountSyntax(s string) bool {
	_, _, ok := splitDecimal(s)
	return ok
}

// Percent: optional leading minus, then a decimal with at most 10 decimals.
func isPercentSyntax(s string) bool {
	s = strings.TrimPrefix(s, "-")
	_, fp, ok := splitDecimal(s)
	return ok && len(fp) <= 10
}

// Rate: a decimal with at most 20 decimals, greater than 0.
func parseRate(s string) (*big.Rat, bool) {
	_, fp, ok := splitDecimal(s)
	if !ok || len(fp) > 20 {
		return nil, false
	}
	r, ok := new(big.Rat).SetString(s)
	if !ok || r.Sign() <= 0 {
		return nil, false
	}
	return r, true
}

func isWeight(s string) bool {
	return len(s) >= 1 && len(s) <= 12 && allDigits(s)
}

// parseAmount converts a string with valid syntax into units of a currency
// with dec decimals. It fails if the amount has more significant decimals
// than the currency allows.
func parseAmount(s string, dec int) (*big.Int, bool) {
	ip, fp, _ := splitDecimal(s)
	fp = strings.TrimRight(fp, "0")
	if len(fp) > dec {
		return nil, false
	}
	v, ok := new(big.Int).SetString(ip+fp+strings.Repeat("0", dec-len(fp)), 10)
	if !ok {
		return nil, false
	}
	return v, true
}

// formatAmount prints units with exactly dec decimals.
func formatAmount(v *big.Int, dec int) string {
	s := new(big.Int).Abs(v).String()
	if dec > 0 {
		for len(s) <= dec {
			s = "0" + s
		}
		s = s[:len(s)-dec] + "." + s[len(s)-dec:]
	}
	if v.Sign() < 0 {
		s = "-" + s
	}
	return s
}

func pow10(n int) *big.Int {
	return new(big.Int).Exp(big.NewInt(10), big.NewInt(int64(n)), nil)
}

// roundHalfEven rounds to the nearest integer, ties to the even integer.
func roundHalfEven(r *big.Rat) *big.Int {
	num, den := r.Num(), r.Denom()
	q, m := new(big.Int), new(big.Int)
	q.DivMod(num, den, m) // Euclidean: den > 0, so q = floor(num/den), 0 <= m < den
	c := new(big.Int).Lsh(m, 1).Cmp(den)
	if c > 0 || (c == 0 && q.Bit(0) == 1) {
		q.Add(q, bigOne)
	}
	return q
}

// convert moves u units of a currency with dA decimals into units of a
// currency with dB decimals. If divide is false the rate is multiplied in,
// otherwise it is divided in. The result is rounded half-even.
func convert(u *big.Int, dA, dB int, rate *big.Rat, divide bool) *big.Int {
	r := new(big.Rat).SetInt(u)
	if divide {
		r.Quo(r, rate)
	} else {
		r.Mul(r, rate)
	}
	shift := dB - dA
	if shift >= 0 {
		r.Mul(r, new(big.Rat).SetInt(pow10(shift)))
	} else {
		r.Quo(r, new(big.Rat).SetInt(pow10(-shift)))
	}
	return roundHalfEven(r)
}

// computeShares splits u among weights w (total must be their sum and > 0).
// Each share is rounded down; leftover units go one each to the entries with
// the largest fractional parts, ties to the entry listed first.
func computeShares(u *big.Int, w []*big.Int, total *big.Int) []*big.Int {
	n := len(w)
	shares := make([]*big.Int, n)
	rems := make([]*big.Int, n)
	sum := new(big.Int)
	for i := range w {
		p := new(big.Int).Mul(u, w[i])
		q, r := new(big.Int), new(big.Int)
		q.QuoRem(p, total, r)
		shares[i], rems[i] = q, r
		sum.Add(sum, q)
	}
	left := int(new(big.Int).Sub(u, sum).Int64()) // always 0 <= left < n
	idx := make([]int, n)
	for i := range idx {
		idx[i] = i
	}
	sort.SliceStable(idx, func(x, y int) bool {
		return rems[idx[x]].Cmp(rems[idx[y]]) > 0
	})
	for k := 0; k < left; k++ {
		j := idx[k]
		shares[j] = new(big.Int).Add(shares[j], bigOne)
	}
	return shares
}

// ---------- commands ----------

func process(f []string) string {
	switch f[0] {
	case "CUR":
		return cmdCur(f)
	case "ACC":
		return cmdAcc(f)
	case "RATE":
		return cmdRate(f)
	case "DEP":
		return cmdMove(f, false)
	case "WD":
		return cmdMove(f, true)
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
		return cmdBegin(f)
	case "ROLLBACK":
		return cmdRollback(f)
	case "COMMIT":
		return cmdCommit(f)
	}
	return errSyntax
}

func cmdCur(f []string) string {
	if len(f) != 3 || !isCode(f[1]) || len(f[2]) != 1 || f[2][0] < '0' || f[2][0] > '8' {
		return errSyntax
	}
	code := f[1]
	if _, ok := currencies[code]; ok {
		return errExists
	}
	addCurrency(code, int(f[2][0]-'0'))
	return "OK"
}

func cmdAcc(f []string) string {
	if (len(f) != 3 && len(f) != 4) || !isName(f[1]) || !isCode(f[2]) {
		return errSyntax
	}
	hasLimit := len(f) == 4
	if hasLimit && !isAmountSyntax(f[3]) {
		return errSyntax
	}
	name, code := f[1], f[2]
	if _, ok := accounts[name]; ok {
		return errExists
	}
	dec, ok := currencies[code]
	if !ok {
		return errUnknown
	}
	limit := new(big.Int)
	if hasLimit {
		v, valid := parseAmount(f[3], dec)
		if !valid {
			return errAmount
		}
		limit = v
	}
	addAccount(name, &Account{cur: code, limit: limit, bal: new(big.Int)})
	return "OK"
}

func cmdRate(f []string) string {
	if len(f) != 4 || !isCode(f[1]) || !isCode(f[2]) {
		return errSyntax
	}
	r, ok := parseRate(f[3])
	if !ok {
		return errSyntax
	}
	if _, ok := currencies[f[1]]; !ok {
		return errUnknown
	}
	if _, ok := currencies[f[2]]; !ok {
		return errUnknown
	}
	setRate(rateKey{f[1], f[2]}, r)
	return "OK"
}

// cmdMove handles DEP (withdraw=false) and WD (withdraw=true).
func cmdMove(f []string, withdraw bool) string {
	if len(f) != 3 || !isName(f[1]) || !isAmountSyntax(f[2]) {
		return errSyntax
	}
	acc, ok := accounts[f[1]]
	if !ok {
		return errUnknown
	}
	u, valid := parseAmount(f[2], currencies[acc.cur])
	if !valid || u.Sign() == 0 {
		return errAmount
	}
	if withdraw {
		nb := new(big.Int).Sub(acc.bal, u)
		if nb.Cmp(new(big.Int).Neg(acc.limit)) < 0 {
			return errFunds
		}
		setBal(acc, nb)
	} else {
		setBal(acc, new(big.Int).Add(acc.bal, u))
	}
	return "OK"
}

func cmdXfer(f []string) string {
	if len(f) != 4 || !isName(f[1]) || !isName(f[2]) || !isAmountSyntax(f[3]) {
		return errSyntax
	}
	A, okA := accounts[f[1]]
	B, okB := accounts[f[2]]
	if !okA || !okB {
		return errUnknown
	}
	dA, dB := currencies[A.cur], currencies[B.cur]
	var rate *big.Rat
	divide := false
	if A.cur != B.cur {
		if r, ok := rates[rateKey{A.cur, B.cur}]; ok {
			rate = r
		} else if r, ok := rates[rateKey{B.cur, A.cur}]; ok {
			rate, divide = r, true
		} else {
			return errNoRate
		}
	}
	u, valid := parseAmount(f[3], dA)
	if !valid || u.Sign() == 0 {
		return errAmount
	}
	nb := new(big.Int).Sub(A.bal, u)
	if nb.Cmp(new(big.Int).Neg(A.limit)) < 0 {
		return errFunds
	}
	credit := u
	if A.cur != B.cur {
		credit = convert(u, dA, dB, rate, divide)
	}
	// Sequential: when a == b, the second update reads the value left by the first.
	setBal(A, nb)
	setBal(B, new(big.Int).Add(B.bal, credit))
	return "OK"
}

func cmdSplit(f []string) string {
	if len(f) < 4 || !isName(f[1]) || !isAmountSyntax(f[2]) {
		return errSyntax
	}
	n := len(f) - 3
	names := make([]string, n)
	weights := make([]*big.Int, n)
	for i, p := range f[3:] {
		parts := strings.Split(p, ":")
		if len(parts) != 2 || !isName(parts[0]) || !isWeight(parts[1]) {
			return errSyntax
		}
		names[i] = parts[0]
		weights[i], _ = new(big.Int).SetString(parts[1], 10)
	}
	A, ok := accounts[f[1]]
	if !ok {
		return errUnknown
	}
	accs := make([]*Account, n)
	for i, nm := range names {
		acc, found := accounts[nm]
		if !found {
			return errUnknown
		}
		accs[i] = acc
	}
	for _, acc := range accs {
		if acc.cur != A.cur {
			return errCurrency
		}
	}
	u, valid := parseAmount(f[2], currencies[A.cur])
	if !valid || u.Sign() == 0 {
		return errAmount
	}
	total := new(big.Int)
	for _, w := range weights {
		total.Add(total, w)
	}
	if total.Sign() == 0 {
		return errWeight
	}
	nb := new(big.Int).Sub(A.bal, u)
	if nb.Cmp(new(big.Int).Neg(A.limit)) < 0 {
		return errFunds
	}
	shares := computeShares(u, weights, total)
	setBal(A, nb)
	for i, acc := range accs {
		setBal(acc, new(big.Int).Add(acc.bal, shares[i]))
	}
	return "OK"
}

func cmdInt(f []string) string {
	if len(f) != 3 || !isName(f[1]) || !isPercentSyntax(f[2]) {
		return errSyntax
	}
	acc, ok := accounts[f[1]]
	if !ok {
		return errUnknown
	}
	p, ok := new(big.Rat).SetString(f[2])
	if !ok {
		return errSyntax
	}
	r := new(big.Rat).SetInt(acc.bal)
	r.Mul(r, p)
	r.Quo(r, bigHundred)
	setBal(acc, new(big.Int).Add(acc.bal, roundHalfEven(r)))
	return "OK"
}

func cmdBal(f []string) string {
	if len(f) != 2 || !isName(f[1]) {
		return errSyntax
	}
	acc, ok := accounts[f[1]]
	if !ok {
		return errUnknown
	}
	return formatAmount(acc.bal, currencies[acc.cur])
}

func cmdTotal(f []string) string {
	if len(f) != 2 || !isCode(f[1]) {
		return errSyntax
	}
	dec, ok := currencies[f[1]]
	if !ok {
		return errUnknown
	}
	sum := new(big.Int)
	for _, acc := range accounts {
		if acc.cur == f[1] {
			sum.Add(sum, acc.bal)
		}
	}
	return formatAmount(sum, dec)
}

func cmdBegin(f []string) string {
	if len(f) != 1 {
		return errSyntax
	}
	marks = append(marks, len(journal))
	return "OK"
}

func cmdRollback(f []string) string {
	if len(f) != 1 {
		return errSyntax
	}
	if len(marks) == 0 {
		return errUnknown
	}
	mark := marks[len(marks)-1]
	marks = marks[:len(marks)-1]
	rollbackTo(mark)
	return "OK"
}

func cmdCommit(f []string) string {
	if len(f) != 1 {
		return errSyntax
	}
	if len(marks) == 0 {
		return errUnknown
	}
	marks = marks[:len(marks)-1]
	if len(marks) == 0 {
		// No outer transaction can roll these back, so the log is no longer needed.
		journal = journal[:0]
	}
	return "OK"
}

// ---------- main ----------

func main() {
	reader := bufio.NewReaderSize(os.Stdin, 1<<16)
	writer := bufio.NewWriterSize(os.Stdout, 1<<16)
	defer writer.Flush()

	for {
		line, err := reader.ReadString('\n')
		if err != nil && len(line) == 0 {
			break
		}
		line = strings.TrimSuffix(line, "\n")
		line = strings.TrimSuffix(line, "\r")
		writer.WriteString(process(strings.Split(line, " ")))
		writer.WriteByte('\n')
		if err != nil {
			break
		}
	}
}
