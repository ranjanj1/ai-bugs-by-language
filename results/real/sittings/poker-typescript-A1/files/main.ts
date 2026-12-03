import * as fs from "node:fs";

// Hand kinds. A smaller index is a better hand.
const FIVE = 0;
const STRAIGHTFLUSH = 1;
const FOUR = 2;
const FULL = 3;
const FLUSH = 4;
const STRAIGHT = 5;
const THREE = 6;
const TWOPAIR = 7;
const PAIR = 8;
const HIGH = 9;

const KIND_NAME: string[] = [
  "FIVE",
  "STRAIGHTFLUSH",
  "FOUR",
  "FULL",
  "FLUSH",
  "STRAIGHT",
  "THREE",
  "TWOPAIR",
  "PAIR",
  "HIGH",
];

const ACE = 14;
const RANK_CHARS = "23456789TJQKA";
const SUIT_CHARS = "cdhs";

interface Card {
  rank: number; // 2..14, or 0 for a joker
  suit: number; // 0..3, or -1 for a joker
}

interface Value {
  kind: number;
  tuple: number[]; // the five printed ranks, compared lexicographically
}

// A rank-count shape: the distinct ranks of a hand and how many of each it uses.
interface Entry {
  tuple: number[];
  ranks: number[];
  counts: number[];
}

interface Player {
  name: string;
  chips: bigint;
  isIn: boolean;
  cards: Card[];
}

function cmpTuple(a: number[], b: number[]): number {
  for (let i = 0; i < a.length; i++) {
    if (a[i] !== b[i]) return a[i] - b[i];
  }
  return 0;
}

// Positive when a is the better hand.
function cmpVal(a: Value, b: Value): number {
  if (a.kind !== b.kind) return b.kind - a.kind;
  return cmpTuple(a.tuple, b.tuple);
}

function straightRanks(top: number): number[] {
  return top === 5 ? [5, 4, 3, 2, ACE] : [top, top - 1, top - 2, top - 3, top - 4];
}

// sorted: ascending, distinct ranks.
function isStraightSet(sorted: number[]): boolean {
  if (sorted[4] - sorted[0] === 4) return true;
  return (
    sorted[0] === 2 &&
    sorted[1] === 3 &&
    sorted[2] === 4 &&
    sorted[3] === 5 &&
    sorted[4] === ACE
  );
}

// All rank multisets of 5 cards, grouped by kind and sorted best first.
// A hand with a given rank multiset is achievable iff
// sum over ranks of max(0, count needed - real count) <= jokers.
// Straight shapes are excluded here; straights are handled separately.
const lists: Entry[][] = [];
for (let k = 0; k < 10; k++) lists.push([]);

function addShape(picked: number[]): void {
  const groups: number[][] = []; // [rank, count]
  for (const r of picked) {
    const g = groups.find((x) => x[0] === r);
    if (g) g[1] += 1;
    else groups.push([r, 1]);
  }
  groups.sort((a, b) => b[1] - a[1] || b[0] - a[0]);
  const sig = groups.map((g) => g[1]).join(",");
  let kind: number;
  switch (sig) {
    case "5":
      kind = FIVE;
      break;
    case "4,1":
      kind = FOUR;
      break;
    case "3,2":
      kind = FULL;
      break;
    case "3,1,1":
      kind = THREE;
      break;
    case "2,2,1":
      kind = TWOPAIR;
      break;
    case "2,1,1,1":
      kind = PAIR;
      break;
    case "1,1,1,1,1":
      if (isStraightSet(picked)) return;
      kind = HIGH;
      break;
    default:
      return;
  }
  const tuple: number[] = [];
  for (const g of groups) {
    for (let i = 0; i < g[1]; i++) tuple.push(g[0]);
  }
  lists[kind].push({
    tuple,
    ranks: groups.map((g) => g[0]),
    counts: groups.map((g) => g[1]),
  });
}

function buildShapes(depth: number, start: number, picked: number[]): void {
  if (depth === 5) {
    addShape(picked);
    return;
  }
  for (let r = start; r <= ACE; r++) {
    picked.push(r);
    buildShapes(depth + 1, r, picked);
    picked.pop();
  }
}

