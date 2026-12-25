#include "rtxpt_geometry_row_runs.h"

#include <array>
#include <iostream>
#include <random>
#include <stdexcept>

using rtr::upstream::scene_upload::GeometryRowRuns;

static void Check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}

int main(){
    std::array<int,128> nativeRows{},gpuRows{};
    std::array<bool,128> dirty{};
    GeometryRowRuns<int> runs;
    size_t rowLookups=0;
    const auto add=[&](size_t row){
        dirty.at(row)=true;
        runs.Add(row,[&]{++rowLookups;return &nativeRows.at(row);});
    };
    const auto verify=[&]{
        size_t writes=0,lastEnd=0,expectedWrites=0;
        gpuRows.fill(-1);
        runs.WriteRuns([&](size_t first,const int* source,size_t count){
            Check(first+count<=gpuRows.size()&&source==nativeRows.data()+first,"Wrong native row address or range");
            Check(!writes||first>lastEnd,"Merged ranges must be disjoint and separated by a gap");
            std::copy_n(source,count,gpuRows.data()+first);
            lastEnd=first+count;
            ++writes;
        });
        for(size_t i=0;i<dirty.size();++i){
            Check(gpuRows[i]==(dirty[i]?nativeRows[i]:-1),"Missing row, stale row or overwritten clean row");
            if(dirty[i]&&(i==0||!dirty[i-1]))++expectedWrites;
        }
        Check(writes==expectedWrites,"Expected one write per contiguous range");
        runs.Clear();
        dirty.fill(false);
    };
    for(size_t i=0;i<nativeRows.size();++i)nativeRows[i]=int(i);
    verify();
    for(size_t i=8;i<100;++i)add(i);
    add(8);
    Check(rowLookups==1,"An ordered contiguous publication needs only its starting address");
    verify();
    for(const size_t row:{9,10,11,3,4,9,10,11,12,13,2,4,8,3})add(row);
    nativeRows[9]=333; // A later edit wins even after the run already holds its source address.
    verify();
    std::mt19937 random(6621);
    for(size_t pass=0;pass<512;++pass){
        for(size_t i=0,n=random()%384;i<n;++i)add(random()%nativeRows.size());
        verify();
    }
    std::cout<<"GEOMETRY_ROW_RUNS PASS ordered, gaps, overlap, duplicate, final bytes, reset, 512 permutations\n";
}
