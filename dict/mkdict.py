# kanji-list.txt を作る: MOZC_DATA=<mozc>/src/data/ python3 mkdict.py 7000 10 24 kanji-list.txt [人名のコスト上限]
# （Snackworld.3gx の mkdict.py を元に、人名（姓・名）も入れられるようにした。上限を付けなければ人名は入れない）
# 形式: よみ<TAB>候補1<TAB>候補2...（よみの UTF-8 バイト順で並べる。3gx は二分探索で引く）
import re, sys, collections
import os
D=os.environ.get('MOZC_DATA','mozc/src/data/')  # git clone https://github.com/google/mozc (sparse: src/data/dictionary_oss, src/data/single_kanji)
idpos={}
for l in open(D+'dictionary_oss/id.def',encoding='utf-8'):
    i,p=l.rstrip('\n').split(' ',1); idpos[int(i)]=p
NAME_CMAX=int(sys.argv[5]) if len(sys.argv)>5 else -1
def skip_pos(lid,c):
    p=idpos.get(lid,'')
    if '組織' in p: return True
    if '人名' in p: return c>NAME_CMAX
    return False
KANJI=re.compile(r'[㐀-鿿豈-﫿々〆ヶ]')
HIRA=re.compile(r'^[ぁ-ゖー]+$')
def build(cmax,kmax,skmax):
    best=collections.defaultdict(dict)
    for fn in range(10):
        for l in open(D+'dictionary_oss/dictionary%02d.txt'%fn,encoding='utf-8'):
            r,lid,rid,c,s=l.rstrip('\n').split('\t')[:5]
            c=int(c); lid=int(lid)
            if c>max(cmax,NAME_CMAX) or not HIRA.match(r) or not KANJI.search(s) or skip_pos(lid,c): continue
            if c>cmax and '人名' not in idpos.get(lid,''): continue
            if len(r)>12: continue
            d=best[r]
            if s not in d or c<d[s]: d[s]=c
    out={}
    for r,d in best.items():
        out[r]=[s for s,_ in sorted(d.items(),key=lambda x:x[1])][:kmax]
    for l in open(D+'single_kanji/single_kanji.tsv',encoding='utf-8'):
        if l.startswith('#') or '\t' not in l: continue
        r,ks=l.rstrip('\n').split('\t')
        if not HIRA.match(r): continue
        lst=out.setdefault(r,[])
        for k in list(ks)[:skmax]:
            if k not in lst: lst.append(k)
    return out
def write(out,path):
    keys=sorted(out,key=lambda k:k.encode('utf-8'))
    with open(path,'w',encoding='utf-8',newline='\n') as f:
        for k in keys: f.write(k+'\t'+'\t'.join(out[k])+'\n')
if __name__=='__main__':
    cmax=int(sys.argv[1]); kmax=int(sys.argv[2]); sk=int(sys.argv[3])
    out=build(cmax,kmax,sk); write(out,sys.argv[4])
    import os; print(cmax,kmax,sk,len(out),os.path.getsize(sys.argv[4]))