buildShapes(0, 2, []);
for (const list of lists) list.sort((a, b) => cmpTuple(b.tuple, a.tuple));

// Best rank-shape hand of the given kind, or null if none is achievable.
function bestGeneric(kind: number, jokers: number, cnt: number[]): number[] | null {
  for (const e of lists[kind]) {
    let need = 0;
    for (let i = 0; i < e.ranks.length; i++) {
      const short = e.counts[i] - cnt[e.ranks[i]];
      if (short > 0) {
        need += short;
        if (need > jokers) break;
      }
    }
    if (need <= jokers) return e.tuple;
  }
  return null;
}

// Top rank of the best straight flush, or 0 if none.
function bestStraightFlush(jokers: number, cntS: number[][]): number {
  let best = 0;
  for (let s = 0; s < 4; s++) {
    for (let top = ACE; top >= 5; top--) {
      if (top <= best) break;
      let missing = 0;
      for (const r of straightRanks(top)) {
        if (cntS[s][r] === 0) missing++;
      }
      if (missing <= jokers) {
        best = top;
        break;
      }
    }
  }
  return best;
}

// Top rank of the best straight, or 0 if none.
function bestStraight(jokers: number, cnt: number[]): number {
  for (let top = ACE; top >= 5; top--) {
    let missing = 0;
    for (const r of straightRanks(top)) {
      if (cnt[r] === 0) missing++;
    }
    if (missing <= jokers) return top;
  }
  return 0;
}

// Best flush tuple, or null. Jokers in a flush are aces (the best possible rank).
function bestFlush(jokers: number, suitRanks: number[][]): number[] | null {
  let best: number[] | null = null;
  for (let s = 0; s < 4; s++) {
    const rs = suitRanks[s].slice().sort((a, b) => b - a);
    const lo = Math.max(0, 5 - jokers);
    const hi = Math.min(rs.length, 5);
    for (let k = lo; k <= hi; k++) {
      const hand = rs.slice(0, k);
      for (let i = k; i < 5; i++) hand.push(ACE);
      hand.sort((a, b) => b - a);
      if (best === null || cmpTuple(hand, best) > 0) best = hand;
    }
  }
  return best;
}

// Best hand of a player from their 7 cards (jokers are rank 0).
function evaluate(cards: Card[]): Value {
  const cnt: number[] = new Array<number>(15).fill(0);
  const cntS: number[][] = [0, 1, 2, 3].map(() => new Array<number>(15).fill(0));
  const suitRanks: number[][] = [[], [], [], []];
  let jokers = 0;
  for (const c of cards) {
    if (c.rank === 0) {
      jokers++;
      continue;
    }
    cnt[c.rank]++;
    cntS[c.suit][c.rank]++;
    suitRanks[c.suit].push(c.rank);
  }

  let t = bestGeneric(FIVE, jokers, cnt);
  if (t) return { kind: FIVE, tuple: t };

  const sfTop = bestStraightFlush(jokers, cntS);
  if (sfTop > 0) return { kind: STRAIGHTFLUSH, tuple: straightRanks(sfTop) };

  t = bestGeneric(FOUR, jokers, cnt);
  if (t) return { kind: FOUR, tuple: t };

  t = bestGeneric(FULL, jokers, cnt);
  if (t) return { kind: FULL, tuple: t };

  const flush = bestFlush(jokers, suitRanks);
  if (flush) return { kind: FLUSH, tuple: flush };

  const stTop = bestStraight(jokers, cnt);
  if (stTop > 0) return { kind: STRAIGHT, tuple: straightRanks(stTop) };

  for (const kind of [THREE, TWOPAIR, PAIR, HIGH]) {
    t = bestGeneric(kind, jokers, cnt);
    if (t) return { kind, tuple: t };
  }
  // Unreachable: any 5 of the 7 cards is some achievable hand.
  throw new Error("no hand found");
}

function rankCard(tok: string): number {
  return RANK_CHARS.indexOf(tok.charAt(0)) + 2;
}

