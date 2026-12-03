Answer queries on small tables.

Every input line is one statement. Words of the language (listed in capitals below) can be written in any letter case; names of tables and columns are
case-sensitive, start with a letter A-Z or a-z and contain letters, digits and `_`, and are never one of the words of the language. Spaces
separate tokens where needed and are otherwise ignored.

Values are whole numbers (64-bit signed), texts, and NULL. Number literals are digits; text literals are in single quotes, with `''` for one quote.

    TABLE name (col, col, ...)
    INSERT name VALUES (literal, ...), (literal, ...) ...
    SELECT [DISTINCT] items FROM sources [WHERE cond] [GROUP BY expr, ...] [HAVING cond] [ORDER BY key, ...] [LIMIT n [OFFSET m]]

TABLE creates a table, INSERT adds rows; literals are numbers with an optional `-`, texts or NULL. Both print nothing. `sources` is `t [AS a]` followed by any number of `JOIN t [AS a] ON cond` or `LEFT JOIN t [AS a] ON cond`. A table without
AS has its own name as alias. `items` is `*` (all columns of all sources in order) or a list of `expr [AS name]`.

Expressions, from loosest to tightest:

    OR
    AND
    NOT
    =  <>  <  <=  >  >=  IS NULL  IS NOT NULL  [NOT] IN (expr, ...)  [NOT] BETWEEN x AND y  [NOT] LIKE pattern     (at most one of these; not chained)
    +  -  ||      (left to right)
    *  /  %       (left to right)
    -             (sign)
    literal, NULL, column, alias.column, function, CASE, ( expr )

`CASE WHEN cond THEN x [WHEN ...] [ELSE y] END`. Functions: COALESCE(x, ...), LENGTH(x) (code points), UPPER(x) (a-z only), ABS(x), and the aggregates COUNT(*), COUNT(x),
COUNT(DISTINCT x), SUM(x), MIN(x), MAX(x), which are allowed in items, HAVING and ORDER BY only. The operands of BETWEEN and the pattern of LIKE are on the `+ - ||` level.

NULL and truth: comparisons, LIKE, IN and BETWEEN give 1, 0 or NULL. If an operand of arithmetic, `||`, a comparison, LIKE, LENGTH, UPPER or ABS is NULL the result is NULL.
A condition is true if it is a number other than 0, false if it is 0, and unknown if it is NULL; a text is a value error. NOT, AND and OR use three-valued logic and give 1, 0 or NULL. `x IN (...)` is 1 if x equals an element, else NULL if x is
NULL or an element is NULL, else 0. `x BETWEEN y AND z` means `x >= y AND x <= z`. NOT IN, NOT BETWEEN and NOT LIKE are the NOT of these. WHERE, ON, HAVING and WHEN keep only what is true. COALESCE gives the first value that is not NULL. CASE
without a match and without ELSE is NULL.

Numbers: `/` cuts toward zero and `a % b` has the sign of a; division or remainder by zero is NULL. Results outside the 64-bit range are a value error. `||` joins texts; numbers are turned into decimal text. LENGTH and UPPER also turn numbers
into text. Arithmetic on a text is a value error. Comparing two values of different kinds (number and text) is fine: they are unequal, and every number is smaller than every text. Texts compare by code point. In LIKE, `%`
matches any sequence of characters, `_` exactly one code point, everything else itself; both operands are turned into text. There is no short cut: all
operands are evaluated (so an error in any of them is an error), except that CASE evaluates conditions in order and only the chosen result, and COALESCE
stops at the first value that is not NULL.

Rows: JOIN makes every combination in order (rows of the left side in order, for each the rows of the right table in insertion order) where ON is true. LEFT JOIN also keeps a left row without a match once, with NULLs for the right columns. ON can use
the sources up to its own. If there is a GROUP BY or an aggregate anywhere, rows are grouped by the values of the GROUP BY
expressions (NULLs are equal to each other; without GROUP BY all rows form one group, also if there are none). Groups are in the order of their first
row. In a query with groups, every column outside an aggregate must be inside an expression that is written the same (same tokens) as one of the GROUP BY expressions; otherwise it is a name error. Aggregates ignore NULL values; of no values COUNT is 0 and the others are NULL. SUM of a text is a value error; MIN and MAX use the
comparison order. Only the final SUM must fit in 64 bits (else a value error). Aggregates are not nested.

DISTINCT drops rows that are equal to an earlier row (NULLs are equal). ORDER BY key is `expr [ASC|DESC]`; if expr is just a number literal n it means the n-th item, if it is just the name of an item (its AS name, or the column name of an item
that is just a column) it means that item (the first one with that name), otherwise it is evaluated like an item. NULL sorts before everything in ASC order and after everything in DESC. Rows with equal keys keep their order. With DISTINCT, keys must be items (else a name error). DISTINCT is applied
before ORDER BY, LIMIT last.

A SELECT prints one line per row: values separated by `|`, NULL as `NULL`, texts as they are. Then a line `(n rows)`. If there is an error the SELECT prints only `ERROR kind`, with the first kind that applies: `SYNTAX` (the statement does not follow the grammar, wrong number of arguments, a number
literal outside 64 bits, an aggregate where it is not allowed or nested), `NAME` (unknown table, column or alias, an alias used twice, a column name without alias that
is in several sources, an ORDER BY number that is not an item, and the cases above), and last `VALUE` (a value error
happened while an expression was evaluated). NAME errors are found even if there are no rows.

TABLE and INSERT statements are always correct. There are at most 200 statements, tables have at most 300 rows, at most 3 sources are joined, and a join never makes more than 60000 combinations.

Example input

    TABLE p (id, name, boss)
    INSERT p VALUES (1, 'Ann', NULL), (2, 'Bob', 1), (3, 'Cy', 1), (4, 'D''or', 3)
    SELECT e.name, b.name AS boss FROM p AS e LEFT JOIN p AS b ON e.boss = b.id ORDER BY 2, e.id DESC
    SELECT boss, COUNT(*) AS n, SUM(id)/2 FROM p GROUP BY boss HAVING COUNT(*) > 0 ORDER BY n DESC, boss
    SELECT name FROM p WHERE boss NOT IN (1, NULL)
    SELECT name + 1 FROM p WHERE id > 9
    SELECT name FROM p GROUP BY boss

Example output

    Ann|NULL
    Cy|Ann
    Bob|Ann
    D'or|Cy
    (4 rows)
    1|2|2
    NULL|1|0
    3|1|2
    (3 rows)
    (0 rows)
    (0 rows)
    ERROR NAME
