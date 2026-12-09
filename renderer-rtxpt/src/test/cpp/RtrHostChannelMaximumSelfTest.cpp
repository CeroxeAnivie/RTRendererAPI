// CPU differential for primary host response. Shadow results and their coverage
// observations are inputs so blocked and partially transmitting paths are reproducible.
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <vector>

using Rgb = std::array<float,3>;
constexpr Rgb white{1,1,1}, black{};
enum Coverage { moving=1, complex=2, unresolved=4 };
struct Light {
    unsigned group;
    bool dynamic;
    Rgb upper, transmission;
    unsigned coverage;
    bool front=true, inside=false;
};
struct Group {
    Rgb rgb{};
    bool seen=false;
    bool canImprove(const Rgb& upper) const {
        return !seen || upper[0]>rgb[0] || upper[1]>rgb[1] || upper[2]>rgb[2];
    }
    void add(const Rgb& rgbIn){seen=true;for(int c=0;c<3;c++)rgb[c]=std::max(rgb[c],rgbIn[c]);}
};
struct Sample {
    Rgb target{};
    unsigned alpha=255, queries=0, dynamicWrites=0, skippedNodes=0;
    bool covered=false;
};
static void require(bool ok,const char* message){if(!ok){std::puts(message);std::exit(1);}}

static bool pairCanImprove(const Light& a,const Light& b,const std::array<Group,2>& groups){
    Rgb upper;
    for(int c=0;c<3;c++)upper[c]=std::max(a.upper[c],b.upper[c])*1.00001f+1e-12f;
    return groups[a.group].canImprove(upper) || groups[b.group].canImprove(upper);
}

static Sample evaluate(const std::vector<Light>& lights,bool optimized,bool filter,float baked,unsigned flags){
    std::array<Group,2> all{}, dynamic{};
    Sample result;
    const bool allDynamic=std::all_of(lights.begin(),lights.end(),[](const Light& l){return l.dynamic;});
    for(size_t index=0;index<lights.size();index++){
        const Light& light=lights[index];
        const bool stableAlpha=(flags & (complex|unresolved))==(complex|unresolved);
        const bool trackDynamic=!allDynamic && !(optimized && (!filter || stableAlpha));
        const bool canPrune=allDynamic || result.covered;
        if(index%2==0 && index+1<lights.size() && canPrune){
            const Light& next=lights[index+1];
            const bool dynamicNode=trackDynamic && (light.dynamic || next.dynamic);
            if(!pairCanImprove(light,next,all) && !(dynamicNode && pairCanImprove(light,next,dynamic))){
                result.skippedNodes++;index++;continue;
            }
        }
        const bool separate=light.dynamic && trackDynamic;
        const auto i=light.group;
        // A supported leaf cannot be dropped before the first static witness.
        if(canPrune && !all[i].canImprove(light.upper) && !(separate && dynamic[i].canImprove(light.upper)))continue;
        if(!light.dynamic && light.upper!=black)result.covered=true;
        if(!light.front && !light.inside)continue;
        Rgb visible=light.upper;
        if(!light.inside && light.upper!=black){
            result.queries+=filter && (light.coverage&unresolved) ? 5 : 1;
            if(filter)flags|=light.coverage;
            for(int c=0;c<3;c++)visible[c]*=light.transmission[c];
        }
        all[i].add(visible);
        if(separate){dynamic[i].add(visible);result.dynamicWrites++;}
    }
    result.alpha=!filter ? 255 : flags&complex ? (flags&unresolved ? 0 : 64) : flags&moving ? 128 : 255;
    const auto& groups=result.covered || allDynamic || optimized ? all : dynamic;
    for(int c=0;c<3;c++){
        float local=std::min(1.f,groups[0].rgb[c]+groups[1].rgb[c]);
        result.target[c]=result.covered ? local : std::max(baked,local);
    }
    return result;
}

int main(){
    const Light strong{0,false,white,white,0}, weakMoving{0,true,{.25f,.5f,.5f},white,moving};
    const Light cutout{0,true,{.5f,.75f,.5f},{.25f,0,.5f},complex|unresolved};
    const std::vector<Light> pair{strong,weakMoving}, triple{strong,cutout,weakMoving};
    auto checkPair=[&](bool filter,unsigned initial,unsigned alpha,unsigned rays){
        auto before=evaluate(pair,false,filter,.5f,initial), after=evaluate(pair,true,filter,.5f,initial);
        require(before.target==after.target && before.alpha==after.alpha,"pair outputs differ");
        require(after.alpha==alpha && before.queries==2 && after.queries==rays,"losing dynamic shadow: wrong visits/alpha");
    };
    checkPair(false,0,255,1); checkPair(true,0,128,2); checkPair(true,complex,64,2);
    auto partial=evaluate(triple,false,true,.5f,0), fast=evaluate(triple,true,true,.5f,0);
    // The weak source can improve red over the transmitted cutout in the dynamic subset.
    require(partial.queries==7 && fast.queries==6 && partial.alpha==0 && fast.alpha==0,"lost cutout taps or late pruning");
    require(partial.dynamicWrites==2 && fast.dynamicWrites==1,"late dynamic writes");
    const std::vector<Light> branch{strong,strong,weakMoving,cutout};
    auto oldBranch=evaluate(branch,false,false,0,0), newBranch=evaluate(branch,true,false,0,0);
    require(oldBranch.skippedNodes==0 && newBranch.skippedNodes==1 && oldBranch.queries==3 && newBranch.queries==1,
            "dominated subtree must be skipped only when metadata permits");

    std::vector<Light> palette{strong,weakMoving,cutout,
        {0,false,white,black,0}, {1,false,white,white,0,false}, {1,false,black,white,0},
        {0,true,{1,.125f,0},{.5f,1,1},complex}, {0,true,{0,.125f,1},white,0},
        {1,true,{0,1,0},white,0,false,true}};
    unsigned checks=0;
    for(auto a:palette)for(auto b:palette)for(auto c:palette)for(auto d:palette){
        std::vector<Light> lights{a,b,c,d};
        for(bool filter:{false,true})for(float baked:{0.f,.5f,1.f})for(unsigned initial:{0u,1u,2u,6u}){
            auto ref=evaluate(lights,false,filter,baked,initial), out=evaluate(lights,true,filter,baked,initial);
            require(ref.covered==out.covered && ref.alpha==out.alpha && ref.target==out.target,"coverage, alpha or RGB changed");
            require(out.queries<=ref.queries && out.dynamicWrites<=ref.dynamicWrites,"additional work");
            checks++;
        }
    }
    std::printf("%u comparisons passed; queries (reference -> candidate): unfiltered 2 -> 1, moving 2 -> 2, cutout 7 -> 6, subtree 3 -> 1\n",checks);
}
