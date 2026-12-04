import java.nio.file.DirectoryStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.HashSet;
import java.util.Iterator;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;

public final class DirectoryCheck {
    public static void main(String[] args) throws Exception {
        Path dir = Files.createTempDirectory("bamboo-dirs-");
        Set<String> expected = new HashSet<String>();
        try {
            for (int i = 0; i < 128; i++) expected.add("file-" + i);
            expected.add("竹-😀");
            StringBuilder longName = new StringBuilder();
            for (int i = 0; i < 240; i++) longName.append('a');
            expected.add(longName.toString());
            for (String name : expected) Files.createFile(dir.resolve(name));
            Set<String> actual = ConcurrentHashMap.newKeySet();
            ExecutorService pool = Executors.newFixedThreadPool(4);
            try (DirectoryStream<Path> stream = Files.newDirectoryStream(dir)) {
                final Iterator<Path> iterator = stream.iterator();
                @SuppressWarnings("unchecked") Future<?>[] workers = new Future<?>[4];
                for (int i = 0; i < workers.length; i++) {
                    workers[i] = pool.submit(() -> {
                        for (;;) {
                            Path item;
                            synchronized (iterator) {
                                if (!iterator.hasNext()) return;
                                item = iterator.next();
                            }
                            if (!actual.add(item.getFileName().toString())) {
                                throw new AssertionError("duplicate entry: " + item);
                            }
                        }
                    });
                }
                for (Future<?> worker : workers) worker.get();
            } finally {
                pool.shutdownNow();
            }
            if (!actual.equals(expected)) throw new AssertionError("incorrect directory entries");
            System.out.println("PASS Java " + System.getProperty("java.version") +
                    " - concurrent directory iteration, Unicode and long names");
        } finally {
            for (String name : expected) Files.deleteIfExists(dir.resolve(name));
            Files.deleteIfExists(dir);
        }
    }
}
