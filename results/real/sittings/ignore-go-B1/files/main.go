package main

import (
	"bufio"
	"io"
	"os"
	"strconv"
	"strings"
)

// ---------- glob tokens ----------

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

func (t *tok) matchRune(c rune) bool {
	switch t.kind {
	case tkLit:
		return c == t.ch
	case tkAny:
		return true
	case tkClass:
		in := false
		for _, rg := range t.ranges {
			if c >= rg[0] && c <= rg[1] {
				in = true
				break
			}
		}
		return in != t.neg
	}
	return false
}

// globMatch matches one pattern segment against one whole part.
func globMatch(toks []tok, s []rune) bool {
	p, si := 0, 0
	starP, starS := -1, 0
	for si < len(s) {
		if p < len(toks) && toks[p].kind == tkStar {
			starP = p
			starS = si
			p++
			continue
		}
		if p < len(toks) && toks[p].matchRune(s[si]) {
			p++
			si++
			continue
		}
		if starP >= 0 {
			p = starP + 1
			starS++
			si = starS
			continue
		}
		return false
	}
	for p < len(toks) && toks[p].kind == tkStar {
		p++
	}
	return p == len(toks)
}

// parseClass parses a bracket expression starting at s[i] == '['.
// It returns the token, the index after the closing ']', and ok=false
// if there is no closing bracket.
func parseClass(s []rune, i int) (tok, int, bool) {
	n := len(s)
	t := tok{kind: tkClass}
	i++ // skip '['
	if i < n && (s[i] == '!' || s[i] == '^') {
		t.neg = true
		i++
	}
	first := true
	for {
		if i >= n {
			return tok{}, 0, false
		}
		c := s[i]
		if c == ']' && !first {
			i++
			break
		}
		var lo rune
		if c == '\\' {
			if i+1 >= n {
				return tok{}, 0, false
			}
			lo = s[i+1]
			i += 2
		} else {
			lo = c
			i++
		}
		first = false
		if i+1 < n && s[i] == '-' && s[i+1] != ']' {
			var hi rune
			if s[i+1] == '\\' {
				if i+2 >= n {
					return tok{}, 0, false
				}
				hi = s[i+2]
				i += 3
			} else {
				hi = s[i+1]
				i += 2
			}
			t.ranges = append(t.ranges, [2]rune{lo, hi})
		} else {
			t.ranges = append(t.ranges, [2]rune{lo, lo})
		}
	}
	return t, i, true
}

// parseSeg turns one pattern segment (no slashes) into tokens.
// ok=false means the segment is broken and the whole pattern matches nothing.
func parseSeg(s []rune) ([]tok, bool) {
	var toks []tok
	for i := 0; i < len(s); {
		c := s[i]
		switch c {
		case '\\':
			if i+1 >= len(s) {
				return nil, false
			}
			toks = append(toks, tok{kind: tkLit, ch: s[i+1]})
			i += 2
		case '*':
			if len(toks) == 0 || toks[len(toks)-1].kind != tkStar {
				toks = append(toks, tok{kind: tkStar})
			}
			i++
		case '?':
			toks = append(toks, tok{kind: tkAny})
			i++
		case '[':
			t, ni, ok := parseClass(s, i)
			if !ok {
				return nil, false
			}
			toks = append(toks, t)
			i = ni
		default:
			toks = append(toks, tok{kind: tkLit, ch: c})
			i++
		}
	}
	return toks, true
}

// ---------- patterns ----------

type seg struct {
	dstar bool // exactly "**" in an anchored pattern
	toks  []tok
}

type pattern struct {
	line       int
	neg        bool
	folderOnly bool
	anchored   bool
	segs       []seg
}

