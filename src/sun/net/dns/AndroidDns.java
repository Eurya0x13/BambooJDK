// SPDX-License-Identifier: GPL-2.0-only WITH Classpath-exception-2.0
package sun.net.dns;

import java.io.IOException;
import java.io.InterruptedIOException;
import java.net.SocketPermission;
import java.net.SocketTimeoutException;
import java.security.AccessController;
import java.security.PrivilegedAction;
import java.util.function.BooleanSupplier;

/** Transport for JNDI queries that select the Android network's DNS resolver. */
@SuppressWarnings("removal")
public final class AndroidDns {
    private AndroidDns() {}

    public static boolean useSystemResolver() {
        // Preserve the Android port's explicit resolv.conf override.
        return AccessController.doPrivileged((PrivilegedAction<Boolean>)
                () -> System.getProperty("ext.net.resolvPath") == null);
    }

    public static byte[] query(byte[] packet, int initialTimeout, int retry,
                               BooleanSupplier pending) throws IOException {
        SecurityManager manager = System.getSecurityManager();
        if (manager != null) {
            // Android chooses the destination DNS server, potentially after a network change.
            manager.checkPermission(new SocketPermission("*:53", "connect"));
        }
        if (initialTimeout < 0) {
            throw new IllegalArgumentException("Negative DNS timeout");
        }
        long timeout = Math.min(Integer.MAX_VALUE, (long) initialTimeout << Math.min(retry, 31));
        long deadline = System.nanoTime() + timeout * 1_000_000L;
        int fd = -1;
        try {
            while (pending.getAsBoolean() && !Thread.currentThread().isInterrupted()) {
                // Bound how long context close or thread interruption takes to cancel netd's query.
                int wait = 250;
                if (initialTimeout != 0) {
                    long left = deadline - System.nanoTime();
                    if (left <= 0) throw new SocketTimeoutException("Android DNS query timed out");
                    wait = (int)Math.min(wait, (left + 999_999L) / 1_000_000L);
                }
                if (fd < 0) fd = Native.send(packet);
                if (Native.ready(fd, wait)) {
                    int completed = fd;
                    fd = -1;
                    return Native.answer(completed); // consumes the descriptor on every path
                }
            }
            throw new InterruptedIOException("Android DNS query cancelled");
        } finally {
            if (fd >= 0) Native.cancel(fd);
        }
    }

    // Only load the JNI library when a query actually needs Android's resolver.
    @SuppressWarnings("restricted")
    private static final class Native {
        static {
            AccessController.doPrivileged((PrivilegedAction<Void>) () -> {
                System.loadLibrary("bamboodns");
                return null;
            });
        }
        static native int send(byte[] packet) throws IOException;
        static native boolean ready(int fd, int milliseconds) throws IOException;
        static native byte[] answer(int fd) throws IOException;
        static native void cancel(int fd);
    }
}
