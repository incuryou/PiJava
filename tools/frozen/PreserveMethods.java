import java.io.PrintWriter;
import java.io.StringWriter;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.*;
import jdk.internal.org.objectweb.asm.*;
import jdk.internal.org.objectweb.asm.tree.*;
import jdk.internal.org.objectweb.asm.util.*;

/** Recompile edited API methods without moving PCs in unedited frozen methods.
 * Build helper for the emulator's own Java library (JDK 17); never used on a game JAR.
 */
public final class PreserveMethods {
    private static ClassNode read(Path path, int flags) throws Exception {
        ClassNode c = new ClassNode(); new ClassReader(Files.readAllBytes(path)).accept(c,flags); return c;
    }
    static Map<String,MethodNode> methods(ClassNode c) {
        Map<String,MethodNode> result = new LinkedHashMap<>();
        for(MethodNode m:c.methods)result.put(m.name+m.desc,m);
        return result;
    }
    private static List<String> layout(ClassNode c) {
        List<String> result=new ArrayList<>();
        result.add(c.name+" "+c.superName+" "+c.access+" "+c.interfaces);
        for(FieldNode f:c.fields)result.add(f.name+" "+f.desc+" "+f.access+" "+f.value);
        return result;
    }
    private static String instructions(MethodNode m) {
        Textifier printer=new Textifier();m.accept(new TraceMethodVisitor(printer));
        StringWriter s=new StringWriter();printer.print(new PrintWriter(s));
        return m.access+" "+m.signature+" "+m.exceptions+"\n"+s;
    }
    public static void main(String[] args) throws Exception {
        Path frozen=Path.of(args[0]),oldCompile=Path.of(args[1]),newCompile=Path.of(args[2]),out=Path.of(args[3]);
        ClassNode old=read(oldCompile,ClassReader.SKIP_DEBUG),next=read(newCompile,ClassReader.SKIP_DEBUG);
        ClassNode release=read(frozen,ClassReader.SKIP_DEBUG);
        Map<String,MethodNode> a=methods(old),b=methods(next),withLines=methods(read(newCompile,0));
        Set<String> edited=new LinkedHashSet<>(b.keySet());
        edited.removeIf(key->a.containsKey(key)&&instructions(a.get(key)).equals(instructions(b.get(key))));
        if(edited.isEmpty() && a.keySet().equals(b.keySet()) && layout(old).equals(layout(next))){
            Files.write(out,Files.readAllBytes(frozen));return;
        }
        if(!layout(old).equals(layout(next)) || !layout(old).equals(layout(release)))throw new IllegalStateException("field/class layout requires explicit migration: "+old.name);
        if(!methods(release).keySet().equals(a.keySet()))throw new IllegalStateException("old method inventory differs: "+old.name);
        ClassReader source=new ClassReader(Files.readAllBytes(frozen));ClassWriter writer=new ClassWriter(source,0);
        source.accept(new ClassVisitor(Opcodes.ASM8,writer){
            @Override public MethodVisitor visitMethod(int access,String name,String desc,String sig,String[] exceptions){
                String key=name+desc;
                if(!b.containsKey(key))return null;
                if(edited.remove(key)){withLines.get(key).accept(writer);return null;}
                // Direct visitors let ASM copy the original method_info bytes, including stack maps.
                return super.visitMethod(access,name,desc,sig,exceptions);
            }
            @Override public void visitEnd(){for(String k:edited)withLines.get(k).accept(writer);super.visitEnd();}
        },0);
        Files.write(out,writer.toByteArray());
    }
}
