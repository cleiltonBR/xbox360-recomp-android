# Xbox 360 Recomp — Android

Recompilação estática de jogos de Xbox 360 para Android ARM64, sobre o
[ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) 0.16.0 (BSD-3-Clause;
licenças em `licenses/`). Projeto de Cleilton (cleiltonBR).

**Sem dados de jogo neste repositório** — nenhum XEX, ISO ou asset. Quando um
jogo entrar, será a cópia do dono, importada no aparelho.

## Marco 0 — prova da toolchain (v0.1.0)

APK debug sem jogo que prova o caminho inteiro no aparelho: SDK compilado para
`android-arm64` (API 34+, Vulkan), app mínimo sobre `rex::app::App`, janela
SDL3, driver gráfico Xenos→Vulkan e overlay desenhando.

Regra do projeto: **o veredito aparece na tela**, em PT-BR, legível numa foto
só (checklist das etapas + quadros/fps), e o **log sai num toque** — botão
*Compartilhar log* — ou fica em
`Android/data/br.cleilton.xbox360recomp/files/marco0-log.txt`, visível no
gerenciador de arquivos mesmo se o app fechar antes de desenhar. Sem adb,
sem caçar pasta, um teste só decide.

### Teste (1 minuto)
1. Instale `Xbox360Recomp-Marco0-v0.1.0.apk` (Android 14+).
2. Abra **Xbox 360 Recomp — Marco 0** (paisagem).
3. Deu certo: tela verde **"MARCO 0: OK"** com checklist e fps.
   Fechou/tela preta: o log já está no arquivo acima; se a tela abriu,
   *Compartilhar log* manda ele direto.

## Build
GitHub Actions (`.github/workflows/marco0.yml`): Ubuntu 24.04, Clang 20,
JDK 17, Android SDK 34, NDK r29 (Clang 21), SDK ReXGlue v0.16.0 preset
`android-arm64`, APK via `rexglue_add_android_apk` (assinatura debug, como o
SDK entrega).
