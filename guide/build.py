#!/usr/bin/env python3
"""Build the bilingual guide: guide/src/*.html -> guide/*.html  (Python 3 standard library only).

    python3 guide/build.py           write the pages
    python3 guide/build.py --check   exit 1 if a page on disk is out of date (used by `make test`)

Source pages are plain HTML plus a few macros:

    <!--meta key: value ...-->               page metadata (title_zh, title_en, desc_zh, desc_en, scripts, toc: no)
    <bi> Chinese HTML \n||\n English HTML </bi>
                                             one bilingual block: shown as zh, en, or side by side
    ⟪中文¦English⟫                           inline pair (headings, table cells, captions)
    <pre data-lang="cpp"> raw code </pre>   escaped and highlighted here (cpp, verilog, sh, python, text)
    <!--@code path [lang=x] [lines=a-b] [fold="中文¦English"] [open]-->
                                             a file (or a line range) from the repository, with a link to GitHub
    <!--@diff old new [lang=x] [fold="中文¦English"]-->
                                             unified diff between two repository files

The generated pages are committed, so guide/*.html opens straight from disk without building.
"""
import difflib
import html
import pathlib
import re
import sys

GUIDE = pathlib.Path(__file__).resolve().parent
REPO = GUIDE.parent
SRC = GUIDE / "src"
GITHUB = "https://github.com/BriceLucifer/gpu-lab"
BLOB = GITHUB + "/blob/main/"

# navigation order: slug, short label zh, short label en
PAGES = [
    ("index", "首页", "Home"),
    ("gpu", "GPU 原理", "The GPU"),
    ("emulator", "写仿真器", "Emulator"),
    ("optimize", "改造优化", "Optimize"),
    ("fpga-gpu", "自研 GPU", "Own GPU"),
    ("nes", "NES 芯片", "NES chip"),
    ("learn", "阅读练习", "Learn"),
]

esc = html.escape

# ---------------------------------------------------------------- syntax highlighting
KEYWORDS = {
    "verilog": """module endmodule input output inout wire reg integer always assign begin end if else
        case endcase default posedge negedge localparam parameter function endfunction for signed
        initial generate endgenerate genvar""",
    "cpp": """auto bool break case char class const constexpr continue default delete do double else enum
        extern false float for if inline int long namespace new nullptr private public return short
        signed sizeof static struct switch template this true typedef typename unsigned using void
        volatile while uint8_t uint16_t uint32_t uint64_t int8_t int16_t int32_t int64_t size_t std""",
    "python": """and as assert break class continue def elif else except False finally for from if import
        in is lambda None not or pass raise return True try while with yield""",
    "sh": """if then else fi for do done case esac in while export set cd echo""",
}
KEYWORDS = {k: set(v.split()) for k, v in KEYWORDS.items()}
TOKENS = {
    "verilog": re.compile(
        r"(?P<c>//[^\n]*|/\*.*?\*/)|(?P<s>\"(?:\\.|[^\"\\\n])*\")"
        r"|(?P<n>\d*'s?[bodhBODH][0-9a-fA-FxXzZ_]+|\b\d[\d_]*\b)|(?P<p>`\w+|\$\w+)|(?P<w>[A-Za-z_]\w*)", re.S),
    "cpp": re.compile(
        r"(?P<c>//[^\n]*|/\*.*?\*/)|(?P<s>\"(?:\\.|[^\"\\\n])*\"|'(?:\\.|[^'\\\n])')|(?P<p>^[ \t]*#[ \t]*\w+)"
        r"|(?P<n>\b0[xX][0-9a-fA-F']+[uUlL]*\b|\b\d[\d']*(?:\.\d+)?(?:[eE][+-]?\d+)?[uUlLf]*\b)|(?P<w>[A-Za-z_]\w*)",
        re.S | re.M),
    "python": re.compile(
        r"(?P<c>#[^\n]*)|(?P<s>\"\"\".*?\"\"\"|\"(?:\\.|[^\"\\\n])*\"|'(?:\\.|[^'\\\n])*')"
        r"|(?P<n>\b\d+(?:\.\d+)?\b)|(?P<w>[A-Za-z_]\w*)", re.S),
    "sh": re.compile(r"(?P<c>(?:^|(?<=\s))#[^\n]*)|(?P<s>\"(?:\\.|[^\"\\])*\"|'[^']*')|(?P<w>[A-Za-z_]\w*)", re.M),
}


