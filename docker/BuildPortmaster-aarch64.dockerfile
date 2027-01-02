FROM ghcr.io/monkeyx-net/portmaster-build-templates/portmaster-builder:aarch64-latest

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential ca-certificates ccache gcc-10 g++-10 git innoextract unshield xz-utils \
        libbz2-dev libicu-dev libluajit-5.1-dev liblzma-dev libminizip-dev \
        libsdl2-dev libsdl2-image-dev libsdl2-mixer-dev libsdl2-ttf-dev \
        libsquish-dev libsqlite3-dev ninja-build zlib1g-dev \
    && rm -rf /var/lib/apt/lists/*

ENV CC=gcc-10
ENV CXX=g++-10

RUN mkdir -p /opt/vcmi-licenses

ARG FFMPEG_VERSION=4.4.9
ADD https://ffmpeg.org/releases/ffmpeg-${FFMPEG_VERSION}.tar.xz /tmp/ffmpeg.tar.xz

# Disable autodetection to keep FFmpeg independent of the builder's desktop graphics stack.
RUN mkdir /tmp/ffmpeg \
    && tar -xJf /tmp/ffmpeg.tar.xz -C /tmp/ffmpeg --strip-components=1 \
    && cd /tmp/ffmpeg \
    && ./configure \
        --prefix=/opt/vcmi-ffmpeg \
        --enable-shared \
        --disable-static \
        --disable-programs \
        --disable-doc \
        --disable-debug \
        --disable-autodetect \
        --enable-bzlib \
        --enable-lzma \
        --enable-zlib \
    && make -j"$(nproc)" \
    && make install \
    && install -m 644 COPYING.LGPLv2.1 /opt/vcmi-licenses/LICENSE.FFmpeg.txt \
    && rm -rf /tmp/ffmpeg /tmp/ffmpeg.tar.xz

ENV CMAKE_PREFIX_PATH=/opt/vcmi-ffmpeg
ENV PKG_CONFIG_PATH=/opt/vcmi-ffmpeg/lib/pkgconfig
ENV LD_LIBRARY_PATH=/opt/vcmi-ffmpeg/lib

ARG BOOST_VERSION=1.88.0
ARG BOOST_DIR=boost_1_88_0
ADD https://archives.boost.io/release/${BOOST_VERSION}/source/${BOOST_DIR}.tar.gz /tmp/boost.tar.gz

# The PortMaster base image versions are older than those required by VCMI.
RUN tar -xzf /tmp/boost.tar.gz -C /tmp \
    && cd "/tmp/${BOOST_DIR}" \
    && ./bootstrap.sh --prefix=/usr/local \
    && ./b2 -j"$(nproc)" toolset=gcc-10 cxxstd=20 link=shared runtime-link=shared threading=multi \
        --with-filesystem --with-iostreams --with-program_options install \
    && install -m 644 LICENSE_1_0.txt /opt/vcmi-licenses/LICENSE.Boost.txt \
    && rm -rf /tmp/boost.tar.gz "/tmp/${BOOST_DIR}"

ARG TBB_VERSION=2021.12.0
ADD https://github.com/oneapi-src/oneTBB/archive/refs/tags/v${TBB_VERSION}.tar.gz /tmp/tbb.tar.gz

RUN mkdir /tmp/tbb \
    && tar -xzf /tmp/tbb.tar.gz -C /tmp/tbb --strip-components=1 \
    && cmake -S /tmp/tbb -B /tmp/tbb/build -G Ninja \
        -DCMAKE_BUILD_TYPE=Release -DTBB_TEST=OFF -DCMAKE_INSTALL_PREFIX=/usr/local \
    && cmake --build /tmp/tbb/build --target install --parallel "$(nproc)" \
    && install -m 644 /tmp/tbb/LICENSE.txt /opt/vcmi-licenses/LICENSE.oneTBB.txt \
    && rm -rf /tmp/tbb /tmp/tbb.tar.gz \
    && ldconfig

WORKDIR /vcmi
CMD ["bash", "CI/build_portmaster.sh"]
