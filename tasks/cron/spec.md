Work out when jobs run.

Every input line is one command. `NEXT n from expression` prints the next n (1 to 50) times at or after `from`, one per line, when a job with this time expression runs. `COUNT from to expression` prints how many times it runs from `from` (included) to `to` (not included). `LAST before expression` prints
the last time before `before`. Times are local wall-clock times without time zones, written YYYY-MM-DD HH:MM:SS (with one space, so they are two fields), in the proleptic Gregorian calendar, years 1900 to 2199; no job runs outside these years. If there are fewer times, the lines end with `END`; LAST without a time prints `NONE`.
An expression that is not valid prints `BAD`.

An expression has 6 or 7 fields separated by one or more spaces: seconds, minutes, hours, day of month, month, day of week, and optionally year. Letters can have any case.

A field is a list of items separated by commas. An item is

- `*`, a value, or a range `a-b` (both ends included), each optionally followed by `/k` (every k-th value of it, beginning with the first; k is 1 to 9999). `a/k` means `a-max/k`.
- In the fields for seconds, minutes, hours, month and day of week, a range with a > b goes round the end (`22-2` in the hours is 22, 23, 0, 1, 2, in this order for `/k`). In the fields for day of month and year such a range is not valid.

Values: seconds and minutes 0-59, hours 0-23, day of month 1-31, month 1-12 or JAN-DEC, day of week 0-7 (0 and 7 are Sunday) or SUN-SAT, year 1900-2199. A value may have leading zeros. `*` in the day of week is 0-6; `7/k` is only 7; a range may end with 7 as Sunday (`5-7` is Friday to Sunday, `0-7` is every day, in this order), and
one that starts with 7 is treated as if it started with 0 (`7-2` is 0-2).

Day of month also allows the items (without `/k`): `L` the last day of the month, `L-n` n days before it (1 to 30; if there is no such day, none), `nW` the weekday (Monday to Friday) nearest to day n (1-31) in the same month (Saturday: the day before, or if that is in another month the Monday after; Sunday: the day
after, or if that is in another month the Friday before; a month without day n has none), `LW` the last weekday of the month.

Day of week also allows: `d#n` the n-th (1 to 5) weekday d of the month (if it exists), `dL` the last weekday d of the month. d can be a number or a name.

`?` is allowed as the whole day-of-month field or the whole day-of-week field, but not both, and means the same as `*`.

If neither the day-of-month nor the day-of-week field starts with `*` or is `?`, a day matches when at least one of the two fields matches. Otherwise it must match both.

Instead of the fields one of these words can be used: `@yearly` (0 0 0 1 1 *), `@monthly` (0 0 0 1 * *), `@weekly` (0 0 0 * * 0), `@daily` (0 0 0 * * *), `@hourly` (0 0 * * * *). `@every Ns`, `@every Nm` or `@every Nh` (N from 1 to 10^9) runs every N seconds, minutes or hours, counted from 1970-01-01 00:00:00 (forward and backward).

At most 2000 commands. COUNT can cover the whole 300 years with a job that runs every second.

Example input

    NEXT 3 2024-02-28 23:59:59 0 0 12 L-1,15W feb,mar ?
    COUNT 2024-01-01 00:00:00 2025-01-01 00:00:00 0 30 22-2/2 13 * FRI
    LAST 2024-03-01 00:00:00 0 0 0 ? * 5#5 2020-2024/2
    NEXT 2 1999-12-31 23:59:50 @every 7s
    NEXT 1 2024-01-01 00:00:00 0 0 0 5-1 * *

Example output

    2024-03-15 12:00:00
    2024-03-30 12:00:00
    2025-02-14 12:00:00
    186
    2022-12-30 00:00:00
    1999-12-31 23:59:55
    2000-01-01 00:00:02
    BAD
