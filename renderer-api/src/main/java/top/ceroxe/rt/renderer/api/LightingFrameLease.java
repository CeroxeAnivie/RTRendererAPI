package top.ceroxe.rt.renderer.api;

import java.util.List;
import java.util.Objects;

/**
 * One atomic GPU-only signal packet. Handles are borrowed Win32 D3D12-resource
 * and shared-fence handles: never CloseHandle them. Import them on the same
 * adapter LUID and destroy imported GL/Vulkan objects before closing the renderer.
 * Fence readiness covers every plane. Before reading, enqueue the advertised
 * ready wait; after every read enqueue completionValue on that same fence.
 * Half-float lighting is clamped to [0,65504]; nonfinite extension output becomes
 * neutral gain or zero indirect. NORMAL_DISTANCE uses RGBA32_FLOAT, with world
 * shading normal in xyz and distance along the normalized camera-to-hit ray
 * in w, in world units. Zero distance is invalid. Reconstruct with the same
 * submitted camera and projection, never a current-camera reinterpretation.
 * A shading normal alone does not prove a geometric plane or receiver ownership.
 * Identity is only valid when its w is 1 and is meaningful within this packet.
 * Rows of ordinary planes are top-down, with normalized UV measured from the
 * top-left edge and texel (x,y) centered at ((x+.5)/width,(y+.5)/height).
 * Copying to GL preserves the physical row order. An atlas uses the same row
 * order but must use its own pixel/pointer addressing, not filtered UV reads.
 * Interpret INDIRECT_DIFFUSE using the packet's {@link Frame#diffuseOutput()}.
 * DIRECT_SHADOW_CONTOURS: abs(R)=1.5 denotes outgoing links toward +X (B) and +Y (A).
 * R's sign gives lit (+) or shadow (-), G the projected penumbra radius. Negative
 * integer -k (1..128) brackets a single crossing in [(k-1)/128,k/128] with opposite
 * endpoint signs. Positive values are nine visibility bits at i/8; zero is absent.
 * Only combine signed links and gains from independently verified receiver endpoints.
 * DIRECT_SHADOW_CONTOURS can also carry actual direct gains at display pixel centers on a matching
 * receiver. Point-read the containing cell; never filter packed channels or use them across a
 * depth discontinuity. This layout applies for grid = ceil(exact viewport / 3), top-down Y.
 * For each axis, cell=floor((pixel+0.5)*grid/viewport), first=ceil(cell*viewport/grid-0.5).
 * Index i=3*(pixelY-firstY)+(pixelX-firstX). For R in [2,512), reinterpret the RGBA channels
 * as four half-float bit patterns and subtract (0x4000,0x400,0x400,0x400) respectively.
 * The low nine bits of words 0 and 1 are disjoint pixel masks. Neither bit set selects the
 * cell's DIRECT_GAIN. For mask j=0 or 1, RGB666 is (word[j+2]*16 + (word[j]&gt;&gt;9)), red
 * in the least significant bits; divide each component by 63. For R in [512,8192), subtract
 * (0x6000,0x400,0x400,0x400) instead, concatenate the least significant 12,14,14,14 bits
 * of the four words in little-endian order, and read the six bits at offset 6*i as one
 * neutral gain divided by 63. For R in [8192,32768) subtract (0x7000,0x400,0x400,0x400), then
 * concatenate the low 11,14,14,14 bits in that order. The first 17 bits hold a signed RGB
 * axis as 6,6,5 unsigned components divided by (31,31,15) minus one. The remaining
 * 36 bits hold nine nibbles. Add the axis times (nibble[i]-7)/7 to the cell's DIRECT_GAIN,
 * clamping the result to nonnegative values. For R &gt;= 32768, subtract
 * (0x7800,0x400,0x400,0x400). Let the four words be A,B,C,D. Number the 3x3 taps in
 * row-major order, with 4 at the centre. The second receiver tap is A[0:3], skipping 4.
 * If bit 13 of D is set, bit i of B[5:14] selects the second plane, otherwise the centre.
 * Validate raster depth on that plane. The three rows are A[3:10]+128*B[0:5], C[0:12],
 * and D[0:12]; nibble 15 leaves the regular reconstruction intact, other nibbles give a
 * neutral gain divided by 14. Otherwise bit i of B[1:10] selects its plane rather than the centre plane; validate raster depth
 * against that chosen plane. Gain endpoints are taps A[3:7] and A[7:10]+8*B[0:1].
 * Append B[10:14], C[0:14], D[0:9] from least to most significant: the three bits
 * at offset 3*i divided by seven interpolate their DIRECT_GAIN. Bit ranges here are
 * half-open. These payloads replace direct gain only, not indirect or specular light.
 * DIELECTRIC_RADIANCE is RGBA32_FLOAT regardless of the frame encoding. Its
 * positive alpha is the first dielectric interface's camera-ray distance in
 * world units; RGB is then scene-linear radiance. Negative alpha encodes the
 * negated distance to a straight-ray opaque receiver in the camera medium;
 * RGB is then linear transmittance for that segment, to multiply only the
 * matching receiver's radiance. Zero alpha means no valid result.
 * DIELECTRIC_REFINEMENT, when published, is a row-major RGBA32_FLOAT atlas at the
 * packet extent, keyed by the submitted exact projection's viewport pixels. The
 * first ceil(gridWidth*gridHeight/4) texels store one numeric pointer per grid
 * cell in RGBA order. Zero means no refinement; for a positive pointer subtract one to get
 * the payload index. For each axis, the grid cell containing viewport pixel p
 * is floor((p+0.5)*grid/viewport), and its first pixel is
 * ceil(cell*viewport/grid-0.5). Each payload has ceil(viewportWidth/gridWidth)
 * by ceil(viewportHeight/gridHeight) texels, in row-major order, starting after
 * the pointer table. Valid pixels carry the same RGBA as DIELECTRIC_RADIANCE;
 * skip padding outside the cell. Zero alpha is unresolved. Use the coarse
 * signal when no usable refined sample matches the receiver. A negative pointer
 * counts backwards from the end: a compact disocclusion tile is at absolute
 * texel {@code gridWidth*gridHeight+pointer}.
 * Its first two channels contain numeric little-endian RGB888 endpoints (subtract
 * one from the first; zero means invalid). Channels B and A each store eight
 * consecutive 3-bit row-major selectors, least significant first, using the same
 * padded stride. Interpolate endpoints in [0,1] by selector/7 and decode each
 * channel as v²/(1-v²). Validate the coarse entry depth against its own camera
 * ray before using this tile; all included viewport rays share an entry plane.
 * Consumers without compact support can ignore negative pointers. The adapter may
 * omit this plane without an exact viewport or outside its supersampling budget.
 * DIRECT_GAIN_REFINEMENT is a separate RGBA32_FLOAT atlas using the same positive
 * pointer table and padded pixel addressing (no negative pointers). RGB is direct
 * gain, never compact-encoded. A is camera-ray distance in world units; use RGB
 * only for a positive distance matching the visible receiver at that pixel. Do not
 * filter the atlas or apply the gain a second time. Missing atlas, pointer or hit
 * leaves the ordinary reconstruction in effect. Requires an exact viewport at most
 * four times the grid per axis and strictly larger on at least one axis.
 * When requested with DIRECT_SHADOW_CONTOURS, the atlas can also contain samples for
 * opaque receivers in a shadow missed by the coarse taps. This uses the same bounded
 * atlas and depth matching, without any additional contour payload.
 */
