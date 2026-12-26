import android.media.AudioRecord;
import android.media.AudioFormat;
import java.io.*;
public class Rec {
  public static void main(String[] a) throws Exception {
    int src = Integer.parseInt(a[0]); int rate = Integer.parseInt(a[1]);
    double secs = Double.parseDouble(a[2]); String out = a[3];
    int ch = a.length > 4 && a[4].equals("2") ? AudioFormat.CHANNEL_IN_STEREO : AudioFormat.CHANNEL_IN_MONO;
    int nch = ch == AudioFormat.CHANNEL_IN_STEREO ? 2 : 1;
    int min = AudioRecord.getMinBufferSize(rate, ch, AudioFormat.ENCODING_PCM_16BIT);
    AudioRecord r = new AudioRecord(src, rate, ch, AudioFormat.ENCODING_PCM_16BIT, Math.max(min*4, rate));
    if (r.getState() != AudioRecord.STATE_INITIALIZED) { System.out.println("INIT FAIL"); return; }
    int total = (int)(rate*secs)*nch; short[] buf = new short[total]; int got = 0;
    r.startRecording();
    while (got < total) { int n = r.read(buf, got, Math.min(4096, total-got)); if (n <= 0) { System.out.println("read err " + n); break; } got += n; }
    r.stop(); r.release();
    DataOutputStream o = new DataOutputStream(new BufferedOutputStream(new FileOutputStream(out)));
    int bytes = got*2;
    o.writeBytes("RIFF"); o.writeInt(Integer.reverseBytes(36+bytes)); o.writeBytes("WAVEfmt ");
    o.writeInt(Integer.reverseBytes(16)); o.writeShort(Short.reverseBytes((short)1)); o.writeShort(Short.reverseBytes((short)nch));
    o.writeInt(Integer.reverseBytes(rate)); o.writeInt(Integer.reverseBytes(rate*2*nch)); o.writeShort(Short.reverseBytes((short)(2*nch))); o.writeShort(Short.reverseBytes((short)16));
    o.writeBytes("data"); o.writeInt(Integer.reverseBytes(bytes));
    for (int i=0;i<got;i++) o.writeShort(Short.reverseBytes(buf[i]));
    o.close();
    System.out.println("OK samples=" + got);
  }
}
