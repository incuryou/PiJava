package javax.microedition.media;

/** A reserved FIFO position and immutable listener snapshot for one transition. */
final class PlayerEvent implements Runnable {
    private final Player player;
    private final PlayerListener[] listeners;
    private final String event;
    private Object data;
    private boolean ready;

    private PlayerEvent(Player player, PlayerListener[] listeners, String event) {
        this.player = player;
        this.listeners = listeners;
        this.event = event;
    }

    static native void nPrepare(int count);
    private static native void nReserve(PlayerEvent event);
    private static native void nCancel(PlayerEvent event);

    static PlayerEvent begin(Player player, PlayerListener[] listeners, String event) {
        if (listeners.length == 0) return null;
        PlayerEvent ticket = new PlayerEvent(player, listeners, event);
        nReserve(ticket);
        return ticket;
    }
    static void commit(PlayerEvent ticket, Object data) {
        if (ticket != null) {
            ticket.data = data;
            ticket.ready = true;
        }
    }
    static void cancelPending(PlayerEvent ticket) {
        if (ticket != null && !ticket.ready) nCancel(ticket);
    }
    public void run() {
        for (int i = 0; i < listeners.length; ++i) {
            try { listeners[i].playerUpdate(player, event, data); }
            catch (RuntimeException ignored) { }
        }
    }
}
