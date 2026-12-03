Evaluate a spreadsheet.

Input: one command per line (lines are UTF-8). Cell names are one or two capital letters A-Z followed by a row number 1 to 999
without leading zeros (A1, ZZ999). Columns are ordered A, B, ..., Z, AA, AB, ..., ZZ.

- `SET cell content` gives the cell its content: everything after the single space that follows the cell name, up to the end of
  the line. `SET cell` with nothing (or nothing but one space) after it makes the cell empty.
- `GET cell` prints the cell's value.
- `DUMP` prints every non-empty cell as `cell: value`, by row, then by column. If there is none it prints nothing.

Content starting with `=` is a formula. Content that is an optional minus sign followed by one or more digits is a whole number
(`007` is 7, `-0` is 0); if it is outside the 64-bit signed range the cell's value is the error #NUM!. All other content is
text, exactly as written.

A value is a whole number (64-bit signed), a text, a truth value (printed TRUE or FALSE), empty (printed as nothing), or an
error.

Formulas. Spaces between tokens are ignored. Names of functions and TRUE/FALSE can be written in any letter case; cell names
must be capitals.

    comparison:  =  <>  <  <=  >  >=      (lowest; left to right)
    joining:     &                         (left to right)
    sums:        +  -                      (left to right)
    products:    *  /  %                   (left to right)
    sign:        -  +  in front            (may repeat)
    power:       ^                         (right to left; binds tighter than a sign on its left: -2^2 is -4; a sign is
                                            allowed on its right: 2^-1)
    primary:     number, "text", TRUE, FALSE, cell, function call, ( ... )

Text literals use double quotes; "" inside means one double quote. Number literals are digits only; one outside the 64-bit
range gives #NUM!. A formula that does not follow this grammar, uses an unknown function, calls a function with a wrong number
of arguments, or has a range anywhere except as an argument of SUM, MIN, MAX, COUNT or TEXTJOIN has the value #SYNTAX! (whatever
the cells it mentions contain).

- Arithmetic turns operands into numbers: empty is 0, TRUE is 1, FALSE is 0, text in the whole-number form above is that number
  (#NUM! if it does not fit), any other text is #VALUE!. Results outside the 64-bit range are #NUM!.
- `/` rounds down (toward minus infinity), and `a % b` is a - b*(a/b) with that division, calculated exactly. Division or remainder by 0 is #DIV/0!.
- `^`: a negative exponent gives #NUM!; 0^0 is 1.
- `&` joins texts: numbers are written in decimal, truth values as TRUE/FALSE, empty as "".
- Comparing two numbers, two texts (by Unicode code point, case-sensitive) or two truth values (FALSE < TRUE) is as usual. Between
  kinds: number < text < truth value. An empty value compared with a number counts as 0, with a text as "", with a truth value
  as FALSE, and with another empty as equal.
- Errors: if an operand or argument is an error, the result is that error. With several, the leftmost operand or argument wins.
  This comes before any operand is turned into a number. All operands and arguments are always evaluated. (IF, IFERROR, AND and OR are described below.)

Functions:

- `SUM(...)`, `MIN(...)`, `MAX(...)`, `COUNT(...)`: arguments are expressions or ranges like `A1:B3` (corners in any order). For a
  value found in a range or through an argument that is just a cell name, only numbers are used (texts, truth values and empty are
  ignored) and errors are passed on; the cells of a range are visited by row, then by column. Any other argument is turned
  into a number as for arithmetic. COUNT counts the numbers used; it does not pass on errors, it ignores them. MIN and MAX of no
  numbers are 0. At least one argument. SUM is #NUM! if the final total is outside the 64-bit range (partial sums may be).
- `IF(c, x)` or `IF(c, x, y)`: c is taken as a truth value: a number is true unless 0, empty is false, text is #VALUE!. Only the
  chosen branch is evaluated. Without y the result is FALSE.
- `IFERROR(x, y)`: x, unless it is an error, then y.
- `AND(...)`, `OR(...)`: arguments as truth values like in IF, evaluated left to right, stopping as soon as the result is known.
  At least one argument.
- `NOT(x)`, `ABS(x)`, `LEN(x)` (number of Unicode code points of x as text), `UPPER(x)` (only a-z are changed).
- `MID(text, start, count)`: count code points from position start (the first is 1). start < 1 or count < 0 is #VALUE!. Past the
  end gives what is there.
- `TEXTJOIN(sep, ...)`: joins all values as text with sep between them; the remaining arguments are expressions or ranges (visited
  by row, then column). Empty values are left out; a text "" is not. At least one argument after sep.

The value of a formula whose result is empty (for example `=A1` with A1 empty) is the number 0. That rule applies to a formula's
final result only.

A cell is #CYCLE! if evaluating it needs its own value, directly or through other cells. Only cells that are really needed count:
`=IF(TRUE,1,A1)` in A1 is 1. Every cell that lies on a cycle is #CYCLE!; a cell that needs a cell with the value #CYCLE! but is not
on the cycle itself sees #CYCLE! as an ordinary error (so IFERROR can catch it). A cell on a cycle is #CYCLE! even if it wraps the
reference in IFERROR.

There are at most 3000 commands and 3000 non-empty cells; formulas have at most 300 characters. A chain of references can be
3000 cells long, and all GET and DUMP commands together must finish within the time limit (there are at most 60 DUMPs).

Example input

    SET A1 5
    SET A2 =A1*-3/2
    SET B1 =IFERROR(A1/0,"none")&"!"
    SET B2 =A3
    SET C1 =C2
    SET C2 =IFERROR(C1,1)
    SET C3 =IFERROR(C1,1)
    DUMP

Example output

    A1: 5
    B1: none!
    C1: #CYCLE!
    A2: -8
    B2: 0
    C2: #CYCLE!
    C3: 1
