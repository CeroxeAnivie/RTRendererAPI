import random
import struct
import tempfile
import unittest
from pathlib import Path
import world_pages as page


class PageTests(unittest.TestCase):
    def test_layout_and_ownership(self):
        for width,height in [(1,1),(17,35),(257,129),(2560,1494)]:
            for x,y in [(16,16),(32,16),(32,32),(64,32),(64,64)]:
                for workers in [64,128,256]:
                    nx=(width+x-1)//x;ny=(height+y-1)//y
                    shape=x+(y<<8)+(workers<<16)
                    self.assertEqual(shape,int(struct.unpack('f',struct.pack('f',shape))[0]))
                    bound=nx*ny*x*y//workers
                    # One output ticket per covered pixel. At 16x16/256 a
                    # second chunk would require a nonexistent 257th pixel.
                    for n in (0,1,workers-1,workers,min(workers+1,x*y),x*y):
                        count=nx*ny*((n+workers-1)//workers)
                        self.assertLessEqual(count,bound)
                        self.assertGreaterEqual(min(count,65535)*max(1,(count+65534)//65535),count)
                    for tile in {0,nx-1,nx*ny-1}:
                        for i in range(x*y):
                            px=tile%nx*x+i%x;py=tile//nx*y+i//x
                            if px>=width or py>=height:continue
                            self.assertEqual((tile,i),(py//y*nx+px//x,py%y*x+px%x))

    def test_independent_spare_and_tie_break(self):
        winners={}
        for y in range(21):
            for x in range(37):
                lane=y%8*8+x%8
                index=(y//2)*19+x//2
                key=(x//8,y//8,(lane>>4)*4+((lane>>1)&3))
                self.assertEqual(winners.setdefault(index,key),key)
        self.assertEqual(len(set(winners.values())),len(winners))
        for a in range(3,16):
            self.assertGreater((a<<6)|63,(a<<6)|62)
            self.assertGreater(((a+1)<<6),(a<<6)|63)

    def test_response_encodes_coloured_loss(self):
        rng=random.Random(12)
        for _ in range(1000):
            local=rng.random();loss=rng.random()*2;covered=rng.randrange(2)
            pack=lambda x:int.from_bytes(struct.pack('<e',x),'little')
            unpack=lambda x:struct.unpack('<e',(x&32767).to_bytes(2,'little'))[0]
            code=(1<<31)|(covered<<15)|(pack(loss)<<16)|pack(local)
            self.assertEqual((code>>15)&1,covered)
            self.assertLess(abs(local-unpack(code)),.00025)
            self.assertLess(abs(loss-unpack(code>>16)),.0005)

    def test_two_at_a_time_keeps_all_distinct_layers(self):
        rng=random.Random(50)
        for n in range(96):
            layers=[(rng.randrange(10),rng.randrange(8),rng.randrange(3)) for _ in range(n)]
            ordered=[]
            while True:
                first=second=None
                for item in layers:
                    if ordered and item<=ordered[-1]:continue
                    if first is None or item<first:first,second=item,first
                    elif first<item and (second is None or item<second):second=item
                if first is None:break
                ordered.append(first)
                if second is None:break
                ordered.append(second)
            self.assertEqual(ordered,sorted(set(layers)))

    def test_control_and_retirement(self):
        with tempfile.TemporaryDirectory() as tmp:
            game=Path(tmp);(game/'world-pages.isolated').touch()
            page.request(game,1,'32:32:128:64:7')
            with self.assertRaises(ValueError):page.request(game,1,'32:32:128:64:7')
            with self.assertRaises(ValueError):page.request(game,2,'32:32:128:16:7')
        words=[0]*48;words[:16]=[2,1,2,1,1,85,11,4,11,4,14,64,100,512,0,1]
        words[16:24]=[1]*8;words[24]=1;words[32:36]=[3,32,30,256];words[36:40]=[11,32,70,256]
        def decode():return page.decode('WORLD_PAGES seq=1 pixels=100 cells=5 shape=4202528 threads=128 flags=16 words='+','.join(map(str,words)))
        self.assertEqual(decode()['ordinary'],11)
        for i in (2,3,5,8,9,10,11,12,13,15,16,17,18,19,21,22,26,27,28,31,32,34):
            words[i]+=1
            with self.assertRaises(ValueError,msg=str(i)):decode()
            words[i]-=1
