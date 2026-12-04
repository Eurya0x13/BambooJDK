/* SPDX-License-Identifier: GPL-2.0-only WITH Classpath-exception-2.0 */
package sun.font;

import java.awt.Font;
import java.awt.FontFormatException;
import java.io.File;
import java.io.IOException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import javax.xml.parsers.DocumentBuilderFactory;
import javax.xml.parsers.FactoryConfigurationError;
import javax.xml.parsers.ParserConfigurationException;
import org.w3c.dom.Element;
import org.w3c.dom.Node;
import org.xml.sax.SAXException;

/** Android's native launcher process reads the device's font families directly. */
final class AndroidFontFallback {
    private static final List<Family> families = readFamilies();

    static final class Face {
        final String file;
        final int index;
        private PhysicalFont font;
        private boolean opened;

        Face(String file, int index) {
            this.file = file;
            this.index = index;
        }

        synchronized PhysicalFont open() {
            if (!opened) {
                try {
                    font = new TrueTypeFont(file, null, index, true);
                } catch (FontFormatException ignored) {
                    // The OEM font may have disappeared or use an unsupported format.
                }
                opened = true;
            }
            return font;
        }
    }

    private static final class Entry {
        final Face face;
        final int weight;
        final boolean italic;
        final String fallbackFor;

        Entry(Face face, int weight, boolean italic, String fallbackFor) {
            this.face = face;
            this.weight = weight;
            this.italic = italic;
            this.fallbackFor = fallbackFor;
        }
    }

    private static final class Family {
        final String name;
        final Locale[] languages;
        final boolean append;
        final List<Entry> fonts = new ArrayList<>();

        Family(String name, String languages, boolean append) {
            this.name = name;
            this.append = append;
            String[] tags = languages.trim().split("[, ]+");
            this.languages = new Locale[tags.length];
            for (int i = 0; i < tags.length; i++) this.languages[i] = Locale.forLanguageTag(tags[i]);
        }

        int priority(String generic, Locale locale, String script) {
            if (!name.isEmpty()) return name.equals(generic) ? 2 : Integer.MAX_VALUE;
            int rank = 3;
            for (Locale language : languages) {
                if (language.getLanguage().isEmpty() || !locale.getLanguage().equals(language.getLanguage())) continue;
                if (script.equals(language.getScript())) return 0;
                rank = 1;
            }
            return rank;
        }

        Face select(String generic, int style) {
            int target = (style & Font.BOLD) == 0 ? 400 : 700;
            boolean italic = (style & Font.ITALIC) != 0;
            int best = Integer.MAX_VALUE;
            Face result = null;
            for (Entry entry : fonts) {
                if (!entry.fallbackFor.isEmpty() && !generic.equals(entry.fallbackFor)) continue;
                int score = Math.abs(entry.weight - target)
                        + (entry.italic == italic ? 0 : 1000)
                        + (entry.fallbackFor.isEmpty() ? 2000 : 0);
                if (score < best) {
                    result = entry.face;
                    best = score;
                }
            }
            return result;
        }
    }

    static Face[] forLogicalFont(String family, int style, int limit) {
        String generic = "sans-serif";
        if ("Serif".equalsIgnoreCase(family)) generic = "serif";
        if ("Monospaced".equalsIgnoreCase(family) || "DialogInput".equalsIgnoreCase(family)) generic = "monospace";

        Locale locale = Locale.getDefault();
        String script = locale.getScript();
        if (script.isEmpty() && "zh".equals(locale.getLanguage())) {
            String country = locale.getCountry();
            script = "TW".equals(country) || "HK".equals(country) || "MO".equals(country) ? "Hant" : "Hans";
        }

        // Stable device order breaks ties between families with the same language.
        LinkedHashSet<Face> selected = new LinkedHashSet<>();
        for (int priority = 0; priority <= 3 && selected.size() < limit; priority++) {
            for (Family candidate : families) {
                if (candidate.priority(generic, locale, script) != priority) continue;
                Face face = candidate.select(generic, style);
                if (face != null) selected.add(face);
                if (selected.size() >= limit) break;
            }
        }
        return selected.toArray(new Face[0]);
    }

    private static List<Family> readFamilies() {
        Map<String, Face> faces = new HashMap<>();
        List<Family> system = parse("/system/etc/font_fallback.xml", "/system/fonts", faces);
        if (system.isEmpty()) system = parse("/system/etc/fonts.xml", "/system/fonts", faces);
        List<Family> product = parse("/product/etc/fonts_customization.xml", "/product/fonts", faces);
        if (product.isEmpty()) return system;
        List<Family> merged = new ArrayList<>();
        for (Family family : product) if (!family.append) merged.add(family);
        merged.addAll(system);
        for (Family family : product) if (family.append) merged.add(family);
        return merged;
    }

    private static List<Family> parse(String config, String directory, Map<String, Face> faces) {
        File file = new File(config);
        List<Family> result = new ArrayList<>();
        try {
            if (!file.isFile()) return result;
            // Use the JDK parser while initializing AWT; a mod's context
            // class loader can contain its own JAXP provider.
            DocumentBuilderFactory xml = DocumentBuilderFactory.newInstance(
                    "com.sun.org.apache.xerces.internal.jaxp.DocumentBuilderFactoryImpl", null);
            xml.setFeature("http://apache.org/xml/features/disallow-doctype-decl", true);
            Element root = xml.newDocumentBuilder().parse(file).getDocumentElement();
            for (Node node = root.getFirstChild(); node != null; node = node.getNextSibling()) {
                if ("family".equals(node.getNodeName())) {
                    Element family = (Element)node;
                    readFamily(family, family.getAttribute("name"), directory, faces, result);
                } else if ("family-list".equals(node.getNodeName())) {
                    String name = ((Element)node).getAttribute("name");
                    for (Node item = node.getFirstChild(); item != null; item = item.getNextSibling()) {
                        if ("family".equals(item.getNodeName())) readFamily((Element)item, name, directory, faces, result);
                    }
                }
            }
        } catch (IOException | SAXException | ParserConfigurationException | FactoryConfigurationError | SecurityException ignored) {
            return Collections.emptyList();
        }
        return result;
    }

    private static void readFamily(Element element, String name, String directory,
                                   Map<String, Face> faces, List<Family> result) {
        Family family = new Family(name, element.getAttribute("lang"), "append".equals(element.getAttribute("operation")));
        for (Node child = element.getFirstChild(); child != null; child = child.getNextSibling()) {
            if (!"font".equals(child.getNodeName())) continue;
            Element font = (Element)child;
            String filename = font.getTextContent().trim();
            File path = new File(filename);
            if (!path.isAbsolute()) path = new File(directory, filename);
            try {
                int index = font.hasAttribute("index") ? Integer.parseInt(font.getAttribute("index")) : 0;
                int weight = font.hasAttribute("weight") ? Integer.parseInt(font.getAttribute("weight")) : 400;
                if (index < 0 || weight < 1 || weight > 1000) continue;
                String key = path + "#" + index;
                if (!faces.containsKey(key)) {
                    faces.put(key, path.isFile() && path.canRead() ? new Face(path.getPath(), index) : null);
                }
                Face face = faces.get(key);
                if (face == null) continue;
                family.fonts.add(new Entry(face, weight, "italic".equals(font.getAttribute("style")),
                                           font.getAttribute("fallbackFor")));
            } catch (NumberFormatException | SecurityException ignored) {
                // A malformed or inaccessible entry does not invalidate the other families.
            }
        }
        if (!family.fonts.isEmpty()) result.add(family);
    }
}
