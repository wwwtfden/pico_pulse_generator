#!/bin/bash
rm -rf build/
mkdir build
cd build
export PICO_SDK_PATH=$PICO_SDK_PATH
cmake -G Unix\ Makefiles ..
make -j10