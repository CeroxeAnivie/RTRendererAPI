#pragma once
#include "RtrReplayLayout.h"
#include "rtxpt_visibility_bounds.h"
#include "rtxpt_surface_trace.h"
#include <memory>
#include <vector>

// Each light page spans two sections per axis. One byte per grid face,
// two bits per quadrant: 0 unknown, 1 clear, 2 fully occluded.
struct RtrSurfaceCache {
    using Box=RtrVisibilityBox;
    using Point=std::array<float,3>;
    struct Lamp {
        Point p{},extent{};
        float range=0,guard=0,aperture=0;
        bool operator==(const Lamp&)const=default;
        Box Domain()const{
            Box b;
            for(int i=0;i<3;++i){b.lo[i]=p[i]-16.5f;b.hi[i]=p[i]+16.5f;}
            return b;
        }
    };
    struct Coeff {Point center;float range;Point rgb;float intensity;};
    static_assert(sizeof(Coeff)==RTR_SURFACE_COEFF_BYTES);
    static_assert(RTR_SURFACE_LIGHTS<=RTR_SURFACE_PAGE_MASK);
    static_assert((RTR_SURFACE_SOURCE_MASK<<RTR_SURFACE_SOURCE_SHIFT)==RTR_SURFACE_INTERIOR-(RTR_SURFACE_PAGE_MASK+1));
    static constexpr uint64_t TableBytes=RTR_SURFACE_ENTRIES*4+RTR_SURFACE_LIGHTS*sizeof(Coeff);
    struct Tile {
        Lamp lamp{};std::vector<uint8_t> page;
        // Separate proof domain: never let a trimmed beam certify the rim.
        std::vector<uint8_t> interior;
        // A real receiver face exists even if this emitter cannot reach it
        // or its visibility proof is inconclusive. Keep those facts separate.
        std::vector<uint32_t> faces;
        uint32_t generation=0,bright=0,dark=0;bool baked=false;
    };
    struct Primitive {
        Box b;int plane=-1;bool opaque=false;uint32_t mesh=0,triangle=~0u;
        std::array<Point,3> vertices{};
    };
    RtrSurfaceTrace* trace=nullptr;
    using Trace=RtrSurfaceTrace;
    static uint32_t Bits(float v){return Trace::F(v);}
    unsigned tracePage=0,traceSlot=0,traceMoving=0,traceKey=0,traceInset=0;
    struct Cause {unsigned kind=0,index=~0u,axis=3;float actual=0,limit=0;};
    static int UnitFace(const Box& b,const Point* pts){
        for(int k=0;k<3;++k){
            if(b.lo[k]!=b.hi[k]||b.lo[k]!=std::round(b.lo[k]))continue;
            int u=(k+1)%3,v=(k+2)%3;
            for(int i:{u,v})if(std::abs(b.lo[i]-std::round(b.lo[i]))>.001f||b.hi[i]-b.lo[i]<1||b.hi[i]-b.lo[i]>1.002f)return -1;
            unsigned bits[2]{};
            for(int c=0;c<6;++c){const auto& p=pts[c];
                if(p[k]!=b.lo[k]||(p[u]!=b.lo[u]&&p[u]!=b.hi[u])||(p[v]!=b.lo[v]&&p[v]!=b.hi[v]))return -1;
                bits[c/3]|=1u<<((p[u]==b.hi[u])+2*(p[v]==b.hi[v]));}
            unsigned common=bits[0]&bits[1];
            if((bits[0]|bits[1])==15&&(common==6||common==9)&&bits[0]!=common&&bits[1]!=common)return k;
        }
        return -1;
    }
    static bool EmitterBody(const Lamp& l,const Box& b){
        float d=0;
        for(int i=0;i<3;++i){float r=std::max(std::abs(b.lo[i]-l.p[i]),std::abs(b.hi[i]-l.p[i]));
            if(!l.guard&&r>.5f)return false;d+=r*r;}
        return !l.guard||(l.guard>.01f&&d<(l.guard-.01f)*(l.guard-.01f));
    }
    static bool Overlap(const Box& a,const Box& b){
        for(int i=0;i<3;++i)if(a.hi[i]<=b.lo[i]||a.lo[i]>=b.hi[i])return false;
        return true;
    }
    // Intersect the swept rectangle against b. At parameter t every axis is
    // bounded by the interpolation of the receiver and aperture intervals.
    struct Beam {
        Box start,end;
        Point lower{},upper{};
        Beam(Box a,Box b):start(a),end(b){
            for(int i=0;i<3;++i){
                lower[i]=1.f/(b.lo[i]-a.lo[i]);upper[i]=1.f/(b.hi[i]-a.hi[i]);
            }
        }
        bool Touches(const Box& b)const{
            float first=0,last=1;
            for(int i=0;i<3;++i){
                if(start.lo[i]==end.lo[i]){if(start.lo[i]>b.hi[i])return false;}
                else {float t=(b.hi[i]-start.lo[i])*lower[i];if(lower[i]>0)last=std::min(last,t);else first=std::max(first,t);}
                if(start.hi[i]==end.hi[i]){if(start.hi[i]<b.lo[i])return false;}
                else {float t=(b.lo[i]-start.hi[i])*upper[i];if(upper[i]>0)first=std::max(first,t);else last=std::min(last,t);}
                if(first>last+.00001f)return false;
            }
            return true;
        }
        bool Separates(const std::array<Point,3>& triangle)const{
            using D=std::array<double,3>;
            // Express the swept box as n*x + slope*t <= limit. Eliminate t
            // by comparing every lower bound with every upper bound, then
            // clip the triangle by those planes. Expand each plane outward.
            struct Constraint {D n;double slope,limit;};
            Constraint c[8]{{{},-1,0},{{},1,1}};
            for(int a=0;a<3;++a){
                if(!std::isfinite(start.lo[a])||!std::isfinite(start.hi[a])||
                   !std::isfinite(end.lo[a])||!std::isfinite(end.hi[a]))return false;
                auto& lo=c[2+2*a];auto& hi=c[3+2*a];
                // start.lo + t*(end.lo-start.lo) <= triangle[0]+x
                lo.n[a]=-1;lo.slope=double(end.lo[a])-start.lo[a];lo.limit=double(triangle[0][a])-start.lo[a];
                hi.n[a]=1;hi.slope=double(start.hi[a])-end.hi[a];hi.limit=double(start.hi[a])-triangle[0][a];
            }
            std::array<D,64> polygon{},next{};
            unsigned count=3;
            for(int i=0;i<3;++i)for(int a=0;a<3;++a){
                if(!std::isfinite(triangle[i][a]))return false;
                polygon[i][a]=double(triangle[i][a])-triangle[0][a];
            }
            auto clip=[&](const D& n,double limit){
                limit+=.0001*(std::abs(n[0])+std::abs(n[1])+std::abs(n[2]));
                auto dist=[&](const D& p){return n[0]*p[0]+n[1]*p[1]+n[2]*p[2]-limit;};
                unsigned size=0;
                for(unsigned i=0;i<count;++i){
                    const auto& a=polygon[i];const auto& b=polygon[(i+1)%count];
                    const double x=dist(a),y=dist(b);
                    if(x<=0){if(size==next.size())return false;next[size++]=a;}
                    if((x<0&&y>0)||(x>0&&y<0)){
                        if(size==next.size())return false;
                        const double t=x/(x-y);
                        for(int axis=0;axis<3;++axis)next[size][axis]=std::lerp(a[axis],b[axis],t);
                        ++size;
                    }
                }
                polygon.swap(next);count=size;return !count;
            };
            for(const auto& a:c){
                if(a.slope==0&&clip(a.n,a.limit))return true;
                if(a.slope>=0)continue;
                for(const auto& b:c)if(b.slope>0){
                    // Eliminate t from every lower/upper bound pair.
                    D n;for(int i=0;i<3;++i)n[i]=b.slope*a.n[i]-a.slope*b.n[i];
                    if(clip(n,b.slope*a.limit-a.slope*b.limit))return true;
                }
            }
            return false;
        }
        bool Covered(const Primitive& p,Cause* cause=nullptr)const{
            int k=p.plane;if(k<0||!p.opaque)return false;
            float h=p.b.lo[k];
            if(!((start.hi[k]<h-.01f&&end.lo[k]>h+.6f)||(start.lo[k]>h+.01f&&end.hi[k]<h-.6f))){
                if(cause){cause->kind=4;cause->axis=k;cause->actual=h;cause->limit=start.lo[k];}return false;
            }
            for(float x:{start.lo[k],start.hi[k]})for(float y:{end.lo[k],end.hi[k]}){
                float t=(h-x)/(y-x);
                for(int i=0;i<3;++i)if(i!=k){
                    const float low=std::lerp(start.lo[i],end.lo[i],t),high=std::lerp(start.hi[i],end.hi[i],t);
                    if(low<p.b.lo[i]+.001f||high>p.b.hi[i]-.001f){
                        if(cause){const bool below=low<p.b.lo[i]+.001f;cause->kind=below?5:6;cause->axis=i;
                            cause->actual=below?low:high;cause->limit=below?p.b.lo[i]+.001f:p.b.hi[i]-.001f;}
                        return false;
                    }
                }
            }
            return true;
        }
    };
    struct Node {Box b;unsigned begin,end,next;};
    std::vector<Primitive> geometry;
    std::vector<Node> nodes;
    void Split(unsigned begin,unsigned end){
        Box b=geometry[begin].b;
        for(auto i=begin+1;i<end;++i)b=b.Union(geometry[i].b);
        unsigned id=unsigned(nodes.size());nodes.push_back({b,begin,end,0});
        if(end-begin>6){
            int k=0;for(int i=1;i<3;++i)if(b.hi[i]-b.lo[i]>b.hi[k]-b.lo[k])k=i;
            unsigned mid=(begin+end)/2;
            std::nth_element(geometry.begin()+begin,geometry.begin()+mid,geometry.begin()+end,[k](auto& a,auto& c){return a.b.lo[k]+a.b.hi[k]<c.b.lo[k]+c.b.hi[k];});
            Split(begin,mid);Split(mid,end);
        }
        nodes[id].next=unsigned(nodes.size());
    }
    static bool ReachesSkirt(const Lamp& l,const Box& a,const Box& part,int axis){
        // Enclose every possible sign of the six corner taps. If all agree
        // with the centre the adaptive emitter never executes a crossing tap.
        for(int c=-1;c<8;++c){
            Box end;
            for(int i=0;i<3;++i){float x=l.p[i]+(c<0?0:((c>>i)&1?.34965f:-.34965f));
                end.lo[i]=x-.0001f;end.hi[i]=x+.0001f;}
            if(!Beam(a,end).Touches(part))continue;
            // At this plane, if the path already entered through another
            // face, the original ray has stopped. Otherwise keep the skirt.
            if((a.lo[axis]-part.lo[axis])*(l.p[axis]-part.lo[axis])>0&&
               (a.hi[axis]-part.lo[axis])*(l.p[axis]-part.lo[axis])>0)continue;
            return true;
        }
        return false;
    }
    unsigned Classify(const Lamp& l,Box origin,int axis,float plane,Cause* witness=nullptr)const{
        Box aperture;
        for(int i=0;i<3;++i){float e=.701f*(l.guard?l.aperture:l.extent[i])+.0005f;
            aperture.lo[i]=l.p[i]-e;aperture.hi[i]=l.p[i]+e;}
        Beam beam(origin,aperture);
        bool touched=false,covered=false;
        for(unsigned n=0;n<nodes.size();){
            auto& node=nodes[n];if(!beam.Touches(node.b)){n=node.next;continue;}
            ++n;if(n!=node.next)continue;
            for(unsigned i=node.begin;i<node.end;++i){auto& p=geometry[i];auto& b=p.b;
                if(b.lo[axis]==plane&&b.hi[axis]==plane)continue;
                if(!beam.Touches(b))continue;
                if(p.plane<0&&p.triangle!=~0u){
                    const bool separated=beam.Separates(p.vertices);
                    if(trace)trace->Add({29,tracePage,traceKey,p.mesh,p.triangle,unsigned(separated),unsigned(p.opaque),
                        unsigned(traceInset),Bits(origin.lo[0]),Bits(origin.lo[1]),Bits(origin.lo[2]),
                        Bits(origin.hi[0]),Bits(origin.hi[1]),Bits(origin.hi[2])});
                    if(separated)continue;
                }
                if(!l.guard&&p.plane>=0&&std::abs(b.lo[p.plane]-l.p[p.plane])==.5f){
                    // The segment ends at box entry. Only the portions of a
                    // terrain quad protruding past the box can be blockers.
                    bool skirt=false;
                    for(int a=0;a<3;++a)if(a!=p.plane){
                        auto part=b;part.hi[a]=std::min(b.hi[a],l.p[a]-.4999f);
                        if(part.Valid()&&beam.Touches(part)&&ReachesSkirt(l,origin,part,p.plane))skirt=true;
                        part=b;part.lo[a]=std::max(b.lo[a],l.p[a]+.4999f);
                        if(part.Valid()&&beam.Touches(part)&&ReachesSkirt(l,origin,part,p.plane))skirt=true;
                    }
                    if(!skirt)continue;
                }
                if(l.guard>.4f){
                    // The torch stem extends below the end guard. Ignore only
                    // its enclosed portion, never the external stem.
                    Box core;bool exposed=false;
                    for(int a=0;a<3;++a){float d=l.guard*.56f;core.lo[a]=l.p[a]-d;core.hi[a]=l.p[a]+d;
                        auto part=b;part.hi[a]=std::min(b.hi[a],core.lo[a]);
                        if(part.Valid()&&beam.Touches(part))exposed=true;
                        part=b;part.lo[a]=std::max(b.lo[a],core.hi[a]);
                        if(part.Valid()&&beam.Touches(part))exposed=true;
                    }
                    if(!exposed)continue;
                }
                if(!p.opaque){
                    if(witness)*witness={p.triangle==~0u?1u:p.plane<0?2u:3u,i};
                    return 0;
                }
                Cause detail;detail.index=i;
                const bool full=beam.Covered(p,witness?&detail:nullptr);
                if(witness&&(full||!touched)){if(full)detail.kind=7;*witness=detail;}
                touched=true;covered|=full;
            }
        }
        return covered?2:touched?0:1;
    }
    void Bake(Tile& tile,const Lamp& l){
        if(trace){
            trace->Add({3,tracePage,traceSlot,phase,unsigned(geometry.size()),Bits(l.p[0]),Bits(l.p[1]),Bits(l.p[2]),Bits(l.range),Bits(l.guard),Bits(l.aperture),Bits(l.extent[0]),Bits(l.extent[1]),Bits(l.extent[2])});
        }
        tile.lamp=l;tile.baked=true;tile.generation=phase;tile.bright=tile.dark=0;
        tile.page.assign(RTR_SURFACE_PAGE_BYTES,0);tile.faces.clear();nodes.clear();
        tile.interior.assign(RTR_SURFACE_PAGE_BYTES,0);
        if(geometry.empty())return;
        Split(0,unsigned(geometry.size()));
        for(auto& p:geometry){int k=p.plane;if(k<0)continue;
            int u=(k+1)%3,v=(k+2)%3;Point pos{};int index=k*32768;float dist=0;
            for(int i=0;i<3;++i){pos[i]=std::round(p.b.lo[i]);float d=pos[i]-l.p[i];
                if(d< -16.5f||d>14.5f){dist=100;break;}
                index+=int(d+16.5f)<<(i*5);dist+=std::max(0.f,std::abs(d+(i==k?0:.5f))-(i==k?.5f:1.f));}
            if(dist==100)continue;
            tile.faces.push_back(unsigned(index));
            if(dist>=l.range||std::abs(l.p[k]-pos[k])<.49f)continue;
            for(int q=0;q<4;++q){Box a{pos,pos};
                for(int i:{u,v}){a.lo[i]+=.5f*((q>>(i==v?1:0))&1)-.0001f;a.hi[i]=a.lo[i]+.5002f;}
                if(l.p[k]>pos[k])a.hi[k]+=.0033f;else a.lo[k]-=.0033f;
                auto classify=[&](bool inset){
                    Cause why;
                    traceKey=unsigned(index)*4u+unsigned(q);
                    traceInset=unsigned(inset);
                    const auto state=Classify(l,a,k,pos[k],trace?&why:nullptr);
                    if(trace){
                        trace->Add({4,tracePage,traceKey,unsigned(inset),state,why.kind,why.index,why.axis,Bits(why.actual),Bits(why.limit),Bits(a.lo[0]),Bits(a.lo[1]),Bits(a.lo[2]),Bits(a.hi[0]),Bits(a.hi[1]),Bits(a.hi[2])});
                    }
                    return state;
                };
                unsigned value=classify(false);tile.page[index]|=uint8_t(value<<(2*q));
                if(!value){
                    // Every half-face touches two outer edges. A perpendicular
                    // neighbour at either edge can defeat an otherwise clear beam.
                    for(int i:{u,v}){
                        if((q>>(i==v?1:0))&1)a.hi[i]-=RTR_SURFACE_INSET;
                        else a.lo[i]+=RTR_SURFACE_INSET;
                    }
                    unsigned inner=classify(true);
                    tile.interior[index]|=uint8_t(inner<<(2*q));
                }
                tile.bright+=value==1;tile.dark+=value==2;
            }
        }
        if(trace)for(unsigned i=0;i<geometry.size();++i){
            const auto& p=geometry[i];const auto& b=p.b;
            trace->Add({5,tracePage,i,p.mesh,p.triangle,unsigned(p.plane),unsigned(p.opaque),Bits(b.lo[0]),Bits(b.lo[1]),Bits(b.lo[2]),Bits(b.hi[0]),Bits(b.hi[1]),Bits(b.hi[2])});
        }
    }
    std::array<Tile,RTR_SURFACE_LIGHTS> tiles{};
    std::vector<uint32_t> index;
    std::array<Coeff,RTR_SURFACE_LIGHTS> coefficients{};
    struct Light {Point center,extent,rgb;float range,power;uint32_t slot,page,flags;bool operator==(const Light&)const=default;};
    struct Sample {uint32_t address,code,dependencies;Box path;};
    std::vector<Light> priorLights,nearby;
    std::vector<Sample> samples;
    std::vector<uint32_t> atlas;
    Point base{};
    uint32_t generation=0,active=0;
    bool upload=false;
    bool diagnostics=false;
    std::array<uint32_t,12> rejected{};
    uint32_t dynamicBlocked=0,movingBlocked=0,orderBlocked=0,dominant=0,unsupported=0,attempted=0;
    void Reject(unsigned address,unsigned reason){
        if(diagnostics){++rejected[reason];atlas[address]=reason;}
    }

