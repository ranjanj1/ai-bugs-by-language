package main

import (
	"bufio"
	"io"
	"os"
	"strconv"
	"strings"
)

const softHyphen = '­'

const (
	alignLeft = iota
	alignRight
	alignCenter
	alignJustify
)

// cw returns the display width of a code point.
func cw(r rune) int {
	switch {
	case r >= 0x0300 && r <= 0x036F:
		return 0
	case r == 0x200B || r == 0x200D:
		return 0
	case r >= 0xFE00 && r <= 0xFE0F:
		return 0
	case r == 0x00AD:
		return 0
	case r >= 0x1100 && r <= 0x115F:
		return 2
	case r >= 0x2E80 && r <= 0x303E:
		return 2
	case r >= 0x3041 && r <= 0x33FF:
		return 2
	case r >= 0x3400 && r <= 0x4DBF:
		return 2
	case r >= 0x4E00 && r <= 0x9FFF:
		return 2
	case r >= 0xAC00 && r <= 0xD7A3:
		return 2
	case r >= 0xFF00 && r <= 0xFF60:
		return 2
	case r >= 0x1F300 && r <= 0x1F64F:
		return 2
	}
	return 1
}

// widthOf returns the total display width of a run of code points.
func widthOf(rs []rune) int {
	t := 0
	for _, r := range rs {
		t += cw(r)
	}
	return t
}

// printable returns the text with soft hyphens removed.
func printable(rs []rune) string {
	var b strings.Builder
	for _, r := range rs {
		if r != softHyphen {
			b.WriteRune(r)
		}
	}
	return b.String()
}

func spaces(n int) string {
	if n <= 0 {
		return ""
	}
	return strings.Repeat(" ", n)
}

// emitLine writes one formatted line of a paragraph.
// k is the index of the line within its paragraph.
func emitLine(out *bufio.Writer, items []string, used, room, ind, k, align int, last bool) {
	free := room - used
	if free < 0 {
		free = 0
	}
	out.WriteString(spaces(ind))
	n := len(items)
	switch align {
	case alignRight:
		out.WriteString(spaces(free))
		out.WriteString(strings.Join(items, " "))
	case alignCenter:
		out.WriteString(spaces(free / 2))
		out.WriteString(strings.Join(items, " "))
	case alignJustify:
		if last || n <= 1 {
			out.WriteString(strings.Join(items, " "))
		} else {
			gaps := n - 1
			base := free / gaps
			extra := free % gaps
			for j, it := range items {
				out.WriteString(it)
				if j < gaps {
					g := 1 + base
					if k%2 == 0 {
						if j < extra {
							g++
						}
					} else {
						if j >= gaps-extra {
							g++
						}
					}
					out.WriteString(spaces(g))
				}
			}
		}
	default:
		out.WriteString(strings.Join(items, " "))
	}
	out.WriteByte('\n')
}

// layoutParagraph fills and prints one paragraph.
func layoutParagraph(out *bufio.Writer, words [][]rune, width, indA, indB, align int) {
	queue := words
	k := 0
	for len(queue) > 0 {
		ind := indB
		if k == 0 {
			ind = indA
		}
		room := width - ind
		var items []string
		used := 0
		for len(queue) > 0 {
			wd := queue[0]
			sp := 0
			if len(items) > 0 {
				sp = 1
			}
			ww := widthOf(wd)
			if used+sp+ww <= room {
				items = append(items, printable(wd))
				used += sp + ww
				queue = queue[1:]
				continue
			}
			// Rule 1: split at the last soft hyphen that works.
			found, foundBW := -1, 0
			for i := len(wd) - 1; i >= 0; i-- {
				if wd[i] != softHyphen {
					continue
				}
				bw := widthOf(wd[:i])
				aw := widthOf(wd[i+1:])
				if bw > 0 && aw > 0 && used+sp+bw+1 <= room {
					found, foundBW = i, bw
					break
				}
			}
			if found >= 0 {
				items = append(items, printable(wd[:found])+"-")
				used += sp + foundBW + 1
				queue[0] = wd[found+1:]
				break
			}
			// Rule 2: the word goes to the next line.
			if len(items) > 0 {
				break
			}
			// Rule 3: the word alone is too wide; take as many characters as fit.
			take, tw := 0, 0
			for take < len(wd) {
				c := cw(wd[take])
				if take > 0 && c > 0 && tw+c > room {
					break
				}
				tw += c
				take++
			}
			items = append(items, printable(wd[:take]))
			used = tw
			if take == len(wd) {
				queue = queue[1:]
			} else {
				queue[0] = wd[take:]
			}
			break
		}
		last := len(queue) == 0
		emitLine(out, items, used, room, ind, k, align, last)
		k++
	}
}

