FROM alpine:3.22 AS build

RUN apk add --no-cache bash build-base cmake file git linux-headers make \
    ninja perl py3-pip python3 && \
    python3 -m pip install --no-cache-dir --break-system-packages conan && \
    conan profile detect && \
    printf 'os:\n  Linux:\n    libc: [null, musl]\n' \
    > "$(conan config home)/settings_user.yml" && \
    printf 'os.libc=musl\n\n[platform_tool_requires]\ncmake/%s\n' \
    "$(cmake --version | head -n 1 | cut -d ' ' -f 3)" \
    >> "$(conan config home)/profiles/default"

ENV COMPILER=gcc
WORKDIR /usr/src/mrm

COPY conanfile.py ./
RUN conan install . --build=missing -s build_type=Release -of build/conan && \
    conan cache clean

COPY . .
RUN make test package && file build/mrm/mrm | grep -q 'statically linked'

FROM scratch AS package

COPY --from=build /usr/src/mrm/build/*.tar.gz /usr/src/mrm/build/*.zip /

FROM scratch

COPY --from=build /etc/ssl/certs/ca-certificates.crt /etc/ssl/cert.pem
COPY --from=build /usr/src/mrm/build/mrm/mrm /usr/local/bin/mrm

ENV HOME=/tmp
WORKDIR /repos

ENTRYPOINT ["/usr/local/bin/mrm"]
