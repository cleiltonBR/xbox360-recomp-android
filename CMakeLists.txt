cmake_minimum_required(VERSION 3.25)
project(xbox360_recomp_android VERSION 0.2.2 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# SDK ReXGlue já compilado para Android (ver .github/workflows/marco0.yml).
# Sem rexglue_project/codegen ainda: o Marco 1a só extrai o executável.
find_package(rexglue REQUIRED)

add_library(marco0 SHARED src/main.cpp)
target_link_libraries(marco0 PRIVATE rex::sdk)
if(TARGET SDL3::SDL3-shared)
  # SDL_ShowOpenFileDialog/SDL_IOFromFile (seletor SAF + content URI) e
  # SDL_GetAndroidJNIEnv/SDL_GetAndroidActivity (compartilhar log/ZIP).
  target_link_libraries(marco0 PRIVATE SDL3::SDL3-shared)
endif()
rexglue_configure_target(marco0)

if(ANDROID)
  rexglue_add_android_apk(
    marco0_android
    TARGET marco0
    PACKAGE br.cleilton.xbox360recomp
    LABEL "Xbox 360 Recomp - Extrator")
endif()
