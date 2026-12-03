package main

import (
	"fmt"
	"io"
	"os"
	"strings"
)

// fail is raised with panic for the first error in reading order.
type fail struct{ name string }

const maxLen = 12

var (
	data      []byte
	totalBits int
	pos       int
	out       []byte
	version   int
	lastDist  int
	haveLast  bool
)

func die(name string) {
	panic(fail{name})
}

func readBit() int {
	if pos >= totalBits {
		die("END")
	}
	b := int(data[pos>>3]>>(7-uint(pos&7))) & 1
	pos++
	return b
}

// readBits reads a k-bit field, highest bit first. END if the field is incomplete.
func readBits(k int) int {
	if pos+k > totalBits {
		die("END")
	}
	v := 0
	for i := 0; i < k; i++ {
		v = v<<1 | readBit()
	}
	return v
}

func alignByte() {
	pos = (pos + 7) &^ 7
}

// huff is a canonical prefix code built from code lengths.
type huff struct {
	count [maxLen + 1]int
	syms  []int // symbols sorted by (length, symbol)
	n     int   // number of used symbols
}

func build(lens []int) *huff {
	h := &huff{}
	for _, l := range lens {
		if l > 0 {
			h.count[l]++
			h.n++
		}
	}
	for l := 1; l <= maxLen; l++ {
		for s, ll := range lens {
			if ll == l {
				h.syms = append(h.syms, s)
			}
		}
	}
	return h
}

// decode reads one symbol, one bit at a time, highest code bit first.
func (h *huff) decode() int {
	if h.n == 0 {
		die("CODE")
	}
	if h.n == 1 && h.count[1] == 1 {
		// the only code is "0"; "1" is an error
		if readBit() == 0 {
			return h.syms[0]
		}
		die("CODE")
	}
	code, first, index := 0, 0, 0
	for l := 1; l <= maxLen; l++ {
		code |= readBit()
		cnt := h.count[l]
		if code < first+cnt {
			return h.syms[index+code-first]
		}
		index += cnt
		first = (first + cnt) << 1
		code <<= 1
	}
	die("CODE")
	return 0
}

// kraftFull reports whether the lengths use up the code space exactly.
func kraftFull(lens []int) bool {
	sum := 0
	for _, l := range lens {
		if l > 0 {
			sum += 1 << (maxLen - l)
		}
	}
	return sum == 1<<maxLen
}

func fixedTables() (*huff, *huff) {
	lens := make([]int, 384)
	for i := range lens {
		if i < 256 {
			lens[i] = 9
		} else {
			lens[i] = 8
		}
	}
	dl := make([]int, 32)
	for i := range dl {
		dl[i] = 5
	}
	return build(lens), build(dl)
}

func readTables() (*huff, *huff) {
	a := readBits(9) + 257
	if a > 512 {
		die("TABLE")
	}
	b := readBits(5) + 1
	total := a + b
	lens := make([]int, total)
	for i := 0; i < total; {
		c := readBits(4)
		switch {
		case c <= 12:
			lens[i] = c
			i++
		case c == 13:
			if i == 0 {
				die("TABLE")
			}
			r := 3 + readBits(2)
			if i+r > total {
				die("TABLE")
			}
			prev := lens[i-1]
			for k := 0; k < r; k++ {
				lens[i] = prev
				i++
			}
		case c == 14:
			r := 3 + readBits(4)
			if i+r > total {
				die("TABLE")
			}
			i += r // lens are already zero
		default: // 15
			r := 19 + readBits(7)
			if i+r > total {
				die("TABLE")
			}
			i += r
		}
	}
	lit := lens[:a]
	dist := lens[a:]
	if lit[256] == 0 {
		die("TABLE")
	}
	if !kraftFull(lit) {
		die("TABLE")
	}
	nd, lastLen := 0, 0
	for _, l := range dist {
		if l > 0 {
			nd++
			lastLen = l
		}
	}
	special := nd == 0 || (nd == 1 && lastLen == 1)
	if !special && !kraftFull(dist) {
		die("TABLE")
	}
	return build(lit), build(dist)
}

