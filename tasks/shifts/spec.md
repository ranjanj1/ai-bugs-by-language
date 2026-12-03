Work out the pay for a list of work shifts.

Lines of the input, fields separated by single spaces; settings can come anywhere and hold for the whole input:

- `RATE name amount` hourly pay of a person, an amount with two decimals (up to 10000.00). `RATE name amount FROM date`: from this date on. Each person has at least one RATE without FROM, if several, the last one counts; several with the same date: the last one counts.
- `HOLIDAY date`.
- `SHIFT name date HH:MM HH:MM [BREAK minutes]...` a shift that starts on the date at the first time and ends at the second; if the second is not later than the first it ends on the next day (equal means 24 hours). BREAK can occur several times; the break times are added.
- `BREAKS HH:MM-HH:MM` cannot be used together with BREAK in one shift; it can follow a SHIFT's times several times (`SHIFT a 2024-01-01 08:00 16:00 BREAKS 12:00-12:30 BREAKS 14:00-14:10`): unpaid time at these times of day (within the shift; the part outside of it has no effect; the range is taken on the day of the start, and if it ends before or when it starts it goes
  over midnight; it is also taken on the next day for the part of the shift that is there). Overlapping ranges count once.
- `ROUND n`: start and end of shifts are rounded to a multiple of n minutes after midnight (n is 1, 5, 6, 10, 12, 15, 20 or 30) before anything else: the start up, the end down. Breaks are not rounded. If the end is then at or before the start, the shift has no time.

Shifts of one person that overlap or touch are joined into one; breaks (BREAK minutes) are added, breaks ranges are put together (each belongs to the time of its own shift, but takes away time from the joined shift wherever it lies).

Rules, per minute of work:

1. Minutes in breaks ranges are not worked. Minutes of BREAK are taken away from the joined shift where the pay would be lowest (the rule for this is below).
2. The pay of a minute is rate/60 (the rate of its own calendar date) times (100 + supplements)/100. Supplements in percent: night 25 (from 23:00 to 06:00), Sunday 50, holiday 125. On a holiday that is a Sunday only the holiday counts. Night is added to Sunday or holiday, except that from 00:00 to 04:00 it is 40 instead of 25 if the (joined) shift started before midnight of that night.
3. Overtime: the worked minutes of a joined shift beyond 8 hours (after all breaks) get 25 more, beyond 10 hours 50 more (in order of time). In addition, worked minutes of a week (Monday to Sunday, by calendar date of the minute) beyond 40 hours get 25 more, if they do not have overtime from the shift already. Minutes count for the week in order of time, also the ones with overtime.
4. Let w be the worked minutes of a joined shift after breaks ranges and BREAK minutes, and b the minutes of the shift that were taken away by them. If w is over 540 and b under 45, further min(45 - b, w - 540) minutes are taken away, and if that is less than 30 - b, 30 - b minutes instead (never making the worked time less than 360).
   If w is over 360 but not over 540 and b under 30, min(30 - b, w - 360) minutes are taken away.

BREAK minutes (also those of rule 4) are taken from the minutes with the lowest supplement of rule 2 (rates do not matter), among equals the latest ones. If there are not enough minutes nothing is left.

Output: for each person in order of the first SHIFT: `name minutes regular night sunday holiday overtime pay`, where minutes is the number of worked minutes, regular are minutes without any supplement or overtime, night the minutes between 23:00 and 06:00, sunday the minutes with the Sunday supplement, holiday those with the holiday supplement, overtime those with any overtime; pay is calculated exactly for all minutes of the person and rounded to
cents, half up. Then a line `TOTAL minutes pay` with the sums of the printed values. Persons with no worked minutes are printed too.

Dates are between 1990-01-01 and 2100-12-31. At most 3000 shifts.

Example input

    RATE ann 20.00
    RATE bob 18.50
    RATE bob 19.00 FROM 2024-01-02
    HOLIDAY 2024-01-01
    SHIFT bob 2023-12-31 22:00 06:30 BREAK 15
    SHIFT ann 2024-01-03 08:00 17:30 BREAKS 12:00-12:20
    SHIFT bob 2024-01-02 14:00 15:00

Example output

    bob 540 60 420 90 390 0 374.66
    ann 540 480 0 0 0 60 185.00
    TOTAL 1080 559.66
