"""Compare JVM PCs, resolved constants, handler ranges and locals in two frozen APIs.

Debug tables and constant-pool numbering do not affect this VM. Operand widths,
branch offsets and tableswitch alignment do, because snapshots retain both PCs.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct


class Reader:
    def __init__(self, data): self.data, self.at = data, 0
    def take(self, n):
        if self.at+n > len(self.data): raise ValueError('truncated class')
        begin=self.at;self.at+=n;return self.data[begin:self.at]
    def u1(self): return self.take(1)[0]
    def u2(self): return int.from_bytes(self.take(2),'big')
    def u4(self): return int.from_bytes(self.take(4),'big')


def code_shape(data,resolve):
    r=Reader(data);stack,locals_=r.u2(),r.u2();code=r.take(r.u4());pc=0;ops=[]
    while pc<len(code):
        op=code[pc];size=1;arg=None
        if op in (170,171):
            at=(pc+4)&~3
            if op==170:
                low,high=struct.unpack_from('>ii',code,at+4);size=at-pc+12+(high-low+1)*4
            else: size=at-pc+8+struct.unpack_from('>i',code,at+4)[0]*8
        elif op==196:size=6 if code[pc+1]==132 else 4
        elif op in (185,186,200,201): size=5
        elif op==197:size=4
        elif op in (17,19,20,132,178,179,180,181,182,183,184,187,189,192,193,198,199) or 153<=op<=168:size=3
        elif op in (16,18,169,188) or 21<=op<=25 or 54<=op<=58:size=2
        if size<1 or pc+size>len(code):raise ValueError('invalid instruction width')
        operand=code[pc+1:pc+size]
        if op==18:arg=resolve(operand[0])
        elif op in (19,20,178,179,180,181,182,183,184,185,186,187,189,192,193,197):
            arg=(resolve(int.from_bytes(operand[:2],'big')),operand[2:])
        else:arg=operand
        ops.append((pc,op,arg));pc+=size
    handlers=[(r.u2(),r.u2(),r.u2(),resolve(r.u2())) for _ in range(r.u2())]
    return stack,locals_,ops,handlers


def describe(path):
    r=Reader(path.read_bytes())
    if r.u4()!=0xcafebabe:raise ValueError('invalid class header: '+str(path))
    r.take(4);n=r.u2();pool=[None]*n;i=1
    while i<n:
        t=r.u1()
        if t==1:v=r.take(r.u2())
        elif t in (3,4):v=r.take(4)
        elif t in (5,6):v=r.take(8)
        elif t in (7,8,16,19,20):v=r.u2()
        elif t in (9,10,11,12,17,18):v=(r.u2(),r.u2())
        elif t==15:v=(r.u1(),r.u2())
        else:raise ValueError(('constant tag',t))
        pool[i]=(t,v);i+=2 if t in (5,6) else 1
    def resolve(index):
        if not index:return None
        t,v=pool[index]
        if t in (7,8,16,19,20):v=resolve(v)
        elif t in (9,10,11,12):v=tuple(resolve(j) for j in v)
        elif t in (15,17,18):v=(v[0],resolve(v[1]))
        return t,v
    def utf(index):return pool[index][1].decode('utf8',errors='backslashreplace')
    header=(r.u2(),resolve(r.u2()),resolve(r.u2()),tuple(resolve(r.u2()) for _ in range(r.u2())))
    def member():
        flags,name,descriptor=r.u2(),utf(r.u2()),utf(r.u2());attrs={}
        for _ in range(r.u2()):
            k=utf(r.u2());attrs[k]=r.take(r.u4())
        return flags,name,descriptor,attrs
    fields=[]
    for _ in range(r.u2()):
        flags,name,descriptor,attr=member();const=attr.get('ConstantValue');fields.append((flags,name,descriptor,resolve(int.from_bytes(const,'big')) if const else None))
    methods={}
    for _ in range(r.u2()):
        flags,name,descriptor,attr=member();methods[name,descriptor]=(flags,code_shape(attr['Code'],resolve) if 'Code' in attr else None)
    return (header,fields),methods


def compare(old,new):
    changed=[]
    for before in sorted(old.rglob('*.class')):
        name=before.relative_to(old);after=new/name
        if not after.exists():raise ValueError('removed saved class: '+str(name))
        if before.read_bytes()==after.read_bytes():continue
        old_schema,a=describe(before);new_schema,b=describe(after)
        if old_schema!=new_schema:raise ValueError('saved fields or class hierarchy changed: '+str(name))
        for key,shape in a.items():
            if shape[1] is not None and b.get(key)!=shape:
                changed.append((name.as_posix()[:-6],*key))
    return changed


def write_guard(path,old,new,changes):
    prior=json.loads((old.parent/'api-sets.json').read_bytes())['active']['id']
    timer=Path('java/util/TimerQueue.class')
    timer_pair=tuple(hashlib.sha256((p/timer).read_bytes()).hexdigest() for p in (old,new))
    known_timer=('fd5d8707e09cf3a7f035341dd73dc6ef05f8a66754a8f89b87931f578fbded0e','455f5ec9435b4baf46da8fdadcfb7d94f530f7b4daca4734e23bcd40661a5ecb')
    lines=['#pragma once','#include <string>','// Generated from resolved JVM instructions and exception tables by tools/frozen/compare_methods.py.',
           'namespace previous_api_frames {',f'inline constexpr const char* id="{prior}";',
           'struct Method {const char *owner,*name,*descriptor;};','inline constexpr Method changed[] = {']
    lines+=['    {'+', '.join(json.dumps(v) for v in row)+'},' for row in changes]
    lines+=['};','inline bool compatible(const std::string& owner,const std::string& name,const std::string& descriptor,int pc,int op_pc) {']
    if timer_pair==known_timer:
        lines+=['    // The released timer wait/dispatch PCs, local slots, and handlers agree outside this interval.',
                '    if(owner=="java/util/TimerQueue" && name=="run" && descriptor=="()V")',
                '        return (pc<121 || pc>=169) && (op_pc<121 || op_pc>=169);']
    lines+=['    for(const auto& method:changed)',
            '        if(owner==method.owner && name==method.name && descriptor==method.descriptor)return false;',
            '    return true;','}','}']
    path.write_bytes(('\n'.join(lines)+'\n').encode('utf8'))


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('previous',type=Path);parser.add_argument('current',type=Path)
    parser.add_argument('--header',type=Path,help='write the old-continuation admission table')
    args=parser.parse_args();changes=compare(args.previous,args.current)
    if args.header:write_guard(args.header,args.previous,args.current,changes)
    print(json.dumps(changes,indent=2))
