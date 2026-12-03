package javax.microedition.lcdui;

/** MIDP 2.0 Spacer (0.2.123 P5): a blank item; it has no label and no commands. */
public class Spacer extends Item {
    private int minWidth, minHeight;

    public Spacer(int minWidth, int minHeight) {
        super(null);
        setMinimumSize(minWidth, minHeight);
    }

    public void setMinimumSize(int minWidth, int minHeight) {
        if (minWidth < 0 || minHeight < 0) throw new IllegalArgumentException();
        this.minWidth = minWidth;
        this.minHeight = minHeight;
        changed();
    }

    public int getMinimumWidth() { return minWidth; }
    public int getMinimumHeight() { return minHeight; }
    public void addCommand(Command command) { throw new IllegalStateException(); }
    public void setDefaultCommand(Command command) { throw new IllegalStateException(); }
    public void setLabel(String value) { throw new IllegalStateException(); }
    public String labelText() { return ""; }
}