public interface LightingFrameLease extends AutoCloseable {
    enum Format {
        RGBA16_FLOAT(1,8), RGBA32_UINT(2,16), RGBA32_FLOAT(3,16), RGBA8_UNORM(4,4);

        private final int wireCode,bytesPerTexel;
        Format(int wireCode,int bytesPerTexel){this.wireCode=wireCode;this.bytesPerTexel=bytesPerTexel;}
        public int wireCode(){return wireCode;}
        public int bytesPerTexel(){return bytesPerTexel;}
        public static Format fromWireCode(int code){
            return switch(code){
                case 1 -> RGBA16_FLOAT;
                case 2 -> RGBA32_UINT;
                case 3 -> RGBA32_FLOAT;
                case 4 -> RGBA8_UNORM;
                default -> throw new IllegalArgumentException("Unknown lighting plane format "+code);
            };
        }
    }

    static Format formatFor(NativeLightingPlan.Signal signal,NativeLightingPlan.Encoding encoding){
        Objects.requireNonNull(encoding);
        return switch(signal){
            case DIRECT_GAIN,INDIRECT_DIFFUSE -> encoding==NativeLightingPlan.Encoding.HDR_FLOAT16
                    ? Format.RGBA16_FLOAT : Format.RGBA8_UNORM;
            case RECEIVER_IDENTITY -> Format.RGBA32_UINT;
            case NORMAL_DISTANCE,DIELECTRIC_RADIANCE,DIELECTRIC_REFINEMENT,DIRECT_GAIN_REFINEMENT -> Format.RGBA32_FLOAT;
            case DIRECT_SHADOW_CONTOURS,SUN_SHADOW_PENUMBRA,DIRECTIONAL_SPECULAR -> Format.RGBA16_FLOAT;
        };
    }

