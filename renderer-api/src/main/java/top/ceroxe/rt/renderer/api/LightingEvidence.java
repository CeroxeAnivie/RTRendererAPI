package top.ceroxe.rt.renderer.api;

/** Shared signal semantics, with no additional GPU plane. */
public final class LightingEvidence {
    private LightingEvidence() { }

    /** DIRECT_GAIN alpha in a reconstruction coverage mode, never in opacity mode. */
    public enum Direct {
        UNRESOLVED(0), INTEGRATED(64), CURRENT_ONLY(128), ORDINARY(255);

        private final int code;

        Direct(int code) { this.code=code; }

        public int code() { return code; }
        public float alpha() { return code/255f; }

        /** Presence of base gain only: receiver ownership and support are separate checks. */
        public boolean usable(boolean reusedPacket) {
            return this==ORDINARY || this==INTEGRATED || this==CURRENT_ONLY&&!reusedPacket;
        }

        /** A prerequisite, not proof of valid contours, neighboring support, or reuse. */
        public boolean detailEligible() { return this==ORDINARY; }
        public boolean reusable() { return this==ORDINARY || this==INTEGRATED; }

        /** Round normalized UNORM/half-float alpha to the wire code; reject unknown codes. */
        public static Direct decode(float alpha) {
            if (!(alpha>=0 && alpha<=1)) return UNRESOLVED;
            return switch(Math.round(alpha*255f)) {
                case 64 -> INTEGRATED;
                case 128 -> CURRENT_ONLY;
                case 255 -> ORDINARY;
                default -> UNRESOLVED;
            };
        }
    }

    /** The integer grid is top-down. A pixel centre in edge coordinates is index + 0.5. */
    public static double ndcX(double pixelEdgeX,int width) { return 2*pixelEdgeX/width-1; }
    public static double ndcY(double pixelEdgeY,int height) { return 1-2*pixelEdgeY/height; }
    /** Continuous index coordinates; use floor, not a truncating cast, for the left/top tap. */
    public static double gridX(double ndcX,int width) { return (ndcX*.5+.5)*width-.5; }
    public static double gridY(double ndcY,int height) { return (.5-ndcY*.5)*height-.5; }
}
