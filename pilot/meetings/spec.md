Expand recurring meetings across time zones.

Input is a list of commands, one per line. Fields are separated by single spaces. Zones and meetings are always defined
before they are used, and names are 1-12 ASCII letters or digits.

    FIXED name offset
    ZONE name std dst start end

Offsets look like +05:30 or -03:00. A FIXED zone always uses its offset. A ZONE uses offset `std`, except while daylight
time is in force, when it uses `dst`. `dst` is always greater than `std`. `start` and `end` say when daylight time begins and
ends in every year, written `month.week.day/HH:MM`, for example `3.2.0/02:00`. `day` is 0 for Sunday to 6 for Saturday.
`week` 1 to 4 is the first to fourth such day of the month, and 5 is the last one in the month. The time of `start` is in
standard local time, and the time of `end` is in daylight local time. The start month can come after the end month (southern
hemisphere): daylight time then runs across the new year.

    MEET id zone date time minutes rule [COUNT n | UNTIL date] [EXCEPT date,date,...]

`date` is YYYY-MM-DD, `time` is HH:MM local wall-clock time in the zone, `minutes` (1 to 20000) is how long each occurrence
lasts in elapsed time. The parts in brackets are optional and come in this order. `rule` is one of:

- `D/k`  every k days, counting from `date`.
- `W/k/MO,WE`  on the listed weekdays (MO TU WE TH FR SA SU, in any order) of every k-th week, counting from the week that
  contains `date`. Weeks start on Monday.
- `M/k/n`  on day n (1 to 31) of every k-th month, counting from the month of `date`. Months without that day are skipped.
- `N/k/wDD`  on the w-th weekday DD of every k-th month, for example `N/1/2TU` or `N/2/-1FR`. w is 1 to 5, or -1 to -5
  counting back from the end of the month. Months that have no such day are skipped.

Only dates on or after `date` count, and `date` itself is an occurrence only if it fits the rule. COUNT n keeps the first n
occurrences; UNTIL keeps occurrences whose local date is on or before that date. With neither, the meeting repeats forever.
EXCEPT then removes occurrences on those local dates (they still use up a place in COUNT).

If the local start time is skipped by the start of daylight time, the occurrence starts later by the length of the gap (with
a one-hour gap, 02:30 becomes 03:30). If it happens twice, the first one is meant.

    RANGE from to

`from` and `to` are UTC instants written YYYY-MM-DDTHH:MM, with from < to, at most 400 days apart. An occurrence is in the
range if it covers at least one minute of [from, to). For each occurrence in the range print

    id startUTC endUTC startLocal endLocal

startUTC and endUTC are written YYYY-MM-DDTHH:MMZ. startLocal and endLocal are in the meeting's zone, written
YYYY-MM-DDTHH:MM followed by the offset in force at that instant. Sort by start instant, then by id in ASCII order. If nothing
is in the range, print NONE.

    CLASH from to

Print the number of pairs of different occurrences (of the same meeting or of different ones) that are both in the range and
share at least one minute.

All years are between 1990 and 2060. There are at most 200 commands, and every meeting starts within 40 years of any range.

Example input

    ZONE NY -05:00 -04:00 3.2.0/02:00 11.1.0/02:00
    MEET standup NY 2025-03-07 02:30 30 D/1 COUNT 4 EXCEPT 2025-03-08
    RANGE 2025-03-01T00:00 2025-04-01T00:00
    CLASH 2025-03-01T00:00 2025-04-01T00:00

Example output

    standup 2025-03-07T07:30Z 2025-03-07T08:00Z 2025-03-07T02:30-05:00 2025-03-07T03:00-05:00
    standup 2025-03-09T07:30Z 2025-03-09T08:00Z 2025-03-09T03:30-04:00 2025-03-09T04:00-04:00
    standup 2025-03-10T06:30Z 2025-03-10T07:00Z 2025-03-10T02:30-04:00 2025-03-10T03:00-04:00
    0
