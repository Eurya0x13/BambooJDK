import com.sun.management.UnixOperatingSystemMXBean;
import java.io.File;
import java.io.RandomAccessFile;
import java.lang.management.ManagementFactory;

public final class OpenFilesCheck {
    public static void main(String[] args) throws Exception {
        java.lang.management.OperatingSystemMXBean base = ManagementFactory.getOperatingSystemMXBean();
        if (!(base instanceof UnixOperatingSystemMXBean)) {
            throw new AssertionError("Unix operating system bean unavailable");
        }
        UnixOperatingSystemMXBean bean = (UnixOperatingSystemMXBean) base;
        File file = File.createTempFile("bamboo-fds-", ".tmp");
        RandomAccessFile[] handles = new RandomAccessFile[12];
        long before = bean.getOpenFileDescriptorCount();
        try {
            for (int i = 0; i < handles.length; i++) handles[i] = new RandomAccessFile(file, "r");
            long open = bean.getOpenFileDescriptorCount();
            if (before < 0 || open < before + handles.length) {
                throw new AssertionError("file descriptors not counted: " + before + " -> " + open);
            }
            for (int i = 0; i < handles.length; i++) {
                handles[i].close();
                handles[i] = null;
            }
            long after = bean.getOpenFileDescriptorCount();
            if (after > open - handles.length) {
                throw new AssertionError("closed descriptors still counted: " + open + " -> " + after);
            }
        } finally {
            for (RandomAccessFile handle : handles) if (handle != null) handle.close();
            if (!file.delete()) throw new AssertionError("could not delete temporary file");
        }
        System.out.println("PASS Java " + System.getProperty("java.version") + " - open file descriptor count");
    }
}
