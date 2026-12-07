// Interactive figures for the guide. Every formula here is copied from the Verilog it illustrates;
// comments name the source lines. No libraries.
(function () {
  'use strict';
  function $(root, sel) { return root.querySelector(sel); }
  function bi(zh, en) { return '<span class="zh" lang="zh-CN">' + zh + '</span><span class="en" lang="en">' + en + '</span>'; }
  function fmt(n) { return n.toLocaleString('en-US'); }
  function out(root, key, html) { var e = root.querySelector('[data-o="' + key + '"]'); if (e) e.innerHTML = html; }
  // segmented buttons: <span class="seg" data-k="name"><button data-v="..">
  function segs(root, state, redraw) {
    root.querySelectorAll('.seg[data-k]').forEach(function (seg) {
      var k = seg.getAttribute('data-k');
      seg.querySelectorAll('button').forEach(function (b) {
        if (b.getAttribute('aria-pressed') === 'true') state[k] = b.getAttribute('data-v');
        b.addEventListener('click', function () {
          seg.querySelectorAll('button').forEach(function (o) { o.setAttribute('aria-pressed', o === b ? 'true' : 'false'); });
          state[k] = b.getAttribute('data-v'); redraw();
        });
      });
    });
  }
  function canvasPos(cv, ev) {
    var r = cv.getBoundingClientRect();
    return { x: (ev.clientX - r.left) * cv.width / r.width, y: (ev.clientY - r.top) * cv.height / r.height };
  }
  function hex(c) { return [parseInt(c.slice(1, 3), 16), parseInt(c.slice(3, 5), 16), parseInt(c.slice(5, 7), 16)]; }

  // ================================================================ 1. TinyGPU bus time map (project.v 194-211)
  (function () {
    var root = document.getElementById('w-busmap'); if (!root) return;
    var cv = $(root, 'canvas'), ctx = cv.getContext('2d'), st = { sub: '2', tex: '0' };
    var C = { d: hex('#4f7fe0'), c: hex('#9a6fe6'), z: hex('#e0a030'), r: hex('#3fae6a'), g: [136, 136, 136] };
    var NAMES = { d: bi('显示读前缓冲', 'display read'), c: bi('清后缓冲', 'clear back buffer'), z: bi('清深度缓冲', 'clear Z'),
      r: bi('渲染可以发起访问', 'rendering may start an access'), g: bi('保护带 / 不可用', 'guard band / unavailable') };
    var owner = new Uint8Array(800 * 525);   // 0 d, 1 c, 2 z, 3 r, 4 g
    var KEYS = ['d', 'c', 'z', 'r', 'g'];
    function own(x, y, sub, S) {
      // display: the read for line y starts at x=783 of line y-1 (state 16, x == 783), 16 clocks early, then 320 pixels
      if ((y < 240 && x < 320) || (y < 239 && x >= 783) || (y === 524 && x >= 783)) return 0;
      if (sub === 1) {
        if (y < 240 && x >= 320 && x < 650) return 1;                  // states 14-15: clear the line just shown
        var i = y * 800 + x;
        if (i >= 239 * 800 + 650 && i < 239 * 800 + 650 + 153609) return 2;  // states 17-18: 153,600 nibbles
      }
      var setblack = x > 320 || y > 239;
      var eol = y < 239 && x > 799 - S && sub > 1, eof = y === 524 && x > 799 - S;
      var nb = (sub > 1 && setblack && !eol && !eof) || (sub < 2 && !eof && y > 431);
      return nb ? 3 : 4;
    }
    function draw() {
      var sub = +st.sub, S = st.tex === '1' ? 97 : 85;
      var img = ctx.createImageData(800, 525), n = [0, 0, 0, 0, 0];
      for (var y = 0; y < 525; y++) for (var x = 0; x < 800; x++) {
        var o = own(x, y, sub, S), p = (y * 800 + x) * 4, c = C[KEYS[o]];
        owner[y * 800 + x] = o; n[o]++;
        img.data[p] = c[0]; img.data[p + 1] = c[1]; img.data[p + 2] = c[2]; img.data[p + 3] = o === 4 ? 70 : 235;
      }
      ctx.clearRect(0, 0, 800, 525); ctx.putImageData(img, 0, 0);
      ctx.strokeStyle = 'rgba(255,255,255,.55)'; ctx.setLineDash([6, 4]); ctx.lineWidth = 1;
      ctx.strokeRect(0.5, 0.5, 640, 480); ctx.setLineDash([]);
      ctx.fillStyle = 'rgba(255,255,255,.85)'; ctx.font = '13px sans-serif';
      ctx.fillText('640×480 visible', 470, 470); ctx.fillText('320×240 image', 8, 232);
      out(root, 'render', fmt(n[3])); out(root, 'share', (100 * n[3] / 420000).toFixed(1) + '%');
      out(root, 'disp', fmt(n[0])); out(root, 'clear', fmt(n[1] + n[2]));
    }
    var coord = $(root, '.coord');
    cv.addEventListener('mousemove', function (ev) {
      var p = canvasPos(cv, ev), x = Math.floor(p.x), y = Math.floor(p.y);
      if (x < 0 || y < 0 || x >= 800 || y >= 525) return;
      coord.innerHTML = '· x=' + x + ' y=' + y + ' · ' + NAMES[KEYS[owner[y * 800 + x]]];
    });
    segs(root, st, draw); draw();
  })();

  // ================================================================ 2. fixed-point playground
  (function () {
    var root = document.getElementById('w-qfmt'); if (!root) return;
    var inp = $(root, 'input[data-k="val"]'), sel = $(root, 'select[data-k="fmt"]');
    function draw() {
      var mn = sel.value.split(','), m = +mn[0], n = +mn[1], unsigned = m === 0, bits = m + n;
      var v = parseFloat(inp.value); if (isNaN(v)) v = 0;
      var lo = unsigned ? 0 : -Math.pow(2, bits - 1), hi = unsigned ? Math.pow(2, bits) - 1 : Math.pow(2, bits - 1) - 1;
      var raw = Math.round(v * Math.pow(2, n)), ovf = raw < lo || raw > hi;
      raw = Math.max(lo, Math.min(hi, raw));
      var u = raw < 0 ? raw + Math.pow(2, bits) : raw, s = u.toString(2);
      while (s.length < bits) s = '0' + s;
      var html = '';
      for (var i = 0; i < bits; i++) {
        var cls = (!unsigned && i === 0) ? 'sb' : (i < m ? 'ib' : 'fb');
        if (i === m && m > 0) html += '<span class="muted">.</span>';
        html += '<span class="' + cls + '">' + s[i] + '</span>';
        if ((bits - i - 1) % 4 === 0 && i < bits - 1 && i !== m - 1) html += '<span class="muted"> </span>';
      }
      $(root, '.qbits').innerHTML = html + (ovf ? ' <b style="color:var(--bad)">' + bi('溢出，已饱和', 'overflow, saturated') + '</b>' : '');
      var back = raw / Math.pow(2, n), h = u.toString(16).toUpperCase();
      while (h.length < Math.ceil(bits / 4)) h = '0' + h;
      out(root, 'int', String(raw)); out(root, 'hex', '0x' + h);
      out(root, 'back', String(+back.toFixed(8))); out(root, 'err', (v - back).toExponential(2));
    }
    inp.addEventListener('input', draw); sel.addEventListener('change', draw); draw();
  })();

  // ================================================================ 3. groups of 4: original vs optimised raster (vsfs.v 116-139)
  (function () {
    var root = document.getElementById('w-raster'); if (!root) return;
    var cv = $(root, 'canvas'), ctx = cv.getContext('2d'), st = { tex: '0', show: 'orig' };
    var GW = 32, GH = 20, CELL = 20;
    var V = [{ x: 5, y: 2 }, { x: 27, y: 8 }, { x: 10, y: 18 }], drag = -1;
    function E(a, b, x, y) { return (x - a.x) * (b.y - a.y) - (y - a.y) * (b.x - a.x); }   // edge function, vsfs.v 2088
    function draw() {
      var dark = matchMedia('(prefers-color-scheme: dark)').matches;
      ctx.clearRect(0, 0, cv.width, cv.height);
      ctx.fillStyle = dark ? '#1b1d22' : '#f3f1ea'; ctx.fillRect(0, 0, cv.width, cv.height);
      var area = E(V[0], V[1], V[2].x, V[2].y), sg = area < 0 ? -1 : 1;
      function inside(x, y) {
        return sg * E(V[0], V[1], x, y) >= 0 && sg * E(V[1], V[2], x, y) >= 0 && sg * E(V[2], V[0], x, y) >= 0;
      }
      var minX = Math.min(V[0].x, V[1].x, V[2].x) & ~3, maxX = Math.max(V[0].x, V[1].x, V[2].x) & ~3;   // vsfs.v state 76
      var minY = Math.min(V[0].y, V[1].y, V[2].y), maxY = Math.max(V[0].y, V[1].y, V[2].y);
      var tex = st.tex === '1', groups = 0, hit = 0, cOrig = 0, cOpt = 0;
      for (var y = minY; y <= maxY; y++) for (var gx = minX; gx <= maxX; gx += 4) {
        groups++;
        var pass = 0;
        for (var i = 0; i < 4; i++) if (inside(gx + i, y)) pass++;
        var rejected = [[V[0], V[1]], [V[1], V[2]], [V[2], V[0]]].some(function (e) {   // vsfs.v 343-349
          return sg * E(e[0], e[1], gx, y) < 0 && sg * E(e[0], e[1], gx + 3, y) < 0;
        });
        if (pass) hit++;
        cOrig += tex ? 161 : 81;
        if (rejected) cOpt += 2;
        else {
          cOpt += 25 + 5;                                   // Z read, 4 tests + mask state
          if (pass) cOpt += (tex ? 20 * pass : 0) + (pass < 4 ? 21 : 0) + 17 + 13 + 2;
          else cOpt += 1;
        }
        var opt = st.show === 'opt';
        ctx.fillStyle = (opt && rejected) ? 'rgba(136,136,136,.22)' : 'rgba(79,127,224,.22)';
        ctx.fillRect(gx * CELL, y * CELL, 4 * CELL, CELL);
        for (i = 0; i < 4; i++) if (inside(gx + i, y)) {
          ctx.fillStyle = 'rgba(63,174,106,.85)'; ctx.fillRect((gx + i) * CELL + 2, y * CELL + 2, CELL - 4, CELL - 4);
        }
      }
      ctx.strokeStyle = dark ? 'rgba(255,255,255,.07)' : 'rgba(0,0,0,.07)'; ctx.lineWidth = 1;
      for (var gx2 = 0; gx2 <= GW; gx2++) { ctx.beginPath(); ctx.moveTo(gx2 * CELL + .5, 0); ctx.lineTo(gx2 * CELL + .5, GH * CELL); ctx.stroke(); }
      for (var gy = 0; gy <= GH; gy++) { ctx.beginPath(); ctx.moveTo(0, gy * CELL + .5); ctx.lineTo(GW * CELL, gy * CELL + .5); ctx.stroke(); }
      ctx.strokeStyle = dark ? 'rgba(255,255,255,.25)' : 'rgba(0,0,0,.25)';
      for (var gx3 = minX; gx3 <= maxX + 4; gx3 += 4) { ctx.beginPath(); ctx.moveTo(gx3 * CELL + .5, minY * CELL); ctx.lineTo(gx3 * CELL + .5, (maxY + 1) * CELL); ctx.stroke(); }
      ctx.strokeStyle = '#e0a030'; ctx.lineWidth = 2;
      ctx.strokeRect(minX * CELL + 1, minY * CELL + 1, (maxX + 4 - minX) * CELL - 2, (maxY + 1 - minY) * CELL - 2);
      // triangle through pixel centres (a pixel is sampled at its integer coordinate = the cell centre here)
      ctx.strokeStyle = dark ? '#fff' : '#1c1d20'; ctx.lineWidth = 1.6; ctx.beginPath();
      V.forEach(function (v, k) { var px = v.x * CELL + CELL / 2, py = v.y * CELL + CELL / 2; if (k) ctx.lineTo(px, py); else ctx.moveTo(px, py); });
      ctx.closePath(); ctx.stroke();
      V.forEach(function (v) {
        ctx.beginPath(); ctx.arc(v.x * CELL + CELL / 2, v.y * CELL + CELL / 2, 8, 0, 7);
        ctx.fillStyle = '#fff'; ctx.fill(); ctx.strokeStyle = '#1c1d20'; ctx.lineWidth = 2; ctx.stroke();
      });
      out(root, 'groups', fmt(groups)); out(root, 'hit', fmt(hit) + ' <small>(' + Math.round(100 * hit / Math.max(1, groups)) + '%)</small>');
      out(root, 'orig', fmt(cOrig)); out(root, 'opt', fmt(cOpt) + ' <small>(' + (cOrig / Math.max(1, cOpt)).toFixed(1) + '×)</small>');
    }
    function cell(ev) { var p = canvasPos(cv, ev); return { x: Math.max(0, Math.min(GW - 1, Math.floor(p.x / CELL))), y: Math.max(0, Math.min(GH - 1, Math.floor(p.y / CELL))) }; }
    cv.addEventListener('pointerdown', function (ev) {
      var p = canvasPos(cv, ev), best = 1e9;
      V.forEach(function (v, k) { var d = Math.hypot(v.x * CELL + CELL / 2 - p.x, v.y * CELL + CELL / 2 - p.y); if (d < best) { best = d; drag = k; } });
      if (best > 40) drag = -1; else cv.setPointerCapture(ev.pointerId);
    });
    cv.addEventListener('pointermove', function (ev) { if (drag < 0) return; var c = cell(ev); V[drag] = c; draw(); });
    cv.addEventListener('pointerup', function () { drag = -1; });
    segs(root, st, draw); draw();
  })();

  // ================================================================ 4. QSPI: the last clocks of a flash read (project.v state 3)
  (function () {
    var root = document.getElementById('w-qspi'); if (!root) return;
    var svg = $(root, 'svg[data-wave]'), st = { d: '1' };
    var NIB = ['e', '0', '0', '3', '0', '0', '4', 'b'];          // teapot_992_cyan.bin: e0 03 00 4b ...
    var X0 = 110, P = 78, FIRST = 19, NCLK = 8;                  // clocks P19..P26
    function px(k) { return X0 + (k - FIRST) * P; }              // rising edge of clk k
    function nib(j) { return j < 0 ? '0' : NIB[j]; }
    function draw() {
      var d = +st.d, s = '';
      function t(x, y, txt, cls, anchor) { s += '<text class="' + (cls || 't-mono-s') + '" x="' + x + '" y="' + y + '" text-anchor="' + (anchor || 'middle') + '">' + txt + '</text>'; }
      t(14, 44, 'clk', 't-mono', 'start'); t(14, 88, 'SCK = !clk', 't-mono', 'start'); t(14, 136, 'IO[3:0]', 't-mono', 'start');
      t(14, 150, '(our model)', 't-mono-s', 'start'); t(14, 196, 'sampled', 't-mono', 'start'); t(14, 210, 'at N (fall)', 't-mono-s', 'start');
      var clk = '', sck = '';
      for (var k = FIRST; k < FIRST + NCLK; k++) {
        var a = px(k), b = a + P / 2, c = a + P;
        clk += 'M' + a + ' 52 V30 H' + b + ' V52 H' + c + ' ';
        sck += 'M' + a + ' 74 V96 H' + b + ' V74 H' + c + ' ';
        t(a, 22, 'P' + k, 't-mono-s');
        // IO: our model drives on SCK falling = clk rising P_k; first fall of DATA_OUT is P21; d falls stay 0
        var j = k - 21 - d, lbl = k < 21 ? 'dummy' : (j < 0 ? '0 (wait)' : 'n' + j + '=' + NIB[j]);
        var good = j === 0 && k >= 21;
        s += '<rect x="' + (a + 2) + '" y="118" width="' + (P - 4) + '" height="26" rx="5" class="' + (k < 21 ? 'seg-i' : good ? 'green' : 'box2') + '"/>';
        t(a + P / 2, 135, lbl, 't-mono');
        // the controller samples on the falling edge N_k: it sees what was driven at P_k
        var smp = k < 21 ? '–' : nib(j);
        var isN22 = k === 22;
        s += '<circle cx="' + b + '" cy="192" r="' + (isN22 ? 13 : 10) + '" class="' + (isN22 ? 'amber' : 'box2') + '"/>';
        t(b, 196, smp, 't-mono'); t(b, 222, 'N' + k, 't-mono-s');
      }
      s = '<path class="line" d="' + clk + '"/><path class="line-a" d="' + sck + '"/>' + s;
      var p25 = px(25);
      s += '<path class="dash" d="M' + p25 + ' 26 V212"/>';
      t(p25 - 8, 112, 'P25: read_delay == 24 → GPU takes the N22 sample', 't-small amb-t', 'end');
      svg.innerHTML = s;
      var j22 = 1 - d;
      var got = j22 === 0 ? bi('nibble 0 ✓', 'nibble 0 ✓') : j22 > 0 ? bi('nibble 1（早了一拍）', 'nibble 1 (one clock early)') : bi('等待期间的 0（晚了一拍）', 'a 0 from the wait (one clock late)');
      out(root, 'got', got);
      out(root, 'ntri', ['0', '992 ✓', '14'][d]); out(root, 'reads', ['1', '10,913 ✓', '155'][d]);
    }
    segs(root, st, draw); draw();
  })();

  // ================================================================ 5. NES PPU: one frame of dots (ppu.v)
  (function () {
    var root = document.getElementById('w-ppumap'); if (!root) return;
    var cv = $(root, 'canvas'), ctx = cv.getContext('2d'), st = { mode: 'ours' };
    var COL = { v: hex('#3fae6a'), f: hex('#4f7fe0'), s: hex('#d24f8a'), h: [136, 136, 136], b: hex('#e0a030'), p: hex('#9a6fe6') };
    var NAMES = { v: bi('输出像素 + 取背景', 'pixel out + background fetch'), f: bi('预取下一行前两块', 'prefetch first 2 tiles of next line'),
      s: bi('精灵处理', 'sprite work'), h: bi('水平消隐', 'horizontal blank'), b: bi('垂直消隐：CPU 可以随便改显存', 'vblank: CPU may update VRAM freely'),
      p: bi('预渲染行', 'pre-render line') };
    var KEYS = ['v', 'f', 's', 'h', 'b', 'p'], owner = new Uint8Array(341 * 262);
    function kind(dot, line, ours) {
      if (line >= 241 && line <= 260) return 4;
      if (line === 240) return 3;
      if (ours) { if (dot === 257 || dot === 340) return 2; }                   // ppu.v: evaluation at 257, fetch at 340
      else { if (line < 240 && ((dot >= 65 && dot <= 256) || (dot >= 257 && dot <= 320))) { if (dot >= 257) return 2; } }
      if (line === 261) return (dot >= 321 && dot <= 336) ? 1 : (dot >= 1 && dot <= 256 ? 5 : 3);
      if (dot >= 1 && dot <= 256) return (!ours && dot >= 65 && (dot & 1)) ? 2 : 0;   // real 2C02 evaluates sprites alongside
      if (dot >= 321 && dot <= 336) return 1;
      return 3;
    }
    function draw() {
      var ours = st.mode === 'ours', img = ctx.createImageData(341, 262), n = [0, 0, 0, 0, 0, 0];
      for (var y = 0; y < 262; y++) for (var x = 0; x < 341; x++) {
        var k = kind(x, y, ours), p = (y * 341 + x) * 4, c = COL[KEYS[k]];
        owner[y * 341 + x] = k; n[k]++;
        img.data[p] = c[0]; img.data[p + 1] = c[1]; img.data[p + 2] = c[2]; img.data[p + 3] = k === 3 ? 70 : 230;
      }
      ctx.putImageData(img, 0, 0);
      out(root, 'vis', fmt(256 * 240)); out(root, 'vb', fmt(341 * 20) + ' <small>≈ ' + fmt(Math.floor(341 * 20 / 3)) + ' CPU cycles</small>');
      out(root, 'spr', ours ? bi('每行 2 个时钟，一次做完', '2 clocks per line, all at once') : bi('分摊在第 65–320 点', 'spread over dots 65–320'));
    }
    var coord = $(root, '.coord');
    cv.addEventListener('mousemove', function (ev) {
      var p = canvasPos(cv, ev), x = Math.floor(p.x), y = Math.floor(p.y);
      if (x < 0 || y < 0 || x >= 341 || y >= 262) return;
      coord.innerHTML = '· dot ' + x + ', line ' + y + ' · ' + NAMES[KEYS[owner[y * 341 + x]]];
    });
    segs(root, st, draw); draw();
  })();
})();
