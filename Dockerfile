FROM alpine:latest

# Install toolchain
# linux-headers: required by picotool's whereami.c (#include <linux/limits.h>)
# on Alpine — without it the Docker firmware build dies during picotoolBuild.
RUN apk update && \
    apk upgrade && \
    apk add git \
            python3 \
            py3-pip \
            cmake \
            build-base \
            linux-headers \
            gcc-arm-none-eabi \
            g++-arm-none-eabi \
            ninja

ENV PICO_SDK_PATH=/home/dev/external/pico-sdk
