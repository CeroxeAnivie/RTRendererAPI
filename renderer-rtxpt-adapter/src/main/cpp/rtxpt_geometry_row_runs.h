#pragma once

#include <algorithm>
#include <cstddef>
#include <vector>

namespace rtr::upstream::scene_upload {

// References the native CPU row array, whose capacity is fixed for the publication.
template<class Row> class GeometryRowRuns {
    struct Run { size_t first, end; const Row* rows; };
    std::vector<Run> m_runs;
    bool m_ordered=true;
public:
    void Clear(){m_runs.clear();m_ordered=true;}

    template<class RowAddress> void Add(size_t index,RowAddress rowAddress){
        if(!m_runs.empty()){
            auto& last=m_runs.back();
            if(index==last.end){++last.end;return;}
            if(index>=last.first&&index<last.end)return;
            if(index<last.first)m_ordered=false;
        }
        m_runs.push_back({index,index+1,rowAddress()});
    }

    template<class Write> void WriteRuns(Write write){
        if(!m_ordered)
            std::sort(m_runs.begin(),m_runs.end(),[](const Run& a,const Run& b){return a.first<b.first;});
        for(size_t i=0;i<m_runs.size();){
            auto run=m_runs[i++];
            while(i<m_runs.size()&&m_runs[i].first<=run.end)
                run.end=std::max(run.end,m_runs[i++].end);
            write(run.first,run.rows,run.end-run.first);
        }
    }
};

} // namespace rtr::upstream::scene_upload