def highlight(code, lang):
    rx = TOKENS.get(lang)
    if rx is None:
        return esc(code, quote=False)
    kw = KEYWORDS.get(lang, set())
    out, pos = [], 0
    for m in rx.finditer(code):
        out.append(esc(code[pos:m.start()], quote=False))
        kind, text = m.lastgroup, m.group()
        if kind == "w":
            out.append(f'<span class="k">{esc(text, quote=False)}</span>' if text in kw else esc(text, quote=False))
        else:
            out.append(f'<span class="{kind}">{esc(text, quote=False)}</span>')
        pos = m.end()
    out.append(esc(code[pos:], quote=False))
    return "".join(out)


def lang_of(path):
    return {".v": "verilog", ".cpp": "cpp", ".h": "cpp", ".py": "python", ".sh": "sh"}.get(pathlib.Path(path).suffix, "text")


def pre_block(body_html, lang):
    return f'<pre class="code" data-lang="{lang}"><button class="copy" type="button">copy</button><code>{body_html}</code></pre>'


# ---------------------------------------------------------------- macros
def pair_inline(zh, en):
    return f'<span class="zh" lang="zh-CN">{zh}</span><span class="en" lang="en">{en}</span>'


def fold(inner, label, is_open=False, cls="code-fold"):
    zh, en = (label.split("¦") + [label])[:2]
    return f'<details class="{cls}"{" open" if is_open else ""}><summary>{pair_inline(zh, en)}</summary>{inner}</details>'


def parse_attrs(s):
    return {m.group(1): (m.group(3) if m.group(3) is not None else m.group(4) or "")
            for m in re.finditer(r'(\w+)(=(?:"([^"]*)"|(\S+)))?', s)}


def code_macro(m):
    args = m.group(1).split(None, 1)
    path = args[0]
    a = parse_attrs(args[1]) if len(args) > 1 else {}
    text = (REPO / path).read_text(encoding="utf-8")
    lang = a.get("lang") or lang_of(path)
    lines = text.split("\n")
    if text.endswith("\n"):
        lines = lines[:-1]
    first, last = 1, len(lines)
    if a.get("lines"):
        first, last = (int(x) for x in a["lines"].split("-"))
    body = "\n".join(lines[first - 1:last])
    anchor = f"#L{first}-L{last}" if a.get("lines") else ""
    rng = f" · L{first}–{last}" if a.get("lines") else f" · {len(lines)} lines"
    cap = f'<div class="codecap"><a href="{BLOB}{path}{anchor}">{esc(path)}</a><span>{rng}</span></div>'
    block = f'<div class="codefig">{cap}{pre_block(highlight(body, lang), lang)}</div>'
    if a.get("fold"):
        return fold(block, a["fold"], "open" in a)
    return block


def diff_macro(m):
    args = m.group(1).split(None, 2)
    old, new = args[0], args[1]
    a = parse_attrs(args[2]) if len(args) > 2 else {}
    lang = a.get("lang") or lang_of(new)
    ol = (REPO / old).read_text(encoding="utf-8").split("\n")
    nl = (REPO / new).read_text(encoding="utf-8").split("\n")
    rows, plus, minus = [], 0, 0
    for line in list(difflib.unified_diff(ol, nl, old, new, n=2, lineterm=""))[2:]:
        if line.startswith("@@"):
            rows.append(f'<span class="hunk">{esc(line)}</span>')
        elif line.startswith("+"):
            plus += 1
            rows.append(f'<span class="add">+{highlight(line[1:], lang)}</span>')
        elif line.startswith("-"):
            minus += 1
            rows.append(f'<span class="del">-{highlight(line[1:], lang)}</span>')
        else:
            rows.append(f'<span class="ctx"> {highlight(line[1:], lang)}</span>')
    cap = (f'<div class="codecap"><span>{esc(pathlib.Path(old).name)} → '
           f'<a href="{BLOB}{new}">{esc(pathlib.Path(new).name)}</a></span>'
           f'<span class="stat"><b class="plus">+{plus}</b> <b class="minus">−{minus}</b></span></div>')
    block = f'<div class="codefig diff">{cap}<pre class="code diffcode" data-lang="{lang}"><code>{"".join(rows)}</code></pre></div>'
    if a.get("fold"):
        return fold(block, a["fold"], "open" in a)
    return block


def bi_macro(m):
    cls = m.group(1) or ""
    zh, en = m.group(2).strip(), m.group(3).strip()
    return (f'<div class="bi{(" " + cls) if cls else ""}"><div class="zh" lang="zh-CN">{zh}</div>'
            f'<div class="en" lang="en">{en}</div></div>')


