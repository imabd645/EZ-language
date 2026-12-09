# `net` — Async TCP, UDP, WebSockets & Streaming HTTP for EZ

The `net` package provides production-grade, non-blocking networking for the EZ programming language on top of EZ's native async event loop:

- **TCP Clients & Servers** (`TcpClient`, `TcpServer`, `TcpConnection`) with buffered line/exact reads, JSON framing, timeouts, and `TCP_NODELAY`.
- **UDP Endpoints** (`UdpEndpoint`) with datagram send/receive, raw byte arrays, and JSON helpers.
- **RFC 6455 WebSockets** (`WsClient`) supporting both `ws://` and TLS `wss://`, text/binary frames, pings, and server-side HTTP upgrade (`upgradeWebSocket`).
- **Streaming HTTP Downloads** (`downloadToFile`, `streamFetch`) that stream large responses directly to a file path or `File(path, "wb", true)` with live `onProgress` callbacks.
- **Typed Error Hierarchy** (`NetError`, `ConnectionError`, `NetTimeoutError`, `WebSocketError`, `StreamDownloadError`).

---

## Quick Start

```ez
use "net"

# 1. TCP Server & Client
srv = await TcpServer.listen("127.0.0.1", 0)
acceptFut = srv.accept()
client = await TcpClient.connect("127.0.0.1", srv.port())
peer = await acceptFut

await client.sendJson({ "cmd": "hello", "id": 1 })
msg = await peer.recvJson()
out msg   # { "cmd": "hello", "id": 1 }

client.close()
peer.close()
srv.close()

# 2. Streaming HTTP Download to File with Progress
f = File("archive.bin", "wb", true)
info = await downloadToFile("https://example.com/archive.bin", f, {
    "onProgress": |p| => out "Downloaded " + str(p["loaded"]) + " bytes"
})
f.close()
out "Saved " + str(info["bytesWritten"]) + " bytes (HTTP " + str(info["status"]) + ")"
```

---

## Table of Contents

