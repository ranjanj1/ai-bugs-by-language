import * as fs from "node:fs";

const RANK_CHARS = "23456789TJQKA";
const SUIT_CHARS = "cdhs";
const KIND_NAMES = [
  "HIGH",
  "PAIR",
  "TWOPAIR",
  "THREE",
  "STRAIGHT",
  "FLUSH",
  "FULL",
  "FOUR",
  "STRAIGHTFLUSH",
  "FIVE",
];
const ACE = 12;
const KIND_HIGH = 0;
const KIND_PAIR = 1;
const KIND_TWOPAIR = 2;
const KIND_THREE = 3;
const KIND_STRAIGHT = 4;
const KIND_FLUSH = 5;
const KIND_FULL = 6;
const KIND_FOUR = 7;
const KIND_SF = 8;
const KIND_FIVE = 9;

// A hand value: kind (higher is better) and the five ranks in comparison order.
// Rank indices: 0 = '2' ... 12 = 'A'.
interface Value {
  kind: number;
  key: number[];
}

interface Card {
  joker: boolean;
  rank: number;
  suit: number;
}

interface Player {
  name: string;
  chips: bigint;
  playing: boolean;
  hole: Card[];
}

// A 5-card rank multiset (ignoring suits), with its rank-based value.
interface Entry {
  value: Value;
  distinct: number[]; // distinct ranks, ordered by (count desc, rank desc)
  mult: number[]; // multiplicity of each distinct rank
}

function cmpValue(a: Value, b: Value): number {
  if (a.kind !== b.kind) return a.kind - b.kind;
  for (let i = 0; i < 5; i++) {
    if (a.key[i] !== b.key[i]) return a.key[i] - b.key[i];
  }
  return 0;
}

function cmpBig(a: bigint, b: bigint): number {
  return a < b ? -1 : a > b ? 1 : 0;
}

function minBig(a: bigint, b: bigint): bigint {
  return a < b ? a : b;
}

// Straights are identified by their high rank index; the wheel (A-2-3-4-5) has high 3 (the '5').
const STRAIGHT_HIGHS: number[] = [3, 4, 5, 6, 7, 8, 9, 10, 11, 12];

function windowRanks(high: number): number[] {
  if (high === 3) return [0, 1, 2, 3, ACE];
  return [high - 4, high - 3, high - 2, high - 1, high];
}

// Ranks in output order (high to low; the wheel as 5432A).
function windowKey(high: number): number[] {
  if (high === 3) return [3, 2, 1, 0, ACE];
  return [high, high - 1, high - 2, high - 3, high - 4];
}

// ranksAsc: five distinct rank indices in ascending order.
// Returns the high index if they form a straight, otherwise -1.
function straightHigh(ranksAsc: number[]): number {
  if (ranksAsc.length !== 5) return -1;
  if (ranksAsc[4] - ranksAsc[0] === 4) return ranksAsc[4];
  if (
    ranksAsc[0] === 0 &&
    ranksAsc[1] === 1 &&
    ranksAsc[2] === 2 &&
    ranksAsc[3] === 3 &&
    ranksAsc[4] === ACE
  ) {
    return 3;
  }
  return -1;
}

