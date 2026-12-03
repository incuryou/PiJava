package javax.microedition.lcdui.game;
import javax.microedition.lcdui.Graphics;
public class LayerManager {
    Layer[] layers;
    int count;
    int viewX, viewY, viewW, viewH;
    public LayerManager() {
        layers = new Layer[16]; count = 0; viewW = Integer.MAX_VALUE; viewH = Integer.MAX_VALUE;
    }
    public void append(Layer layer) { place(layer,count,true); }
    public void insert(Layer layer, int index) { place(layer,index,false); }
    private void place(Layer layer, int index, boolean atEnd) {
        if (layer == null) throw new NullPointerException();
        if (index < 0 || index > count) throw new IndexOutOfBoundsException();
        int copies = 0;
        for (int i = 0; i < count; i++) if (layers[i] == layer) copies++;
        if (!atEnd && index > count - copies) throw new IndexOutOfBoundsException();
        if (copies != 0) detach(layer);
        if (atEnd) index = count;
        if (count + 1 > layers.length) {
            Layer[] next = new Layer[layers.length * 2];
            System.arraycopy(layers, 0, next, 0, count);
            layers = next;
        }
        int i = count;
        while (i > index) { layers[i] = layers[i - 1]; i = i - 1; }
        layers[index] = layer;
        count = count + 1;
    }
    public void remove(Layer layer) {
        if (layer == null) throw new NullPointerException();
        detach(layer);
    }
    private void detach(Layer layer) {
        // Older snapshots can contain the same layer more than once.
        int write = 0;
        for (int i = 0; i < count; i++) if (layers[i] != layer) {
            if (write != i) layers[write] = layers[i];
            write++;
        }
        for (int i = write; i < count; i++) layers[i] = null;
        count = write;
    }
    public Layer getLayerAt(int index) {
        if (index < 0 || index >= count) throw new IndexOutOfBoundsException();
        return layers[index];
    }
    public int getSize() { return count; }
    public void setViewWindow(int x, int y, int width, int height) {
        if (width < 0 || height < 0) throw new IllegalArgumentException();
        viewX = x; viewY = y; viewW = width; viewH = height;
    }
    public void paint(Graphics g, int x, int y) {
        int cx = g.getClipX(), cy = g.getClipY(), cw = g.getClipWidth(), ch = g.getClipHeight();
        int tx = g.getTranslateX(), ty = g.getTranslateY();
        g.clipRect(x, y, viewW, viewH);
        g.translate(x - viewX, y - viewY);
        try {
            if (g.getClipWidth() == 0 || g.getClipHeight() == 0) return;
            long right = (long)viewX + viewW, bottom = (long)viewY + viewH;
            for (int i = count - 1; i >= 0; i--) {
                Layer layer = layers[i];
                if (layer.visible && layer.x < right && layer.y < bottom &&
                    (long)layer.x + layer.w > viewX && (long)layer.y + layer.h > viewY) layer.paint(g);
            }
        } finally {
            g.translate(tx - g.getTranslateX(), ty - g.getTranslateY());
            g.setClip(cx, cy, cw, ch);
        }
    }
}
