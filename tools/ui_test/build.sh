#!/bin/bash
# Compile les outils de test d'interface « sans souris » dans tools/ui_test/bin (clang des Command Line Tools suffit).
set -e
cd "$(dirname "$0")"
mkdir -p bin
clang -O1 -framework ApplicationServices -o bin/gax gax.c
clang -O1 -framework ApplicationServices -o bin/ginput ginput.c
clang -O1 -fobjc-arc -framework Cocoa -o bin/ghostcursor ghostcursor.m
clang -O1 -fobjc-arc -framework Cocoa -framework CoreGraphics -o bin/vdisplay vdisplay.m
echo "outils compilés dans $(pwd)/bin"
