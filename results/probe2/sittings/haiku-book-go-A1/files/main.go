package main

import (
	"bufio"
	"fmt"
	"os"
	"sort"
	"strconv"
	"strings"
)

const (
	tLIM = iota
	tMKT
	tIOC
	tFOK
	tPOST
	tICE
)

// cmd is one parsed input command.
type cmd struct {
	op     byte // 'N' NEW, 'C' CXL, 'M' MOD, 'T' TOP
	id     int64
	trader string
	side   int // 0 = bid (B), 1 = ask (S)
	typ    int
	price  int64
	qty    int64
	peak   int64
	pidx   int // compressed index of the price (NEW non-MKT and MOD)
	n      int // TOP depth
}

// Order is a resting or incoming order.
type Order struct {
	id     int64
	trader string
	side   int
	typ    int
	price  int64
	pidx   int
	total  int64 // remaining quantity, hidden + shown
	shown  int64 // visible quantity
	peak   int64 // iceberg peak, 0 otherwise
	prev   *Order
	next   *Order
	lvl    *Level
}

// Level is one price level on one side, with a FIFO queue of orders.
type Level struct {
	idx      int
	price    int64
	head     *Order
	tail     *Order
	count    int
	shown    int64
	total    int64
	byTrader map[string]int64 // total remaining per trader at this level
}

// fen is a Fenwick tree over int64 values with 0-based external indices.
type fen struct {
	n  int
	lg int
	t  []int64
}

func newFen(n int) *fen {
	if n < 1 {
		n = 1
	}
	f := &fen{n: n, lg: 1, t: make([]int64, n+1)}
	for f.lg*2 <= n {
		f.lg *= 2
	}
	return f
}

func (f *fen) add(i int, d int64) {
	for i++; i <= f.n; i += i & -i {
		f.t[i] += d
	}
}

// prefix returns the sum over indices 0..i (returns 0 for i = -1).
func (f *fen) prefix(i int) int64 {
	var s int64
	for i++; i > 0; i -= i & -i {
		s += f.t[i]
	}
	return s
}

// kth returns the 0-based index of the k-th unit (k >= 1), or -1 if none.
func (f *fen) kth(k int64) int {
	pos := 0
	for pw := f.lg; pw > 0; pw >>= 1 {
		if pos+pw <= f.n && f.t[pos+pw] < k {
			pos += pw
			k -= f.t[pos]
		}
	}
	if pos >= f.n {
		return -1
	}
	return pos
}

// Engine holds the whole order book.
type Engine struct {
	prices  []int64
	levels  [2][]*Level
	act     [2]*fen  // 1 per active (non-empty) level
	tot     [2]*fen  // total quantity per level
	actCnt  [2]int64 // number of active levels per side
	sideTot [2]int64 // total quantity per side
	orders  map[int64]*Order
	w       *bufio.Writer
}

func newEngine(prices []int64, w *bufio.Writer) *Engine {
	m := len(prices)
	e := &Engine{prices: prices, orders: make(map[int64]*Order), w: w}
	for s := 0; s < 2; s++ {
		e.levels[s] = make([]*Level, m)
		e.act[s] = newFen(m)
		e.tot[s] = newFen(m)
	}
	return e
}

func (e *Engine) printf(format string, a ...any) {
	fmt.Fprintf(e.w, format, a...)
}

func (e *Engine) getLevel(s, idx int) *Level {
	L := e.levels[s][idx]
	if L == nil {
		L = &Level{idx: idx, price: e.prices[idx], byTrader: make(map[string]int64)}
		e.levels[s][idx] = L
	}
	return L
}

// nthBest returns the level index of the j-th best level on side s (j >= 1),
// or -1 if there are fewer than j active levels.
// Best for asks (s=1) is the lowest price; for bids (s=0) the highest.
func (e *Engine) nthBest(s int, j int64) int {
	cnt := e.actCnt[s]
	if j < 1 || j > cnt {
		return -1
	}
	if s == 1 {
		return e.act[s].kth(j)
	}
	return e.act[s].kth(cnt - j + 1)
}

func (e *Engine) setActive(s, idx int, on bool) {
	if on {
		e.act[s].add(idx, 1)
		e.actCnt[s]++
	} else {
		e.act[s].add(idx, -1)
		e.actCnt[s]--
	}
}

// adjust changes the level and side sums; it does not touch order fields.
func (e *Engine) adjust(s int, L *Level, trader string, dShown, dTotal int64) {
	L.shown += dShown
	L.total += dTotal
	if dTotal != 0 {
		e.tot[s].add(L.idx, dTotal)
		e.sideTot[s] += dTotal
		nt := L.byTrader[trader] + dTotal
		if nt == 0 {
			delete(L.byTrader, trader)
		} else {
			L.byTrader[trader] = nt
		}
	}
}

