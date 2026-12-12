/* SPDX-License-Identifier: GPL-2.0-only WITH Classpath-exception-2.0 */
import java.io.BufferedOutputStream;
import java.io.DataOutputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Comparator;
import java.util.LinkedHashMap;
import java.util.Set;
import java.util.TreeMap;
import jdk.internal.jimage.ImageLocation;
import jdk.internal.jimage.ImageReader;
import jdk.tools.jlink.internal.BasicImageWriter;
import jdk.tools.jlink.internal.ImageResourcesTree;

/** Add the port's class files to the target image while preserving the original resource order. */
public class PatchModules {
    public static void main(String[] args) throws Exception {
        Path classes = Path.of(args[1]);
        var overrides = new TreeMap<String, Path>();
        try (var files = Files.walk(classes)) {
            for (Path file : files.filter(Files::isRegularFile).toList()) {
                if (!file.toString().endsWith(".class")) {
                    throw new IllegalArgumentException("Unexpected class directory entry: " + file);
                }
                overrides.put("/" + classes.relativize(file), file);
            }
        }
        try (var image = ImageReader.open(Path.of(args[0]));
             var output = new DataOutputStream(new BufferedOutputStream(Files.newOutputStream(Path.of(args[2]))))) {
            var resources = new LinkedHashMap<String, ImageLocation>();
            Arrays.stream(image.getEntryNames())
                    .filter(name -> !ImageResourcesTree.isTreeInfoResource(name))
                    .map(image::findLocation)
                    .sorted(Comparator.comparingLong(ImageLocation::getContentOffset))
                    .forEach(loc -> resources.put(loc.getFullName(), loc));
            var modules = Set.of(image.getModuleNames());
            for (String name : overrides.keySet()) {
                if (!modules.contains(name.substring(1, name.indexOf('/', 1)))) {
                    throw new IllegalArgumentException("Target module missing for " + name);
                }
                resources.putIfAbsent(name, null);
            }

            var writer = new BasicImageWriter(image.getByteOrder());
            long offset = 0;
            for (var entry : resources.entrySet()) {
                Path file = overrides.get(entry.getKey());
                if (file == null && entry.getValue().getCompressedSize() != 0) {
                    throw new UnsupportedOperationException("Compressed jimage entry is not supported: " + entry.getKey());
                }
                long size = file == null ? entry.getValue().getUncompressedSize() : Files.size(file);
                writer.addLocation(entry.getKey(), offset, 0, size);
                offset += size;
            }
            var tree = new ImageResourcesTree(offset, writer, new ArrayList<>(resources.keySet()));
            output.write(writer.getBytes());
            for (var entry : resources.entrySet()) {
                Path file = overrides.get(entry.getKey());
                if (file == null) {
                    output.write(image.getResource(entry.getValue()));
                } else {
                    Files.copy(file, output);
                }
            }
            tree.addContent(output);
        }
    }
}
