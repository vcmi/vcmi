FROM ubuntu:noble
WORKDIR /usr/local/app

RUN apt-get update && apt-get install -y openjdk-17-jdk python3 pipx cmake ccache ninja-build wget git xz-utils

ENV PIPX_HOME="/opt/pipx"
ENV PIPX_BIN_DIR="/usr/local/bin"
ENV PIPX_MAN_DIR="/usr/local/share/man"
RUN pipx install 'conan'
RUN pipx install 'sdkmanager'
RUN pipx install 'aqtinstall'

RUN conan profile detect

ENV DEPS="dependencies-android-arm64-v8a.txz"
COPY CI/install_conan_dependencies.sh CI/install_conan_dependencies.sh
RUN DEPS_VERSION=$(grep --max-count=1 '^RELEASE_TAG=' CI/install_conan_dependencies.sh | cut -d'"' -f2) && \
    echo "Using DEPS_VERSION=$DEPS_VERSION" && \
    wget --https-only --max-redirect=20 https://github.com/vcmi/vcmi-dependencies/releases/download/$DEPS_VERSION/$DEPS

RUN conan cache restore $DEPS
RUN rm $DEPS

ENV JAVA_HOME="/usr/lib/jvm/java-17-openjdk-amd64"
ENV ANDROID_HOME="/usr/lib/android-sdk"
ENV GRADLE_USER_HOME="/vcmi/.cache/gradle"
ENV NDK_VERSION="29.0.14206865"
ENV CMAKE_PRESET="android-conan-ninja-release"

COPY CMakeLists.txt CMakeLists.txt
RUN SDK_VERSION=$(grep -F --max-count=1 'set(ANDROID_TARGET_SDK_VERSION "' CMakeLists.txt | cut -d'"' -f2) && \
    sdkmanager --install "platform-tools" "platforms;android-$SDK_VERSION" "ndk;$NDK_VERSION"
RUN yes | sdkmanager --licenses

ENV QT_VERSION 6.12.1
ENV QT_PATH ~/qt
ENV QT_TARGET_ARCH android_arm64_v8a
RUN aqt install-qt -O $QT_PATH --autodesktop \
    all_os android $QT_VERSION $QT_TARGET_ARCH \
    --archives qtbase qtdeclarative qtsvg qttools qttranslations icu

CMD ["sh", "-c", " \
    # switch to mounted dir
    cd /vcmi ; \
    # generate CMake toolchain
    conan install . \
        --output-folder=conan-generated \
        --build=never \
        --profile=dependencies/conan_profiles/android-64 \
        --profile=dependencies/conan_profiles/base/android-system \
        --options='&:qt_version=None' \
        -c tools.android:ndk_path=$ANDROID_HOME/ndk/$NDK_VERSION && \
    # build
    cmake --preset $CMAKE_PRESET \
        -D ANDROID_GRADLE_PROPERTIES=$(python3 CI/android/gradle_daily_props.py) \
        -D CMAKE_PREFIX_PATH=$QT_PATH/$QT_VERSION/$QT_TARGET_ARCH \
        -D QT_HOST_PATH=$QT_PATH/$QT_VERSION/gcc_64 && \
    cmake --build --preset $CMAKE_PRESET && \
    cmake --build out/build/$CMAKE_PRESET --target build_apk \
"]
