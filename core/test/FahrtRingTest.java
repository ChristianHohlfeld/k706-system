package local.k706.guard;
import java.io.*;
import java.nio.file.*;
public final class FahrtRingTest {
 public static void main(String[] args)throws Exception{
    Path dir=Files.createTempDirectory("fahrt-ring-test");File f=dir.resolve("messung.jsonl").toFile();
    try{StringBuilder lines=new StringBuilder();for(int i=0;i<50000;i++)lines.append("{\"schema\":1,\"frames\":").append(i).append("}\n");
        FahrtRing.append(f,lines.toString());String data=FahrtRing.read(f);if(f.length()>FahrtRing.LIMIT||!data.startsWith("{")||!data.endsWith("}\n")||!data.contains("49999"))throw new AssertionError("ring limit/boundary/newest");
        FahrtRing.append(f,"{\"schema\":1,\"frames\":7}\n");if(!FahrtRing.read(f).endsWith("\"frames\":7}\n"))throw new AssertionError("append");
        if(new File(f.getPath()+".tmp").exists())throw new AssertionError("atomic rename");System.out.println("FahrtRing OK: bounded, complete records, newest preserved");
    }finally{Files.deleteIfExists(f.toPath());Files.deleteIfExists(dir);}
 }
}
