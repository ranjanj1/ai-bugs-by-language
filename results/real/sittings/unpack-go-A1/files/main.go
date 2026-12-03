package main

import (
	"bufio"
	"fmt"
	"io"
	"os"
)

// failure is the panic value used to report a decoding error.
type failure string

func throw(name string) {
	panic(failure(name))
}

// reader reads bits from data, highest bit of each byte first.
type reader struct {
	data   []byte
	bitpos int
	total  int
}

func (r *reader) bit() int {
	if r.bitpos >= r.total {
		throw("END")
	}
	b := (r.data[r.bitpos>>3] >> uint(7-(r.bitpos&7))) & 1
	r.bitpos++
	return int(b)
}

func (r *reader) bits(k int) int {
	v := 0
	for i := 0; i < k; i++ {
		v = v<<1 | r.bit()
	}
	return v
}

func (r *reader) align() {
	r.bitpos = (r.bitpos + 7) &^ 7
}

const (
	kindNormal = iota
	kindEmpty
	kindSingle
)

// huff is a canonical prefix code built from code lengths.
type huff struct {
	kind    int
	single  int
	count   [13]int
	symbols []int // used symbols sorted by (length, symbol)
	used    int
}

// newHuff builds the code table. The bool result reports whether the
// lengths use up the code space exactly.
func newHuff(lengths []int) (*huff, bool) {
	h := &huff{}
	kraft := 0
	for _, l := range lengths {
		if l > 0 {
			h.count[l]++
			h.used++
			kraft += 1 << uint(12-l)
		}
	}
	for l := 1; l <= 12; l++ {
		for s, ll := range lengths {
			if ll == l {
				h.symbols = append(h.symbols, s)
			}
		}
	}
	return h, kraft == 4096
}

// makeDist builds a distance table, allowing the two special cases.
func makeDist(lengths []int) *huff {
	h, complete := newHuff(lengths)
	if h.used == 0 {
		h.kind = kindEmpty
		return h
	}
	if h.used == 1 && lengths[h.symbols[0]] == 1 {
		h.kind = kindSingle
		h.single = h.symbols[0]
		return h
	}
	if !complete {
		throw("TABLE")
	}
	return h
}

// decode reads one symbol.
func (h *huff) decode(r *reader) int {
	switch h.kind {
	case kindEmpty:
		throw("CODE")
	case kindSingle:
		if r.bit() == 1 {
			throw("CODE")
		}
		return h.single
	}
	code, first, index := 0, 0, 0
	for l := 1; l <= 12; l++ {
		code |= r.bit()
		cnt := h.count[l]
		if code < first+cnt {
			return h.symbols[index+code-first]
		}
		index += cnt
		first = (first + cnt) << 1
		code <<= 1
	}
	throw("CODE")
	return 0
}

func fixedTables() (*huff, *huff) {
	ll := make([]int, 384)
	for i := range ll {
		if i < 256 {
			ll[i] = 9
		} else {
			ll[i] = 8
		}
	}
	dl := make([]int, 32)
	for i := range dl {
		dl[i] = 5
	}
	lit, _ := newHuff(ll)
	dist, _ := newHuff(dl)
	return lit, dist
}

func readDynamic(r *reader) (*huff, *huff) {
	A := r.bits(9) + 257
	if A > 512 {
		throw("TABLE")
	}
	B := r.bits(5) + 1
	total := A + B
	lengths := make([]int, 0, total)
	for len(lengths) < total {
		v := r.bits(4)
		if v <= 12 {
			lengths = append(lengths, v)
			continue
		}
		var rep, val int
		switch v {
		case 13:
			rep = 3 + r.bits(2)
			if len(lengths) == 0 {
				throw("TABLE")
			}
			val = lengths[len(lengths)-1]
		case 14:
			rep = 3 + r.bits(4)
		default:
			rep = 19 + r.bits(7)
		}
		if len(lengths)+rep > total {
			throw("TABLE")
		}
		for i := 0; i < rep; i++ {
			lengths = append(lengths, val)
		}
	}
	lit, ok := newHuff(lengths[:A])
	if !ok || lengths[256] == 0 {
		throw("TABLE")
	}
	dist := makeDist(lengths[A:])
	return lit, dist
}

// copyLength returns the match length for a length symbol s > 256.
func copyLength(s int, r *reader) int {
	if s <= 264 {
		return s - 254
	}
	q := (s - 265) / 4
	rr := (s - 265) % 4
	if q > 15 {
		throw("CODE")
	}
	extra := r.bits(q + 1)
	return 11 + 8*((1<<q)-1) + rr*(1<<(q+1)) + extra
}

type state struct {
	version  int
	out      []byte
	last     int
	haveLast bool
}

