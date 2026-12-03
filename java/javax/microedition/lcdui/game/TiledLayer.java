package javax.microedition.lcdui.game;
import javax.microedition.lcdui.Graphics;
import javax.microedition.lcdui.Image;
public class TiledLayer extends Layer {
    Image image;
    int cols, rows, tileW, tileH, tcols;
    int[] cells;
    int[] anim;
    int animCount;
    public TiledLayer(int columns, int rows, Image img, int tileWidth, int tileHeight) {
        super(0, 0);
        if (columns <= 0 || rows <= 0 || (long)columns * rows > Integer.MAX_VALUE) throw new IllegalArgumentException();
        cols = columns; this.rows = rows;
        setTiles(img,tileWidth,tileHeight);
        cells = new int[columns * rows];
    }
    public int getColumns() { return cols; }
    public int getRows() { return rows; }
    public int getCellWidth() { return tileW; }
    public int getCellHeight() { return tileH; }
    private int cellIndex(int col, int row) {
        if (col < 0 || col >= cols || row < 0 || row >= rows) throw new IndexOutOfBoundsException();
        return row * cols + col;
    }
    private int staticCount() { return tcols * (image.getHeight() / tileH); }
    private void staticIndex(int index) {
        if (index < 0 || index > staticCount()) throw new IndexOutOfBoundsException();
    }
    private void cellTile(int tile) {
        if (tile < -animCount || tile > staticCount()) throw new IndexOutOfBoundsException();
    }
    public void setCell(int col, int row, int tile) { int i=cellIndex(col,row);cellTile(tile);cells[i]=tile; }
    public int getCell(int col, int row) { return cells[cellIndex(col,row)]; }
    public void fillCells(int col, int row, int numCols, int numRows, int tile) {
        if (numCols < 0 || numRows < 0) throw new IllegalArgumentException();
        if (col < 0 || row < 0 || col > cols - numCols || row > rows - numRows) throw new IndexOutOfBoundsException();
        cellTile(tile);
        int r = 0;
        while (r < numRows) {
            int c = 0;
            while (c < numCols) { setCell(col + c,row + r,tile); c = c + 1; }
            r = r + 1;
        }
    }
    public int createAnimatedTile(int staticTile) {
        staticIndex(staticTile);
        if (anim == null) anim = new int[8];
        if (animCount >= anim.length) {
            int[] next = new int[anim.length * 2];
            System.arraycopy(anim, 0, next, 0, anim.length);
            anim = next;
        }
        anim[animCount] = staticTile;
        animCount = animCount + 1;
        return -animCount;
    }
    public void setAnimatedTile(int animatedTile, int staticTile) {
        if (animatedTile >= 0 || animatedTile < -animCount) throw new IndexOutOfBoundsException();
        staticIndex(staticTile);
        int i = -animatedTile - 1;
        anim[i] = staticTile;
    }
    public int getAnimatedTile(int animatedTile) {
        if (animatedTile >= 0 || animatedTile < -animCount) throw new IndexOutOfBoundsException();
        return anim[-animatedTile - 1];
    }
    public void setStaticTileSet(Image img, int tileWidth, int tileHeight) {
        setTiles(img,tileWidth,tileHeight);
    }
    private void setTiles(Image img, int tileWidth, int tileHeight) {
        if (img == null) throw new NullPointerException();
        if (tileWidth <= 0 || tileHeight <= 0 || img.getWidth() % tileWidth != 0 || img.getHeight() % tileHeight != 0 ||
            (long)cols * tileWidth > Integer.MAX_VALUE || (long)rows * tileHeight > Integer.MAX_VALUE) throw new IllegalArgumentException();
        int columns = img.getWidth() / tileWidth;
        int tiles = columns * (img.getHeight() / tileHeight);
        if (image != null && tiles < staticCount()) {
            for (int i = 0; i < cells.length; i++) cells[i] = 0;
            anim = null; animCount = 0;
        }
        image = img; tileW = tileWidth; tileH = tileHeight;
        tcols = columns; w = cols * tileWidth; h = rows * tileHeight;
    }
    public final boolean collidesWith(Sprite other, boolean pixelLevel) { return false; }
    public void paint(Graphics g) {
        if (!visible || image == null) return;
        int row = 0;
        while (row < rows) {
            int col = 0;
            while (col < cols) {
                int tile = cells[row * cols + col];
                if (tile < 0) tile = getAnimatedTile(tile);
                if (tile > 0) {
                    int ti = tile - 1;
                    g.drawRegion(image, (ti % tcols) * tileW, (ti / tcols) * tileH, tileW, tileH, 0, x + col * tileW, y + row * tileH, 0);
                }
                col = col + 1;
            }
            row = row + 1;
        }
    }
}
