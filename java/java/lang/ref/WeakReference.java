package java.lang.ref;

/**
 * CLDC 1.1 WeakReference (0.2.123 P5). Implemented as a strong reference: the
 * specification allows get() to keep returning the referent; clear() drops it.
 */
public class WeakReference extends Reference {
    public WeakReference(Object referent) { super(referent); }
}
