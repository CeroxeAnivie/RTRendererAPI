#pragma once

#include "rtxpt_geometry_ranges.h"
#include "rtxpt_geometry_overflow_heap.h"
#include "rtxpt_frame_batch.h"

namespace rtr::upstream {
// Transaction inputs are packed straight into their final native layout.
// Mutable direct buffers preserve each mesh's ranges across compatible edits.
// All writes execute after prior readers on the same graphics queue; the host
// seals partially occupied pages after a complete-renderer asynchronous prefix.
class DirectGeometry final {
    using Mesh=donut::engine::MeshInfo;
    using Buffers=donut::engine::BufferGroup;
    using Attribute=donut::engine::VertexAttribute;
    static constexpr size_t BatchMeshLimit=32;
    static constexpr size_t PackingBytesPerLane=256*1024;
    std::vector<uint8_t> m_vertices;
    std::vector<uint32_t> m_indices;
    std::unordered_set<nvrhi::IBuffer*> m_written;
    struct Page {
        nvrhi::BufferHandle buffer;
        std::shared_ptr<donut::engine::DescriptorHandle> descriptor;
        std::shared_ptr<GeometryRanges> ranges;
        uint64_t writeEpoch=0;
    };
    struct Pages {
        std::vector<Page> slots;
        size_t current=0;
    };
    std::array<Pages,2> m_pages;
    GeometryOverflowHeap m_overflow;
    // Keep the previous prewarm and overflow byte budgets. Larger pages reduce
    // both committed resource calls and per-page descriptors for the same bytes.
    static constexpr std::array<size_t,2> PrewarmPages{64,68};
    static constexpr size_t OverflowPages=24;
    uint64_t m_writeEpoch=1;
    bool m_pagesPrepared=false;
    struct Lease {
        std::shared_ptr<GeometryRanges> ranges;
        GeometryRanges::Range range;