func (e *Engine) unlink(o *Order) {
	L := o.lvl
	if o.prev != nil {
		o.prev.next = o.next
	} else {
		L.head = o.next
	}
	if o.next != nil {
		o.next.prev = o.prev
	} else {
		L.tail = o.prev
	}
	o.prev, o.next = nil, nil
}

func (e *Engine) pushBack(o *Order) {
	L := o.lvl
	o.prev = L.tail
	o.next = nil
	if L.tail != nil {
		L.tail.next = o
	} else {
		L.head = o
	}
	L.tail = o
}

// rest puts an order at the back of its price level.
func (e *Engine) rest(o *Order) {
	L := e.getLevel(o.side, o.pidx)
	o.lvl = L
	e.pushBack(o)
	if L.count == 0 {
		e.setActive(o.side, L.idx, true)
	}
	L.count++
	e.adjust(o.side, L, o.trader, o.shown, o.total)
	e.orders[o.id] = o
}

// remove takes a resting order out of the book (no output).
func (e *Engine) remove(o *Order) {
	L := o.lvl
	e.unlink(o)
	e.adjust(o.side, L, o.trader, -o.shown, -o.total)
	L.count--
	if L.count == 0 {
		e.setActive(o.side, L.idx, false)
	}
	delete(e.orders, o.id)
	o.lvl = nil
}

// crosses reports whether incoming order o may trade at resting price p.
func crosses(o *Order, p int64) bool {
	if o.typ == tMKT {
		return true
	}
	if o.side == 0 {
		return p <= o.price
	}
	return p >= o.price
}

// match trades the incoming order o against the opposite side.
func (e *Engine) match(o *Order) {
	opp := 1 - o.side
	for o.total > 0 {
		j := e.nthBest(opp, 1)
		if j < 0 {
			break
		}
		L := e.levels[opp][j]
		if !crosses(o, L.price) {
			break
		}
		r := L.head
		if r.trader == o.trader {
			e.printf("X %d %d\n", r.id, r.total)
			e.remove(r)
			continue
		}
		q := min(o.total, r.shown)
		e.printf("T %d %d %d %d\n", o.id, r.id, L.price, q)
		o.total -= q
		e.adjust(opp, L, r.trader, -q, -q)
		r.shown -= q
		r.total -= q
		if r.shown == 0 {
			if r.total == 0 {
				e.remove(r)
			} else {
				ns := min(r.peak, r.total)
				r.shown = ns
				e.adjust(opp, L, r.trader, ns, 0)
				e.unlink(r)
				e.pushBack(r)
			}
		}
	}
}

// hasCross reports whether any resting order on the opposite side could trade with o.
func (e *Engine) hasCross(o *Order) bool {
	opp := 1 - o.side
	j := e.nthBest(opp, 1)
	return j >= 0 && crosses(o, e.levels[opp][j].price)
}

// fokOK reports whether the whole quantity of o can trade now,
// ignoring the quantity of o's own trader.
func (e *Engine) fokOK(o *Order) bool {
	opp := 1 - o.side
	var cross int64
	if o.side == 0 {
		cross = e.tot[opp].prefix(o.pidx)
	} else {
		cross = e.sideTot[opp] - e.tot[opp].prefix(o.pidx-1)
	}
	if cross < o.total {
		return false
	}
	var got int64
	for j := int64(1); ; j++ {
		k := e.nthBest(opp, j)
		if k < 0 {
			break
		}
		L := e.levels[opp][k]
		if !crosses(o, L.price) {
			break
		}
		got += L.total - L.byTrader[o.trader]
		if got >= o.total {
			return true
		}
	}
	return false
}

// place handles an incoming order (NEW, or a MOD that left the queue).
// The order must not be resting and its id must not be in the book.
func (e *Engine) place(o *Order) {
	switch o.typ {
	case tFOK:
		if !e.fokOK(o) {
			e.printf("K %d\n", o.id)
			return
		}
	case tPOST:
		if e.hasCross(o) {
			e.printf("K %d\n", o.id)
			return
		}
	}
	e.match(o)
	if o.total == 0 {
		return
	}
	switch o.typ {
	case tLIM, tPOST, tICE:
		if o.typ == tICE {
			o.shown = min(o.peak, o.total)
		} else {
			o.shown = o.total
		}
		e.rest(o)
		e.printf("R %d %d\n", o.id, o.total)
	default:
		e.printf("D %d %d\n", o.id, o.total)
	}
}

// top prints the best n bid levels and the best n ask levels.
func (e *Engine) top(n int) {
	e.w.WriteString("TOP")
	for j := int64(1); j <= int64(n); j++ {
		k := e.nthBest(0, j)
		if k < 0 {
			break
		}
		L := e.levels[0][k]
		e.printf(" %d:%d:%d", L.price, L.shown, L.count)
	}
	e.w.WriteString(" |")
	for j := int64(1); j <= int64(n); j++ {
		k := e.nthBest(1, j)
		if k < 0 {
			break
		}
		L := e.levels[1][k]
		e.printf(" %d:%d:%d", L.price, L.shown, L.count)
	}
	e.w.WriteString("\n")
}

