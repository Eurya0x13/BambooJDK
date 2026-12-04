import java.awt.GraphicsEnvironment;
public class AwtLoadFailureCheck {
 public static void main(String[] args) {
  try {
   GraphicsEnvironment.getLocalGraphicsEnvironment().getAllFonts();
   throw new AssertionError("AWT unexpectedly loaded");
  } catch (LinkageError e) {
   System.out.println("PASS AWT load failed cleanly: "+e.getClass().getName());
  }
 }
}
