// Server economy rules. The 2012 client tables contain no prices or drop rates.
export const deagle = 4;
export const rules = {
  version: "local-1",
  reward: { base: 100, perKill: 5, win: 40, maxPaidKills: 40, xp: 60, xpPerKill: 3 },
  shop: [
    { item: deagle, cost: 50, days: 3 },
    { item: 15, cost: 100, days: 10 },
    { item: 21, cost: 100, days: 10 },
    { item: 14, cost: 250, days: 30 },
    { item: 12, cost: 500, days: null },
  ],
  decoder: 165, box: 166,
} as const;

// Resolved item IDs from DecoderA, grouped by the original item categories.
// The one unmapped product (10013) is deliberately excluded.
const bySlot = {
  primary: [
    220, 398, 441, 496, 203, 243, 282, 309, 346, 415,
    169, 170, 171, 202, 221, 233, 244, 279, 280, 283, 304, 337, 342,
    379, 380, 420, 434, 487, 495, 148, 213, 271, 354, 406, 435, 488,
  ],
  secondary: [172, 261, 341, 399, 416, 421, 440],
  knife: [248, 281, 405],
  class: [253, 254],
  cosmetic: [374],
};

export const prizes = Object.values(bySlot).flat();
export const starter = { class: 49, primary: 36, secondary: 6, knife: 161, throwable: 31 } as const;
export type SoloSecondary = typeof deagle | typeof starter.secondary;
export function isSoloSecondary(item: number): item is SoloSecondary {
  return item === starter.secondary || item === deagle;
}
export const equipment = new Map<number, string>([
  ...Object.entries(starter).map(([slot, id]): [number, string] => [id, slot]),
  [deagle, "secondary"], [15, "primary"], [21, "primary"], [14, "primary"], [12, "primary"],
]);
for (const [slot, ids] of Object.entries(bySlot)) {
  if (slot !== "cosmetic") for (const id of ids) equipment.set(id, slot);
}
