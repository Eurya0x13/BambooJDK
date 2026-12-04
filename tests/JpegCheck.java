import java.awt.image.BufferedImage;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.util.Iterator;
import javax.imageio.IIOImage;
import javax.imageio.ImageIO;
import javax.imageio.ImageWriteParam;
import javax.imageio.ImageWriter;
import javax.imageio.stream.ImageOutputStream;

public final class JpegCheck {
    public static void main(String[] args) throws Exception {
        for (int type : new int[] { BufferedImage.TYPE_INT_RGB, BufferedImage.TYPE_USHORT_565_RGB }) {
            BufferedImage input = new BufferedImage(32, 32, type);
            for (int y = 0; y < 32; y++) {
                for (int x = 0; x < 32; x++) {
                    input.setRGB(x, y, x < 16 ? 0x336699 : 0xcc6633);
                }
            }
            for (boolean progressive : new boolean[] { false, true }) {
                Iterator<ImageWriter> writers = ImageIO.getImageWritersByFormatName("jpeg");
                if (!writers.hasNext()) throw new AssertionError("No JPEG writer");
                ImageWriter writer = writers.next();
                ByteArrayOutputStream bytes = new ByteArrayOutputStream();
                ImageOutputStream output = ImageIO.createImageOutputStream(bytes);
                writer.setOutput(output);
                ImageWriteParam options = writer.getDefaultWriteParam();
                if (options.canWriteCompressed()) {
                    options.setCompressionMode(ImageWriteParam.MODE_EXPLICIT);
                    options.setCompressionQuality(0.95f);
                }
                if (progressive) options.setProgressiveMode(ImageWriteParam.MODE_DEFAULT);
                writer.write(null, new IIOImage(input, null, null), options);
                output.close();
                writer.dispose();

                BufferedImage decoded = ImageIO.read(new ByteArrayInputStream(bytes.toByteArray()));
                if (decoded == null || decoded.getWidth() != 32 || decoded.getHeight() != 32) {
                    throw new AssertionError("Invalid dimensions");
                }
                for (int x : new int[] { 4, 27 }) {
                    int expected = input.getRGB(x, 16);
                    int actual = decoded.getRGB(x, 16);
                    for (int shift = 0; shift <= 16; shift += 8) {
                        if (Math.abs(((expected >> shift) & 255) - ((actual >> shift) & 255)) > 15) {
                            throw new AssertionError("Pixel differs");
                        }
                    }
                }
                System.out.println("PASS Java " + System.getProperty("java.version") + " - JPEG " +
                        (progressive ? "progressive" : "baseline") + " image type " + type);
            }
        }
    }
}
