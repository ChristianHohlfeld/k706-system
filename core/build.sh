#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"; T=/home/chris/k706-fix-20261226/tools
export JAVA_HOME=$(ls -d "$T"/dl-jdk/jdk-17*) ; export PATH=$JAVA_HOME/bin:$PATH
BT=$T/dl-bt/android-14; AJ=$T/dl-plat/android-10/android.jar
rm -rf build; mkdir -p build/cls
javac -encoding UTF-8 -Xlint:-options -source 8 -target 8 -bootclasspath "$AJ":"$BT/core-lambda-stubs.jar" -d build/cls src/local/k706/guard/*.java
"$BT/d8" --release --min-api 28 --lib "$AJ" --output build $(find build/cls -name '*.class')
"$BT/aapt2" link -o build/u.apk -I "$AJ" --manifest AndroidManifest.xml
python3 -I -c "import zipfile;z=zipfile.ZipFile(\"build/u.apk\",\"a\",zipfile.ZIP_DEFLATED);z.write(\"build/classes.dex\",\"classes.dex\");z.close()"
# v2.6: nativer Kern (libk706.so, arm64-v8a + armeabi-v7a) aus core/native/src – nie vorgebaut im Repo
NDK=${ANDROID_NDK:-$(cd .. && cd .. && pwd)/tools/android-ndk-r27c}
bash ../ops/build-native.sh "$NDK" build/native
python3 -I ../ops/apk-native.py build/u.apk build/native
"$BT/zipalign" -p -f 4 build/u.apk build/a.apk
[ -f guard.jks ] || keytool -genkeypair -keystore guard.jks -storepass k706guard -keypass k706guard -alias g -keyalg RSA -keysize 2048 -validity 10000 -dname CN=k706guard 2>/dev/null
"$BT/apksigner" sign --ks guard.jks --ks-pass pass:k706guard --out k706-core.apk build/a.apk
"$BT/apksigner" verify k706-core.apk && ls -l k706-core.apk
