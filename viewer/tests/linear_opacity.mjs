import assert from 'node:assert/strict';

export async function checkLinearOpacity(page, origin) {
  await page.goto(`${origin}/viewer/tests/fixtures.js`);
  const result = await page.evaluate(async () => {
    const factory = (await import('/viewer/js/ssv_wasm.js')).default;
    const mod = await factory({locateFile: name => `/viewer/js/${name}`});
    const call = (name, args = []) => mod.ccall(name, 'number', args.map(() => 'number'), args);
    const bytes = text => new TextEncoder().encode(text);
    const put = data => {
      const ptr = call('ssv_alloc', [data.length]) >>> 0;
      mod.HEAPU8.set(data, ptr);
      return ptr;
    };
    const props = ['x', 'y', 'z', 'scale_0', 'rot_0', 'opacity', 'opacity_linear'];
    const header = format => `ply\nformat ${format} 1.0\nelement vertex 1\n` +
      props.map(p => `property float ${p}\n`).join('') + 'end_header\n';
    const value = () => mod.HEAPF32[(call('ssv_splat_posop') >>> 0) / 4 + 3];
    const ascii = bytes(header('ascii') + '0 0 0 0 1 -4 0.25\n');
    let ptr = put(ascii);
    const asciiKind = call('ssv_parse', [ptr, ascii.length, 0]);
    const asciiAlpha = value();
    call('ssv_free', [ptr]);
    const hdr = bytes(header('binary_little_endian'));
    const row = new Uint8Array(new Float32Array([0, 0, 0, 0, 1, -4, 1.4]).buffer);
    const all = new Uint8Array(hdr.length + row.length);
    all.set(hdr); all.set(row, hdr.length);
    ptr = put(all);
    const binaryKind = call('ssv_parse', [ptr, all.length, 0]);
    const binaryAlpha = value();
    call('ssv_free', [ptr]);
    ptr = put(hdr);
    const streamKind = call('ssv_stream_begin', [ptr, hdr.length]);
    call('ssv_free', [ptr]);
    ptr = put(row);
    const streamChunk = call('ssv_stream_chunk', [ptr, row.length]);
    call('ssv_free', [ptr]);
    const streamEnd = call('ssv_stream_end');
    return {asciiKind, asciiAlpha, binaryKind, binaryAlpha, streamKind, streamChunk, streamEnd, streamAlpha: value()};
  });
  assert.deepEqual(result, {asciiKind: 1, asciiAlpha: 0.25, binaryKind: 1, binaryAlpha: 1,
    streamKind: 1, streamChunk: 0, streamEnd: 1, streamAlpha: 1});
  return 'PASS: linear opacity in ASCII, binary and streamed PLY';
}
