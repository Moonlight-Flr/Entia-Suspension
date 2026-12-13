# Suspensión — extensión para Entia
# © 2026 Moonlight
# SPDX-License-Identifier: MIT

cmake_minimum_required(VERSION 3.20)
project(EntiaSuspension C)

set(CMAKE_C_STANDARD 11)

# La extensión: una biblioteca llamada exactamente "extension" (extension.dll / extension.so).
# Al compilar queda en build/extension.dll; se instala a mano (ver README.md)
add_library(extension SHARED src/suspension.c src/gifanim.c src/gifdecode.c)
set_target_properties(extension PROPERTIES
    PREFIX ""
    OUTPUT_NAME "extension"
    C_VISIBILITY_PRESET hidden)
target_compile_options(extension PRIVATE -Wall -Wextra)

if(WIN32)
    target_link_libraries(extension PRIVATE user32 gdi32 comdlg32)   # comdlg32: ventana para elegir el GIF
    target_link_options(extension PRIVATE -static-libgcc)   # sin depender de otras .dll
else()
    target_link_libraries(extension PRIVATE m)
endif()

# Versión final (variante Release): sin la información de depuración dentro de la .dll
if(MINGW)
    target_link_options(extension PRIVATE "$<$<CONFIG:Release>:-s>")
endif()
