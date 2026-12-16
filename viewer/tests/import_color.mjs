import assert from 'node:assert/strict';
import { fixture } from './fixtures.js';

function gaussianGlb(colorSpace) {
  const ext = 'KHR_gaussian_splatting';
  const attributes = {POSITION: 0, [`${ext}:ROTATION`]: 1, [`${ext}:SCALE`]: 2, [`${ext}:OPACITY`]: 3,
    [`${ext}:SH_DEGREE_0_COEF_0`]: 4};
  for (let i = 0; i < 3; i++) attributes[`${ext}:SH_DEGREE_1_COEF_${i}`] = 4;
  const columns = [[-1,0,0, 1,0,0], [0,0,0,1, 0,0,0,1], [.5,.5,.5, .5,.5,.5], [.8,.8], [0,0,0, 0,0,0]];
  const bufferViews = [], accessors = [], bin = [];
  for (const col of columns) {
    bufferViews.push({buffer: 0, byteOffset: bin.length * 4, byteLength: col.length * 4});
    accessors.push({bufferView: accessors.length, componentType: 5126, count: 2,
      type: col.length === 2 ? 'SCALAR' : `VEC${col.length / 2}`});
    bin.push(...col);
  }
  Object.assign(accessors[0], {min: [-1,0,0], max: [1,0,0]});
  const json = JSON.stringify({asset: {version: '2.0'}, extensionsUsed: [ext], scene: 0,
    scenes: [{nodes: [0]}], nodes: [{mesh: 0}], meshes: [{primitives: [{attributes, mode: 0,
      extensions: {[ext]: {kernel: 'ellipse', colorSpace, sortingMethod: 'cameraDistance', projection: 'perspective'}}}]}],
    buffers: [{byteLength: bin.length * 4}], bufferViews, accessors});
  const padded = Buffer.from(json.padEnd(Math.ceil(json.length / 4) * 4));
  const words = (...values) => Buffer.from(new Uint32Array(values).buffer);
  return Buffer.concat([words(0x46546c67, 2, 28 + padded.length + bin.length * 4, padded.length, 0x4e4f534a),
    padded, words(bin.length * 4, 0x004e4942), Buffer.from(new Float32Array(bin).buffer)]);
}

export async function checkImportColor(page, origin, linear = gaussianGlb('lin_rec709_display'),
  srgb = gaussianGlb('srgb_rec709_display')) {
  await page.goto(`${origin}/viewer/`);
  await page.waitForFunction(() => document.getElementById('status-text').textContent === 'Ready — drop a model');
  async function load(name, buffer) {
    await page.locator('#file-input').setInputFiles({name, mimeType: 'application/octet-stream', buffer});
    await page.waitForFunction(name => document.getElementById('st-file').textContent === name, name);
    return await page.evaluate(() => {
      const v = window.__viewer;
      return {checked: document.getElementById('linear').checked, linear: v.opts.isLinear,
        gamut: document.getElementById('gamut').value, gamutMatrix: Array.from(v.opts.gamut),
        degree: v.model.shDegree, rgb: v.snapshot().avg};
    });
  }
  const first = await load('linear.glb', linear);
  const gamut = page.locator('#gamut');
  const gamuts = await gamut.locator('option').evaluateAll(options => options.map(option => option.value));
  const proPhoto = gamuts.indexOf('ProPhotoRGB');
  assert.ok(proPhoto > 0);
  assert.deepEqual(gamuts.slice(proPhoto - 1, proPhoto + 2), ['AdobeRGB', 'ProPhotoRGB', 'DCI-P3']);
  await gamut.selectOption('ProPhotoRGB');
  const manualGamut = await page.evaluate(() => Array.from(window.__viewer.opts.gamut));
  assert.ok(Math.abs(manualGamut[0] - 2.03437) < 1e-5, 'ProPhoto RGB activates its Rec.709 matrix');
  const second = await load('srgb.glb', srgb);
  const toggle = page.locator('#linear + .track');
  const ply = Buffer.from(await fixture('plain.ply', 'default').arrayBuffer());
  for (const setting of [false, true]) {
    if (setting) {
      await toggle.click();
      await load('srgb-again.glb', srgb);
    }
    const untagged = await load(`manual-${setting}.ply`, ply);
    assert.deepEqual([untagged.checked, untagged.linear, untagged.gamut, untagged.gamutMatrix],
      [setting, setting, 'ProPhotoRGB', manualGamut], 'untagged import restores manual color controls');
  }
  await toggle.click();
  await page.evaluate(async () => {
    const {Renderer} = await import('/viewer/js/renderer.js');
    const upload = Renderer.prototype.setSplat;
    Renderer.prototype.setSplat = function() {
      Renderer.prototype.setSplat = upload;
      return 'oom-sh';
    };
  });
  const fallback = await load('reduced.glb', linear);
  assert.deepEqual([first, second, fallback].map(s => [s.checked, s.linear, s.degree]),
    [[true, true, 1], [false, false, 1], [true, true, 0]], 'checkbox, renderer option and SH degree on each import');
  for (const tagged of [first, second, fallback]) {
    assert.equal(tagged.gamut, 'Rec.709');
    assert.deepEqual(tagged.gamutMatrix, [1,0,0, 0,1,0, 0,0,1]);
  }
  assert.ok(first.rgb[0] > second.rgb[0], `Expected brighter linear rendering: ${first.rgb} vs ${second.rgb}`);
  return `linear ${first.rgb}; sRGB ${second.rgb}; reduced SH${fallback.degree} linear; Rec.709 tags and untagged manual settings`;
}
