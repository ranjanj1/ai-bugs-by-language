package main

import (
	"bufio"
	"bytes"
	"os"
	"strconv"
	"strings"
)

// wordT is one distinct training word: its current token list and how often it occurs.
type wordT struct {
	toks []int32
	freq int32
}

// hent is a candidate pair (a, b) with the count cnt it had when it was pushed.
type hent struct {
	cnt int32
	a   int32
	b   int32
}

var (
	out     *bufio.Writer
	N       int                 // token ids reserved: 256 + maxMerges
	exp     [][]byte            // byte string of every token
	mergeA  []int32             // first token of merge i (new token 256+i)
	mergeB  []int32             // second token of merge i
	pairNew []int32             // pairNew[a*N+b] = new token of pair (a,b), 0 if none
	cnt     []int32             // weighted count of every pair, index a*N+b
	oldv    []int32             // count of a pair before the current merge changed it
	mark    []int32             // merge stamp for which oldv was recorded
	heap    []hent              // lazy max-heap of candidate pairs
	wl      map[int32][]int32   // pair key -> indices of words that may contain it
	words   []wordT             // distinct training words
	wordIdx map[string]int32    // word -> index in words
	touched []int32             // pair keys changed during the current merge
	encBuf  []int32             // scratch buffer for encoding
)

func main() {
	r := bufio.NewReaderSize(os.Stdin, 1<<20)
	out = bufio.NewWriterSize(os.Stdout, 1<<20)
	defer out.Flush()

	header, _ := readLine(r)
	maxMerges := parseK(header)

	wordIdx = make(map[string]int32)
	for {
		line, ok := readLine(r)
		if !ok || isMarker(line, "---") {
			break
		}
		addWords(line)
	}
	train(maxMerges)

	for {
		line, ok := readLine(r)
		if !ok {
			return
		}
		if isMarker(line, "===") {
			break
		}
		encodeLine(line)
	}

	for {
		line, ok := readLine(r)
		if !ok {
			return
		}
		decodeLine(line)
	}
}

// readLine returns the next line without its "\n". ok is false at end of input.
func readLine(r *bufio.Reader) ([]byte, bool) {
	line, err := r.ReadBytes('\n')
	if len(line) == 0 && err != nil {
		return nil, false
	}
	if n := len(line); n > 0 && line[n-1] == '\n' {
		line = line[:n-1]
	}
	return line, true
}

func isMarker(line []byte, m string) bool {
	if n := len(line); n > 0 && line[n-1] == '\r' {
		line = line[:n-1]
	}
	return string(line) == m
}

func parseK(header []byte) int {
	f := strings.Fields(string(header))
	if len(f) < 2 {
		return 0
	}
	k, err := strconv.Atoi(f[1])
	if err != nil || k < 0 {
		return 0
	}
	return k
}

// splitWords: every space starts a new word; the first word starts at the line start.
func splitWords(line []byte) [][]byte {
	var res [][]byte
	n := len(line)
	start := 0
	for i := 1; i <= n; i++ {
		if i == n || line[i] == ' ' {
			res = append(res, line[start:i])
			start = i
		}
	}
	return res
}

func addWords(line []byte) {
	for _, w := range splitWords(line) {
		idx, ok := wordIdx[string(w)]
		if !ok {
			idx = int32(len(words))
			toks := make([]int32, len(w))
			for i, c := range w {
				toks[i] = int32(c)
			}
			words = append(words, wordT{toks: toks})
			wordIdx[string(w)] = idx
		}
		words[idx].freq++
	}
}

// ---------- priority of pairs ----------

// better reports whether candidate x must be chosen before candidate y.
// Higher count first; then the first token by (byte string, id), then the second token likewise.
func better(x, y hent) bool {
	if x.cnt != y.cnt {
		return x.cnt > y.cnt
	}
	if x.a != y.a {
		c := bytes.Compare(exp[x.a], exp[y.a])
		if c != 0 {
			return c < 0
		}
		return x.a < y.a
	}
	if x.b != y.b {
		c := bytes.Compare(exp[x.b], exp[y.b])
		if c != 0 {
			return c < 0
		}
		return x.b < y.b
	}
	return false
}

func heapPush(e hent) {
	heap = append(heap, e)
	i := len(heap) - 1
	for i > 0 {
		p := (i - 1) / 2
		if !better(heap[i], heap[p]) {
			break
		}
		heap[i], heap[p] = heap[p], heap[i]
		i = p
	}
}

