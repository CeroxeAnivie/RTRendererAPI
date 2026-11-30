#include "../../main/cpp/rtxpt_directional_emission_tiles.h"
#include "../../main/cpp/rtxpt_directional_flux_grid.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <vector>

using std::abs;
using std::max;
using std::min;
using std::sqrt;
#include "../../main/cpp/RtrOpticalFluxBins.hlsli"

using rtr::optical::BoundedDirectionalFluxGrid;
using rtr::optical::DirectionalFluxGrid;
constexpr uint32_t Budget=2*65536;

static void require(bool condition,const char* message){
    if(!condition){std::fprintf(stderr,"%s\n",message);std::exit(1);}
}

// Orthographic, constant-area receiver with periodic boundaries: a flat
// beam on a plane must transport unit mean irradiance at either resolution.
static void checkUniformBeam(DirectionalFluxGrid grid){
    constexpr int nx=256,ny=256;
    const int w=int(grid.width),h=int(grid.height);
    const float photonArea=1.f/(nx*ny),binArea=1.f/(w*h);
    const float half=RtrFluxFootprintHalfWidth(photonArea,binArea);
    std::vector<double> energy(w*h);
    for(int y=0;y<ny;++y)for(int x=0;x<nx;++x){
        // Fixed, cell-local jitter; no frame number or output texel enters it.
        const uint32_t hash=(uint32_t(x)+nx*uint32_t(y))*0x9e3779b9u;
        const float a=(float(hash&255u)+.5f)/256.f;
        const float b=(float((hash>>16u)&255u)+.5f)/256.f;
        const float px=(x+a)*w/nx,py=(y+b)*h/ny;
        unsigned touched=0;
        for(int iy=int(floor(py-half));iy<int(ceil(py+half));++iy)
            for(int ix=int(floor(px-half));ix<int(ceil(px+half));++ix){
                const float area=RtrFluxPixelWeight(ix,px,half)*RtrFluxPixelWeight(iy,py,half);
                if(area<=0)continue;
                energy[((iy+h)%h)*w+(ix+w)%w]+=photonArea*area/(4.f*half*half);
                ++touched;
            }
        require(touched<=16,"a photon exceeded sixteen bins");
    }
    const double sum=std::accumulate(energy.begin(),energy.end(),0.);
    require(abs(sum-1.)<1e-6,"deposits failed to conserve flux");
    require(double(std::count(energy.begin(),energy.end(),0.))/energy.size()<.1,"uniform illuminated plane is mostly empty");
    require(*std::max_element(energy.begin(),energy.end())/binArea<4.,"uniform beam produces single-bin spikes");
}

static void checkBroadBeam(DirectionalFluxGrid finest,float fineAreaRatio){
    constexpr float center=.5f;
    float half=RtrFluxFootprintHalfWidth(fineAreaRatio,1.f);
    auto level=finest;
    const float fineBins=float(finest.width)*finest.height;
    while(half>1.5f&&(level.width>1||level.height>1)){
        level={rtr::optical::DirectionalFluxNextExtent(level.width),rtr::optical::DirectionalFluxNextExtent(level.height)};
        half=RtrFluxFootprintHalfWidth(fineAreaRatio,fineBins/(float(level.width)*level.height));
    }
    const float x=center*level.width,y=center*level.height;
    float fraction=0,peakDensity=0;
    unsigned taps=0;
    for(int j=std::max(0,int(floor(y-half)));j<std::min(int(level.height),int(ceil(y+half)));++j)
        for(int i=std::max(0,int(floor(x-half)));i<std::min(int(level.width),int(ceil(x+half)));++i){
            const float weight=(RtrFluxPixelWeight(i,x,half)/(2.f*half))*(RtrFluxPixelWeight(j,y,half)/(2.f*half));
            fraction+=weight;
            peakDensity=std::max(peakDensity,weight*fineAreaRatio*(float(level.width)*level.height)/fineBins);
            ++taps;
        }
    const float visible=(std::min(2.f*half,float(level.width))*std::min(2.f*half,float(level.height)))/(4.f*half*half);
    require(taps<=16,"broad beam exceeded the bounded footprint work");
    require(abs(fraction-visible)<1e-6f,"broad beam lost energy inside the viewport");
    require(peakDensity<=1.000001f,"broad beam amplified irradiance by squeezing energy into fewer bins");
}

