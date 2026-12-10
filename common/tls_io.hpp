#pragma once

// 可选的直接连接 TLS。默认关闭，CMake 找到 OpenSSL 才编译进来。
// 中继转发看不懂 TLS，所以 --tls 不能和 --relay 一起用。

#ifdef REMOTE_HAS_OPENSSL

#include "log.hpp"

#include <openssl/err.h>
#include <openssl/ssl.h>

#include <mutex>
#include <string>
#include <unordered_map>

class TlsIo
{
public:
    static bool initServer(const std::string &certPath, const std::string &keyPath)
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!ensureLibrary())
        {
            return false;
        }
        serverCtx_ = SSL_CTX_new(TLS_server_method());
        if (serverCtx_ == nullptr)
        {
            Log::error("TLS server context failed");
            return false;
        }
        if (SSL_CTX_use_certificate_file(serverCtx_, certPath.c_str(), SSL_FILETYPE_PEM) != 1 ||
            SSL_CTX_use_PrivateKey_file(serverCtx_, keyPath.c_str(), SSL_FILETYPE_PEM) != 1)
        {
            Log::error("TLS certificate or key rejected");
            SSL_CTX_free(serverCtx_);
            serverCtx_ = nullptr;
            return false;
        }
        return true;
    }

    static bool initClient(const std::string &caPath)
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!ensureLibrary())
        {
            return false;
        }
        if (clientCtx_ != nullptr)
        {
            SSL_CTX_free(clientCtx_);
            clientCtx_ = nullptr;
        }
        clientCtx_ = SSL_CTX_new(TLS_client_method());
        if (clientCtx_ == nullptr)
        {
            Log::error("TLS client context failed");
            return false;
        }
        if (SSL_CTX_load_verify_locations(clientCtx_, caPath.c_str(), nullptr) != 1)
        {
            Log::error("TLS CA rejected");
            SSL_CTX_free(clientCtx_);
            clientCtx_ = nullptr;
            return false;
        }
        SSL_CTX_set_verify(clientCtx_, SSL_VERIFY_PEER, nullptr);
        return true;
    }

    static bool accept(SOCKET sock)
    {
        return handshake(sock, true);
    }

    static bool connect(SOCKET sock)
    {
        return handshake(sock, false);
    }

    static bool has(SOCKET sock)
    {
        std::lock_guard<std::mutex> lock(mu_);
        return sessions_.find(sock) != sessions_.end();
    }

    static int read(SOCKET sock, char *dst, int want)
    {
        SSL *ssl = lookup(sock);
        if (ssl == nullptr)
        {
            return -1;
        }
        const int n = SSL_read(ssl, dst, want);
        if (n > 0)
        {
            return n;
        }
        noteError(ssl, n);
        return n == 0 ? 0 : -1;
    }

    static int write(SOCKET sock, const char *data, int len)
    {
        SSL *ssl = lookup(sock);
        if (ssl == nullptr)
        {
            return -1;
        }
        const int n = SSL_write(ssl, data, len);
        if (n > 0)
        {
            return n;
        }
        noteError(ssl, n);
        return n == 0 ? 0 : -1;
    }

    static void close(SOCKET sock)
    {
        std::lock_guard<std::mutex> lock(mu_);
        const auto it = sessions_.find(sock);
        if (it == sessions_.end())
        {
            return;
        }
        SSL_shutdown(it->second);
        SSL_free(it->second);
        sessions_.erase(it);
    }

private:
    static bool ensureLibrary()
    {
        if (!libraryReady_)
        {
            SSL_library_init();
            SSL_load_error_strings();
            libraryReady_ = true;
        }
        return true;
    }

    static bool handshake(SOCKET sock, bool server)
    {
        SSL_CTX *ctx = server ? serverCtx_ : clientCtx_;
        if (ctx == nullptr)
        {
            Log::error("TLS is not initialized");
            return false;
        }
        SSL *ssl = SSL_new(ctx);
        if (ssl == nullptr)
        {
            return false;
        }
        SSL_set_fd(ssl, static_cast<int>(sock));
        const int rc = server ? SSL_accept(ssl) : SSL_connect(ssl);
        if (rc != 1)
        {
            Log::error(std::string("TLS handshake failed: ") + ERR_error_string(ERR_get_error(), nullptr));
            SSL_free(ssl);
            return false;
        }
        std::lock_guard<std::mutex> lock(mu_);
        sessions_[sock] = ssl;
        return true;
    }

    static SSL *lookup(SOCKET sock)
    {
        std::lock_guard<std::mutex> lock(mu_);
        const auto it = sessions_.find(sock);
        return it == sessions_.end() ? nullptr : it->second;
    }

    static void noteError(SSL *ssl, int rc)
    {
        const int code = SSL_get_error(ssl, rc);
        if (code == SSL_ERROR_SYSCALL)
        {
            return;
        }
        if (code != SSL_ERROR_ZERO_RETURN && code != SSL_ERROR_WANT_READ && code != SSL_ERROR_WANT_WRITE)
        {
            Log::warn(std::string("TLS io: ") + ERR_error_string(ERR_get_error(), nullptr));
        }
    }

    inline static std::mutex mu_{};
    inline static bool libraryReady_ = false;
    inline static SSL_CTX *serverCtx_ = nullptr;
    inline static SSL_CTX *clientCtx_ = nullptr;
    inline static std::unordered_map<SOCKET, SSL *> sessions_{};
};

#endif
