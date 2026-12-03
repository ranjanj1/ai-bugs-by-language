Learn and use text tokens.

First line: `TRAIN k` (0 to 3000). Then training lines up to a line `---`, then lines to encode, up to a line `===`, then lines to decode. Text is UTF-8, bytes 0 to 255 are the first 256 tokens (token id = byte).

Each line (without its newline) is split into words: a word is a space together with the characters up to the next space; at the start of a line the word begins without a space if the line does not start with one; every further space right after a space is a word of its own, that is a space alone (`a  b` is `a`, ` `, ` b`). A word is the sequence of its bytes.

Training: count all neighbouring pairs of tokens in all words of all training lines (in `aaa` the pair (a, a) counts twice). The pair with the largest count becomes a new token, with the next id (256, 257, ...). Among equal counts: the pair whose first token has the smaller byte string, then whose second token has the smaller byte string (compared byte by byte as unsigned numbers, a prefix is smaller; if two tokens have the same
byte string the smaller id comes first). In all words, going from left to right, every occurrence of the pair that does not overlap with one replaced before it is replaced by the new token. This is done k times, or until the largest count is below 2.

Encoding a line: split into words; in each word the pair that was learned first is replaced everywhere (from left to right, not overlapping), then again the pair among those present that was learned first, until none is left. Print the ids separated by spaces (an empty line for an empty line).

Decoding: the line has ids separated by single spaces (or is empty). Print the text of the tokens. If an id does not exist print `BAD`. Bytes that are not valid UTF-8 are printed as U+FFFD: one for each maximal part of a character that is valid so far, or for each single byte otherwise (the usual rule: `E2 82 41` gives one U+FFFD and A; `C0 80` gives two; `ED A0 80` gives three; `F0 9F 98` at the end gives one).
Newline, carriage return and tab bytes are printed as `\n`, `\r`, `\t`.

Before the encoded lines print one line for each new token: `id first second count`, with the count that it had when it was chosen. Then the encoded lines, then the decoded ones. The training text has at most 2 million bytes, with at most 60000 different words; the text to encode at most 300000 bytes, words have at most 20000 bytes in training (words over 100 bytes make up at most 100000 bytes) and in encoding.

Example input

    TRAIN 4
    low lower lowest
    aaaa  aaa
    ---
    lowlow  aaaaa é
    ===
    256 258 195
    10 999

Example output

    256 97 97 5
    257 108 111 3
    258 257 119 3
    259 32 258 2
    258 258 32 32 256 256 97 32 195 169
    aalow�
    BAD
