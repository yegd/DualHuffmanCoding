# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT

"""Cross-check release builds of the portable and optimized DHC block codecs."""
from pathlib import Path
import ctypes as ct
import json, hashlib, random, sys
from collections import Counter

B = 131072
CAP = 2*B + 1024 + 277
guard = b'\xcd'*32
def check(cond, info):
    if not cond: raise RuntimeError(info)
def load(path):
    lib=ct.CDLL(str(Path(path).resolve()))
    for fn in [lib.encode,lib.decode]:
        fn.argtypes = [ct.c_void_p,ct.c_int,ct.c_void_p,ct.c_int]
        fn.restype = ct.c_int
    check(lib.init()==0,'init')
    return lib
portable=load(sys.argv[1])
optimized=load(sys.argv[2])
corpus=Path(sys.argv[3])
ref=Path(__file__).with_name('silesia.sha256').read_text(encoding='ascii').splitlines()
counts=Counter()
buf=ct.create_string_buffer(CAP+64)
def call(fn, src, cap, info):
    ct.memset(buf,0xcd,cap+64)
    n=fn(src,len(src),ct.byref(buf,32),cap)
    check(0<=n<=cap,(info,n))
    check(buf[:32]==guard and buf[32+cap:64+cap]==guard,('guard',info))
    return buf[32:32+n]
def test(src,tag):
    oldpack=call(portable.encode,src,CAP,tag)
    newpack=call(optimized.encode,src,CAP,tag)
    check(oldpack==newpack, ('encoder mismatch',tag))
    check(call(optimized.decode,oldpack,len(src),tag)==src, ('optimized decoder',tag))
    check(call(portable.decode,newpack,len(src),tag)==src, ('portable decoder',tag))
    counts[tag[0]]+=1
    return newpack
reports={}
for line in ref:
    expected,name=line.split('  ',1)
    data=(corpus/name).read_bytes()
    check(hashlib.sha256(data).hexdigest()==expected,name)
    packed=b''.join(test(data[j:j+B],('silesia',name,j)) for j in range(0,len(data),B))
    reports[name]=dict(size=len(packed),sha256=hashlib.sha256(packed).hexdigest())
check(counts['silesia']==1621,'blocks')
check(sum(x['size'] for x in reports.values())==131255321,'total')
print('Verified all Silesia blocks',flush=True)
rng=random.Random(890117)
lengths=list(range(1,390))+[511,512,513,1023,1024,1025,3498,3499,3500,3501,4095,4096,4097,16383,16384,16385,32767,32768,32769,65535,65536,65537,B-7,B-3,B-2,B-1,B]
for n in lengths:
    raw=rng.randbytes(n)
    for j,s in enumerate([bytes(n),raw,bytes(v&15 for v in raw),b'A'*(n-1)+b'B',(b'abcde'*((n+4)//5))[:n]]):
        test(s,('boundary',n,j))
for i in range(1024):
    n=rng.randrange(390,B+1)
    raw=rng.randbytes(n)
    m=rng.randrange(2,257)
    lut=bytes(rng.randrange(m) for _ in range(256))
    if i%3==0: lut=bytes(i%250)+lut[i%250:]
    if i%3==1: raw=bytes(n//2)+raw[n//2:]
    test(raw.translate(lut),('randomized',n,i))
for lib in [portable,optimized]:lib.finish()
print(counts)
Path(sys.argv[4]).write_text(json.dumps(dict(counts=counts,files=reports,identical=True,cross_decode=True,guard_bytes=32),indent=2)+'\n',encoding='utf8')
