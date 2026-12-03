Lay out text in a fixed-width terminal.

Input is UTF-8 text. "Character" means a Unicode code point. Lines are separated by a newline character.

Width of a character: 0 for U+0300-U+036F, U+200B, U+200D, U+FE00-U+FE0F and U+00AD; 2 for U+1100-U+115F, U+2E80-U+303E,
U+3041-U+33FF, U+3400-U+4DBF, U+4E00-U+9FFF, U+AC00-U+D7A3, U+FF00-U+FF60 and U+1F300-U+1F64F; 1 for all others.

A line that starts with a dot is a command and is not printed:

- `.width n` sets the line width (5 to 200), at first 40.
- `.indent a b` sets the indents: a columns before the first line of a paragraph, b before its other lines, at first 0 and 0. Both stay
  below the width.
- `.align left`, `.align right`, `.align center` or `.align justify`, at first left.
- `.pre` starts a block that ends with a line `.end` (exactly). Lines in the block are printed as they are, except that tab characters
  are replaced by one or more spaces up to the next column that is a multiple of 8 (columns count character widths), and that a line
  wider than the width is cut: characters are kept from the left as long as the total width is not more than the width; characters
  of width 0 right after the last kept character are kept too. Commands are not recognised in the block.
- `.break` ends the paragraph. Any other line starting with a dot is an error and is printed as `? ` followed by the line.

All commands end the current paragraph before they take effect. An empty line, or one with only spaces and tabs, also ends the
paragraph and prints one empty line; several such lines in a row (nothing else between them) print only one. A paragraph is all other lines up to its end, joined with
spaces. Words are separated by spaces and tabs (a no-break space U+00A0 is an ordinary character inside a word).

Fill lines one after the other, with as many words as fit, with one space between words. The room on a line is the width minus the indent of
that line. If the next word does not fit:

1. The word may be split at a soft hyphen U+00AD: the part before it goes on this line with a `-` at its end, if that fits together with
   the space before it. Use the last soft hyphen for which this works (the part before and after must have a width above 0). The rest of
   the word, without that soft hyphen, is the next word.
2. Otherwise, if the line already has words, the line ends and the word is tried again on the next line.
3. Otherwise (the word is alone on the line and too wide, and rule 1 does not work) the line takes as many characters of the word as fit, at
   least one with the width-0 characters after it. Width-0 characters after the last taken character are taken too. The rest is the next word.

Soft hyphens are never printed and have width 0; they are removed from the parts that are printed.

Each line is printed with its indent as spaces, then placed in the room: left adds nothing, right puts all free columns before the text, center
puts half of them (rounded down) before it. Justify spreads the free columns over the gaps between the words of the line: every gap gets the
same, and the gaps left over get one more each, starting from the left on the first, third, ... line of the paragraph and from the right on the
second, fourth, ... line. The last line of a paragraph and lines with one word are not spread. If the text is wider than the room there are
no free columns. No spaces are printed after the text of a line.

A block that is not closed ends at the end of the input. There are at most 20000 lines of input.

Example input

    .width 16
    .align justify
    .indent 2 0
    The quick brown fox jumps over ex­tra­or­di­nary dogs.
    .align right
    日本語のテキスト ok

Example output

      The      quick
    brown fox  jumps
    over  extraordi-
    nary dogs.
      日本語のテキス
               ト ok