// All 5-card rank multisets (6188 of them), with their rank-only value, best first.
function buildEntries(): Entry[] {
  const list: Entry[] = [];
  for (let a = 0; a < 13; a++)
    for (let b = a; b < 13; b++)
      for (let c = b; c < 13; c++)
        for (let d = c; d < 13; d++)
          for (let e = d; e < 13; e++) {
            const cnt = new Array<number>(13).fill(0);
            for (const r of [a, b, c, d, e]) cnt[r]++;
            const distinctAsc: number[] = [];
            for (let r = 0; r < 13; r++) if (cnt[r] > 0) distinctAsc.push(r);
            const groups = [...distinctAsc].sort(
              (x, y) => cnt[y] - cnt[x] || y - x,
            );
            const mult = groups.map((r) => cnt[r]);
            const g = groups;
            let value: Value;
            if (mult[0] === 5) {
              value = { kind: KIND_FIVE, key: [g[0], g[0], g[0], g[0], g[0]] };
            } else if (mult[0] === 4) {
              value = { kind: KIND_FOUR, key: [g[0], g[0], g[0], g[0], g[1]] };
            } else if (mult[0] === 3 && mult[1] === 2) {
              value = { kind: KIND_FULL, key: [g[0], g[0], g[0], g[1], g[1]] };
            } else if (mult.length === 5 && straightHigh(distinctAsc) >= 0) {
              value = {
                kind: KIND_STRAIGHT,
                key: windowKey(straightHigh(distinctAsc)),
              };
            } else if (mult[0] === 3) {
              value = { kind: KIND_THREE, key: [g[0], g[0], g[0], g[1], g[2]] };
            } else if (mult[0] === 2 && mult[1] === 2) {
              value = { kind: KIND_TWOPAIR, key: [g[0], g[0], g[1], g[1], g[2]] };
            } else if (mult[0] === 2) {
              value = { kind: KIND_PAIR, key: [g[0], g[0], g[1], g[2], g[3]] };
            } else {
              value = { kind: KIND_HIGH, key: [g[0], g[1], g[2], g[3], g[4]] };
            }
            list.push({ value, distinct: groups, mult });
          }
  list.sort((x, y) => cmpValue(y.value, x.value));
  return list;
}

// Best hand of one player.
// fixed: the non-joker cards among the player's 7 cards; jokers: how many jokers they have.
//
// A joker can be any card, so a 5-card hand is realizable iff it can be matched to the fixed
// cards (same rank, or same rank and suit where suit matters) with at most `jokers` unmatched positions.
// For rank-only kinds the matching count is sum over ranks of min(multiplicity, fixed count of that rank).
// For flushes and straight flushes the matching is per suit.
function evaluateHand(
  fixed: Array<[number, number]>,
  jokers: number,
  entries: Entry[],
): Value {
  const need = 5 - jokers;
  const cnt = new Array<number>(13).fill(0);
  const g: number[][] = [];
  for (let r = 0; r < 13; r++) g.push([0, 0, 0, 0]);
  for (const [r, s] of fixed) {
    cnt[r]++;
    g[r][s]++;
  }

  // Rank-only kinds: first feasible entry in best-first order.
  let result: Value | null = null;
  for (const entry of entries) {
    let m = 0;
    for (let i = 0; i < entry.distinct.length; i++) {
      m += Math.min(entry.mult[i], cnt[entry.distinct[i]]);
    }
    if (m >= need) {
      result = entry.value;
      break;
    }
  }
  if (result === null) throw new Error("no feasible hand");
  if (result.kind === KIND_FIVE) return result;

  // Straight flushes: a window of five ranks all in one suit.
  for (let s = 0; s < 4; s++) {
    for (const high of STRAIGHT_HIGHS) {
      let m = 0;
      for (const r of windowRanks(high)) if (g[r][s] > 0) m++;
      if (m >= need) {
        const cand: Value = { kind: KIND_SF, key: windowKey(high) };
        if (cmpValue(cand, result) > 0) result = cand;
      }
    }
  }

  // Flushes: the best is the top (5 - jokers) fixed cards of one suit plus the jokers as aces.
  // Here jokers <= 4 (otherwise FIVE was found above), so need >= 1.
  for (let s = 0; s < 4; s++) {
    const ranks: number[] = [];
    for (let r = 0; r < 13; r++) for (let k = 0; k < g[r][s]; k++) ranks.push(r);
    if (ranks.length < need) continue;
    ranks.sort((x, y) => y - x);
    const key: number[] = [];
    for (let k = 0; k < jokers; k++) key.push(ACE);
    for (let k = 0; k < need; k++) key.push(ranks[k]);
    key.sort((x, y) => y - x);
    const cand: Value = { kind: KIND_FLUSH, key };
    if (cmpValue(cand, result) > 0) result = cand;
  }

  return result;
}

