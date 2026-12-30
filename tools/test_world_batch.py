"""Deterministic model checks for v5 local dispatch. No performance sampling."""
import math
import random
import unittest
from pathlib import Path


class BatchTest(unittest.TestCase):
    def test_display_sparse_edge_tiles(self):
        for w,h in ((1,1),(16,8),(37,65),(2560,1494),(2560,1440)):
            for tile in (16,32):
                for x in {0,(w-1)//tile*tile}:
                    for y in {0,(h-1)//tile*tile}:
                        seen=set()
                        for lane in range(256):
                            for k in range(tile*tile//256):
                                local=lane+256*k
                                ticket=local|1024|((local%3)<<11)
                                u=x+(ticket&1023)%tile;v=y+(ticket&1023)//tile
                                if u>=w or v>=h:continue
                                self.assertEqual(ticket>>11,local%3)
                                self.assertNotIn((u,v),seen);seen.add((u,v))
                        self.assertEqual(len(seen),min(tile,w-x)*min(tile,h-y))

    def test_banks_and_no_stale_secondary(self):
        rng=random.Random(2026)
        for _ in range(200):
            published=[False]*64;primary=[None]*64;tickets=[];expected=set()
            for cell in range(64):
                for bank in range(2):
                    if not rng.randrange(2):continue
                    k=rng.randrange(16);mask=rng.randrange(1,65536)|(1<<k)
                    tickets.append(cell|(bank<<6)|(k<<9)|(mask<<16))
                    expected.add((cell,bank,k,mask))
            rng.shuffle(tickets);actual=set();valid=set()
            for t in tickets:
                dst=t&63;bank=(t>>6)&1;k=(t>>9)&15;mask=t>>16
                actual.add((dst,bank,k,mask))
                if bank==0:primary[dst]=mask
                elif rng.randrange(2):published[dst]=True;valid.add(dst)
            self.assertEqual(expected,actual)
            self.assertEqual({i for i,v in enumerate(published) if v},valid)

    def test_striped_roots_keep_global_order_and_support(self):
        rng=random.Random(89)
        for _ in range(512):
            lanes=sorted(rng.sample(range(32),rng.randint(8,32)))
            points=[[rng.uniform(-10,10) for _ in range(3)] for lane in lanes]
            lo=list(map(min,zip(*points)));hi=list(map(max,zip(*points)))
            for linear in (True,False):
                alive=[];broadcast=[]
                for j in range(rng.randint(1,2*len(lanes))):
                    c=[rng.uniform(-20,20) for _ in range(3)];r=rng.uniform(0,10)
                    def supported(low,high):
                        gap=[max(a-b,d-a,0) for a,b,d in zip(c,high,low)]
                        return (sum(gap) if linear else math.hypot(*gap))<=r*1.000004
                    if supported(lo,hi):alive.append(j)
                    if any(supported(p,p) for p in points):self.assertIn(j,alive)
                for part in (0,1):
                    mask=sum(1<<lanes[j%len(lanes)] for j in alive if j//len(lanes)==part)
                    while mask:
                        owner=(mask&-mask).bit_length()-1
                        broadcast.append(part*len(lanes)+lanes.index(owner));mask&=mask-1
                self.assertEqual(broadcast,alive)

    def test_diffuse_basis(self):
        rng=random.Random(34)
        for static in (0,1):
            for _ in range(4000):
                local=[rng.random() for i in range(3)];loss=2*rng.random()
                word=(1<<31)|(static<<30)|(round(loss*255.5)<<21)|sum(round(v*127)<<(7*i) for i,v in enumerate(local))
                self.assertEqual((word>>30)&1,static)
                self.assertLessEqual(abs(((word>>21)&511)/255.5-loss),1/511)
                for i,value in enumerate(local):
                    self.assertLessEqual(abs(((word>>(i*7))&127)/127-value),.5/127)

    def test_manifest_and_selection(self):
        src=Path(__file__).resolve().parents[1]/'renderer-rtxpt-adapter/src/main/cpp'
        manifest=(src/'AdapterShaders.cfg').read_text('utf8')
        host=(src/'rtxpt_world_shading.h').read_text('utf8')
        for name in ['RtrWorldAligned','RtrWorldTile16','RtrWorldTile32','RtrWorldPackedLighting']:
            line=next(line for line in manifest.splitlines() if line.startswith(name+'.hlsl '))
            self.assertIn('RTR_SCHEDULE_LEDGER={0,1}',line)
            self.assertEqual('RTR_WORLD_PLAIN={0,1}' in line,name!='RtrWorldPackedLighting')
            self.assertIn('app/ProcessingPasses/'+name+'.hlsl',host)
        self.assertIn('plain=!dielectric',host)
        self.assertIn('coarse&&schedule.tile?schedule.tile:8u',host)
        self.assertIn('all(hi-lo<16u)',(src/'RtrWorldLighting.hlsl').read_text('utf8'))


if __name__=='__main__':unittest.main()
