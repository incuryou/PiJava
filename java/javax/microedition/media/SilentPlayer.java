package javax.microedition.media;

/**
 * Silent, non-decoding Player used to keep game lifecycle code operational.
 * STARTED means only that this compatibility handle was started: it does not
 * indicate audio rendering. Media time is a stored caller-supplied marker and
 * never advances; duration remains unknown and END_OF_MEDIA is never emitted.
 * VolumeControl stores level and mute state without decoding or rendering audio.
 * Listener callbacks run at the VM's serial event boundary.
 * No source stream is retained, read, or closed by this implementation.
 */
public final class SilentPlayer implements Player {
    private int state = UNREALIZED;
    private long mediaTime;
    private int loopCount = 1;
    private String contentType;
    private PlayerListener[] listeners = new PlayerListener[0];
    private final javax.microedition.media.control.VolumeControl volumeControl = new SilentVolumeControl();

    private final class SilentVolumeControl implements javax.microedition.media.control.VolumeControl {
        private int level = 100;
        private boolean muted;
        public int setLevel(int value) {
            synchronized (SilentPlayer.this) {
                checkOpen();
                int next = value < 0 ? 0 : value > 100 ? 100 : value;
                if (level != next) {
                    PlayerEvent ticket = PlayerEvent.begin(SilentPlayer.this, listeners, PlayerListener.VOLUME_CHANGED);
                    try {
                        level = next;
                        PlayerEvent.commit(ticket, this);
                    } finally { PlayerEvent.cancelPending(ticket); }
                }
                return level;
            }
        }
        public int getLevel() { checkOpen(); return level; }
        public void setMute(boolean value) {
            synchronized (SilentPlayer.this) {
                checkOpen();
                if (muted != value) {
                    PlayerEvent ticket = PlayerEvent.begin(SilentPlayer.this, listeners, PlayerListener.VOLUME_CHANGED);
                    try {
                        muted = value;
                        PlayerEvent.commit(ticket, this);
                    } finally { PlayerEvent.cancelPending(ticket); }
                }
            }
        }
        public boolean isMuted() { checkOpen(); return muted; }
    }

    SilentPlayer(String type) { contentType = type; }
    private void checkOpen() {
        if (state == CLOSED) throw new IllegalStateException("player closed");
    }
    private void checkRealized() {
        checkOpen();
        if (state == UNREALIZED) throw new IllegalStateException("player unrealized");
    }
    public synchronized void realize() {
        checkOpen();
        if (state == UNREALIZED) state = REALIZED;
    }
    public synchronized void prefetch() {
        realize();
        if (state == REALIZED) state = PREFETCHED;
    }
    public synchronized void start() {
        checkOpen();
        if (state == STARTED) return;
        if (listeners.length == 0) PlayerEvent.nPrepare(1);
        Long time = new Long(mediaTime);
        PlayerEvent ticket = PlayerEvent.begin(this, listeners, PlayerListener.STARTED);
        try {
            state = STARTED;
            PlayerEvent.commit(ticket, time);
        } finally { PlayerEvent.cancelPending(ticket); }
    }
    public synchronized void stop() {
        checkOpen();
        if (state != STARTED) return;
        Long time = new Long(mediaTime);
        PlayerEvent ticket = PlayerEvent.begin(this, listeners, PlayerListener.STOPPED);
        try {
            state = PREFETCHED;
            PlayerEvent.commit(ticket, time);
        } finally { PlayerEvent.cancelPending(ticket); }
    }
    public synchronized void deallocate() {
        checkOpen();
        stop();
        if (state == PREFETCHED) state = REALIZED;
    }
    public synchronized void close() {
        if (state == CLOSED) return;
        PlayerListener[] empty = new PlayerListener[0];
        PlayerEvent ticket = PlayerEvent.begin(this, listeners, PlayerListener.CLOSED);
        try {
            state = CLOSED;
            listeners = empty;
            PlayerEvent.commit(ticket, null);
        } finally { PlayerEvent.cancelPending(ticket); }
    }
    public int getState() { return state; }
    public synchronized void setLoopCount(int count) {
        checkOpen();
        if (state == STARTED) throw new IllegalStateException("player started");
        if (count == 0 || count < -1) throw new IllegalArgumentException("loop count");
        // Store for compatibility; no decoder means no actual looping or completion.
        loopCount = count;
    }
    public synchronized long setMediaTime(long now) {
        checkRealized();
        mediaTime = now < 0 ? 0 : now;
        return mediaTime;
    }
    public long getMediaTime() { checkOpen(); return mediaTime; }
    public long getDuration() { checkOpen(); return TIME_UNKNOWN; }
    public String getContentType() { checkRealized(); return contentType; }
    public Control getControl(String type) {
        checkRealized();
        if (type == null) throw new IllegalArgumentException("null control type");
        if (type.equals("VolumeControl") || type.equals("javax.microedition.media.control.VolumeControl"))
            return volumeControl;
        return null;
    }
    public Control[] getControls() { checkRealized(); return new Control[] { volumeControl }; }
    public synchronized void addPlayerListener(PlayerListener listener) {
        checkOpen();
        if (listener == null) return;
        int i = 0;
        while (i < listeners.length) { if (listeners[i] == listener) return; i = i + 1; }
        PlayerListener[] next = new PlayerListener[listeners.length + 1];
        i = 0;
        while (i < listeners.length) { next[i] = listeners[i]; i = i + 1; }
        next[i] = listener;
        listeners = next;
    }
    public synchronized void removePlayerListener(PlayerListener listener) {
        checkOpen();
        int i = 0;
        while (i < listeners.length && listeners[i] != listener) i = i + 1;
        if (i == listeners.length) return;
        PlayerListener[] next = new PlayerListener[listeners.length - 1];
        int j = 0;
        while (j < next.length) { next[j] = listeners[j < i ? j : j + 1]; j = j + 1; }
        listeners = next;
    }
}
