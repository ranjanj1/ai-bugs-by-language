package main

import (
	"bufio"
	"io"
	"os"
	"strconv"
	"strings"
)

// Token kinds for one part (segment) of a pattern.
const (
	tkLit = iota
	tkAny
	tkStar
	tkClass
)

type tok struct {
	kind   int
	ch     rune
	neg    bool
	ranges [][2]rune
}

type pattern struct {
	valid      bool // false: the pattern matches nothing
	neg        bool
	folderOnly bool
	anchored   bool
	segs       [][]tok
	isDS       []bool // segment is exactly "**"
}

type result struct {
	ignored bool
	n       int
}

type node struct {
	kids map[string]*node
	done bool
	res  result
}

// parseClass parses a bracket expression starting at r[start] == '['.
// It returns the token, the index after the closing ']', and ok=false when
// there is no closing bracket.
func parseClass(r []rune, start int) (tok, int, bool) {
	n := len(r)
	j := start + 1
	t := tok{kind: tkClass}
	if j < n && (r[j] == '!' || r[j] == '^') {
		t.neg = true
		j++
	}
	first := true
	for j < n {
		c := r[j]
		if c == ']' && !first {
			return t, j + 1, true
		}
		first = false
		var lo rune
		if c == '\\' {
			if j+1 >= n {
				return tok{}, 0, false
			}
			lo = r[j+1]
			j += 2
		} else {
			lo = c
			j++
		}
		if j+1 < n && r[j] == '-' && r[j+1] != ']' {
			var hi rune
			if r[j+1] == '\\' {
				if j+2 >= n {
					return tok{}, 0, false
				}
				hi = r[j+2]
				j += 3
			} else {
				hi = r[j+1]
				j += 2
			}
			t.ranges = append(t.ranges, [2]rune{lo, hi})
		} else {
			t.ranges = append(t.ranges, [2]rune{lo, lo})
		}
	}
	return tok{}, 0, false
}

// parseSegment converts one part of a pattern into tokens.
func parseSegment(r []rune) ([]tok, bool) {
	var toks []tok
	n := len(r)
	i := 0
	for i < n {
		c := r[i]
		switch c {
		case '\\':
			if i+1 >= n {
				return nil, false // unused trailing backslash
			}
			toks = append(toks, tok{kind: tkLit, ch: r[i+1]})
			i += 2
		case '*':
			toks = append(toks, tok{kind: tkStar})
			i++
		case '?':
			toks = append(toks, tok{kind: tkAny})
			i++
		case '[':
			t, next, ok := parseClass(r, i)
			if !ok {
				return nil, false
			}
			toks = append(toks, t)
			i = next
		default:
			toks = append(toks, tok{kind: tkLit, ch: c})
			i++
		}
	}
	return toks, true
}

// compile turns one raw pattern line into a pattern. An inactive line
// (empty, spaces only, comment, or nothing left) yields valid=false.
func compile(line string) pattern {
	s := line
	// Drop trailing spaces, except a space with a backslash right before it.
	for len(s) > 0 && s[len(s)-1] == ' ' {
		if len(s) >= 2 && s[len(s)-2] == '\\' {
			break
		}
		s = s[:len(s)-1]
	}
	if s == "" || s[0] == '#' {
		return pattern{}
	}
	var p pattern
	if s[0] == '!' {
		p.neg = true
		s = s[1:]
	}
	if strings.HasSuffix(s, "/") {
		p.folderOnly = true
		s = s[:len(s)-1]
	}
	if s == "" {
		return pattern{}
	}
	if strings.Contains(s, "/") {
		p.anchored = true
		if s[0] == '/' {
			s = s[1:]
		}
	}
	for _, seg := range strings.Split(s, "/") {
		toks, ok := parseSegment([]rune(seg))
		if !ok {
			return pattern{}
		}
		p.segs = append(p.segs, toks)
		p.isDS = append(p.isDS, len(toks) == 2 && toks[0].kind == tkStar && toks[1].kind == tkStar)
	}
	p.valid = true
	return p
}

func (t *tok) matchClass(c rune) bool {
	in := false
	for _, rg := range t.ranges {
		if c >= rg[0] && c <= rg[1] {
			in = true
			break
		}
	}
	return in != t.neg
}

func single(t *tok, c rune) bool {
	switch t.kind {
	case tkLit:
		return t.ch == c
	case tkAny:
		return true
	case tkClass:
		return t.matchClass(c)
	}
	return false
}

