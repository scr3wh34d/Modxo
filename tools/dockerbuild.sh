#!/bin/sh

WORKING_DIR=$(pwd)
BUILD_DIR=$(pwd)/build_docker
OUT_DIR=$(pwd)/out

mkdir -p "$BUILD_DIR"
rm -rf "$BUILD_DIR/*"
mkdir -p "$OUT_DIR"

cd "$BUILD_DIR"
# Quote pinout/build-type so empty env vars do not break cmake argv parsing.
CMAKE_OUTPUT=$(cmake -DMODXO_PINOUT="${MODXO_PINOUT}" -DCMAKE_BUILD_TYPE="${BUILD_TYPE}" .. 2>&1 | tee /dev/tty)
BOARD=$(echo "$CMAKE_OUTPUT" | sed -n 's/^-- Building for \([^ .]*\)\.$/\1/p')

# Quote CLEAN — unquoted empty CLEAN makes `[ == y ]` a shell syntax error.
if [ "${CLEAN}" = "y" ]; then
    make clean
fi

make -j
if [ $? -ne 0 ]; then
    echo "Build failed"
    exit 1
fi

mv "${BUILD_DIR}/modxo_${BOARD}.bin" "${OUT_DIR}/" && \
mv "${BUILD_DIR}/modxo_${BOARD}.uf2" "${OUT_DIR}/" && \
mv "${BUILD_DIR}/modxo_${BOARD}.elf" "${OUT_DIR}/" && \
echo "Build successful. Files are in ${OUT_DIR}" || \
echo "Build failed"

