#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
export JAVA_HOME=$(ls -d "$PWD"/../tools/dl-jdk/jdk-17*) ; export PATH=$JAVA_HOME/bin:$PATH
BT=$PWD/../tools/dl-bt/android-14; AJ=$PWD/../tools/dl-plat/android-10/android.jar
rm -rf build; mkdir -p build/cls
javac -Xlint:-options -source 8 -target 8 -bootclasspath "$AJ":"$BT/core-lambda-stubs.jar" -d build/cls src/local/k706/guard/*.java
"$BT/d8" --release --min-api 28 --lib "$AJ" --output build $(find build/cls -name '*.class')
"$BT/aapt2" link -o build/u.apk -I "$AJ" --manifest AndroidManifest.xml
python3 -I -c "import zipfile;z=zipfile.ZipFile(\"build/u.apk\",\"a\",zipfile.ZIP_DEFLATED);z.write(\"build/classes.dex\",\"classes.dex\");z.close()"
"$BT/zipalign" -f 4 build/u.apk build/a.apk
[ -f guard.jks ] || keytool -genkeypair -keystore guard.jks -storepass k706guard -keypass k706guard -alias g -keyalg RSA -keysize 2048 -validity 10000 -dname CN=k706guard 2>/dev/null
"$BT/apksigner" sign --ks guard.jks --ks-pass pass:k706guard --out k706-guard.apk build/a.apk
"$BT/apksigner" verify k706-guard.apk && ls -l k706-guard.apk
