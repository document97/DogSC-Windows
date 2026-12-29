(() => {
  'use strict';

  const canvas = document.getElementById('ribbonStage');
  if (!canvas) return;
  const ctx = canvas.getContext('2d', { alpha: true });
  if (!ctx) return;

  const LOGICAL_W = 680;
  const LOGICAL_H = 260;
  const CX = LOGICAL_W * 0.5;
  const CY = LOGICAL_H * 0.5;
  const RIBBON_COUNT = 8;
  const SAMPLES = 72;

  const HOLD_DURATION = 1.75;
  const MORPH_DURATION = 0.98;
  const INTRO_DURATION = 1.45;

  const reducedMotion = window.matchMedia &&
    window.matchMedia('(prefers-reduced-motion: reduce)').matches;

  // RGB helpers for smooth arc-length color gradients & cross-formation blending
  function hexRgb(hex) {
    const v = parseInt(hex.slice(1), 16);
    return [(v >> 16) & 255, (v >> 8) & 255, v & 255];
  }

  function lerpRgb(c0, c1, t) {
    return [
      c0[0] + (c1[0] - c0[0]) * t,
      c0[1] + (c1[1] - c0[1]) * t,
      c0[2] + (c1[2] - c0[2]) * t
    ];
  }

  function sampleStops(stops, u) {
    const n = stops.length - 1;
    const pos = clamp(u, 0, 1) * n;
    const idx = Math.min(n - 1, Math.floor(pos));
    return lerpRgb(stops[idx], stops[idx + 1], pos - idx);
  }

  function rgbStr(c, a) {
    return `rgba(${Math.round(c[0])},${Math.round(c[1])},${Math.round(c[2])},${a.toFixed(3)})`;
  }

  function smoothstep(e0, e1, x) {
    const t = clamp((x - e0) / (e1 - e0), 0, 1);
    return t * t * (3 - 2 * t);
  }

  const C = {
    red:    hexRgb('#FF3B30'),
    coral:  hexRgb('#FF6B57'),
    orange: hexRgb('#FF9500'),
    gold:   hexRgb('#FFCC00'),
    green:  hexRgb('#34C759'),
    mint:   hexRgb('#00C7BE'),
    sky:    hexRgb('#32ADE6'),
    blue:   hexRgb('#007AFF'),
    indigo: hexRgb('#5856D6'),
    violet: hexRgb('#AF52DE'),
    pink:   hexRgb('#FF2D55')
  };

  // Base widths per ribbon
  const RIBBON_WIDTHS = [7.4, 7.0, 6.8, 7.2, 7.5, 7.4, 7.0, 7.2];

  // ---------- Geometry & Uniform Arc-Length Resampling Helpers ----------

  function clamp(v, lo, hi) {
    return v < lo ? lo : (v > hi ? hi : v);
  }

  function lerp(a, b, t) {
    return a + (b - a) * t;
  }

  function easeInOutQuint(t) {
    return t < 0.5
      ? 16 * t * t * t * t * t
      : 1 - Math.pow(-2 * t + 2, 5) / 2;
  }

  function easeOutCubic(t) {
    return 1 - Math.pow(1 - t, 3);
  }

  function resamplePolyline(raw, count) {
    if (!raw || raw.length === 0) {
      return Array.from({ length: count }, () => ({ x: CX, y: CY }));
    }
    if (raw.length === 1) {
      return Array.from({ length: count }, () => ({ x: raw[0].x, y: raw[0].y }));
    }
    const dists = [0];
    let total = 0;
    for (let i = 1; i < raw.length; i++) {
      const dx = raw[i].x - raw[i - 1].x;
      const dy = raw[i].y - raw[i - 1].y;
      total += Math.hypot(dx, dy);
      dists.push(total);
    }
    if (total < 1e-4) {
      return Array.from({ length: count }, () => ({ x: raw[0].x, y: raw[0].y }));
    }
    const out = new Array(count);
    let seg = 0;
    for (let i = 0; i < count; i++) {
      const target = (i / (count - 1)) * total;
      while (seg < dists.length - 2 && dists[seg + 1] < target) {
        seg++;
      }
      const span = dists[seg + 1] - dists[seg] || 1;
      const f = clamp((target - dists[seg]) / span, 0, 1);
      out[i] = {
        x: lerp(raw[seg].x, raw[seg + 1].x, f),
        y: lerp(raw[seg].y, raw[seg + 1].y, f)
      };
    }
    return out;
  }

  function sampleCubicChain(start, cubics, count) {
    const dense = [{ x: start[0], y: start[1] }];
    let px = start[0];
    let py = start[1];
    const stepsPerSeg = 28;
    for (let s = 0; s < cubics.length; s++) {
      const [c1x, c1y, c2x, c2y, ex, ey] = cubics[s];
      for (let i = 1; i <= stepsPerSeg; i++) {
        const t = i / stepsPerSeg;
        const mt = 1 - t;
        const mt2 = mt * mt;
        const t2 = t * t;
        const x = mt2 * mt * px + 3 * mt2 * t * c1x + 3 * mt * t2 * c2x + t2 * t * ex;
        const y = mt2 * mt * py + 3 * mt2 * t * c1y + 3 * mt * t2 * c2y + t2 * t * ey;
        dense.push({ x, y });
      }
      px = ex;
      py = ey;
    }
    return resamplePolyline(dense, count);
  }

  function slicePath(fullPath, t0, t1, count, offsetY) {
    const n = fullPath.length - 1;
    const raw = [];
    const steps = Math.max(count, 48);
    for (let i = 0; i <= steps; i++) {
      const u = lerp(t0, t1, i / steps);
      const idx = clamp(u, 0, 1) * n;
      const i0 = Math.floor(idx);
      const i1 = Math.min(n, i0 + 1);
      const f = idx - i0;
      raw.push({
        x: lerp(fullPath[i0].x, fullPath[i1].x, f),
        y: lerp(fullPath[i0].y, fullPath[i1].y, f) + (offsetY || 0)
      });
    }
    return resamplePolyline(raw, count);
  }

  function sliceLoopPath(fullPath, t0, t1, count) {
    const n = fullPath.length - 1;
    const raw = [];
    const steps = Math.max(count, 48);
    for (let i = 0; i <= steps; i++) {
      let u = lerp(t0, t1, i / steps);
      u = ((u % 1) + 1) % 1;
      const idx = u * n;
      const i0 = Math.floor(idx);
      const i1 = Math.min(n, i0 + 1);
      const f = idx - i0;
      raw.push({
        x: lerp(fullPath[i0].x, fullPath[i1].x, f),
        y: lerp(fullPath[i0].y, fullPath[i1].y, f)
      });
    }
    return resamplePolyline(raw, count);
  }

  function sampleArc(cx, cy, rx, ry, a0, a1, count) {
    const raw = [];
    const steps = 48;
    for (let i = 0; i <= steps; i++) {
      const a = lerp(a0, a1, i / steps);
      raw.push({ x: cx + Math.cos(a) * rx, y: cy + Math.sin(a) * ry });
    }
    return resamplePolyline(raw, count);
  }

  function sampleRoundedRectPerimeter(x, y, w, h, r) {
    const rr = Math.min(r, w * 0.5, h * 0.5);
    const pts = [];
    const pushArc = (acx, acy, a0, a1, n) => {
      for (let i = 0; i <= n; i++) {
        const a = lerp(a0, a1, i / n);
        pts.push({ x: acx + Math.cos(a) * rr, y: acy + Math.sin(a) * rr });
      }
    };
    // Clockwise starting top-left after corner
    pts.push({ x: x + rr, y: y });
    pts.push({ x: x + w - rr, y: y });
    pushArc(x + w - rr, y + rr, -Math.PI * 0.5, 0, 10);
    pts.push({ x: x + w, y: y + h - rr });
    pushArc(x + w - rr, y + h - rr, 0, Math.PI * 0.5, 10);
    pts.push({ x: x + rr, y: y + h });
    pushArc(x + rr, y + h - rr, Math.PI * 0.5, Math.PI, 10);
    pts.push({ x: x, y: y + rr });
    pushArc(x + rr, y + rr, Math.PI, Math.PI * 1.5, 10);
    return resamplePolyline(pts, 256);
  }

  // ---------- 5 DogSC Product Formations (8 Ribbons x 72 Points Each) ----------

  function sampleCornerBracket(x0, y0, cx, cy, x1, y1, r, count) {
    // Rounded L-bracket from (x0,y0) -> corner (cx,cy) with radius r -> (x1,y1)
    const ux0 = Math.sign(x0 - cx);
    const uy0 = Math.sign(y0 - cy);
    const ux1 = Math.sign(x1 - cx);
    const uy1 = Math.sign(y1 - cy);
    const pA = { x: cx + ux0 * r, y: cy + uy0 * r };
    const pB = { x: cx + ux1 * r, y: cy + uy1 * r };
    const dense = [{ x: x0, y: y0 }, pA];
    const steps = 16;
    for (let i = 1; i <= steps; i++) {
      const t = i / steps;
      const mt = 1 - t;
      dense.push({
        x: mt * mt * pA.x + 2 * mt * t * cx + t * t * pB.x,
        y: mt * mt * pA.y + 2 * mt * t * cy + t * t * pB.y
      });
    }
    dense.push({ x: x1, y: y1 });
    return resamplePolyline(dense, count);
  }

  // 1. DogSC Screen Capture Viewfinder & Signature Record Mark
  function buildRecordCaptureFormation() {
    const hw = 114;
    const hh = 68;
    const armX = 38;
    const armY = 30;
    const cr = 16;
    const ov = 0.16;
    const ribbons = [
      // 4 crisp screen-region viewfinder corner brackets
      sampleCornerBracket(CX - hw, CY - hh + armY, CX - hw, CY - hh, CX - hw + armX, CY - hh, cr, SAMPLES),
      sampleCornerBracket(CX + hw - armX, CY - hh, CX + hw, CY - hh, CX + hw, CY - hh + armY, cr, SAMPLES),
      sampleCornerBracket(CX + hw, CY + hh - armY, CX + hw, CY + hh, CX + hw - armX, CY + hh, cr, SAMPLES),
      sampleCornerBracket(CX - hw + armX, CY + hh, CX - hw, CY + hh, CX - hw, CY + hh - armY, cr, SAMPLES),
      // DogSC outer capture ring (two overlapping halves with matched seam colors)
      sampleArc(CX, CY, 46, 46, -Math.PI - ov, ov, SAMPLES),
      sampleArc(CX, CY, 46, 46, -ov, Math.PI + ov, SAMPLES),
      // DogSC inner record core ring (two overlapping halves with matched seam colors)
      sampleArc(CX, CY, 22, 22, -Math.PI - ov, ov, SAMPLES),
      sampleArc(CX, CY, 22, 22, -ov, Math.PI + ov, SAMPLES)
    ];
    const colors = [
      [C.red, C.coral, C.orange],
      [C.orange, C.gold, C.green],
      [C.green, C.mint, C.sky],
      [C.mint, C.sky, C.blue],
      [C.mint, C.sky, C.blue],
      [C.blue, C.indigo, C.mint],
      [C.red, C.pink, C.violet],
      [C.violet, C.coral, C.red]
    ];
    const joined = [false, false, false, false, true, true, true, true];
    return { id: 'record', ribbons, colors, joined, widthScale: 1.02 };
  }

  // 2. Auto-Zoom Viewport Frame + Crisp Pointer Arrow + Click Ripple
  function buildCursorZoomFormation() {
    const fw = 244;
    const fh = 148;
    const fx = CX - fw * 0.5;
    const fy = CY - fh * 0.5;
    const perim = sampleRoundedRectPerimeter(fx, fy, fw, fh, 26);

    const tx = CX + 2;
    const ty = CY - 18;
    const arrowPoly = resamplePolyline([
      { x: tx, y: ty },
      { x: tx + 1, y: ty + 52 },
      { x: tx + 13, y: ty + 40 },
      { x: tx + 23, y: ty + 58 },
      { x: tx + 31, y: ty + 54 },
      { x: tx + 21, y: ty + 36 },
      { x: tx + 37, y: ty + 34 },
      { x: tx, y: ty }
    ], 160);

    const ov = 0.024;
    const ribbons = [
      sliceLoopPath(perim, 0.00 - ov, 0.25 + ov, SAMPLES),
      sliceLoopPath(perim, 0.25 - ov, 0.50 + ov, SAMPLES),
      sliceLoopPath(perim, 0.50 - ov, 0.75 + ov, SAMPLES),
      sliceLoopPath(perim, 0.75 - ov, 1.00 + ov, SAMPLES),
      sampleArc(tx, ty, 19, 19, -Math.PI * 1.15, Math.PI * 0.05, SAMPLES),
      sampleArc(tx, ty, 34, 34, -Math.PI * 1.08, -Math.PI * 0.08, SAMPLES),
      sliceLoopPath(arrowPoly, 0.00 - ov, 0.50 + ov, SAMPLES),
      sliceLoopPath(arrowPoly, 0.50 - ov, 1.00 + ov, SAMPLES)
    ];
    const colors = [
      [C.red, C.coral, C.orange],
      [C.orange, C.gold, C.green],
      [C.green, C.mint, C.sky],
      [C.sky, C.indigo, C.red],
      [C.sky, C.blue, C.indigo],
      [C.mint, C.sky, C.blue],
      [C.indigo, C.violet, C.pink],
      [C.pink, C.violet, C.indigo]
    ];
    const joined = [true, true, true, true, false, false, true, true];
    return { id: 'cursor', ribbons, colors, joined, widthScale: 0.94 };
  }

  // 3. Camera Lens & Dancing Live Soundwave
  function buildCameraWaveFormation() {
    const cx = CX;
    const cy = CY;
    const bodyPerim = sampleRoundedRectPerimeter(cx - 56, cy - 48, 112, 96, 28);

    const makeWave = (x0, x1, amp, freq, phaseOffset) => {
      const raw = [];
      for (let i = 0; i <= 56; i++) {
        const u = i / 56;
        const x = lerp(x0, x1, u);
        const env = Math.sin(Math.PI * u);
        const y = cy + Math.sin(u * Math.PI * freq + phaseOffset) * amp * env;
        raw.push({ x, y });
      }
      return resamplePolyline(raw, SAMPLES);
    };

    const ov = 0.03;
    const ribbons = [
      makeWave(116, 256, 34, 3.0, 0.0),
      makeWave(136, 258, 20, 2.2, Math.PI * 0.65),
      sliceLoopPath(bodyPerim, 0.00 - ov, 0.50 + ov, SAMPLES),
      sliceLoopPath(bodyPerim, 0.50 - ov, 1.00 + ov, SAMPLES),
      sampleArc(cx, cy, 28, 28, -Math.PI, Math.PI + 0.12, SAMPLES),
      sampleArc(cx, cy, 13, 13, -Math.PI, Math.PI + 0.12, SAMPLES),
      makeWave(422, 544, 20, 2.2, Math.PI * 0.35),
      makeWave(424, 564, 34, 3.0, Math.PI)
    ];
    const colors = [
      [C.red, C.coral, C.orange],
      [C.orange, C.gold, C.coral],
      [C.gold, C.green, C.mint],
      [C.mint, C.sky, C.gold],
      [C.sky, C.blue, C.sky],
      [C.blue, C.indigo, C.blue],
      [C.indigo, C.violet, C.pink],
      [C.violet, C.pink, C.coral]
    ];
    const joined = [false, false, true, true, true, true, false, false];
    return { id: 'camera', ribbons, colors, joined, widthScale: 0.95 };
  }

  // 4. Multi-Track Studio Timeline & Gliding Playhead
  function buildTimelineFormation() {
    const w = 276;
    const h = 148;
    const x = CX - w * 0.5;
    const y = CY - h * 0.5;
    const perim = sampleRoundedRectPerimeter(x, y, w, h, 24);

    const trackPrimary = resamplePolyline([
      { x: x + 26, y: y + 46 },
      { x: x + w - 26, y: y + 46 }
    ], SAMPLES);
    const trackZoomA = resamplePolyline([
      { x: x + 36, y: y + 76 },
      { x: x + 132, y: y + 76 }
    ], SAMPLES);
    const trackZoomB = resamplePolyline([
      { x: x + 154, y: y + 76 },
      { x: x + w - 34, y: y + 76 }
    ], SAMPLES);
    const trackAudio = resamplePolyline([
      { x: x + 52, y: y + 106 },
      { x: x + w - 48, y: y + 106 }
    ], SAMPLES);
    const playhead = resamplePolyline([
      { x: CX, y: y + 22 },
      { x: CX, y: y + h - 22 }
    ], SAMPLES);

    const ov = 0.025;
    const ribbons = [
      sliceLoopPath(perim, 0.00 - ov, 0.333 + ov, SAMPLES),
      sliceLoopPath(perim, 0.333 - ov, 0.667 + ov, SAMPLES),
      sliceLoopPath(perim, 0.667 - ov, 1.00 + ov, SAMPLES),
      trackPrimary,
      trackZoomA,
      trackZoomB,
      trackAudio,
      playhead
    ];
    const colors = [
      [C.red, C.orange, C.gold],
      [C.gold, C.green, C.mint],
      [C.mint, C.blue, C.red],
      [C.green, C.mint, C.sky],
      [C.sky, C.blue, C.indigo],
      [C.blue, C.indigo, C.violet],
      [C.indigo, C.violet, C.pink],
      [C.red, C.pink, C.coral]
    ];
    const joined = [true, true, true, false, false, false, false, false];
    return { id: 'timeline', ribbons, colors, joined, widthScale: 0.96 };
  }

  // 5. AI Rough-Cut Sparkle & Finished Video Play Emblem
  function buildAiFinishFormation() {
    const frameX = CX - 134;
    const frameY = CY - 72;
    const frameW = 224;
    const frameH = 144;
    const perim = sampleRoundedRectPerimeter(frameX, frameY, frameW, frameH, 26);

    const pcx = frameX + frameW * 0.5 + 4;
    const pcy = CY;
    const playTri = sampleCubicChain([pcx - 18, pcy - 24], [
      [pcx - 18, pcy - 27, pcx - 14, pcy - 28, pcx + 22, pcy - 3],
      [pcx + 26, pcy, pcx + 26, pcy, pcx + 22, pcy + 3],
      [pcx - 14, pcy + 28, pcx - 18, pcy + 27, pcx - 18, pcy + 24],
      [pcx - 18, pcy + 10, pcx - 18, pcy - 10, pcx - 18, pcy - 24]
    ], SAMPLES);

    const sx = CX + 114;
    const sy = CY - 34;
    const R = 36;
    const r = 9;
    const starFull = sampleCubicChain([sx, sy - R], [
      [sx + 2, sy - r, sx + r, sy - 2, sx + R, sy],
      [sx + r, sy + 2, sx + 2, sy + r, sx, sy + R],
      [sx - 2, sy + r, sx - r, sy + 2, sx - R, sy],
      [sx - r, sy - 2, sx - 2, sy - r, sx, sy - R]
    ], 160);

    const mx = CX + 132;
    const my = CY + 32;
    const mR = 16;
    const mr = 4.5;
    const miniStar = sampleCubicChain([mx, my - mR], [
      [mx + 1, my - mr, mx + mr, my - 1, mx + mR, my],
      [mx + mr, my + 1, mx + 1, my + mr, mx, my + mR],
      [mx - 1, my + mr, mx - mr, my + 1, mx - mR, my],
      [mx - mr, my - 1, mx - 1, my - mr, mx, my - mR]
    ], SAMPLES);

    const ov = 0.025;
    const ribbons = [
      sliceLoopPath(perim, 0.00 - ov, 0.333 + ov, SAMPLES),
      sliceLoopPath(perim, 0.333 - ov, 0.667 + ov, SAMPLES),
      sliceLoopPath(perim, 0.667 - ov, 1.00 + ov, SAMPLES),
      playTri,
      sliceLoopPath(starFull, 0.00 - ov, 0.50 + ov, SAMPLES),
      sliceLoopPath(starFull, 0.50 - ov, 1.00 + ov, SAMPLES),
      miniStar,
      sampleArc(pcx - 2, CY, 40, 40, -Math.PI, Math.PI + 0.12, SAMPLES)
    ];
    const colors = [
      [C.red, C.orange, C.gold],
      [C.gold, C.green, C.mint],
      [C.mint, C.sky, C.red],
      [C.mint, C.sky, C.mint],
      [C.sky, C.blue, C.indigo],
      [C.indigo, C.violet, C.sky],
      [C.indigo, C.violet, C.indigo],
      [C.violet, C.pink, C.violet]
    ];
    const joined = [true, true, true, true, true, true, true, true];
    return { id: 'ai', ribbons, colors, joined, widthScale: 0.95 };
  }

  const FORMATIONS = [
    buildRecordCaptureFormation(),
    buildCursorZoomFormation(),
    buildCameraWaveFormation(),
    buildTimelineFormation(),
    buildAiFinishFormation()
  ];

  // ---------- Stage State & Interactivity ----------

  const dotButtons = Array.from(document.querySelectorAll('.stage-dot'));
  let fromIndex = 0;
  let toIndex = 0;
  let state = reducedMotion ? 'hold' : 'intro';
  let stateTime = 0;
  let totalTime = 0;
  let lastTs = 0;

  let pointerTargetX = 0;
  let pointerTargetY = 0;
  let pointerX = 0;
  let pointerY = 0;

  function syncDots(activeIdx) {
    dotButtons.forEach((btn, idx) => {
      const isActive = idx === activeIdx;
      btn.classList.toggle('active', isActive);
      btn.setAttribute('aria-pressed', isActive ? 'true' : 'false');
    });
  }

  function jumpToFormation(nextIdx) {
    const target = ((nextIdx % FORMATIONS.length) + FORMATIONS.length) % FORMATIONS.length;
    if (reducedMotion) {
      fromIndex = target;
      toIndex = target;
      state = 'hold';
      stateTime = 0;
      syncDots(target);
      renderFrame(totalTime);
      return;
    }
    if (state === 'morph' && target === toIndex) return;
    if (state !== 'morph' && target === toIndex) {
      // Clicking active formation advances cleanly to the next one
      return jumpToFormation(target + 1);
    }
    fromIndex = toIndex;
    toIndex = target;
    state = 'morph';
    stateTime = 0;
    syncDots(toIndex);
  }

  dotButtons.forEach((btn, idx) => {
    btn.addEventListener('click', (e) => {
      e.stopPropagation();
      jumpToFormation(idx);
    });
  });

  canvas.addEventListener('click', () => {
    jumpToFormation(toIndex + 1);
  });

  canvas.addEventListener('pointermove', (e) => {
    const rect = canvas.getBoundingClientRect();
    if (!rect.width || !rect.height) return;
    pointerTargetX = clamp(((e.clientX - rect.left) / rect.width - 0.5) * 2, -1, 1);
    pointerTargetY = clamp(((e.clientY - rect.top) / rect.height - 0.5) * 2, -1, 1);
  });

  canvas.addEventListener('pointerleave', () => {
    pointerTargetX = 0;
    pointerTargetY = 0;
  });

  // ---------- High-DPI Resize Handling ----------

  function resizeCanvas() {
    const dpr = Math.min(window.devicePixelRatio || 1, 2.5);
    const targetW = Math.round(LOGICAL_W * dpr);
    const targetH = Math.round(LOGICAL_H * dpr);
    if (canvas.width !== targetW || canvas.height !== targetH) {
      canvas.width = targetW;
      canvas.height = targetH;
    }
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  }

  resizeCanvas();
  window.addEventListener('resize', resizeCanvas, { passive: true });

  // ---------- Silky Arc-Length Gradient & Feathered-Junction Ribbon Renderer ----------

  function drawSilkRibbon(pts, colorStops, isJoined, baseWidth, time, ribbonIdx, drawCount) {
    const n = Math.min(pts.length, drawCount);
    if (n < 2) return;

    const sheenPos = (time * 0.52 + ribbonIdx * 0.13) % 1;
    // Joined ribbon seams feather alpha smoothly over 11% so overlapping junctions melt seamlessly
    const fadeLen = isJoined ? 0.115 : 0.045;
    const STRIDE = 2;

    const endFade = (u) => smoothstep(0, fadeLen, u) * smoothstep(1, 1 - fadeLen, u);

    // 1. Soft luminous outer halo with true arc-length gradient & feathered junctions
    ctx.save();
    ctx.lineCap = 'round';
    ctx.lineJoin = 'round';
    for (let i = 0; i < n - 1; i += STRIDE) {
      const iEnd = Math.min(n - 1, i + STRIDE);
      const uMid = ((i + iEnd) * 0.5) / (n - 1);
      const alpha = 0.20 * endFade(uMid);
      if (alpha <= 0.004) continue;
      const col = sampleStops(colorStops, uMid);
      ctx.beginPath();
      ctx.moveTo(pts[i].x, pts[i].y);
      for (let k = i + 1; k <= iEnd; k++) ctx.lineTo(pts[k].x, pts[k].y);
      ctx.strokeStyle = rgbStr(col, alpha);
      ctx.lineWidth = baseWidth * 2.15 * (pts[i].s || 1);
      ctx.stroke();
    }
    ctx.restore();

    // 2. Variable-width calligraphic silk ribbon body — arc-length gradient quads with feathered ends
    const leftX = new Float32Array(n);
    const leftY = new Float32Array(n);
    const rightX = new Float32Array(n);
    const rightY = new Float32Array(n);

    for (let i = 0; i < n; i++) {
      const pPrev = pts[i > 0 ? i - 1 : i];
      const pNext = pts[i < n - 1 ? i + 1 : i];
      let tx = pNext.x - pPrev.x;
      let ty = pNext.y - pPrev.y;
      const len = Math.hypot(tx, ty) || 1;
      tx /= len;
      ty /= len;
      const nx = -ty;
      const ny = tx;

      const u = i / (n - 1);
      // Joined seams keep full consistent stroke width across junctions (melting via alpha);
      // open ends gently taper like calligraphy strokes.
      const taper = isJoined
        ? (0.86 + 0.14 * Math.sin(Math.PI * u))
        : (0.42 + 0.58 * Math.pow(Math.sin(Math.PI * u), 0.38));
      const distSheen = Math.abs(u - sheenPos);
      const sheenBoost = 1 + 0.18 * Math.exp(-(distSheen * distSheen) / 0.02);
      const perspectiveScale = pts[i].s || 1;
      const halfW = baseWidth * 0.5 * taper * sheenBoost * perspectiveScale;

      leftX[i] = pts[i].x + nx * halfW;
      leftY[i] = pts[i].y + ny * halfW;
      rightX[i] = pts[i].x - nx * halfW;
      rightY[i] = pts[i].y - ny * halfW;
    }

    for (let i = 0; i < n - 1; i += STRIDE) {
      const iEnd = Math.min(n - 1, i + STRIDE);
      const u0 = i / (n - 1);
      const u1 = iEnd / (n - 1);
      const a0 = endFade(u0);
      const a1 = endFade(u1);
      if (a0 <= 0.005 && a1 <= 0.005) continue;

      const c0 = sampleStops(colorStops, u0);
      const c1 = sampleStops(colorStops, u1);
      const grad = ctx.createLinearGradient(pts[i].x, pts[i].y, pts[iEnd].x, pts[iEnd].y);
      grad.addColorStop(0, rgbStr(c0, a0));
      grad.addColorStop(1, rgbStr(c1, a1));

      ctx.beginPath();
      ctx.moveTo(leftX[i], leftY[i]);
      for (let k = i + 1; k <= iEnd; k++) ctx.lineTo(leftX[k], leftY[k]);
      for (let k = iEnd; k >= i; k--) ctx.lineTo(rightX[k], rightY[k]);
      ctx.closePath();
      ctx.fillStyle = grad;
      ctx.fill();
    }

    // Soft round end-caps only for non-joined open strokes
    if (!isJoined) {
      const capR0 = baseWidth * 0.21 * (pts[0].s || 1);
      const capR1 = baseWidth * 0.21 * (pts[n - 1].s || 1);
      ctx.fillStyle = rgbStr(colorStops[0], 0.55);
      ctx.beginPath();
      ctx.arc(pts[0].x, pts[0].y, capR0, 0, Math.PI * 2);
      ctx.fill();
      ctx.fillStyle = rgbStr(colorStops[colorStops.length - 1], 0.55);
      ctx.beginPath();
      ctx.arc(pts[n - 1].x, pts[n - 1].y, capR1, 0, Math.PI * 2);
      ctx.fill();
    }

    // 3. Crisp inner specular silk spine highlight (also fades softly at junctions)
    ctx.save();
    ctx.lineCap = 'round';
    ctx.lineJoin = 'round';
    for (let i = 0; i < n - 1; i += STRIDE) {
      const iEnd = Math.min(n - 1, i + STRIDE);
      const uMid = ((i + iEnd) * 0.5) / (n - 1);
      const alpha = 0.34 * endFade(uMid);
      if (alpha <= 0.01) continue;
      ctx.beginPath();
      ctx.moveTo(pts[i].x, pts[i].y);
      for (let k = i + 1; k <= iEnd; k++) ctx.lineTo(pts[k].x, pts[k].y);
      ctx.strokeStyle = `rgba(255,255,255,${alpha.toFixed(3)})`;
      ctx.lineWidth = Math.max(1.1, baseWidth * 0.19);
      ctx.stroke();
    }
    ctx.restore();
  }

  // ---------- Frame Evaluation & 3D Swirling Morph ----------

  function computeRibbonPoints(ribbonIdx, time) {
    const formA = FORMATIONS[fromIndex];
    const formB = FORMATIONS[toIndex];
    const pathA = formA.ribbons[ribbonIdx];
    const pathB = formB.ribbons[ribbonIdx];

    const isMorph = state === 'morph';
    const rawProgress = isMorph ? clamp(stateTime / MORPH_DURATION, 0, 1) : 1;
    const widthScale = isMorph
      ? lerp(formA.widthScale, formB.widthScale, easeInOutQuint(rawProgress))
      : formB.widthScale;

    const pts = new Array(SAMPLES);
    let zSum = 0;

    // Subtle per-ribbon parallax depth
    const depthLayer = (ribbonIdx - (RIBBON_COUNT - 1) * 0.5) / RIBBON_COUNT;
    const parX = pointerX * 14 * (0.4 + Math.abs(depthLayer));
    const parY = pointerY * 9 * (0.4 + Math.abs(depthLayer));

    const activeId = formB.id;
    const spinDir = ribbonIdx % 2 === 0 ? 1 : -1;

    for (let i = 0; i < SAMPLES; i++) {
      const t = i / (SAMPLES - 1);
      let x;
      let y;
      let z = depthLayer * 18;

      if (isMorph) {
        // Staggered ribbon peel-off + longitudinal whip along the silk strand
        const delay = ribbonIdx * 0.032 + t * 0.13;
        const span = Math.max(0.25, 1 - (RIBBON_COUNT - 1) * 0.032 - 0.13);
        const localT = clamp((rawProgress - delay) / span, 0, 1);
        const u = easeInOutQuint(localT);
        const bell = Math.sin(Math.PI * u);

        const ax = pathA[i].x;
        const ay = pathA[i].y;
        const bx = pathB[i].x;
        const by = pathB[i].y;

        // Unified 3D orbital silk-ribbon braid: pulls outer strands into one cohesive swirling stream
        const baseX = lerp(ax, bx, u);
        const baseY = lerp(ay, by, u);
        const relX = baseX - CX;
        const relY = baseY - CY;
        const theta = (1 - u) * 0.95 * spinDir * bell;
        const cosT = Math.cos(theta);
        const sinT = Math.sin(theta);
        const gather = 1 - 0.28 * bell;
        const rotX = (relX * cosT - relY * sinT) * gather;
        const rotY = (relX * sinT + relY * cosT) * gather;

        const flowWave = Math.sin(t * Math.PI * 2.0 + ribbonIdx * 0.72 + time * 3.2);
        const flowCross = Math.cos(t * Math.PI * 1.6 - ribbonIdx * 0.65 + u * Math.PI);

        x = CX + rotX + flowCross * 34 * bell;
        y = CY + rotY + flowWave * 26 * bell;
        z += Math.sin(t * Math.PI * 2 + ribbonIdx * 0.85 + u * Math.PI) * 72 * bell * spinDir;
      } else {
        x = pathB[i].x;
        y = pathB[i].y;

        // Living ambient motion during hold — subtle enough to keep circles razor-round
        if (!reducedMotion) {
          const breathe = Math.sin(time * 2.2 + ribbonIdx * 0.75 + t * Math.PI * 2);
          const drift = Math.cos(time * 1.6 + ribbonIdx * 0.55 + t * Math.PI * 1.5);
          x += drift * 0.55;
          y += breathe * 0.65;

          if (activeId === 'camera' && (ribbonIdx <= 1 || ribbonIdx >= 6)) {
            // Live dancing voice soundwaves flanking the camera lens
            const env = Math.sin(Math.PI * t);
            y += Math.sin(t * Math.PI * 4 - time * 5.2 + ribbonIdx) * 8.5 * env;
          } else if (activeId === 'record' && ribbonIdx >= 4) {
            // Gentle live recording pulse on DogSC capture & record rings
            const pulse = 1 + 0.035 * Math.sin(time * 3.2 - (ribbonIdx >= 6 ? 0 : 0.9));
            x = CX + (x - CX) * pulse;
            y = CY + (y - CY) * pulse;
          } else if (activeId === 'cursor' && (ribbonIdx === 4 || ribbonIdx === 5)) {
            // Gentle click-ripple breathing
            const pulse = 1 + 0.08 * Math.sin(time * 3.6 - ribbonIdx * 1.2);
            const tx = CX + 6;
            const ty = CY - 14;
            x = tx + (x - tx) * pulse;
            y = ty + (y - ty) * pulse;
          } else if (activeId === 'timeline' && ribbonIdx === 7) {
            // Playhead smoothly gliding across the studio timeline tracks
            x += Math.sin(time * 1.8) * 68;
          } else if (activeId === 'ai' && ribbonIdx >= 4 && ribbonIdx <= 6) {
            // Subtle breathing twinkle on AI rough-cut sparkles
            const sx = ribbonIdx === 6 ? CX + 132 : CX + 114;
            const sy = ribbonIdx === 6 ? CY + 32 : CY - 34;
            const tw = 1 + 0.07 * Math.sin(time * 3.4 + (ribbonIdx === 6 ? 1.5 : 0));
            x = sx + (x - sx) * tw;
            y = sy + (y - sy) * tw;
          }
        }
      }

      // 3D perspective projection + smooth pointer parallax
      const perspective = 520 / (520 - z);
      const px = CX + (x - CX) * perspective + parX;
      const py = CY + (y - CY) * perspective + parY;
      pts[i] = { x: px, y: py, s: perspective };
      zSum += z;
    }

    return {
      pts,
      avgZ: zSum / SAMPLES,
      ribbonIdx,
      widthScale
    };
  }

  function renderFrame(time) {
    ctx.clearRect(0, 0, LOGICAL_W, LOGICAL_H);

    // Subtle soft ambient tint behind active formation (pure white canvas preserved)
    const layers = new Array(RIBBON_COUNT);
    for (let r = 0; r < RIBBON_COUNT; r++) {
      layers[r] = computeRibbonPoints(r, time);
    }

    // Back-to-front depth sorting during 3D swirls
    layers.sort((a, b) => a.avgZ - b.avgZ);

    const introProgress = state === 'intro' ? easeOutCubic(clamp(stateTime / INTRO_DURATION, 0, 1)) : 1;

    const formA = FORMATIONS[fromIndex];
    const formB = FORMATIONS[toIndex];
    const colorBlend = state === 'morph' ? easeInOutQuint(clamp(stateTime / MORPH_DURATION, 0, 1)) : 1;

    for (let i = 0; i < layers.length; i++) {
      const layer = layers[i];
      const r = layer.ribbonIdx;
      let drawCount = SAMPLES;

      if (state === 'intro') {
        // Progressive calligraphic write-on across the 8 silk ribbons
        const ribbonStart = r / RIBBON_COUNT;
        const ribbonEnd = (r + 1) / RIBBON_COUNT;
        const local = clamp((introProgress - ribbonStart) / (ribbonEnd - ribbonStart), 0, 1);
        if (local <= 0.01) continue;
        drawCount = Math.max(2, Math.round(local * SAMPLES));
      }

      const stopsA = formA.colors[r];
      const stopsB = formB.colors[r];
      const colorStops = state === 'morph'
        ? [
            lerpRgb(stopsA[0], stopsB[0], colorBlend),
            lerpRgb(stopsA[1], stopsB[1], colorBlend),
            lerpRgb(stopsA[2], stopsB[2], colorBlend)
          ]
        : stopsB;
      const isJoined = state === 'morph' ? false : Boolean(formB.joined[r]);
      drawSilkRibbon(layer.pts, colorStops, isJoined, RIBBON_WIDTHS[r] * layer.widthScale, time, r, drawCount);
    }
  }

  function tick(ts) {
    if (!lastTs) lastTs = ts;
    const dt = Math.min(0.05, Math.max(0.001, (ts - lastTs) / 1000));
    lastTs = ts;
    totalTime += dt;
    stateTime += dt;

    // Smooth pointer damping
    pointerX += (pointerTargetX - pointerX) * Math.min(1, dt * 7);
    pointerY += (pointerTargetY - pointerY) * Math.min(1, dt * 7);

    if (!reducedMotion) {
      if (state === 'intro' && stateTime >= INTRO_DURATION) {
        state = 'hold';
        stateTime = 0;
      } else if (state === 'hold' && stateTime >= HOLD_DURATION) {
        fromIndex = toIndex;
        toIndex = (toIndex + 1) % FORMATIONS.length;
        state = 'morph';
        stateTime = 0;
        syncDots(toIndex);
      } else if (state === 'morph' && stateTime >= MORPH_DURATION) {
        fromIndex = toIndex;
        state = 'hold';
        stateTime = 0;
      }
    }

    renderFrame(totalTime);
    if (!reducedMotion) {
      window.requestAnimationFrame(tick);
    }
  }

  // Optional deterministic preview query (?stage=0..4&morph=0..1) for visual testing
  const params = new URLSearchParams(window.location.search || '');
  if (params.has('stage')) {
    const st = clamp(parseInt(params.get('stage') || '0', 10) || 0, 0, FORMATIONS.length - 1);
    if (params.has('morph')) {
      fromIndex = st;
      toIndex = (st + 1) % FORMATIONS.length;
      state = 'morph';
      stateTime = clamp(parseFloat(params.get('morph') || '0.5'), 0, 1) * MORPH_DURATION;
      syncDots(toIndex);
    } else {
      fromIndex = st;
      toIndex = st;
      state = 'hold';
      stateTime = 0.5;
      syncDots(st);
    }
    renderFrame(1.2);
    return;
  }

  syncDots(0);
  if (reducedMotion) {
    renderFrame(0);
  } else {
    window.requestAnimationFrame(tick);
  }
})();