// splitWords splits a line on spaces and tabs.
func splitWords(ln string) [][]rune {
	rs := []rune(ln)
	var res [][]rune
	start := -1
	for i, r := range rs {
		if r == ' ' || r == '\t' {
			if start >= 0 {
				res = append(res, rs[start:i])
				start = -1
			}
		} else if start < 0 {
			start = i
		}
	}
	if start >= 0 {
		res = append(res, rs[start:])
	}
	return res
}

// preLine expands tabs and cuts the line to the width.
func preLine(ln string, width int) string {
	var exp []rune
	col := 0
	for _, r := range ln {
		if r == '\t' {
			n := 8 - col%8
			for j := 0; j < n; j++ {
				exp = append(exp, ' ')
			}
			col += n
			continue
		}
		exp = append(exp, r)
		col += cw(r)
	}
	tot := 0
	cut := 0
	for i, r := range exp {
		c := cw(r)
		if c > 0 && tot+c > width {
			break
		}
		tot += c
		cut = i + 1
	}
	return string(exp[:cut])
}

func isBlank(s string) bool {
	for i := 0; i < len(s); i++ {
		if s[i] != ' ' && s[i] != '\t' {
			return false
		}
	}
	return true
}

func argInt(f []string, i int) int {
	if i >= len(f) {
		return 0
	}
	v, err := strconv.Atoi(f[i])
	if err != nil {
		return 0
	}
	return v
}

func argStr(f []string, i int) string {
	if i >= len(f) {
		return ""
	}
	return f[i]
}

func main() {
	data, _ := io.ReadAll(os.Stdin)
	lines := strings.Split(string(data), "\n")
	if len(lines) > 0 && lines[len(lines)-1] == "" {
		lines = lines[:len(lines)-1]
	}

	out := bufio.NewWriterSize(os.Stdout, 1<<16)
	width := 40
	indA, indB := 0, 0
	align := alignLeft
	var para [][]rune
	inPre := false
	lastBlank := false

	flush := func() {
		if len(para) > 0 {
			layoutParagraph(out, para, width, indA, indB, align)
			para = nil
		}
	}

	for _, ln := range lines {
		if inPre {
			if ln == ".end" {
				inPre = false
				continue
			}
			out.WriteString(preLine(ln, width))
			out.WriteByte('\n')
			lastBlank = false
			continue
		}
		if isBlank(ln) {
			flush()
			if !lastBlank {
				out.WriteByte('\n')
				lastBlank = true
			}
			continue
		}
		lastBlank = false
		if strings.HasPrefix(ln, ".") {
			flush()
			f := strings.Fields(ln)
			switch f[0] {
			case ".width":
				width = argInt(f, 1)
			case ".indent":
				indA = argInt(f, 1)
				indB = argInt(f, 2)
			case ".align":
				switch argStr(f, 1) {
				case "right":
					align = alignRight
				case "center":
					align = alignCenter
				case "justify":
					align = alignJustify
				default:
					align = alignLeft
				}
			case ".pre":
				inPre = true
			case ".break":
				// Ends the paragraph only, which flush already did.
			default:
				out.WriteString("? " + ln + "\n")
			}
			continue
		}
		para = append(para, splitWords(ln)...)
	}
	flush()
	out.Flush()
}
