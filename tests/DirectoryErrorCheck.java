import java.nio.file.DirectoryIteratorException;
import java.nio.file.DirectoryStream;
import java.nio.file.Files;
import java.nio.file.Path;

public final class DirectoryErrorCheck {
    public static void main(String[] args) throws Exception {
        Path dir = Files.createTempDirectory("bamboo-dirs-error-");
        try {
            try (DirectoryStream<Path> stream = Files.newDirectoryStream(dir)) {
                try {
                    stream.iterator().hasNext();
                    throw new AssertionError("directory error was treated as end of stream");
                } catch (DirectoryIteratorException expected) {
                    if (expected.getCause() == null) throw new AssertionError("missing cause");
                    System.out.println("PASS Java " + System.getProperty("java.version") +
                            " - directory read error propagated");
                }
            }
        } finally {
            Files.deleteIfExists(dir);
        }
    }
}