    record Plane(NativeLightingPlan.Signal signal,Format format,long allocationBytes,long memoryHandle) {
        /** Allocation is a size lower bound, not a row pitch; GPU resources may be padded/tiled. */
        public boolean fits(int width,int height,NativeLightingPlan.Encoding encoding){
            return width>0 && height>0 && signal!=null && format==formatFor(signal,encoding)
                    && memoryHandle!=0 && allocationBytes/format.bytesPerTexel()>=(long)width*height;
        }
    }

    /** generation identifies a slot allocation; sequence/clock identify contents, even within that allocation. */
    record Frame(long generation,long sequence,long sceneRevision,long adapterLuid,int width,int height,
            long fenceHandle,long readyValue,long completionValue,long attributeGeneration,FrameClock clock,List<Plane> planes,
            NativeLightingPlan.Encoding encoding,float maximumGi,NativeLightingPlan.DiffuseOutput diffuseOutput) {
        public Frame {planes=List.copyOf(planes);Objects.requireNonNull(encoding);Objects.requireNonNull(diffuseOutput);
            if(!Float.isFinite(maximumGi)||maximumGi<=0)throw new IllegalArgumentException("Invalid compact GI decode scale");}
        /** Content prerequisites only; hosts must also match their projection, rebase and resource lifetimes. */
        public boolean matchesContent(long expectedScene,long expectedAttributes,int expectedWidth,int expectedHeight){
            return sceneRevision==expectedScene && attributeGeneration==expectedAttributes
                    && width==expectedWidth && height==expectedHeight;
        }

        /** Equality of one publication, including the immutable plane and fence identities. */
        public boolean samePublication(Frame other){return equals(other);}
        public Frame(long generation,long sequence,long sceneRevision,long adapterLuid,int width,int height,
                long fenceHandle,long readyValue,long completionValue,long attributeGeneration,FrameClock clock,List<Plane> planes,
                NativeLightingPlan.Encoding encoding,float maximumGi){
            this(generation,sequence,sceneRevision,adapterLuid,width,height,fenceHandle,readyValue,completionValue,
                attributeGeneration,clock,planes,encoding,maximumGi,NativeLightingPlan.DiffuseOutput.MATERIAL_APPLIED);
        }
        public Frame(long generation,long sequence,long sceneRevision,long adapterLuid,int width,int height,
                long fenceHandle,long readyValue,long completionValue,long attributeGeneration,FrameClock clock,List<Plane> planes){
            this(generation,sequence,sceneRevision,adapterLuid,width,height,fenceHandle,readyValue,completionValue,attributeGeneration,
                clock,planes,NativeLightingPlan.Encoding.HDR_FLOAT16,1);
        }
    }
    Frame frame();
    /**
     * Transfer an active, not-yet-imported lease to another consumer thread.
     * The current owner must call this before publishing the lease to that thread;
     * afterward only the new owner may inspect, import, complete or close it.
     * This changes CPU ownership only and never replaces the required GPU fences.
     */
    void transferTo(Thread nextOwner);
    /** Call after successful resource import, before enqueueing any consumer GPU reads. */
    void markImported();
    /**
     * Acknowledge that the consumer queued its completion signal after all reads.
     * The producer still observes the actual shared fence before reusing the slot.
     */
    void completionSignalEnqueued();
    /** An unimported lease can be abandoned; an imported active lease must first enqueue completion. */
    @Override void close();
}
