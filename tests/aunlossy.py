# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
import socket,sys,random,select
# aunlossy.py LISTEN SERVERPORT DROP%: loses that share of the server's data packets, as BeebEm does when busy
L,S,D=int(sys.argv[1]),int(sys.argv[2]),float(sys.argv[3]); random.seed(5)
a=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); a.bind(('127.0.0.1',L)); b=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); b.bind(('127.0.0.1',0))
c=None; n=d=0
while True:
    for s in select.select([a,b],[],[])[0]:
        m,f=s.recvfrom(4096)
        if s is a: c=f; b.sendto(m,('127.0.0.1',S))
        elif c:
            if m[0]==2:
                n+=1
                if random.random()*100<D: d+=1; print('dropped',d,'of',n,flush=True); continue
            a.sendto(m,c)
