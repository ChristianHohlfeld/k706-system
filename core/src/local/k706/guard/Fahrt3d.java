package local.k706.guard;

import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.net.ConnectivityManager;
import android.net.NetworkCapabilities;
import android.os.BatteryManager;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.SystemClock;
import android.widget.CheckBox;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.*;
import java.net.URL;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import javax.net.ssl.HttpsURLConnection;

/** Release measurement and transport. No coordinates, URLs or response bodies are logged/exported. */
final class Fahrt3d {
    static final String PREF = FahrtOption.KEY;
    private static Fahrt3d instance;
    private final Context app;
    private final File dir;
    private final Handler worker;
    private volatile boolean enabled, visible;
    // 2.22: Engine-Lader und Karten-Worker rufen unabhaengig ab; jeder laufende Abruf laesst sich abbrechen.
    private final java.util.Set<HttpsURLConnection> connections=java.util.Collections.newSetFromMap(new java.util.concurrent.ConcurrentHashMap<HttpsURLConnection,Boolean>());
    private volatile String summary = "3D-Messung: noch keine Bilder";
    private long lastSave;
    private Fahrt3d(Context c) {
        app = c.getApplicationContext();
        dir = new File(app.createDeviceProtectedStorageContext().getFilesDir(), "fahrt3d");
        HandlerThread thread = new HandlerThread("fahrt-messung", android.os.Process.THREAD_PRIORITY_BACKGROUND);
        thread.start(); worker = new Handler(thread.getLooper());
        enabled = FahrtOption.enabled(Prefs.get(app));
        Native.fahrtInit(new File(dir, "cache").getPath(), this);
        Native.fahrtEnabled(enabled);
        worker.post(sample);
    }
    static synchronized void init(Context c) { if (instance == null && Native.active) instance = new Fahrt3d(c); }
    static void visible(boolean value) { Fahrt3d f=instance;if(f!=null){f.visible=value;if(!value){f.cancel();f.worker.post(f::save);}} }
    static void prefs() { Fahrt3d f=instance;if(f!=null){f.enabled=FahrtOption.enabled(Prefs.get(f.app));Native.fahrtEnabled(f.enabled);if(!f.enabled)f.cancel();} }
    // 2.22.8: Trennen kann dauern – nie im UI-Thread (Home-Taste, Wechsel zu einer anderen App)
    private void cancel(){HttpsURLConnection[] alle=connections.toArray(new HttpsURLConnection[0]);worker.post(()->{for(HttpsURLConnection h:alle)h.disconnect();});}
    private boolean allowed(){
        if(!enabled||!visible||!Native.fahrtNetAllowed())return false;
        try {ConnectivityManager cm=(ConnectivityManager)app.getSystemService(Context.CONNECTIVITY_SERVICE);
            NetworkCapabilities n=cm==null?null:cm.getNetworkCapabilities(cm.getActiveNetwork());
            return n!=null&&n.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)&&n.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED);
        }catch(RuntimeException e){return false;}
    }
    // Called only by the native tile loaders (3D-Fahrt, seit 2.22 auch die Karte). No redirect, credentials, URL logging or retry loop.
    public byte[] get(String url) {
        int status=-1;long bytes=0;byte[] body=new byte[0];HttpsURLConnection h=null;
        try {
            URL u=new URL(url);
            if(!allowed()||!"https".equals(u.getProtocol())||!"tiles.openfreemap.org".equals(u.getHost())||u.getUserInfo()!=null||(u.getPort()!=-1&&u.getPort()!=443)||u.getQuery()!=null||u.getRef()!=null)return response(status,bytes,body);
            h=(HttpsURLConnection)u.openConnection();connections.add(h);
            h.setInstanceFollowRedirects(false);h.setConnectTimeout(2000);h.setReadTimeout(2000);
            h.setRequestProperty("User-Agent","k706/"+BuildInfo.VERSION);h.setRequestProperty("Accept-Encoding","identity");
            if(!allowed())return response(status,bytes,body);
            status=h.getResponseCode();
            if(status==200){long end=SystemClock.elapsedRealtime()+8000;ByteArrayOutputStream out=new ByteArrayOutputStream();
                try(InputStream in=h.getInputStream()){byte[] b=new byte[16384];int n;
                    while((n=in.read(b))!=-1){bytes+=n;if(bytes>8*1024*1024||SystemClock.elapsedRealtime()>end||!enabled||!visible||!Native.fahrtNetAllowed())throw new IOException("abgebrochen");out.write(b,0,n);}}
                body=out.toByteArray();
            }
        }catch(Exception e){status=-1;body=new byte[0];}
        finally{if(h!=null){connections.remove(h);h.disconnect();}}
        return response(status,bytes,body);
    }
    private static byte[] response(int status,long bytes,byte[] body){return ByteBuffer.allocate(12+body.length).order(ByteOrder.LITTLE_ENDIAN).putInt(status).putLong(bytes).put(body).array();}
    public byte[] asset(String name){
        if(name.contains("..")||!(name.startsWith("themes/")||name.startsWith("astra/")))return null;
        try(InputStream in=app.getAssets().open("kern/"+name);ByteArrayOutputStream out=new ByteArrayOutputStream()){
            byte[] b=new byte[16384];int n;while((n=in.read(b))!=-1){if(out.size()+n>16*1024*1024)return null;out.write(b,0,n);}return out.toByteArray();
        }catch(IOException e){return null;}
    }
    private static String text(File f){try(BufferedReader r=new BufferedReader(new FileReader(f))){String s=r.readLine();return s==null?"":s.trim();}catch(Exception e){return "";}}
    private static int integer(File f){try{return Integer.parseInt(text(f));}catch(Exception e){return Integer.MIN_VALUE;}}
    private final Runnable sample=new Runnable(){public void run(){
        try {
            float temp=Float.NaN,bt=Float.NaN;int current=Integer.MIN_VALUE,volts=Integer.MIN_VALUE,freq=Integer.MIN_VALUE,maxFreq=Integer.MIN_VALUE;
            File[] zones=new File("/sys/class/thermal").listFiles();
            if(zones!=null)for(File z:zones){String type=text(new File(z,"type")).toLowerCase(java.util.Locale.ROOT);
                if(!(type.contains("cpu")||type.contains("soc")||type.contains("gpu")))continue;
                int raw=integer(new File(z,"temp"));float t=raw/1000f;if(raw!=Integer.MIN_VALUE&&t>=-50&&t<150&&(Float.isNaN(temp)||t>temp))temp=t;}
            File[] policies=new File("/sys/devices/system/cpu/cpufreq").listFiles();
            if(policies!=null)for(File p:policies){freq=Math.max(freq,integer(new File(p,"scaling_cur_freq")));maxFreq=Math.max(maxFreq,integer(new File(p,"cpuinfo_max_freq")));}
            Intent b=app.registerReceiver(null,new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
            if(b!=null&&b.getBooleanExtra(BatteryManager.EXTRA_PRESENT,false)){
                int raw=b.getIntExtra(BatteryManager.EXTRA_TEMPERATURE,Integer.MIN_VALUE);if(raw!=Integer.MIN_VALUE)bt=raw/10f;
                volts=b.getIntExtra(BatteryManager.EXTRA_VOLTAGE,Integer.MIN_VALUE);
                BatteryManager bm=(BatteryManager)app.getSystemService(Context.BATTERY_SERVICE);
                if(bm!=null){int ua=bm.getIntProperty(BatteryManager.BATTERY_PROPERTY_CURRENT_NOW);if(ua!=Integer.MIN_VALUE)current=ua/1000;}
            }
            int thermal=-1;
            if(android.os.Build.VERSION.SDK_INT>=29){try{android.os.PowerManager pm=(android.os.PowerManager)app.getSystemService(Context.POWER_SERVICE);if(pm!=null)thermal=pm.getCurrentThermalStatus();}catch(RuntimeException ignored){}}
            Native.fahrtDevice(temp,bt,current,volts,freq,maxFreq,thermal);
            summary=Native.fahrtSummary();
            if(SystemClock.elapsedRealtime()-lastSave>=60000)save();
        }catch(RuntimeException ignored){}finally{worker.postDelayed(this,10000);}
    }};
    private synchronized void save(){
        String lines=Native.fahrtFinish();lastSave=SystemClock.elapsedRealtime();if(lines==null||lines.isEmpty())return;
        try{dir.mkdirs();FahrtRing.append(new File(dir,"messung.jsonl"),lines);}catch(IOException ignored){}
    }
    static String describe(){Fahrt3d f=instance;return f==null?"3D-Messung nicht verfügbar":f.summary;}
    static String raw(){Fahrt3d f=instance;if(f==null)return "";synchronized(f){return FahrtRing.read(new File(f.dir,"messung.jsonl"));}}
    static void show(Context c){
        init(c);LinearLayout box=new LinearLayout(c);box.setOrientation(LinearLayout.VERTICAL);box.setPadding(24,16,24,16);
        CheckBox on=new CheckBox(c);on.setText("3D-Fahrt und Gebäude auf der Karte (lädt Kartenausschnitte von OpenFreeMap)");on.setChecked(FahrtOption.enabled(Prefs.get(c)));
        on.setOnCheckedChangeListener((b,v)->{Prefs.get(c).edit().putBoolean(PREF,v).apply();prefs();});box.addView(on);
        TextView info=new TextView(c);info.setText("Kachelabrufe teilen OpenFreeMap die ungefähre Gegend mit (Stufe z14, für die weit herausgezoomte Karte z12). Die Karte nutzt dieselben Ausschnitte und lädt fehlende, solange sie zu sehen ist; wird sie verschoben, betrifft der Abruf die Gegend des gewählten Ausschnitts. Abgeschaltet lädt nichts mehr nach; Karte und 3D-Fenster zeigen dann, was schon geladen wurde. Standard: an; hier jederzeit abschaltbar. Cache: höchstens 64 MiB im App-Speicher.\n\n"+describe()+"\n\nMessung lokal ohne Positionen: höchstens 1 MiB. Export über den vorhandenen geschützten Diagnosedienst: /fahrt3d/messung.jsonl.\nWärmeschutz pausiert die volle 3D-Ansicht ab 85 °C bis 78 °C (vorläufige Schwellen); das Fenster zeigt solange die Karte von oben.\n\nOpenFreeMap · © OpenMapTiles · © OpenStreetMap contributors · ODbL 1.0");box.addView(info);
        ScrollView scroll=new ScrollView(c);scroll.addView(box);
        Fenster.merke(new AlertDialog.Builder(c).setTitle("3D-Fahrt und Messung").setView(scroll).setPositiveButton("Schließen",null).setNeutralButton("Lizenzen",(d,w)->licenses(c)).show());
    }
    private static void licenses(Context c){StringBuilder s=new StringBuilder();for(String name:new String[]{"LICENSE","NOTICE","LICENSES.md","third_party/musl_math/COPYRIGHT","third_party/xegtao/LICENSE","third_party/threejs/LICENSE"}){
        try(InputStream in=c.getAssets().open("lizenzen/kern/"+name);ByteArrayOutputStream out=new ByteArrayOutputStream()){byte[] b=new byte[8192];int n;while((n=in.read(b))!=-1)out.write(b,0,n);s.append(name).append('\n').append(new String(out.toByteArray(),StandardCharsets.UTF_8)).append("\n\n");}catch(IOException e){s.append("Lizenzdatei nicht verfügbar\n");}}
        TextView t=new TextView(c);t.setText(s);t.setPadding(24,16,24,16);ScrollView v=new ScrollView(c);v.addView(t);Fenster.merke(new AlertDialog.Builder(c).setTitle("Kern und Drittanteile").setView(v).setPositiveButton("Schließen",null).show());
    }
}
