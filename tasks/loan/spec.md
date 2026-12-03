Work out payment plans for loans.

Amounts are written with exactly two decimals (`1200.00`), percentages with up to 6 decimals (`4.375`). Everything is calculated exactly and rounded only where it is said, always to cents, half up (away from zero).
Amounts can be up to 10^15.

The input has blocks. A block starts with `LOAN name amount start rate basis`, then option lines, then `END`. `start` is a date YYYY-MM-DD, `rate` the yearly interest in percent, `basis` one of:

- `30/360`: between dates d1 and d2 there are 360*(y2-y1) + 30*(m2-m1) + (D2-D1) days, where D1 is 30 if the day of d1 is 31; then D2 is 30 if the day of d2 is 31 and D1 is now 30. The
  year has 360 days.
- `ACT/360` and `ACT/365`: real number of days; the year has 360 or 365 days.
- `ACT/ACT`: each day counts 1/365, or 1/366 if it lies in a leap year. Days are counted from d1 (included) to d2 (not included).

Interest for a period from d1 to d2 is balance * rate/100 * (the year fraction), rounded. If the balance or the rate changes inside a period, the parts are added up exactly and rounded once.

Option lines, in any order, each kind at most once unless it says otherwise:

- `TERM n` number of regular payments, 1 to 600 (always present).
- `EVERY k` months between payments, 1 to 12 (default 1). Payment i is due i*k months after `start`: the same day of the month, or the last day of the month if the month is shorter.
- `EOM`: if `start` is the last day of its month, every due date is the last day of its month. Otherwise it has no effect.
- `METHOD level p`, `METHOD equal`, `METHOD bullet` (always present). `level p`: every payment is the amount p. `equal`: every payment repays amount/n of the principal, rounded (n is TERM and amount the original amount), plus the interest. `bullet`: payments are interest only, the last one repays everything.
- `SKIP i j ...`: at these payments nothing is paid at all; the interest of the period is added to the balance on the due date.
- `RATE date r` (any number of lines): from this date on (included) the rate is r. Dates are after `start`. If several lines have the same date, the last line counts.
- `EXTRA date amount` (any number of lines): on this date the borrower repays this much extra principal. It takes effect before the interest of that day is counted (the day itself already has the lower balance), in order of date, then in order of lines. Dates are not before `start`. If it is more than the balance, only the balance is taken. An extra on a due date is taken after the payment of that day. Interest on the repaid part up to that date is paid with the next payment.
- `FEE amount`: added to every payment that is paid (not to the skipped ones), not part of principal or interest.
- `ROUNDUP m`: the total of each paid payment, including the fee, is rounded up to a multiple of m (an amount), except the last payment; the difference is extra principal. It never takes more than the balance.
- `STOP n`: after payment n (if it exists) the whole balance is repaid together with that payment.

Payments: at each due date the interest of the period is calculated (from the last due date, or `start`). With `level p`, the principal part is p minus interest; it can be negative (then the balance grows). If it is more than the balance, it is the balance. At the last payment (TERM), and at STOP, the principal part is the whole balance.
With `equal` it is at most the balance. If the balance is 0 right before a due date and no interest is due, the plan ends and that payment and all later ones do not happen. If the payment is skipped but is the last one, it is paid.

For each block print `name`, then one line per payment: `i date interest principal fee total balance` (total = interest + principal + fee, balance after the payment and before an extra of the same day), for a skipped payment
`i date interest SKIPPED balance` (with the balance that includes the interest), then `TOTAL interest total days`, with the sum of all interest (also of skipped payments), the sum of all totals plus all extras really taken, and the number of days from `start` to the last due date that happened (real days; 0 if none).
Amounts are printed with two decimals, with a minus sign if negative.

Example input

    LOAN car 10000.00 2023-12-31 6.5 30/360
    TERM 4
    METHOD level 2520.00
    EXTRA 2024-02-10 300.00
    RATE 2024-03-15 7
    FEE 1.50
    END
    LOAN b 500.00 2024-01-31 5 ACT/ACT
    EOM
    SKIP 1
    TERM 2
    METHOD bullet
    END

Example output

    car
    1 2024-01-31 54.17 2465.83 1.50 2521.50 7534.17
    2 2024-02-29 38.42 2481.58 1.50 2521.50 4752.59
    3 2024-03-31 28.52 2491.48 1.50 2521.50 2261.11
    4 2024-04-30 13.19 2261.11 1.50 2275.80 0.00
    TOTAL 134.30 10140.30 121
    b
    1 2024-02-29 1.98 SKIPPED 501.98
    2 2024-03-31 2.13 501.98 0.00 504.11 0.00
    TOTAL 4.11 504.11 60
