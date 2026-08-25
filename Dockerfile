# Multi-stage build: compile in one stage, run in minimal stage

# Stage 1: Build
FROM ubuntu:22.04 AS builder

RUN apt-get update && apt-get install -y \
    build-essential \
    cmake \
    g++ \
    git \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /build

COPY . .

RUN mkdir -p build && cd build && \
    cmake .. && \
    make -j4

# Stage 2: Runtime (minimal image)
FROM debian:bookworm-slim

RUN apt-get update && apt-get install -y \
    ca-certificates \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app

# Copy compiled binary from builder
COPY --from=builder /build/build/redis-clone /app/redis-clone

# Create volume for AOF persistence
VOLUME ["/app/data"]

WORKDIR /app/data

# Default: run as master on port 6379
EXPOSE 6379

# Allow environment variable override for replication
ENV REDIS_PORT=6379
ENV REDIS_REPLICAOF=""

# Start script
ENTRYPOINT ["/bin/sh", "-c"]
CMD ["exec /app/redis-clone ${REDIS_REPLICAOF:+-replicaof ${REDIS_REPLICAOF}} -port ${REDIS_PORT}"]
