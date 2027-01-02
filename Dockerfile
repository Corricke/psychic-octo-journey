# OctoOS in QEMU, with its screen on a web page. See "In a browser" in
# README.md; "docker compose up" builds and starts it.

FROM ubuntu:24.04 AS build
# The compiler is one for 32-bit x86, whatever this computer has.
RUN apt-get update -q && \
    apt-get install -qy --no-install-recommends gcc-i686-linux-gnu nasm \
        make dosfstools mtools && \
    cd /tmp && apt-get download -q novnc && dpkg-deb -x novnc_*.deb /novnc
WORKDIR /octoos
COPY Makefile README.md ./
COPY boot boot
COPY kernel kernel
COPY user user
COPY examples examples
COPY web web
COPY certificates certificates
RUN make -j4 CC=i686-linux-gnu-gcc LD=i686-linux-gnu-ld os.img

FROM ubuntu:24.04
RUN apt-get update -q && \
    apt-get install -qy --no-install-recommends qemu-system-x86 nginx \
        make mtools tzdata && \
    rm -rf /var/lib/apt/lists/*
# What "make disk" needs to bring an older disk up to date, and the page.
WORKDIR /octoos
COPY --from=build /octoos/os.img /octoos/Makefile /octoos/README.md ./
COPY --from=build /octoos/build/user/*.elf /octoos/build/user/*.html \
     build/user/
COPY --from=build /novnc/usr/share/novnc/core container/web/core/
COPY --from=build /novnc/usr/share/novnc/vendor container/web/vendor/
COPY --from=build /novnc/usr/share/doc/novnc/copyright container/web/
COPY examples examples
COPY web web
COPY versions.md5 ./
COPY certificates certificates
COPY container container
# Whoever fetched OctoOS may have a umask that lets nobody else read it.
RUN chmod -R a+rX Makefile README.md versions.md5 examples web certificates \
                  container && \
    ln -s /data/disk.img disk.img && install -d -o www-data /data
USER www-data
CMD ["container/start"]
