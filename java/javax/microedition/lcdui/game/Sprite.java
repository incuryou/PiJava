package javax.microedition.lcdui.game;
import javax.microedition.lcdui.Graphics;
import javax.microedition.lcdui.Image;
public class Sprite extends Layer {
    public static final int TRANS_NONE = 0;
    public static final int TRANS_MIRROR_ROT180 = 1;
    public static final int TRANS_MIRROR = 2;
    public static final int TRANS_ROT180 = 3;
    public static final int TRANS_MIRROR_ROT270 = 4;
    public static final int TRANS_ROT90 = 5;
    public static final int TRANS_ROT270 = 6;
    public static final int TRANS_MIRROR_ROT90 = 7;
    Image image;
    int frameWidth, frameHeight, frame, transform, cols;
    int refX, refY;
    int[] sequence;
    int seqIndex;
    private int collisionX, collisionY, collisionWidth, collisionHeight;
    public Sprite(Image img) { this(img, img.getWidth(), img.getHeight()); }
    public Sprite(Image img, int fw, int fh) {
        super(fw, fh);
        validateFrames(img, fw, fh);
        image = img; frameWidth = fw; frameHeight = fh; frame = 0; transform = 0;
        collisionWidth = fw; collisionHeight = fh;
        cols = img.getWidth() / fw;
    }
    public Sprite(Sprite other) {
        this(other.image, other.frameWidth, other.frameHeight);
        frame = other.frame; transform = other.transform; setPosition(other.getX(), other.getY());
        refX = other.refX; refY = other.refY; visible = other.visible;
        w = other.w; h = other.h; seqIndex = other.seqIndex;
        if (other.sequence != null) {
            sequence = new int[other.sequence.length];
            for (int i = 0; i < sequence.length; i++) sequence[i] = other.sequence[i];
        }
        collisionX = other.collisionX; collisionY = other.collisionY;
        collisionWidth = other.collisionWidth; collisionHeight = other.collisionHeight;
    }
    public void setImage(Image img, int fw, int fh) {
        validateFrames(img, fw, fh);
        int referenceX = x + transformedReferenceX();
        int referenceY = y + transformedReferenceY();
        int oldCount = getRawFrameCount();
        int newCols = img.getWidth() / fw;
        int newCount = newCols * (img.getHeight() / fh);
        if (fw != frameWidth || fh != frameHeight) {
            collisionX = 0; collisionY = 0; collisionWidth = fw; collisionHeight = fh;
        }
        image = img; frameWidth = fw; frameHeight = fh;
        cols = newCols;
        w = transform >= TRANS_MIRROR_ROT270 && transform <= TRANS_MIRROR_ROT90 ? fh : fw;
        h = transform >= TRANS_MIRROR_ROT270 && transform <= TRANS_MIRROR_ROT90 ? fw : fh;
        x = referenceX - transformedReferenceX();
        y = referenceY - transformedReferenceY();
        if (newCount < oldCount) {
            sequence = null; seqIndex = 0; frame = 0;
        }
    }
    private static void validateFrames(Image img, int fw, int fh) {
        if (img == null) throw new NullPointerException();
        if (fw < 1 || fh < 1 || img.getWidth() % fw != 0 || img.getHeight() % fh != 0)
            throw new IllegalArgumentException();
    }
    private void selectFrame(int f) {
        seqIndex = f;
        frame = sequence == null ? f : sequence[f];
    }
    public void setFrame(int f) {
        if (f < 0 || f >= getFrameSequenceLength()) throw new IndexOutOfBoundsException();
        selectFrame(f);
    }
    public int getFrame() { return sequence == null ? frame : seqIndex; }
    public int getRawFrameCount() {
        int rows = image.getHeight() / frameHeight; if (rows < 1) rows = 1;
        return cols * rows;
    }
    public void setFrameSequence(int[] seq) {
        int[] copy = null;
        if (seq != null) {
            if (seq.length == 0) throw new IllegalArgumentException();
            int count = getRawFrameCount();
            copy = new int[seq.length];
            for (int i = 0; i < seq.length; i++) {
                if (seq[i] < 0 || seq[i] >= count) throw new ArrayIndexOutOfBoundsException();
                copy[i] = seq[i];
            }
        }
        sequence = copy;
        selectFrame(0);
    }
    public int getFrameSequenceLength() { return sequence == null ? getRawFrameCount() : sequence.length; }
    public void nextFrame() {
        int f = (sequence == null ? frame : seqIndex) + 1;
        if (f >= getFrameSequenceLength()) f = 0;
        selectFrame(f);
    }
    public void prevFrame() {
        int f = (sequence == null ? frame : seqIndex) - 1;
        if (f < 0) f = getFrameSequenceLength() - 1;
        selectFrame(f);
    }
    public void setTransform(int t) {
        if (t < TRANS_NONE || t > TRANS_MIRROR_ROT90) throw new IllegalArgumentException();
        int referenceX = x + transformedReferenceX();
        int referenceY = y + transformedReferenceY();
        transform = t;
        w = t >= TRANS_MIRROR_ROT270 ? frameHeight : frameWidth;
        h = t >= TRANS_MIRROR_ROT270 ? frameWidth : frameHeight;
        x = referenceX - transformedReferenceX();
        y = referenceY - transformedReferenceY();
    }
    public void defineReferencePixel(int x, int y) { refX = x; refY = y; }
    public void setRefPixelPosition(int x, int y) { setPosition(x - transformedReferenceX(), y - transformedReferenceY()); }
    public int getRefPixelX() { return getX() + transformedReferenceX(); }
    public int getRefPixelY() { return getY() + transformedReferenceY(); }
    private int transformedReferenceX() {
        switch (transform) {
            case TRANS_MIRROR: case TRANS_ROT180: return frameWidth - 1 - refX;
            case TRANS_MIRROR_ROT270: case TRANS_ROT270: return refY;
            case TRANS_ROT90: case TRANS_MIRROR_ROT90: return frameHeight - 1 - refY;
            default: return refX;
        }
    }
    private int transformedReferenceY() {
        switch (transform) {
            case TRANS_MIRROR_ROT180: case TRANS_ROT180: return frameHeight - 1 - refY;
            case TRANS_MIRROR_ROT270: case TRANS_ROT90: return refX;
            case TRANS_ROT270: case TRANS_MIRROR_ROT90: return frameWidth - 1 - refX;
            default: return refY;
        }
    }
    public void defineCollisionRectangle(int x, int y, int width, int height) {
        if (width < 0 || height < 0) throw new IllegalArgumentException();
        collisionX = x; collisionY = y; collisionWidth = width; collisionHeight = height;
    }
    public final boolean collidesWith(Sprite other, boolean pixelLevel) {
        if (other == null) throw new NullPointerException();
        if (!isVisible() || !other.isVisible() || collisionWidth <= 0 || collisionHeight <= 0
                || other.collisionWidth <= 0 || other.collisionHeight <= 0) return false;
        long left = Math.max(collisionLeft(), other.collisionLeft());
        long top = Math.max(collisionTop(), other.collisionTop());
        long right = Math.min(collisionLeft() + collisionWide(), other.collisionLeft() + other.collisionWide());
        long bottom = Math.min(collisionTop() + collisionHigh(), other.collisionTop() + other.collisionHigh());
        if (left >= right || top >= bottom) return false;
        if (!pixelLevel) return true;
        left = Math.max(left, Math.max((long) x, (long) other.x));
        top = Math.max(top, Math.max((long) y, (long) other.y));
        right = Math.min(right, Math.min((long) x + frameWide(), (long) other.x + other.frameWide()));
        bottom = Math.min(bottom, Math.min((long) y + frameHigh(), (long) other.y + other.frameHigh()));
        if (left >= right || top >= bottom) return false;
        int count = (int) (right - left);
        int[] first = new int[count], second = new int[count];
        for (long row = top; row < bottom; row++) {
            pixelRow(left, row, count, first);
            other.pixelRow(left, row, count, second);
            if (opaqueOverlap(first, second, count)) return true;
        }
        return false;
    }
    public final boolean collidesWith(TiledLayer other, boolean pixelLevel) {
        if (other == null) throw new NullPointerException();
        if (!visible || !other.visible || collisionWidth <= 0 || collisionHeight <= 0) return false;
        long left = Math.max(collisionLeft(), (long) other.x);
        long top = Math.max(collisionTop(), (long) other.y);
        long right = Math.min(collisionLeft() + collisionWide(), (long) other.x + (long) other.cols * other.tileW);
        long bottom = Math.min(collisionTop() + collisionHigh(), (long) other.y + (long) other.rows * other.tileH);
        if (pixelLevel) {
            left = Math.max(left, (long) x); top = Math.max(top, (long) y);
            right = Math.min(right, (long) x + frameWide()); bottom = Math.min(bottom, (long) y + frameHigh());
        }
        if (left >= right || top >= bottom) return false;
        int firstCol = (int) ((left - other.x) / other.tileW);
        int lastCol = (int) ((right - 1 - other.x) / other.tileW);
        int firstRow = (int) ((top - other.y) / other.tileH);
        int lastRow = (int) ((bottom - 1 - other.y) / other.tileH);
        int[] first = null, second = null;
        for (int row = firstRow; row <= lastRow; row++) {
            for (int col = firstCol; col <= lastCol; col++) {
                int tile = other.cells[row * other.cols + col];
                if (tile < 0) tile = other.getAnimatedTile(tile);
                if (tile == 0) continue;
                if (!pixelLevel) return true;
                long cellX = (long) other.x + (long) col * other.tileW;
                long cellY = (long) other.y + (long) row * other.tileH;
                long startX = Math.max(left, cellX), endX = Math.min(right, cellX + other.tileW);
                long startY = Math.max(top, cellY), endY = Math.min(bottom, cellY + other.tileH);
                int count = (int) (endX - startX);
                if (first == null) {
                    int size = (int) Math.min(right - left, (long) other.tileW);
                    first = new int[size]; second = new int[size];
                }
                int imageX = ((tile - 1) % other.tcols) * other.tileW + (int) (startX - cellX);
                int imageY = ((tile - 1) / other.tcols) * other.tileH;
                for (long line = startY; line < endY; line++) {
                    pixelRow(startX, line, count, first);
                    other.image.getRGB(second, 0, count, imageX, imageY + (int) (line - cellY), count, 1);
                    if (opaqueOverlap(first, second, count)) return true;
                }
            }
        }
        return false;
    }
    public final boolean collidesWith(Image img, int ix, int iy, boolean pixelLevel) {
        if (img == null) throw new NullPointerException();
        if (!visible || collisionWidth <= 0 || collisionHeight <= 0) return false;
        long left = Math.max(collisionLeft(), (long) ix), top = Math.max(collisionTop(), (long) iy);
        long right = Math.min(collisionLeft() + collisionWide(), (long) ix + img.getWidth());
        long bottom = Math.min(collisionTop() + collisionHigh(), (long) iy + img.getHeight());
        if (left >= right || top >= bottom) return false;
        if (!pixelLevel) return true;
        left = Math.max(left, (long) x); top = Math.max(top, (long) y);
        right = Math.min(right, (long) x + frameWide()); bottom = Math.min(bottom, (long) y + frameHigh());
        if (left >= right || top >= bottom) return false;
        int count = (int) (right - left);
        int[] first = new int[count], second = new int[count];
        for (long row = top; row < bottom; row++) {
            pixelRow(left, row, count, first);
            img.getRGB(second, 0, count, (int) (left - ix), (int) (row - iy), count, 1);
            if (opaqueOverlap(first, second, count)) return true;
        }
        return false;
    }
    // Older snapshots can carry unrotated Layer dimensions. Pixel geometry
    // follows the saved frame/transform, preserving the saved x/y position.
    private int frameWide() { return transform >= TRANS_MIRROR_ROT270 ? frameHeight : frameWidth; }
    private int frameHigh() { return transform >= TRANS_MIRROR_ROT270 ? frameWidth : frameHeight; }
    private long collisionLeft() {
        long offset;
        switch (transform) {
            case TRANS_MIRROR: case TRANS_ROT180: offset = (long) frameWidth - collisionX - collisionWidth; break;
            case TRANS_MIRROR_ROT270: case TRANS_ROT270: offset = collisionY; break;
            case TRANS_ROT90: case TRANS_MIRROR_ROT90: offset = (long) frameHeight - collisionY - collisionHeight; break;
            default: offset = collisionX;
        }
        return (long) x + offset;
    }
    private long collisionTop() {
        long offset;
        switch (transform) {
            case TRANS_MIRROR_ROT180: case TRANS_ROT180: offset = (long) frameHeight - collisionY - collisionHeight; break;
            case TRANS_MIRROR_ROT270: case TRANS_ROT90: offset = collisionX; break;
            case TRANS_ROT270: case TRANS_MIRROR_ROT90: offset = (long) frameWidth - collisionX - collisionWidth; break;
            default: offset = collisionY;
        }
        return (long) y + offset;
    }
    private int collisionWide() { return transform >= TRANS_MIRROR_ROT270 ? collisionHeight : collisionWidth; }
    private int collisionHigh() { return transform >= TRANS_MIRROR_ROT270 ? collisionWidth : collisionHeight; }
    private static boolean opaqueOverlap(int[] first, int[] second, int count) {
        for (int i = 0; i < count; i++) if ((first[i] >>> 24) == 255 && (second[i] >>> 24) == 255) return true;
        return false;
    }
    // A transformed horizontal row is a source row or column, possibly
    // reversed. Scratch storage is bounded by the overlap width, not image area.
    private void pixelRow(long worldX, long worldY, int count, int[] output) {
        int dx = (int) (worldX - x), dy = (int) (worldY - y), sx, sy;
        boolean vertical = transform >= TRANS_MIRROR_ROT270, reverse = false;
        switch (transform) {
            case TRANS_MIRROR_ROT180: sx = dx; sy = frameHeight - 1 - dy; break;
            case TRANS_MIRROR: sx = frameWidth - dx - count; sy = dy; reverse = true; break;
            case TRANS_ROT180: sx = frameWidth - dx - count; sy = frameHeight - 1 - dy; reverse = true; break;
            case TRANS_MIRROR_ROT270: sx = dy; sy = dx; break;
            case TRANS_ROT90: sx = dy; sy = frameHeight - dx - count; reverse = true; break;
            case TRANS_ROT270: sx = frameWidth - 1 - dy; sy = dx; break;
            case TRANS_MIRROR_ROT90: sx = frameWidth - 1 - dy; sy = frameHeight - dx - count; reverse = true; break;
            default: sx = dx; sy = dy;
        }
        sx += (frame % cols) * frameWidth; sy += (frame / cols) * frameHeight;
        image.getRGB(output, 0, vertical ? 1 : count, sx, sy, vertical ? 1 : count, vertical ? count : 1);
        if (reverse) for (int i = 0, j = count - 1; i < j; i++, j--) {
            int value = output[i]; output[i] = output[j]; output[j] = value;
        }
    }
    public void paint(Graphics g) {
        if (!visible || image == null) return;
        int f = frame;
        int sx = (f % cols) * frameWidth;
        int sy = (f / cols) * frameHeight;
        g.drawRegion(image, sx, sy, frameWidth, frameHeight, transform, x, y, 0);
    }
}
