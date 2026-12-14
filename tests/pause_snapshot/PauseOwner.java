import javax.microedition.lcdui.Canvas;
import javax.microedition.lcdui.Alert;
import javax.microedition.lcdui.Display;
import javax.microedition.lcdui.Graphics;
import javax.microedition.media.Manager;
import javax.microedition.media.Player;
import javax.microedition.midlet.MIDlet;
import javax.microedition.midlet.MIDletStateChangeException;

/** Synthetic MIDlet: records what Java actually observes, independently of native flags. */
public final class PauseOwner extends MIDlet {
    private static PauseOwner app;
    private static Player music;
    public static int startMusic() {
        try {
            music = Manager.createPlayer(app.getClass().getResourceAsStream("/sample.wav"), "audio/wav");
            music.setLoopCount(-1);
            music.start();
            return 1;
        } catch (Exception error) {
            return 0;
        }
    }
    static int starts, pauseCalls, paused, shows, hides, held, presses, releases;
    static int callbacksWhilePaused, delivered, failNext;

    protected void startApp() throws MIDletStateChangeException {
        ++starts;
        app = this;
        if (failNext != 0) {
            failNext = 0;
            throw new MIDletStateChangeException("retry requested");
        }
        paused = 0;
        if (starts == 1) Display.getDisplay(this).setCurrent(new Board());
    }

    protected void pauseApp() { ++pauseCalls; paused = 1; }
    protected void destroyApp(boolean force) {}
    public static int requestPause() { paused = 1; app.notifyPaused(); return 1; }
    public static int requestResume() { app.resumeRequest(); return starts; }
    public static int requestRetry() { failNext = 1; return requestResume(); }
    public static int showAlert() {
        Alert notice = new Alert("Automatic return");
        notice.setTimeout(60000);
        Display display = Display.getDisplay(app);
        display.setCurrent(notice, display.getCurrent());
        return 1;
    }
    public static int enqueue() {
        Display.getDisplay(app).callSerially(new Runnable() {
            public void run() { observe(); ++delivered; }
        });
        return delivered;
    }
    static void observe() { if (paused != 0) ++callbacksWhilePaused; }

    static final class Board extends Canvas {
        protected void keyPressed(int code) { observe(); ++presses; held = code; }
        protected void keyReleased(int code) {
            ++releases;
            held = 0;
            if (code == 52) requestPause();
        }
        protected void paint(Graphics g) {
            observe();
            g.setColor(0x245637);
            g.fillRect(0, 0, 10, 10);
        }
        protected void showNotify() { observe(); ++shows; }
        protected void hideNotify() { ++hides; }
    }
}
