#!/usr/bin/env bash

RELEASE_TAG="2026-12-14"
FILENAME="$1.txz"
DOWNLOAD_URL="https://github.com/vcmi/vcmi-dependencies/releases/download/$RELEASE_TAG/$FILENAME"

downloadedFile="$RUNNER_TEMP/$FILENAME"
curl --proto =https -fL --retry 3 -o "$downloadedFile" "$DOWNLOAD_URL"
conan cache restore "$downloadedFile"
