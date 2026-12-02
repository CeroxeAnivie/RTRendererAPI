package top.ceroxe.rt.renderer.api;

import java.nio.FloatBuffer;
import java.util.Arrays;
import java.util.Objects;

/**
 * Immutable row-major 3x4 affine transform used by persistent scene instances.
 */
public final class AffineTransform {
    private static final int ELEMENTS = 12;
    private static final AffineTransform IDENTITY = new AffineTransform(
            1.0F, 0.0F, 0.0F, 0.0F,
            0.0F, 1.0F, 0.0F, 0.0F,
            0.0F, 0.0F, 1.0F, 0.0F
    );

    private final float m00, m01, m02, m03;
    private final float m10, m11, m12, m13;
    private final float m20, m21, m22, m23;

    /**
     * Creates an immutable transform by defensively copying its row-major elements.
     *
     * @param elements exactly twelve finite elements forming an invertible 3x4 matrix
     * @throws IllegalArgumentException if the array shape, values, or determinant is invalid
     */
    public AffineTransform(float[] elements) {
        this(checkLength(elements)[0], elements[1], elements[2], elements[3],
                elements[4], elements[5], elements[6], elements[7],
                elements[8], elements[9], elements[10], elements[11]);
    }

    private static float[] checkLength(float[] elements) {
        if (elements == null || elements.length != ELEMENTS) {
            throw new IllegalArgumentException("affine transform requires exactly 12 elements");
        }
        return elements;
    }

    /**
     * Creates a transform from three row-major rows, including translation in the last column.
     * The matrix must be finite and invertible.
     *
     * @throws IllegalArgumentException if any value or the determinant is invalid
     */
    public AffineTransform(float m00, float m01, float m02, float m03,
                           float m10, float m11, float m12, float m13,
                           float m20, float m21, float m22, float m23) {
        if (!(Float.isFinite(m00) && Float.isFinite(m01) && Float.isFinite(m02) && Float.isFinite(m03)
                && Float.isFinite(m10) && Float.isFinite(m11) && Float.isFinite(m12) && Float.isFinite(m13)
                && Float.isFinite(m20) && Float.isFinite(m21) && Float.isFinite(m22) && Float.isFinite(m23))) {
            throw new IllegalArgumentException("affine transform elements must be finite");
        }
        float determinant = m00 * (m11 * m22 - m12 * m21)
                - m01 * (m10 * m22 - m12 * m20)
                + m02 * (m10 * m21 - m11 * m20);
        if (!Float.isFinite(determinant) || Math.abs(determinant) < 1.0E-8F) {
            throw new IllegalArgumentException("affine transform must be invertible");
        }
        this.m00 = m00; this.m01 = m01; this.m02 = m02; this.m03 = m03;
        this.m10 = m10; this.m11 = m11; this.m12 = m12; this.m13 = m13;
        this.m20 = m20; this.m21 = m21; this.m22 = m22; this.m23 = m23;
    }

    /**
     * Returns the shared identity transform.
     *
     * @return immutable identity transform
     */
    public static AffineTransform identity() {
        return IDENTITY;
    }

    /**
     * Returns a new read-only buffer containing the immutable elements.
     *
     * @return read-only row-major element buffer positioned at zero
     */
    public FloatBuffer elements() {
        return FloatBuffer.wrap(toArray()).asReadOnlyBuffer();
    }

    /**
     * Copies the twelve row-major elements into caller-owned storage.
     *
     * @param destination array that receives the matrix
     * @param offset index where the first element is written
     * @throws IndexOutOfBoundsException if the complete matrix does not fit
     */
    public void copyTo(float[] destination, int offset) {
        Objects.checkFromIndexSize(offset, ELEMENTS, destination.length);
        destination[offset] = m00; destination[offset + 1] = m01;
        destination[offset + 2] = m02; destination[offset + 3] = m03;
        destination[offset + 4] = m10; destination[offset + 5] = m11;
        destination[offset + 6] = m12; destination[offset + 7] = m13;
        destination[offset + 8] = m20; destination[offset + 9] = m21;
        destination[offset + 10] = m22; destination[offset + 11] = m23;
    }

    private float[] toArray() {
        return new float[]{m00, m01, m02, m03, m10, m11, m12, m13, m20, m21, m22, m23};
    }

    /**
     * Returns one row-major matrix element.
     *
     * @param index element index in {@code [0, 11]}
     * @return matrix element at {@code index}
     * @throws ArrayIndexOutOfBoundsException if {@code index} is outside the matrix
     */
    public float element(int index) {
        return switch (index) {
            case 0 -> m00; case 1 -> m01; case 2 -> m02; case 3 -> m03;
            case 4 -> m10; case 5 -> m11; case 6 -> m12; case 7 -> m13;
            case 8 -> m20; case 9 -> m21; case 10 -> m22; case 11 -> m23;
            default -> throw new ArrayIndexOutOfBoundsException(index);
        };
    }

    @Override
    public boolean equals(Object other) {
        return this == other || other instanceof AffineTransform transform
                && same(m00, transform.m00) && same(m01, transform.m01)
                && same(m02, transform.m02) && same(m03, transform.m03)
                && same(m10, transform.m10) && same(m11, transform.m11)
                && same(m12, transform.m12) && same(m13, transform.m13)
                && same(m20, transform.m20) && same(m21, transform.m21)
                && same(m22, transform.m22) && same(m23, transform.m23);
    }

    private static boolean same(float a, float b) {
        return Float.floatToRawIntBits(a) == Float.floatToRawIntBits(b);
    }

    @Override
    public int hashCode() {
        int hash = 1;
        for (int i = 0; i < ELEMENTS; i++) {
            hash = 31 * hash + Float.floatToRawIntBits(element(i));
        }
        return hash;
    }

    @Override
    public String toString() {
        return "AffineTransform" + Arrays.toString(toArray());
    }
}
