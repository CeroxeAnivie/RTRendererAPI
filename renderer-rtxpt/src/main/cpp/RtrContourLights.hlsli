// A footprint shares the candidates whose supports can reach its receiver
// plane. Visibility and the channel maxima still belong to each receiver.
static const uint RtrContourLightCapacity = 24;
struct RtrContourLights {
    uint count;
    uint slots[RtrContourLightCapacity];
};
static RtrContourLights rtrContourLights;
static bool rtrUseContourLights;

bool RtrGatherContourLights(float3 lower, float3 upper, out RtrContourLights lights)
{
    lights = (RtrContourLights)0;
    const uint sourceCount = uint(t_Sources[0].position.x);
    if (sourceCount == 0) return true;
    const bool linearL1 = t_Sources[0].extent.x != 0;
    const float3 center = lower + (upper - lower) * .5;
    uint stack[32], pending = 0;
    uint next = uint(t_Sources[0].position.y);
    [loop] while (next != 0xffffffffu) {
        const RtrNode node = t_SourceTree[next];
        const float3 delta = max(max(node.lower.xyz - upper, lower - node.left.xyz), 0);
        const float radius = node.upper.z;
        const bool supported = radius > 0 && (linearL1
            ? dot(delta, 1.0.xxx) <= radius * 1.000004
            : all(delta <= radius) && dot(delta, delta) <= radius * radius * 1.000004);
        if (supported && node.upper.w < 0) {
            const uint left = uint(node.lower.w), right = uint(node.left.w);
            const RtrNode a = t_SourceTree[left], b = t_SourceTree[right];
            const float3 da = max(max(a.lower.xyz - center, center - a.left.xyz), 0);
            const float3 db = max(max(b.lower.xyz - center, center - b.left.xyz), 0);
            const bool leftFirst = linearL1 ? dot(da, 1.0.xxx) < dot(db, 1.0.xxx) : dot(da, da) < dot(db, db);
            stack[pending++] = leftFirst ? right : left;
            next = leftFirst ? left : right;
            continue;
        }
        next = pending ? stack[--pending] : 0xffffffffu;
        if (!supported || uint(node.upper.w) >= sourceCount) continue;
        if (lights.count == RtrContourLightCapacity) return false;
        lights.slots[lights.count++] = uint(node.upper.w);
    }
    return true;
}