def render_content(src):
    # 1. protect <pre data-lang> blocks: escape + highlight their raw text
    stash = []

    def keep(m):
        lang = m.group(1)
        stash.append(pre_block(highlight(m.group(2).strip("\n"), lang), lang))
        return f"\x00{len(stash) - 1}\x00"

    src = re.sub(r'<pre data-lang="([\w-]+)">(.*?)</pre>', keep, src, flags=re.S)
    src = re.sub(r"<!--@code\s+(.*?)-->", lambda m: keep_html(stash, code_macro(m)), src)
    src = re.sub(r"<!--@diff\s+(.*?)-->", lambda m: keep_html(stash, diff_macro(m)), src)
    # 2. bilingual blocks and inline pairs
    src = re.sub(r'<bi(?: class="([^"]*)")?>(.*?)\n[ \t]*\|\|[ \t]*\n(.*?)</bi>', bi_macro, src, flags=re.S)
    src = re.sub(r"⟪(.*?)¦(.*?)⟫", lambda m: pair_inline(m.group(1), m.group(2)), src, flags=re.S)
    # 3. put code back
    return re.sub(r"\x00(\d+)\x00", lambda m: stash[int(m.group(1))], src)


def keep_html(stash, block):
    stash.append(block)
    return f"\x00{len(stash) - 1}\x00"


# ---------------------------------------------------------------- layout
def parse_meta(src):
    m = re.match(r"\s*<!--meta(.*?)-->", src, re.S)
    meta = {}
    if m:
        for line in m.group(1).strip().split("\n"):
            k, _, v = line.partition(":")
            meta[k.strip()] = v.strip()
        src = src[m.end():]
    return meta, src


def toc_of(content):
    items = []
    for m in re.finditer(r'<h([23])[^>]*\bid="([^"]+)"[^>]*>(.*?)</h\1>', content, re.S):
        level, hid, inner = m.groups()
        inner = re.sub(r"<(?!/?span)[^>]+>", "", inner)          # keep the zh/en spans only
        items.append(f'<a class="l{level}" href="#{hid}">{inner}</a>')
    return "\n".join(items)


def nav_html(slug):
    links = []
    for i, (s, zh, en) in enumerate(PAGES):
        num = f'<i>{i}</i>' if i else ""
        cur = ' aria-current="page"' if s == slug else ""
        links.append(f'<a href="{s}.html"{cur}>{num}{pair_inline(zh, en)}</a>')
    return "\n".join(links)


def pager_html(slug, titles):
    idx = [p[0] for p in PAGES].index(slug)
    out = []
    if idx > 0:
        s = PAGES[idx - 1][0]
        out.append(f'<a class="prev" href="{s}.html"><small>{pair_inline("上一章", "Previous")}</small>{titles[s]}</a>')
    else:
        out.append("<span></span>")
    if idx + 1 < len(PAGES):
        s = PAGES[idx + 1][0]
        out.append(f'<a class="next" href="{s}.html"><small>{pair_inline("下一章", "Next")}</small>{titles[s]}</a>')
    return f'<nav class="pager">{"".join(out)}</nav>'


EARLY_JS = (
    "(function(){var d=document.documentElement,l=null;try{l=new URLSearchParams(location.search).get('lang')"
    "||localStorage.getItem('lgl-lang')}catch(e){}if(!l)l=/^zh/i.test(navigator.language||'')?'zh':'en';"
    "if(['zh','en','both'].indexOf(l)<0)l='zh';d.setAttribute('data-lang',l);d.lang=l==='en'?'en':'zh-CN';})();"
)

