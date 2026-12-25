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
    h.Finish(16,16);
    using Why=RtrVisibilityTrace;
    struct MeshEdit {std::string mesh;bool retainedRows;};
    struct Packet {std::vector<MeshEdit> visibilityEdits;std::vector<int> poseEdits;std::vector<std::string> surfaceGeometries;};
    Packet delta{{{"mesh17",true}},{1},{"mesh17:0"}};
    const uint32_t mixed=Why::Transform|Why::Geometry|Why::Mapping;
    expect(h.CanScope(mixed,delta),"mixed pose, geometry and retained mapping");
    expect(!h.CanScope(mixed|Why::Topology,delta),"topology falls back");
    expect(!h.CanScope(mixed|Why::Identity,delta),"identity falls back");
    delta.surfaceGeometries.push_back("unrelated:0");
    expect(!h.CanScope(mixed,delta),"unrelated mapping falls back");
    delta.surfaceGeometries.clear();delta.visibilityEdits.front().retainedRows=false;
    expect(!h.CanScope(Why::Transform|Why::Geometry,delta),"replacement row falls back");
    expect(h.CanScope(Why::Transform,delta),"pose-only evidence");
    delta.poseEdits.clear();expect(!h.CanScope(Why::Transform,delta),"missing pose evidence falls back");
    h.edits.push_back({"mesh17","mesh17","sheet","reshape",31,2,2,mixed,true,true,true,originals[0],[&]{return world;}});
    h.VertexChanged("mesh17:0");expect(h.previous.has_value(),"scoped vertex update discarded global history");
    auto unrelated=h;unrelated.VertexChanged("mesh1:0");expect(!unrelated.previous,"prefix collision must fall back");
    auto noBounds=h;noBounds.edits.back().before.reset();noBounds.VertexChanged("mesh17:0");expect(!noBounds.previous,"missing old bound falls back");
    auto bounds=h.ResolveEdits(17,true);
    expect(h.previous&&bounds.count==1&&contains(bounds.boxes[0],originals[0])&&contains(bounds.boxes[0],*world),"sweep contains published endpoints");
    auto later=h;later.VertexChanged("mesh17:0");expect(!later.previous,"vertex evidence without a fresh mesh edit falls back");
    h.edits.push_back({"","","entity","pose",0,2,2,Why::Transform,true,true,true,originals[0],[]{return std::nullopt;}});
    h.ResolveEdits(18,true);expect(!h.previous,"unpublished pose invalidates history");
    std::puts("DIRECT_VISIBILITY_HISTORY PASS");
}
