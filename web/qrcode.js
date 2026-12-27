// Minimal self-contained ISO/IEC 18004 QR Code (Byte mode, ECC-L, Versions 1..6) SVG generator.
// Zero external dependencies; works 100% offline in LAN on Linux & Windows.
window.GlassDeskQR = (() => {
  const GF_EXP = new Uint8Array(512);
  const GF_LOG = new Uint8Array(256);
  for (let i = 0, x = 1; i < 255; i++) {
    GF_EXP[i] = x;
    GF_LOG[x] = i;
    x <<= 1;
    if (x & 0x100) x ^= 0x11d;
  }
  for (let i = 255; i < 512; i++) GF_EXP[i] = GF_EXP[i - 255];

  function gfMul(a, b) {
    return a === 0 || b === 0 ? 0 : GF_EXP[GF_LOG[a] + GF_LOG[b]];
  }

  function rsGenerator(degree) {
    let poly = [1];
    for (let i = 0; i < degree; i++) {
      const next = new Array(poly.length + 1).fill(0);
      for (let j = 0; j < poly.length; j++) {
        next[j] ^= poly[j];
        next[j + 1] ^= gfMul(poly[j], GF_EXP[i]);
      }
      poly = next;
    }
    return poly;
  }

  function rsEncode(data, ecLen) {
    const gen = rsGenerator(ecLen);
    const rem = new Uint8Array(data.length + ecLen);
    rem.set(data);
    for (let i = 0; i < data.length; i++) {
      const factor = rem[i];
      if (factor !== 0) {
        for (let j = 0; j < gen.length; j++) {
          rem[i + j] ^= gfMul(gen[j], factor);
        }
      }
    }
    return Array.from(rem.slice(data.length));
  }

  // Version 1..6 ECC-L tables: [totalCodewords, ecPerBlock, blocks, alignPositions]
  const VERSIONS = [
    null,
    { total: 26, ec: 7, blocks: 1, align: [] },
    { total: 44, ec: 10, blocks: 1, align: [6, 18] },
    { total: 70, ec: 15, blocks: 1, align: [6, 22] },
    { total: 100, ec: 20, blocks: 1, align: [6, 26] },
    { total: 134, ec: 26, blocks: 1, align: [6, 30] },
    { total: 172, ec: 18, blocks: 2, align: [6, 34] },
  ];

  function encodeMatrix(text) {
    const bytes = new TextEncoder().encode(text);
    let ver = 1;
    for (; ver <= 6; ver++) {
      const cap = VERSIONS[ver].total - VERSIONS[ver].ec * VERSIONS[ver].blocks - 2;
      if (bytes.length <= cap) break;
    }
    if (ver > 6) ver = 6;
    const info = VERSIONS[ver];
    const dataCap = info.total - info.ec * info.blocks;

    // Bit buffer: Mode 0100 (Byte), 8-bit length, payload, terminator, pad
    const bits = [];
    const pushBits = (val, len) => {
      for (let i = len - 1; i >= 0; i--) bits.push((val >> i) & 1);
    };
    pushBits(0b0100, 4);
    pushBits(bytes.length, 8);
    for (const b of bytes) pushBits(b, 8);
    pushBits(0, Math.min(4, dataCap * 8 - bits.length));
    while (bits.length % 8 !== 0) bits.push(0);

    const codewords = [];
    for (let i = 0; i < bits.length; i += 8) {
      let byte = 0;
      for (let j = 0; j < 8; j++) byte = (byte << 1) | bits[i + j];
      codewords.push(byte);
    }
    const pads = [0xec, 0x11];
    for (let i = 0; codewords.length < dataCap; i++) codewords.push(pads[i & 1]);

    // Split into blocks & interleave
    const blockSize = Math.floor(dataCap / info.blocks);
    const dataBlocks = [];
    const ecBlocks = [];
    for (let b = 0; b < info.blocks; b++) {
      const slice = codewords.slice(b * blockSize, (b + 1) * blockSize);
      dataBlocks.push(slice);
      ecBlocks.push(rsEncode(slice, info.ec));
    }
    const finalBytes = [];
    for (let i = 0; i < blockSize; i++) for (let b = 0; b < info.blocks; b++) finalBytes.push(dataBlocks[b][i]);
    for (let i = 0; i < info.ec; i++) for (let b = 0; b < info.blocks; b++) finalBytes.push(ecBlocks[b][i]);

    const size = ver * 4 + 17;
    const mod = Array.from({ length: size }, () => new Int8Array(size).fill(-1));
    const isFunc = Array.from({ length: size }, () => new Uint8Array(size));

    const setFunc = (r, c, v) => {
      if (r >= 0 && r < size && c >= 0 && c < size) {
        mod[r][c] = v ? 1 : 0;
        isFunc[r][c] = 1;
      }
    };

    const drawFinder = (r0, c0) => {
      for (let r = -1; r <= 7; r++) {
        for (let c = -1; c <= 7; c++) {
          const on =
            (r >= 0 && r <= 6 && (c === 0 || c === 6)) ||
            (c >= 0 && c <= 6 && (r === 0 || r === 6)) ||
            (r >= 2 && r <= 4 && c >= 2 && c <= 4);
          setFunc(r0 + r, c0 + c, on);
        }
      }
    };
    drawFinder(0, 0);
    drawFinder(0, size - 7);
    drawFinder(size - 7, 0);

    for (let i = 8; i < size - 8; i++) {
      setFunc(6, i, (i & 1) === 0);
      setFunc(i, 6, (i & 1) === 0);
    }

    for (const ar of info.align) {
      for (const ac of info.align) {
        if (isFunc[ar][ac]) continue;
        for (let dr = -2; dr <= 2; dr++) {
          for (let dc = -2; dc <= 2; dc++) {
            setFunc(ar + dr, ac + dc, Math.max(Math.abs(dr), Math.abs(dc)) !== 1);
          }
        }
      }
    }

    // Reserve format info + dark module
    for (let i = 0; i <= 8; i++) {
      if (!isFunc[8][i]) setFunc(8, i, 0);
      if (!isFunc[i][8]) setFunc(i, 8, 0);
    }
    for (let i = size - 8; i < size; i++) {
      setFunc(8, i, 0);
      setFunc(i, 8, 0);
    }
    setFunc(size - 8, 8, 1);

    // Place data bits with mask 0 ((r + c) % 2 === 0)
    const bitStream = [];
    for (const byte of finalBytes) {
      for (let i = 7; i >= 0; i--) bitStream.push((byte >> i) & 1);
    }
    let idx = 0;
    let up = true;
    for (let col = size - 1; col >= 1; col -= 2) {
      if (col === 6) col = 5;
      for (let step = 0; step < size; step++) {
        const r = up ? size - 1 - step : step;
        for (let dc = 0; dc < 2; dc++) {
          const c = col - dc;
          if (!isFunc[r][c]) {
            let bit = idx < bitStream.length ? bitStream[idx++] : 0;
            if (((r + c) & 1) === 0) bit ^= 1;  // Mask 0
            mod[r][c] = bit;
          }
        }
      }
      up = !up;
    }

    // Format bits for ECC-L (01) + Mask 0 (000) -> 0b01000 -> BCH + XOR 0x5412 = 0x77c4 (15 bits)
    const fmt = 0x77c4;
    for (let i = 0; i <= 5; i++) mod[8][i] = (fmt >> (14 - i)) & 1;
    mod[8][7] = (fmt >> 8) & 1;
    mod[8][8] = (fmt >> 7) & 1;
    mod[7][8] = (fmt >> 6) & 1;
    for (let i = 0; i <= 5; i++) mod[5 - i][8] = (fmt >> (5 - i)) & 1;

    for (let i = 0; i < 8; i++) mod[8][size - 1 - i] = (fmt >> i) & 1;
    for (let i = 0; i < 7; i++) mod[size - 7 + i][8] = (fmt >> (14 - i)) & 1;

    return mod;
  }

  function toSvg(text, pxSize = 156) {
    const m = encodeMatrix(text);
    const n = m.length;
    const quiet = 2;
    const total = n + quiet * 2;
    let d = "";
    for (let r = 0; r < n; r++) {
      for (let c = 0; c < n; c++) {
        if (m[r][c] === 1) {
          d += `M${c + quiet},${r + quiet}h1v1h-1z`;
        }
      }
    }
    return `<svg xmlns="http://www.w3.org/2000/svg" width="${pxSize}" height="${pxSize}" viewBox="0 0 ${total} ${total}" shape-rendering="crispEdges"><rect width="100%" height="100%" rx="1.5" fill="#f4f4f6"/><path d="${d}" fill="#09090b"/></svg>`;
  }

  return { toSvg };
})();
