Match orders in a stock-exchange order book.

The first line has the number of commands N (1 to 200000). Each following line is a command; fields are separated by single
spaces. Ids are whole numbers below 2^53, prices and quantities whole numbers from 1 to 10^12. Trader names are 1-6 ASCII letters.

    NEW id trader B|S type price qty [peak]
    CXL id
    MOD id price qty
    TOP n

There is one book per input. Buy orders rest on the bid side, sell orders on the ask side. An incoming order first matches
against the opposite side: best price first (lowest ask, highest bid), and at the same price the order that is first in the queue.
A buy can match asks at or below its price, a sell can match bids at or above its price. Trades happen at the resting order's price.

`type`:

- `LIM` limit: match what is possible; the rest goes to the back of the queue at its price.
- `MKT` market: ignores its price field (which is written as 0); match what is possible, the rest is thrown away.
- `IOC`: like LIM, but the rest is thrown away.
- `FOK`: only if the whole quantity can be traded right now, do it; otherwise nothing happens. Hidden quantity counts; orders of the
  same trader do not.
- `POST`: if it could trade with any resting order at once (including the same trader's), it is rejected; otherwise it rests like LIM.
- `ICE` iceberg: like LIM, but when it rests only `peak` is shown at a time (it is the only type with `peak`, 1 <= peak <= qty). While
  it is the incoming order it matches with its full quantity. When the shown part of a resting iceberg has been used up, the next part
  of min(peak, remaining) is shown and the order moves to the back of the queue at its price. This happens at once, so the same
  incoming order can trade with it again after the rest of the queue.

Same trader: an incoming order never trades with a resting order of the same trader. When the next resting order to match belongs to
the same trader, that resting order is cancelled in full (including hidden quantity) and matching goes on. FOK orders that do
nothing and rejected POST orders cancel nothing.

`CXL id` removes a resting order. `MOD id price qty` changes a resting order; qty is the new total remaining quantity (shown plus
hidden). If the price is the same and qty is not more than the current remaining quantity, the order keeps its place in the queue: for
an iceberg, the hidden part is reduced first, then the shown part. Otherwise the order is taken out and comes in again as a new
incoming order with the same id, trader, side, type (LIM, POST or ICE) and the new price and qty, matching as described above (a POST
that could trade is rejected, which removes it; an iceberg keeps its peak, or qty if that is smaller).

Ids of NEW orders that already rest in the book are errors; an id can be used again once it is no longer resting.

Output, in order:

- For every trade `T incoming resting price qty`. An incoming order that meets the same resting iceberg again after it moved prints a
  separate trade each time.
- For every cancel because of the same trader `X id remaining`.
- For NEW: if the order ends up resting `R id remaining` (total remaining), after its trades. For a thrown-away rest of MKT or IOC
  `D id remaining`. For FOK that does nothing and for rejected POST `K id`. If the id already rests: `E id` and nothing else. An order
  traded in full prints nothing more than its trades.
- For CXL: `C id remaining`, or `E id` if it does not rest.
- For MOD: `E id` if it does not rest. If it keeps its place: `M id qty`. Otherwise the same output as a NEW.
- For TOP n (1 <= n <= 10): `TOP` followed by the best n bid levels and then the best n ask levels, best first, each written as
  ` price:shown:count` (total shown quantity and number of orders at that price), with ` |` between the two sides. For example
  `TOP 99:5:1 | 101:30:2 102:7:1`. An empty side leaves its place empty: `TOP |`.

Totals can be larger than 2^53 but always fit in 64 bits.

Example input

    9
    NEW 1 ann S LIM 101 10
    NEW 2 bob S ICE 101 30 10
    NEW 3 cat S LIM 102 7
    TOP 2
    NEW 4 dan B LIM 101 25
    MOD 2 101 8
    NEW 5 bob B FOK 102 10
    NEW 6 bob B IOC 103 8
    TOP 1

Example output

    R 1 10
    R 2 30
    R 3 7
    TOP | 101:20:2 102:7:1
    T 4 1 101 10
    T 4 2 101 10
    T 4 2 101 5
    M 2 8
    K 5
    X 2 8
    T 6 3 102 7
    D 6 1
    TOP |
