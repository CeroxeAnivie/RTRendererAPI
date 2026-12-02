struct RegionRow { uint4 words[4]; };
struct Update { uint row; RegionRow value; };
StructuredBuffer<Update> updates : register(t0);
RWStructuredBuffer<RegionRow> destination : register(u0);
cbuffer Batch : register(b0) { uint updateCount; };

[numthreads(64, 1, 1)]
void main(uint3 thread : SV_DispatchThreadID) {
    if (thread.x < updateCount) {
        Update update = updates[thread.x];
        destination[update.row] = update.value;
    }
}