1. [TCP Server & Client](#1-tcp-server--client)
2. [UDP Endpoints](#2-udp-endpoints)
3. [WebSockets (`ws://` and `wss://`)](#3-websockets-ws-and-wss)
4. [Streaming HTTP Downloads](#4-streaming-http-downloads)
5. [Error Handling](#5-error-handling)
6. [Complete API Reference](#6-complete-api-reference)

---

## 1. TCP Server & Client

### Creating a Server (`TcpServer`)

```ez
use "net"

srv = await TcpServer.listen("127.0.0.1", 8080)
out "Listening on " + srv.host() + ":" + str(srv.port())

await srv.serve(|conn| => {
    line = await conn.readLine()
    await conn.writeLine("ECHO: " + line)
    conn.close()
})
```

Passing port `0` binds an OS-assigned ephemeral port, which you can inspect with `srv.port()`.

### Connecting as a Client (`TcpClient` & `TcpConnection`)

```ez
use "net"

conn = await TcpClient.connect("127.0.0.1", 8080, 5000) # 5000 ms timeout
conn.setNoDelay(true)

await conn.write("GET / HTTP/1.1\r\nHost: localhost\r\n\r\n")
chunk = await conn.read(4096, 5000)
out chunk

conn.close()
```

`TcpConnection` also provides:
- `readLine(delimiter = "\n", timeoutMs = 0, maxBytes = 1048576)`
- `readExact(n, timeoutMs = 0)`
- `readBytes(maxBytes = 0, timeoutMs = 0)` (returns an `Array` of `0..255` byte integers)
- `sendJson(obj, timeoutMs = 0)` / `recvJson(timeoutMs = 0)` (newline-delimited JSON)

---

## 2. UDP Endpoints

```ez
use "net"

server = await UdpEndpoint.bind("127.0.0.1", 9000)
client = await UdpEndpoint.bind("127.0.0.1", 0)

await client.send("127.0.0.1", 9000, "ping")
pkt = await server.recv(5000)
out pkt["data"] + " from " + pkt["host"] + ":" + str(pkt["port"])

# JSON datagrams
await client.sendJson("127.0.0.1", 9000, { "event": "heartbeat" })
jpkt = await server.recvJson(5000)
out jpkt["json"]["event"]

client.close()
server.close()
```

`recv()` resolves to `{ "data": string, "buffer": Buffer, "host": string, "port": int }`.

---

## 3. WebSockets (`ws://` and `wss://`)

### Client (`WsClient`)

```ez
use "net"

ws = await WsClient.connect("wss://echo.websocket.events")
await ws.sendText("Hello WebSocket!")
await ws.sendJson({ "type": "subscribe", "channel": "ticks" })

msg = await ws.recv(5000)
when msg != nil {
    out msg["type"]   # "text" or "binary"
    out msg["data"]
}

await ws.ping("keepalive")
ws.close(1000, "Normal closure")
```

Optional `options` dictionary in `WsClient.connect(url, options)`:
- `"headers"`: dictionary of extra HTTP upgrade headers (e.g. `{ "Authorization": "Bearer ..." }`)
- `"insecure"`: boolean (`true` to skip TLS certificate verification for local self-signed `wss://` testing)

### Server-Side Upgrade (`upgradeWebSocket`)

When accepting raw TCP connections on a `TcpServer`, you can perform the RFC 6455 handshake with `upgradeWebSocket(tcpConn)`:

```ez
conn = await srv.accept()
wsConn = await upgradeWebSocket(conn)
```

---

## 4. Streaming HTTP Downloads

Use `downloadToFile` or `streamFetch` to stream large HTTP payloads directly to disk without holding the entire response in RAM.

```ez
use "net"

# Option A: Stream directly to a file path
res = await downloadToFile("https://example.com/large.zip", "large.zip", {
    "timeoutMs": 30000,
    "onProgress": |p| => {
        out str(p["loaded"]) + " / " + str(p["total"]) + " (" + str(p["percent"]) + "%)"
    }
})
out "Status: " + str(res["status"]) + ", Bytes: " + str(res["bytesWritten"])

# Option B: Stream into an open async File handle
f = File("large2.zip", "wb", true)
res2 = await downloadToFile("https://example.com/large.zip", f)
f.close()
```

Progress callback payload `p`:
- `p["loaded"]`: bytes downloaded so far
- `p["total"]`: total `Content-Length` in bytes (`-1` if unknown/chunked)
- `p["percent"]`: percentage `0.0..100.0` (`-1` if total is unknown)

Result dictionary:
- `status`: HTTP status code (e.g. `200`)
- `bytesWritten`: total bytes written to disk
- `file`: destination file path
- `headers`: response headers dictionary

---

## 5. Error Handling

| Error Model | Fields | When Raised |
| :--- | :--- | :--- |
| `NetError` | `message`, `kind` | Base networking error (e.g., line buffer limit exceeded) |
| `ConnectionError` | `message`, `host`, `port` | TCP/UDP connect, bind, or write on a closed socket |
| `NetTimeoutError` | `message`, `timeoutMs` | Timeout wrappers |
| `WebSocketError` | `message`, `code` | WebSocket handshake, closed-socket send, or upgrade error |
| `StreamDownloadError` | `message`, `url`, `status` | HTTP >= 400 or transport error in `downloadToFile` / `streamFetch` |

```ez
use "net"

try {
    conn = await TcpClient.connect("127.0.0.1", 59999, 1000)
} catch (e) {
    out "Connect failed: " + str(e)
}
```

---

## 6. Complete API Reference

### Top-Level Convenience Functions

| Function | Signature | Description |
| :--- | :--- | :--- |
| `listenTcp` | `async listenTcp(host = "127.0.0.1", port = 0)` | Alias for `TcpServer.listen(host, port)` |
| `connectTcp` | `async connectTcp(host, port, timeoutMs = 10000)` | Alias for `TcpClient.connect(host, port, timeoutMs)` |
| `bindUdp` | `async bindUdp(host = "127.0.0.1", port = 0)` | Alias for `UdpEndpoint.bind(host, port)` |
| `connectWs` | `async connectWs(url, options = nil)` | Alias for `WsClient.connect(url, options)` |
| `upgradeWebSocket` | `async upgradeWebSocket(tcpConn)` | Completes RFC 6455 server handshake on a `TcpConnection` |
| `streamFetch` | `async streamFetch(url, options = {})` | Async `fetch()` returning metadata dictionary and throwing `StreamDownloadError` on failure |
| `downloadToFile` | `async downloadToFile(url, pathOrFile, options = {})` | Streams HTTP response to path string or open writable `File` |

### `TcpServer`

| Method | Signature | Description |
| :--- | :--- | :--- |
| `TcpServer.listen` | `static async listen(host = "127.0.0.1", port = 0)` | Binds and starts listening; returns `TcpServer` |
| `accept` | `async accept(timeoutMs = 0)` | Waits for next client; returns `TcpConnection` |
| `serve` | `async serve(handler)` | Accept loop invoking `handler(conn)` for each client |
| `port` | `port() -> int` | Bound TCP port |
| `host` | `host() -> string` | Bound IP/host |
| `isListening` | `isListening() -> bool` | `true` while server is open |
| `close` | `close() -> nil` | Stops accepting and closes listener |

### `TcpClient` & `TcpConnection`

| Method | Signature | Description |
| :--- | :--- | :--- |
| `TcpClient.connect` | `static async connect(host, port, timeoutMs = 10000)` | Connects to TCP server; returns `TcpConnection` |
| `read` | `async read(maxBytes = 0, timeoutMs = 0)` | Reads next string chunk (`""` on EOF) |
| `readBytes` | `async readBytes(maxBytes = 0, timeoutMs = 0)` | Reads next chunk as byte `Array<int>` |
| `readLine` | `async readLine(delimiter = "\n", timeoutMs = 0, maxBytes = 1048576)` | Reads until `delimiter` |
| `readExact` | `async readExact(n, timeoutMs = 0)` | Reads exactly `n` characters (or until EOF) |
| `write` | `async write(data, timeoutMs = 0)` | Writes string or byte `Array<int>`; returns bytes written |
| `writeLine` | `async writeLine(line, delimiter = "\n", timeoutMs = 0)` | Writes `line + delimiter` |
| `sendJson` | `async sendJson(obj, timeoutMs = 0)` | Sends `jsonStringify(obj) + "\n"` |
| `recvJson` | `async recvJson(timeoutMs = 0)` | Reads a line and parses JSON |
| `remoteAddress` | `remoteAddress() -> dict` | `{ "host": string, "port": int }` |
| `localAddress` | `localAddress() -> dict` | `{ "host": string, "port": int }` |
| `setNoDelay` | `setNoDelay(enabled = true) -> bool` | Enables/disables `TCP_NODELAY` |
| `isOpen` | `isOpen() -> bool` | `true` while connection is open |
| `close` | `close() -> nil` | Closes the TCP connection |

### `UdpEndpoint`

| Method | Signature | Description |
| :--- | :--- | :--- |
| `UdpEndpoint.bind` | `static async bind(host = "127.0.0.1", port = 0)` | Binds UDP socket; returns `UdpEndpoint` |
| `send` | `async send(host, port, data)` | Sends string or byte `Array<int>` datagram |
| `sendJson` | `async sendJson(host, port, obj)` | Sends JSON-encoded datagram |
| `recv` | `async recv(timeoutMs = 0)` | Receives `{ data, buffer, host, port }` |
| `recvJson` | `async recvJson(timeoutMs = 0)` | Receives `{ json, host, port }` |
| `port` | `port() -> int` | Bound UDP port |
| `isOpen` | `isOpen() -> bool` | `true` while socket is open |
| `close` | `close() -> nil` | Closes the UDP socket |

### `WsClient`

| Method | Signature | Description |
| :--- | :--- | :--- |
| `WsClient.connect` | `static async connect(url, options = nil)` | Connects to `ws://` or `wss://` endpoint |
| `sendText` | `async sendText(text)` | Sends a WebSocket text frame |
| `sendJson` | `async sendJson(obj)` | Sends `jsonStringify(obj)` as a text frame |
| `sendBytes` | `async sendBytes(byteArr)` | Sends a WebSocket binary frame |
| `ping` | `async ping(data = "")` | Sends a WebSocket ping frame |
| `recv` | `async recv(timeoutMs = 0)` | Receives `{ type, data, buffer }` or `nil` on close |
| `recvJson` | `async recvJson(timeoutMs = 0)` | Receives next frame and parses JSON |
| `isOpen` | `isOpen() -> bool` | `true` while WebSocket is open |
| `close` | `close(code = 1000, reason = "") -> nil` | Sends close frame and closes connection |
