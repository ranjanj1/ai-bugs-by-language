package main

import (
	"bufio"
	"os"
	"strconv"
)

const (
	bid = 0
	ask = 1
)

// Node is a treap node keyed by price. In the book trees it is also a price
// level; in the per-trader trees only key, val and sum are used.
type Node struct {
	key   int64
	val   int64 // total quantity (shown + hidden) at this price
	sum   int64 // subtree total of val
	prio  uint64
	l, r  *Node
	head  *Order
	tail  *Order
	shown int64
	count int64
}

type Order struct {
	id     int64
	trader int
	side   int
	typ    string
	price  int64
	shown  int64
	hidden int64
	peak   int64
	prev   *Order
	next   *Order
	level  *Node
}

var seed uint64 = 0x9E3779B97F4A7C15

func random() uint64 {
	seed ^= seed << 13
	seed ^= seed >> 7
	seed ^= seed << 17
	return seed
}

func sumOf(t *Node) int64 {
	if t == nil {
		return 0
	}
	return t.sum
}

func (t *Node) pull() {
	t.sum = t.val + sumOf(t.l) + sumOf(t.r)
}

func merge(a, b *Node) *Node {
	if a == nil {
		return b
	}
	if b == nil {
		return a
	}
	if a.prio > b.prio {
		a.r = merge(a.r, b)
		a.pull()
		return a
	}
	b.l = merge(a, b.l)
	b.pull()
	return b
}

// add changes the value at key by delta, creating the node if needed and
// removing it when its value becomes zero.
func add(t *Node, key, delta int64) *Node {
	if t == nil {
		return &Node{key: key, val: delta, sum: delta, prio: random()}
	}
	t.sum += delta
	if key < t.key {
		t.l = add(t.l, key, delta)
		if c := t.l; c != nil && c.prio > t.prio {
			t.l = c.r
			c.r = t
			t.pull()
			c.pull()
			return c
		}
	} else if key > t.key {
		t.r = add(t.r, key, delta)
		if c := t.r; c != nil && c.prio > t.prio {
			t.r = c.l
			c.l = t
			t.pull()
			c.pull()
			return c
		}
	} else {
		t.val += delta
		if t.val == 0 {
			return merge(t.l, t.r)
		}
	}
	return t
}

func find(t *Node, key int64) *Node {
	for t != nil && t.key != key {
		if key < t.key {
			t = t.l
		} else {
			t = t.r
		}
	}
	return t
}

func sumLE(t *Node, key int64) int64 {
	var res int64
	for t != nil {
		if t.key <= key {
			res += t.val + sumOf(t.l)
			t = t.r
		} else {
			t = t.l
		}
	}
	return res
}

func sumGE(t *Node, key int64) int64 {
	var res int64
	for t != nil {
		if t.key >= key {
			res += t.val + sumOf(t.r)
			t = t.l
		} else {
			t = t.r
		}
	}
	return res
}

var (
	book    [2]*Node
	traders [][2]*Node
	orders  = map[int64]*Order{}
	out     *bufio.Writer
	scratch []byte
)

func best(side int) *Node {
	t := book[side]
	if t == nil {
		return nil
	}
	if side == bid {
		for t.r != nil {
			t = t.r
		}
	} else {
		for t.l != nil {
			t = t.l
		}
	}
	return t
}

// crosses reports whether an incoming order on side with limit price can
// trade at the resting price.
func crosses(side int, limit, resting int64) bool {
	if side == bid {
		return resting <= limit
	}
	return resting >= limit
}

func adjust(o *Order, delta int64) {
	book[o.side] = add(book[o.side], o.price, delta)
	traders[o.trader][o.side] = add(traders[o.trader][o.side], o.price, delta)
}

func pushBack(lv *Node, o *Order) {
	o.prev = lv.tail
	o.next = nil
	if lv.tail != nil {
		lv.tail.next = o
	} else {
		lv.head = o
	}
	lv.tail = o
}

func unlink(lv *Node, o *Order) {
	if o.prev != nil {
		o.prev.next = o.next
	} else {
		lv.head = o.next
	}
	if o.next != nil {
		o.next.prev = o.prev
	} else {
		lv.tail = o.prev
	}
	o.prev = nil
	o.next = nil
}

func remove(o *Order) {
	lv := o.level
	unlink(lv, o)
	lv.shown -= o.shown
	lv.count--
	delete(orders, o.id)
	adjust(o, -(o.shown + o.hidden))
}

func rest(o *Order, qty int64) {
	o.shown = qty
	o.hidden = 0
	if o.typ == "ICE" && o.peak < qty {
		o.shown = o.peak
		o.hidden = qty - o.peak
	}
	adjust(o, qty)
	lv := find(book[o.side], o.price)
	o.level = lv
	pushBack(lv, o)
	lv.shown += o.shown
	lv.count++
	orders[o.id] = o
}

func line(tag string, nums ...int64) {
	scratch = append(scratch[:0], tag...)
	for _, v := range nums {
		scratch = append(scratch, ' ')
		scratch = strconv.AppendInt(scratch, v, 10)
	}
	scratch = append(scratch, '\n')
	out.Write(scratch)
}

func trade(a, b, c, d int64) {
	scratch = append(scratch[:0], 'T', ' ')
	scratch = strconv.AppendInt(scratch, a, 10)
	scratch = append(scratch, ' ')
	scratch = strconv.AppendInt(scratch, b, 10)
	scratch = append(scratch, ' ')
	scratch = strconv.AppendInt(scratch, c, 10)
	scratch = append(scratch, ' ')
	scratch = strconv.AppendInt(scratch, d, 10)
	scratch = append(scratch, '\n')
	out.Write(scratch)
}

