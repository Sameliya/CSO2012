import { equipment, starter } from "./rules.ts";

export const weaponSlots = ["primary", "secondary", "knife", "throwable"] as const;
type Slot = typeof weaponSlots[number] | "class";
export type InventoryItem = { itemId: number; quantity: number; expiresAt: string | null; slot: string | null };
export type Selection = { group: number; slot: string; itemId: number };
export type Loadout = { character: number; active: number; groups: number[][] };

// Resolve all three presets from the same wallet/inventory snapshot.
// A rental can expire without erasing the choice to restore on renewal.
export function resolveLoadout(items: InventoryItem[], active: number, choices: Selection[]): Loadout {
  const owned = new Map(items.map(i => [i.itemId, i]));
  const get = (group: number, slot: Slot) => {
    const preferred = choices.find(c => c.group === group && c.slot === slot)?.itemId;
    const fallback = owned.get(starter[slot]);
    const selected = preferred && equipment.get(preferred) === slot ? owned.get(preferred) : undefined;
    const item = selected ?? (fallback?.expiresAt === null ? fallback : undefined);
    if (item && (slot === "class" || group === active)) item.slot = slot;
    return item?.itemId ?? 0;
  };
  return {
    character: get(0, "class"), active,
    groups: [0, 1, 2].map(group => weaponSlots.map(slot => get(group, slot))),
  };
}
