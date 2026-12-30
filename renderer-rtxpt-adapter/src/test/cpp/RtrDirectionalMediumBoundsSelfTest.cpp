#include "../../main/cpp/rtxpt_directional_medium_bounds.h"
#include "../../main/cpp/rtxpt_contour_caster_index.h"
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace dm=donut::math;
using rtr::optical::DirectionalMediumBounds;
using rtr::optical::TransformDirectionalMediumBounds;

static void require(bool condition,const char* message){
    if(!condition){std::fprintf(stderr,"%s\n",message);std::exit(1);}
}

int main(){
    // Along +Z, a footprint contains any point in [x0,x1]. A thin pane in
    // that interval must survive culling even when its centre ray misses.
    DirectionalMediumBounds casters;
    rtr::optical::ContourCasterIndex index;
    const auto intersects=[&](float x0,float x1){
        auto nodes=index.Build(casters.Rows());bool hit=false;
        for(uint32_t i=0;i<nodes.front().end;){auto& n=nodes[i];
            require(n.end>i&&n.end<=nodes.size(),"invalid threaded subtree");
            if(n.upper.x<x0||n.lower.x>x1||n.upper.z<0){i=n.end;continue;}
            if(n.leaf){hit=true;break;}++i;
        }
        return hit;
    };
    require(!intersects(-1,1),"empty caster index is not empty");
    for(int x=-8;x<=8;++x)casters.Set(std::to_string(x),dm::box3(dm::float3(x+.4f,0,1),dm::float3(x+.45f,1,2)));
    for(int x=-8;x<=8;++x){
        require(!intersects(float(x),float(x)),"ray outside thin geometry was not culled");
        require(intersects(x-.48f,x+.48f),"footprint containing a missed thin caster was dropped");
    }
    casters.Erase("0");require(!intersects(-.48f,.48f),"retired caster remains in index");
    const dm::box3 local(dm::float3(-1,-2,-3),dm::float3(1,2,3));
    const float pose[12]={0,-2,0,4, 3,0,0,-10, 0,0,.5f,2};
    const auto transformed=TransformDirectionalMediumBounds(local,pose,.125f);
    require(dm::all(transformed.m_mins==dm::float3(-.5f,-13.5f,0)),"incorrect transformed minimum");
    require(dm::all(transformed.m_maxs==dm::float3(8.5f,-6.5f,4)),"incorrect transformed maximum");
    require(TransformDirectionalMediumBounds(local,pose,.25f).m_maxs.x==9,"epsilon did not enter world bounds");

    // Two disconnected faces and a triangle spanning multiple bins. The
    // coarse outer box is unchanged when an interior vertex moves.
    uint32_t ids[]={0,1,2,3,4,5,0,5,6};
    struct Input {
        struct {const uint8_t* data;uint32_t count;} canonicalIndices;
        std::array<float,21> positions;
    } source{{reinterpret_cast<const uint8_t*>(ids),9},
        {-1,-2,-3, -.9f,-2,-3, -1,-1,-3, 1,2,3, 1,1,3, .8f,2,3, 0,0,0}};
    const auto build=[&]{return rtr::optical::DirectionalTriangleBoxes(source,local,pose,.001f);};
    const auto parts=build();require(parts.size()==3,"triangle buckets not separated");
    for(unsigned i=0;i<9;i+=3){
        bool found=false;
        for(const auto& box:parts){
            bool covers=true;
            for(unsigned j=i;j<i+3;++j){
                const auto* p=source.positions.data()+3*ids[j];
                dm::float3 transformedPoint(4-2*p[1],3*p[0]-10,2+.5f*p[2]);
                covers&=dm::all(transformedPoint>=box.m_mins)&&dm::all(transformedPoint<=box.m_maxs);
            }
            found|=covers;
        }
        require(found,"bucket cropped a transformed triangle");
    }
    DirectionalMediumBounds detailed;
    detailed.Set("a",transformed,parts);const auto before=detailed.Revision();
    detailed.Set("a",transformed,build());require(detailed.Revision()==before,"stable detail invalidated");
    source.positions[3]=-.7f;detailed.Set("a",transformed,build());
    require(detailed.Revision()!=before,"interior change missed");
    ids[7]=99;require(build().empty(),"bad index kept partial evidence");
    detailed.Set("a",transformed,build());
    require(detailed.Rows().size()==1&&detailed.Rows()[0].parts.empty(),"missing detail lost outer bound");

    DirectionalMediumBounds media;
    media.Set("stationary",local);
    const auto stableRevision=media.Revision();
    media.Set("stationary",local);
    require(media.Revision()==stableRevision,"unchanged bounds invalidated the aperture");
    for(unsigned i=0;i<512;++i)media.Set("medium-"+std::to_string(i),transformed);
    media.Erase("stationary");
    require(*media.Rows().front().name=="medium-511","retirement did not close the dense row gap");
    media.Set("medium-511",local);
    require(dm::all(media.Rows().front().bounds.m_mins==local.m_mins),"moved row lost its index");
    media.Set("medium-511",dm::box3::empty());
    const auto infinite=std::numeric_limits<float>::infinity();
    media.Set("medium-510",dm::box3(dm::float3(0.f),dm::float3(infinite)));
    require(media.Rows().size()==510,"invalid bounds remained in the projected domain");
    const auto populatedRevision=media.Revision();
    media.Clear();
    require(media.Rows().empty()&&media.Revision()!=populatedRevision,"scene clear kept aperture revision");
    media.Set("medium-511",local);
    require(media.Rows().size()==1&&*media.Rows().front().name=="medium-511","reused identity kept a prior row");
    std::puts("directional medium bounds: transform, epsilon, stable rows, retirement and scene reset passed");
}
