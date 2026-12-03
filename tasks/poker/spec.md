Deal with the pots at the end of poker hands played with jokers.

The input has hands, separated by one empty line. The first line of a hand is `BOARD` followed by 5 cards. Each following line is a player, in seat order starting left of the dealer:

    name chips status card card

`chips` (a whole number up to 10^15) is what the player has put into the pot, `status` is `IN` or `FOLD`. Players who folded have no cards on the line. 2 to 12 players, names are ASCII letters.

A card is a rank `2 3 4 5 6 7 8 9 T J Q K A` and a suit `c d h s`, or `*`, a joker. There can be any number of jokers, and the same card can occur more than once (several decks).

The hand of a player is the best hand of 5 cards out of the player's 2 cards and the board. A joker stands for any card its owner likes, chosen freely for each player (also the ones on the board, and also a card that is already there). The kinds of hands, from best to worst:

1. `FIVE` five cards of one rank
2. `STRAIGHTFLUSH` a straight in one suit
3. `FOUR` four of one rank
4. `FULL` three of one rank and two of another
5. `FLUSH` five of one suit
6. `STRAIGHT` five ranks in a row; A can be high (T J Q K A) or low (A 2 3 4 5, the lowest straight); no going round
7. `THREE`, 8. `TWOPAIR`, 9. `PAIR`, 10. `HIGH`

Hands of the same kind are compared by rank: straights by their highest card; FIVE by its rank; FOUR, FULL, THREE, TWOPAIR and PAIR first by the rank of the larger group, then by the next group, then by the remaining cards from high to low; FLUSH and HIGH by all five cards from high to low. Suits never decide.

Pots: the chips of folded players stay in. The main pot is what all players who are IN have put in at least up to the smallest amount of an IN player, and so on for the next larger amount (side pots): for each different amount of IN players in increasing order, the pot gets from every player (also folded ones) the part of that player's chips between the previous amount and this one.
Chips of a folded player above the largest amount of the IN players go into the last pot. A player can win only the pots up to the player's own amount. If only one player can win a pot, that player gets it. Each pot is shared equally by the best hands among the players who can win it.
Odd chips of a pot that cannot be shared go one each to the winners in seat order, the first one left of the dealer first.

For each hand print one line for each player who is IN, in seat order, `name KIND ranks won`, where ranks are the five ranks of the best hand in the order in which they are compared (groups first, larger group first; straights from high to low, the low straight as `5432A`), and won is all that the player gets. If only one player is IN, print just `name - - won`.
Then a line `POTS` followed by the pots in order, each as ` amount:names`, the names of those who share it joined with `+` in seat order. Pots of 0 are left out (if all are, the line is just `POTS`). Print an empty line between hands.

There are at most 1500 hands, with at most 7 jokers among the 7 cards of a player. The program must be quick even if all have many jokers.

Example input

    BOARD * Ts 9h 2c 2d
    ann 100 IN As Ks
    bob 250 IN 8s 7s
    cat 40 FOLD
    dan 301 IN * Jh
    
    BOARD 2c 3d 4h 9s Ks
    ann 0 IN Ac 5c
    bob 7 IN Ad 5d
    cat 7 IN Ah 5h

Example output

    ann THREE 222AK 0
    bob STRAIGHT JT987 0
    dan FOUR 2222J 691
    POTS 340:dan 300:dan 51:dan
    
    ann STRAIGHT 5432A 0
    bob STRAIGHT 5432A 7
    cat STRAIGHT 5432A 7
    POTS 14:bob+cat
