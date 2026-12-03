Decide which paths a list of ignore patterns leaves out.

The first line is N, the number of pattern lines (0 to 200). The next N lines are the pattern lines, exactly as written. Every
following line is a path, with parts separated by single slashes. A path that ends with a slash is a folder; any other path is a
file. Everything is UTF-8, and "character" means a Unicode code point.

Pattern lines are numbered from 1.

- A line that is empty or only spaces has no effect. A line starting with `#` is a comment.
- Spaces at the end of the line are dropped, except that a space with a backslash right before it stays.
- A line starting with `!` is a negated pattern; the pattern is what follows the `!`.
- A backslash makes the next character an ordinary one (`\#`, `\!`, `\*`, `\ `). A pattern that ends with an unused backslash
  matches nothing.
- If the pattern ends with a slash it matches folders only, and that slash is dropped. If nothing is left the line has no effect.
- If the pattern now has a slash at its start or inside, it is *anchored*: it is compared with the whole path, part by part, from the
  top (one slash at the start is dropped first). Otherwise it is compared with the last part of the path only.
- `*` matches any number of characters of a part, also none. `?` matches exactly one character of a part.
- `[...]` matches one character that is listed: single characters or ranges like `a-z` (by code point, both ends included; a range
  that runs backwards contains nothing). `[!...]` and `[^...]` match one character that is not listed. A `]` right after `[`, `[!` or `[^` is
  an ordinary character. A `-` that is first or last in the list is an ordinary character. Inside, a backslash makes the next
  character an ordinary one (also as an end of a range). A `[` with no closing `]` makes the whole pattern match nothing.
- In an anchored pattern, a part that is exactly `**` matches any number of whole parts: zero or more if another part follows it, one
  or more if it is the last part. Anywhere else several stars in a row mean the same as one.

Patterns have no slash inside brackets, right after a backslash or next to another slash.

The last pattern that matches a path decides: a normal pattern ignores it, a negated one keeps it. But a path inside an ignored
folder is always ignored: check the folders that contain the path from the outermost inwards (each as a folder path), and if one of
them is ignored, the path is ignored by the pattern that decided for that folder.

For every path print `I n` if it is ignored or `K n` if it is kept, where n is the number of the deciding pattern line, or 0 if no
pattern matches.

There are at most 5000 paths, with at most 60 parts each; parts and patterns have at most 200 characters.

Example input

    4
    *.log
    !keep.log
    build/
    src/**/tmp[0-9]
    a.log
    logs/keep.log
    build/keep.log
    build
    src/x/y/tmp7
    src/tmp7

Example output

    I 1
    K 2
    I 3
    K 0
    I 4
    I 4