    static unsigned State(const Tile& t,const Point& face,int axis,int quadrant,bool interior=false){
        int address=axis*32768;
        for(int i=0;i<3;++i){int x=int(face[i]-t.lamp.p[i]+16.5f);if(x<0||x>=32)return 0;address+=x<<(5*i);}
        unsigned state=(t.page[address]>>(2*quadrant))&3;
        if(!state&&interior&&!t.interior.empty())state=(t.interior[address]>>(2*quadrant))&3;
        return state;
    }
    // The local result on an accepted face is a single RGB lobe or black.
    // For each channel the winner's minimum must beat every rival's maximum.
    void Resolve(const Point& face,int k,int sign,int q,unsigned address){
        ++attempted;
        Box area{face,face};
        for(int i=0;i<2;++i){int a=(k+1+i)%3;area.lo[a]+=.5f*((q>>i)&1);area.hi[a]=area.lo[a]+.5f;}
        Point lower{},winnerUpper{},rival{};
        unsigned win=0,positive=0,front=0,first=0,potential=0,unresolved=0;
        bool innerWinner=false;
        bool covered=false;
        Box path=area;
        std::array<unsigned,3> owner{};unsigned firstUncertain=0;
        auto includeRival=[&](const Point& hi,unsigned source){
            for(int a=0;a<3;++a){if(trace&&hi[a]>rival[a])owner[a]=source;rival[a]=std::max(rival[a],hi[a]);}
        };
        for(const auto& l:nearby){
            float nearD=0,farD=0;
            for(int i=0;i<3;++i){float a=area.lo[i]-l.center[i],b=area.hi[i]-l.center[i];
                nearD+=std::max(0.f,std::max(a,-b)-l.extent[i]);farD+=std::max(0.f,std::max(-a,b)-l.extent[i]);}
            if(nearD>=l.range+.0001f)continue;
            ++potential;
            if(trace)trace->Add({6,address,l.slot,l.page,Bits(nearD),Bits(farD),Bits(l.range),Bits((l.center[k]-face[k])*sign),l.flags});
            if(!(l.power>0)||!(l.rgb[0]>0||l.rgb[1]>0||l.rgb[2]>0))return Reject(address,2);
            if(farD<l.range-.0001f){covered=true;++positive;}
            float d=(l.center[k]-face[k])*sign;
            if(d<0&&nearD>.001f&&((l.flags>>2)&3u)==1u)continue;
            ++front;
            Point lo{},hi{};
            for(int a=0;a<3;++a){
                const float scale=l.rgb[a]*l.power;
                if(!std::isfinite(scale))return Reject(address,2);
                lo[a]=scale*std::max(0.f,1-(farD+.0001f)/l.range);
                hi[a]=scale*std::min(1.f,std::max(0.f,1-(nearD-.0001f)/l.range));
            }
            unsigned reason=nearD>=l.range-.0001f?1u:!l.page?3u:(d<=0||nearD<.001f)?4u:0u;
            const unsigned fullState=reason?0u:State(tiles[l.page-1],face,k,q);
            const unsigned state=reason||fullState?fullState:State(tiles[l.page-1],face,k,q,true);
            if(trace){
                unsigned index=unsigned(k)*32768;
                if(l.page)for(int a=0;a<3;++a){int x=int(face[a]-tiles[l.page-1].lamp.p[a]+16.5f);
                    if(x<0||x>=32){index=~0u;break;}index+=unsigned(x)<<(a*5);}
                trace->Add({7,address,l.slot,l.page,reason,fullState,state,index==~0u||!l.page?~0u:index*4u+unsigned(q),Bits(lo[0]),Bits(lo[1]),Bits(lo[2]),Bits(hi[0]),Bits(hi[1]),Bits(hi[2])});
                if(state!=1u&&state!=2u&&!firstUncertain)firstUncertain=l.slot+1;
            }
            if(state!=1u){
                // Even a blocked rival must lose *before* visibility. Otherwise
                // its shadow query can change coverage and edge evidence.
                includeRival(hi,l.slot+1);
                if(state!=2u&&!unresolved)unresolved=reason?reason:5u;
                continue;
            }
            // A strict RGB winner necessarily has the largest red minimum.
            // Retain every other emitter's unoccluded maximum, in either order.
            if(win&&lo[0]<=lower[0]){includeRival(hi,l.slot+1);continue;}
            if(win)includeRival(winnerUpper,first);
            lower=lo;winnerUpper=hi;win=l.page;first=l.slot+1;
            innerWinner=!fullState;
            path=area;
            const float reach=std::max(.51f,tiles[l.page-1].lamp.aperture+.01f);
            for(int a=0;a<3;++a){path.lo[a]=std::min(path.lo[a],l.center[a]-reach);path.hi[a]=std::max(path.hi[a],l.center[a]+reach);}
        }
        // No positive pre-shadow support is distinct from a fully shadowed
        // lamp: only the latter replaces the host's baked illumination.
            if(trace)trace->Add({8,address,first,firstUncertain,owner[0],owner[1],owner[2],Bits(lower[0]),Bits(lower[1]),Bits(lower[2]),Bits(rival[0]),Bits(rival[1]),Bits(rival[2]),positive,front,potential});
        if(!potential){
            for(int a=0;a<3;++a){path.lo[a]-=.004f;path.hi[a]+=.004f;}
            samples.push_back({address,RTR_SURFACE_VOID,0,path});
            return;
        }
        if(!win&&front)return Reject(address,unresolved?unresolved:7u);
        if(!covered)return Reject(address,6);
        if(first>RTR_SURFACE_SOURCE_MASK)return Reject(address,8);
        if(win)for(int i=0;i<3;++i)if(lower[i]<=rival[i]*1.00002f+.00001f)return Reject(address,unresolved?unresolved:9u);
        if(front>1&&positive<2)return Reject(address,7);
        for(int a=0;a<3;++a){path.lo[a]-=.004f;path.hi[a]+=.004f;}
        // A second positive rear source guarantees an ambiguous final key.
        // For a lit cell, the side still depends on the current query order.
        const unsigned evidence=(!front&&positive>=2?0x40000000u:0u)|(potential==1?0x20000000u:0u)|
            (positive>=2?0x10000000u:0u);
        samples.push_back({address,0x80000000u|win|(first<<RTR_SURFACE_SOURCE_SHIFT)|evidence|(innerWinner?RTR_SURFACE_INTERIOR:0u),front>1?(unresolved?unresolved:7u):0u,path});
    }
    // Match RtrSeedRoots and the first descent of RtrOrderedChannels. Use
    // intervals over the whole quadrant, not the centre pixel. No stale
    // ordering proof survives a change of the published light tree.
    template<class Sources>uint32_t EdgeOrder(const Sources& sources,const Sample& sample)const{
        const auto& regions=sources.regions;
        auto stop=[&](unsigned reason,unsigned node=~0u,float low=0,float high=0){
            if(trace)trace->Add({9,sample.address,reason,node,Bits(low),Bits(high)});return 0u;};
        if(!regions.indexed||!regions.buckets||sources.linearCount!=sources.records.size())return stop(1);
        const unsigned id=sample.address>>2,axis=id>>16,sign=(id>>15)&1u;
        const unsigned slot=((sample.code>>RTR_SURFACE_SOURCE_SHIFT)&RTR_SURFACE_SOURCE_MASK)-1;
        Box area;
        for(unsigned i=0;i<3;++i)area.lo[i]=area.hi[i]=base[i]+float((id>>(5*i))&31u);
        const unsigned quadrant=sample.address&3u;
        for(unsigned i=0;i<2;++i){unsigned a=(axis+1+i)%3;area.lo[a]+=.5f*((quadrant>>i)&1u);area.hi[a]=area.lo[a]+.5f;}
        auto coord=[&](int a){return int(std::floor(area.lo[a]/8.f));};
        auto it=regions.cells.find({coord(0),coord(1),coord(2)});
        if(it==regions.cells.end()||it->second.overflow)return stop(2);
        const auto& cell=it->second;
        const auto count=regions.global.size()+cell.roots.size();
        if(!count||regions.global.size()>=32)return stop(3);
        struct Limits {float low,high;bool possible;};
        auto bounds=[&](unsigned index){
            const auto& n=sources.queryNodes[index];float lo=0,hi=0;
            for(int a=0;a<3;++a){
                lo+=std::max({0.f,n.minimum[a]-area.hi[a],area.lo[a]-n.maximum[a]});
                hi+=std::max({0.f,n.minimum[a]-area.lo[a],area.hi[a]-n.maximum[a]});
            }
            const float peak=std::max({n.power,n.directional,n.leaves});
            // RtrPriority performs only a three-term L1 sum, a range divide,
            // one subtraction and one multiply. Keep enough slack for those
            // float roundings without masking genuinely ordered root bounds.
            const float margin=peak*.000002f+1e-10f;
            return Limits{peak*std::max(0.f,1-hi/n.range)-margin,peak*std::max(0.f,1-lo/n.range)+margin,lo<=n.range*1.00002f};
        };
        unsigned next=0;float best=0,other=0,chosenHigh=0;
        for(size_t i=0;i<std::min<size_t>(32,count);++i){
            unsigned root;
            if(i<regions.global.size())root=regions.global[i];
            else{
                // Published order can differ from the mutable incidence list.
                size_t j=i-regions.global.size();
                size_t word=regions.globalWords+size_t(cell.block)*16+j;
                if(regions.buckets+word/16>=regions.packed.size())return stop(4);
                std::memcpy(&root,reinterpret_cast<const unsigned char*>(&regions.packed[regions.buckets+word/16])+4*(word%16),4);
            }
            if(root>=sources.queryNodes.size())return stop(5,root);
            const auto& n=sources.queryNodes[root];
            const bool rear=count>1&&(sign?n.minimum[axis]>area.lo[axis]:n.maximum[axis]<area.lo[axis]);
            auto b=rear?Limits{}:bounds(root);
            if(trace)trace->Add({32,sample.address,root,unsigned(i),unsigned(rear),unsigned(b.possible),Bits(b.low),Bits(b.high)});
            if(rear||!b.possible)continue;
            if(b.low>best){other=std::max(other,chosenHigh);next=root;best=b.low;chosenHigh=b.high;}
            else other=std::max(other,b.high);
        }
        if(best<=other)return stop(6,next,best,other);
        for(int depth=0;depth<=3;++depth){
            const auto& n=sources.queryNodes[next];
            if(n.light>=0){
                const unsigned first=unsigned(n.light);
                if(first==slot)return RTR_SURFACE_LIT_FIRST;
                // With host coverage still unresolved the very first positive
                // rear leaf sets the key, but never runs a visibility query.
                // The one visible front leaf then makes the key ambiguous,
                // leaving side zero while still providing its own lit hint.
                if(first>=sources.records.size())return stop(7,next);
                const auto& lamp=sources.records[first];
                const unsigned flags=unsigned(lamp.identity[3]);
                if((flags&15u)!=6u||lamp.position[3]!=1||!(lamp.color[3]>0))return stop(8,first);
                if((lamp.position[axis]-area.lo[axis])*(sign?-1.f:1.f)>=0)return stop(9,first);
                float nearD=0,farD=0;
                for(unsigned a=0;a<3;++a){
                    nearD+=std::max({0.f,n.minimum[a]-area.hi[a],area.lo[a]-n.maximum[a]});
                    farD+=std::max({0.f,n.minimum[a]-area.lo[a],area.hi[a]-n.maximum[a]});
                }
                if(nearD<=.001f||farD>=n.range-.0001f||bounds(next).low<=0)return stop(10,first,nearD,farD);
                return RTR_SURFACE_REAR_FIRST;
            }
            const unsigned left=unsigned(n.left),right=unsigned(n.right);
            auto a=bounds(left),b=bounds(right);
            if(trace)trace->Add({33,sample.address,next,unsigned(depth),left,right,unsigned(a.possible),unsigned(b.possible),Bits(a.low),Bits(a.high),Bits(b.low),Bits(b.high)});
            if(a.possible&&(!b.possible||a.low>b.high))next=left;
            else if(b.possible&&(!a.possible||b.low>a.high))next=right;
            else return stop(11,next,a.low-b.high,b.low-a.high);
        }
        return stop(12,next);
    }
    static Box AtlasRegion(const Point& camera){
        Box region;
        for(int i=0;i<3;++i){region.lo[i]=std::floor(camera[i]/8)*8-12;region.hi[i]=region.lo[i]+32;}
        return region;
    }
    template<class Record>static Box SourceReach(const Record& source){
        Box reach;
        for(int a=0;a<3;++a){const float r=source.direction[3]+source.extent[a]+.01f;
            reach.lo[a]=source.position[a]-r;reach.hi[a]=source.position[a]+r;}
        return reach;
    }
    template<class Records,class First>void ComposeChecked(const Records& records,const Point& camera,const std::vector<Box>& moving,First first){
        const Box region=AtlasRegion(camera);const Point& next=region.lo;
        dynamicBlocked=movingBlocked=orderBlocked=dominant=unsupported=0;
        nearby.clear();std::vector<Box> dynamic;
        bool supported=true;
        for(unsigned j=0;j<records.size();++j){const auto& s=records[j];unsigned flags=unsigned(s.identity[3]);
            const Box reach=SourceReach(s);
            if(!Overlap(region,reach))continue;
            Light l{};l.slot=j;l.page=index[j];l.range=s.direction[3];l.power=s.color[3];l.flags=flags;
            for(int a=0;a<3;++a){l.center[a]=s.position[a];l.extent[a]=s.extent[a];l.rgb[a]=s.color[a];}
            if(trace)trace->Add({10,j,l.page,flags,Bits(l.center[0]),Bits(l.center[1]),Bits(l.center[2]),Bits(l.range),Bits(l.rgb[0]),Bits(l.rgb[1]),Bits(l.rgb[2]),Bits(l.power),Bits(l.extent[0]),Bits(l.extent[1]),Bits(l.extent[2]),unsigned(dynamic.size())});
            if(flags&1u){dynamic.push_back(reach);continue;}
            if(!(flags&2u)||s.position[3]!=1){unsupported=j+1;supported=false;break;}
            nearby.push_back(l);
            if(l.page)coefficients[l.page-1]={l.center,l.range,l.rgb,l.power};
        }
        if(!supported)nearby.clear();
        upload=phase==1||base!=next||priorLights!=nearby||built||cleared;
        if(trace)trace->Add({11,phase,generation,unsigned(upload),unsigned(base!=next),unsigned(priorLights!=nearby),built,cleared,unsupported,Bits(next[0]),Bits(next[1]),Bits(next[2]),unsigned(nearby.size()),unsigned(dynamic.size()),unsigned(moving.size())});
        if(upload){
            rejected={};attempted=0;
            base=next;generation=phase;priorLights=nearby;samples.clear();atlas.assign(RTR_SURFACE_ENTRIES,0);
            for(const auto& l:nearby)if(l.page){auto& t=tiles[l.page-1];
                for(unsigned i:t.faces){
                    int axis=i>>15;Point face;int offset=0;bool inside=true;
                    for(int a=0;a<3;++a){face[a]=t.lamp.p[a]-16.5f+float((i>>(5*a))&31u);int x=int(face[a]-base[a]);
                        if(x<0||x>=32){inside=false;break;}offset+=x<<(5*a);}
                    if(!inside)continue;
                    for(int sign:{-1,1})
                    for(int q=0;q<4;++q){unsigned at=((axis*2+(sign<0))*32768+offset)*4+q;
                        if(!atlas[at]){atlas[at]=1;auto before=samples.size();Resolve(face,axis,sign,q,at);
                            if(trace)trace->Add({12,at,before==samples.size()?atlas[at]:samples.back().code,l.slot,i});}}
                }
            }
            if(!diagnostics)std::fill(atlas.begin(),atlas.end(),0u);
        }
        // Only blockers intersecting the union of certified paths can invalidate a cell.
        std::vector<Box> relevant;
        if(!samples.empty()){
            Box extent=samples.front().path;
            for(const auto& sample:samples)extent=extent.Union(sample.path);
            for(unsigned i=0;i<moving.size();++i)if(Overlap(extent,moving[i])){
                if(trace)trace->Add({31,unsigned(relevant.size()),i});
                relevant.push_back(moving[i]);
            }
        }
        active=0;
        for(auto& s:samples){bool live=false;
            auto overlap=[&](const Box& b,unsigned kind,unsigned index){
                if(!Overlap(s.path,b))return false;
                if(trace)trace->Add({13,s.address,kind,index,Bits(b.lo[0]),Bits(b.lo[1]),Bits(b.lo[2]),Bits(b.hi[0]),Bits(b.hi[1]),Bits(b.hi[2]),Bits(s.path.lo[0]),Bits(s.path.lo[1]),Bits(s.path.lo[2]),Bits(s.path.hi[0]),Bits(s.path.hi[1]),Bits(s.path.hi[2])});
                return true;
            };
            for(auto& b:dynamic)if(overlap(b,10,unsigned(&b-dynamic.data()))){live=true;break;}
            const bool lightOverlap=live;
            if(!live)for(const auto& b:relevant)if(overlap(b,11,unsigned(&b-relevant.data()))){live=true;break;}
            dynamicBlocked+=lightOverlap;movingBlocked+=live&&!lightOverlap;
            uint32_t order=0;
            if(!live&&(s.code&RTR_SURFACE_PAGE_MASK)&&(s.code&RTR_SURFACE_MULTIPLE))order=first(s);
            if(!live&&s.dependencies&&order!=RTR_SURFACE_LIT_FIRST){
                if(trace)trace->Add({14,s.address,12,s.code,order,s.dependencies});
                ++orderBlocked;
                const unsigned reason=diagnostics?12u:0u;
                if(atlas[s.address]!=reason){atlas[s.address]=reason;upload=true;}
                continue;
            }
            uint32_t value=live?(diagnostics?(lightOverlap?10u:11u):0u):s.code;active+=!live;
            if(!live&&s.dependencies){
                ++dominant;
                if(diagnostics)value|=s.dependencies==5u?0x60000000u:0x20000000u;
            }
            value|=order;
            if(trace)trace->Add({14,s.address,value,s.code,order,s.dependencies});
            if(atlas[s.address]!=value){atlas[s.address]=value;upload=true;}
        }
    }
    template<class Records>void Compose(const Records& records,const Point& camera,const std::vector<Box>& moving){
        ComposeChecked(records,camera,moving,[](const Sample&){return 0u;});
    }
    uint32_t phase=0,built=0,reused=0,cleared=0,valid=0;
    bool pending=false;
    void Invalidate(){phase=0;pending=false;for(auto& t:tiles)t.baked=false;}
    void Dirty(const Box& bounds){for(auto& t:tiles)if(t.baked&&Overlap(t.lamp.Domain(),bounds)){t.baked=false;++cleared;}}
    void Begin(size_t n){if(pending||phase==UINT32_MAX)Invalidate();++phase;pending=true;active=built=reused=cleared=valid=0;index.assign(n,0);}
    void Finish(bool rendered){if(!rendered||!pending)Invalidate();pending=false;}
};
