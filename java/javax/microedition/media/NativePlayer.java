package javax.microedition.media;

/** Decoded MIDI/PCM player whose listener events share the VM's serial queue. */
public final class NativePlayer implements Player {
    private static final NativePlayer[] players = new NativePlayer[64];
    private byte[] source;
    private final String contentType;
    private int handle;
    private int state = UNREALIZED;
    private int loopCount = 1;
    private PlayerListener[] listeners = new PlayerListener[0];
    private final NativeVolumeControl volume = new NativeVolumeControl();

    static native boolean nExtendedAudio();
    static native boolean nCodecSupported(String mime);
    static native int nLoad(byte[] data, String type);
    private static native boolean nStart(int handle, NativePlayer player);
    private static native boolean nStop(int handle, NativePlayer player);
    static native void nClose(int handle);
    private static native void nClose(int handle, NativePlayer player);
    static native long nSeek(int handle, long time);
    static native long nTime(int handle);
    static native long nDuration(int handle);
    static native int nVolume(int handle, int level);
    static native int nRate(int handle, int rate, RateControlImpl control);
    static native boolean nLoop(int handle, int count);
    static native int nState(int handle);
    static native boolean nTone(int note, int duration, int volume);

    NativePlayer(byte[] data, String type) { source = data; contentType = type; }
    private void checkOpen() {
        if (state == CLOSED) throw new IllegalStateException("player closed");
    }
    private void checkRealized() {
        checkOpen();
        if (state == UNREALIZED) throw new IllegalStateException("player unrealized");
    }
    int rateHandle() { checkRealized(); return handle; }
    private static boolean register(NativePlayer player) {
        synchronized (players) {
            for (int i = 0; i < players.length; i++) {
                if (players[i] == null) { players[i] = player; return true; }
            }
            return false;
        }
    }
    public synchronized void realize() throws MediaException {
        checkOpen();
        if (state != UNREALIZED) return;
        PlayerEvent ticket = PlayerEvent.begin(this, listeners, PlayerListener.DURATION_UPDATED);
        int loaded = 0;
        try {
            loaded = nLoad(source, contentType);
            if (loaded <= 0) throw new MediaException("unsupported or malformed media");
            Long duration = ticket == null ? null : new Long(nDuration(loaded));
            nLoop(loaded, loopCount);
            nVolume(loaded, volume.muted ? 0 : volume.level);
            if (!register(this)) throw new MediaException("too many open players");
            handle = loaded;
            loaded = 0;
            source = null;
            state = REALIZED;
            PlayerEvent.commit(ticket, duration);
        } finally {
            if (loaded > 0) nClose(loaded);
            PlayerEvent.cancelPending(ticket);
        }
    }
    public synchronized void prefetch() throws MediaException {
        realize();
        checkOpen();
        if (state == REALIZED) state = PREFETCHED;
    }
    public synchronized void start() throws MediaException {
        if (state == UNREALIZED) PlayerEvent.nPrepare(listeners.length == 0 ? 1 : 2);
        prefetch();
        if (getState() == STARTED) return;
        if (!nStart(handle, this)) throw new MediaException("cannot start media");
    }
    public synchronized void stop() throws MediaException {
        checkOpen();
        if (state != STARTED) return;
        if (!nStop(handle, this)) throw new MediaException("cannot stop media");
    }
    public synchronized void deallocate() {
        checkOpen();
        if (state == STARTED) nStop(handle, this);
        checkOpen();
        if (state == PREFETCHED) state = REALIZED;
    }
    public synchronized void close() {
        if (state == CLOSED) return;
        nClose(handle, this);
        RateControlImpl.release(this);
        source = null;
        int i = 0;
        while (i < players.length) { if (players[i] == this) players[i] = null; i++; }
        handle = 0;
        listeners = new PlayerListener[0];
    }
    public int getState() {
        if (state == STARTED && nState(handle) == PREFETCHED) return PREFETCHED;
        return state;
    }
    public synchronized void setLoopCount(int count) {
        checkOpen();
        if (getState() == STARTED) throw new IllegalStateException("player started");
        if (count == 0 || count < -1) throw new IllegalArgumentException("loop count");
        loopCount = count;
        if (handle != 0) nLoop(handle, count);
    }
    public synchronized long setMediaTime(long time) throws MediaException {
        checkRealized();
        long result = nSeek(handle, time < 0 ? 0 : time);
        if (result < 0) throw new MediaException("cannot seek media");
        return result;
    }
    public long getMediaTime() { checkOpen(); return handle == 0 ? 0 : nTime(handle); }
    public long getDuration() { checkOpen(); return handle == 0 ? TIME_UNKNOWN : nDuration(handle); }
    public String getContentType() { checkRealized(); return contentType; }
    public Control getControl(String type) {
        checkRealized();
        if (type == null) throw new IllegalArgumentException("null control type");
        if (type.equals("VolumeControl") || type.equals("javax.microedition.media.control.VolumeControl")) return volume;
        if (type.equals("RateControl") || type.equals("javax.microedition.media.control.RateControl")) return RateControlImpl.forPlayer(this);
        return null;
    }
    public Control[] getControls() { checkRealized(); return new Control[] { volume, RateControlImpl.forPlayer(this) }; }
    public synchronized void addPlayerListener(PlayerListener listener) {
        checkOpen();
        if (listener == null) return;
        int i = 0;
        while (i < listeners.length) { if (listeners[i] == listener) return; i++; }
        PlayerEvent.nPrepare(0);
        PlayerListener[] next = new PlayerListener[listeners.length + 1];
        i = 0;
        while (i < listeners.length) { next[i] = listeners[i]; i++; }
        next[i] = listener;
        listeners = next;
    }
    public synchronized void removePlayerListener(PlayerListener listener) {
        checkOpen();
        int i = 0;
        while (i < listeners.length && listeners[i] != listener) i++;
        if (i == listeners.length) return;
        PlayerEvent.nPrepare(0);
        PlayerListener[] next = new PlayerListener[listeners.length - 1];
        int j = 0;
        while (j < next.length) { next[j] = listeners[j < i ? j : j + 1]; j++; }
        listeners = next;
    }
    /** Keep the historical entry point; the VM collects original mixer completions. */
    public static void dispatchEnd(int endedHandle) { PlayerEvent.nPrepare(0); }
    /** VM teardown: release handles and roots without running application callbacks. */
    public static void resetAll() {
        int i = 0;
        while (i < players.length) {
            NativePlayer player = players[i];
            if (player != null) {
                RateControlImpl.release(player);
                if (player.handle != 0) nClose(player.handle);
                player.handle = 0;
                player.source = null;
                player.state = CLOSED;
                player.listeners = new PlayerListener[0];
                players[i] = null;
            }
            i++;
        }
    }
    private final class NativeVolumeControl implements javax.microedition.media.control.VolumeControl {
        private int level = 100;
        private boolean muted;
        public int setLevel(int value) {
            synchronized (NativePlayer.this) {
                checkOpen();
                int next = value < 0 ? 0 : value > 100 ? 100 : value;
                if (level != next) {
                    PlayerEvent ticket = PlayerEvent.begin(NativePlayer.this, listeners, PlayerListener.VOLUME_CHANGED);
                    try {
                        level = next;
                        if (handle != 0) nVolume(handle, muted ? 0 : level);
                        PlayerEvent.commit(ticket, this);
                    } finally { PlayerEvent.cancelPending(ticket); }
                }
                return level;
            }
        }
        public int getLevel() { checkOpen(); return level; }
        public void setMute(boolean value) {
            synchronized (NativePlayer.this) {
                checkOpen();
                if (muted != value) {
                    PlayerEvent ticket = PlayerEvent.begin(NativePlayer.this, listeners, PlayerListener.VOLUME_CHANGED);
                    try {
                        muted = value;
                        if (handle != 0) nVolume(handle, muted ? 0 : level);
                        PlayerEvent.commit(ticket, this);
                    } finally { PlayerEvent.cancelPending(ticket); }
                }
            }
        }
        public boolean isMuted() { checkOpen(); return muted; }
    }
}
