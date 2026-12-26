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
"$BT/zipalign" -f 4 build/u.apk build/a.apk
[ -f guard.jks ] || keytool -genkeypair -keystore guard.jks -storepass k706guard -keypass k706guard -alias g -keyalg RSA -keysize 2048 -validity 10000 -dname CN=k706guard 2>/dev/null
"$BT/apksigner" sign --ks guard.jks --ks-pass pass:k706guard --out k706-core.apk build/a.apk
"$BT/apksigner" verify k706-core.apk && ls -l k706-core.apk
