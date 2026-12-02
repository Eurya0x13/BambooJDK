/* SPDX-License-Identifier: GPL-2.0-only WITH Classpath-exception-2.0 */
import com.sun.tools.javac.api.BasicJavacTask;
import com.sun.tools.javac.code.Symbol.ClassSymbol;
import com.sun.tools.javac.jvm.JNIWriter;
import java.io.PrintWriter;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;
import javax.tools.ToolProvider;

/** Use javac's own native-header writer with the class files of the target Android runtime. */
public class JniHeaders {
    public static void main(String[] args) throws Exception {
        Path runtime = Path.of(args[0]);
        Path output = Path.of(args[1]);
        var compiler = ToolProvider.getSystemJavaCompiler();
        var options = Files.exists(runtime.resolve("lib/rt.jar"))
            ? List.of("-source", "8", "-target", "8", "-bootclasspath", runtime.resolve("lib/rt.jar").toString(), "-Xlint:-options")
            : List.of("--system", runtime.toString());
        try (var manager = compiler.getStandardFileManager(null, null, null)) {
            var task = (BasicJavacTask) compiler.getTask(null, manager, null, options, null, null);
            var writer = JNIWriter.instance(task.getContext());
            for (int i = 2; i < args.length; ++i) {
                String name = args[i].replace('_', '.');
                var type = (ClassSymbol) task.getElements().getTypeElement(name);
                if (type == null) throw new IllegalArgumentException("Missing target class: " + name);
                try (var out = new PrintWriter(Files.newBufferedWriter(output.resolve(args[i]+".h")))) {
                    writer.write(out, type);
                    if (out.checkError()) throw new java.io.IOException("Writing header for " + name);
                }
            }
        }
    }
}
