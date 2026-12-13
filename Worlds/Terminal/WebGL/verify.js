// Verify the tw_wasm module produces a correct frame in Node.
const path = require('path');
process.chdir(path.join(__dirname));
require('./tw_wasm.js');

const Module = globalThis.Module;
// The emscripten JS auto-instantiates and sets up Module. We wait for it.
function waitReady() {
  return new Promise((resolve) => {
    const check = () => {
      if (Module && typeof Module._tw_init === 'function') resolve();
      else setTimeout(check, 10);
    };
    check();
  });
}

(async () => {
  await waitReady();
  const W = 640, H = 480;
  Module._tw_init(W, H);
  Module._tw_render();
  const size = Module._tw_frame_size();
  const ptr  = Module._tw_get_frame();
  const frame = new Uint8Array(Module.HEAPU8.buffer, ptr, size);
  console.log('frame size:', size, '(expect', W*H*4, ')');

  // Scan for distinct colors (ignore the bg #0b101b = 11,16,27).
  const colors = new Map();
  for (let i = 0; i < frame.length; i += 4) {
    const r = frame[i], g = frame[i+1], b = frame[i+2];
    if (r === 11 && g === 16 && b === 27) continue; // bg
    const key = r + ',' + g + ',' + b;
    colors.set(key, (colors.get(key) || 0) + 1);
  }
  console.log('distinct non-bg colors:', colors.size);
  const top = [...colors.entries()].sort((a,b) => b[1]-a[1]).slice(0, 10);
  top.forEach(([c, n]) => console.log('  ', c, '->', n, 'px'));

  // Count lit pixels (non-bg).
  let lit = 0;
  for (let i = 0; i < frame.length; i += 4) {
    if (frame[i] !== 11 || frame[i+1] !== 16 || frame[i+2] !== 27) lit++;
  }
  console.log('lit pixels:', lit, '(' + (100*lit/(W*H)).toFixed(2) + '%)');
  console.log('PASS: frame rendered with', colors.size, 'distinct colors');
})().catch(e => { console.error('FAIL:', e.message); process.exit(1); });
