Keep the books for accounts in several currencies, with exact decimal amounts.

Input is a list of commands, one per line, fields separated by single spaces. Names are 1-12 ASCII letters or digits and are
case-sensitive. Amounts can have up to 60 digits, so they do not fit in machine numbers.

An amount is written as digits, optionally followed by a dot and digits (`12`, `0.50`, `007.1`). It has no sign. An amount is
*valid* for a currency if, after dropping zeros at the end of the part after the dot, it has no more decimals than the
currency has. Printed amounts always have exactly the currency's number of decimals (no dot when that is 0), no unneeded
leading zeros, and a minus sign when negative. Zero is never printed with a minus sign.

Rounding is always half-even at the currency's number of decimals: to the nearest, and a tie goes to the even last digit.

Commands:

- `CUR code digits` defines a currency with 0 to 8 decimals.
- `ACC name code [limit]` opens an account with balance 0. `limit` is an amount: the balance may go down to minus that amount
  (default 0).
- `RATE from to rate` sets the rate: one unit of `from` is worth `rate` units of `to`. `rate` is a decimal greater than 0 with
  up to 20 decimals. Setting it again replaces it. It does not set the opposite direction.
- `DEP name amount` adds money. `WD name amount` takes money out.
- `XFER a b amount` takes `amount` (in a's currency) from a and adds it to b. If the currencies differ, the amount is
  converted: with the rate from a's to b's currency if there is one (multiply), otherwise with the rate from b's to a's
  currency (divide), and rounded. If there is no rate either way, the error is NORATE. a and b may be the same account.
- `SPLIT a amount b1:w1 b2:w2 ...` takes `amount` from a and shares it among b1, b2, ... in proportion to the whole-number
  weights (0 or more, up to 12 digits). All accounts must have a's currency. Work in the smallest units of the currency: each
  account first gets its exact share rounded down; the units left over go one each to the accounts with the largest fractional
  parts, ties going to the account listed first. The same account can be listed more than once, and can be a itself.
- `INT name percent` adds interest: balance times percent/100, rounded. `percent` is a decimal with up to 10 decimals and may
  start with a minus sign. The limit is not checked. A negative balance gets negative interest.
- `BAL name` prints the balance. `TOTAL code` prints the sum of the balances of all accounts in that currency.
- `BEGIN` starts a transaction. Transactions can be nested. `ROLLBACK` undoes everything done since the matching BEGIN,
  including opened accounts, currencies and rates. `COMMIT` keeps the changes and ends the innermost transaction; they can
  still be undone by an outer ROLLBACK.

BAL and TOTAL print their amount. Every other command prints `OK` if it worked. A command that fails changes nothing and
prints `ERR reason` with the first reason that applies, in this order:

1. `SYNTAX`: unknown command word, wrong number of fields, or a field that is not in the form described above (for a name, a
   currency code or a number). Currency codes are three capital letters A-Z. In this step an amount only has to be digits with
   an optional dot and digits (at least one digit on both sides). A SPLIT needs at least one `b:w`. `digits` is a single
   character 0 to 8. Percent and rate beyond their number of decimals are SYNTAX, and a rate of 0 is SYNTAX.
2. `EXISTS`: CUR or ACC for a code or account name that is already defined.
3. `UNKNOWN`: a currency or account that does not exist. ROLLBACK and COMMIT with no open transaction.
4. `CURRENCY`: SPLIT accounts in different currencies.
5. `NORATE`.
6. `AMOUNT`: an amount (or limit) that is not valid for the currency, or equal to 0 (a limit of 0 is fine).
7. `WEIGHT`: the weights of a SPLIT add up to 0.
8. `FUNDS`: the balance of the paying account would go below minus its limit. This is checked on the balance right after
   taking the amount out, before anything is added.

RATE with from and to the same is allowed and has no effect on transfers between accounts of the same currency.

There are at most 2000 commands.

Example input

    CUR USD 2
    CUR JPY 0
    ACC ann USD 10
    ACC bob JPY
    ACC cat USD
    DEP ann 100.10
    RATE JPY USD 0.0064
    XFER ann bob 0.08
    BAL bob
    SPLIT ann 0.05 cat:1 ann:1 cat:1
    BAL cat
    WD ann 120
    TOTAL USD

Example output

    OK
    OK
    OK
    OK
    OK
    OK
    OK
    OK
    12
    OK
    0.03
    ERR FUNDS
    100.02
