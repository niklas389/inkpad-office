// Replaces FineNotes' src/model/compress.ts in the bundle: the same functions,
// done by the app in C++ (zlib) instead of by JavaScript (fflate).
interface Native {
  inflate(base64: string, maxBytes: number): string; // throws when it cannot
  deflate(text: string, level: number): string;
}
declare const native: Native;

export const MAX_INFLATED_BYTES = 64 * 1024 * 1024;
export const MAX_INFLATE_RATIO = 32;
export const SAVE_LEVEL = 1;

export function inflateLimit(base64Length: number): number {
  return Math.max(MAX_INFLATED_BYTES, Math.floor((base64Length * 3) / 4) * MAX_INFLATE_RATIO);
}

export function deflateToBase64(text: string, level?: 1): string {
  return native.deflate(text, level ?? 6);
}

export function deflateBytesToBase64(): string {
  throw new Error("not used in InkPad Notes");
}

export function inflateFromBase64(base64: string, maxBytes = inflateLimit(base64.length)): string {
  return native.inflate(base64, maxBytes);
}