func decodeBlock(lit, dist *huff) {
	for {
		s := lit.decode()
		if s < 256 {
			out = append(out, byte(s))
			continue
		}
		if s == 256 {
			return
		}
		var length int
		if s <= 264 {
			length = s - 254
		} else {
			q := (s - 265) / 4
			r := (s - 265) % 4
			if q > 15 {
				die("CODE")
			}
			length = 11 + 8*((1<<q)-1) + r*(1<<(q+1)) + readBits(q+1)
		}
		ds := dist.decode()
		var d int
		switch {
		case version == 2 && ds == 0:
			if !haveLast {
				die("DISTANCE")
			}
			d = lastDist
		case ds < 4:
			d = ds + 1
		default:
			q := (ds - 4) / 2
			r := (ds - 4) % 2
			d = 5 + 4*((1<<q)-1) + r*(1<<(q+1)) + readBits(q+1)
		}
		if d > len(out) {
			die("DISTANCE")
		}
		haveLast = true
		lastDist = d
		for k := 0; k < length; k++ {
			out = append(out, out[len(out)-d])
		}
	}
}

func storedBlock() {
	alignByte()
	n := readBits(16)
	nn := readBits(16)
	if n != (^nn)&0xFFFF {
		die("LENGTH")
	}
	if pos+8*n > totalBits {
		die("END")
	}
	start := pos / 8
	out = append(out, data[start:start+n]...)
	pos += 8 * n
}

func decodeAll() {
	if readBits(16) != 0x5A4B {
		die("MAGIC")
	}
	version = readBits(8)
	if version != 1 && version != 2 {
		die("VERSION")
	}
	for {
		last := readBit()
		typ := readBits(2)
		switch typ {
		case 0:
			storedBlock()
		case 1:
			lit, dist := fixedTables()
			decodeBlock(lit, dist)
		case 2:
			lit, dist := readTables()
			decodeBlock(lit, dist)
		default:
			die("TYPE")
		}
		if last == 1 {
			break
		}
	}
	alignByte()
	sum := uint32(readBits(32))
	a, b := uint32(1), uint32(0)
	for _, x := range out {
		a = (a + uint32(x)) % 65521
		b = (b + a*3) % 65521
	}
	want := b*65536 + a
	if version == 2 {
		want = ^want
	}
	if sum != want {
		die("SUM")
	}
	size := readBits(32)
	if size != len(out) {
		die("SIZE")
	}
	if pos != totalBits {
		die("EXTRA")
	}
}

func run() (name string) {
	defer func() {
		if r := recover(); r != nil {
			f, ok := r.(fail)
			if !ok {
				panic(r)
			}
			name = f.name
		}
	}()
	decodeAll()
	return ""
}

func escape(b byte) string {
	switch {
	case b == '\\':
		return `\\`
	case b == '\n':
		return `\n`
	case b >= 32 && b <= 126:
		return string(rune(b))
	default:
		return fmt.Sprintf("\\x%02x", b)
	}
}

func main() {
	input, _ := io.ReadAll(os.Stdin)

	var nib []byte
	for _, c := range input {
		switch {
		case c == ' ' || c == '\n':
		case c >= '0' && c <= '9':
			nib = append(nib, c-'0')
		case c >= 'a' && c <= 'f':
			nib = append(nib, c-'a'+10)
		case c >= 'A' && c <= 'F':
			nib = append(nib, c-'A'+10)
		default:
			fmt.Println("ERROR HEX")
			return
		}
	}
	if len(nib)%2 != 0 {
		fmt.Println("ERROR HEX")
		return
	}
	data = make([]byte, len(nib)/2)
	for i := range data {
		data[i] = nib[2*i]<<4 | nib[2*i+1]
	}
	totalBits = len(data) * 8

	if name := run(); name != "" {
		fmt.Printf("ERROR %s\n", name)
		return
	}

	h := uint32(2166136261)
	for _, x := range out {
		h ^= uint32(x)
		h *= 16777619
	}

	var sb strings.Builder
	fmt.Fprintf(&sb, "OK %d %08x\n", len(out), h)
	n := len(out)
	if n > 200 {
		n = 200
	}
	lineLen := 0
	for i := 0; i < n; i++ {
		e := escape(out[i])
		if lineLen+len(e) > 64 {
			sb.WriteByte('\n')
			lineLen = 0
		}
		sb.WriteString(e)
		lineLen += len(e)
	}
	if n > 0 {
		sb.WriteByte('\n')
	}
	os.Stdout.WriteString(sb.String())
}
