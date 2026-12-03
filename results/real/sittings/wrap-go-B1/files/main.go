package main

import (
	"bufio"
	"io"
	"os"
	"sort"
	"strconv"
	"strings"
)

const softHyphen rune = 0x00AD

// cwidth returns the display width of a character.
func cwidth(r rune) int {
	switch {
	case r >= 0x0300 && r <= 0x036F,
		r == 0x200B, r == 0x200D,
		r >= 0xFE00 && r <= 0xFE0F,
		r == softHyphen:
		return 0
	case r >= 0x1100 && r <= 0x115F,
		r >= 0x2E80 && r <= 0x303E,
		r >= 0x3041 && r <= 0x33FF,
		r >= 0x3400 && r <= 0x4DBF,
		r >= 0x4E00 && r <= 0x9FFF,
		r >= 0xAC00 && r <= 0xD7A3,
		r >= 0xFF00 && r <= 0xFF60,
		r >= 0x1F300 && r <= 0x1F64F:
		return 2
	}
	return 1
}

// word is a whitespace-free token of a paragraph with precomputed data.
type word struct {
	r       []rune
	pre     []int // pre[i] is the width of r[:i]
	soft    []int // indices of soft hyphens in r, ascending
	lastPos int   // index of the last rune with width > 0, or -1
}

func newWord(r []rune) *word {
	w := &word{r: r, pre: make([]int, len(r)+1), lastPos: -1}
	for i, c := range r {
		cw := cwidth(c)
		w.pre[i+1] = w.pre[i] + cw
		if cw > 0 {
			w.lastPos = i
		}
		if c == softHyphen {
			w.soft = append(w.soft, i)
		}
	}
	return w
}

// rule1 returns the last soft hyphen s (s >= pos) such that the part r[pos:s]
// has width > 0, the part r[s+1:] has width > 0, and r[pos:s] plus a hyphen
// fits in room after start columns.
func (w *word) rule1(pos, start, room int) (int, bool) {
	lo := sort.SearchInts(w.soft, pos)
	// The predicate "fits and has a visible char after" is true for a prefix
	// of the candidates, so binary search finds the last one that satisfies it.
	j := lo + sort.Search(len(w.soft)-lo, func(k int) bool {
		s := w.soft[lo+k]
		return !(s < w.lastPos && start+w.pre[s]-w.pre[pos]+1 <= room)
	})
	if j-1 < lo {
		return 0, false
	}
	s := w.soft[j-1]
	if w.pre[s]-w.pre[pos] <= 0 {
		return 0, false
	}
	return s, true
}

// printed returns the runes as a string with soft hyphens removed.
func printed(rs []rune) string {
	var sb strings.Builder
	for _, c := range rs {
		if c != softHyphen {
			sb.WriteRune(c)
		}
	}
	return sb.String()
}

// lword is a printed word on a line together with its width.
type lword struct {
	text string
	w    int
}

type layout struct {
	width int
	a, b  int
	align string
	out   *bufio.Writer
	lines [][]lword // completed lines of the current paragraph
	cur   []lword   // line being filled
	curW  int       // sum of the widths of the words in cur
}

func (L *layout) indentFor(idx int) int {
	if idx == 0 {
		return L.a
	}
	return L.b
}

func (L *layout) endLine() {
	L.lines = append(L.lines, L.cur)
	L.cur = nil
	L.curW = 0
}

func (L *layout) addText(line string) {
	for _, t := range splitWords(line) {
		L.addWord(t)
	}
}

// addWord places one word into the paragraph, applying the fill rules.
func (L *layout) addWord(rs []rune) {
	w := newWord(rs)
	n := len(rs)
	pos := 0
	for pos < n {
		k := len(L.cur)
		start := 0
		if k > 0 {
			start = L.curW + k // used width plus the space before the word
		}
		room := L.width - L.indentFor(len(L.lines))
		restW := w.pre[n] - w.pre[pos]
		if start+restW <= room {
			L.cur = append(L.cur, lword{printed(rs[pos:]), restW})
			L.curW += restW
			return
		}
		// Rule 1: split at a soft hyphen.
		if p, ok := w.rule1(pos, start, room); ok {
			bw := w.pre[p] - w.pre[pos]
			L.cur = append(L.cur, lword{printed(rs[pos:p]) + "-", bw + 1})
			L.curW += bw + 1
			L.endLine()
			pos = p + 1
			continue
		}
		// Rule 2: end the line and retry on the next one.
		if k > 0 {
			L.endLine()
			continue
		}
		// Rule 3: take as many characters as fit (at least one), plus the
		// zero-width characters right after them.
		i, acc := pos, 0
		for i < n {
			cw := w.pre[i+1] - w.pre[i]
			if i > pos && cw > 0 && acc+cw > room {
				break
			}
			acc += cw
			i++
		}
		L.cur = append(L.cur, lword{printed(rs[pos:i]), acc})
		L.curW += acc
		L.endLine()
		pos = i
	}
}

