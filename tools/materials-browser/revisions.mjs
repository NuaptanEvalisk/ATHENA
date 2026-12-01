import 'reflect-metadata';
import { PDFDocument } from '@peculiar/pdf-core';
import { readFile } from 'node:fs/promises';

export async function historicalEnds(path) {
  const bytes = await readFile(path);
  // The parser resolves absolute xref offsets against the backing ArrayBuffer.
  const data = bytes.byteLength === bytes.buffer.byteLength ? bytes : Uint8Array.from(bytes);
  const document = await PDFDocument.fromPDF(data);
  const ends = [];
  for (let update = document.update; update; update = update.previous)
    ends.push(update.view.byteLength);
  const history = [];
  let previous = 0;
  for (const end of ends.reverse()) {
    // Linearized PDFs have two xrefs in the original revision. The front
    // xref's EOF is inside the base version, not a separate document.
    if (end <= previous) continue;
    previous = end;
    history.push(end);
  }
  // The caller fingerprints the current file including any trailing bytes.
  history.pop();
  return history;
}
