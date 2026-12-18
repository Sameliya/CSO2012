export function playerId(id: number) {
  if (!Number.isInteger(id) || id <= 0) throw new RangeError("Invalid player id");
  const result = Buffer.alloc(4);
  result.writeUInt32LE(id);
  return result;
}
