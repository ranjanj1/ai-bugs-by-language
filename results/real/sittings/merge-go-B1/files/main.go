package main

import (
	"bufio"
	"bytes"
	"io"
	"os"
	"strconv"
	"strings"
)

// merge records one learned pair: token id 256+index = a + b.
type merge struct {
	a, b int32
	cnt  int32
}

// entry is a heap candidate: pair (a,b) with the count it had when pushed.
type entry struct {
	c    int32
	a, b int32
}

// toks holds the byte string of every token.
var toks [][]byte

// cmpTok orders tokens by byte string, then by id.
func cmpTok(p, q int32) int {
	if p == q {
		return 0
	}
	if c := bytes.Compare(toks[p], toks[q]); c != 0 {
		return c
	}
	if p < q {
		return -1
	}
	return 1
}

// entryLess: higher count first; then smaller first token, then smaller second token.
func entryLess(x, y entry) bool {
	if x.c != y.c {
		return x.c > y.c
	}
	if c := cmpTok(x.a, y.a); c != 0 {
		return c < 0
	}
	return cmpTok(x.b, y.b) < 0
}

type maxHeap []entry

func (h *maxHeap) push(e entry) {
	a := append(*h, e)
	i := len(a) - 1
	for i > 0 {
		p := (i - 1) / 2
		if !entryLess(a[i], a[p]) {
			break
		}
		a[i], a[p] = a[p], a[i]
		i = p
	}
	*h = a
}

func (h *maxHeap) pop() entry {
	a := *h
	top := a[0]
	n := len(a) - 1
	a[0] = a[n]
	a = a[:n]
	i := 0
	for {
		l := 2*i + 1
		if l >= n {
			break
		}
		m := l
		if r := l + 1; r < n && entryLess(a[r], a[l]) {
			m = r
		}
		if !entryLess(a[m], a[i]) {
			break
		}
		a[i], a[m] = a[m], a[i]
		i = m
	}
	*h = a
	return top
}

// splitWords splits a line before every space. Each word is a space plus the
// following non-space bytes, except the first word which has no leading space
// if the line does not start with one.
func splitWords(line []byte) [][]byte {
	var words [][]byte
	start := 0
	for i := 1; i < len(line); i++ {
		if line[i] == ' ' {
			words = append(words, line[start:i])
			start = i
		}
	}
	if len(line) > 0 {
		words = append(words, line[start:])
	}
	return words
}

func concat(x, y []byte) []byte {
	r := make([]byte, 0, len(x)+len(y))
	r = append(r, x...)
	return append(r, y...)
}

