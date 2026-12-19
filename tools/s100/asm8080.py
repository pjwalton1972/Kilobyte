# A tiny two-pass 8080 assembler, enough for the S-100 boot loader.
import re, sys
R={'B':0,'C':1,'D':2,'E':3,'H':4,'L':5,'M':6,'A':7}
RP={'B':0,'D':1,'H':2,'SP':3,'PSW':3}
ALU={'ADD':0,'ADC':1,'SUB':2,'SBB':3,'ANA':4,'XRA':5,'ORA':6,'CMP':7}
ALUI={'ADI':0,'ACI':1,'SUI':2,'SBI':3,'ANI':4,'XRI':5,'ORI':6,'CPI':7}
CC={'NZ':0,'Z':1,'NC':2,'C':3,'PO':4,'PE':5,'P':6,'M':7}
SIMPLE={'NOP':0,'RLC':7,'RRC':0xF,'RAL':0x17,'RAR':0x1F,'DAA':0x27,'CMA':0x2F,'STC':0x37,'CMC':0x3F,'HLT':0x76,
 'RET':0xC9,'XCHG':0xEB,'XTHL':0xE3,'PCHL':0xE9,'SPHL':0xF9,'DI':0xF3,'EI':0xFB}
def num(s,labels):
    s=s.strip()
    if s in labels: return labels[s]
    if s.endswith('_LO') and s[:-3] in labels: return labels[s[:-3]] & 255
    if s.endswith('_HI') and s[:-3] in labels: return labels[s[:-3]] >> 8
    if s.upper().endswith('H'): return int(s[:-1],16)
    if s.startswith("'"): return ord(s[1])
    return int(s,0)
def assemble(src):
    out={}
    for pas in (1,2):
        pc=0; code=[]; labels=out
        for line in src.splitlines():
            line=line.split(';')[0].rstrip()
            if not line.strip(): continue
            m=re.match(r'^(\w+):\s*(.*)$',line.strip())
            if m:
                labels[m.group(1)]=pc; line=m.group(2)
                if not line: continue
            parts=line.strip().split(None,1); op=parts[0].upper(); args=[a.strip() for a in parts[1].split(',')] if len(parts)>1 else []
            def n(a): return num(a,labels) if pas==2 else (labels.get(a,0) if not re.match(r'^[0-9\']',a) else num(a,labels))
            b=[]
            if op=='ORG': pc=num(args[0],labels); continue
            elif op=='DB': b=[n(a)&255 for a in args]
            elif op in SIMPLE: b=[SIMPLE[op]]
            elif op=='MOV': b=[0x40|R[args[0].upper()]<<3|R[args[1].upper()]]
            elif op=='MVI': b=[6|R[args[0].upper()]<<3, n(args[1])&255]
            elif op=='LXI': v=n(args[1]); b=[1|RP[args[0].upper()]<<4, v&255, v>>8&255]
            elif op in ('INX','DCX','DAD','PUSH','POP'):
                p=RP[args[0].upper()]; b=[{'INX':3,'DCX':0xB,'DAD':9,'PUSH':0xC5,'POP':0xC1}[op]|p<<4]
            elif op in ('INR','DCR'): b=[(4 if op=='INR' else 5)|R[args[0].upper()]<<3]
            elif op in ALU: b=[0x80|ALU[op]<<3|R[args[0].upper()]]
            elif op in ALUI: b=[0xC6|ALUI[op]<<3, n(args[0])&255]
            elif op in ('STAX','LDAX'): b=[(2 if op=='STAX' else 0xA)|RP[args[0].upper()]<<4]
            elif op in ('STA','LDA','SHLD','LHLD','JMP','CALL'):
                v=n(args[0]); b=[{'STA':0x32,'LDA':0x3A,'SHLD':0x22,'LHLD':0x2A,'JMP':0xC3,'CALL':0xCD}[op], v&255, v>>8&255]
            elif op[0] in 'JC' and op[1:] in CC:
                v=n(args[0]); b=[(0xC2 if op[0]=='J' else 0xC4)|CC[op[1:]]<<3, v&255, v>>8&255]
            elif op[0]=='R' and op[1:] in CC: b=[0xC0|CC[op[1:]]<<3]
            elif op=='RST': b=[0xC7|int(args[0])<<3]
            elif op=='IN': b=[0xDB,n(args[0])&255]
            elif op=='OUT': b=[0xD3,n(args[0])&255]
            else: raise SystemExit('unknown '+op)
            code.append((pc,b)); pc+=len(b)
    global LABELS; LABELS=dict(out)
    return code
if __name__=='__main__':
    code=assemble(open(sys.argv[1]).read())
    start=code[0][0]; mem={}
    for pc,b in code:
        for i,x in enumerate(b): mem[pc+i]=x
    end=max(mem)+1
    data=[mem.get(a,0) for a in range(start,end)]
    print('// %d bytes at %04Xh'%(len(data),start))
    for i in range(0,len(data),16): print('    '+', '.join('0x%02X'%x for x in data[i:i+16])+',')
