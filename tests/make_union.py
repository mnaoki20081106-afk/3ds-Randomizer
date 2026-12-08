# 更新データと合わせる fa のテスト用: 本体の fa と更新データの fa を作る（更新データにだけあるフォルダ・ファイルを含む）
# 使い方: make_union.py base.fa update.fa 方式（none/lz10/zlib/huf8/huf4）
import sys, struct, os
src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'make_arc0.py')).read()
exec(src[:src.index('files={')])

def build(files, comp, path):
    dirs = {}
    for p in files:
        d = p[:p.rfind('/')+1] if '/' in p else ''
        dirs.setdefault(d, []).append(p[len(d):])
    names = bytearray(); dent = []; fent = []; data = bytearray(); fidx = 0; seen = {}
    for d in sorted(dirs):
        start = len(names); names += d.encode() + b'\0'
        fstart = len(names); local = []; noff = 0
        for f in sorted(dirs[d]):
            nb = f.encode() + b'\0'; names += nb
            content = files[d + f]
            if content in seen:
                local.append((crc(f), noff, seen[content], len(content))); noff += len(nb); continue
            seen[content] = len(data)
            local.append((crc(f), noff, len(data), len(content))); noff += len(nb)
            data += content
            while len(data) % 4: data.append(0)
        dent.append((crc(d) or 0xffffffff, 0, 0, fidx, len(dirs[d]), fstart, start))
        fidx += len(dirs[d]); fent += sorted(local)
    dent.sort()
    blks = [comp(b''.join(struct.pack('<IHhHhii', *e) for e in dent)), comp(b''.join(struct.pack('<I', e[0]) for e in dent)),
            comp(b''.join(struct.pack('<IIII', *e) for e in fent)), comp(bytes(names))]
    body = bytearray(); offs = []
    for b in blks:
        offs.append(0x48 + len(body)); body += b + b'\0' * ((-len(b)) % 4)
    offs.append(0x48 + len(body))
    # 0x20 は表の大きさ（元の exe と同じ決め方）、0x28-0x34・0x40 は適当な値（そのまま残るか確かめる）
    tsize = (len(dent) * 24 + len(fent) * 16 + len(names) + 0x20 + 3) & ~3
    hdr = struct.pack('<IiiiiihhiiiIIIIiiIi', 0x30435241, *offs, len(dent), len(dent), len(fent), tsize, 0,
                      0x11111111, 0x22222222, 0x33333333, 0x44444444, len(dent), len(fent), 0x55555555, 0)
    open(path, 'wb').write(hdr + body + data)

base = {
    'data/res/character/chara_param_0.03.25.cfg.bin': b'PARAM' * 40,
    'data/res/character/chara_base_0.03.25.cfg.bin': b'BASE' * 50,
    'data/res/shop/shop_shpN022.cfg.bin': b'shopA' * 30,
    'data/res/shop/shop_shpN030.cfg.bin': b'shopB' * 30,
    'data/res/shop/shop_copy.cfg.bin': b'shopA' * 30,       # 同じ中身（データを共有）
    'data/res/map/t101d01/t101d01.pck': b'PCK!' * 40,
    'data/res/map/t404d01/y802000_a.npcbin': b'npc-a' * 9,
    'data/res/event/ev01/ev01.bin': b'ev01' * 20,
    'yw_root.bin': b'root',
}
for i in range(4200): base['data/res/many/f%04d.bin' % i] = b'%d' % (i % 50)
update = {
    'data/res/character/chara_param_0.03.25.cfg.bin': b'PARAM-UPDATED' * 30,   # 本体にもある（中身は更新データのもの）
    'data/res/shop/shop_shpN030.cfg.bin': b'shopB-up' * 30,
    'data/res/shop/shop_shpN023.cfg.bin': b'shopNEW23' * 20,                   # 本体にあるフォルダの、更新データにだけあるファイル
    'data/res/shop/shop_shpN166.cfg.bin': b'shopNEW166' * 21,
    'data/res/map/t404d01/y802000_qsa0027_b.npcbin': b'npc-new' * 7,
    'data/res/event/ev22/ev22.bin': b'ev22' * 33,                              # 更新データにだけあるフォルダ
    'data/res/event/ev22/ev22_b.bin': b'ev22' * 33,                            # 同じ中身
    'data/res/event/ev70/sub/ev70.bin': b'ev70!' * 11,                         # 2 段の新しいフォルダ
}
mode = sys.argv[3] if len(sys.argv) > 3 else 'none'
comp = {'none': none, 'lz10': lz10, 'zlib': zl, 'huf8': lambda b: huffman(b, 8), 'huf4': lambda b: huffman(b, 4)}[mode]
build(base, comp, sys.argv[1])
build(update, comp, sys.argv[2])
