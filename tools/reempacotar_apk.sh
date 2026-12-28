#!/usr/bin/env bash
# Reempacota o APK gerado pelo rexglue_add_android_apk com:
#   - versionCode/versionName reais (o SDK nao aceita; sem eles o Android
#     nao reconhece atualizacao);
#   - assinatura com a chave fixa do projeto (o SDK gera chave debug nova a
#     cada build limpo; assinatura diferente = Android recusa instalar
#     por cima). Com a mesma chave sempre, toda versao futura instala por
#     cima preservando os dados do app.
#
# Uso:
#   reempacotar_apk.sh <apk-entrada> <apk-saida> <versionCode> <versionName>
#
# Ambiente:
#   ANDROID_HOME   SDK do Android (platforms/android-34, build-tools/34.0.0)
#   JAVA_HOME      JDK 17 (jar); apksigner usa o java do PATH/JAVA_HOME
#   KEYSTORE_B64   keystore fixo em base64 (padrao: android/assinatura-fixa.keystore.b64)
set -euo pipefail

ENTRADA="$1"; SAIDA="$2"; VERSION_CODE="$3"; VERSION_NAME="$4"
RAIZ="$(cd "$(dirname "$0")/.." && pwd)"
KEYSTORE_B64="${KEYSTORE_B64:-$RAIZ/android/assinatura-fixa.keystore.b64}"
BT="$ANDROID_HOME/build-tools/34.0.0"
ANDROID_JAR="$ANDROID_HOME/platforms/android-34/android.jar"
JAR="${JAVA_HOME:+$JAVA_HOME/bin/}jar"

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

# Conteudo do APK do SDK: classes.dex + lib/<abi>/*.so (sem assinatura antiga).
mkdir -p "$TMP/stage"
(cd "$TMP/stage" && unzip -q "$ENTRADA" 'classes.dex' 'lib/*')
test -f "$TMP/stage/classes.dex"
ls "$TMP/stage/lib/arm64-v8a/"*.so >/dev/null

# Manifest nosso (espelho do template do SDK) com versao injetada.
"$BT/aapt2" link -I "$ANDROID_JAR" \
  --manifest "$RAIZ/android/AndroidManifest.xml" \
  --min-sdk-version 34 --target-sdk-version 34 \
  --version-code "$VERSION_CODE" --version-name "$VERSION_NAME" \
  -o "$TMP/unaligned.apk"
"$JAR" --update --no-manifest --file "$TMP/unaligned.apk" \
  -C "$TMP/stage" classes.dex -C "$TMP/stage" lib
"$BT/zipalign" -f -p 4 "$TMP/unaligned.apk" "$TMP/aligned.apk"

base64 -d "$KEYSTORE_B64" > "$TMP/assinatura-fixa.keystore"
"$BT/apksigner" sign \
  --ks "$TMP/assinatura-fixa.keystore" \
  --ks-pass pass:android --key-pass pass:android \
  --ks-key-alias androiddebugkey \
  --out "$SAIDA" "$TMP/aligned.apk"

# Verificacao: assinatura valida + hash do certificado no log (conferencia
# futura: tem que ser o mesmo em todo build).
"$BT/apksigner" verify --verbose --print-certs "$SAIDA"
"$BT/zipalign" -c -p 4 "$SAIDA"
"$BT/aapt2" dump badging "$SAIDA" | head -3
ls -lh "$SAIDA"
