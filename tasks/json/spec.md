Work with JSON values exactly, without losing digits.

Every input line is one command; its fields are separated by single tab characters. The text is UTF-8 without tabs inside fields.

- `CANON j` prints j in canonical form.
- `GET p j` prints the part of j at pointer p in canonical form.
- `MERGE j k` applies the merge patch k to j and prints the result in canonical form.
- `DIFF j k` prints the pointers where j and k differ.
- `SUM j` prints the exact sum of all numbers anywhere in j as a canonical number.

j and k are JSON texts as in RFC 8259. Spaces (U+0020) may stand around any token, and nothing else counts as white space. The text must be one
complete value. Numbers follow the JSON grammar (no leading zeros, no plus sign, digits on both sides of a dot); the exponent has at most 4
digits, a number at most 400 characters. Strings may not contain characters below U+0020. Nesting (arrays and objects) is at most 2000 deep. In an
object where a name occurs several times, the last value counts. If a text is not valid the command prints `ERROR`.

Canonical form has no spaces. Members of objects are sorted by name, comparing names code point by code point. In strings only
these characters are escaped: `"` as `\"`, `\` as `\\`, backspace, form feed, newline, carriage return and tab as `\b \f \n \r \t`, other characters
below U+0020 as `\u00xx`, and surrogate halves that are not part of a pair as `\uxxxx` (hex digits lowercase). All other characters, also
`/` and U+007F, are written directly; an escaped pair of surrogates is the one character it stands for.

A canonical number has the same exact value as the number in the text. Zero is `0`. Otherwise write its absolute value as 0.DDD × 10^e, where
the digits DDD neither start nor end with 0. If -5 <= e <= 21 it is written as a plain decimal without exponent (`0.00000123`, `120`, `1.5`).
Otherwise it is written as d.ddde±x: the first digit, then a dot and the remaining digits if there are any, then `e`, the sign (always), and the exponent x without
leading zeros (10^20 is `100000000000000000000`, 10^21 is `1e+21`). Negative numbers have a minus sign in front.

A pointer is empty (the whole value) or a sequence of `/name`. In a name `~1` stands for `/` and `~0` for `~`; any other use of `~` makes the pointer invalid. For an
object the name is a member name. For an array it must be an index without leading zeros that exists. GET prints `NONE` if there is no
such part or the pointer is invalid. (If j is not valid it is ERROR.)

Merge patch: if k is not an object, the result is k. Otherwise, if j is not an object, start with an empty object instead. For every member of k: if its
value is null, the member is removed; otherwise the member becomes the result of merging j's member (or nothing) with it, by the same rules.

DIFF prints one line per difference, or `SAME`. Values are compared by value: numbers by exact value, strings by their characters. Two objects are compared member by member, in the sorted order of all
their names; two arrays element by element, from index 0 to the longer length. A member or element that only k has is a line `+pointer`, one that
only j has is `-pointer`. Two values that are not both objects or both arrays and are not equal, or are of different kinds, are a line `*pointer`. Pointers are
escaped as above (names written as their characters; a lone surrogate half as `\uxxxx`).

There are at most 3000 commands; a line has at most 200000 characters.

Example input

    CANON	{"b": [1.50, -0, 1E+2], "a": "\u00e9\/\u0001", "b": 100e-7}
    GET	/x/1	{"x":[1,{"y":0.1e22}]}
    MERGE	{"a":{"b":1,"c":2},"d":3}	{"a":{"b":null,"e":[null]},"d":{"f":{"g":null}}}
    DIFF	{"a":[1,2,{"x":null}],"b":1}	{"a":[1.0,"2",{},4],"c":10e-1}
    SUM	[0.1,{"a":[0.2,1e-30]},"5",1e3]
    CANON	[01]

Example output

    {"a":"é/\u0001","b":0.00001}
    {"y":1e+21}
    {"a":{"c":2,"e":[null]},"d":{"f":{}}}
    */a/1
    -/a/2/x
    +/a/3
    -/b
    +/c
    1000.300000000000000000000000000001
    ERROR
