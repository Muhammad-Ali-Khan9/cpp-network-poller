#include "poller/HttpsPoller.h"

#include "poller/HttpProtocol.h"

#include <chrono>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#include <wincrypt.h>
#else
#include "poller/Socket.h"

#include <openssl/asn1.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#endif

namespace poller {
namespace {

#ifdef _WIN32

std::wstring toWide(const std::string& text) {
    if (text.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    if (needed <= 1) {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(needed - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, &wide[0], needed);
    return wide;
}

std::string winHttpError() {
    switch (GetLastError()) {
        case ERROR_WINHTTP_TIMEOUT:
            return "timed out";
        case ERROR_WINHTTP_NAME_NOT_RESOLVED:
            return "DNS lookup failed";
        case ERROR_WINHTTP_CANNOT_CONNECT:
            return "could not connect";
        case ERROR_WINHTTP_CONNECTION_ERROR:
            return "connection error";
        case ERROR_WINHTTP_SECURE_FAILURE:
            return "TLS handshake or certificate failed";
        case ERROR_WINHTTP_INVALID_SERVER_RESPONSE:
            return "invalid HTTP response";
        default:
            return "winhttp error " + std::to_string(GetLastError());
    }
}

class WinHttpHandle {
public:
    WinHttpHandle() = default;
    explicit WinHttpHandle(HINTERNET handle) : handle_(handle) {}
    ~WinHttpHandle() { close(); }

    WinHttpHandle(const WinHttpHandle&) = delete;
    WinHttpHandle& operator=(const WinHttpHandle&) = delete;

    WinHttpHandle(WinHttpHandle&& other) noexcept : handle_(other.handle_) { other.handle_ = nullptr; }
    WinHttpHandle& operator=(WinHttpHandle&& other) noexcept {
        if (this != &other) {
            close();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    HINTERNET get() const { return handle_; }
    explicit operator bool() const { return handle_ != nullptr; }

private:
    void close() {
        if (handle_) {
            WinHttpCloseHandle(handle_);
            handle_ = nullptr;
        }
    }

    HINTERNET handle_{nullptr};
};

bool readWinHttpBody(HINTERNET request, std::string& body, std::string& error) {
    body.clear();
    char buffer[4096];
    DWORD read = 0;
    while (WinHttpReadData(request, buffer, sizeof(buffer), &read)) {
        if (read == 0) {
            return true;
        }
        body.append(buffer, read);
        if (body.size() > 65536) {
            return true;
        }
    }
    error = winHttpError();
    return false;
}

bool certDaysLeft(HINTERNET request, int& days, std::string& error) {
    PCCERT_CONTEXT cert = nullptr;
    DWORD size = sizeof(cert);
    if (!WinHttpQueryOption(request, WINHTTP_OPTION_SERVER_CERT_CONTEXT, &cert, &size) || cert == nullptr) {
        error = "could not read TLS certificate";
        return false;
    }
    FILETIME not_after = cert->pCertInfo->NotAfter;
    CertFreeCertificateContext(cert);

    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER exp{};
    ULARGE_INTEGER cur{};
    exp.LowPart = not_after.dwLowDateTime;
    exp.HighPart = not_after.dwHighDateTime;
    cur.LowPart = now.dwLowDateTime;
    cur.HighPart = now.dwHighDateTime;
    if (exp.QuadPart <= cur.QuadPart) {
        days = -1;
        return true;
    }
    days = static_cast<int>((exp.QuadPart - cur.QuadPart) / 10000000ULL / 86400ULL);
    return true;
}

PollResult pollWindows(const PollTarget& target) {
    PollResult result = baseResult(target);
    const auto start = std::chrono::steady_clock::now();

    auto finish = [&](bool ok, const std::string& message) {
        result.latency = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start);
        if (!ok) {
            result.up = false;
            result.message = message;
        }
        return result;
    };

    WinHttpHandle session(WinHttpOpen(L"cpp-poller/1.0",
                                      WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                      WINHTTP_NO_PROXY_NAME,
                                      WINHTTP_NO_PROXY_BYPASS,
                                      0));
    if (!session) {
        return finish(false, winHttpError());
    }

    const int timeout_ms = static_cast<int>(target.timeout.count());
    WinHttpSetTimeouts(session.get(), timeout_ms, timeout_ms, timeout_ms, timeout_ms);

    const std::wstring host = toWide(target.host);
    WinHttpHandle connect(WinHttpConnect(session.get(), host.c_str(), target.port, 0));
    if (!connect) {
        return finish(false, winHttpError());
    }

    const std::wstring path = toWide(httpPath(target));
    WinHttpHandle request(WinHttpOpenRequest(connect.get(),
                                             L"GET",
                                             path.c_str(),
                                             nullptr,
                                             WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES,
                                             WINHTTP_FLAG_SECURE));
    if (!request) {
        return finish(false, winHttpError());
    }

    if (!WinHttpSendRequest(request.get(),
                            WINHTTP_NO_ADDITIONAL_HEADERS,
                            0,
                            WINHTTP_NO_REQUEST_DATA,
                            0,
                            0,
                            0)) {
        return finish(false, winHttpError());
    }

    if (!WinHttpReceiveResponse(request.get(), nullptr)) {
        return finish(false, winHttpError());
    }

    DWORD status = 0;
    DWORD size = sizeof(status);
    if (!WinHttpQueryHeaders(request.get(),
                             WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX,
                             &status,
                             &size,
                             WINHTTP_NO_HEADER_INDEX)) {
        return finish(false, winHttpError());
    }

    std::string body;
    std::string error;
    if (!readWinHttpBody(request.get(), body, error)) {
        return finish(false, error);
    }

    result.latency = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);

    const bool check_http = target.protocol != Protocol::Tls || target.expected_status > 0 ||
                            !target.expected_body.empty();
    if (check_http) {
        applyHttpExpectations(result, target, static_cast<int>(status), body);
    } else {
        result.up = true;
        result.message = "TLS handshake ok";
    }

    const int min_days = effectiveCertMinDays(target);
    if (result.up && (min_days > 0 || target.protocol == Protocol::Tls)) {
        int days = 0;
        if (!certDaysLeft(request.get(), days, error)) {
            if (min_days > 0 || target.protocol == Protocol::Tls) {
                result.up = false;
                result.message = error;
            }
        } else {
            applyCertDays(result, days, min_days > 0 ? min_days : 0);
        }
    }

    return result;
}

#else

std::string opensslError() {
    const unsigned long code = ERR_get_error();
    if (code == 0) {
        return "tls error";
    }
    char buffer[256];
    ERR_error_string_n(code, buffer, sizeof(buffer));
    return buffer;
}

bool sslWait(Socket& socket, SSL* ssl, int rc, std::chrono::milliseconds timeout, std::string& error) {
    const int reason = SSL_get_error(ssl, rc);
    if (reason == SSL_ERROR_WANT_READ) {
        return socket.waitReadable(timeout, error);
    }
    if (reason == SSL_ERROR_WANT_WRITE) {
        return socket.waitWritable(timeout, error);
    }
    if (reason == SSL_ERROR_ZERO_RETURN) {
        error = "tls connection closed";
        return false;
    }
    error = opensslError();
    return false;
}

int opensslDaysLeft(SSL* ssl) {
    X509* cert = SSL_get_peer_certificate(ssl);
    if (!cert) {
        return -1;
    }
    const ASN1_TIME* not_after = X509_get0_notAfter(cert);
    int days = 0;
    int seconds = 0;
    const int ok = ASN1_TIME_diff(&days, &seconds, nullptr, not_after);
    X509_free(cert);
    if (ok != 1) {
        return -1;
    }
    return days;
}

PollResult pollOpenSsl(const PollTarget& target) {
    PollResult result = baseResult(target);
    const auto start = std::chrono::steady_clock::now();

    auto finish = [&](bool ok, const std::string& message) {
        result.latency = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start);
        if (!ok) {
            result.up = false;
            result.message = message;
        }
        return result;
    };

    Socket socket;
    std::string error;
    if (!socket.connectTo(target.host, target.port, target.timeout, error)) {
        return finish(false, error);
    }

    SSL_CTX* ctx = SSL_CTX_new(TLS_client_method());
    if (!ctx) {
        return finish(false, opensslError());
    }
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, nullptr);
    SSL_CTX_set_default_verify_paths(ctx);

    SSL* ssl = SSL_new(ctx);
    if (!ssl) {
        SSL_CTX_free(ctx);
        return finish(false, opensslError());
    }
    SSL_set_fd(ssl, socket.native());
    SSL_set_tlsext_host_name(ssl, target.host.c_str());
    SSL_set1_host(ssl, target.host.c_str());

    int rc = 0;
    while ((rc = SSL_connect(ssl)) != 1) {
        if (!sslWait(socket, ssl, rc, target.timeout, error)) {
            SSL_free(ssl);
            SSL_CTX_free(ctx);
            return finish(false, error);
        }
    }

    if (SSL_get_verify_result(ssl) != X509_V_OK) {
        SSL_free(ssl);
        SSL_CTX_free(ctx);
        return finish(false, "TLS certificate verification failed");
    }

    const int days = opensslDaysLeft(ssl);

    const std::string request = buildHttpGet(target);
    std::size_t sent = 0;
    while (sent < request.size()) {
        rc = SSL_write(ssl, request.data() + sent, static_cast<int>(request.size() - sent));
        if (rc > 0) {
            sent += static_cast<std::size_t>(rc);
            continue;
        }
        if (!sslWait(socket, ssl, rc, target.timeout, error)) {
            SSL_free(ssl);
            SSL_CTX_free(ctx);
            return finish(false, error);
        }
    }

    std::string response;
    response.resize(4096);
    std::string full;
    while (full.size() < 65536) {
        rc = SSL_read(ssl, &response[0], static_cast<int>(response.size()));
        if (rc > 0) {
            full.append(response.data(), static_cast<std::size_t>(rc));
            continue;
        }
        break;
    }

    SSL_free(ssl);
    SSL_CTX_free(ctx);

    result.latency = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);

    const bool check_http = target.protocol != Protocol::Tls || target.expected_status > 0 ||
                            !target.expected_body.empty();
    if (check_http) {
        applyHttpExpectations(result, target, parseHttpStatus(full), httpBody(full));
    } else {
        result.up = true;
        result.message = "TLS handshake ok";
    }

    const int min_days = effectiveCertMinDays(target);
    if (result.up && (min_days > 0 || target.protocol == Protocol::Tls)) {
        applyCertDays(result, days, min_days > 0 ? min_days : 0);
    }
    return result;
}

#endif

}  // namespace

PollResult pollSecureHttp(const PollTarget& target) {
#ifdef _WIN32
    return pollWindows(target);
#else
    return pollOpenSsl(target);
#endif
}

PollResult HttpsPoller::poll(const PollTarget& target) { return pollSecureHttp(target); }

PollResult TlsPoller::poll(const PollTarget& target) { return pollSecureHttp(target); }

}  // namespace poller