LAYOUT = """<!doctype html>
<html lang="zh-CN" data-lang="zh" data-title-zh="{title_zh_attr}" data-title-en="{title_en_attr}">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>{title_en} · {title_zh} · linear-gpu-lab</title>
<meta name="description" content="{desc_en_attr}">
<meta property="og:title" content="{title_en_attr} · linear-gpu-lab">
<meta property="og:description" content="{desc_en_attr}">
<meta property="og:image" content="https://bricelucifer.github.io/gpu-lab/img/globe.gif">
<meta name="color-scheme" content="light dark">
<script>{early_js}</script>
<link rel="icon" href="assets/favicon.svg" type="image/svg+xml">
<link rel="stylesheet" href="assets/site.css">
</head>
<body class="page-{slug}">
<!-- generated by guide/build.py from guide/src/{slug}.html: edit the source, then run python3 guide/build.py -->
<header class="top">
  <a class="brand" href="index.html"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M3 20 12 4l9 16z"/><path d="M8 14h8M12 4v16" /></svg><b>linear-gpu-lab</b></a>
  <button class="menu" type="button" aria-label="menu">☰</button>
  <nav class="chapters">
{nav}
  </nav>
  <div class="langs" role="group" aria-label="language">
    <button type="button" data-set-lang="zh">中文</button><button type="button" data-set-lang="en">EN</button><button type="button" data-set-lang="both" title="中英对照 / side by side">对照</button>
  </div>
  <a class="gh" href="{github}" aria-label="GitHub"><svg viewBox="0 0 16 16" aria-hidden="true"><path d="M8 0C3.58 0 0 3.58 0 8c0 3.54 2.29 6.53 5.47 7.59.4.07.55-.17.55-.38 0-.19-.01-.82-.01-1.49-2.01.37-2.53-.49-2.69-.94-.09-.23-.48-.94-.82-1.13-.28-.15-.68-.52-.01-.53.63-.01 1.08.58 1.23.82.72 1.21 1.87.87 2.33.66.07-.52.28-.87.51-1.07-1.78-.2-3.64-.89-3.64-3.95 0-.87.31-1.59.82-2.15-.08-.2-.36-1.02.08-2.12 0 0 .67-.21 2.2.82.64-.18 1.32-.27 2-.27.68 0 1.36.09 2 .27 1.53-1.04 2.2-.82 2.2-.82.44 1.1.16 1.92.08 2.12.51.56.82 1.27.82 2.15 0 3.07-1.87 3.75-3.65 3.95.29.25.54.73.54 1.48 0 1.07-.01 1.93-.01 2.2 0 .21.15.46.55.38A8.013 8.013 0 0016 8c0-4.42-3.58-8-8-8z"/></svg></a>
</header>
<div class="layout{layout_cls}">
<aside class="toc"><div class="toc-in"><p class="toc-h">{toc_title}</p>
{toc}
</div></aside>
<main id="main">
{content}
{pager}
</main>
</div>
<footer class="foot">
<p>{foot}</p>
</footer>
<script src="assets/site.js"></script>
{scripts}
</body>
</html>
"""


def build_page(slug, titles):
    src = (SRC / f"{slug}.html").read_text(encoding="utf-8")
    meta, src = parse_meta(src)
    content = render_content(src)
    toc = "" if meta.get("toc") == "no" else toc_of(content)
    scripts = "\n".join(f'<script src="assets/{s}"></script>' for s in meta.get("scripts", "").split() if s)
    foot = pair_inline(
        f'linear-gpu-lab · 代码与文档 Apache-2.0 · TinyGPU v2 原作者 Matt Pongsagon · '
        f'<a href="{GITHUB}">GitHub</a> · 本页由 <code>guide/build.py</code> 生成',
        f'linear-gpu-lab · code and docs Apache-2.0 · TinyGPU v2 by Matt Pongsagon · '
        f'<a href="{GITHUB}">GitHub</a> · page generated by <code>guide/build.py</code>')
    return LAYOUT.format(
        slug=slug,
        title_zh_attr=esc(meta.get("title_zh", "")), title_en_attr=esc(meta.get("title_en", "")),
        title_zh=esc(meta.get("title_zh", "")), title_en=esc(meta.get("title_en", "")),
        desc_en_attr=esc(meta.get("desc_en", "")),
        early_js=EARLY_JS, nav=nav_html(slug), github=GITHUB,
        layout_cls=" no-toc" if not toc else "",
        toc_title=pair_inline("本页目录", "On this page"), toc=toc,
        content=content, pager=pager_html(slug, titles), foot=foot, scripts=scripts)


def main():
    check = "--check" in sys.argv
    titles = {}
    for slug, _, _ in PAGES:
        meta, _ = parse_meta((SRC / f"{slug}.html").read_text(encoding="utf-8"))
        titles[slug] = pair_inline(meta.get("title_zh", slug), meta.get("title_en", slug))
    stale = []
    for slug, _, _ in PAGES:
        out = GUIDE / f"{slug}.html"
        page = build_page(slug, titles)
        if check:
            if not out.exists() or out.read_text(encoding="utf-8") != page:
                stale.append(out.name)
        else:
            out.write_text(page, encoding="utf-8")
            print(f"wrote guide/{out.name} ({len(page) // 1024} KB)")
    if check:
        if stale:
            print("out of date (run python3 guide/build.py):", " ".join(stale))
            sys.exit(1)
        print(f"guide: all {len(PAGES)} pages up to date")


if __name__ == "__main__":
    main()