// flush ends the current paragraph and prints its lines.
func (L *layout) flush() {
	if len(L.cur) > 0 {
		L.endLine()
	}
	for i, ln := range L.lines {
		L.render(ln, i, i == len(L.lines)-1)
	}
	L.lines = nil
}

func spaces(n int) string {
	if n <= 0 {
		return ""
	}
	return strings.Repeat(" ", n)
}

// render prints one line of a paragraph. idx is its 0-based index in the
// paragraph and last tells whether it is the last line of the paragraph.
func (L *layout) render(ln []lword, idx int, last bool) {
	k := len(ln)
	tw := 0
	for _, x := range ln {
		tw += x.w
	}
	ind := L.indentFor(idx)
	room := L.width - ind
	textW := tw
	if k > 0 {
		textW += k - 1
	}
	w := L.out
	w.WriteString(spaces(ind))
	single := func() {
		for g, x := range ln {
			w.WriteString(x.text)
			if g < k-1 {
				w.WriteByte(' ')
			}
		}
	}
	switch L.align {
	case "right":
		w.WriteString(spaces(room - textW))
		single()
	case "center":
		w.WriteString(spaces((room - textW) / 2))
		single()
	case "justify":
		gaps := k - 1
		S := room - tw // columns available for the gaps
		if last || k < 2 || S < gaps {
			single()
			break
		}
		base, extra := S/gaps, S%gaps
		for g, x := range ln {
			w.WriteString(x.text)
			if g < gaps {
				sz := base
				if idx%2 == 0 {
					// first, third, ... line: extra columns from the left
					if g < extra {
						sz++
					}
				} else if g >= gaps-extra {
					// second, fourth, ... line: extra columns from the right
					sz++
				}
				w.WriteString(spaces(sz))
			}
		}
	default:
		single()
	}
	w.WriteByte('\n')
}

// splitWords splits a text on spaces and tabs only.
func splitWords(s string) [][]rune {
	var res [][]rune
	var cur []rune
	for _, c := range s {
		if c == ' ' || c == '\t' {
			if len(cur) > 0 {
				res = append(res, cur)
				cur = nil
			}
		} else {
			cur = append(cur, c)
		}
	}
	if len(cur) > 0 {
		res = append(res, cur)
	}
	return res
}

// splitSp splits a command line on spaces and tabs only.
func splitSp(s string) []string {
	return strings.FieldsFunc(s, func(r rune) bool { return r == ' ' || r == '\t' })
}

func isBlank(s string) bool {
	for i := 0; i < len(s); i++ {
		if s[i] != ' ' && s[i] != '\t' {
			return false
		}
	}
	return true
}

// preLine expands tabs and cuts a line of a .pre block to the width.
func preLine(line string, width int) string {
	var sb strings.Builder
	acc := 0
	cut := false
	for _, c := range line {
		if cut {
			break
		}
		if c == '\t' {
			n := 8 - acc%8
			for j := 0; j < n; j++ {
				if acc+1 > width {
					cut = true
					break
				}
				sb.WriteByte(' ')
				acc++
			}
			continue
		}
		if c == softHyphen {
			continue
		}
		cw := cwidth(c)
		if cw > 0 && acc+cw > width {
			break
		}
		sb.WriteRune(c)
		acc += cw
	}
	return sb.String()
}

func main() {
	data, _ := io.ReadAll(os.Stdin)
	text := strings.Split(string(data), "\n")
	if n := len(text); n > 0 && text[n-1] == "" {
		text = text[:n-1]
	}

	out := bufio.NewWriterSize(os.Stdout, 1<<16)
	defer out.Flush()

	L := &layout{width: 40, a: 0, b: 0, align: "left", out: out}
	inPre := false
	prevBlank := false

	for _, line := range text {
		if inPre {
			if line == ".end" {
				inPre = false
				continue
			}
			out.WriteString(preLine(line, L.width))
			out.WriteByte('\n')
			continue
		}
		if isBlank(line) {
			L.flush()
			if !prevBlank {
				out.WriteByte('\n')
			}
			prevBlank = true
			continue
		}
		prevBlank = false
		if line[0] != '.' {
			L.addText(line)
			continue
		}

		L.flush()
		f := splitSp(line)
		name, args := f[0], f[1:]
		ok := false
		switch {
		case name == ".width" && len(args) == 1:
			if n, err := strconv.Atoi(args[0]); err == nil && n >= 5 && n <= 200 {
				L.width = n
				ok = true
			}
		case name == ".indent" && len(args) == 2:
			a, e1 := strconv.Atoi(args[0])
			b, e2 := strconv.Atoi(args[1])
			if e1 == nil && e2 == nil && a >= 0 && b >= 0 {
				L.a, L.b = a, b
				ok = true
			}
		case name == ".align" && len(args) == 1:
			switch args[0] {
			case "left", "right", "center", "justify":
				L.align = args[0]
				ok = true
			}
		case name == ".pre" && len(args) == 0:
			inPre = true
			ok = true
		case name == ".break" && len(args) == 0:
			ok = true
		}
		if !ok {
			out.WriteString("? " + line + "\n")
		}
	}
	L.flush()
}
