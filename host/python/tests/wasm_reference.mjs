// Runs vl53l9.wasm directly in Node, the way application/src/processing/lidar.ts calls it,
// and writes xyzc | status | reflectance as raw little-endian bytes.
//   node wasm_reference.mjs <wasm> <calibration.bin> <frame.bin> <out.bin> [temporal]
import { readFileSync, writeFileSync } from 'node:fs';

const [wasmPath, calPath, framePath, outPath, temporal = '0'] = process.argv.slice(2);
const ZONES = 54 * 42;
const { instance } = await WebAssembly.instantiate(readFileSync(wasmPath), {});
const e = instance.exports;
e._initialize?.();
const cal = readFileSync(calPath);
const raw = readFileSync(framePath);
const pCal = e.l9_alloc(cal.length), pRaw = e.l9_alloc(raw.length);
const pXyzc = e.l9_alloc(ZONES * 16), pStatus = e.l9_alloc(ZONES * 4), pRefl = e.l9_alloc(ZONES * 4);
new Uint8Array(e.memory.buffer, pCal, cal.length).set(cal);
const handle = e.l9_create(pCal, cal.length, Number(temporal));
if (!handle) throw new Error('l9_create failed');
new Uint8Array(e.memory.buffer, pRaw, raw.length).set(raw);
const rc = e.l9_process(handle, pRaw, raw.length, pXyzc, pStatus, pRefl);
if (rc !== 0) throw new Error(`l9_process failed (${rc})`);
const mem = new Uint8Array(e.memory.buffer);
writeFileSync(outPath, Buffer.concat([
  mem.slice(pXyzc, pXyzc + ZONES * 16), mem.slice(pStatus, pStatus + ZONES * 4), mem.slice(pRefl, pRefl + ZONES * 4),
]));
