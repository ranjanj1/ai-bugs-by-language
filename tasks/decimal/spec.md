A calculator with decimal numbers.

Every input line is a command. `PREC n` sets the precision to n significant digits (1 to 60, at first 28). `ROUND mode` sets the rounding mode: `UP` (away from zero), `DOWN` (toward zero), `CEILING`, `FLOOR`, `HALF_UP`, `HALF_DOWN`, `HALF_EVEN` (at first HALF_EVEN). These print nothing. `LET name expr` stores a value and prints nothing (names are letters); a line with
an expression alone prints its value.

A number is a sign, a whole-number coefficient and an exponent: value = coefficient x 10^exponent. `1.50` is 150 with exponent -2, `1E+3` is 1 with exponent 3, `12e-1` is 12 with exponent -1. Trailing zeros are kept, so 1.5 and 1.50 are equal but different. Zero keeps its exponent too, and there is a negative zero. Literals are digits with at most one dot (with at
least one digit somewhere), optionally followed by `e` or `E`, an optional sign and up to 4 digits; a literal is rounded to the precision like a result. There are also the values `NaN`, `Infinity` and `-Infinity` (written as names `nan` and `inf` in expressions, in any case).

Grammar: `+ -` (left to right), then `* / // %` (left to right), then a sign `-` or `+` in front, then `^` (right to left, binds tighter than a sign on its left; a sign is allowed on its right), then literal, name, parentheses and functions with one or two arguments.

Rounding to precision: if the coefficient has more than n digits, digits at the end are dropped by the rounding mode and the exponent goes up; if rounding gives n+1 digits (99.9 -> 100), the last zero is dropped and the exponent goes up once more. A number with at most n digits is not changed. After that, if the exponent of the first digit (the exponent plus number of digits minus 1) is over
9999, the result is Infinity with the sign; if it is under -9999, the result is a zero with the sign and exponent -9999. Zeros have their exponent limited to -9999 to 9999.

- `a + b`, `a - b`: exact result with the smaller of the two exponents, then rounded. If the exact result is zero: the sign is `-` if both operands (b with its sign changed for `-`) are negative, or if their signs are different and the mode is FLOOR; otherwise it is positive.
- `a * b`: exponents are added, the sign is the product, then rounded (also for zeros).
- `a / b`: if the exact quotient has at most n digits, it is exact: the exponent is the one closest to (exponent of a - exponent of b) that can hold it (so `6/2` is 3, `1/4` is 0.25, `2.40/2` is 1.20, `100/20` is 5, `1E+2/2` is 5E+1). Otherwise it is rounded to n digits. 0/b is a zero with the difference of the exponents, x/0 (x not 0) is an infinity with the product sign, 0/0 is NaN.
- `a // b`: quotient cut toward zero, as a whole number with exponent 0; NaN if it has more than n digits. `a % b`: a - b*(a//b), with the sign of a (also for zero) and the smaller of the two exponents, rounded; NaN if a//b is NaN or b is 0 (also 0%0). x//0 is an infinity like x/0, 0//0 is NaN. If b is infinite and a finite, a//b is 0 with the product sign, a%b is a (rounded).
- `a ^ b`: b must be a whole number from -999 to 999 in value (like 2 or 2.0), else NaN. x^0 is 1 (NaN for 0^0). For b > 0: the exact power, rounded once; the exponent is a's exponent times b before rounding. For b < 0: 1 divided (as in `/`) by the exact power, rounded once. 0^b for b<0 is infinity, with the sign - only if a is negative zero and b is odd. Infinity^b is infinity (b>0) or zero with exponent 0 (b<0), with the sign - for
  a negative base and odd b.
- With infinity otherwise: inf+finite is inf, inf-inf (same infinities) is NaN, inf*0 is NaN, inf*x has the product sign, inf/finite is inf (also inf/0, with the product sign), finite/inf is zero with exponent -9999 and the product sign, inf/inf and inf//inf and inf%x are NaN, inf//finite is inf. NaN with anything is NaN (also NaN^0).
- A sign in front: `-x` changes the sign and rounds, `+x` rounds; but if x is a zero the result is a positive zero (in both cases). `-nan` is NaN.
- Functions: `abs(x)`, `neg(x)` (changes the sign, also of zeros, without rounding), `round(x, k)`: rounds to exponent -k (k a whole number, -99 to 99, else NaN): the result has exactly this exponent; NaN if its coefficient would have more than n digits; infinity stays. `strip(x)`: trailing zeros of the coefficient are removed (a zero gets exponent 0, keeping its sign). `min(a,b)`, `max(a,b)`: the smaller
  or larger value, rounded; if they are equal in value the first one; NaN if one is NaN. `cmp(a,b)`: -1, 0 or 1 by value (-0 equals 0), NaN if one is NaN. `sqrt(x)`: rounded to n digits with the mode HALF_EVEN; if the exact root has at most n digits, the exponent is the one closest to exponent/2 rounded down that can hold it; sqrt(-0) is -0 with exponent/2 rounded down, NaN below 0, inf of inf.

Printing: with coefficient digits D (no leading zeros) and exponent e, let x = e + (number of digits) - 1. If e <= 0 and x >= -6, plain notation with exactly -e digits after the dot. Otherwise scientific: one digit, then a dot and the other digits if there are any, then `E`, sign and x. NaN, Infinity, -Infinity as such, negative zero with the minus sign (`-0.00`).

A line that does not follow the grammar, or uses an unknown name or function or a wrong number of arguments, prints `ERROR` (LET then stores nothing). Spaces between tokens are ignored. At most 3000 lines, 400 characters each. `LET` with a function name or `nan`, `inf` as the name is an ERROR. Names are case-sensitive, functions are lowercase.

Example input

    1.50 + 2.5
    LET x 1/3
    PREC 5
    x
    x*3
    ROUND UP
    +x
    1E+3 + 1
    -2^2 + 100/20 % 3
    round(2.5, 0)
    sqrt(2)
    9.9999E+9999 * 1.1

Example output

    4.00
    0.3333333333333333333333333333
    1.0000
    0.33334
    1001
    -2
    3
    1.4142
    Infinity
