# ==========================================
# 阶段 1：编译 MicroSOCKS + MicroHTTPCONNECT
# ==========================================
FROM alpine:latest AS builder

# 安装 C 语言编译环境
RUN apk add --no-cache build-base git

# 1) 编译 microsocks
RUN git clone https://github.com/rofl0r/microsocks.git /src && \
    cd /src && make

# 2) 编译 microhttpconnect (本仓库源码)
WORKDIR /build
COPY microhttpconnect.c /build/microhttpconnect.c
RUN gcc -Os -s -o /build/microhttpconnect /build/microhttpconnect.c

# ==========================================
# 阶段 2：极净运行环境
# ==========================================
FROM alpine:latest

# 仅安装必要的内核级 WireGuard 和网络控制工具 + tini(负责 reaping & 信号转发)
RUN apk add --no-cache wireguard-tools iptables iproute2 wget curl tini

# 打包二进制
COPY --from=builder /src/microsocks /usr/local/bin/microsocks
COPY --from=builder /build/microhttpconnect /usr/local/bin/microhttpconnect

WORKDIR /app
COPY entrypoint.sh .
RUN chmod +x entrypoint.sh

ENTRYPOINT ["/sbin/tini","--"]
CMD ["./entrypoint.sh"]
