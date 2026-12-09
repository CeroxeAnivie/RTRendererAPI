#include "../../main/cpp/rtxpt_visibility_history.h"
#include <cstdlib>
#include <cstdio>

static void expect(bool ok,const char* detail){if(!ok){std::fprintf(stderr,"FAIL: %s\n",detail);std::exit(1);}}
static bool contains(const RtrVisibilityBox& outer,const RtrVisibilityBox& inner){
    for(unsigned j=0;j<3;j++)if(outer.lo[j]>inner.lo[j]||outer.hi[j]<inner.hi[j])return false;
    return true;
}
int main(){
    RtrVisibilityBoxes merged;std::array<RtrVisibilityBox,17> originals{};
    for(unsigned i=0;i<originals.size();i++){
        const float t=float(i);originals[i]={{t,-t,t*t},{t+.25f,1.f-t,t*t+3.f}};merged.Add(originals[i]);
    }
    expect(merged.count==4,"bounded storage");
    for(auto& b:originals){bool covered=false;for(unsigned i=0;i<merged.count;i++)covered|=contains(merged.boxes[i],b);expect(covered,"compaction lost a caster");}
    const std::array<float,12> shear={-2.f,1.f,0.f,9.f,0.f,1.f,3.f,20.f,1.f,0.f,1.f,1.f};
    auto world=originals[2].World(shear.data());expect(world.has_value(),"affine caster bounds");
    for(unsigned i=0;i<8;i++){
        const auto& b=originals[2];float x=(i&1)?b.hi[0]:b.lo[0],y=(i&2)?b.hi[1]:b.lo[1],z=(i&4)?b.hi[2]:b.lo[2];
        RtrVisibilityBox point;point.lo=point.hi={9-2*x+y,20+y+3*z,1+x+z};expect(contains(*world,point),"transformed corner excluded");
    }
    RtrVisibilitySweeps sweeps;
    expect(sweeps.Publish(7,merged).count==4,"initial dirty set");
    for(unsigned i=8;i<=10;i++)expect(sweeps.Publish(i,{}).count==4,"old witness may still be read");
    expect(sweeps.Publish(11,{}).count==0,"expired region was retained");
    RtrVisibilityHistory h;std::array<float,96> w{};
    for(unsigned i=0;i<4;i++){w[i*5]=1;w[16+i*5]=1;}
    w[46]=w[47]=w[56]=w[89]=1;w[71]=6;
    h.BeginFrame();expect(!h.Record(w.data(),96,10).historyAvailable,"uninitialized evidence");h.Finish(10,10);
    h.BeginFrame();w[37]=.01f;w[19]=w[32]=.04f;
    expect(h.Record(w.data(),96,11).historyAvailable,"ordinary translation and jitter discarded history");h.Finish(11,11);
    h.BeginFrame();w[44]=.1f;expect(!h.Record(w.data(),96,12).historyAvailable,"light direction changed");h.Finish(12,12);
    h.BeginFrame();expect(!h.Record(w.data(),96,14).historyAvailable,"skipped frame");h.Finish(14,14);
    h.BeginFrame();expect(h.Record(w.data(),96,15).historyAvailable,"history failed to recover");h.Finish(15,15,RtrVisibilityTrace::Failed);
    h.BeginFrame();expect(!h.Record(w.data(),96,16).historyAvailable,"failed frame was promoted");
    std::puts("DIRECT_VISIBILITY_HISTORY PASS");
}
