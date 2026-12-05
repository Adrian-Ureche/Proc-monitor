FROM ubuntu:24.04 AS builder

RUN apt-get update && apt-get install -y --no-install-recommends \
    g++ \
    ca-certificates \
    curl \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY src/ ./src/

RUN mkdir -p third_party && \
    curl -sSL https://raw.githubusercontent.com/yhirose/cpp-httplib/master/httplib.h -o third_party/httplib.h && \
    curl -sSL https://raw.githubusercontent.com/nlohmann/json/v3.11.3/single_include/nlohmann/json.hpp -o third_party/json.hpp

RUN g++ -std=c++17 -O2 -pthread -Ithird_party -Ithird_party/nlohmann src/main.cpp -o proc-monitor

FROM ubuntu:24.04
RUN apt-get update && apt-get install -y --no-install-recommends \
    libstdc++6 \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY --from=builder /app/proc-monitor /app/proc-monitor

EXPOSE 8080
ENTRYPOINT ["/app/proc-monitor"]