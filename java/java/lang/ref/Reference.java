package java.lang.ref;

/** CLDC 1.1 Reference (0.2.123 P5). The referent is held strongly until clear(). */
public abstract class Reference {
    private Object referent;
    Reference(Object referent) { this.referent = referent; }
    public Object get() { return referent; }
    public void clear() { referent = null; }
}
