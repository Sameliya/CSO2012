import type { MatchResult } from "./rooms.ts";

// Ordinary match result, 41 06 00. Unknown team and bonus counters are not
// inferred from kills, the player count, or wallet balances.
export function encodeResult({ modeId, rows }: MatchResult) {
  const zombie = modeId === 24;
  if ((!zombie && modeId !== 3) || !rows.length || rows.length > (zombie ? 16 : 32)) {
    throw new RangeError("Invalid result roster");
  }
  const size = zombie ? 59 : 60;
  const data = Buffer.alloc(8 + size * rows.length);
  data.set([0x41, 6, 0, 0, 0, 0, rows.length, modeId]);
  const seen = new Set<number>();
  for (const [index, row] of rows.entries()) {
    const { characterId, kills, deaths, won, points, experience } = row;
    if (!Number.isInteger(characterId) || characterId <= 0 || characterId > 0x7fffffff ||
      seen.has(characterId) || typeof won !== "boolean" ||
      ![kills, deaths, points, experience].every(n => Number.isInteger(n) && n >= 0 && n <= 0xffff)) {
      throw new RangeError("Invalid result entry");
    }
    seen.add(characterId);
    const at = 8 + index * size;
    data.writeUInt32LE(characterId, at);
    data[at + 4] = 1; // local team display convention
    data.writeInt16LE(Math.min(kills, 32767), at + 5);
    data.writeInt16LE(Math.min(deaths, 32767), at + 7);
    data[at + 9] = Number(won);
    data[at + 10] = Number(!won);
    data.writeUInt16LE(experience, at + 11);
    data.writeUInt16LE(points, at + 15);
  }
  return data;
}
