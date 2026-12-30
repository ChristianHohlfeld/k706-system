package local.k706.guard;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
/** Bounded JSONL storage; oldest complete records are discarded, never partial JSON. */
final class FahrtRing {
    static final int LIMIT=1024*1024;
    static void append(File file,String lines)throws IOException{
        byte[] old=file.isFile()?Files.readAllBytes(file.toPath()):new byte[0];
        byte[] fresh=lines.getBytes(StandardCharsets.UTF_8);
        if(old.length>LIMIT)old=new byte[0];
        ByteArrayOutputStream out=new ByteArrayOutputStream();out.write(old);out.write(fresh);byte[] all=out.toByteArray();
        int begin=Math.max(0,all.length-LIMIT);if(begin>0)while(begin<all.length&&all[begin-1]!='\n')begin++;
        File tmp=new File(file.getPath()+".tmp");try(FileOutputStream f=new FileOutputStream(tmp)){f.write(all,begin,all.length-begin);f.getFD().sync();}
        Files.move(tmp.toPath(),file.toPath(),StandardCopyOption.REPLACE_EXISTING,StandardCopyOption.ATOMIC_MOVE);
    }
    static String read(File f){try{if(f.length()>LIMIT)return "";return new String(Files.readAllBytes(f.toPath()),StandardCharsets.UTF_8);}catch(IOException e){return "";}}
}
