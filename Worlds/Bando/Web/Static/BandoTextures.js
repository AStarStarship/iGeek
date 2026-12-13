/* Deterministic, local canvas PBR texture arrays. No image/CDN requests. */
import {Clamp, SeededRandom} from './BandoMath.js';

export const Material = Object.freeze({
  Concrete: 0, Rust: 1, Hazard: 2, Asphalt: 3, Bark: 4, Foliage: 5,
  Carbon: 6, Metal: 7, Container: 8, Lamp: 9, Rock: 10,
});
const Names = ['Concrete', 'Rust', 'Hazard', 'Asphalt', 'Bark', 'Foliage',
  'Carbon', 'Metal', 'Container', 'Lamp', 'Rock'];
const Size = 256;

function CanvasFromBytes(bytes) {
  const canvas = document.createElement('canvas');
  canvas.width = canvas.height = Size;
  const ctx = canvas.getContext('2d', {alpha: false});
  const image = ctx.createImageData(Size, Size);
  image.data.set(bytes);
  ctx.putImageData(image, 0, 0);
  return canvas;
}
function SmoothField(random, n = 16) {
  const values = Float32Array.from({length: n * n}, () => random());
  return (x, y) => {
    const fx = (x / Size) * n, fy = (y / Size) * n;
    const ix = Math.floor(fx), iy = Math.floor(fy);
    const tx = fx - ix, ty = fy - iy;
    const at = (a, b) => values[((b + n) % n) * n + ((a + n) % n)];
    const a = at(ix, iy) * (1 - tx) + at(ix + 1, iy) * tx;
    const b = at(ix, iy + 1) * (1 - tx) + at(ix + 1, iy + 1) * tx;
    return a * (1 - ty) + b * ty;
  };
}
function GenerateMaterial(material, seed) {
  const random = SeededRandom(seed);
  const field = SmoothField(random);
  const fine = SmoothField(random, 64);
  const albedo = new Uint8Array(Size * Size * 4);
  const rough = new Uint8Array(Size * Size * 4);
  const normal = new Uint8Array(Size * Size * 4);
  const height = new Float32Array(Size * Size);
  for (let y = 0; y < Size; y++) {
    for (let x = 0; x < Size; x++) {
      const i = y * Size + x, p = i * 4;
      const n = field(x, y), f = fine(x, y), grain = random();
      let rgb = [0.65, 0.65, 0.65], h = n * 0.35 + f * 0.2, r = 0.8;
      if (material === Material.Concrete) {
        const stain = Math.max(0, Math.sin(x * 0.035 + n * 5) * 0.12 + n - 0.65);
        const crack = Math.abs(Math.sin(x * 0.052 + Math.sin(y * 0.027) * 2.3)) < 0.018;
        const v = 0.69 + f * 0.20 - stain * 0.42 - (crack ? 0.24 : 0);
        rgb = [v * 1.02, v, v * 0.95]; h += crack ? -0.55 : grain * 0.09; r = 0.91;
      } else if (material === Material.Rust) {
        const rust = Clamp((n - 0.37) * 2.3, 0, 1);
        const ridge = 0.5 + 0.5 * Math.sin(x * Math.PI / 8);
        rgb = [0.25 + rust * 0.38, 0.29 - rust * 0.16, 0.30 - rust * 0.20];
        h = ridge * 0.33 + rust * f * 0.42; r = 0.46 + rust * 0.47;
      } else if (material === Material.Hazard) {
        const yellow = ((x + y) % 72) < 36;
        const chip = n > 0.70 || (grain > 0.985);
        rgb = chip ? [0.28, 0.20, 0.12] : (yellow ? [0.95, 0.68, 0.08] : [0.10, 0.12, 0.13]);
        h = chip ? -0.2 : 0.06; r = chip ? 0.9 : 0.62;
      } else if (material === Material.Asphalt) {
        const v = 0.25 + grain * 0.18 + n * 0.09;
        rgb = [v * 0.92, v * 0.98, v]; h = grain * 0.36 + f * 0.16; r = 0.96;
      } else if (material === Material.Bark) {
        const groove = 0.5 + 0.5 * Math.sin(x * 0.30 + n * 9);
        const moss = n > 0.63 && Math.sin(y * 0.022) > -0.2;
        rgb = moss ? [0.23, 0.34 + f * 0.1, 0.18] : [0.34 + groove * 0.16, 0.25 + groove * 0.09, 0.16];
        h = groove * 0.48 + f * 0.12; r = 0.94;
      } else if (material === Material.Foliage) {
        const v = 0.58 + n * 0.34 + grain * 0.08;
        rgb = [v * 0.78, v, v * 0.67]; h = f * 0.32; r = 0.88;
      } else if (material === Material.Carbon) {
        const weave = ((Math.floor(x / 6) + Math.floor(y / 6)) % 2) === 0;
        const thread = (weave ? Math.sin(y * Math.PI / 3) : Math.sin(x * Math.PI / 3)) * 0.035;
        const v = 0.25 + (weave ? 0.11 : 0.02) + thread;
        rgb = [v * 0.91, v * 0.98, v * 1.05]; h = weave ? 0.20 : 0.02; r = 0.31;
      } else if (material === Material.Metal) {
        const v = 0.58 + Math.sin(y * 1.7) * 0.035 + grain * 0.06;
        rgb = [v * 0.92, v * 0.97, v]; h = grain * 0.06; r = 0.28 + f * 0.1;
      } else if (material === Material.Container) {
        const ridge = 0.5 + 0.5 * Math.sin(x * Math.PI / 10);
        const rust = n > 0.70;
        rgb = rust ? [0.42, 0.22, 0.10] : [0.52 + ridge * 0.16, 0.56 + ridge * 0.13, 0.57 + ridge * 0.12];
        h = ridge * 0.55; r = rust ? 0.86 : 0.52;
      } else if (material === Material.Lamp) {
        rgb = [0.92, 0.96, 1.0]; h = 0; r = 0.24;
      } else if (material === Material.Rock) {
        const v = 0.46 + n * 0.27 + f * 0.08;
        rgb = [v * 0.91, v * 0.96, v]; h = n * 0.65 + grain * 0.16; r = 0.93;
      }
      height[i] = h;
      albedo[p] = Clamp(rgb[0] * 255, 0, 255);
      albedo[p + 1] = Clamp(rgb[1] * 255, 0, 255);
      albedo[p + 2] = Clamp(rgb[2] * 255, 0, 255);
      albedo[p + 3] = 255;
      const rv = Clamp(r * 255, 0, 255);
      rough[p] = rough[p + 1] = rough[p + 2] = rv; rough[p + 3] = 255;
    }
  }
  for (let y = 0; y < Size; y++) {
    for (let x = 0; x < Size; x++) {
      const at = (a, b) => height[((b + Size) % Size) * Size + ((a + Size) % Size)];
      const dx = (at(x + 1, y) - at(x - 1, y)) * 2.4;
      const dy = (at(x, y + 1) - at(x, y - 1)) * 2.4;
      const inv = 1 / Math.hypot(dx, dy, 1);
      const p = (y * Size + x) * 4;
      normal[p] = (-dx * inv * 0.5 + 0.5) * 255;
      normal[p + 1] = (-dy * inv * 0.5 + 0.5) * 255;
      normal[p + 2] = (inv * 0.5 + 0.5) * 255;
      normal[p + 3] = 255;
    }
  }
  return {albedo: CanvasFromBytes(albedo), rough: CanvasFromBytes(rough),
    normal: CanvasFromBytes(normal)};
}
function UploadArray(gl, canvases, unit) {
  const texture = gl.createTexture();
  gl.activeTexture(gl.TEXTURE0 + unit);
  gl.bindTexture(gl.TEXTURE_2D_ARRAY, texture);
  gl.texImage3D(gl.TEXTURE_2D_ARRAY, 0, gl.RGBA8, Size, Size, canvases.length, 0,
    gl.RGBA, gl.UNSIGNED_BYTE, null);
  canvases.forEach((canvas, layer) => {
    gl.texSubImage3D(gl.TEXTURE_2D_ARRAY, 0, 0, 0, layer, Size, Size, 1,
      gl.RGBA, gl.UNSIGNED_BYTE, canvas);
  });
  gl.texParameteri(gl.TEXTURE_2D_ARRAY, gl.TEXTURE_MIN_FILTER, gl.LINEAR_MIPMAP_LINEAR);
  gl.texParameteri(gl.TEXTURE_2D_ARRAY, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
  gl.texParameteri(gl.TEXTURE_2D_ARRAY, gl.TEXTURE_WRAP_S, gl.REPEAT);
  gl.texParameteri(gl.TEXTURE_2D_ARRAY, gl.TEXTURE_WRAP_T, gl.REPEAT);
  gl.generateMipmap(gl.TEXTURE_2D_ARRAY);
  const aniso = gl.getExtension('EXT_texture_filter_anisotropic');
  if (aniso) {
    const max = Math.min(8, gl.getParameter(aniso.MAX_TEXTURE_MAX_ANISOTROPY_EXT));
    gl.texParameterf(gl.TEXTURE_2D_ARRAY, aniso.TEXTURE_MAX_ANISOTROPY_EXT, max);
  }
  return texture;
}
export function CreatePbrTextures(gl) {
  const generated = Names.map((_, i) => GenerateMaterial(i, 7301 + i * 971));
  return {
    albedo: UploadArray(gl, generated.map(x => x.albedo), 0),
    roughness: UploadArray(gl, generated.map(x => x.rough), 1),
    normal: UploadArray(gl, generated.map(x => x.normal), 2),
    layers: Names.length,
    size: Size,
  };
}
