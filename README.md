# MicroWARP 🚀

[![Docker Pulls](https://img.shields.io/badge/docker-ready-blue.svg)](https://github.com/ccbkkb/MicroWARP/packages)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](https://opensource.org/licenses/MIT)

> *请严格遵守您所在国家和地区的法律法规。任何因违法违规使用本项目而引发的法律纠纷或后果，均与本项目及作者无关。*
> 
> *Please strictly comply with the laws and regulations of your country and region. Any legal disputes or consequences arising from illegal use of this project have nothing to do with this project and its authors.*

[English](#english) |[中文说明](#chinese)

### 📊 Performance Comparison

Here is a real-world performance test on a 1C1G (1 vCPU, 1GB RAM) VPS, comparing MicroWARP with the widely used `caomingjun/warp`.

以下是在 1C1G 服务器上的真实运行数据截图对比：

| Metric (指标) | `caomingjun/warp` (Official Daemon) | 🚀 `MicroWARP` (Pure C + Kernel approach) | Improvement (提升) |
| :--- | :--- | :--- | :--- |
| **Image Size**<br>(Docker 镜像体积) | 201 MB | **9.08 MB** | 📉 **-95%** |
| **RAM Usage**<br>(日常内存占用) | ~150 MB | **800 KiB** (< 1MB) | 📉 **-99.4%** |
| **CPU Overhead**<br>(高并发 CPU 损耗) | High (Userspace App) | **~0.25%** (Kernel Space) | ⚡ **Near Zero** |
| **Core Engine**<br>(底层核心引擎) | Cloudflare `warp-cli` (Rust) | Linux `wg0` + Pure C `microsocks` | 🛠️ **Minimalist** |

> **🔥 Real `docker stats` output:**
> ```text
> CONTAINER ID   NAME       CPU %     MEM USAGE / LIMIT     MEM %     NET I/O           BLOCK I/O
> 2fa58f84c517   warp       0.25%     800KiB / 967.4MiB     0.08%     48.8MB / 39.1MB   238kB / 36.9kB
> ```
> *Yes, you read that right. It processed ~90MB of traffic using only **800 KB** of RAM!* *是的，你没看错。它仅使用了 **800 KB** 的内存，就处理了约 90 MB 的流量！*

---

<a name="english"></a>
## 🇬🇧 English

A minimalist, high-performance Cloudflare WARP SOCKS5 proxy in Docker. 
Designed as a lightweight drop-in replacement for standard WARP proxy images (e.g., `caomingjun/warp`).

### 🌟 Why MicroWARP?

Many popular WARP Docker images rely on the official Cloudflare `warp-cli` daemon. This approach typically results in significant memory usage (often **150MB+**) and potential process overhead under high concurrency.

**MicroWARP** is built differently:
1. **Kernel-Level WireGuard**: Instead of the userspace client, it leverages the native Linux `wg0` interface for near-zero CPU overhead.
2. **MicroSOCKS Engine**: Uses a pure C-based `microsocks` server to minimize resource consumption.
3. **Minimal Memory Footprint**: Runs smoothly on **< 5MB RAM** (often ~800KB). Highly optimized for resource-constrained environments (e.g., 1C1G VPS).
4. **Seamless Tailscale Integration**: Natively resolves asymmetric routing blackholes, fully compatible with Tailnet inbound connections.
5. **Multi-Arch**: Native support for `amd64` and `arm64`.

### 🎯 Use Cases
*   **API Routing**: Route crawlers or AI API gateways (like Grok, ChatGPT) through MicroWARP to leverage high-trust Cloudflare IPs.
*   **Outbound Privacy**: Obfuscate your server's real IP by using WARP as your default egress network to prevent direct traceback.
*   **Sidecar Proxy**: Perfectly designed as an ultra-lightweight Docker Sidecar network gateway.

### 📦 Quick Start

> Note: This fork (Aloira-ai) adds an **optional built-in HTTP CONNECT proxy** in addition to SOCKS5.
> If you only need the original upstream SOCKS5 image, use `ghcr.io/ccbkkb/microwarp:latest`.

Map port `1080` and grant `NET_ADMIN` privileges. Create a `docker-compose.yml`:

```yaml
services:
  microwarp:
    image: ghcr.io/aloira-ai/microwarp:latest
    container_name: microwarp
    restart: always
    ports:
      - "127.0.0.1:1080:1080"   # SOCKS5
      - "127.0.0.1:8080:8080"   # HTTP CONNECT (optional)
    cap_add:
      - NET_ADMIN
      - SYS_MODULE
    sysctls:
      - net.ipv4.conf.all.src_valid_mark=1
    environment:
      # Enable HTTP CONNECT (optional)
      - HTTP_ENABLE=1
      - HTTP_BIND_ADDR=0.0.0.0
      - HTTP_BIND_PORT=8080
      - HTTP_AUTH_MODE=token
      - HTTP_TOKEN=change_me
    volumes:
      - warp-data:/etc/wireguard # Keep account data to avoid rate limits

volumes:
  warp-data:
```

Run the container:
```bash
docker compose up -d
```

Quick HTTP CONNECT test (token auth):
```bash
# should return your egress IP (through WARP once wg0 is up)
curl --proxy http://127.0.0.1:8080 \
  --proxy-header "Proxy-Authorization: MicroWARP change_me" \
  https://ipinfo.io/ip

# wrong token should get 407
curl -i --proxy http://127.0.0.1:8080 \
  --proxy-header "Proxy-Authorization: MicroWARP wrong" \
  https://ipinfo.io/ip | head
```

### ⚙️ Advanced Configurations

MicroWARP supports environment variables to customize your setup:

```yaml
    environment:
      # SOCKS5
      - BIND_ADDR=0.0.0.0     # Bind address
      - BIND_PORT=1080        # Custom SOCKS5 port
      - SOCKS_USER=admin      # Enable authentication
      - SOCKS_PASS=123456     # Auth password

      # HTTP CONNECT Proxy (optional)
      # Enable: set HTTP_ENABLE=1
      # Auth (custom):
      #   token:  Proxy-Authorization: MicroWARP <token>  OR  X-MicroWARP-Token: <token>
      #   basic:  Proxy-Authorization: Basic <base64(user:pass)>
      #   both:   accept either
      - HTTP_ENABLE=1
      - HTTP_BIND_ADDR=0.0.0.0
      - HTTP_BIND_PORT=8080
      - HTTP_AUTH_MODE=token
      - HTTP_TOKEN=change_me

      # ⚠️ Port Hopping (Mitigating Datacenter QoS):
      # If your VPS is in a datacenter (e.g., DMIT, AWS) where UDP 2408 is throttled or blocked,
      # use port 4500 (standard IPsec NAT-T) to bypass restrictive firewall rules.
      - ENDPOINT_IP=162.159.192.1:4500 
```

---

<a name="chinese"></a>
## 🇨🇳 中文说明

一个极简、高性能的 Cloudflare WARP SOCKS5 Docker 代理。
致力于为服务器提供极低资源占用的出口网络解耦方案。

### 🌟 为什么选择 MicroWARP？

市面上大多数 WARP 镜像（例如 `caomingjun/warp`）依赖于 Cloudflare 官方的 `warp-cli` 守护进程。这种方式通常会导致较高的内存占用（约 **150MB+**），且在高并发场景下存在一定的性能瓶颈。

**MicroWARP** 采用了不同的底层架构：
1. **内核级 WireGuard**：采用 Linux 原生内核态的 `wg0` 接口接管流量，CPU 损耗近乎为零。
2. **MicroSOCKS 引擎**：使用纯 C 语言编写的 `microsocks` 服务器，极大降低资源消耗。
3. **极低内存占用**：高并发下内存占用依然 **< 5MB**（实测常驻 800KB 左右），专为资源受限的云服务器环境打造。
4. **原生兼容 Tailscale**：智能保留回程路由，解决全局接管导致的非对称路由黑洞，兼容异地组网直连。
5. **多架构支持**：原生支持 `amd64` 和 `arm64`（兼容 ARM 架构机器）。

### 🎯 典型应用场景
**⚠️ 声明：本项目专为服务端 (Server-side) 设计，并非个人电脑本地代理软件。**

1. **API 网络路由**：为服务器上的爬虫或大模型 API 网关（如 Grok / ChatGPT）提供稳定的 Cloudflare 出口 IP。
2. **服务端出口隐私**：挂载 MicroWARP 作为服务器的出站网关，隐藏 VPS 真实 IP，降低遭到溯源扫描的风险。
3. **微服务 Sidecar**：极低的资源占用使其非常适合作为 Docker Sidecar 容器，为特定的后端服务提供独立的网络出口。

### 📦 快速开始

> 说明：本 fork（Aloira-ai）在原版 SOCKS5 之外，新增了一个**可选内置 HTTP CONNECT 代理**。
> 如果你只需要原版 upstream 的纯 SOCKS5 镜像，请继续用 `ghcr.io/ccbkkb/microwarp:latest`。

只需映射端口并赋予容器 `NET_ADMIN` 权限。新建一个 `docker-compose.yml`：

```yaml
services:
  microwarp:
    image: ghcr.io/aloira-ai/microwarp:latest
    container_name: microwarp
    restart: always
    ports:
      - "127.0.0.1:1080:1080" # SOCKS5（仅监听本机）
      - "127.0.0.1:8080:8080" # HTTP CONNECT（可选，仅监听本机）
    cap_add:
      - NET_ADMIN
      - SYS_MODULE
    sysctls:
      - net.ipv4.conf.all.src_valid_mark=1
    environment:
      # 开启 HTTP CONNECT（可选）
      - HTTP_ENABLE=1
      - HTTP_BIND_ADDR=0.0.0.0
      - HTTP_BIND_PORT=8080
      - HTTP_AUTH_MODE=token
      - HTTP_TOKEN=change_me
    volumes:
      - warp-data:/etc/wireguard # 持久化保存账号凭证

volumes:
  warp-data:
```

启动容器：
```bash
docker compose up -d
```

快速验证 HTTP CONNECT（token 认证）：
```bash
# 正确 token：应返回出口 IP（wg0/WARP 起好后即为 WARP 出口）
curl --proxy http://127.0.0.1:8080 \
  --proxy-header "Proxy-Authorization: MicroWARP change_me" \
  https://ipinfo.io/ip

# 错误 token：应返回 407
curl -i --proxy http://127.0.0.1:8080 \
  --proxy-header "Proxy-Authorization: MicroWARP wrong" \
  https://ipinfo.io/ip | head
```

### ⚙️ 进阶配置：认证与网络连通性优化

MicroWARP 支持通过环境变量进行参数定制：

```yaml
    environment:
      # SOCKS5
      - BIND_ADDR=0.0.0.0     # 监听地址 (默认 0.0.0.0)
      - BIND_PORT=1080        # 监听端口 (默认 1080)
      - SOCKS_USER=admin      # SOCKS5 认证用户名 (留空则为无密码模式)
      - SOCKS_PASS=123456     # SOCKS5 认证密码

      # HTTP CONNECT 代理（可选）
      # 开启：HTTP_ENABLE=1
      # 认证（自定义）：
      #   token:  Proxy-Authorization: MicroWARP <token> 或 X-MicroWARP-Token: <token>
      #   basic:  Proxy-Authorization: Basic <base64(user:pass)>
      #   both:   两者都接受
      - HTTP_ENABLE=1
      - HTTP_BIND_ADDR=0.0.0.0
      - HTTP_BIND_PORT=8080
      - HTTP_AUTH_MODE=token
      - HTTP_TOKEN=change_me

      - GH_PROXY=https://github.ednovas.xyz # 代理 wgcf 二进制下载地址

      # ⚠️ 网络连通性优化 (Port Hopping)
      # 针对部分对 UDP 2408 端口存在 QoS 限制的机房（如 DMIT、搬瓦工等）。
      # 可将端口修改为 4500 (标准 IPsec NAT-T 端口) 规避审查特征，提升连通率。
      - ENDPOINT_IP=162.159.192.1:4500
```

### 🚀 扩展用法：HTTP CONNECT 代理

现在镜像可选内置一个极简 **HTTP CONNECT Proxy**（用于对接只支持 `HTTP_PROXY/HTTPS_PROXY` 的程序）。

- 开启：设置 `HTTP_ENABLE=1`
- 安全建议：默认把 `HTTP_BIND_ADDR` 设为 `127.0.0.1`，避免暴露公网
- 认证：
  - `token`：`Proxy-Authorization: MicroWARP <token>` 或 `X-MicroWARP-Token: <token>`
  - `basic`：兼容常见客户端（用户名密码）

如果你更喜欢“外置转换”，依旧可以用 `gost`：
```bash
nohup gost -F=socks5://admin:123456@127.0.0.1:1080 -L=http://:8081 > /dev/null 2>&1 &
```

---

*特别鸣谢 __LinuxDo__ 社区* ❤️

---

## 📈 Star History

<a href="https://star-history.com/#ccbkkb/MicroWARP&Date">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://api.star-history.com/svg?repos=ccbkkb/MicroWARP&type=Date&theme=dark" />
    <source media="(prefers-color-scheme: light)" srcset="https://api.star-history.com/svg?repos=ccbkkb/MicroWARP&type=Date" />
    <img alt="Star History Chart" src="https://api.star-history.com/svg?repos=ccbkkb/MicroWARP&type=Date" />
  </picture>
</a>
