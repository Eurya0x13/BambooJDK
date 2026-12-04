import java.awt.image.BufferedImage;
import java.io.*;
import java.util.Iterator;
import javax.imageio.*;
import javax.imageio.stream.*;
public final class JpegCheck {
 public static void main(String[] a) throws Exception {
  BufferedImage input = new BufferedImage(32, 32, BufferedImage.TYPE_INT_RGB);
  for(int y=0;y<32;y++) for(int x=0;x<32;x++) input.setRGB(x,y, x<16 ? 0x336699 : 0xcc6633);
  for(boolean progressive: new boolean[]{false,true}) {
   Iterator<ImageWriter> writers=ImageIO.getImageWritersByFormatName("jpeg");
   if(!writers.hasNext()) throw new AssertionError("No JPEG writer");
   ImageWriter w=writers.next(); ByteArrayOutputStream bytes=new ByteArrayOutputStream();
   ImageOutputStream out=ImageIO.createImageOutputStream(bytes); w.setOutput(out);
   ImageWriteParam opt=w.getDefaultWriteParam();
   if(opt.canWriteCompressed()) {opt.setCompressionMode(ImageWriteParam.MODE_EXPLICIT); opt.setCompressionQuality(0.95f);}
   if(progressive) opt.setProgressiveMode(ImageWriteParam.MODE_DEFAULT);
   w.write(null,new IIOImage(input,null,null),opt); out.close(); w.dispose();
   BufferedImage decoded=ImageIO.read(new ByteArrayInputStream(bytes.toByteArray()));
   if(decoded==null || decoded.getWidth()!=32 || decoded.getHeight()!=32) throw new AssertionError("Invalid dimensions");
   for(int x:new int[]{4,27}) {int expected=input.getRGB(x,16), actual=decoded.getRGB(x,16); for(int shift=0;shift<=16;shift+=8) if(Math.abs(((expected>>shift)&255)-((actual>>shift)&255))>15) throw new AssertionError("Pixel differs");}
   System.out.println("PASS Java "+System.getProperty("java.version")+" - JPEG "+(progressive?"progressive":"baseline")+" bytes="+bytes.size());
  }
 }
}
