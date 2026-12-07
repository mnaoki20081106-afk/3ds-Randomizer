#!/usr/bin/env python3
# YKWrandomizer（Tiniifan, MIT）の Common/*.cs から、YW1・YW3 の表を Sources/core/YkwTables.cpp に書き出す
# 使い方: python3 tools/gen/gen_ykw_tables.py <YKWrandomizer の "Yokai Watch" フォルダ> Sources/core/YkwTables.cpp
import re, sys
src, out = sys.argv[1], sys.argv[2]

def block(path, key):
    t = open(f'{src}/Common/{path}', encoding='utf-8-sig').read()
    m = re.search(r'\b' + key + r'\s*=\s*new[^{]*\{', t)
    if not m: return None
    i, depth = m.end(), 1
    while depth:
        if t[i] == '{': depth += 1
        elif t[i] == '}': depth -= 1
        i += 1
    return t[m.end():i - 1]

def num(s):
    s = s.strip()
    m = re.match(r'unchecked\s*\(\s*\(int\)\s*(.+?)\s*\)$', s)
    if m: s = m.group(1)
    return int(s, 16) & 0xffffffff if s.lower().startswith('0x') else int(s) & 0xffffffff

def idnames(path, key):
    b = block(path, key)
    if b is None: return []
    return [(num(a), n) for a, n in re.findall(r'\{\s*((?:unchecked\s*\(\(int\))?\s*0[xX][0-9A-Fa-f]+\)?|\d+)\s*,\s*"((?:[^"\\]|\\.)*)"\s*\}', b)]

def idints(path, key):
    b = block(path, key)
    return [(num(a), int(v)) for a, v in re.findall(r'\{\s*(unchecked\s*\(\(int\)\s*0[xX][0-9A-Fa-f]+\)|0[xX][0-9A-Fa-f]+|\d+)\s*,\s*(-?\d+)\s*\}', b)]

def actions(key):
    b = block('Battles/ActionPercentages.cs', key)
    return re.findall(r'\(\s*([\d.]+)f?\s*,\s*([\d.]+)f?\s*,\s*([\d.]+)f?\s*,\s*([\d.]+)f?\s*\)', b)

def cstr(s): return '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'

lines = ['// 生成: tools/gen/gen_ykw_tables.py（YKWrandomizer の Common/*.cs から。英語名はログ用）', '#include "YkwTables.hpp"', '', 'namespace rnd {', 'namespace ykw {', 'namespace {']
games = {}
for g, bt in (('YW1', None), ('YW3', 'YW3BT')):
    parts = {}
    for name, path, key in (('attacks', 'Moveset/Attacks.cs', g), ('techniques', 'Moveset/Techniques.cs', g), ('inspirits', 'Moveset/Inspirits.cs', g),
                            ('soultimates', 'Moveset/Soultimates.cs', g), ('skills', 'Moveset/Skills.cs', g), ('statics', 'Yokais/StaticYokais.cs', g),
                            ('tribes', 'Type/Tribes.cs', g), ('foods', 'Type/FoodsType.cs', g), ('scoutables', 'Type/ScoutablesType.cs', g)):
        rows = idnames(path, key)
        parts[name] = rows
        lines.append(f'const IdName k{g}_{name}[] = {{')
        lines += [f'    {{0x{a:08X}u, {cstr(n)}}},' for a, n in rows] or ['    {0, nullptr},']
        lines.append('};')
    if bt:
        for name, path in (('bt_attacks', 'Moveset/Attacks.cs'), ('bt_soultimates', 'Moveset/Soultimates.cs'), ('bt_skills', 'Moveset/Skills.cs')):
            rows = idnames(path, bt)
            parts[name] = rows
            lines.append(f'const IdName k{g}_{name}[] = {{')
            lines += [f'    {{0x{a:08X}u, {cstr(n)}}},' for a, n in rows]
            lines.append('};')
    boss = idints('Battles/BossBattles.cs', g)
    parts['boss'] = boss
    lines.append(f'const IdInt k{g}_boss[] = {{')
    lines += [f'    {{0x{a:08X}u, {v}}},' for a, v in boss]
    lines.append('};')
    act = actions(g)
    parts['actions'] = act
    lines.append(f'const Action k{g}_actions[] = {{')
    lines += [f'    {{{float(a)}f, {float(b)}f, {float(c)}f, {float(d)}f}},' for a, b, c, d in act]
    lines.append('};')
    games[g] = parts
lines += ['} // namespace', '']
for g, p in games.items():
    def ref(n): return f'k{g}_{n}, {len(p[n])}' if n in p else 'nullptr, 0'
    lines.append(f'const GameTables k{g} = {{')
    for n in ('attacks', 'techniques', 'inspirits', 'soultimates', 'skills', 'statics', 'tribes', 'foods', 'scoutables', 'bt_attacks', 'bt_soultimates', 'bt_skills', 'boss', 'actions'):
        lines.append(f'    {ref(n)},')
    lines.append('};')
    print(g, {k: len(v) for k, v in p.items()}, file=sys.stderr)
lines += ['} // namespace ykw', '} // namespace rnd', '']
open(out, 'w', encoding='utf-8').write('\n'.join(lines))
