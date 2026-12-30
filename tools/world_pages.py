"""Offline validation of retired page counters, and isolated frame-boundary control."""
import argparse
import json
import re
from pathlib import Path

PAGE = re.compile(r'WORLD_PAGES seq=(\d+) pixels=(\d+) cells=(\d+) shape=(\d+) threads=(\d+) flags=(\d+) words=([0-9,]+)$')


def check(condition, message):
    if not condition:
        raise ValueError(message)


def layout(text):
    check(re.fullmatch('[0-9]+(:[0-9]+){4}',text), 'layout syntax')
    x,y,front,workers,mask=map(int,text.split(':'))
    check(x in (16,32,64) and y in (16,32,64) and front in (64,128,256) and workers in (64,128,256) and mask<16,'layout bounds')
    return x,y,front,workers,mask


def request(game, serial, text):
    layout(text)
    check(0<serial<2**32,'invalid serial')
    check((game/'world-pages.isolated').is_file(),'not an isolated page session')
    target=game/'world-pages.request'
    if target.exists():check(serial>int(target.read_text('ascii').split()[0]),'stale request')
    tmp=target.with_suffix('.request.tmp')
    with tmp.open('x',encoding='ascii') as f:f.write(f'{serial} {text}\n')
    tmp.replace(target)


def decode(line):
    m=PAGE.search(line.rstrip());check(m is not None,'bad page record')
    seq,pixels,cells,shape,front,flags=map(int,m.groups()[:6]);w=list(map(int,m[7].split(',')))
    check(len(w)==48 and all(0<=x<2**32 for x in w) and w[15]==seq%2**32,'invalid generation')
    x,y,_,workers,_=layout(f'{shape&255}:{(shape>>8)&255}:{front}:{shape>>16}:0')
    check(0<=cells<=pixels and pixels>0,'bad raster sizes')
    check(w[0]==w[2]<=cells and w[4]<=w[1]==w[3]<=cells,'primary or secondary mismatch')
    check(w[28]<=w[26]==w[27]<=cells,'spare mismatch')
    check(w[6:8]==w[8:10] and sum(w[5:8])==pixels,'pixel accounting mismatch')
    check(w[25]<=w[24] and not w[31],'invalid tile or receiver')
    if cells:check(w[24]*x*y>=pixels,'missing tile')
    for base,n in ((16,w[6]),(20,w[7])):
        a,b,c,count=w[base:base+4]
        check(a==min(65535,count) and b==max(1,(count+65534)//65535) and c==1,'bad indirect dispatch')
        check(count<=n<=count*workers,'missing worker range')
    totals=[sum(w[32+i:48:4]) for i in range(4)]
    check(totals==w[10:14] and w[14]<=w[12],'stage sum mismatch')
    stages={}
    for i,name in enumerate(('grid','ordinary','layered','aligned')):
        ev,slots,finite,finite_slots=w[32+4*i:36+4*i]
        check(ev<=slots and finite<=finite_slots,'stage slots')
        stages[name]=dict(evaluations=ev,slots=slots,finite=finite,finiteSlots=finite_slots)
    return dict(seq=seq,pixels=pixels,cells=cells,tile=[x,y],threads=front,workers=workers,flags=flags,
                primary=w[0],secondary=w[1],published=w[4],direct=w[5],ordinary=w[6],layered=w[7],
                workerGroups=[w[19],w[23]],tiles=w[24],empty=w[25],spare=w[28],pairs=w[29],rebased=w[30],stages=stages)


def records(log):
    previous=-1
    with log.open('r',encoding='utf8',errors='replace') as stream:
        for line in stream:
            if 'WORLD_PAGES seq=' not in line:continue
            row=decode(line);check(row['seq']>previous,'duplicate/stale record');previous=row['seq'];yield row
    check(previous>=0,'no retired counters')


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('game',type=Path);p.add_argument('--request',nargs=2,metavar=('SERIAL','LAYOUT'));a=p.parse_args()
    if a.request:request(a.game,int(a.request[0]),a.request[1])
    else:
        rows=list(records(a.game/'game.log'))
        (a.game/'pages.json').write_text(json.dumps(rows,indent=2),'utf8')
        print('verified',len(rows),'retired page records')
