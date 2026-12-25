// Included after AuthoredMeshInputs. Uploads keep validated raw input; the
// archive is only a cold representation for exact comparisons and inheritance.
struct MeshInputArchive {
    std::array<uint32_t,6> words{};
    std::shared_ptr<const MeshInputLease> payload;
    int rawBytes=0;
    bool flatExpanded=false;
    struct Scratch {
        std::unique_ptr<char[]> raw,compressed;
        size_t rawCapacity=0,compressedCapacity=0;
        static char* Ensure(std::unique_ptr<char[]>& buffer,size_t& capacity,size_t size){
            if(size>capacity){buffer=std::make_unique_for_overwrite<char[]>(size);capacity=size;}
            return buffer.get();
        }
    };

    static size_t CandidateBytes(const AuthoredMeshInputs& in){
        if(in.indices.size()!=1||in.indices[0].data!=in.canonicalIndices.data||!in.groupedIndices.empty())return 0;
        const size_t bytes=(in.positions.size()+in.normals.size()+in.tangents.size()+in.uv.size()
            +in.packedNormals.count+in.canonicalIndices.count)*4;
        return bytes>=4096&&bytes<=4*1024*1024?bytes:0;
    }
    static std::shared_ptr<const MeshInputArchive> Capture(const AuthoredMeshInputs& in,ReceiverGeometry* receiver,Scratch& scratch){
        const std::array<MeshInputLease::Range,6> channels{{
            {in.positions.data(),in.positions.size()*4},{in.normals.data(),in.normals.size()*4},
            {in.tangents.data(),in.tangents.size()*4},{in.uv.data(),in.uv.size()*4},
            {in.packedNormals.data,size_t(in.packedNormals.count)*4},{in.canonicalIndices.data,size_t(in.canonicalIndices.count)*4}}};
        size_t size=0;
        for(const auto& ch:channels)size+=ch.size;
        // A fresh receiver will keep its own uncompressed map. Charge that copy
        // against the savings before selecting the archive representation.
        const size_t mapBytes=receiver?receiver->indices.size()*4:0;
        const size_t budget=size-size/4;
        if(mapBytes>=budget)return {};
        auto* raw=Scratch::Ensure(scratch.raw,scratch.rawCapacity,size);
        size_t offset=0;
        for(const auto& ch:channels){
            if(ch.size)std::memcpy(raw+offset,ch.data,ch.size);
            offset+=ch.size;
        }
        auto* compressed=Scratch::Ensure(scratch.compressed,scratch.compressedCapacity,budget-mapBytes);
        const int count=LZ4_compress_default(raw,compressed,int(size),int(budget-mapBytes));
        if(!count)return {};
        auto archive=std::make_shared<MeshInputArchive>();
        for(size_t i=0;i<channels.size();++i)archive->words[i]=uint32_t(channels[i].size/4);
        archive->rawBytes=int(size);
        archive->flatExpanded=in.flatExpanded;
        using Range=MeshInputLease::Range;
        archive->payload=std::make_shared<MeshInputLease>(std::array<Range,1>{{
            {reinterpret_cast<const uint8_t*>(compressed),size_t(count)}}},in.lease->accounting);
        if(mapBytes){
            const size_t baselineBytes=receiver->baseline.size()*4,colorBytes=receiver->colors.size()*4;
            auto owner=std::make_shared<MeshInputLease>(std::array<Range,3>{{
                {receiver->baseline.data(),baselineBytes},{receiver->colors.data(),colorBytes},
                {receiver->indices.data(),mapBytes}}},in.lease->accounting);
            const auto* data=owner->bytes.data();
            receiver->baseline={data,baselineBytes/4};
            receiver->colors={data+baselineBytes,colorBytes/4};
            receiver->indices={data+baselineBytes+colorBytes,mapBytes/4};
            receiver->indexOwner=std::move(owner);
        }
        return archive;
    }

    std::shared_ptr<const AuthoredMeshInputs> Restore()const{
        auto block=std::make_shared<MeshInputBlock>(rawBytes);
        const auto bytes=payload->bytes;
        if(LZ4_decompress_safe(reinterpret_cast<const char*>(bytes.data()),reinterpret_cast<char*>(block->data.get()),
                int(bytes.size()),rawBytes)!=rawBytes)throw std::runtime_error("Invalid resident mesh archive");
        auto in=std::make_shared<AuthoredMeshInputs>();
        in->AdoptGeometry(block,payload->accounting);
        const uint8_t* cursor=block->data.get();
        auto take=[&](size_t channel){const auto* start=cursor;cursor+=size_t(words[channel])*4;return start;};
        in->positions={take(0),words[0]};in->normals={take(1),words[1]};
        in->tangents={take(2),words[2]};in->uv={take(3),words[3]};
        in->packedNormals={take(4),words[4]};in->canonicalIndices={take(5),words[5]};
        in->indices.push_back(in->canonicalIndices);in->indexCount=words[5];in->flatExpanded=flatExpanded;
        return in;
    }
};

struct MeshInputSource {
    std::shared_ptr<const AuthoredMeshInputs> hot;
    std::shared_ptr<const MeshInputArchive> archive;
    explicit operator bool()const{return hot||archive;}
    std::shared_ptr<const AuthoredMeshInputs> Read()const{return archive?archive->Restore():hot;}
    uint32_t Layout()const{
        if(!archive)return hot->Layout();
        return 1u|(archive->words[2]?2u:0u)|(archive->words[3]?4u:0u);
    }
    size_t UploadBytes(size_t vertices,size_t indices)const{
        const auto layout=Layout();
        return vertices*(16+((layout&2)?4:0)+((layout&4)?8:0))+indices*4;
    }
};
