Find the quickest trips in a road network that changes with the time of day.

First line: `N M Q`, the numbers of towns (2 to 20000, numbered from 1), roads (0 to 60000) and questions (1 to 300). Then M road lines, then Q question lines. Times are minutes from 0 up; a day has 1440 minutes.

Road: `R a b minutes toll [OPEN from to] [SLOW from to percent] [ONEWAY]`

- The road joins a and b (both directions; with ONEWAY only from a to b). There can be several roads between the same towns, and roads from a town to itself.
- `minutes` (1 to 10^6) is the normal travel time, `toll` (0 to 10^9) is paid for every use.
- OPEN: a trip over the road can only start when the time of day is in [from, to). If from > to the range goes over midnight; if they are equal it is always open. from and to are 0 to 1439. Otherwise one must wait (in the town, for free).
- SLOW: if the trip starts at a time of day in [from, to) (over midnight and equal as above, where equal means always), the travel time is minutes * (100 + percent) / 100, rounded up. percent is -90 to 1000. It can pay to wait until a slow time is over, or until a fast one begins; waiting anywhere as long as one likes is allowed.

Question: `Q s d start budget maxroads [AVOID t t ...]`

What is the earliest time one can be in d, leaving s at `start` (0 to 10^9) or later, if the tolls together are at most `budget` (0 to 10^15; -1 means any), and at most `maxroads` roads are used (1 to 10, or -1 for any)? If budget is not -1, then maxroads is not -1. Towns after AVOID (at most 50) may not be visited at all, not even as s or d.

Among the trips with the earliest arrival take one with the smallest tolls in total, and among these the smallest number of roads (with maxroads -1 and budget -1, print only the arrival). Print `arrival toll roads`, or `arrival`, or `NO` if there is no such trip. If s = d the trip has no roads.

In questions with maxroads that is not -1, at most 3000 different roads can be reached from s with maxroads roads.

Example input

    4 5 5
    R 1 2 100 5 SLOW 480 600 50
    R 2 3 30 0 OPEN 1320 360
    R 1 3 400 1
    R 3 4 10 0 ONEWAY
    R 2 2 1 0
    Q 1 3 470 -1 -1
    Q 1 3 500 10 5
    Q 1 3 1300 0 3
    Q 4 1 0 -1 -1
    Q 1 4 1200 -1 3 AVOID 3

Example output

    870
    900 1 1
    NO
    NO
    NO
