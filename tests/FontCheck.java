import java.awt.Font;
import java.awt.Graphics2D;
import java.awt.image.BufferedImage;
import java.util.Arrays;

public class FontCheck {
    private static int[] draw(Font font, String text) {
        BufferedImage image = new BufferedImage(80, 64, BufferedImage.TYPE_INT_ARGB);
        Graphics2D graphics = image.createGraphics();
        try {
            graphics.setFont(font);
            graphics.drawString(text, 2, 46);
        } finally {
            graphics.dispose();
        }
        return image.getRGB(0, 0, 80, 64, null, 0, 80);
    }

    public static void main(String[] args) {
        for (String family : new String[]{Font.DIALOG, Font.DIALOG_INPUT, Font.SANS_SERIF, Font.SERIF, Font.MONOSPACED}) {
            for (int style : new int[]{Font.PLAIN, Font.BOLD, Font.ITALIC, Font.BOLD | Font.ITALIC}) {
                Font font = new Font(family, style, 36);
                int[] bamboo = draw(font, "竹");
                if (font.canDisplayUpTo("Latin 竹木龍。") != -1
                        || Arrays.equals(bamboo, draw(font, "木"))
                        || Arrays.equals(bamboo, draw(font, " "))) {
                    throw new AssertionError("Missing fallback glyph in " + font);
                }
            }
        }
        System.out.println("PASS Java " + System.getProperty("java.version")
                + " - headless AWT, Latin and CJK glyphs in logical fonts");
    }
}
