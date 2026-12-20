FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends \
      g++-mingw-w64-x86-64-posix gcc-mingw-w64-x86-64-posix binutils-mingw-w64-x86-64 \
      cmake ninja-build make python3 python3-pip python3-venv file binutils xxd \
    && rm -rf /var/lib/apt/lists/*
RUN python3 -m venv /opt/re && /opt/re/bin/pip install --no-cache-dir capstone==5.0.1 pefile==2023.2.7 numpy==1.26.4
ENV PATH=/opt/re/bin:$PATH
WORKDIR /work