        Lease()=default;
        Lease(std::shared_ptr<GeometryRanges> owner,GeometryRanges::Range allocation)
            :ranges(std::move(owner)),range(allocation){}
        Lease(Lease&&)=default;
        Lease& operator=(Lease&&)=delete;
        ~Lease(){if(ranges)ranges->Release(range);}
    };
    // The host retains retired BufferGroups across both GPU queues. The range
    // is returned only when the last owner of that published group releases it.
    struct BatchBuffers final : Buffers {
        Lease vertexLease,indexLease;
        BatchBuffers(Lease vertex,Lease index)
            :vertexLease(std::move(vertex)),indexLease(std::move(index)){}
    };
    struct Slice {
        nvrhi::BufferHandle buffer;
        std::shared_ptr<donut::engine::DescriptorHandle> descriptor;
        uint64_t offset;
        Lease lease;
    };
    static constexpr uint32_t PageBytes(bool indices){return indices?1024*1024:4*1024*1024;}
    Page CreatePage(nvrhi::IDevice* device,
        const std::shared_ptr<donut::engine::DescriptorTableManager>& descriptors,uint64_t bytes,bool indices,bool prepare,bool pooled){
        Page next;
        nvrhi::BufferDesc desc;
        desc.byteSize=nvrhi::align<uint64_t>(bytes,256);
        desc.debugName=indices?"API direct index page":"API direct vertex page";
        desc.isVertexBuffer=!indices;desc.isIndexBuffer=indices;
        desc.format=indices?nvrhi::Format::R32_UINT:nvrhi::Format::UNKNOWN;
        desc.canHaveRawViews=true;desc.canHaveTypedViews=true;desc.isAccelStructBuildInput=true;
        desc.initialState=nvrhi::ResourceStates::ShaderResource|nvrhi::ResourceStates::AccelStructBuildInput;
        desc.keepInitialState=true;
        {RtrDiagnostics::Scope allocation(prepare?RtrDiagnostics::ResourcePrebuild:RtrDiagnostics::BufferAllocate,
                1,0,1,0,RtrDiagnostics::Identity(desc.debugName),0,0,desc.byteSize);
            if(!pooled)next.buffer=m_overflow.Place(device,desc);
            if(!next.buffer){
                RtrDiagnostics::Scope committed(RtrDiagnostics::DefaultBufferCommitted,1,0,2,0,
                    RtrDiagnostics::Identity(desc.debugName),0,RtrDiagnostics::Topology,desc.byteSize);
                next.buffer=device->createBuffer(desc);
            }}
        if(next.buffer&&descriptors){RtrDiagnostics::Scope allocation(RtrDiagnostics::DescriptorAllocate,1);
            next.descriptor=std::make_shared<donut::engine::DescriptorHandle>(descriptors->CreateDescriptorHandle(
                nvrhi::BindingSetItem::RawBuffer_SRV(0,next.buffer)));}
        if(next.buffer&&pooled)next.ranges=std::make_shared<GeometryRanges>(PageBytes(indices));
        return next;
    }
    std::optional<Slice> TryReserve(Page& page,uint32_t bytes){
        // Across an unordered boundary, a live reader can transition the whole
        // resource. A page may rejoin the current epoch once all prior owners
        // and native command lists have let go of it.
        if(page.writeEpoch!=m_writeEpoch){
            const bool descriptorFree=!page.descriptor||page.descriptor.use_count()==1;
            if(!descriptorFree||page.buffer->GetRefCount()!=(page.descriptor?2ul:1ul))return {};
        }
        auto range=page.ranges->Acquire(bytes);
        if(!range)return {};
        page.writeEpoch=m_writeEpoch;
        return Slice{page.buffer,page.descriptor,range->ByteOffset(),Lease(page.ranges,*range)};
    }
    Slice Reserve(nvrhi::IDevice* device,
        const std::shared_ptr<donut::engine::DescriptorTableManager>& descriptors,uint64_t bytes,bool indices){
        if(bytes<=PageBytes(indices)){
            auto& pages=m_pages[indices];
            const auto size=pages.slots.size();
            {
                RtrDiagnostics::Scope acquire(RtrDiagnostics::PoolAcquire,1,0,2,0,0,0,0,bytes);
                for(size_t probe=0;probe<size;++probe){
                    const size_t i=(pages.current+probe)%size;
                    if(auto slice=TryReserve(pages.slots[i],uint32_t(bytes))){
                        pages.current=i;
                        acquire.event[11]|=RtrDiagnostics::CacheHit;
                        return std::move(*slice);
                    }
                }
                acquire.event[11]|=RtrDiagnostics::CacheMiss;
            }
            if(size<PrewarmPages[indices]+OverflowPages){
                auto page=CreatePage(device,descriptors,PageBytes(indices),indices,false,true);
                if(page.buffer){
                    auto range=page.ranges->Acquire(uint32_t(bytes));
                    page.writeEpoch=m_writeEpoch;
                    Slice slice{page.buffer,page.descriptor,range->ByteOffset(),Lease(page.ranges,*range)};
                    pages.slots.push_back(std::move(page));
                    pages.current=size;
                    return slice;
                }
            }
        }
        auto page=CreatePage(device,descriptors,bytes,indices,false,false);
        if(!page.buffer)throw std::runtime_error("Direct geometry page allocation failed");
        return {std::move(page.buffer),std::move(page.descriptor),0,{}};
    }
    static bool Same(const AuthoredMeshInputs::FloatView& a,const AuthoredMeshInputs::FloatView& b){
        return a.size()==b.size()&&(a.empty()||std::memcmp(a.data(),b.data(),a.size()*sizeof(float))==0);
    }
    static bool SameIndices(const AuthoredMeshInputs& a,const AuthoredMeshInputs& b){
        if(a.indexCount!=b.indexCount||a.indices.size()!=b.indices.size())return false;
        for(size_t i=0;i<a.indices.size();++i)if(a.indices[i].count!=b.indices[i].count
            ||std::memcmp(a.indices[i].data,b.indices[i].data,size_t(a.indices[i].count)*4)!=0)return false;
        return true;
    }
    static bool SameNormals(const AuthoredMeshInputs& before,const AuthoredMeshInputs& after){
        if(before.packedNormals.count||after.packedNormals.count){
            // The authored/generated transition keeps its real input update.
            // Generated values already use the official final GPU encoding.
            return before.packedNormals.count==after.packedNormals.count
                &&before.packedNormals.count
                &&std::memcmp(before.packedNormals.data,after.packedNormals.data,size_t(before.packedNormals.count)*4)==0;
        }
        return Same(before.normals,after.normals);
    }
    static size_t Stride(Attribute attribute){
        switch(attribute){case Attribute::Position:return 12;case Attribute::TexCoord1:return 8;default:return 4;}
    }
    static const void* NativeChannel(const AuthoredMeshInputs& input,Attribute attribute){
        if(input.flatExpanded)return nullptr;
        switch(attribute){
        case Attribute::Position:return input.positions.data();
        case Attribute::TexCoord1:return input.uv.data();
        case Attribute::Normal:return input.packedNormals.data;
        default:return nullptr;
        }
    }
    static void Pack(uint8_t* target,const AuthoredMeshInputs& input,Attribute attribute){
        const size_t vertices=input.OutputVertices();
        if(const auto* source=NativeChannel(input,attribute)){
            std::memcpy(target,source,vertices*Stride(attribute));return;
        }
        if(attribute==Attribute::Position){
            for(size_t v=0;v<vertices;++v)std::memcpy(target+v*12,input.positions.data()+size_t(input.SourceVertex(v))*12,12);
            return;
        }
        if(attribute==Attribute::TexCoord1){
            for(size_t v=0;v<vertices;++v)std::memcpy(target+v*8,input.uv.data()+size_t(input.SourceVertex(v))*8,8);
            return;
        }
        for(size_t v=0;v<vertices;++v){
            const auto source=attribute==Attribute::Normal?input.NormalVertex(v):input.SourceVertex(v);
            uint32_t packed=attribute==Attribute::Normal
                ?input.PackedNormal(v)
                :donut::math::vectorToSnorm8(donut::math::float4(input.tangents[source*4],input.tangents[source*4+1],input.tangents[source*4+2],input.tangents[source*4+3]));
            std::memcpy(target+v*4,&packed,4);
        }
    }
    static void PackIndices(uint32_t* target,const AuthoredMeshInputs& input){
        if(input.flatExpanded){for(uint32_t corner=0;corner<input.indexCount;++corner)target[corner]=corner;return;}
        size_t offset=0;
        for(const auto& part:input.indices){std::memcpy(target+offset,part.data,size_t(part.count)*4);offset+=part.count;}
    }
    void Update(nvrhi::ICommandList* commands,AuthoredMeshInfo& mesh,RtrDiagnostics::Scope& total){
        const auto owner=mesh.pendingInputs.Read();const auto& input=*owner;
        const std::array<Attribute,4> channels{Attribute::Position,Attribute::Normal,Attribute::Tangent,Attribute::TexCoord1};
        RtrDiagnostics::Scope upload(RtrDiagnostics::BufferUpload,0,0,1);
        uint64_t bytes=0;bool vertexWritten=false;
        for(size_t channel=0;channel<channels.size();++channel){
            if(!(mesh.directDirtyChannels&(1u<<channel)))continue;
            const auto& range=mesh.buffers->getVertexBufferRange(channels[channel]);if(!range.byteSize)continue;
            const auto stride=Stride(channels[channel]),size=size_t(mesh.totalVertices)*stride;
            const void* source=NativeChannel(input,channels[channel]);
            if(!source){m_vertices.resize(size);Pack(m_vertices.data(),input,channels[channel]);source=m_vertices.data();}
            commands->writeBuffer(mesh.buffers->vertexBuffer,source,size,range.byteOffset+size_t(mesh.vertexOffset)*stride);
            bytes+=size;vertexWritten=true;
        }
        bool indexWritten=(mesh.directDirtyChannels&16)!=0;
        if(indexWritten){
            const void* source;
            if(!input.flatExpanded&&input.indices.size()==1)source=input.indices.front().data;
            else{m_indices.resize(input.indexCount);PackIndices(m_indices.data(),input);source=m_indices.data();}
            const size_t size=size_t(input.indexCount)*4;
            commands->writeBuffer(mesh.buffers->indexBuffer,source,size,size_t(mesh.indexOffset)*4);
            bytes+=size;
        }
        const auto objects=uint64_t(vertexWritten)+uint64_t(indexWritten);
        if(objects){upload.event[8]=objects;upload.event[21]=bytes;
            upload.event[11]|=RtrDiagnostics::CacheHit;
            if(vertexWritten&&m_written.insert(mesh.buffers->vertexBuffer.Get()).second)++total.event[8];
            if(indexWritten&&m_written.insert(mesh.buffers->indexBuffer.Get()).second)++total.event[8];
            total.event[21]+=bytes;}
        mesh.pendingInputs={};mesh.directDirtyChannels=0;
    }
    void Create(nvrhi::IDevice* device,nvrhi::ICommandList* commands,
        const std::shared_ptr<donut::engine::DescriptorTableManager>& descriptors,
        const std::vector<std::shared_ptr<Mesh>>& batch,uint32_t layout,size_t vertices,size_t indices,
        RtrDiagnostics::Scope& total,donut::engine::ThreadPool* workers){
        Buffers layoutRanges;
        uint64_t vertexBytes=0;
        const auto append=[&](Attribute attribute,size_t stride){auto& range=layoutRanges.getVertexBufferRange(attribute);
            range.byteOffset=vertexBytes;range.byteSize=nvrhi::align<uint64_t>(vertices*stride,16);vertexBytes+=range.byteSize;};
        append(Attribute::Position,12);append(Attribute::Normal,4);
        if(layout&2)append(Attribute::Tangent,4);if(layout&4)append(Attribute::TexCoord1,8);
        auto vertex=Reserve(device,descriptors,vertexBytes,false),index=Reserve(device,descriptors,indices*4,true);
        auto shared=std::make_shared<BatchBuffers>(std::move(vertex.lease),std::move(index.lease));
        shared->vertexBufferRanges=layoutRanges.vertexBufferRanges;
        m_vertices.resize(size_t(vertexBytes));m_indices.resize(indices);
        // All payload bytes below are overwritten. Only the inter-channel alignment is padding.
        for(auto attribute:{Attribute::Position,Attribute::Normal,Attribute::Tangent,Attribute::TexCoord1}){
            const auto& range=shared->getVertexBufferRange(attribute);if(!range.byteSize)continue;
            const size_t used=vertices*Stride(attribute);
            std::memset(m_vertices.data()+range.byteOffset+used,0,range.byteSize-used);
        }
        struct Offsets { size_t vertices,indices; };
        std::array<Offsets,BatchMeshLimit> offsets;
        size_t vertexOffset=0,indexOffset=0;
        for(size_t at=0;at<batch.size();++at){
            offsets[at]={vertexOffset,indexOffset};
            vertexOffset+=batch[at]->totalVertices;
            indexOffset+=batch[at]->totalIndices;
        }
        // Workers only see immutable input and non-overlapping staging ranges.
        // Publish BufferGroup offsets and record the two uploads after the join.
        const uint64_t bytes=vertexBytes+indices*4;
        const auto& ranges=*shared;
        auto* vertexTarget=m_vertices.data();
        auto* indexTarget=m_indices.data();
        RunCpuRanges(workers,batch.size(),size_t(bytes/PackingBytesPerLane),[&](size_t first,size_t end){
            for(size_t at=first;at<end;++at){
                const auto owner=PendingMeshInputs(*batch[at]).Read();const auto& input=*owner;
                const auto [firstVertex,firstIndex]=offsets[at];
                for(auto attribute:{Attribute::Position,Attribute::Normal,Attribute::Tangent,Attribute::TexCoord1}){
                    const auto& range=ranges.getVertexBufferRange(attribute);
                    if(range.byteSize)Pack(vertexTarget+range.byteOffset+firstVertex*Stride(attribute),input,attribute);
                }
                PackIndices(indexTarget+firstIndex,input);
            }
        });
        for(size_t at=0;at<batch.size();++at){
            auto& mesh=*batch[at];
            mesh.vertexOffset=uint32_t(offsets[at].vertices);
            mesh.indexOffset=uint32_t(offsets[at].indices+index.offset/4);
            mesh.buffers=shared;
        }
        shared->vertexBuffer=vertex.buffer;shared->indexBuffer=index.buffer;
        shared->vertexBufferDescriptor=vertex.descriptor;shared->indexBufferDescriptor=index.descriptor;
        for(auto attribute:{Attribute::Position,Attribute::Normal,Attribute::Tangent,Attribute::TexCoord1}){
            auto& range=shared->getVertexBufferRange(attribute);if(range.byteSize)range.byteOffset+=vertex.offset;}
        {RtrDiagnostics::Scope upload(RtrDiagnostics::BufferUpload,2,0,1,0,0,0,0,bytes);
            commands->writeBuffer(shared->vertexBuffer,m_vertices.data(),m_vertices.size(),vertex.offset);
            commands->writeBuffer(shared->indexBuffer,m_indices.data(),m_indices.size()*4,index.offset);}
        total.event[21]+=bytes;
        if(m_written.insert(shared->vertexBuffer.Get()).second)++total.event[8];
        if(m_written.insert(shared->indexBuffer.Get()).second)++total.event[8];
        for(const auto& base:batch){auto& mesh=static_cast<AuthoredMeshInfo&>(*base);
            mesh.directVertexCapacity=mesh.totalVertices;mesh.directIndexCapacity=mesh.totalIndices;
            mesh.directLayout=mesh.pendingInputs.Layout();mesh.pendingInputs={};
            mesh.mutableDirectStorage=true;mesh.directDirtyChannels=0;}
    }
public:
    void PreparePages(nvrhi::IDevice* device,const std::shared_ptr<donut::engine::DescriptorTableManager>& descriptors){
        if(m_pagesPrepared)return;
        m_pagesPrepared=true;
        m_overflow.Prepare(device);
        for(size_t type=0;type<m_pages.size();++type){
            auto& slots=m_pages[type].slots;slots.reserve(PrewarmPages[type]+OverflowPages);
            const bool indices=type==1;
            while(slots.size()<PrewarmPages[type]){
                auto page=CreatePage(device,descriptors,PageBytes(indices),indices,true,true);
                if(!page.buffer)break;
                slots.push_back(std::move(page));
            }
        }
    }
    void SetOrderedWrites(bool ordered){
        // Separate queues transition whole resources, even for disjoint ranges.
        // Seal previously writable pages while their asynchronous readers live.
        if(!ordered)++m_writeEpoch;
    }
    static uint32_t ChangedChannels(const AuthoredMeshInputs& before,const AuthoredMeshInputs& after){
        // The output expansion map changes every packed channel even when its
        // canonical position/UV spans are identical. Keep that edit explicit.
        if(before.flatExpanded!=after.flatExpanded)return 31;
        if(before.flatExpanded&&!SameIndices(before,after))return 31;
        return (!Same(before.positions,after.positions)?1u:0u)|(!SameNormals(before,after)?2u:0u)
            |(!Same(before.tangents,after.tangents)?4u:0u)|(!Same(before.uv,after.uv)?8u:0u)
            |(!SameIndices(before,after)?16u:0u);
    }
    void Upload(nvrhi::IDevice* device,nvrhi::ICommandList* commands,
        const std::shared_ptr<donut::engine::DescriptorTableManager>& descriptors,
        const std::vector<std::shared_ptr<Mesh>>& meshes,donut::engine::ThreadPool* workers){
        RtrDiagnostics::Scope preparation(RtrDiagnostics::SceneMeshPreparation,meshes.size());
        RtrDiagnostics::Scope upload(RtrDiagnostics::MeshBufferUpload);
        m_written.clear();
        std::array<std::vector<std::shared_ptr<Mesh>>,8> layouts;
        std::unordered_set<Mesh*> selected;
        for(const auto& base:meshes){
            auto& mesh=static_cast<AuthoredMeshInfo&>(*base);
            if(!mesh.pendingInputs||!selected.insert(base.get()).second)continue;
            if(mesh.mutableDirectStorage){Update(commands,mesh,upload);continue;}
            if(mesh.buffers->vertexBuffer||mesh.buffers->indexBuffer)throw std::logic_error("New direct geometry already owns native storage");
            layouts.at(mesh.pendingInputs.Layout()).push_back(base);
        }
        std::vector<std::shared_ptr<Mesh>> batch;
        if(std::any_of(layouts.begin(),layouts.end(),[](const auto& meshes){return !meshes.empty();}))batch.reserve(BatchMeshLimit);
        for(uint32_t layout=0;layout<layouts.size();++layout){size_t vertices=0,indices=0,bytes=0;
            const auto flush=[&](){if(batch.empty())return;Create(device,commands,descriptors,batch,layout,vertices,indices,upload,workers);batch.clear();vertices=indices=bytes=0;};
            for(const auto& mesh:layouts[layout]){
                const size_t size=PendingMeshInputs(*mesh).UploadBytes(mesh->totalVertices,mesh->totalIndices);
                if(!batch.empty()&&(batch.size()==BatchMeshLimit||bytes+size>1024*1024))flush();
                batch.push_back(mesh);vertices+=mesh->totalVertices;indices+=mesh->totalIndices;bytes+=size;
                if(size>1024*1024)flush();
            }
            flush();
        }
        // Bindless descriptors do not provide automatic per-buffer transitions.
        // Publish read state before this frame's BLAS and shader consumers.
        for(auto* buffer:m_written)commands->setBufferState(buffer,
            nvrhi::ResourceStates::ShaderResource|nvrhi::ResourceStates::AccelStructBuildInput);
        commands->commitBarriers();
    }
};
}