func atoi(s string) int64 {
	v, _ := strconv.ParseInt(s, 10, 64)
	return v
}

func parseType(s string) int {
	switch s {
	case "MKT":
		return tMKT
	case "IOC":
		return tIOC
	case "FOK":
		return tFOK
	case "POST":
		return tPOST
	case "ICE":
		return tICE
	}
	return tLIM
}

func main() {
	w := bufio.NewWriterSize(os.Stdout, 1<<20)
	defer w.Flush()

	sc := bufio.NewScanner(os.Stdin)
	sc.Buffer(make([]byte, 1<<20), 1<<22)

	total := 0
	for sc.Scan() {
		f := strings.Fields(sc.Text())
		if len(f) == 0 {
			continue
		}
		total = int(atoi(f[0]))
		break
	}
	if total < 0 {
		total = 0
	}

	cmds := make([]cmd, 0, total)
	for len(cmds) < total && sc.Scan() {
		f := strings.Fields(sc.Text())
		if len(f) == 0 {
			continue
		}
		var c cmd
		switch f[0] {
		case "NEW":
			if len(f) < 7 {
				continue
			}
			c.op = 'N'
			c.id = atoi(f[1])
			c.trader = f[2]
			if f[3] == "B" {
				c.side = 0
			} else {
				c.side = 1
			}
			c.typ = parseType(f[4])
			c.price = atoi(f[5])
			c.qty = atoi(f[6])
			if c.typ == tMKT {
				c.price = 0
			}
			if c.typ == tICE {
				c.peak = c.qty
				if len(f) > 7 {
					c.peak = atoi(f[7])
				}
			}
		case "CXL":
			if len(f) < 2 {
				continue
			}
			c.op = 'C'
			c.id = atoi(f[1])
		case "MOD":
			if len(f) < 4 {
				continue
			}
			c.op = 'M'
			c.id = atoi(f[1])
			c.price = atoi(f[2])
			c.qty = atoi(f[3])
		case "TOP":
			if len(f) < 2 {
				continue
			}
			c.op = 'T'
			c.n = int(atoi(f[1]))
		default:
			continue
		}
		cmds = append(cmds, c)
	}

	// Compress all prices that can ever be used as a level price.
	ps := make([]int64, 0, len(cmds))
	for _, c := range cmds {
		if (c.op == 'N' && c.typ != tMKT) || c.op == 'M' {
			ps = append(ps, c.price)
		}
	}
	sort.Slice(ps, func(a, b int) bool { return ps[a] < ps[b] })
	prices := make([]int64, 0, len(ps))
	for i, p := range ps {
		if i == 0 || p != ps[i-1] {
			prices = append(prices, p)
		}
	}
	for i := range cmds {
		c := &cmds[i]
		if (c.op == 'N' && c.typ != tMKT) || c.op == 'M' {
			p := c.price
			c.pidx = sort.Search(len(prices), func(k int) bool { return prices[k] >= p })
		}
	}

	e := newEngine(prices, w)
	for _, c := range cmds {
		switch c.op {
		case 'N':
			if e.orders[c.id] != nil {
				e.printf("E %d\n", c.id)
				continue
			}
			o := &Order{
				id:     c.id,
				trader: c.trader,
				side:   c.side,
				typ:    c.typ,
				price:  c.price,
				pidx:   c.pidx,
				total:  c.qty,
				peak:   c.peak,
			}
			e.place(o)

		case 'C':
			r := e.orders[c.id]
			if r == nil {
				e.printf("E %d\n", c.id)
				continue
			}
			e.printf("C %d %d\n", r.id, r.total)
			e.remove(r)

		case 'M':
			r := e.orders[c.id]
			if r == nil {
				e.printf("E %d\n", c.id)
				continue
			}
			if c.price == r.price && c.qty <= r.total {
				// Keeps its place in the queue; hidden part is reduced first.
				d := r.total - c.qty
				hidden := r.total - r.shown
				dh := min(d, hidden)
				ds := d - dh
				e.adjust(r.side, r.lvl, r.trader, -ds, -d)
				r.shown -= ds
				r.total -= d
				e.printf("M %d %d\n", r.id, c.qty)
			} else {
				e.remove(r)
				var peak int64
				if r.typ == tICE {
					peak = min(r.peak, c.qty)
				}
				o := &Order{
					id:     r.id,
					trader: r.trader,
					side:   r.side,
					typ:    r.typ,
					price:  c.price,
					pidx:   c.pidx,
					total:  c.qty,
					peak:   peak,
				}
				e.place(o)
			}

		case 'T':
			e.top(c.n)
		}
	}
	w.Flush()
}