function parseCard(tok: string): Card {
  if (tok === "*") return { joker: true, rank: 0, suit: 0 };
  return {
    joker: false,
    rank: RANK_CHARS.indexOf(tok[0]),
    suit: SUIT_CHARS.indexOf(tok[1]),
  };
}

function processHand(lines: string[], entries: Entry[]): string {
  const boardToks = lines[0].split(/\s+/);
  const board = boardToks.slice(1, 6).map(parseCard);

  const players: Player[] = [];
  for (let i = 1; i < lines.length; i++) {
    const t = lines[i].split(/\s+/);
    const playing = t[2] === "IN";
    players.push({
      name: t[0],
      chips: BigInt(t[1]),
      playing,
      hole: playing ? t.slice(3, 5).map(parseCard) : [],
    });
  }

  const inIdx: number[] = [];
  players.forEach((p, i) => {
    if (p.playing) inIdx.push(i);
  });

  // Hand values, only needed when there is more than one IN player.
  const values: Array<Value | null> = players.map(() => null);
  if (inIdx.length >= 2) {
    for (const i of inIdx) {
      const all = [...board, ...players[i].hole];
      let jokers = 0;
      const fixed: Array<[number, number]> = [];
      for (const c of all) {
        if (c.joker) jokers++;
        else fixed.push([c.rank, c.suit]);
      }
      values[i] = evaluateHand(fixed, jokers, entries);
    }
  }

  // Pots: one per distinct IN amount. The last pot also takes folded chips above the top amount.
  const levels = [...new Set(inIdx.map((i) => players[i].chips))].sort(cmpBig);
  const won: bigint[] = players.map(() => 0n);
  const potParts: string[] = [];
  let prev = 0n;
  for (let li = 0; li < levels.length; li++) {
    const level = levels[li];
    const last = li === levels.length - 1;
    let amount = 0n;
    for (const p of players) {
      const c = p.chips;
      amount += last
        ? c - minBig(c, prev)
        : minBig(c, level) - minBig(c, prev);
    }
    if (amount > 0n) {
      const elig = inIdx.filter((i) => players[i].chips >= level);
      let winners: number[] = elig;
      if (elig.length > 1) {
        winners = [];
        let best: Value | null = null;
        for (const i of elig) {
          const v = values[i] as Value;
          if (best === null || cmpValue(v, best) > 0) {
            best = v;
            winners = [i];
          } else if (cmpValue(v, best) === 0) {
            winners.push(i);
          }
        }
      }
      const n = BigInt(winners.length);
      const share = amount / n;
      const rem = amount % n;
      winners.forEach((w, k) => {
        won[w] += share + (BigInt(k) < rem ? 1n : 0n);
      });
      const names = winners.map((w) => players[w].name).join("+");
      potParts.push(`${amount}:${names}`);
    }
    prev = level;
  }

  const out: string[] = [];
  if (inIdx.length === 1) {
    const i = inIdx[0];
    out.push(`${players[i].name} - - ${won[i]}`);
  } else {
    for (const i of inIdx) {
      const v = values[i] as Value;
      const ranks = v.key.map((k) => RANK_CHARS[k]).join("");
      out.push(`${players[i].name} ${KIND_NAMES[v.kind]} ${ranks} ${won[i]}`);
    }
  }
  out.push(potParts.length > 0 ? `POTS ${potParts.join(" ")}` : "POTS");
  return out.join("\n");
}

function main(): void {
  const entries = buildEntries();
  const input = fs.readFileSync(0, "utf8");

  const hands: string[][] = [];
  let cur: string[] = [];
  for (const raw of input.split("\n")) {
    const line = raw.trim();
    if (line === "") {
      if (cur.length > 0) {
        hands.push(cur);
        cur = [];
      }
    } else {
      cur.push(line);
    }
  }
  if (cur.length > 0) hands.push(cur);

  const outputs = hands.map((h) => processHand(h, entries));
  process.stdout.write(outputs.length > 0 ? outputs.join("\n\n") + "\n" : "");
}

main();