func heapPop() hent {
	top := heap[0]
	last := len(heap) - 1
	heap[0] = heap[last]
	heap = heap[:last]
	n := len(heap)
	i := 0
	for {
		l := 2*i + 1
		if l >= n {
			break
		}
		best := l
		if r := l + 1; r < n && better(heap[r], heap[l]) {
			best = r
		}
		if !better(heap[best], heap[i]) {
			break
		}
		heap[i], heap[best] = heap[best], heap[i]
		i = best
	}
	return top
}

// popBest returns the valid best pair (count >= 2), or false if none is left.
// Entries may be stale: a stale entry with a count that is still >= 2 is re-pushed
// with the current count; others are dropped.
func popBest() (hent, bool) {
	for len(heap) > 0 {
		e := heapPop()
		pk := int(e.a)*N + int(e.b)
		c := cnt[pk]
		if c == e.cnt {
			return e, true
		}
		if c >= 2 {
			heapPush(hent{c, e.a, e.b})
		}
	}
	return hent{}, false
}

// touch records the count of pair key k before the first change in this merge.
func touch(k int, stamp int32) {
	if mark[k] != stamp {
		mark[k] = stamp
		oldv[k] = cnt[k]
		touched = append(touched, int32(k))
	}
}

// ---------- training ----------

func train(maxMerges int) {
	N = 256 + maxMerges
	exp = make([][]byte, 256, N)
	for i := 0; i < 256; i++ {
		exp[i] = []byte{byte(i)}
	}
	sz := N * N
	cnt = make([]int32, sz)
	oldv = make([]int32, sz)
	mark = make([]int32, sz)
	pairNew = make([]int32, sz)
	wl = make(map[int32][]int32)

	for wi := range words {
		toks := words[wi].toks
		f := words[wi].freq
		w32 := int32(wi)
		for i := 0; i+1 < len(toks); i++ {
			key := int(toks[i])*N + int(toks[i+1])
			cnt[key] += f
			k32 := int32(key)
			lst := wl[k32]
			if len(lst) == 0 || lst[len(lst)-1] != w32 {
				wl[k32] = append(lst, w32)
			}
		}
	}

	heap = heap[:0]
	for key := 0; key < sz; key++ {
		if cnt[key] >= 2 {
			heapPush(hent{cnt[key], int32(key / N), int32(key % N)})
		}
	}

	seen := make([]int32, len(words))
	for it := 0; it < maxMerges; it++ {
		e, ok := popBest()
		if !ok {
			break
		}
		a, b := e.a, e.b
		X := int32(256 + it)
		pk := int(a)*N + int(b)
		pk32 := int32(pk)
		list := wl[pk32]
		delete(wl, pk32)

		mergeA = append(mergeA, a)
		mergeB = append(mergeB, b)
		pairNew[pk] = X
		ea, eb := exp[a], exp[b]
		ne := make([]byte, 0, len(ea)+len(eb))
		ne = append(ne, ea...)
		ne = append(ne, eb...)
		exp = append(exp, ne)

		out.WriteString(strconv.Itoa(256 + it))
		out.WriteByte(' ')
		out.WriteString(strconv.Itoa(int(a)))
		out.WriteByte(' ')
		out.WriteString(strconv.Itoa(int(b)))
		out.WriteByte(' ')
		out.WriteString(strconv.Itoa(int(e.cnt)))
		out.WriteByte('\n')

		stamp := int32(it + 1)
		touched = touched[:0]
		for _, wi := range list {
			if seen[wi] == stamp {
				continue
			}
			seen[wi] = stamp
			toks := words[wi].toks
			has := false
			for i := 0; i+1 < len(toks); i++ {
				if toks[i] == a && toks[i+1] == b {
					has = true
					break
				}
			}
			if !has {
				continue
			}
			f := words[wi].freq

			// remove the old adjacencies that touch a or b
			for i := 0; i+1 < len(toks); i++ {
				x, y := toks[i], toks[i+1]
				if x == a || x == b || y == a || y == b {
					q := int(x)*N + int(y)
					touch(q, stamp)
					cnt[q] -= f
				}
			}

			// replace left to right, non-overlapping (in place, write index never passes read index)
			n := len(toks)
			j := 0
			for i := 0; i < n; {
				if i+1 < n && toks[i] == a && toks[i+1] == b {
					toks[j] = X
					i += 2
				} else {
					toks[j] = toks[i]
					i++
				}
				j++
			}
			toks = toks[:j]
			words[wi].toks = toks

			// add the new adjacencies that touch a, b or X
			for i := 0; i+1 < j; i++ {
				x, y := toks[i], toks[i+1]
				if x == a || x == b || y == a || y == b || x == X || y == X {
					q := int(x)*N + int(y)
					touch(q, stamp)
					cnt[q] += f
				}
				if x == X || y == X {
					q32 := int32(int(x)*N + int(y))
					lst := wl[q32]
					if len(lst) == 0 || lst[len(lst)-1] != wi {
						wl[q32] = append(lst, wi)
					}
				}
			}
		}

		for _, t := range touched {
			tk := int(t)
			if cnt[tk] >= 2 && cnt[tk] > oldv[tk] {
				heapPush(hent{cnt[tk], int32(tk / N), int32(tk % N)})
			}
		}
	}
}

