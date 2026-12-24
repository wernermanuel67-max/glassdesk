#pragma once

#include <filesystem>
#include <memory>
#include <string>

#include <openssl/ssl.h>

namespace mss::net {

class TlsContext {
public:
    TlsContext() = default;
    ~TlsContext();

    TlsContext(const TlsContext&) = delete;
    TlsContext& operator=(const TlsContext&) = delete;

    // Loads existing server.crt / server.key from cert_dir, or generates a fresh
    // self-signed ECDSA P-256 certificate if not present.
    bool init_server(const std::filesystem::path& cert_dir, const std::string& common_name);

    SSL_CTX* raw_ctx() const { return ctx_; }
    const std::string& fingerprint_sha256() const { return fingerprint_; }
    std::string short_fingerprint() const;

    static std::filesystem::path default_cert_dir();

private:
    bool generate_self_signed(const std::filesystem::path& cert_path,
                              const std::filesystem::path& key_path,
                              const std::string& common_name);
    bool compute_fingerprint(const std::filesystem::path& cert_path);

    SSL_CTX* ctx_ = nullptr;
    std::string fingerprint_;
};

}  // namespace mss::net
