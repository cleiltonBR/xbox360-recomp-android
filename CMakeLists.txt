cmake_minimum_required(VERSION 3.25)
project(xbox360_recomp_android VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# SDK ReXGlue já compilado para Android (ver .github/workflows/marco0.yml).
# Sem rexglue_project/codegen: o Marco 0 não tem jogo nenhum.
find_package(rexglue REQUIRED)

add_library(marco0 SHARED src/main.cpp)
target_link_libraries(marco0 PRIVATE rex::sdk)
if(TARGET SDL3::SDL3-shared)
  # SDL_GetAndroidJNIEnv/SDL_GetAndroidActivity p/ o botão Compartilhar log.
  target_link_libraries(marco0 PRIVATE SDL3::SDL3-shared)
endif()
rexglue_configure_target(marco0)

if(ANDROID)
  rexglue_add_android_apk(
    marco0_android
    TARGET marco0
    PACKAGE br.cleilton.xbox360recomp
    LABEL "Xbox 360 Recomp — Marco 0")
endif()
