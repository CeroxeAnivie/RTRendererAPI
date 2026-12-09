#ifndef RTR_APERTURE_GRID_H
#define RTR_APERTURE_GRID_H
// In direct-light pixels, not display pixels. Shared by allocation and dispatch.
#define RTR_APERTURE_STEP 8
// Each bucket stores one identified emitter. A collision removes a reuse
// opportunity; a consumer never substitutes one emitter for another.
#define RTR_APERTURE_LIGHT_BUCKETS 4
#define RTR_APERTURE_METADATA_LAYERS 6
#endif
