"""Offline conservative-bound tests. No device, Java runtime, or sample session."""
from collections import deque
from math import ceil, floor
from random import Random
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