func match(in *Order, qty int64, market bool) int64 {
	opp := 1 - in.side
	for qty > 0 {
		lv := best(opp)
		if lv == nil || (!market && !crosses(in.side, in.price, lv.key)) {
			break
		}
		r := lv.head
		if r.trader == in.trader {
			line("X", r.id, r.shown+r.hidden)
			remove(r)
			continue
		}
		t := qty
		if r.shown < t {
			t = r.shown
		}
		trade(in.id, r.id, r.price, t)
		qty -= t
		r.shown -= t
		lv.shown -= t
		if r.shown == 0 {
			unlink(lv, r)
			if r.hidden > 0 {
				n := r.peak
				if r.hidden < n {
					n = r.hidden
				}
				r.shown = n
				r.hidden -= n
				lv.shown += n
				pushBack(lv, r)
			} else {
				lv.count--
				delete(orders, r.id)
			}
		}
		adjust(r, -t)
	}
	return qty
}

// enter processes an incoming order whose id does not rest in the book.
func enter(o *Order, qty int64) {
	switch o.typ {
	case "POST":
		lv := best(1 - o.side)
		if lv != nil && crosses(o.side, o.price, lv.key) {
			line("K", o.id)
			return
		}
		rest(o, qty)
		line("R", o.id, qty)
	case "FOK":
		var avail int64
		if o.side == bid {
			avail = sumLE(book[ask], o.price) - sumLE(traders[o.trader][ask], o.price)
		} else {
			avail = sumGE(book[bid], o.price) - sumGE(traders[o.trader][bid], o.price)
		}
		if avail < qty {
			line("K", o.id)
			return
		}
		match(o, qty, false)
	case "MKT", "IOC":
		left := match(o, qty, o.typ == "MKT")
		if left > 0 {
			line("D", o.id, left)
		}
	default: // LIM, ICE
		left := match(o, qty, false)
		if left > 0 {
			rest(o, left)
			line("R", o.id, left)
		}
	}
}

var in *bufio.Reader

func word() []byte {
	c, err := in.ReadByte()
	for err == nil && (c == ' ' || c == '\n' || c == '\r' || c == '\t') {
		c, err = in.ReadByte()
	}
	wbuf = wbuf[:0]
	for err == nil && !(c == ' ' || c == '\n' || c == '\r' || c == '\t') {
		wbuf = append(wbuf, c)
		c, err = in.ReadByte()
	}
	return wbuf
}

var wbuf []byte

func number() int64 {
	var v int64
	for _, c := range word() {
		v = v*10 + int64(c-'0')
	}
	return v
}

func writeSide(side int, n int) {
	var stack []*Node
	t := book[side]
	for n > 0 && (t != nil || len(stack) > 0) {
		for t != nil {
			stack = append(stack, t)
			if side == bid {
				t = t.r
			} else {
				t = t.l
			}
		}
		t = stack[len(stack)-1]
		stack = stack[:len(stack)-1]
		scratch = append(scratch[:0], ' ')
		scratch = strconv.AppendInt(scratch, t.key, 10)
		scratch = append(scratch, ':')
		scratch = strconv.AppendInt(scratch, t.shown, 10)
		scratch = append(scratch, ':')
		scratch = strconv.AppendInt(scratch, t.count, 10)
		out.Write(scratch)
		n--
		if side == bid {
			t = t.l
		} else {
			t = t.r
		}
	}
}

func main() {
	in = bufio.NewReaderSize(os.Stdin, 1<<20)
	out = bufio.NewWriterSize(os.Stdout, 1<<20)
	defer out.Flush()

	names := map[string]int{}
	n := int(number())
	for i := 0; i < n; i++ {
		cmd := string(word())
		switch cmd {
		case "NEW":
			id := number()
			name := string(word())
			tr, ok := names[name]
			if !ok {
				tr = len(traders)
				names[name] = tr
				traders = append(traders, [2]*Node{})
			}
			side := bid
			if s := word(); len(s) > 0 && s[0] == 'S' {
				side = ask
			}
			typ := string(word())
			price := number()
			qty := number()
			var peak int64
			if typ == "ICE" {
				peak = number()
			}
			if _, exists := orders[id]; exists {
				line("E", id)
				continue
			}
			o := &Order{id: id, trader: tr, side: side, typ: typ, price: price, peak: peak}
			enter(o, qty)
		case "CXL":
			id := number()
			o, ok := orders[id]
			if !ok {
				line("E", id)
				continue
			}
			line("C", id, o.shown+o.hidden)
			remove(o)
		case "MOD":
			id := number()
			price := number()
			qty := number()
			o, ok := orders[id]
			if !ok {
				line("E", id)
				continue
			}
			cur := o.shown + o.hidden
			if price == o.price && qty <= cur {
				red := cur - qty
				if red > 0 {
					h := red
					if o.hidden < h {
						h = o.hidden
					}
					o.hidden -= h
					o.shown -= red - h
					o.level.shown -= red - h
					adjust(o, -red)
				}
				line("M", id, qty)
				continue
			}
			remove(o)
			peak := o.peak
			if qty < peak {
				peak = qty
			}
			no := &Order{id: id, trader: o.trader, side: o.side, typ: o.typ, price: price, peak: peak}
			enter(no, qty)
		case "TOP":
			k := int(number())
			out.WriteString("TOP")
			writeSide(bid, k)
			out.WriteString(" |")
			writeSide(ask, k)
			out.WriteString("\n")
		}
	}
}