function parseCard(tok: string): Card {
  if (tok === "*") return { rank: 0, suit: -1 };
  return { rank: rankCard(tok), suit: SUIT_CHARS.indexOf(tok.charAt(1)) };
}

function minB(a: bigint, b: bigint): bigint {
  return a < b ? a : b;
}

function solveHand(lines: string[]): string[] {
  const board = lines[0].split(/\s+/).slice(1, 6).map(parseCard);
  const players: Player[] = [];
  for (let i = 1; i < lines.length; i++) {
    const tk = lines[i].split(/\s+/);
    const isIn = tk[2] === "IN";
    const cards: Card[] = isIn ? [...board, ...tk.slice(3, 5).map(parseCard)] : [];
    players.push({ name: tk[0], chips: BigInt(tk[1]), isIn, cards });
  }

  const inIdx: number[] = [];
  players.forEach((p, i) => {
    if (p.isIn) inIdx.push(i);
  });

  // Hands are only needed when two or more players are IN.
  const multi = inIdx.length >= 2;
  const values: Value[] = [];
  if (multi) {
    for (const i of inIdx) values[i] = evaluate(players[i].cards);
  }

  // Pots: one per distinct IN amount, in increasing order.
  const levels = [...new Set(inIdx.map((i) => players[i].chips))].sort((a, b) =>
    a < b ? -1 : a > b ? 1 : 0,
  );
  const pots: { amount: bigint; eligible: number[] }[] = [];
  let prev = 0n;
  for (const lvl of levels) {
    let amount = 0n;
    for (const p of players) {
      amount += minB(p.chips, lvl) - minB(p.chips, prev);
    }
    pots.push({ amount, eligible: inIdx.filter((i) => players[i].chips >= lvl) });
    prev = lvl;
  }
  // Chips of folded players above the largest IN amount go into the last pot.
  if (pots.length > 0) {
    const top = levels[levels.length - 1];
    const last = pots[pots.length - 1];
    for (const p of players) {
      if (p.chips > top) last.amount += p.chips - top;
    }
  }

  // Distribute each pot among its best eligible hands.
  const won: bigint[] = players.map(() => 0n);
  const potText: string[] = [];
  for (const pot of pots) {
    if (pot.amount === 0n) continue;
    let winners = pot.eligible;
    if (winners.length > 1) {
      const bestIdx = winners.reduce(
        (b, i) => (cmpVal(values[i], values[b]) > 0 ? i : b),
        winners[0],
      );
      winners = winners.filter((i) => cmpVal(values[i], values[bestIdx]) === 0);
    }
    const w = BigInt(winners.length);
    const share = pot.amount / w;
    const extra = Number(pot.amount % w);
    for (let k = 0; k < winners.length; k++) {
      won[winners[k]] += share + (k < extra ? 1n : 0n);
    }
    potText.push(` ${pot.amount}:${winners.map((i) => players[i].name).join("+")}`);
  }

  const out: string[] = [];
  for (const i of inIdx) {
    const p = players[i];
    if (!multi) {
      out.push(`${p.name} - - ${won[i]}`);
    } else {
      const v = values[i];
      const ranks = v.tuple.map((r) => RANK_CHARS[r - 2]).join("");
      out.push(`${p.name} ${KIND_NAME[v.kind]} ${ranks} ${won[i]}`);
    }
  }
  out.push("POTS" + potText.join(""));
  return out;
}

function main(): void {
  const text = fs.readFileSync(0, "utf8");
  const hands: string[][] = [];
  let cur: string[] = [];
  for (const raw of text.split(/\r?\n/)) {
    const line = raw.trim();
    if (line.length === 0) {
      if (cur.length > 0) {
        hands.push(cur);
        cur = [];
      }
    } else {
      cur.push(line);
    }
  }
  if (cur.length > 0) hands.push(cur);

  const out: string[] = [];
  hands.forEach((lines, h) => {
    if (h > 0) out.push("");
    for (const l of solveHand(lines)) out.push(l);
  });
  if (out.length > 0) process.stdout.write(out.join("\n") + "\n");
}

main();
