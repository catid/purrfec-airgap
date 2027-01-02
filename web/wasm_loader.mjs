// SPDX-License-Identifier: BSD-3-Clause
// () -> void: i32.const 0, i8x16.splat, [repeat + i8x16.relaxed_swizzle], drop.
function simdProbe(relaxed) {
  const vector = [0x41, 0, 0xfd, 0x0f];
  const body = [0, ...vector];
  if (relaxed) body.push(...vector, 0xfd, 0x80, 0x02);
  body.push(0x1a, 0x0b);
  return new Uint8Array([
    0, 97, 115, 109, 1, 0, 0, 0,
    1, 4, 1, 0x60, 0, 0, 3, 2, 1, 0,
    10, body.length + 2, 1, body.length, ...body,
  ]);
}

export async function loadBrowserDecoder(assetUrl, loadWasm, { relaxed = false } = {}) {
  const wasm = globalThis.WebAssembly;
  if (!wasm?.instantiate) throw new Error("Enable WebAssembly or update your browser.");
  const variants = ["scalar"];
  const valid = bytes => {
    try { return wasm.validate(bytes); } catch { return false; }
  };
  if (valid(simdProbe(false))) {
    variants.unshift("simd128");
    // Optional deployment artifact. The two standard builds never require relaxed SIMD.
    if (relaxed && valid(simdProbe(true))) variants.unshift("relaxed_simd128");
  }
  let error;
  // Prefer a matching pair of assets from the deployment over a local development build.
  for (const dir of ["./wasm/", "../build/wasm/", "../build_wasm/", "./"]) {
    for (const variant of variants) {
      try {
        const url = assetUrl(dir + "purrfec_airgap_" + variant + ".wasm");
        const response = await fetch(url);
        if (!response.ok) continue;
        const bytes = await response.arrayBuffer();
        if (wasm.validate && !valid(bytes)) continue;
        const module = await loadWasm(bytes);
        return { module, url, bytes };
      } catch (err) {
        error = err;
      }
    }
  }
  throw error || new Error("No compatible decoder file found.");
}
