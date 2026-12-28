# Licenças de terceiros

- ReXGlue SDK/runtime: BSD-3-Clause (texto em REXGLUE-LICENSE.txt), com
  partes derivadas do Xenia (BSD-3-Clause).
- A ferramenta `rexglue` de codegen (só na máquina de build, não vai no APK)
  é GPL-2.0-or-later pelo disassembler PowerPC do GNU binutils.
- Dependências do runtime: maioria MIT/BSD/Zlib (SDL3 Zlib, glslang BSD-3);
  FFmpeg e libmspack LGPL-2.1, linkados estaticamente em rexkernel/
  rexfilesystem — código-fonte público no repositório do SDK, relink
  permitido. A tabela completa está em
  https://github.com/rexglue/rexglue-sdk/blob/v0.16.0/docs/site/pages/appendix/third-party.md
  e os textos acompanham o pacote do SDK em `licenses/` na instalação.
