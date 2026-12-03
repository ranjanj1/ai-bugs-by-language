Simulate a cache that forgets the least useful entries.

The first line is `N C W`: the number of commands (1 to 200000), the capacity C in bytes (1 to 10^15) and the half-life W in seconds (1 to 10^9). Each command line starts with a time t (whole seconds, 0 to 10^15, never going down). Keys are 1 to 20 letters and digits.

    t SET key size [ttl]
    t GET key
    t TOUCH key ttl
    t DEL key
    t PIN key
    t UNPIN key
    t RENAME key new
    t STAT
    t DUMP n

An entry has a size, an expiry time (or none), a use count, the time of its last use, a pin and an order number. Every operation first removes all entries whose expiry time is at or before t (they expire; also pinned ones).

Use counts fade: every time the use count of an entry is looked at or changed at time t, it is first halved (rounded down) once for every full W seconds since the entry's *base time*, and the base time moves on by that many times W. A new entry has its base time at t.

- SET: if it cannot be done (see below), print `REJECT` and change nothing; if the key exists, it stays as it is (without a use). Otherwise: if the key exists its size and expiry are replaced (no ttl means no expiry), its use count grows by 1, the last use is t, pin and order number stay. Otherwise a new entry with use count 1 is made and gets the next order
  number (1, 2, 3, ... over the whole run). Before that, entries are evicted until the total size of all entries with the new size is at most C. The entry that is set is never evicted by its own SET. Evicted is always the entry that is not pinned with the smallest use count (faded at time t), among equals the one with the oldest last use, among equals the smallest order number. If evicting all
  entries that may be evicted is not enough, the SET is rejected (and nothing is evicted). Print `OK` followed by the evicted keys in order, separated by spaces.
- GET: print `HIT size` and use count + 1, last use t; or `MISS`. TOUCH: sets the expiry to t + ttl, ttl 0 removes the expiry; it is not a use. Print `OK` or `MISS`. ttl of a SET is at least 1; the entry expires at t + ttl.
- DEL, PIN, UNPIN: print `OK` or `MISS`. PIN on a pinned entry and UNPIN on one that is not pinned print `OK` too.
- RENAME: the entry gets the new key and keeps everything else. An entry that already has the new key is removed first (renaming to the same key changes nothing). Print `OK` or `MISS`.
- STAT: print `entries bytes pinned hits misses evicted expired` so far (hits and misses of GET only, evicted by SET, expired entries in total; `bytes` is the total size, `pinned` the number of pinned entries).
- DUMP n: print the n entries that would be evicted first as ` key:count` (count faded), all on one line after `DUMP`; there can be fewer.

Sizes are 1 to 10^15, ttl at most 10^15. Use counts are small, totals can be large. There are at most 300 DUMP commands, with n at most 20; SET, GET and the others can come in any number, with 100000 entries in the cache. W is at least a fortieth of the time between the first and the last command.

Example input

    12 100 10
    0 SET a 40
    1 SET b 40 20
    2 GET a
    3 SET c 30
    4 GET a
    14 DUMP 5
    15 PIN c
    16 SET d 70
    21 SET e 60
    22 STAT
    22 RENAME a c
    23 DUMP 2

Example output

    OK
    OK
    HIT 40
    OK b
    HIT 40
    DUMP c:0 a:1
    OK
    OK a
    OK d
    2 90 1 2 0 3 0
    MISS
    DUMP e:1
