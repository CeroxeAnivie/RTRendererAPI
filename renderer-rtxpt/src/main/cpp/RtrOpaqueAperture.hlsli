// A triangle from the certified opaque mask can prove that another ray is
// blocked. Misses and hits close to an edge still use the original traversal.
struct RtrOpaqueApertureWitness {
    uint axisPlusOne;
    float3 translation;
    float plane;
    float2 vertices[3];
    float2 inwardNormals[3];
};

static RtrOpaqueApertureWitness rtrOpaqueAperture;

bool RtrApertureProvesOpaque(RayDesc ray)
{
    if (!rtrOpaqueAperture.axisPlusOne) return false;
    const uint axis = rtrOpaqueAperture.axisPlusOne - 1;
    const uint u = (axis + 1) % 3, v = (axis + 2) % 3;
    const float3 origin = ray.Origin - rtrOpaqueAperture.translation;
    const float along = ray.Direction[axis];
    if (abs(along) < 1e-5) return false;
    const float t = (rtrOpaqueAperture.plane - origin[axis]) / along;
    const float errorScale = max(max(abs(ray.Origin[axis]), abs(rtrOpaqueAperture.translation[axis])),
        max(abs(rtrOpaqueAperture.plane), abs(t * along)));
    const float tMargin = 2e-6 * max(1., errorScale) / abs(along);
    if (!(t > ray.TMin + tMargin && t < ray.TMax - tMargin)) return false;
    const float2 travel = float2(ray.Direction[u], ray.Direction[v]) * t;
    const float2 at = float2(origin[u], origin[v]) + travel;
    const float2 worldScale = max(abs(float2(ray.Origin[u], ray.Origin[v])),
        abs(float2(rtrOpaqueAperture.translation[u], rtrOpaqueAperture.translation[v])));
    const float2 margin = 2e-6 * max(max(worldScale, abs(travel)), 1.)
        + abs(float2(ray.Direction[u], ray.Direction[v])) * tMargin;
    [unroll] for (uint edge = 0; edge < 3; ++edge) {
        const float2 n = rtrOpaqueAperture.inwardNormals[edge];
        const float2 start = rtrOpaqueAperture.vertices[edge];
        const float inset = dot(abs(n), margin + 2e-6 * abs(start));
        if (!(dot(at - start, n) > inset)) return false;
    }
    return true;
}

void RtrRememberOpaqueAperture(uint instanceIndex, uint geometryIndex, uint primitive)
{
    const InstanceData instance = t_Instances[instanceIndex];
    const float4 x = instance.transform[0], y = instance.transform[1], z = instance.transform[2];
    // This certificate handles translated world-axis faces. Other transforms
    // still use the same visibility query, including rotations and mirrors.
    if (any(x.xyz != float3(1, 0, 0)) || any(y.xyz != float3(0, 1, 0)) || any(z.xyz != float3(0, 0, 1))) return;
    const GeometryData geometry = t_Geometry[instance.firstGeometryIndex + geometryIndex];
    const ByteAddressBuffer indices = t_Buffers[NonUniformResourceIndex(geometry.indexBufferIndex)];
    const ByteAddressBuffer vertices = t_Buffers[NonUniformResourceIndex(geometry.vertexBufferIndex)];
    const uint3 corners = indices.Load3(geometry.indexOffset + primitive * 12);
    const float3 a = RtrPosition(vertices, geometry, corners.x);
    const float3 b = RtrPosition(vertices, geometry, corners.y);
    const float3 c = RtrPosition(vertices, geometry, corners.z);
    const bool3 axial = (a == b) & (a == c);
    if (!any(axial)) return;
    const uint axis = axial.x ? 0 : axial.y ? 1 : 2;
    const uint u = (axis + 1) % 3, v = (axis + 2) % 3;
    const float2 ab = float2(b[u] - a[u], b[v] - a[v]);
    const float2 ac = float2(c[u] - a[u], c[v] - a[v]);
    const float area = ab.x * ac.y - ab.y * ac.x;
    if (!(abs(area) > 1e-8)) return;
    const float2 edges[3] = {ab, ac - ab, -ac};
    rtrOpaqueAperture.axisPlusOne = axis + 1;
    rtrOpaqueAperture.translation = float3(x.w, y.w, z.w);
    rtrOpaqueAperture.plane = a[axis];
    rtrOpaqueAperture.vertices[0] = float2(a[u], a[v]);
    rtrOpaqueAperture.vertices[1] = float2(b[u], b[v]);
    rtrOpaqueAperture.vertices[2] = float2(c[u], c[v]);
    [unroll] for (uint edge = 0; edge < 3; ++edge) {
        const float2 d = edges[edge];
        rtrOpaqueAperture.inwardNormals[edge] = sign(area) * float2(-d.y, d.x);
    }
}
