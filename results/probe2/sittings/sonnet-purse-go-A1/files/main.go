package main

import (
	"bufio"
	"math/big"
	"os"
	"sort"
	"strings"
)

type account struct {
	code  string
	bal   *big.Int // never mutated in place
	limit *big.Int
}

type pair struct{ from, to string }

var (
	currencies = map[string]int{}
	accounts   = map[string]*account{}
	rates      = map[pair]*big.Int{} // scaled by 10^20
	undo       []func()
	marks      []int
)

func pow10(n int) *big.Int {
	return new(big.Int).Exp(big.NewInt(10), big.NewInt(int64(n)), nil)
}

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

type decimal struct{ ip, fp string }

func parseDecimal(s string) (decimal, bool) {
	i := strings.IndexByte(s, '.')
	if i < 0 {
		return decimal{s, ""}, isDigits(s)
	}
	d := decimal{s[:i], s[i+1:]}
	return d, isDigits(d.ip) && isDigits(d.fp)
}

// scaled returns the value times 10^n; len(d.fp) must be at most n.
func scaled(d decimal, n int) *big.Int {
	s := d.ip + d.fp + strings.Repeat("0", n-len(d.fp))
	v, _ := new(big.Int).SetString(s, 10)
	return v
}

// units converts an amount to the smallest units of a currency with n decimals.
func units(d decimal, n int) (*big.Int, bool) {
	d.fp = strings.TrimRight(d.fp, "0")
	if len(d.fp) > n {
		return nil, false
	}
	return scaled(d, n), true
}

// roundDiv divides num by den (den > 0), rounding half-even.
func roundDiv(num, den *big.Int) *big.Int {
	a := new(big.Int).Abs(num)
	q, r := new(big.Int).QuoRem(a, den, new(big.Int))
	r.Lsh(r, 1)
	c := r.Cmp(den)
	if c > 0 || (c == 0 && q.Bit(0) == 1) {
		q.Add(q, big.NewInt(1))
	}
	if num.Sign() < 0 {
		q.Neg(q)
	}
	return q
}

func format(v *big.Int, n int) string {
	s := new(big.Int).Abs(v).String()
	if n > 0 {
		if len(s) < n+1 {
			s = strings.Repeat("0", n+1-len(s)) + s
		}
		s = s[:len(s)-n] + "." + s[len(s)-n:]
	}
	if v.Sign() < 0 {
		s = "-" + s
	}
	return s
}

func setBal(a *account, v *big.Int) {
	old := a.bal
	if len(marks) > 0 {
		undo = append(undo, func() { a.bal = old })
	}
	a.bal = v
}

func add(a *account, v *big.Int) {
	setBal(a, new(big.Int).Add(a.bal, v))
}

func canPay(a *account, v *big.Int) bool {
	after := new(big.Int).Sub(a.bal, v)
	return after.Cmp(new(big.Int).Neg(a.limit)) >= 0
}

const (
	ok       = "OK"
	eSyntax  = "ERR SYNTAX"
	eExists  = "ERR EXISTS"
	eUnknown = "ERR UNKNOWN"
	eCur     = "ERR CURRENCY"
	eNoRate  = "ERR NORATE"
	eAmount  = "ERR AMOUNT"
	eWeight  = "ERR WEIGHT"
	eFunds   = "ERR FUNDS"
)

