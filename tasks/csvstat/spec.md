Summarise a table in CSV form.

The input is UTF-8. The first line is the request, the rest is the CSV text.

CSV: fields are separated by commas, records by a newline (`\n`, or `\r\n`, which counts as one newline). A field that starts with a double quote goes up to the closing quote; inside, `""` is one quote, and commas and newlines are ordinary characters (a `\r\n` inside quotes stays two characters). After the closing
quote only a comma, a newline or the end of the text may follow. A quote inside a field that does not start with a quote is an ordinary character. Spaces belong to the field. The last record may or may not end with a newline; empty lines (records that are nothing at all) are skipped, also before the header. The first record is the header. Records with fewer fields than the header are
filled up with empty fields; more fields are an error.

Request: `KEY names SHOW items SORT keys TOP n`. Parts after SHOW are optional, KEY too; the parts are in this order, separated by single spaces. Lists are separated by commas. Column names in the request are the header fields after removing spaces at both ends; they contain only letters, digits and `_`. If two header fields are equal, the first one is meant.

- KEY: rows are put into groups with the same texts in these columns. Without KEY all rows are one group (also if there are no rows).
- SHOW items: a KEY column name (shows its text), `count` (number of rows), `func(col)` or `pN(col)`.
  - `filled(col)` number of values that are not empty; `uniq(col)` number of different texts that are not empty.
  - `sum`, `mean`, `min`, `max`, `median`, `dev`, and `pN` (N from 0 to 100) use the numbers of the column; other values are ignored.
  - `first(col)`, `last(col)`: the text of the first or last row of the group in which the field is not empty.
- SORT keys: numbers of items from 1 on, with `-` in front for descending order. Default is the order of the first rows of the groups. Groups that are equal in all keys stay in this order.
- TOP n shows only the first n groups.

A number is an optional `-` or `+`, digits with optional `,` after every group of three digits counted from the right (`1,234,567`; either all of them or none), and an optional dot with 1 to 6 digits; spaces at both ends are ignored. `(12.50)` in parentheses (without sign) is -12.50. A `%` at the end divides by 100 (`5%` is 0.05; `(5%)` is fine, `(5)%` is not a number). At most 15 digits before the dot. Everything is calculated exactly.

Results with numbers are printed rounded to 4 decimals, half away from zero, without zeros at the end of the decimals and without a dot if nothing is left; no minus sign for zero. `-` is printed if there are no numbers (for `sum` too), or no text for first and last.

- `median`: the middle number, or the mean of the two in the middle. `pN`: with the numbers sorted x1..xn, let r = N/100 * n rounded up, at least 1: x_r.
- `dev`: the standard deviation with n - 1, so it needs two numbers (otherwise `-`). Round the exact root correctly.

Sorting compares exact values for numbers (before rounding; for `dev` the exact squares), counts as numbers, texts by code point. Where `-` is printed for a missing value, it comes last in both directions.

Output: one line per group, items joined with `|`. Texts are printed with newlines as `\n`, carriage returns as `\r`, backslashes as `\\` and `|` as `\|`. An error prints only `ERROR kind`, the first that applies: `REQUEST` (the request does not follow the rules: unknown function or word, N over 100, a sort number that is not an item), `CSV` (text after a closing quote, missing closing quote, or no header), `COLUMN` (a name that
does not exist, or a plain item that is not a KEY column), `FIELDS` (a record with too many fields). In the request `count` as a plain item always is the number of rows, and numbers have no leading zeros; TOP n is 1 to 10^6.

Up to 200000 records.

Example input

    KEY city SHOW city,count,sum(amount),p50(amount),dev(amount),last(note) SORT -3,1 TOP 2
    city, amount,note
    Rome,"1,200.50",a
    "Oslo ""N""",(20%),
    Rome,-3,"b|
    c"
    Paris,x

Example output

    Rome|2|1197.5|-3|851.003|b\|\nc
    Oslo "N"|1|-0.2|-0.2|-|-
