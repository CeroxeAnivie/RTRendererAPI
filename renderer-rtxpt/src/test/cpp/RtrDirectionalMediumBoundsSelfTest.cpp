#include "../../main/cpp/rtxpt_directional_medium_bounds.h"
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
    const dm::box3 local(dm::float3(-1,-2,-3),dm::float3(1,2,3));
    const float pose[12]={0,-2,0,4, 3,0,0,-10, 0,0,.5f,2};
    const auto transformed=TransformDirectionalMediumBounds(local,pose,.125f);
    require(dm::all(transformed.m_mins==dm::float3(-.5f,-13.5f,0)),"incorrect transformed minimum");
    require(dm::all(transformed.m_maxs==dm::float3(8.5f,-6.5f,4)),"incorrect transformed maximum");
    require(TransformDirectionalMediumBounds(local,pose,.25f).m_maxs.x==9,"epsilon did not enter world bounds");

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
