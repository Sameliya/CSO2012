// The candidate greeting and the plain packet layer are separate. An SSL session,
// if requested by the game, would need to be handled before calling this decoder.
export const GREETING_CANDIDATE = "~SERVERCONNECTED\r\n";

const headerSize = 4;
const maxPayload = 0xffff;
const marker = 0x55;

export interface PlainFrame {
  readonly sequence: number;
  readonly payload: Uint8Array;
}

export function encodePlainFrame({ sequence, payload }: PlainFrame): Uint8Array {
  if (!Number.isInteger(sequence) || sequence < 0 || sequence > 255) {
    throw new RangeError("Frame sequence must fit in a byte");
  }
  if (payload.length > maxPayload) throw new RangeError("Frame payload exceeds 65535 bytes");
  const result = new Uint8Array(headerSize + payload.length);
  result[0] = marker;
  result[1] = sequence;
  new DataView(result.buffer).setUint16(2, payload.length, true);
  result.set(payload, headerSize);
  return result;
}

/** One instance per direction. Keep only one uncompleted frame between reads. */
export class PlainFrameDecoder {
  private readonly header = new Uint8Array(headerSize);
  private headerUsed = 0;
  private payload = new Uint8Array(0);
  private payloadUsed = 0;
  private previous: number | undefined;
  private finished = false;

  push(chunk: Uint8Array, emit: (frame: PlainFrame) => void): void {
    if (this.finished) throw new Error("Frame stream closed");
    let offset = 0;
    while (offset < chunk.length) {
      if (this.headerUsed < headerSize) {
        const count = Math.min(headerSize - this.headerUsed, chunk.length - offset);
        this.header.set(chunk.subarray(offset, offset + count), this.headerUsed);
        offset += count;
        this.headerUsed += count;
        if (this.header[0] !== marker) this.fail("Unknown plain frame marker");
        if (this.headerUsed !== headerSize) return;
        const seq = this.header[1]!;
        if (this.previous !== undefined && seq !== ((this.previous + 1) & 255)) {
          this.fail("Non-contiguous frame sequence");
        }
        this.payload = new Uint8Array(new DataView(this.header.buffer).getUint16(2, true));
        this.payloadUsed = 0;
      }
      const count = Math.min(this.payload.length - this.payloadUsed, chunk.length - offset);
      this.payload.set(chunk.subarray(offset, offset + count), this.payloadUsed);
      offset += count;
      this.payloadUsed += count;
      if (this.payloadUsed !== this.payload.length) return;
      this.previous = this.header[1]!;
      this.headerUsed = 0;
      emit({ sequence: this.previous, payload: this.payload });
    }
  }

  finish(): void {
    if (this.headerUsed !== 0) this.fail("Truncated frame");
    this.finished = true;
  }

  private fail(message: string): never {
    this.finished = true;
    throw new Error(message);
  }
}
