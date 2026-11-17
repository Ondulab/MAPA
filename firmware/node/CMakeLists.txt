# MAPA — firmware nœud (ESP-IDF 5.5)
cmake_minimum_required(VERSION 3.16)

# Version du firmware (remontée dans /mapa/hello)
set(PROJECT_VER "0.2.5")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(mapa_node)
