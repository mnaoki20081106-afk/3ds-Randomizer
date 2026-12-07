# テスト用: 真打の表の形をまねた本体 fa（約 100MB）と更新データ fa（約 15MB）を作る
# 表は小さいが、マップの pck を 120 個（その場で書き換えるファイル、計 40MB ほど）と、埋め草のファイルを足して実機に近い大きさにする
import struct, sys, zlib, random
sys.path.insert(0, __file__.rsplit('/', 1)[0])
TT = 4294902017
def u32(*v): return b''.join(struct.pack('<I', x & 0xffffffff) for x in v)
def table(magic, entries, end=None, skip8=True, extra=b''):
    body = u32(0, 0, 0, 0)
    body += u32(magic, TT, len(entries)) if skip8 else u32(magic, 0, 0, len(entries))
    body += b''.join(entries)
    if end is not None: body += u32(end)
    while len(body) % 16: body += b'\0'
    soff = len(body)
    body += b'STRINGS-' + extra
    return u32(len(entries) + 5, soff) + body[8:]

# 妖怪: 8 体（スカウト可 6・固定 1・ボス 1）
# ParamID は名前表にあるもの（Fidgephant / Brushido を含む）
ids = [0xC16DAFA4, 0xAA720DA6, 0x11111111, 0x22222222, 0x33333333, 0x44444444, 0x55555555, 0x66666666]
scout = [1, 1, 1, 1, 1, 1, 0, 0]
tribe = [1, 2, 3, 4, 5, 6, 7, 9]
params, bases = [], []
for i, pid in enumerate(ids):
    e = bytearray(232)
    struct.pack_into('<II', e, 20, pid, 0x1000 + i)
    struct.pack_into('<5i', e, 28, *[10 + i] * 5); struct.pack_into('<5i', e, 48, *[100 + i] * 5)
    # 項目の頭: CRC・値の数 53・種類（全部 整数 = 01）。最後の 1 バイトは 1 つ分だけ
    struct.pack_into('<IB', e, 0, 0x12345678, 53); e[5:18] = b'\x55' * 13; e[18] = 0x01
    struct.pack_into('<6I', e, 108, 1, 1, 1, 1, 1, 1)
    struct.pack_into('<I', e, 144, 6636337 if scout[i] else 0)
    struct.pack_into('<ii', e, 152, 100, 100)
    struct.pack_into('<i', e, 212, 0 if i == 2 else -1)   # 3 体目が進化 0 番の元
    params.append(bytes(e))
    b = bytearray(120)
    struct.pack_into('<I', b, 12, 0x1000 + i); struct.pack_into('<i', b, 68, 2); struct.pack_into('<i', b, 108, tribe[i])
    if i < 6: struct.pack_into('<I', b, 28, 0x2000 + i)   # 名前の番号（7 体目は 0 = 名前なし。英語か番号になる）
    bases.append(bytes(b))
evo = u32(340312303, 4294903042, 15, ids[3])
cp = table(4008683570, params)
# chara_param は 妖怪表 → 進化表 → 終わりの印 → 文字列
body = u32(0, 0, 0, 0) + u32(4008683570, TT, len(params)) + b''.join(params) + u32(1281458635, TT, 1) + evo + u32(2318970824)
while len(body) % 16: body += b'\0'
soff = len(body); body += b'PARAM-STRINGS'
chara_param = u32(len(params) + 1 + 5, soff) + body[8:]
chara_base = table(1986558032, bases)
combine = table(2650412566, [u32(4191223311, 4283782408, 0, ids[4], 0, ids[5], 0, ids[0], 7, 0)], end=2035329514)
legend = table(2204063168, [u32(1724390634, 1431655700, 4294923605, 1, ids[0]) + u32(*[ids[1], 0] * 8) + u32(8, 0)], end=3493595810)
soul = u32(0, 0, 0, 0, 1768302969, 0, 2) + u32(653726296, 1, ids[2]) + u32(3733384906, 0) + u32(653726296, 1, ids[3]) + u32(3733384906, 0)
common_enc = table(1559804644, [u32(0, 0, ids[6], 20) + bytes(20), u32(0, 0, ids[2], 0) + bytes(20)], end=3462745847)
item = 3503128323   # Melon Seeds（アイテム表にある）
capsule = table(1586445965, [bytes(16) + u32(ids[2]) + bytes(32), bytes(16) + u32(item) + bytes(32)])
quest = u32(0, 0, 0, 0, 592331920, 4294907139, 2, 1027456556, 592331920, 4294907139, 3, item)
territory = bytes(700)

