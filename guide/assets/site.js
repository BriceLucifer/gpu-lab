// linear-gpu-lab guide: language switch, copy buttons, table of contents highlight, mobile menu.
(function () {
  var root = document.documentElement;

  // ---------------------------------------------------------------- language: zh | en | both
  function setLang(l, save) {
    root.setAttribute('data-lang', l);
    root.lang = l === 'en' ? 'en' : 'zh-CN';
    var tz = root.getAttribute('data-title-zh'), te = root.getAttribute('data-title-en');
    document.title = (l === 'en' ? te + ' · ' + tz : tz + ' · ' + te) + ' · linear-gpu-lab';
    document.querySelectorAll('[data-set-lang]').forEach(function (b) {
      b.setAttribute('aria-pressed', b.getAttribute('data-set-lang') === l ? 'true' : 'false');
    });
    if (save) { try { localStorage.setItem('lgl-lang', l); } catch (e) {} }
    document.dispatchEvent(new CustomEvent('langchange', { detail: l }));
  }
  document.querySelectorAll('[data-set-lang]').forEach(function (b) {
    b.addEventListener('click', function () { setLang(b.getAttribute('data-set-lang'), true); });
  });
  setLang(root.getAttribute('data-lang') || 'zh', false);
  window.lglLang = function () { return root.getAttribute('data-lang'); };

  // ---------------------------------------------------------------- copy buttons
  document.querySelectorAll('pre.code .copy').forEach(function (b) {
    b.addEventListener('click', function () {
      var t = b.parentElement.querySelector('code').innerText;
      navigator.clipboard.writeText(t).then(function () {
        b.textContent = window.lglLang() === 'en' ? 'copied' : '已复制';
        setTimeout(function () { b.textContent = 'copy'; }, 1200);
      });
    });
  });

  // ---------------------------------------------------------------- mobile menu
  var menu = document.querySelector('.menu'), top = document.querySelector('.top');
  if (menu) menu.addEventListener('click', function () { top.classList.toggle('open'); });

  // ---------------------------------------------------------------- table of contents: highlight the section in view
  var links = Array.prototype.slice.call(document.querySelectorAll('.toc a'));
  var targets = links.map(function (a) { return document.getElementById(a.getAttribute('href').slice(1)); });
  function onScroll() {
    var y = window.scrollY + 120, cur = -1;
    for (var i = 0; i < targets.length; i++) if (targets[i] && targets[i].offsetTop <= y) cur = i;
    links.forEach(function (a, i) { a.classList.toggle('on', i === cur); });
  }
  if (links.length) { window.addEventListener('scroll', onScroll, { passive: true }); onScroll(); }

  // ---------------------------------------------------------------- old single-page guide anchors -> new pages
  if (document.body.classList.contains('page-index') && location.hash) {
    var moved = { goal: 'emulator', setup: 'emulator', verilator: 'emulator', s1: 'emulator', s2: 'emulator', s3: 'emulator',
      s4: 'emulator', s5: 'emulator', s6: 'emulator', mods: 'optimize', mod1: 'optimize', mod2: 'optimize', mod3: 'optimize',
      limits: 'optimize', how: 'gpu', perf: 'optimize', 'perf-measure': 'optimize', 'perf-opt': 'optimize',
      'perf-limit': 'optimize', game: 'optimize', books: 'learn', ex: 'learn', ref: 'learn' };
    var h = location.hash.slice(1);
    if (moved[h] && !document.getElementById(h)) location.replace(moved[h] + '.html#' + h);
  }
})();