// learn performs up to k merges over the word multiset given by freq.
func learn(freq map[string]int, k int) []merge {
	N := 256 + k
	n32 := int32(N)
	toks = make([][]byte, 256, N)
	for i := 0; i < 256; i++ {
		toks[i] = []byte{byte(i)}
	}

	// Unique words with multiplicities; identical words behave identically,
	// so weighting by frequency gives exactly the counts over all occurrences.
	seqs := make([][]int32, 0, len(freq))
	wts := make([]int32, 0, len(freq))
	for w, f := range freq {
		s := make([]int32, len(w))
		for i := 0; i < len(w); i++ {
			s[i] = int32(w[i])
		}
		seqs = append(seqs, s)
		wts = append(wts, int32(f))
	}

	cnt := make([]int32, N*N)
	pairWords := make(map[int32][]int32)
	for wi, s := range seqs {
		w := wts[wi]
		for j := 0; j+1 < len(s); j++ {
			key := s[j]*n32 + s[j+1]
			cnt[key] += w
			lst := pairWords[key]
			if len(lst) == 0 || lst[len(lst)-1] != int32(wi) {
				pairWords[key] = append(lst, int32(wi))
			}
		}
	}

	var hp maxHeap
	for key := range pairWords {
		if c := cnt[key]; c > 0 {
			hp.push(entry{c, key / n32, key % n32})
		}
	}

	var merges []merge
	mark := make([]bool, N*N)
	for m := 0; m < k; m++ {
		// Lazy max-heap: stored counts may be stale (too high); fix them on pop.
		var best entry
		found := false
		for len(hp) > 0 {
			e := hp.pop()
			key := e.a*n32 + e.b
			c := cnt[key]
			if c == 0 {
				continue
			}
			if c != e.c {
				e.c = c
				hp.push(e)
				continue
			}
			best = e
			found = true
			break
		}
		if !found || best.c < 2 {
			break
		}

		a, b := best.a, best.b
		nid := int32(256 + m)
		toks = append(toks, concat(toks[a], toks[b]))
		merges = append(merges, merge{a, b, best.c})

		key := a*n32 + b
		list := pairWords[key]
		delete(pairWords, key)

		var touched []int32
		for _, wi := range list {
			s := seqs[wi]
			has := false
			for j := 0; j+1 < len(s); j++ {
				if s[j] == a && s[j+1] == b {
					has = true
					break
				}
			}
			if !has {
				continue
			}
			w := wts[wi]
			// Remove this word's old pair counts.
			for j := 0; j+1 < len(s); j++ {
				cnt[s[j]*n32+s[j+1]] -= w
			}
			// Replace (a,b) left to right, non-overlapping, in place.
			i, j := 0, 0
			for i < len(s) {
				if i+1 < len(s) && s[i] == a && s[i+1] == b {
					s[j] = nid
					i += 2
				} else {
					s[j] = s[i]
					i++
				}
				j++
			}
			s = s[:j]
			seqs[wi] = s
			// Add the new pair counts. Only pairs containing nid can gain count.
			for t := 0; t+1 < len(s); t++ {
				x, y := s[t], s[t+1]
				k2 := x*n32 + y
				cnt[k2] += w
				if x == nid || y == nid {
					if !mark[k2] {
						mark[k2] = true
						touched = append(touched, k2)
					}
					lst := pairWords[k2]
					if len(lst) == 0 || lst[len(lst)-1] != wi {
						pairWords[k2] = append(lst, wi)
					}
				}
			}
		}
		for _, k2 := range touched {
			mark[k2] = false
			if c := cnt[k2]; c > 0 {
				hp.push(entry{c, k2 / n32, k2 % n32})
			}
		}
	}
	return merges
}

// encodeWord applies learned merges in order of learning until none apply.
func encodeWord(w []byte, pairIdx []int32, NN int, merges []merge) []int32 {
	s := make([]int32, len(w))
	for i := range w {
		s[i] = int32(w[i])
	}
	n32 := int32(NN)
	for {
		best := int32(0)
		for j := 0; j+1 < len(s); j++ {
			r := pairIdx[s[j]*n32+s[j+1]]
			if r != 0 && (best == 0 || r < best) {
				best = r
			}
		}
		if best == 0 {
			break
		}
		m := int(best - 1)
		a, b := merges[m].a, merges[m].b
		nid := int32(256 + m)
		i, j := 0, 0
		for i < len(s) {
			if i+1 < len(s) && s[i] == a && s[i+1] == b {
				s[j] = nid
				i += 2
			} else {
				s[j] = s[i]
				i++
			}
			j++
		}
		s = s[:j]
	}
	return s
}

