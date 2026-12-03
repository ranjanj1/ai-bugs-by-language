Unpack a compressed file.

The input is hexadecimal digits (either case), with spaces and newlines anywhere between bytes and also between the two digits of a byte. Any other character, or an odd number of digits, is the error `HEX`.

The bytes are read as a stream of bits, each byte from its highest bit to its lowest. A field of k bits is a number, highest bit first. The stream is:

- 16 bits `0x5A4B`, else error `MAGIC`.
- 8 bits version, must be 1 or 2, else error `VERSION`.
- Blocks, up to a last block. A block starts with 1 bit `last` and 2 bits type.

Type 0, stored: skip to the next byte boundary, 16 bits length n, 16 bits that must be the bitwise complement of n (else error `LENGTH`), then n bytes that are output as they are.

Type 1, fixed codes: symbols 0 to 255 have code length 9, symbols 256 to 383 have code length 8, and the codes are made from these lengths as in type 2. Distances are 5 bits, the number itself (0 to 31).

Type 2, own codes: 9 bits, the number A of literal/length symbols minus 257 (A is 257 to 512 or the error `TABLE`), 5 bits, the number B of distance symbols minus 1 (1 to 32). Then the code lengths of the A + B symbols follow as one list, in 4-bit units: 0 to 12 is a length (0 = symbol not used); 13: repeat the previous length 3 + (2 bits) times (error `TABLE` if there is none); 14: length 0, 3 + (4 bits) times;
15: length 0, 19 + (7 bits) times. A repeat that goes beyond A + B symbols is the error `TABLE`. Repeats can go over from the first part to the second.

Codes are made from the lengths: shorter codes come first; among equal lengths, in order of the symbols. The first code is all zeros; each next code is the previous one plus 1, shifted left by the difference of the lengths. The set of lengths must use up the code space exactly (the sum of 2^-length is 1), else error `TABLE`, with two exceptions: a distance part where exactly one
symbol is used, with length 1, is allowed (its code is the bit 0; reading the bit 1 is the error `CODE`); a distance part with no symbols is allowed (then any distance is the error `CODE`). Symbol 256 must have a length, else error `TABLE`. Check the literal/length part first.

Type 3: error `TYPE`.

Data of types 1 and 2 are symbols up to symbol 256, which ends the block. Symbols below 256 are output bytes. A symbol s above 256 is a copy: length symbols 257 to 264 are lengths 3 to 10; after that, with q = (s - 265) div 4 and r = (s - 265) mod 4, the length is 11 + 8 * (2^q - 1) + r * 2^(q+1) plus (q + 1) extra bits.
More than 16 extra bits (q > 15) is the error `CODE`. After the length the distance symbol d follows: 0 to 3 are distances 1 to 4; after that, with q = (d - 4) div 2 and r = (d - 4) mod 2, it is 5 + 4 * (2^q - 1) + r * 2^(q+1) plus (q + 1) extra bits. The copy takes `length` bytes from `distance` bytes before the end
of the output, one after the other, so it can reach bytes written by the copy itself. A distance that goes before the start of the output is the error `DISTANCE`. In version 2 a distance symbol 0 does not mean distance 1 but the last distance that was used (in any block; before any copy it is the error `DISTANCE`).

After the last block skip to the next byte boundary. Then 32 bits checksum: with a = 1 and b = 0, for every output byte x: a = (a + x) mod 65521, b = (b + a * 3) mod 65521; the checksum is b * 65536 + a, in version 2 all 32 bits inverted. Wrong: error `SUM`. Then 32 bits, the number of output bytes: wrong: error `SIZE`. If bytes are left over, error `EXTRA`. If the bits
run out anywhere, the error is `END` (also in a field, before it is judged). The output is never more than 3 million bytes.

Print `ERROR name` for the first error in the order of reading, or `OK size`, then the 32-bit FNV-1a hash of the output as 8 lowercase hex digits (start 2166136261; for each byte: xor, then times 16777619, mod 2^32) after a space, then on the next lines the first 200 output bytes: printable ASCII (32 to 126) as they are except `\` as `\\`, newline as `\n`, others as `\xhh`,
in lines of at most 64 output characters (an escape is never split).

Example input

    5a4b01b61b158ec362b1 838a155ce1ea4000d9140
    79100000013

Example output

    OK 19 bd6c53c9
    abcabcabcabcabc\n\\\xc3\xa9
