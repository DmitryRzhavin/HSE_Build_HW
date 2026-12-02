FROM ghcr.io/userver-framework/ubuntu-22.04-userver-pg:latest

RUN apt-get update \
    && apt-get install -y --no-install-recommends libzip-dev pkg-config \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY CMakeLists.txt ./
COPY src ./src
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
    && cmake --build build -j2

COPY configs/static_config.yaml /app/configs/static_config.yaml

ENTRYPOINT []
EXPOSE 8080
CMD ["/app/build/vyshbuild-analyze", "-c", "/app/configs/static_config.yaml"]