# ---- 日本語の名前（テスト用に作った文字。ゲームの文字ではない） ----
import re
def cfg(entries):
    # Level-5 の cfg.bin: entries は (項目名, [値]) 。値は int / str（Shift-JIS で文字の表へ）/ None
    body, strs, keys = b'', b'', []
    for name, vals in entries:
        if name not in keys: keys.append(name)
        types = bytearray((len(vals) + 3) // 4)
        enc = b''
        for k, v in enumerate(vals):
            t = 1 if isinstance(v, int) else 0
            types[k // 4] |= t << (k % 4 * 2)
            if isinstance(v, int): enc += u32(v)
            elif v is None: enc += u32(0xffffffff)
            else: enc += u32(len(strs)); strs += v.encode('cp932') + b'\0'
        e = u32(zlib.crc32(name.encode())) + bytes([len(vals)]) + bytes(types)
        while (16 + len(body) + len(e)) % 4: e += b'\0'
        body += e + enc
    soff = 16 + len(body)
    while soff % 16: body += b'\0'; soff += 1
    out = u32(len(entries), soff, len(strs), 0) + body + strs
    while len(out) % 16: out += b'\0'
    kn = b''; kt = b''
    for k in keys: kt += u32(zlib.crc32(k.encode()), len(kn)); kn += k.encode() + b'\0'
    return out + u32(0, len(keys), 16 + len(kt), len(kn)) + kt + kn
def noun(tid, name): return ('NOUN_INFO', [tid, 0, None, None, None, name, None])
def text(nouns):
    return cfg([('TEXT_INFO_BEGIN', [1]), ('TEXT_INFO', [7, 0, 'ちがう']), ('TEXT_INFO_END', []), ('NOUN_INFO_BEGIN', [len(nouns)])] + nouns + [('NOUN_INFO_END', [])])
def exe_ids(table):
    src = open(__file__.rsplit('/', 1)[0] + '/../Sources/core/Yw2Tables.cpp').read()
    b = src[src.index('const IdName %s[] = {' % table):]
    return [int(x, 16) for x in re.findall(r'\{0x([0-9A-Fa-f]+)u', b[:b.index('};')])]
yokai_names = ['[武/ぶ]士ニャン', '筆ノ介', 'ｶﾀｶﾅ妖怪', 'ほし★', 'まる…', '[大/おお][妖/よう]怪']
chara_text_base = text([noun(0x2000 + i, n) for i, n in enumerate(yokai_names)] + [('NOUN_INFO', [0x2000, 1, None, None, None, 'ぶしニャンたち', None])])
chara_text_upd = text([noun(0x2000 + i, n + ('改' if i == 1 else '')) for i, n in enumerate(yokai_names)])   # 更新データの名前が使われる
cmd_ids = [x for t in ('kAttacks', 'kTechniques', 'kInspirits', 'kSoultimates') for x in exe_ids(t)]
unnamed_cmd = exe_ids('kInspirits')[0]   # 実物と同じく名前の番号 0 のとりつき → 英語名
battle_command = cfg([('BATTLE_COMMAND_INFO', [c, 0 if c == unnamed_cmd else 0x30000 + j, 2, 5]) for j, c in enumerate(cmd_ids)])
skill_text = text([noun(0x30000 + j, '[技/わざ]%d' % j) for j in range(len(cmd_ids))])
skill_ids = exe_ids('kSkills')
chara_ability = cfg([('CHARA_ABILITY_CONFIG_INFO', [c, 0x40000 + j]) for j, c in enumerate(skill_ids)])
ability_text = text([noun(0x40000 + j, 'スキル%d' % j) for j in range(len(skill_ids) - 1)])   # 最後のスキルは文字が無い → 英語名
item_ids = exe_ids('kItems')
item_config = cfg([('ITEM_INDEX_BEGIN', [1])] + [('ITEM_INDEX', [c, 0x5FFFF]) for c in item_ids] + [('ITEM_INDEX_END', [])] +
                  [('ITEM_CONSUME', [c, 0x50000 + j, 3]) for j, c in enumerate(item_ids)] + [('ITEM_EQUIP_COND', [item_ids[0], 0x5FFFF])])
item_text = text([noun(0x50000 + j, 'アイテム%d' % j) for j in range(len(item_ids))] + [noun(0x5FFFF, 'まちがい')])
def shop(n): return table(1828454938, [bytes(12) + u32(item, 50) + bytes(32)] * n, skip8=False) + bytes(300)
# マップの pck（XPCK）: 野生の表と宝箱
def xpck(files):
    names = b''; ents = []; data = b''
    for name, content in files:
        off = len(data); data += content
        while len(data) % 4: data += b'\0'
        ents.append((zlib.crc32(name.encode()), len(names), off >> 2, len(content)))
        names += name.encode() + b'\0'
    nb = bytes([(len(names) << 3) & 0xff, (len(names) >> 5) & 0xff, (len(names) >> 13) & 0xff, (len(names) >> 21) & 0xff]) + names
    while len(nb) % 4: nb += b'\0'
    info = 0x14; nameoff = info + 12 * len(ents); dataoff = nameoff + len(nb)
    hdr = b'XPCK' + bytes([len(ents) & 0xff, len(ents) >> 8]) + struct.pack('<HHHHHI', info >> 2, nameoff >> 2, dataoff >> 2, (12 * len(ents)) >> 2, len(nb) >> 2, len(data) >> 2)
    e = b''.join(struct.pack('<IHHHBB', c, no, o & 0xffff, s & 0xffff, o >> 16, s >> 16) for c, no, o, s in ents)
    return hdr + e + nb + data
wild = table(1559804644, [u32(0, 0, ids[k % 6], 10) + bytes(20) for k in range(8)], end=3462745847)
tbox = table(2299176638, [u32(0, 0, item, 1, 1, 0, 0)] * 3)
pck = xpck([('t101d01_enc_0.03a.cfg.bin', wild), ('t101d01_tbox.cfg.bin', tbox), ('other.bin', b'OTHER' * 10)])
t131 = bytes(10200)

base_files = {
    'data/res/character/chara_param_0.03a.cfg.bin': chara_param,
    'data/res/character/chara_base_0.04c.cfg.bin': chara_base,
    'data/res/character/legend_config_0.01b.cfg.bin': legend,
    'data/res/shop/combine_config.cfg.bin': combine,
    'data/res/skill/soul_config_0.04b.cfg.bin': soul,
    'data/res/battle/common_enc_0.03a.cfg.bin': common_enc,
    'data/res/capsule/capsule_config_0.03.cfg.bin': capsule,
    'data/res/quest/quest_config_0.06b.cfg.bin': quest,
    'data/res/map/territory_0.01j.cfg.bin': territory,
    'data/res/shop/shop_shpN024.cfg.bin': shop(2),
    'data/res/shop/shop_shpN024_0.01n.cfg.bin': shop(3),
    'data/res/shop/shop_big.cfg.bin': bytes((i * 7) & 0xff for i in range(80003)),   # 保存の塊の境目を試す（ショップとしては読まない）
    'data/res/map/t101d01/t101d01.pck': b'OLD-PCK',   # 更新データ側が新しい
    'data/res/map/t131g00/t131g00.pck': t131,
    'data/res/text/chara_text_ja.cfg.bin': chara_text_base,
    'data/res/text/skill_text_ja.cfg.bin': skill_text,
    'data/res/text/chara_ability_text_ja.cfg.bin': ability_text,
    'data/res/text/item_text_ja.cfg.bin': item_text,
    'data/res/battle/battle_command_0.04d.cfg.bin': battle_command,
    'data/res/skill/chara_ability_0.04b.cfg.bin': chara_ability,
    'data/res/item/item_config_0.04b.cfg.bin': item_config,
    'data/big.bin': bytes(range(256)) * 4000,
    'data/res/map/common/common_obj.bin': b'COMMON' * 20,   # 実物と同じく、フォルダ名と同じ .pck が無いマップのフォルダ
}
# ---- 大きさを実機に近づける ----
rng = random.Random(20241106)
def filler(n):
    # 半分は乱数（縮まない）、半分は繰り返し
    return rng.randbytes(n) if rng.random() < 0.5 else (bytes(rng.randrange(256) for _ in range(64)) * (n // 64 + 1))[:n]
maps = ['m%03dd%02d' % (k // 4, k % 4) for k in range(120)]
def map_pck(m, salt):
    w = table(1559804644, [u32(0, 0, ids[(k + salt) % 6], 10 + k) + bytes(20) for k in range(rng.randrange(4, 12))], end=3462745847)
    t = table(2299176638, [u32(0, 0, item, 1 + k, 1, 0, 0) for k in range(rng.randrange(1, 6))])
    return xpck([('a.bin', filler(rng.randrange(20000, 200000))), (m + '_enc_0.03a.cfg.bin', w), (m + '_tbox.cfg.bin', t),
                 ('b.bin', filler(rng.randrange(80000, 400000)))])
for m in maps: base_files['data/res/map/%s/%s.pck' % (m, m)] = map_pck(m, 0)
total = sum(len(v) for v in base_files.values())
k = 0
while total < 100 * 1024 * 1024:
    n = rng.choice([rng.randrange(1000, 20000), rng.randrange(50000, 500000), rng.randrange(1000000, 3000000)])
    base_files['data/res/chr/c%03d/f%04d.bin' % (k // 40, k)] = filler(n)
    total += n; k += 1
update_files = {
    'data/res/map/t101d01/t101d01.pck': pck,
    'data/res/battle/common_enc_0.03a.cfg.bin': common_enc,
    'data/res/update_only.bin': b'UPD',
    'data/res/text/chara_text_ja.cfg.bin': chara_text_upd,   # 更新データで中身が変わった普通のファイル（名前も 1 つ違う）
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

# 更新データ: マップ 15 個と埋め草の一部を差し替え、新しいファイルも足す
for m in maps[::8]: update_files['data/res/map/%s/%s.pck' % (m, m)] = map_pck(m, 3)
chr_paths = sorted(p for p in base_files if p.startswith('data/res/chr/'))
for p in chr_paths[::10]: update_files[p] = filler(len(base_files[p]) + rng.randrange(-500, 500))
for i in range(20): update_files['data/res/upd/u%02d.bin' % i] = filler(rng.randrange(1000, 300000))
arc0(base_files, sys.argv[1])
arc0(update_files, sys.argv[2])
