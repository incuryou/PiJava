package javax.microedition.lcdui;

import java.util.Date;
import java.util.TimeZone;

/**
 * MIDP 2.0 DateField (0.2.123 P5). Display goes through Item.labelText(); the
 * sealed Form offers DateField only the FIRE hook (Item.activate), so editing is
 * "FIRE adds one to the current segment; a segment that wraps passes the cursor
 * to the next segment" (year, month, day, hour, minute by input mode).
 */
public class DateField extends Item {
    public static final int DATE = 1;
    public static final int TIME = 2;
    public static final int DATE_TIME = 3;
    private static final long DAY = 86400000L;

    private int mode;
    private final TimeZone zone;
    private boolean initialized;
    private long millis;
    private int segment;

    public DateField(String label, int mode) { this(label, mode, null); }

    public DateField(String label, int mode, TimeZone timeZone) {
        super(label);
        checkMode(mode);
        this.mode = mode;
        this.zone = timeZone == null ? TimeZone.getDefault() : timeZone;
    }

    private static void checkMode(int value) {
        if (value != DATE && value != TIME && value != DATE_TIME) throw new IllegalArgumentException();
    }

    private static long floorMod(long a, long b) { long m = a % b; return m < 0 ? m + b : m; }
    private static long floorDiv(long a, long b) { return (a - floorMod(a, b)) / b; }
    private long offset() { return zone.getRawOffset(); }

    private long normalize(long value) {
        long local = value + offset();
        if (mode == TIME) return floorMod(local, DAY) - offset();
        if (mode == DATE) return local - floorMod(local, DAY) - offset();
        return value;
    }

    public Date getDate() { return initialized ? new Date(millis) : null; }

    public void setDate(Date date) {
        if (date == null) initialized = false;
        else { millis = normalize(date.getTime()); initialized = true; }
        changed();
    }

    public int getInputMode() { return mode; }

    public void setInputMode(int value) {
        checkMode(value);
        mode = value;
        if (initialized) millis = normalize(millis);
        segment = 0;
        changed();
    }

    // Civil date from days since 1970-01-01 (proleptic Gregorian).
    private static int[] civil(long days) {
        long z = days + 719468;
        long era = (z >= 0 ? z : z - 146096) / 146097;
        long doe = z - era * 146097;
        long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
        long y = yoe + era * 400;
        long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
        long mp = (5 * doy + 2) / 153;
        long d = doy - (153 * mp + 2) / 5 + 1;
        long m = mp < 10 ? mp + 3 : mp - 9;
        return new int[] { (int)(m <= 2 ? y + 1 : y), (int)m, (int)d };
    }

    private static long daysFromCivil(long y, long m, long d) {
        y -= m <= 2 ? 1 : 0;
        long era = (y >= 0 ? y : y - 399) / 400;
        long yoe = y - era * 400;
        long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
        long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        return era * 146097 + doe - 719468;
    }

    private static int monthDays(int y, int m) {
        if (m == 2) return (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0)) ? 29 : 28;
        return (m == 4 || m == 6 || m == 9 || m == 11) ? 30 : 31;
    }

    private static String two(int v) { return v < 10 ? "0" + v : String.valueOf(v); }

    private int firstSegment() { return mode == TIME ? 3 : 0; }
    private int lastSegment() { return mode == DATE ? 2 : 4; }

    String valueText() {
        if (!initialized) return mode == TIME ? "--:--" : mode == DATE ? "----------" : "---------- --:--";
        long local = millis + offset();
        int[] ymd = civil(floorDiv(local, DAY));
        long ms = floorMod(local, DAY);
        String date = ymd[0] + "-" + two(ymd[1]) + "-" + two(ymd[2]);
        String time = two((int)(ms / 3600000L)) + ":" + two((int)(ms / 60000L % 60));
        return mode == DATE ? date : mode == TIME ? time : date + " " + time;
    }

    public String labelText() {
        String a = label == null ? "" : label;
        return a + (a.length() > 0 ? " " : "") + valueText();
    }

    boolean activate() {
        if (super.activate()) return true;
        if (!initialized) {
            millis = normalize(System.currentTimeMillis());
            initialized = true;
            segment = firstSegment();
        } else {
            if (segment < firstSegment() || segment > lastSegment()) segment = firstSegment();
            long local = millis + offset();
            int[] ymd = civil(floorDiv(local, DAY));
            long ms = floorMod(local, DAY);
            int y = ymd[0], m = ymd[1], d = ymd[2];
            int hour = (int)(ms / 3600000L), minute = (int)(ms / 60000L % 60);
            long rest = ms % 60000L;
            boolean wrapped = false;
            switch (segment) {
                case 0: y = y >= 2099 ? 1970 : y + 1; wrapped = y == 1970; break;
                case 1: m = m == 12 ? 1 : m + 1; wrapped = m == 1; break;
                case 2: d = d >= monthDays(y, m) ? 1 : d + 1; wrapped = d == 1; break;
                case 3: hour = hour == 23 ? 0 : hour + 1; wrapped = hour == 0; break;
                default: minute = minute == 59 ? 0 : minute + 1; wrapped = minute == 0; break;
            }
            if (d > monthDays(y, m)) d = monthDays(y, m);
            long days = mode == TIME ? 0 : daysFromCivil(y, m, d);
            millis = days * DAY + hour * 3600000L + minute * 60000L + rest - offset();
            millis = normalize(millis);
            if (wrapped) segment = segment >= lastSegment() ? firstSegment() : segment + 1;
        }
        changed();
        if (owner instanceof Form) ((Form)owner).itemChanged(this);
        return true;
    }
}