static void checkDirectionalSamplingPhase(){
    // A fixed receiver straddles two jittered cells as the beam translates.
    // The one-cell filter exposes a dark hole on this uniform lit plane.
    constexpr int cells=12,texelsPerCell=8;
    constexpr int texels=cells*texelsPerCell;
    constexpr float texelWidth=1.f/texelsPerCell;
    const float half=RtrDirectionalFootprintHalfWidth(1.f,texelWidth*texelWidth);
    std::array<float,texels> previous{};
    float largestStep=0,minimum=1;
    for(int frame=0;frame<=texelsPerCell;++frame){
        std::array<float,texels> light{};
        for(int cell=0;cell<cells;++cell){
            const float jitter=cell%3==0?.98f:cell%3==1?.02f:.5f;
            const float center=(cell+jitter)*texelsPerCell+frame;
            for(int i=int(std::floor(center-half));i<int(std::ceil(center+half));++i)
                light[(i+texels)%texels]+=RtrFluxPixelWeight(i,center,half)/(2.f*half*texelWidth);
        }
        require(abs(std::accumulate(light.begin(),light.end(),0.)-texels)<1e-4,
            "directional footprint changed the emitted power");
        for(int i=0;i<texels;++i){
            minimum=std::min(minimum,light[i]);
            if(frame)largestStep=std::max(largestStep,abs(light[i]-previous[i]));
        }
        previous=light;
    }
    require(minimum>.99f&&largestStep<.01f,"directional irradiance exposes the moving emission lattice");
}

static void checkEmissionTiles(){
    using rtr::optical::DirectionalEmissionBounds;
    using rtr::optical::PartitionDirectionalEmission;
    std::array<DirectionalEmissionBounds,3> volumes{{
        {{0,0,4},{1,1,5}}, {{0,0,8},{1,1,9}}, {{100,100,1},{101,101,2}}
    }};
    std::array<DirectionalEmissionBounds,2> tiles;
    require(PartitionDirectionalEmission(volumes,tiles)==2,"separated media did not receive independent tiles");
    require(tiles[0].lower[2]==4&&tiles[0].upper[2]==9,"optics along the same beam must share a tile");
    require(tiles[0].Area()==1&&tiles[1].Area()==1,"empty gap was included in emission area");
    require(PartitionDirectionalEmission(volumes,std::span(tiles).first(1))==1&&tiles[0].Area()==10201,
        "partition did not honor the tile limit");
}

static void checkWorldAnchoredEmission(){
    using rtr::optical::BuildDirectionalEmissionGrid;
    using rtr::optical::DirectionalEmissionBounds;
    constexpr uint32_t budget=65536;
    std::vector<DirectionalEmissionBounds> scratch;
    std::array<DirectionalEmissionBounds,16> firstTiles,expandedTiles;
    std::array<DirectionalEmissionBounds,1> first{{{{111.94f,511.75f,-67},{368.07f,768.13f,-52}}}};
    std::array<DirectionalEmissionBounds,1> expanded{{{{95.94f,495.75f,-67},{368.07f,768.13f,-52}}}};
    const auto firstGrid=BuildDirectionalEmissionGrid(first,scratch,firstTiles,budget);
    const auto expandedGrid=BuildDirectionalEmissionGrid(expanded,scratch,expandedTiles,budget);
    require(firstGrid.tileCount==1&&expandedGrid.tileCount==1&&firstGrid.spacing>0&&
        firstGrid.spacing==expandedGrid.spacing,"adding perimeter coverage changed interior sample spacing");
    for(unsigned axis=0;axis<2;++axis){
        require(firstTiles[0].lower[axis]>expandedTiles[0].lower[axis]&&
            firstTiles[0].upper[axis]==expandedTiles[0].upper[axis],"aperture growth must only add edge cells");
    }
    require(expandedTiles[0].Area()<=budget,"world lattice exceeded its ray budget");

    std::array<DirectionalEmissionBounds,2> aligned{{
        {{-3,-7,4},{2,1,5}},{{-1,-4,8},{4,3,9}}
    }};
    const auto grid=BuildDirectionalEmissionGrid(aligned,scratch,firstTiles,budget);
    require(grid.tileCount==1&&firstTiles[0].lower[2]==4&&firstTiles[0].upper[2]==9,
        "overlapping media must launch a lattice cell only once");
    require(firstTiles[0].lower[0]<0&&firstTiles[0].Area()<=budget,"negative cells or ray budget invalid");
}

