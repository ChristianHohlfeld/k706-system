#!/bin/bash
# Offline Canvas asset-loader test. Rendering stubs record calls; no Android/GPU claims.
set -euo pipefail
cd "$(dirname "$0")/../../.."
w=$(mktemp -d)
trap 'rm -rf "$w"' EXIT
mkdir -p "$w/android/graphics" "$w/android/util" "$w/local/k706/guard" "$w/cls"
cat > "$w/android/graphics/Bitmap.java" <<'JAVA'
package android.graphics;
public class Bitmap {
 public enum Config { ARGB_8888 }
 public static volatile int uiDecodes;
 public final int w,h;
 private Bitmap(int w,int h){this.w=w;this.h=h;}
 public static Bitmap createBitmap(int[] p,int w,int h,Config c){if(!Thread.currentThread().getName().equals("K706-Cockpit-Assets"))uiDecodes++;return new Bitmap(w,h);}
 public void recycle(){}
}
JAVA
cat > "$w/android/graphics/Paint.java" <<'JAVA'
package android.graphics;
public class Paint {
 public static final int ANTI_ALIAS_FLAG=1,FILTER_BITMAP_FLAG=2;
 public enum Align { LEFT,CENTER,RIGHT }
 public Paint(int f){} public void setColor(int c){} public void setColorFilter(PorterDuffColorFilter c){}
 public void setTextSize(float s){} public void setTextAlign(Align a){} public void setStrokeWidth(float w){}
}
JAVA
cat > "$w/android/graphics/Canvas.java" <<'JAVA'
package android.graphics;
public class Canvas {
 public final java.util.List<String> texts=new java.util.ArrayList<>();
 public int lines,rects;
 public void drawRect(float a,float b,float c,float d,Paint p){rects++;} public void drawCircle(float x,float y,float r,Paint p){}
 public void drawLine(float a,float b,float c,float d,Paint p){lines++;}
 public void drawBitmap(Bitmap b,float x,float y,Paint p){} public void drawBitmap(Bitmap b,Rect s,RectF d,Paint p){}
 public void drawText(String t,float x,float y,Paint p){texts.add(t);}
 public void save(){} public void restore(){} public void scale(float x,float y){}
}
JAVA
cat > "$w/android/graphics/Rect.java" <<'JAVA'
package android.graphics;
public class Rect {public void set(int l,int t,int r,int b){}}
JAVA
cat > "$w/android/graphics/RectF.java" <<'JAVA'
package android.graphics;
public class RectF {public void set(float l,float t,float r,float b){}}
JAVA
cat > "$w/android/graphics/PorterDuff.java" <<'JAVA'
package android.graphics;
public class PorterDuff {public enum Mode {MULTIPLY}}
JAVA
cat > "$w/android/graphics/PorterDuffColorFilter.java" <<'JAVA'
package android.graphics;
public class PorterDuffColorFilter {public PorterDuffColorFilter(int c,PorterDuff.Mode m){}}
JAVA
cat > "$w/android/util/Base64.java" <<'JAVA'
package android.util;
public class Base64 {
 public static final int DEFAULT=0;
 public static final java.util.concurrent.CountDownLatch release=new java.util.concurrent.CountDownLatch(1);
 public static byte[] decode(String s,int f){try{release.await();}catch(InterruptedException e){throw new RuntimeException(e);}return java.util.Base64.getDecoder().decode(s);}
}
JAVA
javac -J-XX:ActiveProcessorCount=1 -encoding UTF-8 -d "$w/cls" "$w"/android/graphics/*.java "$w"/android/util/*.java core/src/local/k706/guard/AstraData*.java core/src/local/k706/guard/AstraMetrics.java core/src/local/k706/guard/AstraLayout.java core/src/local/k706/guard/AstraFallback.java core/test/fallback221/FallbackTest.java
timeout 60s java -XX:ActiveProcessorCount=1 -cp "$w/cls" local.k706.guard.FallbackTest
