# テスト用の小さな ARC0 を作る（元の exe の ARC0.Save と同じ並び。表は LZ10 / 無圧縮を混ぜる）
import heapq, struct, sys, zlib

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
def huffman(b, depth):
    # Level5 Huffman (方式 2 = 4 ビット・方式 3 = 8 ビット)。木は Nintendo 形式（子の組へのオフセットは 6 ビット）
    n=len(b)
    syms=list(b) if depth==8 else [x for v in b for x in (v&15, v>>4)]
    freq={}
    for s in syms: freq[s]=freq.get(s,0)+1
    if len(freq)==1: freq[(syms[0]+1)%(1<<depth)]=0
    h=[(f,i,('L',s)) for i,(s,f) in enumerate(sorted(freq.items()))]; heapq.heapify(h); k=len(h)
    while len(h)>1:
        a=heapq.heappop(h); c=heapq.heappop(h); heapq.heappush(h,(a[0]+c[0],k,('N',a[2],c[2]))); k+=1
    root=h[0][2]
    def size(t): return 1 if t[0]=='L' else size(t[1])+size(t[2])
    # 並べ方: 締め切り（親の組 + 64 組以内）が近いものから。余裕があれば小さい部分木から
    buf={}; pend=[]  # (node, pair index of node's slot, slot position)
    rootChildPair=0; npairs=0
    # 各内部ノードについて: 置き場所（バイト位置 or root）, その組の先頭 q
    pend=[(root, None, -2)]  # (node, byte index where node's byte goes (None=root), q of its pair)
    nodebyte={}; out=bytearray(); rootbyte=None
    while pend:
        cur=len(out)//2
        # 締め切り: 子の組 index <= q/2 + 1 + 63
        pend.sort(key=lambda p:(p[2]//2+64, size(p[0])))
        urgent=[p for p in pend if p[2]//2+64-cur <= len(pend)+1]
        p = min(urgent, key=lambda p:p[2]) if urgent else min(pend, key=lambda p:size(p[0]))
        pend.remove(p)
        node, at, q = p
        qc=len(out); o=(qc-q-2)//2
        assert 0<=o<64, o
        l, r = node[1], node[2]
        v=o|(0x80 if l[0]=='L' else 0)|(0x40 if r[0]=='L' else 0)
        if at is None: rootbyte=v
        else: out[at]=v
        out+=b'\0\0'
        for j,c in enumerate((l,r)):
            if c[0]=='L': out[qc+j]=c[1]
            else: pend.append((c, qc+j, qc))
    codes={}
    def walk(t,c):
        if t[0]=='L': codes[t[1]]=c
        else: walk(t[1],c+'0'); walk(t[2],c+'1')
    walk(root,'')
    bits=''.join(codes[s] for s in syms)
    bits+='0'*((-len(bits))%32)
    words=b''.join(struct.pack('<I',int(bits[i:i+32],2)) for i in range(0,len(bits),32))
    m=2 if depth==4 else 3
    head=bytes([((n<<3)|m)&0xff,(n>>5)&0xff,(n>>13)&0xff,(n>>21)&0xff])
    return head+bytes([len(out)//2*2//2, rootbyte])+bytes(out)+words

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
comp={'none':none,'lz10':lz10,'zlib':zl,'huf8':lambda b:huffman(b,8),'huf4':lambda b:huffman(b,4)}[mode]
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
