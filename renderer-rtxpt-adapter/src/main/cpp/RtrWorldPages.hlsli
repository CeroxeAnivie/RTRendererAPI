// One page per tile. The classifier owns its entire page, so there are no
// global pixel appends, capacity guesses, clears, or cross-group waits.
// Only active ranges are written/read. Each worker descriptor owns <= N
// adjacent tickets of one type from one tile. Oversized grids use the
// existing fused PSO, never truncate a descriptor or a list of layers.
uint2 RtrPageExtent(){
    uint shape=uint(world.origin.w);
    return uint2(shape&255u,(shape>>8)&255u);
}
uint RtrPageWorkers(){return uint(world.origin.w)>>16;}
uint RtrPageArea(){uint2 s=RtrPageExtent();return s.x*s.y;}
uint RtrPageColumns(){uint x=RtrPageExtent().x;return (world.view.x+x-1)/x;}
uint RtrPageCount(){uint y=RtrPageExtent().y;return RtrPageColumns()*((world.view.y+y-1)/y);}
uint RtrPageDirectorySize(){return RtrPageCount()*(RtrPageArea()/RtrPageWorkers());}
uint RtrPageDirectory(uint type,uint index){return 256+8*(type*RtrPageDirectorySize()+index);}
uint RtrPageAddress(uint page,uint slot){return 256+16*RtrPageDirectorySize()+4*(page*RtrPageArea()+slot);}
uint2 RtrPagePixel(uint page,uint ticket){
    uint2 size=RtrPageExtent();uint local=ticket&4095u;
    return uint2(page%RtrPageColumns(),page/RtrPageColumns())*size+uint2(local%size.x,local/size.x);
}
// Byte 0..63: counters. Byte 64..95: two indirect argument triplets and
// counts. Byte 96..127: independent diagnostic counters. The dispatch X
// dimension is clamped at 65535, then Y covers any remaining descriptors.
void RtrPublishPages(uint page,uint type,uint start,uint count){
    if(count==0)return;
    uint size=RtrPageWorkers(),n=(count+size-1u)/size,base=64+type*16;
    uint first,unused;u_Work.InterlockedAdd(base+12,n,first);
    u_Work.InterlockedMax(base,min(65535u,first+n),unused);
    u_Work.InterlockedMax(base+4,(first+n+65534u)/65535u,unused);
    [loop]for(uint i=0;i<n;i++){
        uint length=min(size,count-i*size);
        u_Work.Store2(RtrPageDirectory(type,first+i),uint2(page,(start+i*size)|(length<<16)));
    }
}
bool RtrPageFetch(uint2 group,uint lane,uint type,out uint2 pixel,out uint ticket){
    uint index=group.y*65535u+group.x;
    pixel=0;ticket=0;
    if(index>=u_Work.Load(76+16*type))return false;
    uint2 entry=u_Work.Load2(RtrPageDirectory(type,index));
    if(lane>=(entry.y>>16))return false;
    ticket=u_Work.Load(RtrPageAddress(entry.x,(entry.y&65535u)+lane));
    pixel=RtrPagePixel(entry.x,ticket);return true;
}
