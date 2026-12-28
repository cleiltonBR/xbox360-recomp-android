# Xbox 360 Recomp — Android

Recompilação estática de jogos de Xbox 360 para Android ARM64, sobre o
[ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) (BSD-3-Clause;
licenças em `licenses/`). Projeto de Cleilton (cleiltonBR).

**Sem dados de jogo neste repositório** — nenhum XEX, ISO ou asset. Quando um
jogo entrar, será a cópia do dono, importada no aparelho.

Regra do projeto: **o veredito aparece na tela**, em PT-BR, legível numa foto
só, e o **log sai num toque** ou fica em
`Android/data/br.cleilton.xbox360recomp/files/`, visível no gerenciador de
arquivos. Sem adb, sem caçar pasta, um teste por marco decide.

## Marco 0 — prova da toolchain (v0.1.0, SDK 0.16.0) — PROVADO no aparelho

APK debug sem jogo que provou o caminho inteiro no aparelho (2026-12-27):
SDK `android-arm64` (API 34+, Vulkan), app sobre `rex::app::App`, janela
SDL3, driver Xenos→Vulkan, "MARCO 0: OK" na tela e log compartilhável.

## Marco 1a — extrator de executável (v0.2.2, SDK 0.16.1)

Primeiro alvo: **Enemy Front** (ISO do dono). O app extrai da ISO escolhida
no seletor do Android **somente** `default.xex` + módulos `*.xex`/`*.dll`,
sem copiar a ISO (parser XDVDFS/GDFX próprio, leitura aleatória via
content URI), para `executavel-xbox360.zip` com botão *Compartilhar ZIP*.
Cada arquivo é nomeado na tela/log com tamanho e SHA-256; erros em PT-BR.
Os dados do jogo nunca saem do aparelho — o ZIP vai para repositório
privado do dono, onde o codegen do Marco 1 roda no GitHub Actions.

Teste de host do parser (imagem sintética, sem dado de jogo):
`g++ -std=c++17 -I src tests/host_test.cpp -o /tmp/host_test && /tmp/host_test`

### Teste (1 minuto)
1. **Uma vez só:** desinstale a versão antiga (até v0.2.1) e instale
   `Xbox360Recomp-Extrator-v0.2.2.apk` (Android 14+). A assinatura mudou
   para a chave fixa do projeto; da v0.2.2 em diante toda versão instala
   por cima, preservando os dados.
2. Abra **Xbox 360 Recomp - Extrator**, toque **Extrair executável da ISO**
   e escolha a ISO do Enemy Front.
3. Deu certo: tela nomeia `default.xex` (+ módulos) com tamanho/SHA-256 e
   "PRONTO"; toque **Compartilhar ZIP** e mande no chat do projeto.
   Erro: a tela/log diz o motivo em PT-BR; *Compartilhar log* manda direto.

## Build
GitHub Actions (`.github/workflows/marco0.yml`): Ubuntu 24.04, Clang 20,
JDK 17, Android SDK 34, NDK r29 (Clang 21), SDK ReXGlue v0.16.1 preset
`android-arm64`, APK via `rexglue_add_android_apk` e reempacotamento por
`tools/reempacotar_apk.sh`: `versionCode`/`versionName` reais (esquema
`maior*10000+menor*100+correcao`, ex. v0.2.2 = 202; subir a cada versão) e
assinatura com a **chave fixa do projeto**
(`android/assinatura-fixa.keystore.b64`, certificado SHA-256
`2069cf2977c21f8cc587f687b2b823802f34a4d8d50b7257fe9081934518c859`).
Sem isso o SDK gera chave debug nova a cada build e o Android recusa
instalar por cima. Tradeoff declarado: o repositório é público e a chave é
debug de app pessoal sem dados (o app já é `debuggable`); qualquer um pode
assinar um APK com a mesma identidade, então só instale builds vindos deste
projeto/chat.