static void checkDisjointSourceCoverage(){
    using namespace rtr::optical;
    std::array<DirectionalEmissionBounds,3> volumes{{
        {{-24,-5,9},{-12,5,12}},{{-20,-4,15},{-14,4,17}},{{12,-5,19},{24,5,24}}
    }};
    std::array<DirectionalEmissionBounds,MaxDirectionalTiles> storage;
    std::vector<DirectionalEmissionBounds> scratch;
    const auto grid=BuildDirectionalEmissionGrid(volumes,scratch,storage,65536);
    require(grid.tileCount==2,"separated apertures must keep distinct launch depths");
    const auto tiles=std::span(storage).first(grid.tileCount);
    auto sourceCoverage=[&](float x,float y){
        unsigned covered=0;
        for(const auto& tile:tiles)
            covered+=x>=tile.lower[0]&&x<tile.upper[0]&&y>=tile.lower[1]&&y<tile.upper[1];
        return covered;
    };
    for(const auto& a:tiles)for(const auto& b:tiles)if(&a!=&b)
        require(a.upper[0]<=b.lower[0]||b.upper[0]<=a.lower[0]||a.upper[1]<=b.lower[1]||b.upper[1]<=a.lower[1],
            "one receiver must resolve at most one tile per directional source");
    require(sourceCoverage(-16/grid.spacing,0)==1&&sourceCoverage(16/grid.spacing,0)==1&&sourceCoverage(0,0)==0,
        "per-source coverage must retain both apertures without filling the gap");
    for(const auto& tile:tiles)
        require(sourceCoverage(tile.lower[0],tile.lower[1])==1&&sourceCoverage(tile.upper[0],tile.lower[1])==0,
            "source coverage uses half-open snapped lattice bounds");
}

static void checkSplitReceiver(){
    // A unit beam lands just left of a join between coplanar, visible guides.
    // Splitting the receiver into two instances must give the same irradiance
    // on each side as retaining it as a single mesh.
    constexpr float center=3.75f,halfWidth=.5f,tolerance=.003f;
    auto deposit=[&](bool directional,bool split){
        std::array<float,2> power{};
        for(int tap=0;tap<2;++tap){
            if(RtrFluxMatchesReceiver(directional,!split||tap==0,1,0,tolerance))
                power[tap]=RtrFluxPixelWeight(3+tap,center,halfWidth)/(2*halfWidth);
        }
        return power;
    };
    const auto joined=deposit(true,false);
    require(joined[0]==.75f&&joined[1]==.25f,"invalid unit beam fixture");
    const auto split=deposit(true,true);
    std::printf("directional receiver join: unsplit=(%.2f, %.2f), split=(%.2f, %.2f)\n",
        joined[0],joined[1],split[0],split[1]);
    require(split==joined,"directional flux falls at a coplanar instance join");
    require(deposit(false,true)[1]==0,"finite flux crossed the instance restriction");
    require(!RtrFluxMatchesReceiver(true,false,1,.02f,tolerance),"directional flux reached a different plane");
    require(!RtrFluxMatchesReceiver(true,false,0,0,tolerance),"directional flux crossed a receiver corner");
}

int main(){
    checkSplitReceiver();
    checkDirectionalSamplingPhase();
    checkEmissionTiles();
    checkWorldAnchoredEmission();
    checkDisjointSourceCoverage();
    constexpr auto full=BoundedDirectionalFluxGrid(2560,1494,Budget);
    constexpr auto third=BoundedDirectionalFluxGrid(854,498,Budget);
    static_assert(full.width==427&&full.height==249&&full.width==third.width&&full.height==third.height);
    static_assert(BoundedDirectionalFluxGrid(79,17,Budget).width==79);
    constexpr auto irradiance=rtr::optical::DirectionalIrradianceGrid(854,498,65536);
    static_assert(irradiance.width==143&&irradiance.height==83);
    constexpr auto packed=rtr::optical::DirectionalFluxPyramidExtent(irradiance);
    static_assert(packed.width==143&&packed.height==113);
    static_assert(rtr::optical::DirectionalFluxPyramidExtent({1,16384}).height==16384);
    static_assert(rtr::optical::DirectionalIrradianceGrid(64,32,65536).width==64);
    static_assert(rtr::optical::DirectionalIrradianceGrid(1,1,1).width==1);
    for(const auto size:{DirectionalFluxGrid{3840,2160},{7680,4320},{4320,7680},{1,UINT32_MAX}}){
        const auto grid=BoundedDirectionalFluxGrid(size.width,size.height,Budget);
        require(grid.width&&grid.height&&uint64_t(grid.width)*grid.height<=Budget,"guide exceeded its budget");
    }
    require(RtrFluxMatchesPlane(1.f,.002f,.003f),"same plane rejected");
    require(!RtrFluxMatchesPlane(1.f,.02f,.003f),"parallel foreground accepted");
    require(!RtrFluxMatchesPlane(-1.f,0.f,.003f),"back face accepted");
    checkUniformBeam(full);
    checkUniformBeam(irradiance);
    for(float ratio:{10.f,64.f,256.f,10000.f,1000000.f})checkBroadBeam(irradiance,ratio);
    std::puts("directional flux grid: bounded, flux conserving, plane checked");
}
