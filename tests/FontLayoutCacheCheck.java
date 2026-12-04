import java.awt.Font;
import java.awt.Graphics2D;
import java.awt.font.GlyphVector;
import java.awt.image.BufferedImage;

public class FontLayoutCacheCheck {
    public static void main(String[] args) {
        BufferedImage image = new BufferedImage(256, 80, BufferedImage.TYPE_INT_ARGB);
        Graphics2D graphics = image.createGraphics();
        try {
            char[] text = "سلام".toCharArray();
            for (int i = 0; i < 40; i++) {
                Font font = new Font(Font.DIALOG, Font.PLAIN, 32 + i % 3);
                GlyphVector glyphs = font.layoutGlyphVector(graphics.getFontRenderContext(),
                        text, 0, text.length, Font.LAYOUT_RIGHT_TO_LEFT);
                if (glyphs.getNumGlyphs() == 0) throw new AssertionError("No shaped glyphs");
                graphics.drawGlyphVector(glyphs, 4, 50);
            }
            System.gc();
        } finally {
            graphics.dispose();
        }
        System.out.println("PASS Java " + System.getProperty("java.version")
                + " - native font shaping and table cache");
    }
}
