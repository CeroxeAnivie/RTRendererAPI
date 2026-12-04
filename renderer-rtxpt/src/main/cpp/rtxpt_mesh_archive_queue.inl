// One scene owner produces and installs; a private CPU lane only packs bytes.
// A slot is not reusable until the scene owner consumes its completion. Thus
// admission, processing and uninstalled results share one strict memory budget.
class MeshArchiveQueue {
public:
    struct ReceiverChannels {
        RtrInputSpan<float> baseline;
        RtrInputSpan<uint32_t> colors,indices;
    };
    struct Entry {
        std::weak_ptr<const AuthoredMeshInputs> generation;
        std::string name;
        ReceiverChannels receiver{};
        ReceiverGeometry compactReceiver;
        std::shared_ptr<const MeshInputArchive> archive;
        size_t bytes=0;
        uint64_t sequence=0,revision=0;
    };

    MeshArchiveQueue():worker([this]{Pack();}){}
    ~MeshArchiveQueue(){
        published.fetch_or(StopBit,std::memory_order_release);
        published.notify_one();
        worker.join();
    }

    bool Submit(std::string_view name,const std::shared_ptr<const AuthoredMeshInputs>& input,
        size_t bytes,const ReceiverGeometry* receiver) {
        if(write-read==Capacity||bytes>ByteLimit-inFlightBytes)return false;
        auto& entry=entries[write%Capacity];
        try{entry.name=name;}catch(const std::bad_alloc&){return false;}
        entry.generation=input;
        // Borrow these spans only while the worker holds this input generation.
        if(receiver&&receiver->indexOwner==input->lease)
            entry.receiver={receiver->baseline,receiver->colors,receiver->indices};
        entry.bytes=bytes;
        entry.sequence=RtrDiagnostics::frame.load(std::memory_order_relaxed);
        entry.revision=RtrDiagnostics::revision.load(std::memory_order_relaxed);
        inFlightBytes+=bytes;
        ++write;
        return true;
    }

    void Publish() noexcept {
        if(published.load(std::memory_order_relaxed)==write)return;
        published.store(write,std::memory_order_release);
        published.notify_one();
    }

    template<class Install> void Consume(Install&& install){
        // Spread installation and large input frees across frames, independently
        // of how many completions accumulated while the camera was stationary.
        const auto end=std::min(completed.load(std::memory_order_acquire),read+InstallLimit);
        for(size_t processedBytes=0;read<end&&processedBytes<InstallBytes;++read){
            auto& entry=entries[read%Capacity];
            if(entry.archive)install(entry);
            processedBytes+=entry.bytes;
            inFlightBytes-=entry.bytes;
            entry=Entry{};
        }
    }

private:
    static constexpr size_t Capacity=512,ByteLimit=48*1024*1024,InstallLimit=64,InstallBytes=4*1024*1024;
    static constexpr uint64_t StopBit=uint64_t{1}<<63;
    std::array<Entry,Capacity> entries{};
    alignas(64) std::atomic<uint64_t> published{0};
    alignas(64) std::atomic<uint64_t> completed{0};
    alignas(64) uint64_t read=0,write=0;
    size_t inFlightBytes=0;
    std::thread worker;

    void Pack() noexcept {
#ifdef _WIN32
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
#endif
        MeshInputArchive::Scratch scratch;
        for(uint64_t next=0;;){
            const auto ready=published.load(std::memory_order_acquire);
            if(ready&StopBit)return;
            if(next==ready){published.wait(ready,std::memory_order_acquire);continue;}
            const auto sequence=entries[next%Capacity].sequence,revision=entries[next%Capacity].revision;
            RtrDiagnostics::Scope pack(RtrDiagnostics::MeshArchivePacking,0,0,2,0,0,0,0,0,sequence,revision);
            const auto end=std::min(ready,next+32);
            for(;next<end;++next){
                if(published.load(std::memory_order_relaxed)&StopBit)return;
                auto& entry=entries[next%Capacity];
                if(entry.sequence!=sequence||entry.revision!=revision)break;
                ++pack.event[8];pack.event[21]+=entry.bytes;
                if(auto input=entry.generation.lock()){
                    try{
                        const bool copiesReceiver=!entry.receiver.indices.empty();
                        if(copiesReceiver){
                            entry.compactReceiver.name=entry.name+":0";
                            entry.compactReceiver.baseline=entry.receiver.baseline;
                            entry.compactReceiver.colors=entry.receiver.colors;
                            entry.compactReceiver.indices=entry.receiver.indices;
                        }
                        entry.archive=MeshInputArchive::Capture(*input,copiesReceiver?&entry.compactReceiver:nullptr,scratch);
                        pack.event[9]+=bool(entry.archive);
                    }catch(const std::bad_alloc&){
                        // Compression is optional; allocation pressure leaves
                        // the existing exact raw input as the retained copy.
                        pack.event[11]|=RtrDiagnostics::Failed;
                    }
                }
            }
            completed.store(next,std::memory_order_release);
        }
    }
};
