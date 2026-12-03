A calculator that knows units.

Every input line is a command. The base units are `m`, `kg`, `s`, `A`, `K`, `mol` and `bit`.

- `UNIT name = expr` defines a unit as a quantity; names of units are letters, 1 to 12, case-sensitive. A name that is already defined as a unit, or is a base unit, is an ERROR.
- `PREFIX name = expr` defines a prefix (letters); the value must be a pure number other than 0. Defining it again is an ERROR.
- `LET name = expr` sets a variable, names are `$` and letters; it can be set again.
- `SHOW expr`, `SHOW expr IN unit` or `SHOW expr IN unit, unit, ...`.

UNIT, PREFIX and LET print nothing (or `ERROR kind`).

How a unit name is read: first as a defined unit (or base unit) with exactly this name. Otherwise the name is split into a prefix and a unit, both not empty; the longest prefix for which the rest is a unit counts. Only one prefix. Otherwise, if the name ends in `s` and is longer than 1, the `s` is dropped and it is tried again (once, in the same way). Otherwise the
unit is unknown. Definitions are read when they are made; later definitions do not change earlier ones.

Expressions:

    sum:      product { (+|-) product }
    product:  factor { (* | / | per) factor }                left to right
    factor:   sign in front (- or +) factor, or juxta
    juxta:    power { power }        values written next to each other (no operator between) are multiplied; this binds tighter than * and /
    power:    atom [ ^ exponent ]    exponent: a whole number with optional - , or a fraction in parentheses like (1/2) or (-3/2)
    atom:     number | unit | $variable | ( sum ) | sqrt( sum ) | abs( sum )

In a juxta a number may only stand first (`3 m 4 s` is a SYNTAX error, `3 (4 m)` is fine); `per` is a word and cannot be a unit. Numbers: digits, with an optional dot and digits, optional `e` and exponent (`1.5e-3`; `e` directly followed by a digit or a sign and a digit always belongs to the number). Digits directly followed by letters are fine (`5km`). Spaces can
stand between all tokens. `sqrt` and `abs` are functions only if `(` follows directly or after spaces.

Quantities are exact fractions with a dimension (whole or fractional exponents of the base units). Addition needs equal dimensions. `^` with a fraction p/q takes the q-th root (2 <= q <= 9) of the value to the power p; `sqrt(x)` is x^(1/2). The root must be exact as a fraction (otherwise ERROR IRRATIONAL) and real: for an even q of a negative value ERROR DOMAIN, for an odd q it is negative. The fraction is reduced first, with q = 1 it is a whole number. 0 to a negative
power is ERROR DIVZERO like division by 0. 0^0 is 1. Exponents are from -60 to 60.

SHOW without IN prints the value and the base units: a decimal number, then the base units in the order above with their exponents, separated by spaces: `12.5 m^2 kg s^-2`, exponents that are 1 are left out, fractions are written `m^(1/2)`. With `IN unit` (a unit name) the value in this unit with the name as written: `3.2 km`; the dimensions must be equal. With several units (u1, u2, ...): the absolute value is
divided into whole numbers of u1, u2, ... and a rest in the last unit, rounded; `2 h 3 min 7.5 s`; parts that are 0 are left out except the last; a negative value has a minus in front of the first printed part. The rounding happens first: the value in the last unit is rounded as below, then it is split (so there is no `60 s`). Each unit must be a positive whole-number multiple of the next one and all have
the same dimension, otherwise ERROR UNITS.

Numbers are printed rounded to 12 significant digits, half to even, without zeros at the end of the decimals; if the exponent of the first digit is below -6 or above 14, in the form `1.25e-9`, `3e20`. In a list of units the last part is the rounded total minus the whole parts, exactly (in plain decimal notation, without zeros at the end).

Errors: the first that applies: `SYNTAX`, `NAME` (unit names that are unknown, variables that are not set, in IN too; a UNIT or PREFIX name already defined), `DIMENSION`, `DIVZERO`, `DOMAIN`, `IRRATIONAL`, `UNITS`, in this order only for SYNTAX and NAME (they are found before anything is calculated); the others in the order of evaluation (left operand, right
operand, then the operation). In IN, DIMENSION is checked before UNITS. A prefix value that is not a pure number is DIMENSION, 0 is DIVZERO.

Example input

    UNIT min = 60 s
    UNIT h = 60 min
    PREFIX k = 1000
    UNIT N = kg m / s^2
    SHOW 5 km per 2 h
    SHOW 3 kN / 2 m^2 IN N
    SHOW 100000 s IN h, min, s
    LET $a = sqrt(16 m^2) + 2m
    SHOW -$a^2 / 3 kg
    SHOW 7.25 mins IN h

Example output

    0.694444444444 m s^-1
    ERROR DIMENSION
    27 h 46 min 40 s
    -12 m^2 kg^-1
    0.120833333333 h