// segMatch matches one segment's tokens against one whole part.
func segMatch(toks []tok, s []rune) bool {
	ti, si := 0, 0
	starT, starS := -1, 0
	for si < len(s) {
		if ti < len(toks) && toks[ti].kind == tkStar {
			starT = ti
			starS = si
			ti++
		} else if ti < len(toks) && single(&toks[ti], s[si]) {
			ti++
			si++
		} else if starT >= 0 {
			ti = starT + 1
			starS++
			si = starS
		} else {
			return false
		}
	}
	for ti < len(toks) && toks[ti].kind == tkStar {
		ti++
	}
	return ti == len(toks)
}

// matchAnch matches an anchored pattern against all parts of a path.
func matchAnch(p *pattern, parts [][]rune) bool {
	n, m := len(p.segs), len(parts)
	hasDS := false
	for _, d := range p.isDS {
		if d {
			hasDS = true
			break
		}
	}
	if !hasDS {
		if n != m {
			return false
		}
		for i := 0; i < n; i++ {
			if !segMatch(p.segs[i], parts[i]) {
				return false
			}
		}
		return true
	}
	memo := make([]int8, (n+1)*(m+1))
	var rec func(i, j int) bool
	rec = func(i, j int) bool {
		if i == n {
			return j == m
		}
		key := i*(m+1) + j
		if memo[key] != 0 {
			return memo[key] == 1
		}
		res := false
		if p.isDS[i] {
			if i == n-1 {
				res = j < m // one or more parts
			} else {
				for k := j; k <= m; k++ { // zero or more parts
					if rec(i+1, k) {
						res = true
						break
					}
				}
			}
		} else if j < m && segMatch(p.segs[i], parts[j]) {
			res = rec(i+1, j+1)
		}
		if res {
			memo[key] = 1
		} else {
			memo[key] = 2
		}
		return res
	}
	return rec(0, 0)
}

func (p *pattern) matches(parts [][]rune, isFolder bool) bool {
	if !p.valid || len(parts) == 0 {
		return false
	}
	if p.folderOnly && !isFolder {
		return false
	}
	if !p.anchored {
		return segMatch(p.segs[0], parts[len(parts)-1])
	}
	return matchAnch(p, parts)
}

// decide returns the result of the last matching pattern for the given path.
func decide(pats []pattern, parts [][]rune, isFolder bool) result {
	last := 0
	for i := range pats {
		if pats[i].matches(parts, isFolder) {
			last = i + 1
		}
	}
	if last == 0 {
		return result{false, 0}
	}
	if pats[last-1].neg {
		return result{false, last}
	}
	return result{true, last}
}

func main() {
	data, _ := io.ReadAll(os.Stdin)
	raw := strings.Split(string(data), "\n")
	for i := range raw {
		raw[i] = strings.TrimSuffix(raw[i], "\r")
	}

	idx := 0
	for idx < len(raw) && strings.TrimSpace(raw[idx]) == "" {
		idx++
	}
	if idx >= len(raw) {
		return
	}
	N, err := strconv.Atoi(strings.TrimSpace(raw[idx]))
	if err != nil || N < 0 {
		N = 0
	}
	idx++

	pats := make([]pattern, N)
	for i := 0; i < N; i++ {
		line := ""
		if idx < len(raw) {
			line = raw[idx]
		}
		idx++
		pats[i] = compile(line)
	}

	w := bufio.NewWriterSize(os.Stdout, 1<<16)
	defer w.Flush()

	root := &node{}
	for ; idx < len(raw); idx++ {
		line := raw[idx]
		if line == "" {
			continue
		}
		isFolder := strings.HasSuffix(line, "/")
		body := line
		if isFolder {
			body = line[:len(line)-1]
		}
		rawParts := strings.Split(body, "/")
		k := len(rawParts)
		partsR := make([][]rune, k)
		for i, rp := range rawParts {
			partsR[i] = []rune(rp)
		}

		var res result
		found := false
		cur := root
		// Ancestor folders, outermost first.
		for d := 0; d < k-1; d++ {
			if cur.kids == nil {
				cur.kids = make(map[string]*node)
			}
			child := cur.kids[rawParts[d]]
			if child == nil {
				child = &node{}
				cur.kids[rawParts[d]] = child
			}
			if !child.done {
				child.res = decide(pats, partsR[:d+1], true)
				child.done = true
			}
			if child.res.ignored {
				res = child.res
				found = true
				break
			}
			cur = child
		}
		if !found {
			res = decide(pats, partsR, isFolder)
		}

		if res.ignored {
			w.WriteString("I ")
		} else {
			w.WriteString("K ")
		}
		w.WriteString(strconv.Itoa(res.n))
		w.WriteByte('\n')
	}
}
