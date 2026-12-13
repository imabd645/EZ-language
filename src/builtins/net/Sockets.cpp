#include "runtime/objects/EZObjects.h"
#include "builtins/Builtins.h"
#include "runtime/RuntimeContext.h"
#include "runtime/SecurityPolicy.h"
#include "runtime/EZFuture.h"
#include "eventloop/EventLoop.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

// OpenSSL headers BEFORE wincrypt.h (K4)
#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#ifdef _WIN32
#include <wincrypt.h>
#ifdef X509_NAME
#undef X509_NAME
#endif
#ifdef X509_EXTENSIONS
#undef X509_EXTENSIONS
#endif
#ifdef X509_CERT_PAIR
#undef X509_CERT_PAIR
#endif
#ifdef PKCS7_ISSUER_AND_SERIAL
#undef PKCS7_ISSUER_AND_SERIAL
#endif
#ifdef PKCS7_SIGNER_INFO
#undef PKCS7_SIGNER_INFO
#endif
#ifdef OCSP_REQUEST
#undef OCSP_REQUEST
#endif
#ifdef OCSP_RESPONSE
#undef OCSP_RESPONSE
#endif
#endif

#ifdef TokenType
#undef TokenType
#define RESTORE_TOKEN_TYPE
#endif
#ifdef INTERFACE
#undef INTERFACE
#endif
#ifdef ERROR
#undef ERROR
#endif
#ifdef IN
#undef IN
#endif
#ifdef OUT
#undef OUT
#endif
#ifdef TRUE
#undef TRUE
#endif
#ifdef FALSE
#undef FALSE
#endif

#include <uv.h>

#ifdef RESTORE_TOKEN_TYPE
#define TokenType TokenKind
#endif

namespace {

static constexpr size_t kTcpReadHighWater  = 4 * 1024 * 1024;  // 4 MB
static constexpr size_t kTcpReadLowWater   = 1 * 1024 * 1024;  // 1 MB
static constexpr size_t kTcpMaxPendingConn = 128;
static constexpr size_t kUdpRecvQueueCap   = 1024;
static constexpr size_t kWsMaxHeaderBytes  = 64 * 1024;        // 64 KB
static constexpr size_t kWsMaxMessageBytes = 16 * 1024 * 1024; // 16 MB
static constexpr size_t kWsReadHighWater   = 4 * 1024 * 1024;  // 4 MB
static constexpr size_t kWsReadLowWater    = 1 * 1024 * 1024;  // 1 MB
static constexpr size_t kWsMsgQueueCap     = 1024;
static constexpr size_t kWsMaxOutQueue     = 256;
static constexpr uint64_t kWsDefaultTimeoutMs = 30000;
static constexpr size_t kUvMaxBufChunk     = (1u << 30);       // 1 GB per uv_buf_t
static constexpr size_t kSlabPoolSize      = 16;
static constexpr size_t kSlabPayloadSize   = 65536;

struct PooledBufHeader {
    size_t cap;
};

static constexpr size_t kSlabTotalBytes = kSlabPayloadSize + sizeof(PooledBufHeader);

// ============================================================================
// Pooled Buffer Allocator (F1 / B5)
// ============================================================================

struct SlabPool {
    std::vector<char*> freeList;
    ~SlabPool() {
        for (char* p : freeList) delete[] p;
    }
};

static thread_local SlabPool g_slabPool;

static char* acquireSlab(size_t payloadNeed, size_t& outTotalCap) {
    if (payloadNeed <= kSlabPayloadSize && !g_slabPool.freeList.empty()) {
        char* p = g_slabPool.freeList.back();
        g_slabPool.freeList.pop_back();
        outTotalCap = kSlabTotalBytes;
        return p;
    }
    size_t payload = (payloadNeed <= kSlabPayloadSize) ? kSlabPayloadSize : payloadNeed;
    outTotalCap = payload + sizeof(PooledBufHeader);
    return new char[outTotalCap];
}

static void releaseSlab(char* raw, size_t totalCap) {
    if (!raw) return;
    if (totalCap == kSlabTotalBytes && g_slabPool.freeList.size() < kSlabPoolSize) {
        g_slabPool.freeList.push_back(raw);
        return;
    }
    delete[] raw;
}

static void onPooledAlloc(uv_handle_t*, size_t suggested, uv_buf_t* buf) {
    size_t totalCap = 0;
    char* raw = acquireSlab(suggested, totalCap);
    reinterpret_cast<PooledBufHeader*>(raw)->cap = totalCap;
    *buf = uv_buf_init(raw + sizeof(PooledBufHeader),
                       static_cast<unsigned int>(totalCap - sizeof(PooledBufHeader)));
}

static void freePooledBuf(const uv_buf_t* buf) {
    if (!buf || !buf->base) return;
    char* raw = buf->base - sizeof(PooledBufHeader);
    size_t totalCap = reinterpret_cast<PooledBufHeader*>(raw)->cap;
    releaseSlab(raw, totalCap);
}

// ============================================================================
// Helpers: Base64, UTF-8, IP/Port/URL validation, DNS Rebinding, TLS CAs
// ============================================================================

static std::string base64Encode(const unsigned char* data, size_t len) {
    if (len == 0) return "";
    size_t outLen = 4 * ((len + 2) / 3);
    std::string out(outLen, '\0');
    int actual = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(&out[0]), data, static_cast<int>(len));
    if (actual < 0) return "";
    out.resize(static_cast<size_t>(actual));
    return out;
}

static std::string computeWsAcceptKey(const std::string& clientKey) {
    static const char* kWsMagic = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    std::string combined = clientKey + kWsMagic;
    unsigned char hash[SHA_DIGEST_LENGTH];
    SHA1(reinterpret_cast<const unsigned char*>(combined.data()), combined.size(), hash);
    return base64Encode(hash, SHA_DIGEST_LENGTH);
}

