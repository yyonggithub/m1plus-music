#!/usr/bin/env python3
"""Boundary guard for the fork-owned NetEase extension.

Shared/upstream-owned files may call the neutral extension API, never fork NetEase symbols, headers or UI
strings. Pre-existing upstream online-art/lyrics NetEase provider mentions stay untouched: only fork
extension identifiers and quoted UI keys are matched. Every shared-file match fails; there is no allow-list.
"""
import os, re, sys, tempfile
from pathlib import Path

TOOLS = os.path.dirname(os.path.abspath(__file__))
ROOT = Path(TOOLS).parent
if TOOLS not in sys.path: sys.path.insert(0, TOOLS)

ROOTS = ('patch', 'tools', 'test', 'docs')
SYMBOL_PATTERNS = tuple(re.compile(p) for p in (
    r'\b(?:neapi|neaudio|necode|necover|nedl|neexport|nelist|nelogin|nelyric|neparse|neplay|nequal|nequeue|nestream|netag)\b',
    r'\bne_[a-z][a-z0-9_]*\b',
    r'\bnemusic_\w*',
    r'\blvne(?!t\b)\w*',   # lvnet is the generic network test module
    r'\bACT_NEMUSIC\b',
    r'\bpod_open_ne\w*',
    r'\bNE_(?!SONG\b|TEXT\b)[A-Z0-9_]+\b',   # NE_SONG/NE_TEXT are upstream online-art test keys
    r'\bm1plus_ne(?!tservice|xtalbum)\w*',   # fork page keys (m1plus_netservice/nextalbum are upstream)
    r'\bm1plus_lupick\b',
))
UI_STRINGS = ('NetEase Cloud Music', 'NetEase likes are read-only', 'Scan with NetEase Cloud Music',
              'NetEase Settings', 'NetEase Cache')
# Quoted/backticked keys only: upstream comments mention the NetEase service prose, and manual prose names the page.
UI_PATTERNS = (re.compile(r'''["'`](?:''' + '|'.join(map(re.escape, UI_STRINGS)) + r''')["'`]'''),)
FORK_PATTERNS = SYMBOL_PATTERNS + UI_PATTERNS


def _is_fork(rel):
    if rel.startswith(('assets/', 'docs/superpowers/', 'patch/ext', 'patch/lvne', 'patch/streamtap')):
        return True
    if re.fullmatch(r'docs/modules/(?:netease|neexport|streamtap)\.md', rel):
        return True
    if re.fullmatch(r'patch/ne(?:api|audio|code|cover|dl|export|list|login|lyric|parse|play|queue|qual|stream|tag)\w*\.[ch]', rel):
        return True
    if re.fullmatch(r'test/pod/(?:lvne(?!t\b)\w*|ne(?:tease|export|play_audit|power|quality|queue)\w*)\.py', rel):
        return True
    return bool(re.fullmatch(r'tools/(?:ext_\w*|necode)\.py', rel))


def shared_files(root='.'):
    """Shared/upstream-owned source, tool and test files under root (fork paths excluded)."""
    root = Path(root)
    out = []
    for base in ROOTS:
        start = root / base
        if not start.is_dir(): continue
        for d, dirs, files in os.walk(start):
            dirs[:] = sorted(x for x in dirs if x != '__pycache__')
            for name in sorted(files):
                rel = (Path(d) / name).relative_to(root).as_posix()
                ext = os.path.splitext(name)[1]
                if ext in ('.c', '.h', '.py', '.md', '.inc') and not _is_fork(rel):
                    out.append(rel)
    return out


SHARED_FILES = tuple(shared_files(ROOT))


def violations(root='.'):
    """Return (relative path, line number, line text) for shared-file violations."""
    root = Path(root)
    found = []
    for rel in shared_files(root):
        patterns = UI_PATTERNS if rel.endswith('.md') else FORK_PATTERNS
        lines = (root / rel).read_text(encoding='utf-8', errors='replace').splitlines()
        for n, line in enumerate(lines, 1):
            if any(p.search(line) for p in patterns):
                found.append((rel, n, line.strip()))
    return found


def tests():
    def expect(name, cond):
        if not cond: raise AssertionError(name)

    with tempfile.TemporaryDirectory() as td:
        p = Path(td, 'patch/lvplay.c'); p.parent.mkdir(parents=True)
        p.write_text('static int f(void *rec) { return ne_rec_ours(rec); }\n')
        got = violations(td)
        expect('shared-file fork NetEase symbol is flagged',
               [(rel, n) for rel, n, _ in got] == [('patch/lvplay.c', 1)] and 'ne_rec_ours(rec)' in got[0][2])

    with tempfile.TemporaryDirectory() as td:
        for rel, text in (
                ('patch/uses.c', '#include "nequeue.h"\nstatic int f(void *r) { return ne_liked(r); }\n'),
                ('patch/consts.h', '#define SOME_FLAG NE_QUEUE_BUSY\n'),
                ('patch/values.inc', '#define SOME_VALUE NE_OK\n'),
                ('test/pod/lvnet.py', 'x = lvne_open()\n'),
                ('test/pod/shared.py', "KEYS = ('m1plus_nemusic',)\n")):
            p = Path(td, rel); p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text(text)
        got = violations(td)
        expect('shared nequeue include, ne_liked, NE_* constant, lvnet.py, .inc and page-key references are flagged',
               [(rel, n) for rel, n, _ in got] == [('patch/consts.h', 1), ('patch/uses.c', 1), ('patch/uses.c', 2),
                                                    ('patch/values.inc', 1), ('test/pod/lvnet.py', 1), ('test/pod/shared.py', 1)]
               and any('nequeue.h' in line for _, _, line in got))

    with tempfile.TemporaryDirectory() as td:
        pc = Path(td, 'patch/pcnet.c'); pc.parent.mkdir(parents=True)
        pc.write_text("/* NetEase's online-art service: NetEase Cloud Music covers and lyrics (pn_netease_take). */\n")
        i18n = Path(td, 'tools/pod_i18n.py'); i18n.parent.mkdir(parents=True)
        i18n.write_text("TEXT = [_t('NetEase', 'NetEase', 'NetEase')]\n")
        oa = Path(td, 'test/pod/onlineart.py'); oa.parent.mkdir(parents=True)
        oa.write_text("NE_SONG, NE_TEXT = 'https://music.163.com/api/search/get', 'https://music.163.com/api/song/media'\n")
        expect('upstream online-art NetEase mentions and keys are allowed', violations(td) == [])

    expect('live shared tree has no NetEase references without an allow-list',
           violations(ROOT) == [])


if __name__ == '__main__':
    bad = violations(ROOT)
    for path, line, text in bad: print(f'{path}:{line}: {text}')
    sys.exit(1 if bad else 0)
