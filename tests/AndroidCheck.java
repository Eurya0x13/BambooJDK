import java.net.NetworkInterface;
import java.nio.file.FileStore;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.LinkedList;
import java.util.List;
import java.util.Locale;
import java.util.TimeZone;

public class AndroidCheck {
    private static native long monotonicNanos();
    private static native boolean hasHeapTag();

    private static void check(boolean ok, String message) {
        if (!ok) throw new AssertionError(message);
    }

    private static int countElements(List<?>[] lists) {
        int total = 0;
        for (int i = 0; i < 60_000; i++) total += lists[i % lists.length].size();
        return total;
    }

    private static void checkCompiledDispatch() {
        List<?> one = Collections.singletonList("a");
        List<?> two = new ArrayList<>(Arrays.asList("a", "b"));
        List<?> three = new LinkedList<>(Arrays.asList("a", "b", "c"));
        List<?>[] receivers = {one, one, one};
        for (int i = 0; i < 8; i++) check(countElements(receivers) == 60_000, "monomorphic call");
        receivers[1] = two;
        receivers[2] = three;
        for (int i = 0; i < 8; i++) check(countElements(receivers) == 120_000, "polymorphic call");
        System.gc();
        check(countElements(receivers) == 120_000, "virtual call after GC");
    }

    public static void main(String[] args) throws Exception {
        System.load(args[0]);
        boolean tagged = hasHeapTag();
        if (Boolean.parseBoolean(args[4])) check(tagged, "test process has no native heap tags");
        checkCompiledDispatch();
        long before = monotonicNanos();
        long javaTime = System.nanoTime();
        long after = monotonicNanos();
        check(before >= 0 && before <= javaTime && javaTime <= after, "System.nanoTime clock source");

        String zone = TimeZone.getDefault().getID();
        Locale locale = Locale.getDefault();
        if (!args[1].isEmpty()) check(zone.equals(args[1]), "timezone " + zone + ", expected " + args[1]);
        if (!args[2].isEmpty()) {
            Locale expected = Locale.forLanguageTag(args[2]).stripExtensions();
            check(locale.equals(expected), "locale " + locale + ", expected " + expected);
        }

        NetworkInterface net = NetworkInterface.getByName(args[3]);
        check(net != null, "missing interface " + args[3]);
        // A device may expose the address or withhold it from this UID.
        byte[] mac = net.getHardwareAddress();
        check(mac == null || mac.length > 0, "empty hardware address");
        Path file = Files.createTempFile("竹", ".tmp");
        try {
            FileStore expected = Files.getFileStore(file);
            boolean found = false;
            for (FileStore store : file.getFileSystem().getFileStores()) {
                if (store.equals(expected)) {
                    check(store.getTotalSpace() > 0, "app file store has no capacity");
                    found = true;
                    break;
                }
            }
            check(found, "app file store missing from mount enumeration");
        } finally {
            Files.delete(file);
        }
        Process child = new ProcessBuilder("/system/bin/sh", "-c", "exit 17").start();
        check(child.waitFor() == 17, "child exit status");
        System.out.println("PASS Java " + System.getProperty("java.version") + " - monotonic clock, "
                + zone + ", " + locale.toLanguageTag() + ", MAC, UTF-8 filename, file stores, child process, heap tags " + tagged);
    }
}
