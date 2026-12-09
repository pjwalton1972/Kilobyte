# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
import json, glob, os, sys
SEGS=['es','cs','ss','ds','fs','gs']
out=open(sys.argv[2] if len(sys.argv) > 2 else 'pm386.txt','w')
for f in sorted(glob.glob(sys.argv[1] + '/*.json')):
    fn=os.path.basename(f)[:-5]
    for t in json.load(open(f)):
        i=t['initial']; fi=t['final']
        out.write(f"T {fn} {t['name'].replace(' ','_')}\n")
        r=i['regs']
        out.write("R "+" ".join(str(r.get(k,0)) for k in ['eax','ecx','edx','ebx','esp','ebp','esi','edi','eip','eflags'])+f" {i.get('cr0',1)} {i.get('cr3',0)}\n")
        for s in SEGS:
            g=i['segs'].get(s,{'sel':0,'base':0,'limit':0,'flags':0})
            out.write(f"S {SEGS.index(s)} {g.get('sel',0)} {g.get('base',0)} {g.get('limit',0)} {g.get('flags',0)}\n")
        d=i['dtables']; l=d.get('ldt',{}); tr=i.get('tr',{'sel':0,'base':0,'limit':0,'flags':0})
        out.write(f"D {d['gdt']['base']} {d['gdt']['limit']} {d['idt']['base']} {d['idt']['limit']} {l.get('sel',0)} {l.get('base',0)} {l.get('limit',0)} {l.get('flags',0)} {tr['sel']} {tr['base']} {tr['limit']} {tr['flags']}\n")
        for a,v in i['ram']: out.write(f"M {a} {v}\n")
        for k,v in fi['regs'].items(): out.write(f"FR {k} {v}\n")
        for s,g in fi['segs'].items():
            idx = SEGS.index(s) if s in SEGS else 6
            out.write(f"FS {idx} {g.get('sel',-1)} {g.get('base',-1)} {g.get('limit',-1)} {g.get('flags',-1)}\n")
        for a,v in fi['ram']: out.write(f"FM {a} {v}\n")
        if 'fault' in fi: out.write(f"FF {fi['fault']['vector']} {fi['fault'].get('error_code',-1)}\n")
        out.write("E\n")
