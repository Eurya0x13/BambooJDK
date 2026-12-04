import java.net.InetAddress;
public class Inet6InjectedCheck {
 public static void main(String[] args) throws Exception {
  boolean got=InetAddress.getByName("::1").isReachable(1000);
  boolean expected=Boolean.parseBoolean(args[0]);
  if(got != expected) throw new AssertionError("expected="+expected+" actual="+got);
  System.out.println("PASS Inet6Address.isReachable="+got);
 }
}
