import assert from 'node:assert/strict';
import { mkdir, mkdtemp, rm, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

const label = 'Smith &amp; Jones';

async function cameraHeading(page, path) {
  const transforms = { camera_model: 'OPENCV', fl_x: 400, fl_y: 400, cx: 320, cy: 240, w: 640, h: 480,
    frames: [{ file_path: path, transform_matrix: [[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]] }] };
  await page.locator('#file-input').setInputFiles({name: 'transforms.json', mimeType: 'application/json',
    buffer: Buffer.from(JSON.stringify(transforms))});
  await page.waitForFunction(() => document.getElementById('status-text').textContent === 'Dataset loaded');
  const canvas = await page.locator('#glcanvas').boundingBox();
  await page.mouse.move(canvas.x + canvas.width / 2, canvas.y + canvas.height / 2);
  const tip = page.locator('#cam-tooltip');
  await tip.waitFor({state: 'visible'});
  const [heading, ...intrinsics] = (await tip.innerText()).split('\n');
  assert.deepEqual(intrinsics, ['Pinhole · 640×480', 'fx 400.0 fy 400.0', 'cx 320.0 cy 240.0', 'dist: none']);
  assert.equal(await tip.locator('b').textContent(), heading);
  await page.mouse.move(0, 0);
  await tip.waitFor({state: 'hidden'});
  return heading;
}

// EXIF APP1 segment: IFD0 Model + ExifIFDPointer, followed by the ISO sub-IFD.
function withExif(jpeg) {
  const name = Buffer.from(label + '\0');
  const tiff = Buffer.from([0x49,0x49,42,0,8,0,0,0, 2,0,
    0x10,1,2,0,name.length,0,0,0,56,0,0,0, 0x69,0x87,4,0,1,0,0,0,38,0,0,0, 0,0,0,0,
    1,0, 0x27,0x88,3,0,1,0,0,0,100,0,0,0, 0,0,0,0]);
  const exif = Buffer.concat([Buffer.from('Exif\0\0'), tiff, name]);
  return Buffer.concat([jpeg.subarray(0, 2), Buffer.from([255,225,0,exif.length + 2]), exif, jpeg.subarray(2)]);
}

export async function checkImportLabels(page, origin) {
  await page.goto(`${origin}/viewer/`);
  await page.waitForFunction(() => document.getElementById('status-text').textContent === 'Ready — drop a model');
  const camera = await cameraHeading(page, label);
  assert.equal(await cameraHeading(page, 'unnamed/'), 'camera 0');

  await page.goto(`${origin}/viewer/telemetry.html`);
  const jpeg = await page.evaluate(() => document.createElement('canvas').toDataURL('image/jpeg').split(',')[1]);
  const root = await mkdtemp(join(tmpdir(), 'spirula-labels-'));
  try {
    const folder = join(root, label), file = label + '.jpg';
    await mkdir(folder);
    await writeFile(join(folder, file), withExif(Buffer.from(jpeg, 'base64')));
    await page.locator('#dir-input').setInputFiles(folder);
    const legend = page.locator('#legend');
    await legend.waitFor({state: 'visible'});
    const [clip, metadata, rate] = (await legend.innerText()).split('\n');
    assert.equal(await legend.locator('b').textContent(), clip);
    assert.equal(rate, 'exposure 1 photos');
    assert.equal(await page.locator('.fname').textContent(), label);
    assert.equal(await page.locator('.swatch').isVisible(), true);
    assert.ok((await page.locator('#readout').innerText()).endsWith(file));
    await page.locator('#btn-privacy').click();
    assert.equal(await legend.locator('b').textContent(), 'Clip 1');
    assert.ok(!(await page.locator('#readout').innerText()).includes(file));
    await page.locator('#btn-clear').click();
    assert.equal(await legend.isVisible(), false);
    assert.deepEqual({camera, clip, metadata}, {camera: label, clip: label, metadata: `EXIF · ${label}`});
    return `PASS: camera and clip headings = ${label}; EXIF model = ${label}; fallback, formatting and visibility preserved`;
  } finally {
    await rm(root, {recursive: true, force: true});
  }
}