static bool isValidUtf8(const std::string& s) {
    const unsigned char* bytes = reinterpret_cast<const unsigned char*>(s.data());
    size_t i = 0, n = s.size();
    while (i < n) {
        unsigned char c = bytes[i];
        if (c <= 0x7F) {
            ++i;
        } else if ((c & 0xE0) == 0xC0) {
            if (i + 1 >= n || c < 0xC2 || (bytes[i + 1] & 0xC0) != 0x80) return false;
            i += 2;
        } else if ((c & 0xF0) == 0xE0) {
            if (i + 2 >= n || (bytes[i + 1] & 0xC0) != 0x80 || (bytes[i + 2] & 0xC0) != 0x80) return false;
            uint32_t cp = ((c & 0x0F) << 12) | ((bytes[i + 1] & 0x3F) << 6) | (bytes[i + 2] & 0x3F);
            if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
            i += 3;
        } else if ((c & 0xF8) == 0xF0) {
            if (i + 3 >= n || c > 0xF4 || (bytes[i + 1] & 0xC0) != 0x80 ||
                (bytes[i + 2] & 0xC0) != 0x80 || (bytes[i + 3] & 0xC0) != 0x80) return false;
            uint32_t cp = ((c & 0x07) << 18) | ((bytes[i + 1] & 0x3F) << 12) |
                          ((bytes[i + 2] & 0x3F) << 6) | (bytes[i + 3] & 0x3F);
            if (cp < 0x10000 || cp > 0x10FFFF) return false;
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

// L2: Truncate UTF-8 string without splitting a multi-byte code point
static std::string truncateUtf8(const std::string& s, size_t maxBytes) {
    if (s.size() <= maxBytes) return s;
    size_t len = maxBytes;
    while (len > 0 && (static_cast<unsigned char>(s[len]) & 0xC0) == 0x80) {
        --len;
    }
    return s.substr(0, len);
}

static bool isIpLiteral(const std::string& host) {
    struct sockaddr_in a4;
    if (uv_ip4_addr(host.c_str(), 0, &a4) == 0) return true;
    struct sockaddr_in6 a6;
    if (uv_ip6_addr(host.c_str(), 0, &a6) == 0) return true;
    return false;
}

static bool hasControlOrCRLF(const std::string& s, bool allowSpace) {
    for (unsigned char c : s) {
        if (c == '\r' || c == '\n' || c == '\0' || c == 0x7F) return true;
        if (c < 0x20 && c != '\t') return true;
        if (!allowSpace && c == ' ') return true;
    }
    return false;
}

static bool isValidHeaderName(const std::string& name) {
    if (name.empty()) return false;
    for (unsigned char c : name) {
        if (c <= 0x20 || c >= 0x7F || c == ':' || c == '\r' || c == '\n') return false;
    }
    return true;
}

static bool isReservedWsHeader(const std::string& name) {
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower == "host" || lower == "upgrade" || lower == "connection" ||
           lower.rfind("sec-websocket-", 0) == 0;
}

// M5: Accept 1012, 1013, 1014 per RFC 6455 / IANA WebSocket registry
static bool isValidWsCloseCode(uint16_t code) {
    if (code >= 1000 && code <= 1003) return true;
    if (code >= 1007 && code <= 1014) return true;
    if (code >= 3000 && code <= 4999) return true;
    return false;
}

// L1: Distinguish non-number TypeError vs out-of-range ValueError
static bool validatePortArg(RuntimeContext& interp, const Value& val, bool allowZero,
                            const char* fnName, int& outPort) {
    if (!val.isNumber()) {
        interp.throwException("TypeError", std::string(fnName) + " port must be an integer", 0, "");
        return false;
    }
    double d = val.asNumber();
    int minPort = allowZero ? 0 : 1;
    if (!std::isfinite(d) || std::floor(d) != d || d < static_cast<double>(minPort) || d > 65535.0) {
        interp.throwException("ValueError", std::string(fnName) + " port must be an integer in " +
                              std::to_string(minPort) + "..65535", 0, "");
        return false;
    }
    outPort = static_cast<int>(d);
    return true;
}

static bool parseStrictPort(const std::string& s, int& outPort) {
    if (s.empty() || s.size() > 5) return false;
    int val = 0;
    for (unsigned char c : s) {
        if (c < '0' || c > '9') return false;
        val = val * 10 + (c - '0');
    }
    if (val < 1 || val > 65535) return false;
    outPort = val;
    return true;
}

static bool extractBytesFromValue(const Value& val, std::string& out, std::string& err) {
    if (val.isString()) {
        out = val.asString();
        return true;
    }
    if (val.isBuffer()) {
        auto buf = val.asBufferPtr();
        out.assign(reinterpret_cast<const char*>(buf->data.data()), buf->data.size());
        return true;
    }
    if (val.isArray()) {
        const auto elems = val.asArrayPtr()->getElementsCopy();
        out.clear();
        out.reserve(elems.size());
        for (const Value& elem : elems) {
            if (!elem.isNumber()) {
                err = "Byte array must contain only integers (0-255)";
                return false;
            }
            double d = elem.asNumber();
            if (!std::isfinite(d) || std::floor(d) != d) {
                err = "Byte array element must be a finite integer (0-255)";
                return false;
            }
            if (d < 0.0 || d > 255.0) {
                err = "Byte value out of range (0-255)";
                return false;
            }
            out.push_back(static_cast<char>(static_cast<unsigned char>(static_cast<int>(d))));
        }
        return true;
    }
    err = "Expected string, Buffer, or Array of byte integers";
    return false;
}

static Value bytesToEZBuffer(const std::string& data) {
    std::vector<uint8_t> vec(data.begin(), data.end());
    return Value(std::make_shared<EZBuffer>(std::move(vec)));
}

static Value bytesToEZArray(const std::string& data) {
    Value arr = Value::makeArray();
    arr.asArrayPtr()->modifyElements([&](std::vector<Value>& elems) {
        elems.reserve(data.size());
        for (unsigned char c : data) {
            elems.push_back(Value(static_cast<double>(c)));
        }
    });
    return arr;
}

static bool parseLiteralAddr(const std::string& host, int port, struct sockaddr_storage& outAddr) {
    std::memset(&outAddr, 0, sizeof(outAddr));
    std::string h = (host == "localhost") ? "127.0.0.1" : (host.empty() ? "0.0.0.0" : host);
    struct sockaddr_in addr4;
    if (uv_ip4_addr(h.c_str(), port, &addr4) == 0) {
        std::memcpy(&outAddr, &addr4, sizeof(addr4));
        return true;
    }
    struct sockaddr_in6 addr6;
    if (uv_ip6_addr(h.c_str(), port, &addr6) == 0) {
        std::memcpy(&outAddr, &addr6, sizeof(addr6));
        return true;
    }
    return false;
}

static void extractSockAddr(const struct sockaddr* sa, std::string& outHost, int& outPort) {
    char ip[INET6_ADDRSTRLEN] = {0};
    outPort = 0;
    if (sa->sa_family == AF_INET) {
        const auto* a4 = reinterpret_cast<const struct sockaddr_in*>(sa);
        uv_ip4_name(a4, ip, sizeof(ip));
        outPort = ntohs(a4->sin_port);
        outHost = ip;
    } else if (sa->sa_family == AF_INET6) {
        const auto* a6 = reinterpret_cast<const struct sockaddr_in6*>(sa);
        uv_ip6_name(a6, ip, sizeof(ip));
        outPort = ntohs(a6->sin6_port);
        outHost = ip;
    }
}

// H2 & L1: Complete reserved/private/multicast/documentation IPv4 range check
static bool isDisallowedRebindIPv4(uint32_t ip) {
    if ((ip & 0xFF000000u) == 0x7F000000u) return true; // 127.0.0.0/8 loopback
    if ((ip & 0xFF000000u) == 0x0A000000u) return true; // 10.0.0.0/8 private
    if ((ip & 0xFFC00000u) == 0x64400000u) return true; // 100.64.0.0/10 CGNAT
    if ((ip & 0xFFF00000u) == 0xAC100000u) return true; // 172.16.0.0/12 private
    if ((ip & 0xFFFFFF00u) == 0xC0000000u) return true; // 192.0.0.0/24 IETF protocol
    if ((ip & 0xFFFFFF00u) == 0xC0000200u) return true; // 192.0.2.0/24 TEST-NET-1
    if ((ip & 0xFFFF0000u) == 0xC0A80000u) return true; // 192.168.0.0/16 private
    if ((ip & 0xFFFE0000u) == 0xC6120000u) return true; // 198.18.0.0/15 benchmarking
    if ((ip & 0xFFFFFF00u) == 0xC6336400u) return true; // 198.51.100.0/24 TEST-NET-2
    if ((ip & 0xFFFFFF00u) == 0xCB007100u) return true; // 203.0.113.0/24 TEST-NET-3
    if ((ip & 0xFFFF0000u) == 0xA9FE0000u) return true; // 169.254.0.0/16 link-local
    if ((ip & 0xFF000000u) == 0x00000000u) return true; // 0.0.0.0/8 unspecified
    if ((ip & 0xF0000000u) == 0xE0000000u) return true; // 224.0.0.0/4 multicast
    if ((ip & 0xF0000000u) == 0xF0000000u) return true; // 240.0.0.0/4 reserved/broadcast
    return false;
}

static uint32_t readBe32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

// H2: Non-throwing DNS-rebinding guard for safeMode
static bool isDisallowedRebindAddr(const struct sockaddr* sa, const std::string& origHost, std::string& outErr) {
    if (!SecurityPolicy::safeMode || SecurityPolicy::allowAll || SecurityPolicy::allowNet) {
        return false;
    }
    if (isIpLiteral(origHost) || origHost == "localhost") {
        return false;
    }
    if (sa->sa_family == AF_INET) {
        const auto* a4 = reinterpret_cast<const struct sockaddr_in*>(sa);
        if (isDisallowedRebindIPv4(ntohl(a4->sin_addr.s_addr))) {
            outErr = "Blocked DNS rebinding to non-public IPv4 address";
            return true;
        }
    } else if (sa->sa_family == AF_INET6) {
        const auto* a6 = reinterpret_cast<const struct sockaddr_in6*>(sa);
        const uint8_t* b = a6->sin6_addr.s6_addr;

        // IPv4-mapped ::ffff:a.b.c.d
        bool first10Zero = true;
        for (int i = 0; i < 10; ++i) if (b[i] != 0) { first10Zero = false; break; }
        if (first10Zero && b[10] == 0xFF && b[11] == 0xFF) {
            if (isDisallowedRebindIPv4(readBe32(b + 12))) {
                outErr = "Blocked DNS rebinding to non-public IPv4-mapped IPv6 address";
                return true;
            }
            return false;
        }
        // IPv4-compatible ::a.b.c.d and :: / ::1 (first 12 bytes zero)
        if (first10Zero && b[10] == 0 && b[11] == 0) {
            uint32_t tail = readBe32(b + 12);
            if (tail == 0 || tail == 1 || isDisallowedRebindIPv4(tail)) {
                outErr = "Blocked DNS rebinding to loopback/unspecified/IPv4-compatible IPv6 address";
                return true;
            }
            return false;
        }
        // NAT64 64:ff9b::/96 and local NAT64 64:ff9b:1::/48
        static const uint8_t kNat64Prefix[12] = {0x00,0x64,0xFF,0x9B,0,0,0,0,0,0,0,0};
        static const uint8_t kNat64Local[6]   = {0x00,0x64,0xFF,0x9B,0x00,0x01};
        if (std::memcmp(b, kNat64Prefix, 12) == 0) {
            if (isDisallowedRebindIPv4(readBe32(b + 12))) {
                outErr = "Blocked DNS rebinding to non-public NAT64 IPv6 address";
                return true;
            }
            return false;
        }
        if (std::memcmp(b, kNat64Local, 6) == 0) {
            outErr = "Blocked DNS rebinding to local NAT64 IPv6 address";
            return true;
        }
        // Teredo 2001::/32 and Documentation 2001:db8::/32
        if (b[0] == 0x20 && b[1] == 0x01 &&
            ((b[2] == 0x00 && b[3] == 0x00) || (b[2] == 0x0D && b[3] == 0xB8))) {
            outErr = "Blocked DNS rebinding to Teredo/documentation IPv6 address";
            return true;
        }
        // 6to4 2002::/16 (embedded IPv4 in bytes 2..5)
        if (b[0] == 0x20 && b[1] == 0x02) {
            if (isDisallowedRebindIPv4(readBe32(b + 2))) {
                outErr = "Blocked DNS rebinding to non-public 6to4 IPv6 address";
                return true;
            }
            return false;
        }
        // Multicast ff00::/8, ULA fc00::/7, Link-local fe80::/10, Site-local fec0::/10
        if (b[0] == 0xFF || (b[0] & 0xFE) == 0xFC ||
            (b[0] == 0xFE && ((b[1] & 0xC0) == 0x80 || (b[1] & 0xC0) == 0xC0))) {
            outErr = "Blocked DNS rebinding to private/link-local/site-local/multicast IPv6 address";
            return true;
        }
    }
    return false;
}

static void loadSystemRootCAs(SSL_CTX* ctx) {
    SSL_CTX_set_default_verify_paths(ctx);
#ifdef _WIN32
    HCERTSTORE hStore = CertOpenSystemStoreA(0, "ROOT");
    if (!hStore) return;
    X509_STORE* store = SSL_CTX_get_cert_store(ctx);
    PCCERT_CONTEXT pCert = nullptr;
    while ((pCert = CertEnumCertificatesInStore(hStore, pCert)) != nullptr) {
        const unsigned char* encoded = pCert->pbCertEncoded;
        X509* x509 = d2i_X509(nullptr, &encoded, static_cast<long>(pCert->cbCertEncoded));
        if (x509) {
            X509_STORE_add_cert(store, x509);
            X509_free(x509);
        }
    }
    CertCloseStore(hStore, 0);
    ERR_clear_error();
#endif
}

static SSL_CTX* getSharedWsSslCtx(bool insecure) {
    static std::mutex ctxMtx;
    static SSL_CTX* s_secureCtx = nullptr;
    static SSL_CTX* s_insecureCtx = nullptr;
    std::lock_guard<std::mutex> lk(ctxMtx);
    SSL_CTX*& slot = insecure ? s_insecureCtx : s_secureCtx;
    if (!slot) {
        slot = SSL_CTX_new(TLS_client_method());
        if (slot) {
            SSL_CTX_set_min_proto_version(slot, TLS1_2_VERSION);
            if (!insecure) {
                loadSystemRootCAs(slot);
                SSL_CTX_set_verify(slot, SSL_VERIFY_PEER, nullptr);
            }
        }
    }
    return slot;
}

static void buildChunkedUvBufs(const std::string& data, std::vector<uv_buf_t>& outBufs) {
    outBufs.clear();
    size_t off = 0;
    while (off < data.size()) {
        size_t chunk = std::min(kUvMaxBufChunk, data.size() - off);
        outBufs.push_back(uv_buf_init(const_cast<char*>(data.data() + off), static_cast<unsigned int>(chunk)));
        off += chunk;
    }
    if (outBufs.empty()) {
        outBufs.push_back(uv_buf_init(nullptr, 0));
    }
}

// ============================================================================
// Forward Declarations & Unified Registry (M2)
// ============================================================================

struct TcpSocketState;
struct TcpListenerState;
struct UdpSocketState;
struct WebSocketState;

static std::shared_ptr<EZClass> g_tcpSocketClass;
static std::shared_ptr<EZClass> g_tcpListenerClass;
static std::shared_ptr<EZClass> g_udpSocketClass;
static std::shared_ptr<EZClass> g_wsClass;

static void closeTcpSocketState(const std::shared_ptr<TcpSocketState>& st);
static void closeTcpListenerState(const std::shared_ptr<TcpListenerState>& st);
static void closeUdpSocketState(const std::shared_ptr<UdpSocketState>& st);
static void closeWebSocketState(const std::shared_ptr<WebSocketState>& ws,
                                const std::string& errMsg = "",
                                bool gracefulShutdown = false);

struct SocketRegistry {
    std::mutex mtx;
    struct TcpSockEntry { std::weak_ptr<EZInstance> owner; std::shared_ptr<TcpSocketState> state; };
    struct TcpListEntry { std::weak_ptr<EZInstance> owner; std::shared_ptr<TcpListenerState> state; };
    struct UdpSockEntry { std::weak_ptr<EZInstance> owner; std::shared_ptr<UdpSocketState> state; };
    struct WsEntry      { std::weak_ptr<EZInstance> owner; std::shared_ptr<WebSocketState> state; };

    std::unordered_map<EZInstance*, TcpSockEntry> tcpSockets;
    std::unordered_map<EZInstance*, TcpListEntry> tcpListeners;
    std::unordered_map<EZInstance*, UdpSockEntry> udpSockets;
    std::unordered_map<EZInstance*, WsEntry>      wsSockets;
    size_t wrapCounter = 0;

    template <typename MapT>
    static void reapExpired(MapT& m, std::vector<typename MapT::mapped_type>& toClose) {
        for (auto it = m.begin(); it != m.end(); ) {
            if (it->second.owner.expired()) {
                toClose.push_back(it->second);
                it = m.erase(it);
            } else {
                ++it;
            }
        }
    }

    // M1: Periodic full reap every 16 wraps (no ratcheting threshold)
    void maybeReap() {
        if ((++wrapCounter & 15) != 0) return;
        std::vector<TcpSockEntry> deadTcp;
        std::vector<TcpListEntry> deadLst;
        std::vector<UdpSockEntry> deadUdp;
        std::vector<WsEntry>      deadWs;
        {
            std::lock_guard<std::mutex> lk(mtx);
            reapExpired(tcpSockets, deadTcp);
            reapExpired(tcpListeners, deadLst);
            reapExpired(udpSockets, deadUdp);
            reapExpired(wsSockets, deadWs);
        }
        for (auto& e : deadTcp) closeTcpSocketState(e.state);
        for (auto& e : deadLst) closeTcpListenerState(e.state);
        for (auto& e : deadUdp) closeUdpSocketState(e.state);
        for (auto& e : deadWs)  closeWebSocketState(e.state);
    }
};

static SocketRegistry g_registry;

// ============================================================================
// TCP Socket & Listener
// ============================================================================

struct TcpSocketState : public std::enable_shared_from_this<TcpSocketState> {
    struct ReadWaiter {
        std::shared_ptr<EZFuture> fut;
        size_t maxBytes;
        int mode; // 0 = string, 1 = byte array, 2 = EZBuffer
    };

    EZInstance* ownerKey = nullptr; // M2
    uv_tcp_t handle{};
    bool handleInitialized = false;
    bool open = false;
    bool closing = false;
    bool eof = false;
    bool readingStarted = false;    // M4
    bool readingPaused = false;
    std::string lastError;
    std::string readBuf;
    size_t readOffset = 0;
    std::deque<ReadWaiter> readWaiters;
    std::string remoteHost;
    int remotePort = 0;
    std::string localHost;
    int localPort = 0;

    size_t unreadBytes() const { return readBuf.size() - readOffset; }

    void consumePrefix(size_t n, std::string& out) {
        out.assign(readBuf.data() + readOffset, n);
        readOffset += n;
        if (readOffset == readBuf.size()) {
            readBuf.clear();
            readOffset = 0;
        } else if (readOffset >= 65536 && readOffset * 2 >= readBuf.size()) {
            readBuf.erase(0, readOffset);
            readOffset = 0;
        }
    }
};

struct TcpListenerState : public std::enable_shared_from_this<TcpListenerState> {
    EZInstance* ownerKey = nullptr; // M2
    uv_tcp_t handle{};
    bool handleInitialized = false;
    bool listening = false;
    bool closing = false;
    std::string boundHost;
    int boundPort = 0;
    std::deque<std::shared_ptr<TcpSocketState>> pendingConns;
    std::deque<std::shared_ptr<EZFuture>> acceptWaiters;
};

static void onTcpClose(uv_handle_t* h) {
    auto* holder = static_cast<std::shared_ptr<TcpSocketState>*>(h->data);
    delete holder;
}

static void onTcpListenerClose(uv_handle_t* h) {
    auto* holder = static_cast<std::shared_ptr<TcpListenerState>*>(h->data);
    delete holder;
}

static void onTcpRead(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf);

static void ensureTcpReading(const std::shared_ptr<TcpSocketState>& st) {
    if (!st->readingStarted && st->open && !st->closing && !st->eof && st->handleInitialized) {
        st->readingStarted = true;
        uv_read_start(reinterpret_cast<uv_stream_t*>(&st->handle), onPooledAlloc, onTcpRead);
    }
}

static void drainTcpReadWaiters(const std::shared_ptr<TcpSocketState>& st) {
    while (!st->readWaiters.empty()) {
        auto& waiter = st->readWaiters.front();
        size_t avail = st->unreadBytes();
        if (avail > 0) {
            size_t take = (waiter.maxBytes > 0 && waiter.maxBytes < avail) ? waiter.maxBytes : avail;
            std::string chunk;
            st->consumePrefix(take, chunk);
            auto fut = waiter.fut;
            int mode = waiter.mode;
            st->readWaiters.pop_front();
            if (mode == 2) fut->set(bytesToEZBuffer(chunk));
            else if (mode == 1) fut->set(bytesToEZArray(chunk));
            else fut->set(Value(chunk));
            EventLoop::instance().release();
        } else if (st->eof || !st->open || st->closing) {
            auto fut = waiter.fut;
            int mode = waiter.mode;
            st->readWaiters.pop_front();
            if (!st->lastError.empty()) {
                fut->setError(st->lastError);
            } else if (mode == 2) {
                fut->set(bytesToEZBuffer(""));
            } else if (mode == 1) {
                fut->set(bytesToEZArray(""));
            } else {
                fut->set(Value(""));
            }
            EventLoop::instance().release();
        } else {
            break;
        }
    }

    if (st->readingPaused && st->unreadBytes() <= kTcpReadLowWater &&
        st->open && !st->closing && !st->eof && st->handleInitialized) {
        st->readingPaused = false;
        uv_read_start(reinterpret_cast<uv_stream_t*>(&st->handle), onPooledAlloc, onTcpRead);
    }
}

static void closeTcpSocketState(const std::shared_ptr<TcpSocketState>& st) {
    if (!st || st->closing) return;
    st->closing = true;
    st->open = false;
    st->eof = true;
    drainTcpReadWaiters(st);
    // H1: Keep registry entry until owner expires; release heavy read buffer
    std::string().swap(st->readBuf);
    st->readOffset = 0;
    if (st->handleInitialized && !uv_is_closing(reinterpret_cast<uv_handle_t*>(&st->handle))) {
        uv_read_stop(reinterpret_cast<uv_stream_t*>(&st->handle));
        uv_close(reinterpret_cast<uv_handle_t*>(&st->handle), onTcpClose);
    }
}

static void closeTcpListenerState(const std::shared_ptr<TcpListenerState>& st) {
    if (!st || st->closing) return;
    st->closing = true;
    st->listening = false;
    while (!st->acceptWaiters.empty()) {
        auto fut = st->acceptWaiters.front();
        st->acceptWaiters.pop_front();
        fut->setError("TcpListener closed");
        EventLoop::instance().release();
    }
    while (!st->pendingConns.empty()) {
        closeTcpSocketState(st->pendingConns.front());
        st->pendingConns.pop_front();
    }
    if (st->handleInitialized && !uv_is_closing(reinterpret_cast<uv_handle_t*>(&st->handle))) {
        uv_close(reinterpret_cast<uv_handle_t*>(&st->handle), onTcpListenerClose);
    }
}

static Value wrapTcpSocket(const std::shared_ptr<TcpSocketState>& st) {
    g_registry.maybeReap();
    auto inst = std::make_shared<EZInstance>(g_tcpSocketClass);
    CycleCollector::instance().track(inst, ValueType::INSTANCE);
    std::shared_ptr<TcpSocketState> displaced;
    {
        std::lock_guard<std::mutex> lk(g_registry.mtx);
        auto it = g_registry.tcpSockets.find(inst.get());
        if (it != g_registry.tcpSockets.end()) displaced = it->second.state;
        st->ownerKey = inst.get();
        g_registry.tcpSockets[inst.get()] = SocketRegistry::TcpSockEntry{inst, st};
    }
    if (displaced) closeTcpSocketState(displaced);
    return Value(inst);
}

static Value wrapTcpListener(const std::shared_ptr<TcpListenerState>& st) {
    g_registry.maybeReap();
    auto inst = std::make_shared<EZInstance>(g_tcpListenerClass);
    CycleCollector::instance().track(inst, ValueType::INSTANCE);
    std::shared_ptr<TcpListenerState> displaced;
    {
        std::lock_guard<std::mutex> lk(g_registry.mtx);
        auto it = g_registry.tcpListeners.find(inst.get());
        if (it != g_registry.tcpListeners.end()) displaced = it->second.state;
        st->ownerKey = inst.get();
        g_registry.tcpListeners[inst.get()] = SocketRegistry::TcpListEntry{inst, st};
    }
    if (displaced) closeTcpListenerState(displaced);
    return Value(inst);
}

static std::shared_ptr<TcpSocketState> getTcpSocketState(const Value& self) {
    if (!self.isInstance()) return nullptr;
    auto instPtr = self.asInstance();
    std::lock_guard<std::mutex> lk(g_registry.mtx);
    auto it = g_registry.tcpSockets.find(instPtr.get());
    if (it == g_registry.tcpSockets.end()) return nullptr;
    auto locked = it->second.owner.lock();
    if (!locked || locked.get() != instPtr.get()) return nullptr;
    return it->second.state;
}

static std::shared_ptr<TcpListenerState> getTcpListenerState(const Value& self) {
    if (!self.isInstance()) return nullptr;
    auto instPtr = self.asInstance();
    std::lock_guard<std::mutex> lk(g_registry.mtx);
    auto it = g_registry.tcpListeners.find(instPtr.get());
    if (it == g_registry.tcpListeners.end()) return nullptr;
    auto locked = it->second.owner.lock();
    if (!locked || locked.get() != instPtr.get()) return nullptr;
    return it->second.state;
}

static void onTcpRead(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf) {
    auto* holder = static_cast<std::shared_ptr<TcpSocketState>*>(stream->data);
    std::shared_ptr<TcpSocketState> st = holder ? *holder : nullptr;
    if (st) {
        if (nread > 0) {
            st->readBuf.append(buf->base, static_cast<size_t>(nread));
            drainTcpReadWaiters(st);
            if (st->unreadBytes() >= kTcpReadHighWater && !st->readingPaused && !st->closing) {
                st->readingPaused = true;
                uv_read_stop(stream);
            }
        } else if (nread == UV_EOF) {
            st->eof = true;
            uv_read_stop(stream);
            drainTcpReadWaiters(st);
        } else if (nread < 0) {
            st->eof = true;
            st->lastError = std::string("TCP read error: ") + uv_strerror(static_cast<int>(nread));
            closeTcpSocketState(st);
        }
    }
    freePooledBuf(buf);
}

static void populateTcpAddresses(const std::shared_ptr<TcpSocketState>& st) {
    struct sockaddr_storage ss;
    int len = sizeof(ss);
    if (uv_tcp_getsockname(&st->handle, reinterpret_cast<struct sockaddr*>(&ss), &len) == 0) {
        extractSockAddr(reinterpret_cast<struct sockaddr*>(&ss), st->localHost, st->localPort);
    }
    len = sizeof(ss);
    if (uv_tcp_getpeername(&st->handle, reinterpret_cast<struct sockaddr*>(&ss), &len) == 0) {
        extractSockAddr(reinterpret_cast<struct sockaddr*>(&ss), st->remoteHost, st->remotePort);
    }
}

static void onTcpNewConnection(uv_stream_t* server, int status) {
    auto* holder = static_cast<std::shared_ptr<TcpListenerState>*>(server->data);
    if (!holder || !(*holder)) return;
    auto lst = *holder;
    if (status < 0 || lst->closing) return;

    // C1: Heap-allocate reject handle and delete inside uv_close callback
    if (lst->acceptWaiters.empty() && lst->pendingConns.size() >= kTcpMaxPendingConn) {
        auto* rej = new uv_tcp_t;
        uv_tcp_init(EventLoop::instance().getLoop(), rej);
        uv_accept(server, reinterpret_cast<uv_stream_t*>(rej));
        uv_close(reinterpret_cast<uv_handle_t*>(rej),
                 [](uv_handle_t* h) { delete reinterpret_cast<uv_tcp_t*>(h); });
        return;
    }

    auto client = std::make_shared<TcpSocketState>();
    uv_tcp_init(EventLoop::instance().getLoop(), &client->handle);
    client->handleInitialized = true;
    client->handle.data = new std::shared_ptr<TcpSocketState>(client);
    uv_unref(reinterpret_cast<uv_handle_t*>(&client->handle));

    if (uv_accept(server, reinterpret_cast<uv_stream_t*>(&client->handle)) == 0) {
        client->open = true;
        uv_tcp_keepalive(&client->handle, 1, 60); // M2
        populateTcpAddresses(client);

        if (!lst->acceptWaiters.empty()) {
            // M4: Start reading only when handed to an active accept()
            ensureTcpReading(client);
            auto fut = lst->acceptWaiters.front();
            lst->acceptWaiters.pop_front();
            fut->set(wrapTcpSocket(client));
            EventLoop::instance().release();
        } else {
            lst->pendingConns.push_back(client);
        }
    } else {
        closeTcpSocketState(client);
    }
}

struct TcpWriteReq {
    uv_write_t req;
    std::string data;
    std::vector<uv_buf_t> bufs;
    std::shared_ptr<EZFuture> fut;
    std::shared_ptr<TcpSocketState> sock;
};

static void onTcpWriteDone(uv_write_t* req, int status) {
    auto* wr = static_cast<TcpWriteReq*>(req->data);
    if (status < 0) {
        wr->fut->setError(std::string("TCP write failed: ") + uv_strerror(status));
    } else {
        wr->fut->set(Value(static_cast<double>(wr->data.size())));
    }
    EventLoop::instance().release();
    delete wr;
}

// ============================================================================
// UDP Socket
// ============================================================================

struct UdpSocketState : public std::enable_shared_from_this<UdpSocketState> {
    struct Packet {
        std::string data;
        std::string host;
        int port = 0;
    };

    EZInstance* ownerKey = nullptr; // M2
    uv_udp_t handle{};
    bool handleInitialized = false;
    bool open = false;
    bool closing = false;
    int boundPort = 0;
    std::deque<Packet> recvQueue;
    std::deque<std::shared_ptr<EZFuture>> recvWaiters;
};

static void onUdpClose(uv_handle_t* h) {
    auto* holder = static_cast<std::shared_ptr<UdpSocketState>*>(h->data);
    delete holder;
}

static Value makeUdpPacketDict(const UdpSocketState::Packet& pkt) {
    Value d = Value::makeDictionary();
    d.asDictionaryPtr()->modifyMap([&](auto& m) {
        m["data"] = Value(pkt.data);
        m["buffer"] = bytesToEZBuffer(pkt.data);
        m["host"] = Value(pkt.host);
        m["port"] = Value(static_cast<double>(pkt.port));
    });
    return d;
}

static void closeUdpSocketState(const std::shared_ptr<UdpSocketState>& st) {
    if (!st || st->closing) return;
    st->closing = true;
    st->open = false;
    while (!st->recvWaiters.empty()) {
        auto fut = st->recvWaiters.front();
        st->recvWaiters.pop_front();
        fut->setError("UdpSocket closed");
        EventLoop::instance().release();
    }
    std::deque<UdpSocketState::Packet>().swap(st->recvQueue); // Release heavy packet queue
    if (st->handleInitialized && !uv_is_closing(reinterpret_cast<uv_handle_t*>(&st->handle))) {
        uv_udp_recv_stop(&st->handle);
        uv_close(reinterpret_cast<uv_handle_t*>(&st->handle), onUdpClose);
    }
}

static std::shared_ptr<UdpSocketState> getUdpSocketState(const Value& self) {
    if (!self.isInstance()) return nullptr;
    auto instPtr = self.asInstance();
    std::lock_guard<std::mutex> lk(g_registry.mtx);
    auto it = g_registry.udpSockets.find(instPtr.get());
    if (it == g_registry.udpSockets.end()) return nullptr;
    auto locked = it->second.owner.lock();
    if (!locked || locked.get() != instPtr.get()) return nullptr;
    return it->second.state;
}

static Value wrapUdpSocket(const std::shared_ptr<UdpSocketState>& st) {
    g_registry.maybeReap();
    auto inst = std::make_shared<EZInstance>(g_udpSocketClass);
    CycleCollector::instance().track(inst, ValueType::INSTANCE);
    std::shared_ptr<UdpSocketState> displaced;
    {
        std::lock_guard<std::mutex> lk(g_registry.mtx);
        auto it = g_registry.udpSockets.find(inst.get());
        if (it != g_registry.udpSockets.end()) displaced = it->second.state;
        st->ownerKey = inst.get();
        g_registry.udpSockets[inst.get()] = SocketRegistry::UdpSockEntry{inst, st};
    }
    if (displaced) closeUdpSocketState(displaced);
    return Value(inst);
}

static void onUdpRecv(uv_udp_t* handle, ssize_t nread, const uv_buf_t* buf,
                      const struct sockaddr* addr, unsigned) {
    auto* holder = static_cast<std::shared_ptr<UdpSocketState>*>(handle->data);
    std::shared_ptr<UdpSocketState> st = holder ? *holder : nullptr;
    if (st && nread >= 0 && addr) { // nread == 0 with an address is an empty datagram
        UdpSocketState::Packet pkt;
        pkt.data.assign(buf->base, static_cast<size_t>(nread));
        extractSockAddr(addr, pkt.host, pkt.port);
        if (!st->recvWaiters.empty()) {
            auto fut = st->recvWaiters.front();
            st->recvWaiters.pop_front();
            fut->set(makeUdpPacketDict(pkt));
            EventLoop::instance().release();
        } else if (st->recvQueue.size() < kUdpRecvQueueCap) {
            st->recvQueue.push_back(std::move(pkt));
        }
    } else if (st && nread < 0) {
        while (!st->recvWaiters.empty()) {
            auto fut = st->recvWaiters.front();
            st->recvWaiters.pop_front();
            fut->setError(std::string("UDP recv error: ") + uv_strerror(static_cast<int>(nread)));
            EventLoop::instance().release();
        }
    }
    freePooledBuf(buf);
}

struct UdpSendReq {
    uv_udp_send_t req;
    std::string data;
    std::vector<uv_buf_t> bufs;
    std::shared_ptr<EZFuture> fut;
    std::shared_ptr<UdpSocketState> sock;
};

static void onUdpSendDone(uv_udp_send_t* req, int status) {
    auto* sr = static_cast<UdpSendReq*>(req->data);
    if (status < 0) {
        sr->fut->setError(std::string("UDP send failed: ") + uv_strerror(status));
    } else {
        sr->fut->set(Value(static_cast<double>(sr->data.size())));
    }
    EventLoop::instance().release();
    delete sr;
}

// ============================================================================
// WebSocket Client (ws:// and wss:// over libuv + OpenSSL memory BIO)
// ============================================================================

struct WsConnectAttempt;

struct WebSocketState : public std::enable_shared_from_this<WebSocketState> {
    struct WsMsg {
        std::string type; // "text" or "binary"
        std::string data;
    };

    struct PendingTlsSend {
        std::string data;
        size_t offset = 0;
        std::shared_ptr<EZFuture> fut;
        size_t payloadSize = 0;
        bool allowWhileClosing = false; // L4
    };

    EZInstance* ownerKey = nullptr; // M2
    uv_tcp_t handle{};
    bool handleInitialized = false;
    uv_timer_t handshakeTimer{};    // H4
    bool timerInitialized = false;
    WsConnectAttempt* pendingRetryAttempt = nullptr; // C2

    bool open = false;
    bool closing = false;
    bool closeSent = false;
    bool readingPaused = false;
    bool useTls = false;
    bool tlsHandshakeDone = false;
    bool wsHandshakeDone = false;
    bool insecure = false;

    std::string host;
    int port = 80;
    std::string path = "/";
    std::string extraHeaders;
    std::string expectedAcceptKey;
    uint64_t connectTimeoutMs = kWsDefaultTimeoutMs;

    SSL_CTX* sslCtx = nullptr;
    SSL* ssl = nullptr;
    BIO* rbio = nullptr;
    BIO* wbio = nullptr;
    std::deque<PendingTlsSend> tlsSendQueue;

    std::string inBuf;
    size_t inOffset = 0;
    std::string fragBuf;
    int fragOpcode = 0;

    std::shared_ptr<EZFuture> connectFut;
    std::deque<WsMsg> msgQueue;
    std::deque<std::shared_ptr<EZFuture>> recvWaiters;
    size_t pendingWrites = 0; // M3: Bound outbound writes for ws:// and wss://

    ~WebSocketState() {
        if (ssl) { SSL_free(ssl); ssl = nullptr; }
    }

    size_t inAvail() const { return inBuf.size() - inOffset; }

    void consumeIn(size_t n) {
        inOffset += n;
        if (inOffset == inBuf.size()) {
            inBuf.clear();
            inOffset = 0;
        } else if (inOffset >= 65536 && inOffset * 2 >= inBuf.size()) {
            inBuf.erase(0, inOffset);
            inOffset = 0;
        }
    }
};

static void onWsClose(uv_handle_t* h) {
    auto* holder = static_cast<std::shared_ptr<WebSocketState>*>(h->data);
    delete holder;
}

static void onWsTimerClose(uv_handle_t* h) {
    auto* holder = static_cast<std::shared_ptr<WebSocketState>*>(h->data);
    delete holder;
}

static void stopWsHandshakeTimer(const std::shared_ptr<WebSocketState>& ws) {
    if (ws && ws->timerInitialized) {
        ws->timerInitialized = false;
        uv_timer_stop(&ws->handshakeTimer);
        if (!uv_is_closing(reinterpret_cast<uv_handle_t*>(&ws->handshakeTimer))) {
            uv_close(reinterpret_cast<uv_handle_t*>(&ws->handshakeTimer), onWsTimerClose);
        }
    }
}

static void onWsRead(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf);

static Value makeWsMsgDict(const WebSocketState::WsMsg& msg) {
    Value d = Value::makeDictionary();
    d.asDictionaryPtr()->modifyMap([&](auto& m) {
        m["type"] = Value(msg.type);
        m["data"] = Value(msg.data);
        m["buffer"] = bytesToEZBuffer(msg.data);
    });
    return d;
}

struct WsShutdownReq {
    uv_shutdown_t req;
    std::shared_ptr<WebSocketState> ws;
};

static void onWsShutdownDone(uv_shutdown_t* req, int) {
    auto* sr = static_cast<WsShutdownReq*>(req->data);
    auto ws = sr->ws;
    delete sr;
    if (ws->handleInitialized && !uv_is_closing(reinterpret_cast<uv_handle_t*>(&ws->handle))) {
        uv_close(reinterpret_cast<uv_handle_t*>(&ws->handle), onWsClose);
    }
}

static void closeWebSocketState(const std::shared_ptr<WebSocketState>& ws, const std::string& errMsg,
                                bool gracefulShutdown) {
    if (!ws || ws->closing) return;
    ws->closing = true;
    ws->open = false;
    stopWsHandshakeTimer(ws);
    if (ws->connectFut && !ws->connectFut->isReady()) {
        ws->connectFut->setError(errMsg.empty() ? "WebSocket connection closed" : errMsg);
        EventLoop::instance().release();
    }
    while (!ws->tlsSendQueue.empty()) {
        auto item = std::move(ws->tlsSendQueue.front());
        ws->tlsSendQueue.pop_front();
        if (item.fut) {
            item.fut->setError(errMsg.empty() ? "WebSocket closed" : errMsg);
            EventLoop::instance().release();
        }
    }
    while (!ws->recvWaiters.empty()) {
        auto fut = ws->recvWaiters.front();
        ws->recvWaiters.pop_front();
        if (!errMsg.empty()) fut->setError(errMsg);
        else fut->set(Value());
        EventLoop::instance().release();
    }
    // H1: Keep registry entry until owner expires, and preserve msgQueue so recv() drains remaining messages before returning nil
    std::string().swap(ws->inBuf);
    ws->inOffset = 0;
    std::string().swap(ws->fragBuf);
    if (ws->handleInitialized && !uv_is_closing(reinterpret_cast<uv_handle_t*>(&ws->handle))) {
        uv_read_stop(reinterpret_cast<uv_stream_t*>(&ws->handle));
        if (gracefulShutdown) {
            auto* sr = new WsShutdownReq();
            sr->ws = ws;
            sr->req.data = sr;
            if (uv_shutdown(&sr->req, reinterpret_cast<uv_stream_t*>(&ws->handle), onWsShutdownDone) == 0) {
                return;
            }
            delete sr;
        }
        uv_close(reinterpret_cast<uv_handle_t*>(&ws->handle), onWsClose);
    }
}

struct WsWriteReq {
    uv_write_t req;
    std::string wire;
    std::vector<uv_buf_t> bufs;
    std::shared_ptr<EZFuture> fut;
    size_t payloadSize = 0;
    std::shared_ptr<WebSocketState> ws;
};

static void onWsRawWriteDone(uv_write_t* req, int status) {
    auto* wr = static_cast<WsWriteReq*>(req->data);
    if (wr->ws && wr->ws->pendingWrites > 0) wr->ws->pendingWrites--;
    if (wr->fut) {
        if (status < 0) wr->fut->setError(std::string("WebSocket write failed: ") + uv_strerror(status));
        else wr->fut->set(Value(static_cast<double>(wr->payloadSize)));
        EventLoop::instance().release();
    }
    delete wr;
}

static void wsWriteRawBytes(const std::shared_ptr<WebSocketState>& ws,
                            const std::string& rawBytes,
                            std::shared_ptr<EZFuture> fut = nullptr,
                            size_t payloadSize = 0,
                            bool allowWhileClosing = false) {
    if (ws->closing && !allowWhileClosing) {
        if (fut) {
            fut->setError("WebSocket is closed");
            EventLoop::instance().release();
        }
        return;
    }
    auto* wr = new WsWriteReq();
    wr->wire = rawBytes;
    buildChunkedUvBufs(wr->wire, wr->bufs);
    wr->fut = std::move(fut);
    wr->payloadSize = payloadSize;
    wr->ws = ws;
    wr->req.data = wr;
    ws->pendingWrites++;
    int rc = uv_write(&wr->req, reinterpret_cast<uv_stream_t*>(&ws->handle),
                      wr->bufs.data(), static_cast<unsigned int>(wr->bufs.size()), onWsRawWriteDone);
    if (rc < 0) {
        if (ws->pendingWrites > 0) ws->pendingWrites--;
        if (wr->fut) {
            wr->fut->setError(std::string("WebSocket write error: ") + uv_strerror(rc));
            EventLoop::instance().release();
        }
        delete wr;
    }
}

static void wsFlushTlsOutput(const std::shared_ptr<WebSocketState>& ws,
                             std::shared_ptr<EZFuture> fut = nullptr,
                             size_t payloadSize = 0,
                             bool allowWhileClosing = false) {
    char tmp[8192];
    std::string out;
    int n = 0;
    while ((n = BIO_read(ws->wbio, tmp, sizeof(tmp))) > 0) {
        out.append(tmp, static_cast<size_t>(n));
    }
    if (!out.empty()) {
        wsWriteRawBytes(ws, out, std::move(fut), payloadSize, allowWhileClosing);
    } else if (fut) {
        fut->set(Value(static_cast<double>(payloadSize)));
        EventLoop::instance().release();
    }
}

static void wsPumpTlsSendQueue(const std::shared_ptr<WebSocketState>& ws) {
    while (!ws->tlsSendQueue.empty()) {
        auto& item = ws->tlsSendQueue.front();
        int remaining = static_cast<int>(item.data.size() - item.offset);
        if (remaining <= 0) {
            auto fut = std::move(item.fut);
            size_t psz = item.payloadSize;
            bool allowClosing = item.allowWhileClosing; // L4
            ws->tlsSendQueue.pop_front();
            wsFlushTlsOutput(ws, std::move(fut), psz, allowClosing);
            continue;
        }
        ERR_clear_error(); // H1
        int written = SSL_write(ws->ssl, item.data.data() + item.offset, remaining);
        if (written > 0) {
            item.offset += static_cast<size_t>(written);
            if (item.offset >= item.data.size()) {
                auto fut = std::move(item.fut);
                size_t psz = item.payloadSize;
                bool allowClosing = item.allowWhileClosing; // L4
                ws->tlsSendQueue.pop_front();
                wsFlushTlsOutput(ws, std::move(fut), psz, allowClosing);
            } else {
                wsFlushTlsOutput(ws, nullptr, 0, item.allowWhileClosing);
            }
        } else {
            int err = SSL_get_error(ws->ssl, written);
            if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
                wsFlushTlsOutput(ws, nullptr, 0, item.allowWhileClosing);
                break;
            }
            ERR_clear_error();
            auto fut = std::move(item.fut);
            ws->tlsSendQueue.pop_front();
            if (fut) {
                fut->setError("WebSocket TLS write failed");
                EventLoop::instance().release();
            }
            closeWebSocketState(ws, "WebSocket TLS write failed");
            break;
        }
    }
}

static void wsSendTransport(const std::shared_ptr<WebSocketState>& ws,
                            const std::string& plainBytes,
                            std::shared_ptr<EZFuture> fut = nullptr,
                            size_t payloadSize = 0,
                            bool allowWhileClosing = false) {
    if (!ws->useTls) {
        wsWriteRawBytes(ws, plainBytes, std::move(fut), payloadSize, allowWhileClosing);
        return;
    }
    ws->tlsSendQueue.push_back({plainBytes, 0, std::move(fut), payloadSize, allowWhileClosing});
    wsPumpTlsSendQueue(ws);
}

static bool buildWsFrame(uint8_t opcode, const std::string& payload, std::string& outFrame) {
    outFrame.clear();
    outFrame.push_back(static_cast<char>(0x80 | (opcode & 0x0F)));
    size_t len = payload.size();
    if (len < 126) {
        outFrame.push_back(static_cast<char>(0x80 | len));
    } else if (len <= 0xFFFF) {
        outFrame.push_back(static_cast<char>(0x80 | 126));
        outFrame.push_back(static_cast<char>((len >> 8) & 0xFF));
        outFrame.push_back(static_cast<char>(len & 0xFF));
    } else {
        outFrame.push_back(static_cast<char>(0x80 | 127));
        for (int shift = 56; shift >= 0; shift -= 8) {
            outFrame.push_back(static_cast<char>((static_cast<uint64_t>(len) >> shift) & 0xFF));
        }
    }
    unsigned char mask[4] = {0};
    if (RAND_bytes(mask, 4) != 1) return false;
    outFrame.append(reinterpret_cast<const char*>(mask), 4);
    for (size_t i = 0; i < len; ++i) {
        outFrame.push_back(static_cast<char>(static_cast<unsigned char>(payload[i]) ^ mask[i & 3]));
    }
    return true;
}

static void wsSendCloseFrame(const std::shared_ptr<WebSocketState>& ws, uint16_t code, const std::string& reason = "") {
    if (ws->closeSent) return;
    ws->closeSent = true;
    std::string payload;
    payload.push_back(static_cast<char>((code >> 8) & 0xFF));
    payload.push_back(static_cast<char>(code & 0xFF));
    if (!reason.empty()) {
        payload.append(truncateUtf8(reason, 123)); // L2: safe UTF-8 truncation
    }
    std::string frame;
    if (buildWsFrame(0x8, payload, frame)) {
        wsSendTransport(ws, frame, nullptr, 0, true);
    }
    if (ws->useTls && ws->ssl && ws->tlsHandshakeDone) {
        ERR_clear_error();
        SSL_shutdown(ws->ssl);
        ERR_clear_error();
        wsFlushTlsOutput(ws, nullptr, 0, true);
    }
}

static void wsSendUpgradeRequest(const std::shared_ptr<WebSocketState>& ws) {
    unsigned char rnd[16];
    if (RAND_bytes(rnd, sizeof(rnd)) != 1) {
        closeWebSocketState(ws, "ws_connect(): RNG failure generating Sec-WebSocket-Key");
        return;
    }
    std::string key = base64Encode(rnd, sizeof(rnd));
    ws->expectedAcceptKey = computeWsAcceptKey(key);

    std::string hostHeader = (ws->host.find(':') != std::string::npos) ? ("[" + ws->host + "]") : ws->host;
    bool isDefaultPort = (!ws->useTls && ws->port == 80) || (ws->useTls && ws->port == 443);
    if (!isDefaultPort) {
        hostHeader += ":" + std::to_string(ws->port);
    }

    std::string req = "GET " + ws->path + " HTTP/1.1\r\n";
    req += "Host: " + hostHeader + "\r\n";
    req += "Upgrade: websocket\r\n";
    req += "Connection: Upgrade\r\n";
    req += "Sec-WebSocket-Key: " + key + "\r\n";
    req += "Sec-WebSocket-Version: 13\r\n";
    req += ws->extraHeaders;
    req += "\r\n";
    wsSendTransport(ws, req);
}

// C3: Always push (pause stops frame loop)
static void wsDeliverMessage(const std::shared_ptr<WebSocketState>& ws, const std::string& type, const std::string& payload) {
    WebSocketState::WsMsg msg{type, payload};
    if (!ws->recvWaiters.empty()) {
        auto fut = ws->recvWaiters.front();
        ws->recvWaiters.pop_front();
        fut->set(makeWsMsgDict(msg));
        EventLoop::instance().release();
    } else {
        ws->msgQueue.push_back(std::move(msg));
    }
}

static void wsMaybePauseRead(const std::shared_ptr<WebSocketState>& ws) {
    if (!ws->readingPaused && !ws->closing &&
        (ws->msgQueue.size() >= kWsMsgQueueCap || ws->inAvail() >= kWsReadHighWater)) {
        ws->readingPaused = true;
        uv_read_stop(reinterpret_cast<uv_stream_t*>(&ws->handle));
    }
}

static void wsProcessPlaintext(const std::shared_ptr<WebSocketState>& ws);

// H2: Pause frame loop only on msgQueue full; drain buffered frames on recv(), then resume uv_read_start
static void wsMaybeResumeRead(const std::shared_ptr<WebSocketState>& ws) {
    if (!ws->closing && ws->open && ws->msgQueue.size() < kWsMsgQueueCap / 2) {
        if (ws->inAvail() > 0) {
            wsProcessPlaintext(ws);
        }
        if (ws->readingPaused && !ws->closing && ws->open &&
            ws->msgQueue.size() < kWsMsgQueueCap && ws->inAvail() <= kWsReadLowWater) {
            ws->readingPaused = false;
            uv_read_start(reinterpret_cast<uv_stream_t*>(&ws->handle), onPooledAlloc, onWsRead);
        }
    }
}

static void wsProcessPlaintext(const std::shared_ptr<WebSocketState>& ws) {
    if (!ws->wsHandshakeDone) {
        size_t hdrEnd = ws->inBuf.find("\r\n\r\n", ws->inOffset);
        if (hdrEnd == std::string::npos) {
            if (ws->inAvail() > kWsMaxHeaderBytes) {
                closeWebSocketState(ws, "WebSocket handshake headers exceeded limit");
            }
            return;
        }
        size_t hdrLen = hdrEnd - ws->inOffset;
        if (hdrLen > kWsMaxHeaderBytes) {
            closeWebSocketState(ws, "WebSocket handshake headers exceeded limit");
            return;
        }
        std::string hdrs = ws->inBuf.substr(ws->inOffset, hdrLen);
        ws->consumeIn(hdrLen + 4);

        size_t firstLineEnd = hdrs.find("\r\n");
        std::string statusLine = (firstLineEnd == std::string::npos) ? hdrs : hdrs.substr(0, firstLineEnd);
        if (statusLine.rfind("HTTP/1.1 101", 0) != 0 ||
            (statusLine.size() > 12 && statusLine[12] != ' ')) {
            closeWebSocketState(ws, "WebSocket handshake failed: expected HTTP/1.1 101");
            return;
        }

        std::string acceptVal;
        bool hasUpgradeWs = false;
        bool hasConnUpgrade = false;
        size_t linePos = (firstLineEnd == std::string::npos) ? hdrs.size() : firstLineEnd + 2;
        while (linePos < hdrs.size()) {
            size_t next = hdrs.find("\r\n", linePos);
            std::string line = (next == std::string::npos) ? hdrs.substr(linePos) : hdrs.substr(linePos, next - linePos);
            linePos = (next == std::string::npos) ? hdrs.size() : next + 2;
            auto colon = line.find(':');
            if (colon == std::string::npos) continue;
            std::string k = line.substr(0, colon);
            std::string v = line.substr(colon + 1);
            std::transform(k.begin(), k.end(), k.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            size_t first = v.find_first_not_of(" \t");
            size_t last = v.find_last_not_of(" \t");
            v = (first == std::string::npos) ? "" : v.substr(first, last - first + 1);
            if (k == "sec-websocket-accept") {
                acceptVal = v;
            } else if (k == "upgrade") {
                std::string lv = v;
                std::transform(lv.begin(), lv.end(), lv.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (lv == "websocket") hasUpgradeWs = true;
            } else if (k == "connection") {
                std::string lv = v;
                std::transform(lv.begin(), lv.end(), lv.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                size_t p = 0;
                while (p < lv.size()) {
                    size_t comma = lv.find(',', p);
                    std::string tok = (comma == std::string::npos) ? lv.substr(p) : lv.substr(p, comma - p);
                    size_t tf = tok.find_first_not_of(" \t");
                    size_t tl = tok.find_last_not_of(" \t");
                    if (tf != std::string::npos && tok.substr(tf, tl - tf + 1) == "upgrade") {
                        hasConnUpgrade = true;
                        break;
                    }
                    p = (comma == std::string::npos) ? lv.size() : comma + 1;
                }
            }
        }
        if (!hasUpgradeWs || !hasConnUpgrade || acceptVal != ws->expectedAcceptKey) {
            closeWebSocketState(ws, "WebSocket handshake failed: invalid Upgrade/Connection/Sec-WebSocket-Accept headers");
            return;
        }

        ws->wsHandshakeDone = true;
        ws->open = true;
        stopWsHandshakeTimer(ws); // H4: Handshake succeeded, cancel timeout timer
        if (ws->connectFut && !ws->connectFut->isReady()) {
            g_registry.maybeReap();
            auto inst = std::make_shared<EZInstance>(g_wsClass);
            CycleCollector::instance().track(inst, ValueType::INSTANCE);
            std::shared_ptr<WebSocketState> displaced;
            {
                std::lock_guard<std::mutex> lk(g_registry.mtx);
                auto it = g_registry.wsSockets.find(inst.get());
                if (it != g_registry.wsSockets.end()) displaced = it->second.state;
                ws->ownerKey = inst.get();
                g_registry.wsSockets[inst.get()] = SocketRegistry::WsEntry{inst, ws};
            }
            if (displaced) closeWebSocketState(displaced);
            ws->connectFut->set(Value(inst));
            EventLoop::instance().release();
        }
    }

    // H2: Stop parsing frames only when msgQueue is full
    while (ws->msgQueue.size() < kWsMsgQueueCap && !ws->closing && ws->inAvail() >= 2) {
        const auto* b = reinterpret_cast<const unsigned char*>(ws->inBuf.data() + ws->inOffset);
        size_t avail = ws->inAvail();
        bool fin = (b[0] & 0x80) != 0;
        int rsv = (b[0] & 0x70);
        int opcode = b[0] & 0x0F;
        bool masked = (b[1] & 0x80) != 0;
        uint64_t len = b[1] & 0x7F;
        size_t pos = 2;

        if (rsv != 0 || masked) {
            wsSendCloseFrame(ws, 1002, "Protocol error");
            closeWebSocketState(ws, "WebSocket protocol error (RSV or masked server frame)", true);
            return;
        }

        if (len == 126) {
            if (avail < pos + 2) return;
            len = (static_cast<uint64_t>(b[pos]) << 8) | b[pos + 1];
            pos += 2;
        } else if (len == 127) {
            if (avail < pos + 8) return;
            len = 0;
            for (int i = 0; i < 8; ++i) len = (len << 8) | b[pos + i];
            pos += 8;
        }

        if (opcode >= 0x8 && (!fin || len > 125)) {
            wsSendCloseFrame(ws, 1002, "Invalid control frame");
            closeWebSocketState(ws, "WebSocket protocol error (invalid control frame)", true);
            return;
        }

        if (len > kWsMaxMessageBytes) {
            wsSendCloseFrame(ws, 1009, "Message too big");
            closeWebSocketState(ws, "WebSocket frame exceeds 16 MB limit", true);
            return;
        }

        size_t ulen = static_cast<size_t>(len);
        if (avail - pos < ulen) return;

        std::string payload(ws->inBuf.data() + ws->inOffset + pos, ulen);
        ws->consumeIn(pos + ulen);

        if (opcode == 0x8) {
            if (payload.size() == 1) {
                wsSendCloseFrame(ws, 1002, "Invalid close payload");
                closeWebSocketState(ws, "WebSocket protocol error (1-byte close payload)", true);
                return;
            }
            uint16_t code = 1000;
            if (payload.size() >= 2) {
                code = (static_cast<uint16_t>(static_cast<unsigned char>(payload[0])) << 8) |
                       static_cast<unsigned char>(payload[1]);
                if (!isValidWsCloseCode(code)) {
                    wsSendCloseFrame(ws, 1002, "Invalid close code");
                    closeWebSocketState(ws, "WebSocket protocol error (invalid close code)", true);
                    return;
                }
            }
            wsSendCloseFrame(ws, code);
            closeWebSocketState(ws, "", true);
            return;
        } else if (opcode == 0x9) { // M3: Bound outbound pong queue for both ws:// and wss://
            if (ws->pendingWrites + ws->tlsSendQueue.size() < kWsMaxOutQueue) {
                std::string pong;
                if (buildWsFrame(0xA, payload, pong)) {
                    wsSendTransport(ws, pong);
                }
            }
        } else if (opcode == 0xA) {
            // Pong ignored
        } else if (opcode == 0x1 || opcode == 0x2) {
            if (ws->fragOpcode != 0) {
                wsSendCloseFrame(ws, 1002, "Unexpected data frame during fragmentation");
                closeWebSocketState(ws, "WebSocket protocol error (nested data frame)", true);
                return;
            }
            if (fin) {
                if (opcode == 0x1 && !isValidUtf8(payload)) {
                    wsSendCloseFrame(ws, 1007, "Invalid UTF-8");
                    closeWebSocketState(ws, "WebSocket invalid UTF-8 in text frame", true);
                    return;
                }
                wsDeliverMessage(ws, opcode == 0x1 ? "text" : "binary", payload);
                wsMaybePauseRead(ws);
            } else {
                ws->fragOpcode = opcode;
                ws->fragBuf = std::move(payload);
            }
        } else if (opcode == 0x0) {
            if (ws->fragOpcode == 0) {
                wsSendCloseFrame(ws, 1002, "Unexpected continuation frame");
                closeWebSocketState(ws, "WebSocket protocol error (orphan continuation)", true);
                return;
            }
            if (ws->fragBuf.size() + payload.size() > kWsMaxMessageBytes) {
                wsSendCloseFrame(ws, 1009, "Message too big");
                closeWebSocketState(ws, "WebSocket reassembled message exceeds 16 MB limit", true);
                return;
            }
            ws->fragBuf.append(payload);
            if (fin) {
                int origOp = ws->fragOpcode;
                std::string full = std::move(ws->fragBuf);
                ws->fragBuf.clear();
                ws->fragOpcode = 0;
                if (origOp == 0x1 && !isValidUtf8(full)) {
                    wsSendCloseFrame(ws, 1007, "Invalid UTF-8");
                    closeWebSocketState(ws, "WebSocket invalid UTF-8 in text message", true);
                    return;
                }
                wsDeliverMessage(ws, origOp == 0x1 ? "text" : "binary", full);
                wsMaybePauseRead(ws);
            }
        } else {
            wsSendCloseFrame(ws, 1002, "Unsupported opcode");
            closeWebSocketState(ws, "WebSocket unsupported opcode", true);
            return;
        }
    }
}

static void onWsRead(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf) {
    auto* holder = static_cast<std::shared_ptr<WebSocketState>*>(stream->data);
    std::shared_ptr<WebSocketState> ws = holder ? *holder : nullptr;
    if (ws) {
        if (nread > 0) {
            if (!ws->useTls) {
                ws->inBuf.append(buf->base, static_cast<size_t>(nread));
                wsProcessPlaintext(ws);
            } else {
                BIO_write(ws->rbio, buf->base, static_cast<int>(nread));
                if (!ws->tlsHandshakeDone) {
                    ERR_clear_error(); // H1
                    int rc = SSL_do_handshake(ws->ssl);
                    wsFlushTlsOutput(ws);
                    if (rc == 1) {
                        ws->tlsHandshakeDone = true;
                        wsSendUpgradeRequest(ws);
                    } else {
                        int err = SSL_get_error(ws->ssl, rc);
                        if (err != SSL_ERROR_WANT_READ && err != SSL_ERROR_WANT_WRITE) {
                            long vres = SSL_get_verify_result(ws->ssl);
                            std::string msg = "WebSocket TLS handshake failed";
                            if (vres != X509_V_OK) {
                                msg += std::string(": ") + X509_verify_cert_error_string(vres);
                            }
                            ERR_clear_error();
                            closeWebSocketState(ws, msg);
                        }
                    }
                }
                if (ws->tlsHandshakeDone && !ws->closing) {
                    wsPumpTlsSendQueue(ws);
                    char plain[8192];
                    while (!ws->closing && !ws->readingPaused) {
                        ERR_clear_error(); // H1
                        int r = SSL_read(ws->ssl, plain, sizeof(plain));
                        if (r > 0) {
                            ws->inBuf.append(plain, static_cast<size_t>(r));
                        } else {
                            int err = SSL_get_error(ws->ssl, r);
                            if (err == SSL_ERROR_ZERO_RETURN) {
                                wsFlushTlsOutput(ws);
                                if (ws->inAvail() > 0) wsProcessPlaintext(ws);
                                closeWebSocketState(ws);
                                freePooledBuf(buf);
                                return;
                            }
                            if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
                                break;
                            }
                            ERR_clear_error();
                            closeWebSocketState(ws, "WebSocket TLS read error");
                            freePooledBuf(buf);
                            return;
                        }
                    }
                    wsFlushTlsOutput(ws);
                    if (ws->inAvail() > 0 && !ws->readingPaused) wsProcessPlaintext(ws);
                }
            }
        } else if (nread < 0) {
            std::string err = (nread == UV_EOF) ? "" : (std::string("WebSocket read error: ") + uv_strerror(static_cast<int>(nread)));
            closeWebSocketState(ws, err);
        }
    }
    freePooledBuf(buf);
}

static std::shared_ptr<WebSocketState> getWsState(const Value& self) {
    if (!self.isInstance()) return nullptr;
    auto instPtr = self.asInstance();
    std::lock_guard<std::mutex> lk(g_registry.mtx);
    auto it = g_registry.wsSockets.find(instPtr.get());
    if (it == g_registry.wsSockets.end()) return nullptr;
    auto locked = it->second.owner.lock();
    if (!locked || locked.get() != instPtr.get()) return nullptr;
    return it->second.state;
}

// C2: Dedicated close-then-retry helper for ws_connect getaddrinfo fallback
struct WsConnectAttempt {
    std::shared_ptr<WebSocketState> ws;
    struct addrinfo* resHead = nullptr;
    struct addrinfo* curr = nullptr;

    ~WsConnectAttempt() {
        if (resHead) uv_freeaddrinfo(resHead);
    }

    void tryAddr(const struct sockaddr* addr);
};

static void onWsRetryClose(uv_handle_t* h) {
    auto* holder = static_cast<std::shared_ptr<WebSocketState>*>(h->data);
    std::shared_ptr<WebSocketState> w = *holder;
    delete holder;
    w->handleInitialized = false;
    WsConnectAttempt* att = w->pendingRetryAttempt;
    w->pendingRetryAttempt = nullptr;
    if (!att) return;
    if (!w->closing && att->curr && att->curr->ai_next) {
        att->curr = att->curr->ai_next;
        att->tryAddr(att->curr->ai_addr);
        return;
    }
    delete att;
}

void WsConnectAttempt::tryAddr(const struct sockaddr* addr) {
    if (ws->closing) {
        delete this;
        return;
    }
    std::string rebindErr;
    if (isDisallowedRebindAddr(addr, ws->host, rebindErr)) {
        if (curr && curr->ai_next) {
            curr = curr->ai_next;
            tryAddr(curr->ai_addr);
            return;
        }
        closeWebSocketState(ws, rebindErr);
        delete this;
        return;
    }

    uv_tcp_init(EventLoop::instance().getLoop(), &ws->handle);
    ws->handleInitialized = true;
    ws->handle.data = new std::shared_ptr<WebSocketState>(ws);
    uv_unref(reinterpret_cast<uv_handle_t*>(&ws->handle));

    struct WsConnReq {
        uv_connect_t req;
        WsConnectAttempt* attempt;
    };
    auto* cr = new WsConnReq{uv_connect_t{}, this};
    cr->req.data = cr;

    int rc = uv_tcp_connect(&cr->req, &ws->handle, addr,
        [](uv_connect_t* req, int status) {
            auto* cr = static_cast<WsConnReq*>(req->data);
            auto* att = cr->attempt;
            auto w = att->ws;
            delete cr;
            if (w->closing) {
                delete att;
                return;
            }
            if (status < 0) {
                if (att->curr && att->curr->ai_next && w->handleInitialized &&
                    !uv_is_closing(reinterpret_cast<uv_handle_t*>(&w->handle))) {
                    // C2: Wait for uv_close callback before re-initializing w->handle
                    w->pendingRetryAttempt = att;
                    uv_close(reinterpret_cast<uv_handle_t*>(&w->handle), onWsRetryClose);
                    return;
                }
                closeWebSocketState(w, std::string("ws_connect() failed: ") + uv_strerror(status));
                delete att;
                return;
            }
            delete att;
            uv_tcp_keepalive(&w->handle, 1, 60); // H4
            uv_read_start(reinterpret_cast<uv_stream_t*>(&w->handle), onPooledAlloc, onWsRead);
            if (w->useTls) {
                w->sslCtx = getSharedWsSslCtx(w->insecure);
                if (!w->sslCtx) {
                    closeWebSocketState(w, "ws_connect() SSL_CTX init failed");
                    return;
                }
                w->ssl = SSL_new(w->sslCtx);
                if (!w->ssl) {
                    closeWebSocketState(w, "ws_connect() SSL_new failed");
                    return;
                }
                w->rbio = BIO_new(BIO_s_mem());
                w->wbio = BIO_new(BIO_s_mem());
                if (!w->rbio || !w->wbio) {
                    if (w->rbio) { BIO_free(w->rbio); w->rbio = nullptr; }
                    if (w->wbio) { BIO_free(w->wbio); w->wbio = nullptr; }
                    closeWebSocketState(w, "ws_connect() BIO_new failed");
                    return;
                }
                SSL_set_bio(w->ssl, w->rbio, w->wbio);

                bool isIp = isIpLiteral(w->host);
                if (!isIp) {
                    SSL_set_tlsext_host_name(w->ssl, w->host.c_str());
                }
                if (!w->insecure) {
                    if (isIp) {
                        X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(w->ssl), w->host.c_str());
                    } else {
                        SSL_set1_host(w->ssl, w->host.c_str());
                    }
                }
                SSL_set_connect_state(w->ssl);
                ERR_clear_error(); // H1
                SSL_do_handshake(w->ssl);
                wsFlushTlsOutput(w);
            } else {
                wsSendUpgradeRequest(w);
            }
        });
    if (rc < 0) {
        delete cr;
        if (curr && curr->ai_next && ws->handleInitialized &&
            !uv_is_closing(reinterpret_cast<uv_handle_t*>(&ws->handle))) {
            ws->pendingRetryAttempt = this;
            uv_close(reinterpret_cast<uv_handle_t*>(&ws->handle), onWsRetryClose);
            return;
        }
        closeWebSocketState(ws, std::string("ws_connect() error: ") + uv_strerror(rc));
        delete this;
    }
}

} // namespace

// ============================================================================
// Registration
// ============================================================================

void registerSocketBuiltins(RuntimeContext& interp) {
    // ---- TcpSocket class ----
    g_tcpSocketClass = std::make_shared<EZClass>("TcpSocket");
    CycleCollector::instance().track(g_tcpSocketClass, ValueType::CLASS);

    g_tcpSocketClass->setMethod("read", Value::makeNativeFunction("read", -1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto st = getTcpSocketState(args[0]);
            if (!st) { interp.throwException("NetworkError", "Invalid TcpSocket", 0, ""); return Value(); }
            size_t maxBytes = 0;
            if (args.size() > 1 && args[1].isNumber()) {
                double n = args[1].asNumber();
                if (std::isfinite(n) && n > 0) maxBytes = static_cast<size_t>(n);
            }
            ensureTcpReading(st);
            auto fut = std::make_shared<EZFuture>();
            EventLoop::instance().retain();
            st->readWaiters.push_back({fut, maxBytes, 0});
            drainTcpReadWaiters(st);
            return Value::makeFuture(fut);
        }));

    g_tcpSocketClass->setMethod("readBytes", Value::makeNativeFunction("readBytes", -1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto st = getTcpSocketState(args[0]);
            if (!st) { interp.throwException("NetworkError", "Invalid TcpSocket", 0, ""); return Value(); }
            size_t maxBytes = 0;
            if (args.size() > 1 && args[1].isNumber()) {
                double n = args[1].asNumber();
                if (std::isfinite(n) && n > 0) maxBytes = static_cast<size_t>(n);
            }
            ensureTcpReading(st);
            auto fut = std::make_shared<EZFuture>();
            EventLoop::instance().retain();
            st->readWaiters.push_back({fut, maxBytes, 1});
            drainTcpReadWaiters(st);
            return Value::makeFuture(fut);
        }));

    g_tcpSocketClass->setMethod("readBuffer", Value::makeNativeFunction("readBuffer", -1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto st = getTcpSocketState(args[0]);
            if (!st) { interp.throwException("NetworkError", "Invalid TcpSocket", 0, ""); return Value(); }
            size_t maxBytes = 0;
            if (args.size() > 1 && args[1].isNumber()) {
                double n = args[1].asNumber();
                if (std::isfinite(n) && n > 0) maxBytes = static_cast<size_t>(n);
            }
            ensureTcpReading(st);
            auto fut = std::make_shared<EZFuture>();
            EventLoop::instance().retain();
            st->readWaiters.push_back({fut, maxBytes, 2});
            drainTcpReadWaiters(st);
            return Value::makeFuture(fut);
        }));

    g_tcpSocketClass->setMethod("write", Value::makeNativeFunction("write", 1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto st = getTcpSocketState(args[0]);
            if (!st) { interp.throwException("NetworkError", "Invalid TcpSocket", 0, ""); return Value(); }
            std::string payload, err;
            if (!extractBytesFromValue(args[1], payload, err)) {
                interp.throwException("TypeError", "TcpSocket.write(): " + err, 0, "");
                return Value();
            }
            auto fut = std::make_shared<EZFuture>();
            if (!st->open || st->closing) {
                fut->setError("TcpSocket is closed");
                return Value::makeFuture(fut);
            }
            if (payload.empty()) {
                fut->set(Value(0.0));
                return Value::makeFuture(fut);
            }
            EventLoop::instance().retain();
            auto* wr = new TcpWriteReq();
            wr->data = std::move(payload);
            buildChunkedUvBufs(wr->data, wr->bufs);
            wr->fut = fut;
            wr->sock = st;
            wr->req.data = wr;
            int rc = uv_write(&wr->req, reinterpret_cast<uv_stream_t*>(&st->handle),
                              wr->bufs.data(), static_cast<unsigned int>(wr->bufs.size()), onTcpWriteDone);
            if (rc < 0) {
                fut->setError(std::string("TCP write error: ") + uv_strerror(rc));
                EventLoop::instance().release();
                delete wr;
            }
            return Value::makeFuture(fut);
        }));

    g_tcpSocketClass->setMethod("close", Value::makeNativeFunction("close", 0,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto st = getTcpSocketState(args[0]);
            if (st) closeTcpSocketState(st);
            return Value();
        }));

    g_tcpSocketClass->setMethod("isOpen", Value::makeNativeFunction("isOpen", 0,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto st = getTcpSocketState(args[0]);
            return Value(st && st->open && !st->closing);
        }));

    // M3: Explicit readability check (false after peer EOF and drained buffer)
    g_tcpSocketClass->setMethod("isReadable", Value::makeNativeFunction("isReadable", 0,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto st = getTcpSocketState(args[0]);
            return Value(st && st->open && !st->closing && (!st->eof || st->unreadBytes() > 0));
        }));

    g_tcpSocketClass->setMethod("remoteAddress", Value::makeNativeFunction("remoteAddress", 0,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto st = getTcpSocketState(args[0]);
            Value d = Value::makeDictionary();
            if (st) {
                d.asDictionaryPtr()->modifyMap([&](auto& m) {
                    m["host"] = Value(st->remoteHost);
                    m["port"] = Value(static_cast<double>(st->remotePort));
                });
            }
            return d;
        }));

    g_tcpSocketClass->setMethod("localAddress", Value::makeNativeFunction("localAddress", 0,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto st = getTcpSocketState(args[0]);
            Value d = Value::makeDictionary();
            if (st) {
                d.asDictionaryPtr()->modifyMap([&](auto& m) {
                    m["host"] = Value(st->localHost);
                    m["port"] = Value(static_cast<double>(st->localPort));
                });
            }
            return d;
        }));

    g_tcpSocketClass->setMethod("setNoDelay", Value::makeNativeFunction("setNoDelay", 1,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto st = getTcpSocketState(args[0]);
            if (!st || !st->open) return Value(false);
            int en = (args[1].isBool() && args[1].asBool()) ? 1 : 0;
            return Value(uv_tcp_nodelay(&st->handle, en) == 0);
        }));

    g_tcpSocketClass->setMethod("setKeepAlive", Value::makeNativeFunction("setKeepAlive", -1,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto st = getTcpSocketState(args[0]);
            if (!st || !st->open || args.size() < 2) return Value(false);
            int en = (args[1].isBool() && args[1].asBool()) ? 1 : 0;
            unsigned int delay = 60;
            if (args.size() > 2 && args[2].isNumber()) {
                double d = args[2].asNumber();
                if (std::isfinite(d) && d > 0) delay = static_cast<unsigned int>(d);
            }
            return Value(uv_tcp_keepalive(&st->handle, en, delay) == 0);
        }));

    interp.defineGlobal("TcpSocket", Value(g_tcpSocketClass));

    // ---- TcpListener class ----
    g_tcpListenerClass = std::make_shared<EZClass>("TcpListener");
    CycleCollector::instance().track(g_tcpListenerClass, ValueType::CLASS);

    g_tcpListenerClass->setMethod("accept", Value::makeNativeFunction("accept", 0,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto lst = getTcpListenerState(args[0]);
            auto fut = std::make_shared<EZFuture>();
            if (!lst || lst->closing || !lst->listening) {
                fut->setError("TcpListener is closed");
                return Value::makeFuture(fut);
            }
            if (!lst->pendingConns.empty()) {
                auto client = lst->pendingConns.front();
                lst->pendingConns.pop_front();
                ensureTcpReading(client); // M4: Start reading on accept
                fut->set(wrapTcpSocket(client));
                return Value::makeFuture(fut);
            }
            EventLoop::instance().retain();
            lst->acceptWaiters.push_back(fut);
            return Value::makeFuture(fut);
        }));

    g_tcpListenerClass->setMethod("port", Value::makeNativeFunction("port", 0,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto lst = getTcpListenerState(args[0]);
            return Value(lst ? static_cast<double>(lst->boundPort) : 0.0);
        }));

    g_tcpListenerClass->setMethod("host", Value::makeNativeFunction("host", 0,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto lst = getTcpListenerState(args[0]);
            return Value(lst ? lst->boundHost : std::string(""));
        }));

    g_tcpListenerClass->setMethod("isListening", Value::makeNativeFunction("isListening", 0,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto lst = getTcpListenerState(args[0]);
            return Value(lst && lst->listening && !lst->closing);
        }));

    g_tcpListenerClass->setMethod("close", Value::makeNativeFunction("close", 0,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto lst = getTcpListenerState(args[0]);
            if (lst) closeTcpListenerState(lst);
            return Value();
        }));

    interp.defineGlobal("TcpListener", Value(g_tcpListenerClass));

    // ---- UdpSocket class ----
    g_udpSocketClass = std::make_shared<EZClass>("UdpSocket");
    CycleCollector::instance().track(g_udpSocketClass, ValueType::CLASS);

    g_udpSocketClass->setMethod("send", Value::makeNativeFunction("send", 3,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto st = getUdpSocketState(args[0]);
            if (!st) { interp.throwException("NetworkError", "Invalid UdpSocket", 0, ""); return Value(); }
            if (!args[1].isString()) { interp.throwException("TypeError", "UdpSocket.send() expects string host", 0, ""); return Value(); }
            int port = 0;
            if (!validatePortArg(interp, args[2], false, "UdpSocket.send()", port)) return Value();
            std::string host = args[1].asString();
            std::string payload, err;
            if (!extractBytesFromValue(args[3], payload, err)) {
                interp.throwException("TypeError", "UdpSocket.send(): " + err, 0, "");
                return Value();
            }
            if (!SecurityPolicy::checkNet(interp, "udp://" + host + ":" + std::to_string(port))) {
                return Value();
            }
            auto fut = std::make_shared<EZFuture>();
            if (!st->open || st->closing) {
                fut->setError("UdpSocket is closed");
                return Value::makeFuture(fut);
            }
            struct sockaddr_storage ss;
            if (!parseLiteralAddr(host, port, ss)) {
                fut->setError("UdpSocket.send(): Invalid literal IP address '" + host + "'");
                return Value::makeFuture(fut);
            }
            EventLoop::instance().retain();
            auto* sr = new UdpSendReq();
            sr->data = std::move(payload);
            buildChunkedUvBufs(sr->data, sr->bufs);
            sr->fut = fut;
            sr->sock = st;
            sr->req.data = sr;
            int rc = uv_udp_send(&sr->req, &st->handle, sr->bufs.data(),
                                 static_cast<unsigned int>(sr->bufs.size()),
                                 reinterpret_cast<const struct sockaddr*>(&ss), onUdpSendDone);
            if (rc < 0) {
                fut->setError(std::string("UDP send error: ") + uv_strerror(rc));
                EventLoop::instance().release();
                delete sr;
            }
            return Value::makeFuture(fut);
        }));

    g_udpSocketClass->setMethod("recv", Value::makeNativeFunction("recv", 0,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto st = getUdpSocketState(args[0]);
            auto fut = std::make_shared<EZFuture>();
            if (!st || !st->open || st->closing) {
                fut->setError("UdpSocket is closed");
                return Value::makeFuture(fut);
            }
            if (!st->recvQueue.empty()) {
                auto pkt = std::move(st->recvQueue.front());
                st->recvQueue.pop_front();
                fut->set(makeUdpPacketDict(pkt));
                return Value::makeFuture(fut);
            }
            EventLoop::instance().retain();
            st->recvWaiters.push_back(fut);
            return Value::makeFuture(fut);
        }));

    g_udpSocketClass->setMethod("port", Value::makeNativeFunction("port", 0,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto st = getUdpSocketState(args[0]);
            return Value(st ? static_cast<double>(st->boundPort) : 0.0);
        }));

    g_udpSocketClass->setMethod("isOpen", Value::makeNativeFunction("isOpen", 0,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto st = getUdpSocketState(args[0]);
            return Value(st && st->open && !st->closing);
        }));

    g_udpSocketClass->setMethod("close", Value::makeNativeFunction("close", 0,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto st = getUdpSocketState(args[0]);
            if (st) closeUdpSocketState(st);
            return Value();
        }));

    interp.defineGlobal("UdpSocket", Value(g_udpSocketClass));

    // ---- WebSocket class ----
    g_wsClass = std::make_shared<EZClass>("WebSocket");
    CycleCollector::instance().track(g_wsClass, ValueType::CLASS);

    g_wsClass->setMethod("send", Value::makeNativeFunction("send", 1,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto ws = getWsState(args[0]);
            auto fut = std::make_shared<EZFuture>();
            if (!ws || !ws->open || ws->closing) {
                fut->setError("WebSocket is closed");
                return Value::makeFuture(fut);
            }
            std::string text = args[1].toString();
            std::string frame;
            if (!buildWsFrame(0x1, text, frame)) {
                fut->setError("WebSocket RNG failure");
                return Value::makeFuture(fut);
            }
            EventLoop::instance().retain();
            wsSendTransport(ws, frame, fut, text.size());
            return Value::makeFuture(fut);
        }));

    g_wsClass->setMethod("sendBytes", Value::makeNativeFunction("sendBytes", 1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto ws = getWsState(args[0]);
            auto fut = std::make_shared<EZFuture>();
            if (!ws || !ws->open || ws->closing) {
                fut->setError("WebSocket is closed");
                return Value::makeFuture(fut);
            }
            std::string payload, err;
            if (!extractBytesFromValue(args[1], payload, err)) {
                interp.throwException("TypeError", "WebSocket.sendBytes(): " + err, 0, "");
                return Value();
            }
            std::string frame;
            if (!buildWsFrame(0x2, payload, frame)) {
                fut->setError("WebSocket RNG failure");
                return Value::makeFuture(fut);
            }
            EventLoop::instance().retain();
            wsSendTransport(ws, frame, fut, payload.size());
            return Value::makeFuture(fut);
        }));

    g_wsClass->setMethod("ping", Value::makeNativeFunction("ping", -1,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto ws = getWsState(args[0]);
            auto fut = std::make_shared<EZFuture>();
            if (!ws || !ws->open || ws->closing) {
                fut->setError("WebSocket is closed");
                return Value::makeFuture(fut);
            }
            std::string payload = (args.size() > 1) ? args[1].toString() : "";
            if (payload.size() > 125) {
                fut->setError("WebSocket ping payload exceeds 125 bytes");
                return Value::makeFuture(fut);
            }
            std::string frame;
            if (!buildWsFrame(0x9, payload, frame)) {
                fut->setError("WebSocket RNG failure");
                return Value::makeFuture(fut);
            }
            EventLoop::instance().retain();
            wsSendTransport(ws, frame, fut, payload.size());
            return Value::makeFuture(fut);
        }));

    g_wsClass->setMethod("recv", Value::makeNativeFunction("recv", 0,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto ws = getWsState(args[0]);
            auto fut = std::make_shared<EZFuture>();
            if (!ws) {
                fut->setError("Invalid WebSocket");
                return Value::makeFuture(fut);
            }
            if (!ws->msgQueue.empty()) {
                auto msg = std::move(ws->msgQueue.front());
                ws->msgQueue.pop_front();
                fut->set(makeWsMsgDict(msg));
                wsMaybeResumeRead(ws);
                return Value::makeFuture(fut);
            }
            if (!ws->open || ws->closing) {
                fut->set(Value());
                return Value::makeFuture(fut);
            }
            EventLoop::instance().retain();
            ws->recvWaiters.push_back(fut);
            return Value::makeFuture(fut);
        }));

    g_wsClass->setMethod("close", Value::makeNativeFunction("close", -1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            auto ws = getWsState(args[0]);
            uint16_t code = 1000;
            if (args.size() > 1 && !args[1].isNil()) {
                if (!args[1].isNumber()) {
                    interp.throwException("TypeError", "WebSocket.close() code must be an integer", 0, "");
                    return Value();
                }
                double d = args[1].asNumber();
                if (!std::isfinite(d) || std::floor(d) != d || d < 0 || d > 65535 ||
                    !isValidWsCloseCode(static_cast<uint16_t>(d))) {
                    interp.throwException("ValueError", "WebSocket.close() invalid RFC 6455 close code", 0, "");
                    return Value();
                }
                code = static_cast<uint16_t>(d);
            }
            std::string reason = (args.size() > 2) ? args[2].toString() : "";
            if (!isValidUtf8(reason)) { // L2
                interp.throwException("ValueError", "WebSocket.close() reason must be valid UTF-8", 0, "");
                return Value();
            }
            if (ws && !ws->closing) {
                if (ws->open) {
                    wsSendCloseFrame(ws, code, reason);
                    closeWebSocketState(ws, "", true);
                } else {
                    closeWebSocketState(ws);
                }
            }
            return Value();
        }));

    g_wsClass->setMethod("isOpen", Value::makeNativeFunction("isOpen", 0,
        [](RuntimeContext&, const std::vector<Value>& args) -> Value {
            auto ws = getWsState(args[0]);
            return Value(ws && ws->open && !ws->closing);
        }));

    interp.defineGlobal("WebSocket", Value(g_wsClass));

    // ---- Top-level socket functions ----
    interp.defineGlobal("tcp_listen", Value::makeNativeFunction("tcp_listen", 2,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (!args[0].isString()) {
                interp.throwException("TypeError", "tcp_listen(host, port) expects string host", 0, "");
                return Value();
            }
            int port = 0;
            if (!validatePortArg(interp, args[1], true, "tcp_listen()", port)) return Value();
            std::string host = args[0].asString();
            if (!SecurityPolicy::checkNet(interp, "tcp://" + host + ":" + std::to_string(port))) {
                return Value();
            }

            auto fut = std::make_shared<EZFuture>();
            struct sockaddr_storage ss;
            if (!parseLiteralAddr(host, port, ss)) {
                fut->setError("tcp_listen(): Invalid bind address '" + host + "'");
                return Value::makeFuture(fut);
            }

            auto lst = std::make_shared<TcpListenerState>();
            uv_tcp_init(EventLoop::instance().getLoop(), &lst->handle);
            lst->handleInitialized = true;
            lst->handle.data = new std::shared_ptr<TcpListenerState>(lst);
            uv_unref(reinterpret_cast<uv_handle_t*>(&lst->handle));

            int rc = uv_tcp_bind(&lst->handle, reinterpret_cast<const struct sockaddr*>(&ss), 0);
            if (rc < 0) {
                fut->setError(std::string("tcp_listen() bind failed: ") + uv_strerror(rc));
                closeTcpListenerState(lst);
                return Value::makeFuture(fut);
            }
            rc = uv_listen(reinterpret_cast<uv_stream_t*>(&lst->handle), 128, onTcpNewConnection);
            if (rc < 0) {
                fut->setError(std::string("tcp_listen() listen failed: ") + uv_strerror(rc));
                closeTcpListenerState(lst);
                return Value::makeFuture(fut);
            }

            struct sockaddr_storage bound;
            int len = sizeof(bound);
            if (uv_tcp_getsockname(&lst->handle, reinterpret_cast<struct sockaddr*>(&bound), &len) == 0) {
                extractSockAddr(reinterpret_cast<struct sockaddr*>(&bound), lst->boundHost, lst->boundPort);
            } else {
                lst->boundHost = host;
                lst->boundPort = port;
            }
            lst->listening = true;
            fut->set(wrapTcpListener(lst));
            return Value::makeFuture(fut);
        }));

    interp.defineGlobal("tcp_connect", Value::makeNativeFunction("tcp_connect", -1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (args.size() < 2 || !args[0].isString()) {
                interp.throwException("TypeError", "tcp_connect(host, port[, options]) expects (string, int[, dict])", 0, "");
                return Value();
            }
            int port = 0;
            if (!validatePortArg(interp, args[1], false, "tcp_connect()", port)) return Value();
            uint64_t timeoutMs = kWsDefaultTimeoutMs; // M2: default 30s connect timeout
            if (args.size() > 2 && !args[2].isNil()) {
                if (!args[2].isDictionary()) {
                    interp.throwException("TypeError", "tcp_connect() options must be a dictionary", 0, "");
                    return Value();
                }
                const auto opts = args[2].asDictionaryPtr()->getMapCopy();
                if (opts.count("timeoutMs")) {
                    const Value& tv = opts.at("timeoutMs");
                    if (!tv.isNumber()) {
                        interp.throwException("TypeError", "tcp_connect() timeoutMs must be a number", 0, "");
                        return Value();
                    }
                    double t = tv.asNumber();
                    if (!std::isfinite(t) || t < 0) {
                        interp.throwException("ValueError", "tcp_connect() timeoutMs must be >= 0", 0, "");
                        return Value();
                    }
                    timeoutMs = static_cast<uint64_t>(t);
                }
            }
            std::string host = args[0].asString();
            if (!SecurityPolicy::checkNet(interp, "tcp://" + host + ":" + std::to_string(port))) {
                return Value();
            }

            auto fut = std::make_shared<EZFuture>();
            EventLoop::instance().retain();

            struct TcpConnectAttempt : public std::enable_shared_from_this<TcpConnectAttempt> {
                std::shared_ptr<EZFuture> fut;
                std::string origHost;
                struct addrinfo* resHead = nullptr;
                struct addrinfo* curr = nullptr;
                uv_timer_t timer{};
                bool timerInitialized = false;
                bool finished = false;
                std::shared_ptr<TcpSocketState> activeSock;

                ~TcpConnectAttempt() {
                    if (resHead) uv_freeaddrinfo(resHead);
                }

                void stopTimer() {
                    if (timerInitialized) {
                        timerInitialized = false;
                        uv_timer_stop(&timer);
                        if (!uv_is_closing(reinterpret_cast<uv_handle_t*>(&timer))) {
                            uv_close(reinterpret_cast<uv_handle_t*>(&timer),
                                     [](uv_handle_t* h) {
                                         delete static_cast<std::shared_ptr<TcpConnectAttempt>*>(h->data);
                                     });
                        }
                    }
                }

                void fail(const std::string& msg) {
                    if (finished) return;
                    finished = true;
                    stopTimer();
                    if (activeSock) closeTcpSocketState(activeSock);
                    fut->setError(msg);
                    EventLoop::instance().release();
                }

                void succeed(const std::shared_ptr<TcpSocketState>& st) {
                    if (finished) return;
                    finished = true;
                    stopTimer();
                    st->open = true;
                    uv_tcp_keepalive(&st->handle, 1, 60); // M2
                    populateTcpAddresses(st);
                    ensureTcpReading(st);
                    fut->set(wrapTcpSocket(st));
                    EventLoop::instance().release();
                }

                void startTimer(uint64_t ms) {
                    if (ms == 0) return;
                    uv_timer_init(EventLoop::instance().getLoop(), &timer);
                    timerInitialized = true;
                    timer.data = new std::shared_ptr<TcpConnectAttempt>(shared_from_this());
                    uv_unref(reinterpret_cast<uv_handle_t*>(&timer));
                    uv_timer_start(&timer,
                        [](uv_timer_t* t) {
                            auto* holder = static_cast<std::shared_ptr<TcpConnectAttempt>*>(t->data);
                            if (holder && *holder) {
                                (*holder)->fail("tcp_connect() timed out");
                            }
                        },
                        ms, 0);
                }

                void tryAddr(const struct sockaddr* addr) {
                    if (finished) return;
                    std::string rebindErr;
                    if (isDisallowedRebindAddr(addr, origHost, rebindErr)) {
                        if (curr && curr->ai_next) {
                            curr = curr->ai_next;
                            tryAddr(curr->ai_addr);
                            return;
                        }
                        fail(rebindErr);
                        return;
                    }

                    auto st = std::make_shared<TcpSocketState>();
                    activeSock = st;
                    uv_tcp_init(EventLoop::instance().getLoop(), &st->handle);
                    st->handleInitialized = true;
                    st->handle.data = new std::shared_ptr<TcpSocketState>(st);
                    uv_unref(reinterpret_cast<uv_handle_t*>(&st->handle));

                    struct ConnReq {
                        uv_connect_t req;
                        std::shared_ptr<TcpSocketState> st;
                        std::shared_ptr<TcpConnectAttempt> attempt;
                    };
                    auto* cr = new ConnReq{uv_connect_t{}, st, shared_from_this()};
                    cr->req.data = cr;

                    int rc = uv_tcp_connect(&cr->req, &st->handle, addr,
                        [](uv_connect_t* req, int status) {
                            auto* cr = static_cast<ConnReq*>(req->data);
                            auto att = cr->attempt;
                            auto st = cr->st;
                            delete cr;
                            if (att->finished) {
                                closeTcpSocketState(st);
                                return;
                            }
                            if (status < 0) {
                                closeTcpSocketState(st);
                                if (att->curr && att->curr->ai_next) {
                                    att->curr = att->curr->ai_next;
                                    att->tryAddr(att->curr->ai_addr);
                                    return;
                                }
                                att->fail(std::string("tcp_connect() failed: ") + uv_strerror(status));
                            } else {
                                att->succeed(st);
                            }
                        });
                    if (rc < 0) {
                        delete cr;
                        closeTcpSocketState(st);
                        if (curr && curr->ai_next) {
                            curr = curr->ai_next;
                            tryAddr(curr->ai_addr);
                            return;
                        }
                        fail(std::string("tcp_connect() failed: ") + uv_strerror(rc));
                    }
                }
            };

            auto att = std::make_shared<TcpConnectAttempt>();
            att->fut = fut;
            att->origHost = host;
            att->startTimer(timeoutMs);

            struct sockaddr_storage ss;
            if (parseLiteralAddr(host, port, ss)) {
                att->tryAddr(reinterpret_cast<const struct sockaddr*>(&ss));
                return Value::makeFuture(fut);
            }

            struct ResolveReq {
                uv_getaddrinfo_t req;
                std::shared_ptr<TcpConnectAttempt> attempt;
            };
            auto* rr = new ResolveReq{uv_getaddrinfo_t{}, att};
            rr->req.data = rr;

            struct addrinfo hints{};
            hints.ai_family = AF_UNSPEC;
            hints.ai_socktype = SOCK_STREAM;
            std::string portStr = std::to_string(port);
            int rc = uv_getaddrinfo(EventLoop::instance().getLoop(), &rr->req,
                [](uv_getaddrinfo_t* req, int status, struct addrinfo* res) {
                    auto* rr = static_cast<ResolveReq*>(req->data);
                    auto att = rr->attempt;
                    delete rr;
                    if (att->finished) {
                        if (res) uv_freeaddrinfo(res);
                        return;
                    }
                    if (status < 0 || !res) {
                        if (res) uv_freeaddrinfo(res);
                        att->fail(std::string("tcp_connect() DNS failed: ") + uv_strerror(status));
                    } else {
                        att->resHead = res;
                        att->curr = res;
                        att->tryAddr(res->ai_addr);
                    }
                },
                host.c_str(), portStr.c_str(), &hints);
            if (rc < 0) {
                delete rr;
                att->fail(std::string("tcp_connect() DNS error: ") + uv_strerror(rc));
            }
            return Value::makeFuture(fut);
        }));

    interp.defineGlobal("udp_bind", Value::makeNativeFunction("udp_bind", 2,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (!args[0].isString()) {
                interp.throwException("TypeError", "udp_bind(host, port) expects string host", 0, "");
                return Value();
            }
            int port = 0;
            if (!validatePortArg(interp, args[1], true, "udp_bind()", port)) return Value();
            std::string host = args[0].asString();
            if (!SecurityPolicy::checkNet(interp, "udp://" + host + ":" + std::to_string(port))) {
                return Value();
            }
            auto fut = std::make_shared<EZFuture>();
            struct sockaddr_storage ss;
            if (!parseLiteralAddr(host, port, ss)) {
                fut->setError("udp_bind(): Invalid bind address '" + host + "'");
                return Value::makeFuture(fut);
            }
            auto st = std::make_shared<UdpSocketState>();
            uv_udp_init(EventLoop::instance().getLoop(), &st->handle);
            st->handleInitialized = true;
            st->handle.data = new std::shared_ptr<UdpSocketState>(st);
            uv_unref(reinterpret_cast<uv_handle_t*>(&st->handle));

            int rc = uv_udp_bind(&st->handle, reinterpret_cast<const struct sockaddr*>(&ss), UV_UDP_REUSEADDR);
            if (rc < 0) {
                fut->setError(std::string("udp_bind() bind failed: ") + uv_strerror(rc));
                closeUdpSocketState(st);
                return Value::makeFuture(fut);
            }
            rc = uv_udp_recv_start(&st->handle, onPooledAlloc, onUdpRecv);
            if (rc < 0) {
                fut->setError(std::string("udp_bind() recv_start failed: ") + uv_strerror(rc));
                closeUdpSocketState(st);
                return Value::makeFuture(fut);
            }
            struct sockaddr_storage bound;
            int len = sizeof(bound);
            if (uv_udp_getsockname(&st->handle, reinterpret_cast<struct sockaddr*>(&bound), &len) == 0) {
                std::string dummy;
                extractSockAddr(reinterpret_cast<struct sockaddr*>(&bound), dummy, st->boundPort);
            } else {
                st->boundPort = port;
            }
            st->open = true;
            fut->set(wrapUdpSocket(st));
            return Value::makeFuture(fut);
        }));

    interp.defineGlobal("ws_connect", Value::makeNativeFunction("ws_connect", -1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (args.empty() || !args[0].isString()) {
                interp.throwException("TypeError", "ws_connect(url[, options]) expects string URL", 0, "");
                return Value();
            }
            std::string url = args[0].asString();
            if (!SecurityPolicy::checkNet(interp, url)) return Value();

            auto ws = std::make_shared<WebSocketState>();
            std::string rest = url;
            if (rest.rfind("wss://", 0) == 0) {
                ws->useTls = true;
                ws->port = 443;
                rest = rest.substr(6);
            } else if (rest.rfind("ws://", 0) == 0) {
                ws->useTls = false;
                ws->port = 80;
                rest = rest.substr(5);
            } else {
                interp.throwException("ValueError", "ws_connect() URL must start with ws:// or wss://", 0, "");
                return Value();
            }

            auto fragPos = rest.find('#');
            if (fragPos != std::string::npos) rest = rest.substr(0, fragPos);

            auto sepPos = rest.find_first_of("/?");
            std::string hostPort = (sepPos == std::string::npos) ? rest : rest.substr(0, sepPos);
            if (sepPos == std::string::npos) {
                ws->path = "/";
            } else if (rest[sepPos] == '?') {
                ws->path = "/" + rest.substr(sepPos);
            } else {
                ws->path = rest.substr(sepPos);
            }

            // H3: Reject userinfo '@' in authority
            if (hostPort.find('@') != std::string::npos) {
                interp.throwException("ValueError", "ws_connect() userinfo '@' in URL is not supported", 0, "");
                return Value();
            }

            if (hasControlOrCRLF(ws->path, false)) {
                interp.throwException("ValueError", "ws_connect() URL path contains invalid characters or whitespace", 0, "");
                return Value();
            }

            if (!hostPort.empty() && hostPort.front() == '[') {
                auto closeBracket = hostPort.find(']');
                if (closeBracket == std::string::npos) {
                    interp.throwException("ValueError", "ws_connect() malformed IPv6 host in URL", 0, "");
                    return Value();
                }
                ws->host = hostPort.substr(1, closeBracket - 1);
                if (closeBracket + 1 < hostPort.size()) {
                    if (hostPort[closeBracket + 1] != ':' ||
                        !parseStrictPort(hostPort.substr(closeBracket + 2), ws->port)) {
                        interp.throwException("ValueError", "ws_connect() invalid port in URL", 0, "");
                        return Value();
                    }
                }
            } else {
                auto firstColon = hostPort.find(':');
                auto lastColon = hostPort.rfind(':');
                if (firstColon != lastColon) {
                    interp.throwException("ValueError", "ws_connect() unbracketed IPv6 literal in URL", 0, "");
                    return Value();
                }
                if (firstColon != std::string::npos) {
                    ws->host = hostPort.substr(0, firstColon);
                    if (!parseStrictPort(hostPort.substr(firstColon + 1), ws->port)) {
                        interp.throwException("ValueError", "ws_connect() invalid port in URL", 0, "");
                        return Value();
                    }
                } else {
                    ws->host = hostPort;
                }
            }

            if (ws->host.empty() || hasControlOrCRLF(ws->host, false)) {
                interp.throwException("ValueError", "ws_connect() invalid host in URL", 0, "");
                return Value();
            }

            if (args.size() > 1 && args[1].isDictionary()) {
                const auto opts = args[1].asDictionaryPtr()->getMapCopy();
                if (opts.count("insecure") && opts.at("insecure").isBool() && opts.at("insecure").asBool()) {
                    ws->insecure = true;
                }
                if (opts.count("timeoutMs")) { // L2
                    const Value& tv = opts.at("timeoutMs");
                    if (!tv.isNumber()) {
                        interp.throwException("TypeError", "ws_connect() timeoutMs must be a number", 0, "");
                        return Value();
                    }
                    double t = tv.asNumber();
                    if (!std::isfinite(t) || t < 0) {
                        interp.throwException("ValueError", "ws_connect() timeoutMs must be >= 0", 0, "");
                        return Value();
                    }
                    ws->connectTimeoutMs = static_cast<uint64_t>(t);
                }
                if (opts.count("headers") && opts.at("headers").isDictionary()) {
                    for (const auto& kv : opts.at("headers").asDictionaryPtr()->getMapCopy()) {
                        std::string hk = kv.first;
                        std::string hv = kv.second.toString();
                        if (!isValidHeaderName(hk) || hasControlOrCRLF(hv, true)) {
                            interp.throwException("ValueError", "ws_connect() invalid header name or value", 0, "");
                            return Value();
                        }
                        if (isReservedWsHeader(hk)) {
                            interp.throwException("ValueError", "ws_connect() cannot override reserved header '" + hk + "'", 0, "");
                            return Value();
                        }
                        ws->extraHeaders += hk + ": " + hv + "\r\n";
                    }
                }
            }

            auto fut = std::make_shared<EZFuture>();
            ws->connectFut = fut;
            EventLoop::instance().retain();

            // H4: Handshake timeout timer (covers DNS + TCP + TLS + WS Upgrade)
            if (ws->connectTimeoutMs > 0) {
                uv_timer_init(EventLoop::instance().getLoop(), &ws->handshakeTimer);
                ws->timerInitialized = true;
                ws->handshakeTimer.data = new std::shared_ptr<WebSocketState>(ws);
                uv_unref(reinterpret_cast<uv_handle_t*>(&ws->handshakeTimer));
                uv_timer_start(&ws->handshakeTimer,
                    [](uv_timer_t* t) {
                        auto* holder = static_cast<std::shared_ptr<WebSocketState>*>(t->data);
                        if (holder && *holder) {
                            closeWebSocketState(*holder, "ws_connect() handshake timed out");
                        }
                    },
                    ws->connectTimeoutMs, 0);
            }

            struct sockaddr_storage ss;
            if (parseLiteralAddr(ws->host, ws->port, ss)) {
                auto* att = new WsConnectAttempt{ws, nullptr, nullptr};
                att->tryAddr(reinterpret_cast<const struct sockaddr*>(&ss));
                return Value::makeFuture(fut);
            }

            struct WsResolveReq {
                uv_getaddrinfo_t req;
                std::shared_ptr<WebSocketState> ws;
            };
            auto* rr = new WsResolveReq{uv_getaddrinfo_t{}, ws};
            rr->req.data = rr;

            struct addrinfo hints{};
            hints.ai_family = AF_UNSPEC;
            hints.ai_socktype = SOCK_STREAM;
            std::string portStr = std::to_string(ws->port);
            int rc = uv_getaddrinfo(EventLoop::instance().getLoop(), &rr->req,
                [](uv_getaddrinfo_t* req, int status, struct addrinfo* res) {
                    auto* rr = static_cast<WsResolveReq*>(req->data);
                    auto w = rr->ws;
                    delete rr;
                    if (w->closing) {
                        if (res) uv_freeaddrinfo(res);
                        return;
                    }
                    if (status < 0 || !res) {
                        if (res) uv_freeaddrinfo(res);
                        closeWebSocketState(w, std::string("ws_connect() DNS failed: ") + uv_strerror(status));
                    } else {
                        auto* att = new WsConnectAttempt{w, res, res};
                        att->tryAddr(res->ai_addr);
                    }
                },
                ws->host.c_str(), portStr.c_str(), &hints);
            if (rc < 0) {
                delete rr;
                closeWebSocketState(ws, std::string("ws_connect() DNS error: ") + uv_strerror(rc));
            }
            return Value::makeFuture(fut);
        }));

    interp.defineGlobal("ws_accept_key", Value::makeNativeFunction("ws_accept_key", 1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (!args[0].isString()) {
                interp.throwException("TypeError", "ws_accept_key(key) expects string", 0, "");
                return Value();
            }
            return Value(computeWsAcceptKey(args[0].asString()));
        }));

    interp.defineGlobal("net_select", Value::makeNativeFunction("net_select", 1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (!args[0].isArray()) {
                interp.throwException("TypeError", "net_select(futures) expects an Array of Futures", 0, "");
                return Value();
            }
            const auto elems = args[0].asArrayPtr()->getElementsCopy();
            if (elems.empty()) {
                interp.throwException("ValueError", "net_select(futures) expects a non-empty Array", 0, "");
                return Value();
            }
            std::vector<std::shared_ptr<EZFuture>> futs;
            futs.reserve(elems.size());
            for (size_t i = 0; i < elems.size(); ++i) {
                if (!elems[i].isFuture()) {
                    interp.throwException("TypeError", "net_select() elements must all be Futures", 0, "");
                    return Value();
                }
                auto f = elems[i].asFuture();
                if (f->isReady()) {
                    auto resFut = std::make_shared<EZFuture>();
                    resFut->set(Value(static_cast<long long>(i)));
                    return Value::makeFuture(resFut);
                }
                futs.push_back(std::move(f));
            }

            auto resFut = std::make_shared<EZFuture>();
            auto won = std::make_shared<std::atomic<bool>>(false);
            // Tokens let the winner unregister from the futures it did not wait on.
            // Without that, a loop that selects over a long-lived pending future
            // (an accept() or read() kept across iterations) added one callback per
            // call to that future for good: about 330 bytes each, 26 MB per 80,000 calls.
            auto tokens = std::make_shared<std::vector<uint64_t>>(futs.size(), 0);
            // Weak: the callbacks live inside the futures, so strong references here
            // would make each pending future keep itself alive.
            auto futsHeld = std::make_shared<std::vector<std::weak_ptr<EZFuture>>>(futs.begin(), futs.end());
            EventLoop::instance().retain();
            for (size_t i = 0; i < futs.size(); ++i) {
                (*tokens)[i] = futs[i]->thenWithToken([resFut, won, i, tokens, futsHeld]() {
                    if (!won->exchange(true)) {
                        resFut->set(Value(static_cast<long long>(i)));
                        EventLoop::instance().release();
                        for (size_t j = 0; j < futsHeld->size(); ++j) {
                            if (j == i) continue;
                            if (auto other = (*futsHeld)[j].lock()) other->cancelThen((*tokens)[j]);
                        }
                    }
                });
            }
            // A future that was already settled ran its callback inside the loop above,
            // before the later tokens existed; drop whatever those registered.
            if (won->load()) {
                for (size_t j = 0; j < futs.size(); ++j) futs[j]->cancelThen((*tokens)[j]);
            }
            return Value::makeFuture(resFut);
        }));
}
