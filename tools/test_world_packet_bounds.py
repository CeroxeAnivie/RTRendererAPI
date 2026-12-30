"""Offline conservative-bound tests. No device, Java runtime, or sample session."""
from collections import deque
from math import ceil, floor
from random import Random
from pathlib import Path
import unittest


def linked(mask, root):
    reached = root & mask
    for _ in range(15):
        nxt = mask & (reached | ((reached & 0x7777) << 1) | ((reached & 0xeeee) >> 1)
                      | (reached << 4) | (reached >> 4))
        if nxt == reached:
            break
        reached = nxt
    return reached


def connected_reference(mask, seed):
    todo = deque([seed])
    seen = 0
    while todo:
        i = todo.popleft()
        if (seen & (1 << i)) or not (mask & (1 << i)):
            continue
        seen |= 1 << i
        x, y = i % 4, i // 4
        for u, v in ((x+1, y), (x-1, y), (x, y+1), (x, y-1)):
            if 0 <= u < 4 and 0 <= v < 4:
                todo.append(4*v+u)
    return seen


def cells(view, grid):
    return [(2*i*view+grid-1)//(2*grid) for i in range(grid+1)]


def collect(tree, root, lo, hi, l1):
    # Parent walk used for each independent regional root. None means that
    # the entire packet is discarded, never that the returned tree is empty.
    pending = depth = 0
    node = root
    result = []
    for _ in range(32):
        lower, upper, radius, children, parent = tree[node]
        delta = [max(0, a-v, u-b) for a,b,u,v in zip(lower,upper,lo,hi)]
        if radius > 0 and (sum(delta) <= radius*1.000008 if l1 else
                           sum(x*x for x in delta) <= radius*radius*1.000008):
            if children:
                if depth >= 31:
                    return None
                pending |= 1 << depth
                depth += 1
                node = children[1]
                continue
            if len(result) == 4:
                return None
            result.append(node)
        if not pending:
            return result
        while depth:
            depth -= 1
            if pending & (1 << depth):
                pending ^= 1 << depth
                node = tree[parent][3][0]
                depth += 1
                break
            parent = tree[parent][4]
    return None


class WorldPackets(unittest.TestCase):
    def test_uncovered_components(self):
        # Plane masks are undirected, stored at the left/top endpoint. No
        # dynamic array of material/primitive IDs is needed in the shader.
        def select(ids, primary):
            valid = right = down = 0
            for i, owner in enumerate(ids):
                if owner is None:
                    continue
                valid |= 1 << i
                if i % 4 and owner == ids[i-1]: right |= 1 << (i-1)
                if i >= 4 and owner == ids[i-4]: down |= 1 << (i-4)
            left, best = valid & ~primary, 0
            while left.bit_count() > max(1, best.bit_count()):
                group = left & -left
                for _ in range(15):
                    nxt = group | (left & (((group & right) << 1) | ((group >> 1) & right)
                                          | ((group & down) << 4) | ((group >> 4) & down)))
                    if group == nxt: break
                    group = nxt
                if group.bit_count() > max(1, best.bit_count()): best = group
                left ^= group
            return best
        self.assertEqual(select([1,2,2,2]+[None]*12,0),14)  # first non-centre is a singleton
        self.assertEqual(select([1,2,2,2]+[None]*12,3),12)  # joined primary stays in bank 0
        self.assertEqual(select([1,None,1,1]+[None]*12,1),12)  # same ID, disconnected
        self.assertEqual(select([(7,True),(7,False),(7,False),None]+[None]*12,0),6)
        rng=Random(176)
        for _ in range(2000):
            ids=[rng.choice([None,0,1,2]) for _ in range(16)]
            primary=rng.getrandbits(16)
            masks=[sum(1<<j for j,x in enumerate(ids) if x==i) & ~primary for i in range(3)]
            groups=[connected_reference(mask,i) for mask in masks for i in range(16)]
            best=max(groups,key=int.bit_count)
            actual=select(ids,primary)
            self.assertIn(actual,groups)
            self.assertEqual(actual.bit_count(),best.bit_count() if best.bit_count()>1 else 0)

    def test_split_cohorts_no_duplicate_or_lost_source(self):
        rng=Random(902)
        split=empty=0
        for _ in range(2000):
            lanes=rng.sample(range(32),rng.randrange(8,33))
            split_at=rng.randrange(4,len(lanes)-3)
            failed=0
            batches=[]
            for group in (lanes[:split_at],lanes[split_at:]):
                n=rng.randint(1,4*len(group))
                roots=[list(range(5*i,5*i+rng.choice([0,0,0,0,1,2,5]))) for i in range(n)]
                collected=[];certified=0
                for rank,lane in enumerate(sorted(group)):
                    count=0
                    for i in range(rank,n,len(group)):
                        if count+len(roots[i])>4:
                            failed|=1<<lane
                            break
                        if not roots[i] and i<32: certified|=1<<i
                        count+=len(roots[i]);collected.extend(roots[i])
                batches.append((sum(1<<i for i in group),roots,collected,certified))
            commits=0
            for mask,roots,leaves,certified in batches:
                if not (failed&mask) and len(leaves)<=12:
                    commits+=1;result=leaves
                else:
                    empty+=certified.bit_count()
                    result=[x for i,values in enumerate(roots) if not (certified>>i)&1 for x in values]
                self.assertEqual(sorted(result),[x for values in roots for x in values])
            split+=commits==1
        self.assertGreater(split,0);self.assertGreater(empty,0)

    def test_single_child_stack_preserves_leaf_order(self):
        rng=Random(536)
        for _ in range(1000):
            # Binary heap: a node can reject its left, right or both children.
            valid=[rng.random()>.28 for _ in range(256)]
            first=[rng.randrange(2) for _ in range(256)]
            def original(i):
                if not valid[i]:return []
                if i>=128:return [i]
                return original(2*i+first[i])+original(2*i+1-first[i])
            pending=depth=0;i=1;result=[]
            while i:
                if valid[i] and i<128:
                    a,b=2*i+first[i],2*i+1-first[i]
                    if valid[a] or valid[b]:
                        pending=(pending&~(1<<depth))|((valid[a] and valid[b])<<depth)
                        depth+=1;i=a if valid[a] else b;continue
                if valid[i] and i>=128:result.append(i)
                while depth:
                    depth-=1;i//=2
                    if pending&(1<<depth):
                        pending^=1<<depth;i=2*i+1-first[i];depth+=1;break
                else:break
            self.assertEqual(result,original(1))

    def test_world_shader_connections(self):
        src=Path(__file__).resolve().parents[1]/'renderer-rtxpt-adapter/src/main/cpp'
        producer=(src/'RtrWorldLighting.hlsl').read_text('utf8')
        display=(src/'RtrWorldShading.hlsl').read_text('utf8')
        core=(src/'RtrNativeLighting.hlsl').read_text('utf8')
        for text,needle in [(producer,'RtrUncoveredComponent('),(display,'primaryMember'),
                            (display,'RtrWorldCompatibleSignals('),(core,'emptyRoots'),(core,'failedLanes&cohort')]:
            self.assertTrue(needle in text,needle)

    def test_detail_slot_is_not_a_normal_or_relief_map(self):
        for policy in range(32):
            for mapped in (False,True):
                block=mapped and (policy&24)!=16
                self.assertEqual(block, mapped and (not policy&16 or bool(policy&8)))
        # Mixed materials resolve policy per primitive, not per geometry.
        self.assertEqual([p&24==16 for p in (23,15,7,31)], [True,False,False,False])

    def test_flux_anchor_identity_and_route(self):
        for view,grid in ((2560,854),(1494,498),(2559,640),(128,128),(9,1)):
            for i in range(grid):
                center=((2*i+1)*view)//(2*grid)
                self.assertEqual(center,floor((i+.5)*view/grid))
                self.assertEqual(((2*center+1)*grid)//(2*view),i)
        for enabled in (False,True):
            for signal in (False,True):
                for opaquePacket in (False,True):
                    for matched in (False,True):
                        for layered in (False,True):
                            header=(16384 if enabled and signal else 0)|(8 if opaquePacket else 0)|0xffff3ff7
                            route=int(enabled)
                            if not layered:
                                if not header&16384:route=0
                                elif header&8:route=2 if matched else 0
                            self.assertEqual(signal and (route==2 or (route==1 and matched)),enabled and signal and matched)

    def test_region_batches_and_sparse_lane_broadcast(self):
        rng=Random(27)
        for _ in range(2500):
            active=rng.sample(range(32),rng.randrange(8,33));split=rng.randrange(4,len(active)-3)
            for group in (active[:split],active[split:]):
                mask=sum(1<<i for i in group);width=len(group)
                roots=rng.randrange(1,width*4+1);visits=[];payload={}
                for lane in group:
                    rank=(mask&((1<<lane)-1)).bit_count()
                    jobs=list(range(rank,roots,width));self.assertLessEqual(len(jobs),4)
                    visits.extend(jobs);payload[lane]=[j for j in jobs if rng.randrange(4)==0]
                self.assertEqual(sorted(visits),list(range(roots)))
                owners=sum(1<<i for i in group if payload[i]);stream=[]
                while owners:
                    lane=(owners&-owners).bit_length()-1
                    self.assertIn(lane,group);stream.extend(payload[lane]);owners&=owners-1
                self.assertEqual(sorted(stream),sorted(j for leaves in payload.values() for j in leaves))
                self.assertEqual(len(set(stream)),len(stream))

    def test_inset_water_contact(self):
        # The geometric plane is offset along the block axis, not along the ray.
        for distance in (3.,15.,64.,128.):
            tol=max(.00002,distance*2**-19)
            for vertical in (0.,.6,1.):
                projection=vertical or 1.
                for incidence in (.01,.2,.7,1.):
                    reach=tol+min(1.,(.001+.5/4096)*projection/incidence)
                    for error in (-.5/4096,0,.5/4096):
                        actual=distance-(.001+error)*projection/incidence
                        self.assertLess(actual,distance-tol)  # strict glass window must miss
                        self.assertTrue(distance-reach<=actual<=distance+tol)
                    self.assertLess(reach,1.)

    def test_response_code_and_packet_extent(self):
        from math import log2
        scale=127/log2(255.)
        for code in range(256):
            gain=code/128 if code<=128 else 2**((code-128)/scale)
            self.assertEqual(round(gain*128 if gain<=1 else 128+scale*log2(gain)),code)
        for width,height in ((854,498),(1280,747),(1,1)):
            for banks in (1,2):
                for words,stride in ((4,64),(5,80)):
                    last=words*(width*height*banks-1)+words-1
                    self.assertEqual(16*(last+1),width*height*banks*stride)

    def test_certified_mask(self):
        def bridge(a,b,linear,holes):
            x0,y0=map(min,zip(a,b));x1,y1=map(max,zip(a,b))
            x1+=linear;y1+=linear
            return max(x1-x0,y1-y0)<=2 and not any(x0<=x<=x1 and y0<=y<=y1 for x,y in holes)
        for x in (0,1,8191,16383):
            for y in (0,1,8191,16383):
                packed=0x30000000 | x | (y<<14)
                self.assertEqual((packed&16383,(packed>>14)&16383),(x,y))
        self.assertTrue(bridge((0,0),(2,2),False,[]))
        self.assertFalse(bridge((0,0),(2,2),False,[(1,1)]))
        self.assertFalse(bridge((0,0),(1,0),True,[(2,1)]))
        self.assertFalse(bridge((0,0),(3,0),False,[]))

    def test_queue_rows(self):
        for count in (0,1,63,64,65,16383,16384,16385,1379607,3824640):
            rows=(count+16383)//16384
            self.assertEqual(sum(min(64,count-i) for i in range(0,rows*16384,64) if i<count),count)

    def test_all_masks(self):
        # Includes holes, diagonals, isolated islands and all row boundaries.
        for mask in range(1, 65536):
            left = mask
            while left:
                root = left & -left
                expected = connected_reference(mask, root.bit_length()-1)
                self.assertEqual(linked(mask,root), expected)
                left ^= expected
        self.assertEqual(linked(0x18, 8), 8)
        self.assertEqual(linked(0x21, 1), 1)

    def test_bank_extent_and_flag_roundtrip(self):
        for view in [1, 2, 7, 31, 2559, 2560, 1494, 3840, 4095]:
            for step in range(1, 9):
                grid = ceil(view / step)
                bounds = cells(view, grid)
                for i, (lo, hi) in enumerate(zip(bounds,bounds[1:])):
                    mid = ((2*i+1)*view)//(2*grid)
                    self.assertTrue(lo <= mid < hi)
                    if view <= 4*grid:
                        self.assertLessEqual(hi-lo, 4)
                    for pixel in range(lo, hi):
                        self.assertEqual(((2*pixel+1)*grid)//(2*view), i)
        for k in range(16):
            flags = (1 << (16+k)) | (k << 8) | 4096 | 255
            self.assertEqual((flags >> 8) & 15, k)
            self.assertEqual(flags >> 16, 1 << k)

    def test_projection_words(self):
        # Exhaustive inclusive horizontal ranges, including lane 31/32.
        for lo in range(64):
            for hi in range(lo,64):
                words = [0,0]
                for word in range(lo//32,hi//32+1):
                    first = lo%32 if word == lo//32 else 0
                    last = hi%32 if word == hi//32 else 31
                    words[word] |= (0xffffffff << first) & (0xffffffff >> (31-last))
                self.assertEqual(words[0] | words[1] << 32, ((1 << (hi-lo+1))-1) << lo)

    def test_projection_is_conservative(self):
        rng = Random(61)
        for _ in range(4000):
            base = rng.uniform(-50000,50000)
            width = 10**rng.uniform(-3,4)
            pad = max(1e-5, (abs(base)+width)*3.1e-5)
            scale = 64 / (width+4*pad)
            start = base-2*pad
            a,b = sorted([rng.uniform(base,base+width) for _ in range(2)])
            low = floor((a-start-pad)*scale)
            high = floor((b-start+pad)*scale)
            for sample in [a,b,rng.uniform(a,b)]:
                projected = floor((sample-start+rng.uniform(-.49,.49)*pad)*scale)
                self.assertTrue(0 <= low <= projected <= high < 64)

    def test_wave_conservative_union(self):
        rng = Random(117)
        for l1 in [False,True]:
            accepted = fallback = 0
            for _ in range(600):
                tree = []
                def build(depth,parent):
                    ix = len(tree)
                    tree.append(None)
                    if depth:
                        children = [build(depth-1,ix),build(depth-1,ix)]
                        lo = list(map(min,zip(*(tree[k][0] for k in children))))
                        hi = list(map(max,zip(*(tree[k][1] for k in children))))
                        radius = max(tree[k][2] for k in children)
                    else:
                        children = []
                        lo = [rng.uniform(-4,4) for _ in range(3)]
                        hi = [x+rng.random() for x in lo]
                        radius = rng.uniform(0,5)
                    tree[ix] = lo,hi,radius,children,parent
                    return ix
                build(rng.randrange(1,6),None)
                points = [[rng.uniform(-1,1) for _ in range(3)] for _ in range(12)]
                hits = collect(tree,0,list(map(min,zip(*points))),list(map(max,zip(*points))),l1)
                if hits is None:
                    fallback += 1
                    continue
                accepted += 1
                self.assertEqual(len(hits),len(set(hits)))
                for i,(lo,hi,radius,children,_) in enumerate(tree):
                    if children:
                        continue
                    for p in points:
                        ds = [max(a-x,x-b,0) for a,b,x in zip(lo,hi,p)]
                        if (sum(ds) <= radius*1.000004 if l1 else
                                max(ds) <= radius and sum(x*x for x in ds) <= radius*radius*1.000004):
                            self.assertIn(i,hits)
            self.assertGreater(accepted,0)
            self.assertGreater(fallback,0)


if __name__=='__main__':
    unittest.main()
