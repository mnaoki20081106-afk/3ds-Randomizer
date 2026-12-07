# テスト用: 初代（YKWrandomizer の YW1）の表の形をまねた本体 fa と更新データ fa を作る。中身は作った値で、ゲームのデータではない
# 使い方: python3 make_yw1.py base.fa update.fa [bad]   （bad: chara_param の値を 1 つ減らす = 形の違う版）
import struct, sys, zlib
def u32(v): return struct.pack('<I', v & 0xffffffff)
def f32(v): return struct.pack('<f', v)

def cfg(entries):
    # entries: (名前, [値]) 。値は int / float / str（Shift-JIS で文字の表へ）
    body = b''; keys = []; strings = b''
    for name, vals in entries:
        if name not in keys: keys.append(name)
        types = bytearray((len(vals) + 3) // 4)
        enc = b''
        for k, v in enumerate(vals):
            t = 2 if isinstance(v, float) else 0 if isinstance(v, str) else 1
            types[k // 4] |= t << (k % 4 * 2)
            if isinstance(v, str): enc += u32(len(strings)); strings += v.encode('cp932') + b'\0'
            else: enc += f32(v) if isinstance(v, float) else u32(v)
        e = u32(zlib.crc32(name.encode())) + bytes([len(vals)]) + bytes(types)
        while (16 + len(body) + len(e)) % 4: e += b'\xff'
        body += e + enc
    while (16 + len(body)) % 16: body += b'\xff'
    soff = 16 + len(body)
    out = u32(len(entries)) + u32(soff) + u32(len(strings)) + u32(1) + body + strings
    while len(out) % 16: out += b'\0'
    kn = b''; kt = b''
    for k in keys: kt += u32(zlib.crc32(k.encode())) + u32(len(kn)); kn += k.encode() + b'\0'
    return out + u32(0) + u32(len(keys)) + u32(16 + len(kt)) + u32(len(kn)) + kt + kn

def block(name, rows, child=None):
    child = child or name
    return [(name + '_BEGIN', [len(rows)])] + [(child, r) for r in rows] + [(name + '_END', [])]

bad = len(sys.argv) > 3 and sys.argv[3] == 'bad'

# 妖怪 16 体: 0〜11 仲間にできる / 12 レジェンド / 13 固定（kYW1 の statics にある番号）/ 14 ボス / 15 図鑑に無い
N = 16
pid = [0x10000 + i for i in range(N)]
bid = [0x20000 + i for i in range(N)]
STATIC = 0x910D0C8D   # YkwTables の kYW1_statics にある番号（下で確かめる）
pid[13] = STATIC
bid[0] = 0x871F067C   # FixYokai で ランク E になる
ITEM = [0x30000 + i for i in range(6)]
KEY = 0x3FFFF         # 大事なもの（アイテムの表に無い）
params = []
for i in range(N):
    scout = 0 if i in (12, 13, 14) else 0x1234
    tribe = 9 if i == 14 else 1 + i % 8
    show = 0 if i == 15 else 1
    pct = [0, 0, 0, 0] if i == 3 else [50, 20, 20, 10]   # 日本版は整数の欄
    v = [pid[i], bid[i], tribe, 30 + i, 20, 21, 22, 23, 0,
         0xA1, pct[0], 0xA2, pct[1], 0xA3, pct[2], 0xA4, pct[3], 0,
         1, 1, 1, 1, 0.5 if i % 2 else 1, 1,   # 日本版と同じく、整数で書ける値は整数の欄（0.5 は小数）
         0xA5, 0, 0, scout, 0xA6, 0 if i == 1 else 40, 0 if i == 1 else 60,
         ITEM[0] if i != 2 else KEY, 10, 0, 5, 0, 0, 1, 2, 3, 4, 5, 2, 0, 0, 0, 0, 0,
         0 if i == 4 else (1 if i == 6 else -1), i, show]
    if bad and i == 0: v = v[:50]
    params.append(v)
evolves = [[20, pid[5]], [25, pid[7]]]   # 4 → 5 / 6 → 7
chara_param = cfg(block('CHARA_PARAM_INFO', params) + block('CHARA_EVOLVE_INFO', evolves))
bases = []
for i in range(N):
    bases.append([bid[i], 0, i, 0, 0x40000 + i, 0, 0, 0, 0, 0, 0, i % 6, 0, 1 if i == 12 else 0] + [0] * 10)
chara_base = cfg([('CHARA_BASE_INFO_BEGIN', [0]), ('CHARA_BASE_INFO_END', [])] + block('CHARA_BASE_YOKAI_INFO', bases))
items = cfg(block('ITEM_EQUIPMENT', [[ITEM[k], 0x70000 + k, 0, 0, 0, 0, 99, 1, 1, 0, 5, 100 * (k + 1), 0, 0, 0] for k in range(3)]) +
            block('ITEM_CONSUME', [[ITEM[k], 0x70000 + k, 0, 0, 0, 0, 99, 1, 1, 0, 5, 0 if k == 5 else 30, 0, 0, 0] for k in range(3, 6)]) +
            block('ITEM_IMPORTANT', [[KEY, 0x7FFFF, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0]]))
combine = cfg(block('COMBINE_INFO', [[0, pid[8], 1, ITEM[1], 0, pid[9], 0xC1], [0, pid[10], 0, pid[11], 0, pid[1], 0xC2],
                                     [1, ITEM[0], 1, ITEM[1], 1, ITEM[2], 0xC3]]))
legend = cfg(block('LEGEND_DATA_CONFIG', [[0xD1, pid[12]] + [pid[0], 0] * 8 + [8]]))
common_enc = cfg(block('ENCOUNT_TABLE', [[0xE1, 0, 1]]) + block('ENCOUNT_CHARA', [[pid[13], 10, 0, 0, 0, 0, 0], [pid[2], 8, 0, 0, 0, 0, 0]]))
capsule = cfg(block('CAPSULE_CONFIG_INFO', [[0xF1, 0, pid[3], 0, 0, 0, 0, 0, 0, 0, 0], [0xF2, 0, ITEM[4], 0, 0, 0, 0, 0, 0, 0, 0],
                                            [0xF3, 0, KEY, 0, 0, 0, 0, 0, 0, 0, 0]]))
def enc(ids): return cfg(block('ENCOUNT_TABLE', [[0xE2, 0, 1]]) + block('ENCOUNT_CHARA', [[p, 10, 0, 0, 0, 0, 0] for p in ids]))
def tbox(ids): return cfg(block('ITABLE_DATA_MORE', [[x, 1, 100, 0, 0] for x in ids]))
def shop(ids): return cfg(block('SHOP_CONFIG_INFO', [[0x50 + k, x, 0 if x == KEY else 100, 0, 0, 0, 0, 0, 0, 0, 0] for k, x in enumerate(ids)]))

# 日本語の名前（テスト用に作った文字。ゲームの文字ではない）
src = open(__file__.rsplit('/', 1)[0] + '/../Sources/core/YkwTables.cpp').read()
def ykw_ids(name):
    b = src[src.index('kYW1_%s[] = {' % name):]
    return [int(x, 16) for x in __import__('re').findall(r'\{0x([0-9A-Fa-f]+)u', b[:b.index('};')])]
cmds = [x for t in ('attacks', 'techniques', 'inspirits', 'soultimates') for x in ykw_ids(t)]
skills = ykw_ids('skills')
def noun(tid, name): return ('NOUN_INFO', [tid, 0, 0, 0, 0, name, 0])
def text(nouns): return cfg(block('TEXT_INFO', [[7, 0, 'ちがう']]) + block('NOUN_INFO', [list(n[1]) for n in nouns]))
chara_text = text([noun(0x40000 + i, '[妖/よう]怪%d' % i) for i in range(N)])
skill_text = text([noun(0x50000 + j, 'わざ%d' % j) for j in range(len(cmds))])
ability_text = text([noun(0x60000 + j, 'スキル%d' % j) for j in range(len(skills))])
item_text = text([noun(0x70000 + k, 'アイテム%d' % k) for k in range(6)] + [noun(0x7FFFF, 'だいじなもの')])
battle_command = cfg(block('BATTLE_COMMAND_INFO', [[c, 0x50000 + j] + [0] * 31 for j, c in enumerate(cmds)]))
chara_ability = cfg(block('CHARA_ABILITY_CONFIG_INFO', [[c, 0x60000 + j, 0, 0, 0] for j, c in enumerate(skills)]))

base = {
    'data/res/text/chara_text_ja.cfg.bin': chara_text,
    'data/res/text/chara_text_en.cfg.bin': b'EN',   # _ja の方を使う
    'data/res/text/skill_text_ja.cfg.bin': skill_text,
    'data/res/text/chara_ability_text_ja.cfg.bin': ability_text,
    'data/res/text/item_text_ja.cfg.bin': item_text,
    'data/res/battle/battle_command_0.02.cfg.bin': battle_command,
    'data/res/battle/battle_command_config.cfg.bin': b'CONFIG',   # 使わない
    'data/res/character/chara_ability_0.03.cfg.bin': chara_ability,
    'data/res/character/chara_param_0.02.cfg.bin': chara_param,
    'data/res/character/chara_param_0.01.cfg.bin': b'OLD',   # 古い版（使わない）
    'data/res/character/chara_base_0.04j.cfg.bin': chara_base,
    'data/res/item/item_config_0.05d.cfg.bin': items,
    'data/res/shop/combine_config_0.01.cfg.bin': combine,
    'data/res/legend/legend_config_0.01.cfg.bin': legend,
    'data/res/battle/common_enc_0.01.cfg.bin': common_enc,
    'data/res/capsule/capsule_config_0.01.cfg.bin': capsule,
    'data/res/map/t101d01/t101d01_enc_0.01.cfg.bin': enc([pid[0], pid[1], pid[13], pid[2]]),
    'data/res/map/t101d01/t101d01_enc_pos.cfg.bin': b'POS',
    'data/res/map/t101d01/t101d01_tbox.cfg.bin': tbox([ITEM[0], KEY]),
    'data/res/map/t101d03/t101d03_enc_0.01.cfg.bin': enc([pid[k % 4] for k in range(10)]),
    'data/res/map/t102g00/t102g00_enc_0.01.cfg.bin': enc([pid[3]] * 3),
    'data/res/shop/shop_shpN001.cfg.bin': shop([ITEM[0], ITEM[3], KEY]),
    'data/res/shop/shop_shpN007_0.01.cfg.bin': shop([ITEM[1], ITEM[2]]),
    'data/res/other.bin': b'X' * 1000,
}
update = {
    'data/res/map/t102g00/t102g00_enc_0.01.cfg.bin': enc([pid[3], pid[4], pid[5], pid[6], pid[7]]),   # 更新データの方が使われる
    'data/res/upd.bin': b'UPD',
}

def arc0(files, path):
    def crc(s): return zlib.crc32(s.encode('shift_jis')) & 0xffffffff
    def none(b): n = len(b); return bytes([(n << 3) & 0xff, (n >> 5) & 0xff, (n >> 13) & 0xff, (n >> 21) & 0xff]) + b
    dirs = {}
    for p in files:
        d = p[:p.rfind('/') + 1]; dirs.setdefault(d, []).append(p[len(d):])
    names = bytearray(); dent = []; fent = []; data = bytearray(); fidx = 0
    for d in sorted(dirs):
        dn = d.encode() + b'\0'; start = len(names); names += dn
        fl = sorted(dirs[d]); local = []; noff = 0
        for f in fl:
            nb = f.encode() + b'\0'; names += nb; c = files[d + f]
            local.append((crc(f), noff, len(data), len(c))); noff += len(nb); data += c
            while len(data) % 4: data.append(0)
        dent.append((crc(d) or 0xffffffff, 0, 0, fidx, len(fl), start + len(dn), start)); fidx += len(fl); fent += sorted(local)
    dent.sort()
    blocks = [none(b''.join(struct.pack('<IHhHhii', *e) for e in dent)), none(b''.join(struct.pack('<I', e[0]) for e in dent)),
              none(b''.join(struct.pack('<IIII', *e) for e in fent)), none(bytes(names))]
    body = bytearray(); offs = []
    for b in blocks:
        offs.append(0x48 + len(body)); body += b + b'\0' * ((-len(b)) % 4)
    offs.append(0x48 + len(body))
    hdr = struct.pack('<IiiiiihhiiiIIIIiiIi', 0x30435241, *offs, len(dent), len(dent), len(fent), 0, 0, 0, 0, 0, 0, len(dent), len(fent), 0, 0)
    open(path, 'wb').write(hdr + body + data)

assert '{0x%08Xu' % STATIC in src[src.index('kYW1_statics[]'):src.index('kYW1_tribes[]')], 'STATIC は kYW1_statics の番号にする'
arc0(base, sys.argv[1])
arc0(update, sys.argv[2])
