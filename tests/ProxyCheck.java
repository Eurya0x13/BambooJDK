import java.net.*;
import java.util.*;
public final class ProxyCheck {
 public static void main(String[] args) throws Exception {
  System.setProperty("java.net.useSystemProxies", "true");
  List<Proxy> proxies=ProxySelector.getDefault().select(new URI("https://example.com"));
  if(proxies.size()!=1 || proxies.get(0).type()!=Proxy.Type.SOCKS) throw new AssertionError(proxies);
  InetSocketAddress addr=(InetSocketAddress)proxies.get(0).address();
  if(!addr.getHostString().equals("proxy.invalid") || addr.getPort()!=1080) throw new AssertionError(addr);
  System.out.println("PASS Java " + System.getProperty("java.version") + " - native proxy lookup");
 }
}
