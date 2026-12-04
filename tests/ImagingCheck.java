import java.awt.geom.AffineTransform;
import java.awt.image.AffineTransformOp;
import java.awt.image.BufferedImage;
import java.awt.image.BufferedImageOp;
import java.awt.image.ByteLookupTable;
import java.awt.image.ConvolveOp;
import java.awt.image.Kernel;
import java.awt.image.LookupOp;
import java.lang.reflect.Method;

public final class ImagingCheck {
    public static void main(String[] args) throws Exception {
        BufferedImage source = new BufferedImage(32, 32, BufferedImage.TYPE_BYTE_GRAY);
        for (int y = 0; y < 32; y++) {
            for (int x = 0; x < 32; x++) {
                source.getRaster().setSample(x, y, 0, (x * 7 + y * 3) & 255);
            }
        }
        Method filter = Class.forName("sun.awt.image.ImagingLib").getMethod(
                "filter", BufferedImageOp.class, BufferedImage.class, BufferedImage.class);
        byte[] table = new byte[256];
        for (int i = 0; i < table.length; i++) table[i] = (byte)(255 - i);
        BufferedImageOp[] operations = {
            new ConvolveOp(new Kernel(3, 3, new float[] { 0, 0, 0, 0, 1, 0, 0, 0, 0 })),
            new AffineTransformOp(AffineTransform.getTranslateInstance(1, 0),
                                  AffineTransformOp.TYPE_NEAREST_NEIGHBOR),
            new LookupOp(new ByteLookupTable(0, table), null)
        };
        for (int i = 0; i < operations.length; i++) {
            BufferedImage dest = new BufferedImage(32, 32, BufferedImage.TYPE_BYTE_GRAY);
            Object result = filter.invoke(null, operations[i], source, dest);
            if (result == null) throw new AssertionError("native imaging unavailable for operation " + i);
            int actual = dest.getRaster().getSample(12, 12, 0);
            int expected = i == 0 ? source.getRaster().getSample(12, 12, 0) :
                           i == 1 ? source.getRaster().getSample(11, 12, 0) :
                                    255 - source.getRaster().getSample(12, 12, 0);
            if (actual != expected) {
                throw new AssertionError("operation=" + i + " expected=" + expected + " actual=" + actual);
            }
            System.out.println("PASS Java " + System.getProperty("java.version") +
                    " - native imaging operation " + i);
        }
    }
}
