import java.net.*;
import java.io.*;
import java.nio.ByteBuffer;
import java.nio.channels.*;
import java.util.*;

public class NetworkCheck {
    private static void check(boolean ok, String message) {
        if (!ok) throw new AssertionError(message);
    }

    private static void loopback(String peer) throws IOException {
        try (ServerSocketChannel server = ServerSocketChannel.open(); SocketChannel client = SocketChannel.open()) {
            server.bind(new InetSocketAddress(InetAddress.getByName("::"), 0));
            int port = ((InetSocketAddress)server.getLocalAddress()).getPort();
            client.connect(new InetSocketAddress(InetAddress.getByName(peer), port));
            try (SocketChannel accepted = server.accept()) {
                ByteBuffer b = ByteBuffer.wrap(new byte[]{77});
                client.write(b);
                b.clear();
                check(accepted.read(b) == 1 && b.get(0) == 77, "dual-stack payload " + peer);
            }
        }
    }

    public static void main(String[] args) throws Exception {
        NetworkInterface wifi = NetworkInterface.getByName(args[0]);
        check(wifi != null && wifi.getIndex() > 0, "interface not found");
        boolean found = false;
        for (InterfaceAddress entry : wifi.getInterfaceAddresses()) {
            InetAddress addr = entry.getAddress();
            if (addr instanceof Inet6Address && addr.isLinkLocalAddress()) {
                check(((Inet6Address) addr).getScopeId() == wifi.getIndex(), "incorrect scope");
                check(entry.getNetworkPrefixLength() > 0 && entry.getNetworkPrefixLength() <= 128, "invalid prefix");
                String local = addr.getHostAddress().split("%", 2)[0];
                for (String zone : new String[]{wifi.getName(), Integer.toString(wifi.getIndex())}) {
                    Inet6Address resolved = (Inet6Address) InetAddress.getByName(local + "%" + zone);
                    check(resolved.getScopeId() == wifi.getIndex() && resolved.equals(addr), "local scope " + zone);
                }
                found = true;
            }
        }
        check(found, "link-local IPv6 absent from interface enumeration");
        loopback("::1");
        loopback("127.0.0.1");
        if (args.length == 1) {
            System.out.println("PASS Java " + System.getProperty("java.version")
                    + " - interface, prefix, scope, IPv6 and IPv4 dual-stack NIO");
            return;
        }
        for (String zone : new String[]{wifi.getName(), Integer.toString(wifi.getIndex())}) {
            Inet6Address addr = (Inet6Address) InetAddress.getByName(args[1] + "%" + zone);
            check(addr.getScopeId() == wifi.getIndex(), "wrong resolved scope " + zone);
            try (Socket s = new Socket()) {
                s.connect(new InetSocketAddress(addr, Integer.parseInt(args[2])), 4000);
                s.setSoTimeout(4000);
                s.getOutputStream().write(77);
                check(s.getInputStream().read() == 77, "TCP echo " + zone);
            }
        }
        System.out.println("PASS Java " + System.getProperty("java.version")
                + " - interface, prefix, named/numeric IPv6 peer, IPv6 and IPv4 dual-stack NIO");
    }
}
