import { rules } from "../master-server/src/rules.ts";

type ShopOffer = Readonly<{ item: number; offer: number; days: number | null; price: number }>;

function validate(offers: readonly ShopOffer[]) {
  if (!Array.isArray(offers) || offers.length !== 5 || offers.length !== rules.shop.length)
    throw new Error("Invalid local shop size");
  const seen = new Set<number>();
  for (const [index, product] of rules.shop.entries()) {
    const row = offers[index];
    // Shop2012 starts at 100000 or higher. Only the purchased row receives
    // a fresh ID, so identifiers need not remain in ascending order.
    if (!row || row.item !== product.item || row.price !== product.cost || row.days !== product.days ||
        !Number.isInteger(row.offer) || row.offer < 100000 || row.offer > 0xffffffff || seen.has(row.offer))
      throw new Error("Invalid local shop offer");
    seen.add(row.offer);
  }
}

// The local 48 00 payload has exactly one personal-points quote per product.
// It is not a decoder for arbitrary shop catalogues or transport headers.
export function decodeShopList(bytes: Uint8Array): readonly ShopOffer[] {
  const stride = 28;
  if (!(bytes instanceof Uint8Array) || bytes.byteLength !== 3 + 5 * stride ||
      bytes[0] !== 0x48 || bytes[1] !== 0 || bytes[2] !== 5)
    throw new Error("Invalid local shop packet");
  const data = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const offers: ShopOffer[] = [];
  for (let at = 3; at < bytes.length; at += stride) {
    if (bytes[at + 4] !== 1 || bytes[at + 5] !== 1 ||
        bytes[at + 12] !== 0 || data.getUint16(at + 13, true) !== 0 ||
        data.getUint32(at + 19, true) !== 0 || data.getUint32(at + 23, true) !== 0 || bytes[at + 27] !== 0)
      throw new Error("Unexpected local shop option");
    const days = data.getInt16(at + 10, true);
    offers.push(Object.freeze({
      item: data.getUint32(at, true), offer: data.getUint32(at + 6, true),
      days: days === -1 ? null : days, price: data.getUint32(at + 15, true),
    }));
  }
  validate(offers);
  return Object.freeze(offers);
}

// The caller supplies the latest list from the same authenticated peer.
// Shop2012 resolves its private operation and price on that connection.
export function shopRequest(offers: ReturnType<typeof decodeShopList>, item: number, offer: number): Buffer {
  validate(offers);
  if (!offers.some(row => row.item === item && row.offer === offer))
    throw new Error("Unknown local shop selection");
  const request = Buffer.of(0x48, 1, 0, 0, 0, 0);
  request.writeUInt32LE(offer, 2);
  return request;
}
