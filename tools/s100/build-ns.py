# Builds the North Star boot PROMs (northstar*.inc) from nsboot.asm, nssdboot.asm and nscon.asm
import sys, os
here=os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, here)
import asm8080
out_dir=os.path.join(here,'../../app/src/main/cpp/machines/s100')
for src,inc,title,size in [('nsboot.asm','northstar_boot','double-density',256),('nssdboot.asm','northstar_sdboot','single-density',512)]:
  for host in ['sol','altair']:
    con=open(os.path.join(here,'nscon-%s.asm'%host)).read()
    code=asm8080.assemble(open(os.path.join(here,src)).read().replace('#CON',con)); mem={}
    for pc,b in code:
        for i,x in enumerate(b):
            assert pc+i not in mem, hex(pc+i); mem[pc+i]=x
    assert max(mem) < 0xE800+size and min(mem) >= 0xE800
    data=[mem.get(a,0xFF) for a in range(0xE800,0xE800+size)]
    o='// The North Star %s boot PROM at E800h for the %s: our own (northstar.h; built by\n// tools/s100/build-ns.py from %s and nscon-%s.asm)\n'%(title,'Sol-20' if host=='sol' else 'Altair and IMSAI',src,host)
    for i in range(0,size,16): o+='    '+', '.join('0x%02X'%x for x in data[i:i+16])+',\n'
    open(os.path.join(out_dir,'%s_%s.inc'%(inc,host)),'w').write(o)
    print(src, host, len(mem), 'bytes; free to E8FF:', 0xE8FF-max(a for a in mem if a<=0xE8FF))