// distance converts distance symbol ds into a distance, reading extra bits.
func (st *state) distance(ds int, r *reader) int {
	if ds < 4 {
		if ds == 0 && st.version == 2 {
			if !st.haveLast {
				throw("DISTANCE")
			}
			return st.last
		}
		return ds + 1
	}
	q := (ds - 4) / 2
	rr := (ds - 4) % 2
	extra := r.bits(q + 1)
	return 5 + 4*((1<<q)-1) + rr*(1<<(q+1)) + extra
}

// codes decodes symbols of a type 1 or type 2 block up to end-of-block.
func (st *state) codes(r *reader, lit, dist *huff) {
	for {
		s := lit.decode(r)
		if s < 256 {
			st.out = append(st.out, byte(s))
			continue
		}
		if s == 256 {
			return
		}
		length := copyLength(s, r)
		ds := dist.decode(r)
		d := st.distance(ds, r)
		if d > len(st.out) {
			throw("DISTANCE")
		}
		st.last = d
		st.haveLast = true
		for i := 0; i < length; i++ {
			st.out = append(st.out, st.out[len(st.out)-d])
		}
	}
}

// unpack decodes the whole stream. On error it returns the error name.
func unpack(data []byte) (st *state, errs string) {
	defer func() {
		if rec := recover(); rec != nil {
			f, ok := rec.(failure)
			if !ok {
				panic(rec)
			}
			st = nil
			errs = string(f)
		}
	}()

	st = &state{}
	r := &reader{data: data, total: len(data) * 8}
	if r.bits(16) != 0x5A4B {
		throw("MAGIC")
	}
	st.version = r.bits(8)
	if st.version != 1 && st.version != 2 {
		throw("VERSION")
	}

	for {
		last := r.bit()
		typ := r.bits(2)
		switch typ {
		case 0:
			r.align()
			n := r.bits(16)
			nn := r.bits(16)
			if nn != (^n)&0xFFFF {
				throw("LENGTH")
			}
			if r.bitpos+n*8 > r.total {
				throw("END")
			}
			start := r.bitpos >> 3
			st.out = append(st.out, data[start:start+n]...)
			r.bitpos += n * 8
		case 1:
			lit, dist := fixedTables()
			st.codes(r, lit, dist)
		case 2:
			lit, dist := readDynamic(r)
			st.codes(r, lit, dist)
		default:
			throw("TYPE")
		}
		if last == 1 {
			break
		}
	}

	r.align()
	sum := r.bits(32)
	a, b := 1, 0
	for _, x := range st.out {
		a = (a + int(x)) % 65521
		b = (b + a*3) % 65521
	}
	want := b*65536 + a
	if st.version == 2 {
		want = ^want & 0xFFFFFFFF
	}
	if sum != want {
		throw("SUM")
	}
	size := r.bits(32)
	if size != len(st.out) {
		throw("SIZE")
	}
	if r.bitpos < r.total {
		throw("EXTRA")
	}
	return st, ""
}

// parseHex turns the hex text into bytes. Only spaces and newlines may
// appear besides hex digits.
func parseHex(in []byte) ([]byte, bool) {
	var nib []byte
	for _, c := range in {
		switch {
		case c >= '0' && c <= '9':
			nib = append(nib, c-'0')
		case c >= 'a' && c <= 'f':
			nib = append(nib, c-'a'+10)
		case c >= 'A' && c <= 'F':
			nib = append(nib, c-'A'+10)
		case c == ' ' || c == '\n':
		default:
			return nil, false
		}
	}
	if len(nib)%2 != 0 {
		return nil, false
	}
	out := make([]byte, len(nib)/2)
	for i := range out {
		out[i] = nib[2*i]<<4 | nib[2*i+1]
	}
	return out, true
}

func escape(b byte) string {
	switch {
	case b == '\\':
		return `\\`
	case b == '\n':
		return `\n`
	case b >= 32 && b <= 126:
		return string([]byte{b})
	}
	return fmt.Sprintf(`\x%02x`, b)
}

func main() {
	w := bufio.NewWriter(os.Stdout)
	defer w.Flush()

	in, _ := io.ReadAll(os.Stdin)
	data, ok := parseHex(in)
	if !ok {
		fmt.Fprintln(w, "ERROR HEX")
		return
	}

	st, e := unpack(data)
	if e != "" {
		fmt.Fprintf(w, "ERROR %s\n", e)
		return
	}

	h := uint32(2166136261)
	for _, x := range st.out {
		h ^= uint32(x)
		h *= 16777619
	}
	fmt.Fprintf(w, "OK %d %08x\n", len(st.out), h)

	limit := len(st.out)
	if limit > 200 {
		limit = 200
	}
	n := 0
	for _, x := range st.out[:limit] {
		esc := escape(x)
		if n > 0 && n+len(esc) > 64 {
			w.WriteByte('\n')
			n = 0
		}
		w.WriteString(esc)
		n += len(esc)
	}
	if n > 0 {
		w.WriteByte('\n')
	}
}