// writeDecoded writes bytes as UTF-8 text, replacing invalid sequences with
// U+FFFD (one per maximal valid prefix, or per single byte), and escaping
// newline, carriage return and tab.
func writeDecoded(w *bufio.Writer, bs []byte) {
	n := len(bs)
	i := 0
	for i < n {
		b := bs[i]
		if b < 0x80 {
			switch b {
			case '\n':
				w.WriteString(`\n`)
			case '\r':
				w.WriteString(`\r`)
			case '\t':
				w.WriteString(`\t`)
			default:
				w.WriteByte(b)
			}
			i++
			continue
		}
		need := 0
		lo, hi := byte(0x80), byte(0xBF)
		switch {
		case b >= 0xC2 && b <= 0xDF:
			need = 1
		case b == 0xE0:
			need = 2
			lo = 0xA0
		case b >= 0xE1 && b <= 0xEC:
			need = 2
		case b == 0xED:
			need = 2
			hi = 0x9F
		case b >= 0xEE && b <= 0xEF:
			need = 2
		case b == 0xF0:
			need = 3
			lo = 0x90
		case b >= 0xF1 && b <= 0xF3:
			need = 3
		case b == 0xF4:
			need = 3
			hi = 0x8F
		}
		if need == 0 {
			w.WriteString("�")
			i++
			continue
		}
		j := i + 1
		complete := true
		for k := 0; k < need; k++ {
			if j >= n {
				complete = false
				break
			}
			c := bs[j]
			l, h := byte(0x80), byte(0xBF)
			if k == 0 {
				l, h = lo, hi
			}
			if c < l || c > h {
				complete = false
				break
			}
			j++
		}
		if complete {
			w.Write(bs[i:j])
		} else {
			w.WriteString("�")
		}
		i = j
	}
}

func isMarker(line []byte, m string) bool {
	return string(bytes.TrimSuffix(line, []byte{'\r'})) == m
}

func main() {
	data, _ := io.ReadAll(os.Stdin)
	lines := bytes.Split(data, []byte{'\n'})
	if len(lines) > 0 && len(lines[len(lines)-1]) == 0 {
		lines = lines[:len(lines)-1]
	}

	k := 0
	idx := 0
	if len(lines) > 0 {
		f := strings.Fields(string(lines[0]))
		if len(f) >= 2 {
			if v, err := strconv.Atoi(f[1]); err == nil {
				k = v
			}
		}
		idx = 1
	}

	freq := make(map[string]int)
	for idx < len(lines) && !isMarker(lines[idx], "---") {
		for _, wd := range splitWords(lines[idx]) {
			freq[string(wd)]++
		}
		idx++
	}
	idx++

	var enc [][]byte
	for idx < len(lines) && !isMarker(lines[idx], "===") {
		enc = append(enc, lines[idx])
		idx++
	}
	idx++

	var dec [][]byte
	if idx < len(lines) {
		dec = lines[idx:]
	}

	merges := learn(freq, k)
	NN := 256 + len(merges)

	out := bufio.NewWriterSize(os.Stdout, 1<<20)
	defer out.Flush()

	buf := make([]byte, 0, 64)
	for i, m := range merges {
		buf = buf[:0]
		buf = strconv.AppendInt(buf, int64(256+i), 10)
		buf = append(buf, ' ')
		buf = strconv.AppendInt(buf, int64(m.a), 10)
		buf = append(buf, ' ')
		buf = strconv.AppendInt(buf, int64(m.b), 10)
		buf = append(buf, ' ')
		buf = strconv.AppendInt(buf, int64(m.cnt), 10)
		buf = append(buf, '\n')
		out.Write(buf)
	}

	pairIdx := make([]int32, NN*NN)
	for i, m := range merges {
		pairIdx[int(m.a)*NN+int(m.b)] = int32(i + 1)
	}

	for _, line := range enc {
		first := true
		for _, wd := range splitWords(line) {
			for _, t := range encodeWord(wd, pairIdx, NN, merges) {
				if !first {
					out.WriteByte(' ')
				}
				first = false
				buf = buf[:0]
				buf = strconv.AppendInt(buf, int64(t), 10)
				out.Write(buf)
			}
		}
		out.WriteByte('\n')
	}

	for _, line := range dec {
		fs := strings.Fields(string(line))
		var bs []byte
		bad := false
		for _, f := range fs {
			v, err := strconv.Atoi(f)
			if err != nil || v < 0 || v >= NN {
				bad = true
				break
			}
			bs = append(bs, toks[v]...)
		}
		if bad {
			out.WriteString("BAD\n")
		} else {
			writeDecoded(out, bs)
			out.WriteByte('\n')
		}
	}
}