// parsePattern returns ok=false for lines that have no effect
// (blank, comment, only a folder slash, or broken so they match nothing).
func parsePattern(line int, raw string) (pattern, bool) {
	r := []rune(raw)
	// Drop trailing spaces, except a space preceded by a backslash.
	for len(r) > 0 && r[len(r)-1] == ' ' {
		if len(r) >= 2 && r[len(r)-2] == '\\' {
			break
		}
		r = r[:len(r)-1]
	}
	if len(r) == 0 || r[0] == '#' {
		return pattern{}, false
	}
	p := pattern{line: line}
	if r[0] == '!' {
		p.neg = true
		r = r[1:]
	}
	if len(r) > 0 && r[len(r)-1] == '/' {
		p.folderOnly = true
		r = r[:len(r)-1]
	}
	if len(r) == 0 {
		return pattern{}, false
	}
	hasSlash := false
	for _, c := range r {
		if c == '/' {
			hasSlash = true
			break
		}
	}
	p.anchored = hasSlash
	if hasSlash && r[0] == '/' {
		r = r[1:]
	}
	var parts [][]rune
	if hasSlash {
		start := 0
		for i := 0; i <= len(r); i++ {
			if i == len(r) || r[i] == '/' {
				parts = append(parts, r[start:i])
				start = i + 1
			}
		}
	} else {
		parts = [][]rune{r}
	}
	for _, s := range parts {
		toks, ok := parseSeg(s)
		if !ok {
			return pattern{}, false
		}
		dstar := hasSlash && len(s) == 2 && s[0] == '*' && s[1] == '*'
		p.segs = append(p.segs, seg{dstar: dstar, toks: toks})
	}
	return p, true
}

// matchAnchored matches all segments against all parts of a path.
func matchAnchored(segs []seg, parts [][]rune) bool {
	P, L := len(segs), len(parts)
	hasD := false
	for _, s := range segs {
		if s.dstar {
			hasD = true
			break
		}
	}
	if !hasD && P != L {
		return false
	}
	// next[si] == true means segs[pi+1:] matches parts[si:].
	next := make([]bool, L+1)
	next[L] = true
	for pi := P - 1; pi >= 0; pi-- {
		cur := make([]bool, L+1)
		s := segs[pi]
		if s.dstar {
			if pi == P-1 {
				// one or more parts
				for si := 0; si < L; si++ {
					cur[si] = true
				}
			} else {
				// zero or more parts
				cur[L] = next[L]
				for si := L - 1; si >= 0; si-- {
					cur[si] = next[si] || cur[si+1]
				}
			}
		} else {
			for si := 0; si < L; si++ {
				cur[si] = next[si+1] && globMatch(s.toks, parts[si])
			}
		}
		next = cur
	}
	return next[0]
}

type decision struct {
	ign bool
	n   int
}

// own returns the decision of the last pattern matching this path itself.
func own(pats []pattern, parts [][]rune, isFolder bool) decision {
	for i := len(pats) - 1; i >= 0; i-- {
		p := &pats[i]
		if p.folderOnly && !isFolder {
			continue
		}
		var m bool
		if p.anchored {
			m = matchAnchored(p.segs, parts)
		} else {
			m = globMatch(p.segs[0].toks, parts[len(parts)-1])
		}
		if m {
			return decision{ign: !p.neg, n: p.line}
		}
	}
	return decision{ign: false, n: 0}
}

func main() {
	data, _ := io.ReadAll(os.Stdin)
	lines := strings.Split(string(data), "\n")
	for i := range lines {
		lines[i] = strings.TrimSuffix(lines[i], "\r")
	}
	end := len(lines)
	for end > 0 && lines[end-1] == "" {
		end--
	}
	lines = lines[:end]

	w := bufio.NewWriter(os.Stdout)
	defer w.Flush()
	if len(lines) == 0 {
		return
	}

	n, _ := strconv.Atoi(strings.TrimSpace(lines[0]))

	var pats []pattern
	for i := 1; i <= n; i++ {
		raw := ""
		if i < len(lines) {
			raw = lines[i]
		}
		if p, ok := parsePattern(i, raw); ok {
			pats = append(pats, p)
		}
	}

	memo := make(map[string]decision)
	for i := n + 1; i < len(lines); i++ {
		raw := lines[i]
		isFolder := strings.HasSuffix(raw, "/")
		body := raw
		if isFolder {
			body = raw[:len(raw)-1]
		}
		strs := strings.Split(body, "/")
		runes := make([][]rune, len(strs))
		for j, s := range strs {
			runes[j] = []rune(s)
		}

		var res decision
		decided := false
		// Ancestor folders, outermost first.
		for k := 1; k < len(strs); k++ {
			key := strings.Join(strs[:k], "/")
			d, ok := memo[key]
			if !ok {
				d = own(pats, runes[:k], true)
				memo[key] = d
			}
			if d.ign {
				res = d
				decided = true
				break
			}
		}
		if !decided {
			res = own(pats, runes, isFolder)
		}
		if res.ign {
			w.WriteString("I " + strconv.Itoa(res.n) + "\n")
		} else {
			w.WriteString("K " + strconv.Itoa(res.n) + "\n")
		}
	}
}
