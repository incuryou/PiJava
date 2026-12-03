import javax.microedition.lcdui.Canvas;
import javax.microedition.lcdui.Graphics;

// Both branches deliver an action. The shared timestamp remains the game's ordinary Java value.
public final class NativeGestureTimestampFixture extends Canvas {
    private int lastKey;
    private boolean down;
    private long stamp;
    private int selection;
    private void shortAction(int k) { selection=1;repaint(); }
    private void longAction(int k) { selection=2;repaint(); }
    private void doubleAction(int k) { selection=3;repaint(); }
    protected void paint(Graphics g) {
        if(selection==1)g.fillRect(1,1,8,8);
        if(selection==2)g.drawRect(2,2,8,8);
        if(selection==3)g.drawLine(3,3,8,8);
    }
    protected void keyPressed(int k) {
        if (down) return;
        if (lastKey == k && stamp != 0 && System.currentTimeMillis() - stamp <= 300L) doubleAction(k);
        lastKey = k;
        stamp = System.currentTimeMillis();
        down = true;
    }
    protected void keyReleased(int k) {
        if (!down || lastKey != k) return;
        if (System.currentTimeMillis() - stamp >= 400L) longAction(k);
        else shortAction(k);
        down = false;
    }
}

final class NativeGestureDebounceFixture extends Canvas {
    private int lastKey;
    private boolean down;
    private long stamp;
    int accepted;
    protected void paint(Graphics g) {}
    protected void keyPressed(int k) {
        if (down) return;
        if (lastKey == k && stamp != 0 && System.currentTimeMillis() - stamp <= 300L) return;
        accepted++;
        lastKey=k;
        stamp=System.currentTimeMillis();
        down=true;
    }
    protected void keyReleased(int k) {
        if (!down || lastKey!=k) return;
        down=false;
    }
}
final class NativeGestureStatsFixture extends Canvas {
    private int lastKey;
    private boolean down;
    private long stamp;
    long lastDuration;
    protected void paint(Graphics g) {}
    protected void keyPressed(int k) {
        if (down) return;
        lastKey=k;
        stamp=System.currentTimeMillis();
        down=true;
    }
    protected void keyReleased(int k) {
        if (!down || lastKey!=k) return;
        lastDuration=System.currentTimeMillis()-stamp;
        down=false;
    }
}
final class NativeGestureCounterStatsFixture extends Canvas {
    private int lastKey;
    private boolean down;
    private long stamp;
    private int selection;
    private void shortAction(int k) { selection++; }
    private void longAction(int k) { selection++; }
    private void doubleAction(int k) { selection++; }
    protected void paint(Graphics g) {}
    protected void keyPressed(int k) {
        if (down) return;
        if (lastKey == k && stamp != 0 && System.currentTimeMillis() - stamp <= 300L) doubleAction(k);
        lastKey = k;
        stamp = System.currentTimeMillis();
        down = true;
    }
    protected void keyReleased(int k) {
        if (!down || lastKey != k) return;
        if (System.currentTimeMillis() - stamp >= 400L) longAction(k);
        else shortAction(k);
        down = false;
    }
}
