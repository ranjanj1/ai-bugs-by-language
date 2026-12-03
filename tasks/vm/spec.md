Assemble and run a program for a small 32-bit machine.

The machine has registers r0 to r7 (32 bits, all 0 at the start), flags Z, N, C and V (all 0), and 4096 bytes of memory (all 0), addresses 0 to 4095. `sp` is another name
for r7, and it starts at 4096. Numbers of several bytes are stored with the lowest byte first; a word is 4 bytes and may be at any address.

The input is one program, one item per line. Anything from a `;` to the end of the line is a comment, except inside a text literal. Spaces and tabs around tokens are ignored. A line
can start with a label `name:` (letters, digits, `_`, not starting with a digit, case-sensitive; several labels on a line are allowed), followed by nothing, by a directive or by an instruction. Instruction, register and
directive names can be written in any letter case.

Directives place bytes in memory, starting at address 0 and going up: `.word e, e, ...`, `.byte e, ...` (the lowest 32 or 8 bits of each), `.text "..."` (the UTF-8 bytes; `\n`, `\"` and `\\` are the only escapes),
`.space e` (zero bytes), `.org e` (continue at this address). A label before a directive is the address where the directive
starts (for `.org`, the address before it moves); a label before an instruction is the number of that instruction, counted from 0. A label alone on a line belongs to the next directive or instruction; at the end of the program it is the number of instructions.
`.const name e` defines a constant and places nothing. The expression of `.space` and `.org` only uses names defined on earlier lines.

Expressions: numbers (decimal, `0x..` or `'c'`, one ASCII character), names of labels and constants (also ones defined later), `-` and `~` in front, `* / %`, `+ -`, `<< >>`, `&`, `^`, `|`, and parentheses, with the precedence of C (the order given here is from tight to loose). They are
computed with 64-bit signed wrap-around; `/` and `%` cut toward zero, `>>` keeps the sign, shift amounts are always 0 to 63. Constants may use other names. Where a value is used in an instruction, its lowest 32 bits are used.

Operands: `d` is a register; `s` is a register or `#e`; `m` is `[r]`, `[r + e]`, `[r - e]` or `[e]` (a register in brackets must come first; the address is computed with 32-bit wrap-around); `t` is an expression (an instruction number).

    mov d, s        d = s                                        sets Z N
    add d, s  sub d, s  adc d, s  sbc d, s    d = d + s, d - s, d + s + C, d - s - C           sets Z N C V
    mul d, s        lowest 32 bits of the product                sets Z N
    mulh d, s       highest 32 bits of the signed 64-bit product            sets Z N
    div d, s  rem d, s    signed, cut toward zero                sets Z N
    udiv d, s  urem d, s  unsigned                               sets Z N
    and or xor d, s ; not d ; neg d (neg is 0 - d with all four flags)      and/or/xor/not set Z N
    shl d, s  shr d, s  sar d, s  ror d, s    by s mod 32; sar keeps the sign                  sets Z N, and C to the last bit shifted out (C unchanged when the amount is 0)
    cmp d, s        flags of sub, d unchanged
    tst d, s        flags of and, d unchanged
    ld d, m ; ldb d, m ; ldbs d, m            word; byte; byte with sign                       no flags
    st d, m ; stb d, m                        word; lowest byte                                no flags
    lea d, m        d = address                                  no flags
    push s ; pop d                            sp moves by 4: down before storing, up after loading
    jmp t ; jz jnz jc jnc jn jnn jv jnv t     jump if the flag is set / not set
    jlt jge jgt jle t (signed) ; jb jae ja jbe t (unsigned)      conditions as after `cmp a, b`: a < b, a >= b, ...
    call t ; ret                              the number of the next instruction is pushed / popped
    callr d ; jmpr d                          the target is the number in d
    trap t          t is the address of a handler (an instruction number) for later faults; trap -1 removes it
    out d ; outu d ; outx d ; outc d          prints d as signed decimal, unsigned decimal, or 8 hex digits (a-f), each followed by a newline; outc prints the character with that code point (0 to 0x10FFFF, not a surrogate), nothing after it
    in d            reads the next number of the input list; C = 0; if there is none d = 0 and C = 1
    nop ; halt

For add and adc, C is the carry out of bit 31; for sub, sbc, cmp and neg, C is 1 if a borrow was needed (unsigned a < b + C). V is signed overflow. Z is "result is 0", N is bit 31 of the result.

The line `.input n, n, ...` (decimal numbers, optional minus, from -2^31 to 2^32-1) adds numbers to the input list; it can occur several times and is not an expression.

Faults: 1 divide by zero, 2 overflow (div or rem of -2^31 by -1), 3 a byte outside memory is read or written, 4 a jump, call, ret or trap handler goes to a number that is not an instruction (also running past the last instruction; a `trap` is checked when a fault uses it),
5 outc with a bad code point. A faulting instruction changes nothing (a fault 4 happens at the jump, call or ret itself; call checks its target before it pushes, and a call that cannot push is fault 3). If a handler is set, it is removed; if its number is not an instruction, the program stops with fault 4 at the same instruction. Otherwise the fault number goes to r0, the number of the faulting instruction (for running past the end: of the last instruction executed) to r1, and the
program goes on at the handler. Without a handler the program stops.

Every instruction counts as one step, also a faulting one. After 200000 steps the program stops. At the end print one more line (start a new line first if the last output was from outc and did not end with a newline): `HALT`, `FAULT n at i` or
`LIMIT`, then a line `r0=.. r1=.. ... r7=..` with signed decimals, then a line `flags=ZNCV` with a `-` for each flag that is 0.

The program text is always correct: no unknown names, no bad operands, no division by 0 in expressions, no data outside memory, at most 3000 lines.

Example input

    ; sum of squares
    .input 3, -4, 5
    total: .word 0
    loop: in r1
          jc done
          mov r2, r1
          mul r2, r1
          ld r3, [total]
          add r3, r2
          st r3, [total]
          jmp loop
    done: ld r0, [total]
          out r0
          mov r4, #0x7fffffff
          add r4, #1
          trap bad
          udiv r4, #0
          halt
    bad:  mov r5, #msg+1
          ldb r6, [r5]
          outc r6
          halt
    msg: .text "hé\n"

Example output

    50
    Ã
    HALT
    r0=1 r1=13 r2=25 r3=50 r4=-2147483648 r5=5 r6=195 r7=4096
    flags=---V
