import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.ServerSocket;
import java.net.SocketException;
import java.nio.ByteBuffer;
import java.nio.channels.AsynchronousCloseException;
import java.nio.channels.ClosedByInterruptException;
import java.nio.channels.ServerSocketChannel;
import java.nio.channels.SocketChannel;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;

public final class NioInterruptCheck {
    private static void nioRead(boolean interrupt) throws Exception {
        try (ServerSocketChannel server = ServerSocketChannel.open();
             SocketChannel client = SocketChannel.open()) {
            server.bind(new InetSocketAddress(InetAddress.getByName("127.0.0.1"), 0));
            client.connect(server.getLocalAddress());
            try (SocketChannel accepted = server.accept()) {
                CountDownLatch ready = new CountDownLatch(1);
                AtomicReference<Throwable> result = new AtomicReference<Throwable>();
                Thread reader = new Thread(() -> {
                    ready.countDown();
                    try {
                        accepted.read(ByteBuffer.allocate(1));
                        result.set(new AssertionError("read unexpectedly returned"));
                    } catch (Throwable error) {
                        result.set(error);
                    }
                });
                reader.start();
                if (!ready.await(5, TimeUnit.SECONDS)) throw new AssertionError("reader did not start");
                Thread.sleep(100);
                if (interrupt) reader.interrupt(); else accepted.close();
                reader.join(5000);
                if (reader.isAlive()) throw new AssertionError("reader remained blocked");
                Throwable error = result.get();
                if (interrupt ? !(error instanceof ClosedByInterruptException) :
                                !(error instanceof AsynchronousCloseException)) {
                    throw new AssertionError("unexpected read result", error);
                }
            }
        }
    }

    private static void socketAccept() throws Exception {
        try (ServerSocket server = new ServerSocket(0, 1, InetAddress.getByName("127.0.0.1"))) {
            CountDownLatch ready = new CountDownLatch(1);
            AtomicReference<Throwable> result = new AtomicReference<Throwable>();
            Thread acceptor = new Thread(() -> {
                ready.countDown();
                try {
                    server.accept().close();
                    result.set(new AssertionError("accept unexpectedly returned"));
                } catch (Throwable error) {
                    result.set(error);
                }
            });
            acceptor.start();
            if (!ready.await(5, TimeUnit.SECONDS)) throw new AssertionError("acceptor did not start");
            Thread.sleep(100);
            server.close();
            acceptor.join(5000);
            if (acceptor.isAlive()) throw new AssertionError("acceptor remained blocked");
            if (!(result.get() instanceof SocketException)) {
                throw new AssertionError("unexpected accept result", result.get());
            }
        }
    }

    public static void main(String[] args) throws Exception {
        nioRead(false);
        nioRead(true);
        socketAccept();
        System.out.println("PASS Java " + System.getProperty("java.version") +
                " - blocking socket close and NIO interruption");
    }
}