func run(f []string) string {
	n := len(f)
	switch f[0] {
	case "CUR":
		if n != 3 || !isCode(f[1]) || len(f[2]) != 1 || f[2][0] < '0' || f[2][0] > '8' {
			return eSyntax
		}
		code := f[1]
		if _, found := currencies[code]; found {
			return eExists
		}
		currencies[code] = int(f[2][0] - '0')
		if len(marks) > 0 {
			undo = append(undo, func() { delete(currencies, code) })
		}
		return ok
	case "ACC":
		if (n != 3 && n != 4) || !isName(f[1]) || !isCode(f[2]) {
			return eSyntax
		}
		lim := decimal{"0", ""}
		if n == 4 {
			var good bool
			lim, good = parseDecimal(f[3])
			if !good {
				return eSyntax
			}
		}
		name := f[1]
		if _, found := accounts[name]; found {
			return eExists
		}
		d, found := currencies[f[2]]
		if !found {
			return eUnknown
		}
		l, good := units(lim, d)
		if !good {
			return eAmount
		}
		accounts[name] = &account{code: f[2], bal: new(big.Int), limit: l}
		if len(marks) > 0 {
			undo = append(undo, func() { delete(accounts, name) })
		}
		return ok
	case "RATE":
		if n != 4 || !isCode(f[1]) || !isCode(f[2]) {
			return eSyntax
		}
		r, good := parseDecimal(f[3])
		if !good || len(r.fp) > 20 {
			return eSyntax
		}
		v := scaled(r, 20)
		if v.Sign() == 0 {
			return eSyntax
		}
		_, a := currencies[f[1]]
		_, b := currencies[f[2]]
		if !a || !b {
			return eUnknown
		}
		k := pair{f[1], f[2]}
		old, had := rates[k]
		if len(marks) > 0 {
			undo = append(undo, func() {
				if had {
					rates[k] = old
				} else {
					delete(rates, k)
				}
			})
		}
		rates[k] = v
		return ok
	case "DEP", "WD":
		if n != 3 || !isName(f[1]) {
			return eSyntax
		}
		am, good := parseDecimal(f[2])
		if !good {
			return eSyntax
		}
		a := accounts[f[1]]
		if a == nil {
			return eUnknown
		}
		v, good := units(am, currencies[a.code])
		if !good || v.Sign() == 0 {
			return eAmount
		}
		if f[0] == "WD" {
			if !canPay(a, v) {
				return eFunds
			}
			v.Neg(v)
		}
		add(a, v)
		return ok
	case "XFER":
		if n != 4 || !isName(f[1]) || !isName(f[2]) {
			return eSyntax
		}
		am, good := parseDecimal(f[3])
		if !good {
			return eSyntax
		}
		a := accounts[f[1]]
		b := accounts[f[2]]
		if a == nil || b == nil {
			return eUnknown
		}
		var mul, div *big.Int
		if a.code != b.code {
			mul = rates[pair{a.code, b.code}]
			if mul == nil {
				div = rates[pair{b.code, a.code}]
				if div == nil {
					return eNoRate
				}
			}
		}
		da := currencies[a.code]
		db := currencies[b.code]
		v, good := units(am, da)
		if !good || v.Sign() == 0 {
			return eAmount
		}
		if !canPay(a, v) {
			return eFunds
		}
		w := v
		if mul != nil {
			num := new(big.Int).Mul(v, mul)
			num.Mul(num, pow10(db))
			w = roundDiv(num, pow10(da+20))
		} else if div != nil {
			num := new(big.Int).Mul(v, pow10(20+db))
			den := new(big.Int).Mul(div, pow10(da))
			w = roundDiv(num, den)
		}
		add(a, new(big.Int).Neg(v))
		add(b, w)
		return ok
	case "SPLIT":
		if n < 4 || !isName(f[1]) {
			return eSyntax
		}
		am, good := parseDecimal(f[2])
		if !good {
			return eSyntax
		}
		m := n - 3
		names := make([]string, m)
		weights := make([]*big.Int, m)
		for i := 0; i < m; i++ {
			s := f[i+3]
			j := strings.IndexByte(s, ':')
			if j < 0 {
				return eSyntax
			}
			nm, ws := s[:j], s[j+1:]
			if !isName(nm) || !isDigits(ws) || len(ws) > 12 {
				return eSyntax
			}
			names[i] = nm
			weights[i], _ = new(big.Int).SetString(ws, 10)
		}
		a := accounts[f[1]]
		if a == nil {
			return eUnknown
		}
		targets := make([]*account, m)
		for i := range names {
			targets[i] = accounts[names[i]]
			if targets[i] == nil {
				return eUnknown
			}
		}
		for _, t := range targets {
			if t.code != a.code {
				return eCur
			}
		}
		v, good := units(am, currencies[a.code])
		if !good || v.Sign() == 0 {
			return eAmount
		}
		total := new(big.Int)
		for _, w := range weights {
			total.Add(total, w)
		}
		if total.Sign() == 0 {
			return eWeight
		}
		if !canPay(a, v) {
			return eFunds
		}
		shares := make([]*big.Int, m)
		rems := make([]*big.Int, m)
		left := new(big.Int).Set(v)
		order := make([]int, m)
		for i := 0; i < m; i++ {
			num := new(big.Int).Mul(v, weights[i])
			shares[i], rems[i] = new(big.Int).QuoRem(num, total, new(big.Int))
			left.Sub(left, shares[i])
			order[i] = i
		}
		sort.SliceStable(order, func(x, y int) bool {
			return rems[order[x]].Cmp(rems[order[y]]) > 0
		})
		l := int(left.Int64())
		for i := 0; i < l; i++ {
			shares[order[i]].Add(shares[order[i]], big.NewInt(1))
		}
		add(a, new(big.Int).Neg(v))
		for i, t := range targets {
			add(t, shares[i])
		}
		return ok
	case "INT":
		if n != 3 || !isName(f[1]) {
			return eSyntax
		}
		s := f[2]
		neg := false
		if strings.HasPrefix(s, "-") {
			neg = true
			s = s[1:]
		}
		p, good := parseDecimal(s)
		if !good || len(p.fp) > 10 {
			return eSyntax
		}
		a := accounts[f[1]]
		if a == nil {
			return eUnknown
		}
		v := scaled(p, 10)
		if neg {
			v.Neg(v)
		}
		num := new(big.Int).Mul(a.bal, v)
		add(a, roundDiv(num, pow10(12)))
		return ok
	case "BAL":
		if n != 2 || !isName(f[1]) {
			return eSyntax
		}
		a := accounts[f[1]]
		if a == nil {
			return eUnknown
		}
		return format(a.bal, currencies[a.code])
	case "TOTAL":
		if n != 2 || !isCode(f[1]) {
			return eSyntax
		}
		d, found := currencies[f[1]]
		if !found {
			return eUnknown
		}
		sum := new(big.Int)
		for _, a := range accounts {
			if a.code == f[1] {
				sum.Add(sum, a.bal)
			}
		}
		return format(sum, d)
	case "BEGIN":
		if n != 1 {
			return eSyntax
		}
		marks = append(marks, len(undo))
		return ok
	case "ROLLBACK":
		if n != 1 {
			return eSyntax
		}
		if len(marks) == 0 {
			return eUnknown
		}
		m := marks[len(marks)-1]
		marks = marks[:len(marks)-1]
		for i := len(undo) - 1; i >= m; i-- {
			undo[i]()
		}
		undo = undo[:m]
		return ok
	case "COMMIT":
		if n != 1 {
			return eSyntax
		}
		if len(marks) == 0 {
			return eUnknown
		}
		marks = marks[:len(marks)-1]
		if len(marks) == 0 {
			undo = undo[:0]
		}
		return ok
	}
	return eSyntax
}

func main() {
	in := bufio.NewReaderSize(os.Stdin, 1<<16)
	out := bufio.NewWriter(os.Stdout)
	defer out.Flush()
	for {
		line, err := in.ReadString('\n')
		if line == "" && err != nil {
			break
		}
		line = strings.TrimSuffix(line, "\n")
		line = strings.TrimSuffix(line, "\r")
		out.WriteString(run(strings.Split(line, " ")))
		out.WriteString("\n")
		if err != nil {
			break
		}
	}
}
