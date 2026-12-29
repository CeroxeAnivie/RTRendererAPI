#include "../../main/cpp/rtxpt_visibility_history.h"
#include "../../main/cpp/rtxpt_direct_regions.h"
#include <cstdlib>
#include <cstdio>

static void expect(bool ok,const char* detail){if(!ok){std::fprintf(stderr,"FAIL: %s\n",detail);std::exit(1);}}
static bool contains(const RtrVisibilityBox& outer,const RtrVisibilityBox& inner){
    for(unsigned j=0;j<3;j++)if(outer.lo[j]>inner.lo[j]||outer.hi[j]<inner.hi[j])return false;
    return true;
}
static void regional(){
    using namespace rtr::direct;
    struct Constants {std::array<float,96> words{};std::array<uint32_t,4> cameraSlots{},opticalViewport{};std::array<float,4> exteriorMedium{};};
    using Cache=Regions<Constants>;
    Cache cache;Cache::Key key{};LightChanges lights;
    // Inverse projection with an eye at the origin, camera looking down -Z.
    auto& w=key.parameters.words;
    w[0]=w[5]=w[11]=-1;w[14]=1;w[15]=2;
    w[16]=w[21]=w[26]=1;w[35]=1;w[36]=0;w[58]=.002f;
    constexpr uint32_t signals=1|2|4|8|16|32|256|512;
    auto noLights=[](const Box&,const auto&){return true;};
    auto begin=[&](uint64_t frame){return cache.Begin(frame,key,161,113,signals,lights,1,0,false,noLights);};
    expect(begin(1).full,"cold region fell through");
    cache.Finish(1,true);
    w[73]=1; // generation-only publication, no receiver payload changes
    auto stable=begin(2);
    expect(!stable.full&&stable.unchanged&&!stable.count,"continuous owned publication not reusable");
    cache.Finish(2,true);
    {
        auto disjoint=cache;
        const Box left{{-30.f,-1.f,-120.f},{-29.f,1.f,-119.f}},right{{29.f,-1.f,-120.f},{30.f,1.f,-119.f}};
        expect(disjoint.AddGeometry(left,[&]{return std::optional<Box>{right};},1),"endpoint journal rejected");
        auto moved=disjoint.key;disjoint.poseGeneration=moved.geometry=1;
        auto work=[&](bool split){return disjoint.Work(moved,2048,1024,15,lights,1,0,noLights,split);};
        auto oldPlan=work(false),newPlan=work(true);
        expect(!oldPlan.full&&!newPlan.full&&oldPlan.count==1&&newPlan.count==2,"did not eliminate the empty swept region");
        auto cost=[](const Plan& p){unsigned total=4*p.count;for(unsigned i=0;i<p.count;i++){
            auto r=p.regions[i];total+=(r.right-r.x)*(r.bottom-r.y);}return total;};
        expect(cost(newPlan)<cost(oldPlan),"endpoint dispatch and setup exceeded swept work");
        for(const auto& b:{left,right}){
            Projection projection{{},moved.parameters.words.data(),2048,1024};Plan required;
            expect(projection.Init()&&projection.Include(required,Expand(b,.004),15)&&required.count==1,"missing endpoint");
            auto wanted=required.regions[0];bool found=false;
            for(unsigned i=0;i<newPlan.count;i++){auto r=newPlan.regions[i];found|=r.x<=wanted.x&&r.y<=wanted.y&&r.right>=wanted.right&&r.bottom>=wanted.bottom;}
            expect(found,"old or new endpoint not invalidated");
        }
        moved.rasterGeneration++;
        expect(work(true).full,"a new owner reused endpoint lighting");
    }
    Box old{{-1.2f,-.2f,-120.f},{-.9f,.2f,-119.f}};
    Box current{{1.f,-.3f,-121.f},{1.2f,.2f,-120.f}};
    expect(cache.AddGeometry(old,[&]{return std::optional<Box>{current};},8),"secondary edit not journaled");
    key.geometry=cache.poseGeneration=1;
    auto wet=begin(3);
    expect(!wet.full&&wet.count&&wet.writes==(1|16),"secondary motion touched independent signals");
    cache.Finish(3,true);
    struct Analytic {std::array<float,4> positionType,directionRange;};
    lights.Analytic(Analytic{{-.2f,0,-3,1},{0,0,0,.15f}});
    key.analytic++;
    auto light=begin(4);
    expect(!light.full&&light.count&&light.writes==(1|16|32|256),"light edit overwrote receiver/indirect/relief");
    cache.Finish(4,false,"fixture-output-failed");
    expect(begin(5).full,"failed partial output promoted its ownership");
    cache.Finish(5,true);
    expect(begin(7).full,"skipped frame used non-contiguous evidence");
    cache.Finish(7,true);
    expect(cache.AddGeometry(old,[&]{return std::optional<Box>{current};},4),"bounce edit not journaled");
    key.geometry=cache.poseGeneration=2;
    const uint32_t one=1;std::memcpy(&w[43],&one,4);
    expect(begin(8).full,"raw nonzero GI samples did not force a full update");
    cache.Finish(8,true);
    expect(!cache.AddGeometry(std::nullopt,[&]{return std::optional<Box>{current};},2),"unknown old geometry accepted");
    expect(begin(9).full,"unknown edit failed to invalidate output");
    cache.Finish(9,true);
    w[43]=0;
    expect(begin(10).full,"GI policy change ignored");cache.Finish(10,true);

    struct Owner {
        bool publishedPoseValid=true;
        std::array<float,12> publishedPose={1,0,0,0,0,1,0,0,0,0,1,0};
    };
    struct Edit {const char* kind="deform";uint32_t channels=1;bool retainedRows=true;Box nextLocal;};
    struct PoseEdit {std::string name;std::weak_ptr<Owner> owner;Box local;std::optional<Box> before;};
    struct Changes {
        bool topology=false,attributes=true,unscopedRegionalAttributes=false,materials=false,textures=false,
            coverageChanged=false,materialDomainsChanged=false,requiresCoverageRebuild=false,visibilityGeometry=true,
            visibilityMaterial=false,visibilityTexture=false,transforms=false;
        std::vector<int> deformedMeshes{1},buildMeshes,materialPolicyChanges,materialOpacityChanges,retiredGeometries,
            reshapedMeshes,surfaceGeometries,renamedGeometries,reboundMeshes,retiredInstances;
        std::vector<Edit> visibilityEdits;
        std::vector<PoseEdit> poseEdits;
    } changes;
    const Box before{{-.18f,-.2f,-120.f},{.12f,.2f,-120.f}},later{{.25f,-.2f,-120.f},{.45f,.2f,-120.f}};
    Edit deform;deform.nextLocal=later;changes.visibilityEdits.push_back(deform);
    auto a=std::make_shared<Owner>(),b=std::make_shared<Owner>();
    a->publishedPose[3]=-49;b->publishedPose[3]=49;
    auto visit=[&](const Edit&,const auto& add){
        add("left",true,before.World(a->publishedPose.data()),true,a);
        add("right",true,before.World(b->publishedPose.data()),true,b);
    };
    auto roles=[](const std::string&){return 1u;};
    cache.SceneChanges(changes,++key.geometry,roles,visit);
    expect(cache.poses.size()==2,"position edit failed to journal both live users");
    auto shared=begin(11);
    expect(!shared.full&&shared.count==2&&shared.writes==signals,"shared deformation did not update separated primary regions");
    Projection projection{{},w.data(),161,113};expect(projection.Init(),"fixture inverse projection rejected");
    {
        Box rear{{-.25f,-.25f,2.f},{.25f,.25f,3.f}};
        Plan culled;
        expect(projection.Include(culled,rear,signals)&&!culled.count,"disjoint finite support needlessly dirtied the screen");
        const float sourceBehind[]={0,0,1};
        expect(!projection.Include(culled,rear,signals,sourceBehind),"rear caster extrusion intersecting the eye was discarded");
    }
    for(const auto& owner:{a,b})for(const Box& local:{before,later}){
        Plan probe;expect(projection.Include(probe,*local.World(owner->publishedPose.data()),signals)&&probe.count==1,"fixture receiver missing");
        const auto wanted=probe.regions[0];bool enclosed=false;
        for(unsigned i=0;i<shared.count;i++){auto r=shared.regions[i];enclosed|=r.x<=wanted.x&&r.y<=wanted.y&&r.right>=wanted.right&&r.bottom>=wanted.bottom;}
        expect(enclosed,"one shared user's old/new envelope escaped dispatch");
    }
    cache.Finish(11,true);
    changes.unscopedRegionalAttributes=true;
    cache.SceneChanges(changes,++key.geometry,roles,visit);
    auto mixedEdit=begin(12);
    expect(mixedEdit.full&&std::strcmp(mixedEdit.reason,"scene-attributes")==0,"mixed normal-only mesh retained stale evidence");
    cache.Finish(12,true);changes.unscopedRegionalAttributes=false;
    changes.visibilityEdits[0].channels=3;
    cache.SceneChanges(changes,++key.geometry,roles,visit);
    expect(begin(13).full,"position and normal edit bypassed the proof");cache.Finish(13,true);
    changes.visibilityEdits[0].channels=1;
    cache.SceneChanges(changes,++key.geometry,roles,[&](const Edit&,const auto& add){
        add("left",true,before.World(a->publishedPose.data()),true,a);
        add("retired",true,before.World(b->publishedPose.data()),false,b);
    });
    expect(begin(14).full,"retired user was retained");cache.Finish(14,true);
    expect(cache.AddGeometry(old,[&]{return std::optional<Box>{current};},2),"caster edit not journaled");
    key.geometry=cache.poseGeneration=key.geometry+1;
    auto caster=cache.Begin(15,key,161,113,signals,lights,1,0,false,
        [&](const Box&,const auto& include){return include(Box{{-.5f,-.5f,-4.1f},{.5f,.5f,-3.9f}});});
    expect(!caster.full&&caster.count&&caster.writes==(1|16|32|256),"bounded local shadow overwrote unrelated channels");
    cache.Finish(15,true);
    w[71]=2;expect(begin(16).full,"coverage policy change ignored");cache.Finish(16,true);
    expect(cache.AddGeometry(before,[&]{return std::optional<Box>{later};},2),"filtered caster edit not journaled");
    key.geometry=cache.poseGeneration=key.geometry+1;
    auto filtered=begin(17);
    expect(filtered.full&&std::strcmp(filtered.reason,"shadow-dependencies")==0,"grazing receiver footprint incorrectly bounded");
    cache.Finish(17,true);
    expect(cache.AddGeometry(before,[&]{return std::optional<Box>{later};},4|32),"GI/medium edit not journaled");
    key.geometry=cache.poseGeneration=key.geometry+1;
    auto optical=begin(18);
    expect(!optical.full&&!optical.count&&!optical.writes&&!optical.unchanged,"non-direct motion is not an unchanged frame");
    Derivatives<Constants> noRectangles;
    Plan retained;retained.full=false;retained.unchanged=true;
    noRectangles.Begin(retained,key.parameters,6,8,2,false,false);
    expect(!noRectangles.Begin(optical,key.parameters,6,8,2,false,true),"zero rectangles alone cannot retain derivative evidence");
    cache.Finish(18,false,"cancelled");
    expect(begin(19).full,"cancelled owner became reusable");cache.Finish(19,true);
    for(unsigned i=0;i<129;i++)lights.Analytic(Analytic{{0,0,-3,1},{0,0,0,.01f}});
    expect(lights.unknown&&begin(20).full,"over-limit source endpoints still reused output");
    cache.Finish(20,true);
    lights.Analytic(Analytic{{0,0,-3,1},{0,0,0,1.9f}});
    ++key.analytic;
    auto expensive=begin(21);
    expect(expensive.full&&std::strcmp(expensive.reason,"area-limit")==0,"large projected support was dispatched as regions");
    cache.Finish(21,true);
    expect(cache.AddGeometry(before,[&]{return std::optional<Box>{later};},1),"pose edit not journaled");
    key.geometry=cache.poseGeneration=key.geometry+1;
    auto drift=cache.Begin(22,key,161,113,signals,lights,2,0,false,noLights);
    expect(drift.full&&std::strcmp(drift.reason,"untracked-light-count")==0,"pose masked a missing light edit");
    cache.Finish(22,true);
    std::memcpy(&w[43],&one,4);
    expect(begin(23).full,"GI transition reused a direct-only packet");cache.Finish(23,true);
    auto steadyGi=begin(24);
    expect(steadyGi.full&&!steadyGi.unchanged&&std::strcmp(steadyGi.reason,"indirect-ray-dependencies")==0,
        "equal GI inputs bypassed the direct-only eligibility guard");
    Plan planes;
    expect(planes.Add({0,0,2,2,1|16})&&planes.Add({5,5,6,6,2|4})&&planes.count==2&&planes.writes==(1|2|4|16),
        "disjoint rectangles lost their signal masks");
    expect(planes.regions[0].writes==(1|16)&&planes.regions[1].writes==(2|4),
        "disjoint rectangles expanded each other's store masks");
    expect(planes.Add({2,1,3,2,32})&&planes.count==2&&planes.regions[1].writes==(1|16|32),
        "merged rectangle did not preserve both sets of stores");

    // Raster proof eligibility is independent of an unchanged scene/BVH.
    Cache ownership; Cache::Key ownerKey{};LightChanges ownerLights;
    ownerKey.parameters=key.parameters;ownerKey.parameters.words[43]=0;ownerKey.parameters.words[71]=0;
    auto next=[&](uint64_t frame){return ownership.Begin(frame,ownerKey,161,113,signals,ownerLights,1,0,false,noLights);};
    expect(next(1).full,"cold owner cache fell through");ownership.Finish(1,true);
    ownerKey.rasterGeneration=1;
    auto raster=next(2);
    expect(raster.full&&std::strcmp(raster.reason,"raster-ownership")==0,"changed raster generation reused owner evidence");ownership.Finish(2,true);
    expect(next(3).unchanged,"unchanged raster ownership was not reusable");ownership.Finish(3,true);
    ownerKey.settingsGeneration=1;
    auto settings=next(4);
    expect(settings.full&&std::strcmp(settings.reason,"sampling-settings")==0,"settings generation must invalidate even with identical dimensions");ownership.Finish(4,true);
    ownerKey.rasterGeneration=2;
    expect(next(5).full,"raster allocation transition must clear retained evidence");ownership.Finish(5,true);

    auto unchanged=next(6);ownership.Finish(6,true);
    expect(unchanged.unchanged,"direct already lost its clean frame");
    Derivatives<Constants> derivatives;
    expect(!derivatives.Begin(unchanged,ownerKey.parameters,5,7,1,false,false),"cold derived planes must be built");
    expect(derivatives.Begin(unchanged,ownerKey.parameters,5,7,1,false,true),"settled derived planes should be reusable");
    expect(!derivatives.Begin(unchanged,ownerKey.parameters,6,7,1,false,true),"optical edit with same direct planes must recompute transport");
    expect(!derivatives.Begin(unchanged,ownerKey.parameters,6,8,1,false,true),"medium edit must not reuse old optical planes");
    expect(!derivatives.Begin(unchanged,ownerKey.parameters,6,8,2,false,true),"variant change must not reuse incompatible storage");
    auto opticalParameters=ownerKey.parameters;opticalParameters.words[95]=1;
    expect(!derivatives.Begin(unchanged,opticalParameters,6,8,2,false,true),"late optical parameters cannot be ignored with static direct coverage");
    auto animated=opticalParameters;animated.words[76]=1;
    expect(!derivatives.Begin(unchanged,animated,6,8,2,true,true),"current optical animation is independent of unchanged direct coverage");
    expect(!derivatives.Begin(unchanged,animated,6,8,2,true,false),"failed/non-contiguous publication may not promote derived planes");
}
int main(){
    regional();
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
