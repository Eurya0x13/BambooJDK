import java.io.ByteArrayOutputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetSocketAddress;
import java.util.Hashtable;
import java.util.concurrent.FutureTask;
import javax.naming.Context;
import javax.naming.NamingException;
import javax.naming.directory.Attribute;
import javax.naming.directory.DirContext;
import javax.naming.directory.InitialDirContext;

public class DnsCheck {
    private static String lookup(String url, String name) throws NamingException {
        Hashtable<String, String> env = new Hashtable<>();
        env.put(Context.INITIAL_CONTEXT_FACTORY, "com.sun.jndi.dns.DnsContextFactory");
        env.put(Context.PROVIDER_URL, url);
        env.put("com.sun.jndi.dns.timeout.initial", "4000");
        env.put("com.sun.jndi.dns.timeout.retries", "1");
        DirContext context = new InitialDirContext(env);
        try {
            Attribute record = context.getAttributes(name, new String[]{"SRV"}).get("SRV");
            if (record == null) throw new AssertionError("No SRV record for " + name);
            return (String)record.get();
        } finally {
            context.close();
        }
    }

    private static void reply(DatagramSocket socket) throws IOException {
        DatagramPacket query = new DatagramPacket(new byte[512], 512);
        socket.receive(query);
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        DataOutputStream out = new DataOutputStream(bytes);
        out.write(query.getData(), 0, 2); // transaction ID
        out.writeShort(0x8580);          // authoritative response
        out.writeShort(1);               // one question
        out.writeShort(1);               // one answer
        out.writeInt(0);                 // no authority or additional records
        out.write(query.getData(), 12, query.getLength() - 12);
        out.writeShort(0xc00c);          // owner name points to the question
        out.writeShort(33);              // SRV
        out.writeShort(1);               // IN
        out.writeInt(0);                 // TTL
        out.writeShort(12);              // resource data length
        out.writeShort(0);               // priority
        out.writeShort(0);               // weight
        out.writeShort(25444);
        out.writeByte(4);
        out.writeBytes("test");
        out.writeByte(0);
        byte[] response = bytes.toByteArray();
        socket.send(new DatagramPacket(response, response.length, query.getSocketAddress()));
    }

    public static void main(String[] args) throws Exception {
        try (DatagramSocket server = new DatagramSocket(new InetSocketAddress("127.0.0.1", 0))) {
            server.setSoTimeout(5000);
            FutureTask<Void> response = new FutureTask<>(() -> { reply(server); return null; });
            new Thread(response).start();
            String answer = lookup("dns://127.0.0.1:" + server.getLocalPort(), "_minecraft._tcp.fixture.test.");
            response.get();
            if (!"0 0 25444 test.".equals(answer)) throw new AssertionError(answer);
        }
        String system = args.length == 0 ? "" : ", Android resolver " + lookup("dns:", args[0]);
        System.out.println("PASS Java " + System.getProperty("java.version") + " - explicit DNS SRV" + system);
    }
}
