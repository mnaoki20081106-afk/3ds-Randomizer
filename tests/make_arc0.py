# テスト用の小さな ARC0 を作る（元の exe の ARC0.Save と同じ並び。表は LZ10 / 無圧縮を混ぜる）
import struct, sys, zlib

def crc(s): return zlib.crc32(s.encode('shift_jis')) & 0xffffffff
def none(b): n=len(b); return bytes([(n<<3)&0xff,(n>>5)&0xff,(n>>13)&0xff,(n>>21)&0xff])+b
def lz10(b):
    # 先頭 4 バイト + フラグ。最初は全部リテラル、途中で 1 回だけ後方参照を使う
    n=len(b); out=bytearray([((n<<3)|1)&0xff,(n>>5)&0xff,(n>>13)&0xff,(n>>21)&0xff]); i=0
    while i<n:
        flags=0; chunk=bytearray()
        for bit in range(8):
            if i>=n: break
            if i>=8 and i+3<=n and b[i:i+3]==b[i-8:i-5]:
                flags|=0x80>>bit; v=((3-3)<<12)|(8-1); chunk+=bytes([v>>8,v&0xff]); i+=3
            else:
                chunk.append(b[i]); i+=1
        out.append(flags); out+=chunk
    return bytes(out)
def zl(b): n=len(b); return bytes([((n<<3)|5)&0xff,(n>>5)&0xff,(n>>13)&0xff,(n>>21)&0xff])+zlib.compress(b)

files={
 'data/res/character/chara_param_0.03a.cfg.bin': bytes(range(256))*3,
 'data/res/character/chara_base_0.04c.cfg.bin': b'BASE'*50,
 'data/res/map/t101d01/t101d01.pck': b'PCK!'*40+b'x',
 'data/res/shop/shop_shpN024.cfg.bin': b'shop'*30,
 'data/res/shop/shop_copy.cfg.bin': b'shop'*30,   # 上と同じ中身（データを共有させる）
 'yw2_root.bin': b'root',
}
# ファイル表（16 バイト x ファイル数）が 64KB の区切り（4096 個）をまたぐように、小さいファイルを足す
for i in range(4200): files['data/res/many/f%04d.bin' % i] = b'%d' % (i % 50)
seen={}
mode=sys.argv[2] if len(sys.argv)>2 else 'none'
# 名前表の並びの変え方: normal / dirsfirst（フォルダ名を全部先に）/ badcrc（CRC が合わない）/ dircrc0（フォルダの CRC が違う）
layout=sys.argv[3] if len(sys.argv)>3 else 'normal'
comp={'none':none,'lz10':lz10,'zlib':zl}[mode]
dirs={}
for p in files:
    d=p[:p.rfind('/')+1] if '/' in p else ''
    dirs.setdefault(d,[]).append(p[len(d):])
names=bytearray(); dent=[]; fent=[]; data=bytearray(); fidx=0
dstart={}
if layout=='dirsfirst':
    for d in sorted(dirs): dstart[d]=len(names); names+=d.encode()+b'\0'
for d in sorted(dirs):
    dn=d.encode()+b'\0'
    if layout=='dirsfirst': start=dstart[d]; dn=b''
    else: start=len(names); names+=dn
    fstart=len(names); fl=sorted(dirs[d]); local=[]; noff=0
    for f in fl:
        nb=f.encode()+b'\0'; names+=nb
        content=files[d+f]
        if content in seen:   # 同じ中身は同じ位置を使う（本物の fa にもありうる）
            local.append((crc(f),noff,seen[content],len(content))); noff+=len(nb); continue
        seen[content]=len(data)
        c=crc(f)
        if layout=='badcrc' and f.startswith('chara_base'): c^=1
        local.append((c,noff,len(data),len(content))); noff+=len(nb)
        data+=content
        while len(data)%4: data.append(0)
    dc=crc(d) or 0xffffffff
    if layout=='dircrc0': dc^=0x1234567
    dent.append((dc,0,0,fidx,len(fl),fstart,start))
    fidx+=len(fl); fent+=sorted(local)
dent.sort()
dirb=comp(b''.join(struct.pack('<IHhHhii',*e) for e in dent))
hashb=comp(b''.join(struct.pack('<I',e[0]) for e in dent))
fileb=comp(b''.join(struct.pack('<IIII',*e) for e in fent))
nameb=comp(bytes(names))
def al(b): return b+b'\0'*((-len(b))%4)
body=bytearray(); offs=[]
for blk in (dirb,hashb,fileb,nameb):
    offs.append(0x48+len(body)); body+=al(blk)
offs.append(0x48+len(body))
hdr=struct.pack('<IiiiiihhiiiIIIIiiIi',0x30435241,*offs,len(dent),len(dent),len(fent),0,0,0,0,0,0,len(dent),len(fent),0,0)
assert len(hdr)==0x48
open(sys.argv[1],'wb').write(hdr+body+data)