// ---------- encoding ----------

// encodeWord applies the learned merges in order of their ids to one word.
func encodeWord(w []byte, buf []int32) []int32 {
	toks := buf[:0]
	for _, c := range w {
		toks = append(toks, int32(c))
	}
	for {
		var best int32
		n := len(toks)
		for i := 0; i+1 < n; i++ {
			v := pairNew[int(toks[i])*N+int(toks[i+1])]
			if v != 0 && (best == 0 || v < best) {
				best = v
			}
		}
		if best == 0 {
			break
		}
		a, b := mergeA[best-256], mergeB[best-256]
		j := 0
		for i := 0; i < n; {
			if i+1 < n && toks[i] == a && toks[i+1] == b {
				toks[j] = best
				i += 2
			} else {
				toks[j] = toks[i]
				i++
			}
			j++
		}
		toks = toks[:j]
	}
	return toks
}

func encodeLine(line []byte) {
	first := true
	for _, w := range splitWords(line) {
		encBuf = encodeWord(w, encBuf)
		for _, t := range encBuf {
			if !first {
				out.WriteByte(' ')
			}
			first = false
			out.WriteString(strconv.Itoa(int(t)))
		}
	}
	out.WriteByte('\n')
}

// ---------- decoding ----------

// writeDecoded prints bytes as text: invalid UTF-8 uses the maximal-subpart rule
// with U+FFFD, and newline, carriage return and tab are written as escapes.
func writeDecoded(b []byte) {
	n := len(b)
	i := 0
	for i < n {
		c := b[i]
		if c < 0x80 {
			switch c {
			case '\n':
				out.WriteString(`\n`)
			case '\r':
				out.WriteString(`\r`)
			case '\t':
				out.WriteString(`\t`)
			default:
				out.WriteByte(c)
			}
			i++
			continue
		}
		need := 0
		lo, hi := byte(0x80), byte(0xBF)
		switch {
		case c >= 0xC2 && c <= 0xDF:
			need = 1
		case c == 0xE0:
			need = 2
			lo = 0xA0
		case c >= 0xE1 && c <= 0xEC, c == 0xEE, c == 0xEF:
			need = 2
		case c == 0xED:
			need = 2
			hi = 0x9F
		case c == 0xF0:
			need = 3
			lo = 0x90
		case c >= 0xF1 && c <= 0xF3:
			need = 3
		case c == 0xF4:
			need = 3
			hi = 0x8F
		}
		if need == 0 {
			out.WriteString("�")
			i++
			continue
		}
		j := i + 1
		ok := true
		for step := 0; step < need; step++ {
			if j >= n {
				ok = false
				break
			}
			d := b[j]
			l, h := byte(0x80), byte(0xBF)
			if step == 0 {
				l, h = lo, hi
			}
			if d < l || d > h {
				ok = false
				break
			}
			j++
		}
		if ok {
			out.Write(b[i:j])
		} else {
			out.WriteString("�")
		}
		i = j
	}
}

func decodeLine(line []byte) {
	fields := strings.Fields(string(line))
	var buf []byte
	for _, f := range fields {
		v, err := strconv.Atoi(f)
		if err != nil || v < 0 || v >= len(exp) {
			out.WriteString("BAD\n")
			return
		}
		buf = append(buf, exp[v]...)
	}
	writeDecoded(buf)
	out.WriteByte('\n')
}
