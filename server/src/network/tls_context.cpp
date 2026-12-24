#include "mss/network/tls_context.hpp"

#include <openssl/bn.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <sys/stat.h>

#include "mss/core/logger.hpp"

namespace mss::net {

namespace {

std::string openssl_last_error() {
    unsigned long err = ERR_get_error();
    if (err == 0) return "Unbekannter OpenSSL-Fehler";
    char buf[256]{};
    ERR_error_string_n(err, buf, sizeof(buf));
    return buf;
}

}  // namespace

TlsContext::~TlsContext() {
    if (ctx_) {
        SSL_CTX_free(ctx_);
        ctx_ = nullptr;
    }
}

std::filesystem::path TlsContext::default_cert_dir() {
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) {
        return std::filesystem::path(xdg) / "manu-second-screen";
    }
    if (const char* home = std::getenv("HOME"); home && *home) {
        return std::filesystem::path(home) / ".config" / "manu-second-screen";
    }
    return std::filesystem::temp_directory_path() / "manu-second-screen";
}

bool TlsContext::init_server(const std::filesystem::path& cert_dir, const std::string& common_name) {
    std::error_code ec;
    std::filesystem::create_directories(cert_dir, ec);
    if (ec) {
        Logger::log(LogLevel::Error, "TLS", "Konnte Zertifikats-Ordner nicht erstellen: " + ec.message());
        return false;
    }

    const auto cert_path = cert_dir / "server.crt";
    const auto key_path = cert_dir / "server.key";

    if (!std::filesystem::exists(cert_path) || !std::filesystem::exists(key_path)) {
        Logger::log(LogLevel::Info, "TLS", "Erzeuge neues selbstsigniertes ECDSA-Zertifikat in " + cert_dir.string());
        if (!generate_self_signed(cert_path, key_path, common_name)) {
            return false;
        }
    }

    if (!compute_fingerprint(cert_path)) {
        return false;
    }

    ctx_ = SSL_CTX_new(TLS_server_method());
    if (!ctx_) {
        Logger::log(LogLevel::Error, "TLS", "SSL_CTX_new fehlgeschlagen: " + openssl_last_error());
        return false;
    }

    SSL_CTX_set_min_proto_version(ctx_, TLS1_2_VERSION);

    if (SSL_CTX_use_certificate_file(ctx_, cert_path.c_str(), SSL_FILETYPE_PEM) != 1) {
        Logger::log(LogLevel::Error, "TLS", "Zertifikat konnte nicht geladen werden: " + openssl_last_error());
        return false;
    }

    if (SSL_CTX_use_PrivateKey_file(ctx_, key_path.c_str(), SSL_FILETYPE_PEM) != 1) {
        Logger::log(LogLevel::Error, "TLS", "Private Key konnte nicht geladen werden: " + openssl_last_error());
        return false;
    }

    if (SSL_CTX_check_private_key(ctx_) != 1) {
        Logger::log(LogLevel::Error, "TLS", "Zertifikat und Private Key passen nicht zusammen.");
        return false;
    }

    Logger::log(LogLevel::Info, "TLS", "TLS aktiv (SHA-256 Fingerabdruck: " + short_fingerprint() + ")");
    return true;
}

bool TlsContext::generate_self_signed(const std::filesystem::path& cert_path,
                                      const std::filesystem::path& key_path,
                                      const std::string& common_name) {
    EVP_PKEY* pkey = EVP_EC_gen("P-256");
    if (!pkey) {
        Logger::log(LogLevel::Error, "TLS", "EVP_EC_gen fehlgeschlagen: " + openssl_last_error());
        return false;
    }

    X509* x509 = X509_new();
    if (!x509) {
        EVP_PKEY_free(pkey);
        return false;
    }

    X509_set_version(x509, 2);  // v3
    ASN1_INTEGER_set(X509_get_serialNumber(x509), 1);
    X509_gmtime_adj(X509_getm_notBefore(x509), -300);
    X509_gmtime_adj(X509_getm_notAfter(x509), 60L * 60L * 24L * 3650L);  // 10 years
    X509_set_pubkey(x509, pkey);

    X509_NAME* name = X509_NAME_new();
    if (!name) {
        X509_free(x509);
        EVP_PKEY_free(pkey);
        return false;
    }
    X509_NAME_add_entry_by_txt(name, "O", MBSTRING_ASC,
                               reinterpret_cast<const unsigned char*>("Manu Second Screen"), -1, -1, 0);
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC,
                               reinterpret_cast<const unsigned char*>(common_name.c_str()), -1, -1, 0);
    X509_set_subject_name(x509, name);
    X509_set_issuer_name(x509, name);
    X509_NAME_free(name);

    if (X509_sign(x509, pkey, EVP_sha256()) == 0) {
        Logger::log(LogLevel::Error, "TLS", "X509_sign fehlgeschlagen: " + openssl_last_error());
        X509_free(x509);
        EVP_PKEY_free(pkey);
        return false;
    }

    bool ok = true;
    if (FILE* f = std::fopen(key_path.c_str(), "wb")) {
        ok = (PEM_write_PrivateKey(f, pkey, nullptr, nullptr, 0, nullptr, nullptr) == 1);
        std::fclose(f);
        ::chmod(key_path.c_str(), 0600);
    } else {
        ok = false;
    }

    if (ok) {
        if (FILE* f = std::fopen(cert_path.c_str(), "wb")) {
            ok = (PEM_write_X509(f, x509) == 1);
            std::fclose(f);
        } else {
            ok = false;
        }
    }

    X509_free(x509);
    EVP_PKEY_free(pkey);

    if (!ok) {
        Logger::log(LogLevel::Error, "TLS", "Zertifikatsdateien konnten nicht geschrieben werden.");
    }
    return ok;
}

bool TlsContext::compute_fingerprint(const std::filesystem::path& cert_path) {
    FILE* f = std::fopen(cert_path.c_str(), "rb");
    if (!f) {
        Logger::log(LogLevel::Error, "TLS", "Zertifikat nicht lesbar: " + cert_path.string());
        return false;
    }
    X509* x509 = PEM_read_X509(f, nullptr, nullptr, nullptr);
    std::fclose(f);
    if (!x509) {
        Logger::log(LogLevel::Error, "TLS", "PEM_read_X509 fehlgeschlagen.");
        return false;
    }

    unsigned char digest[EVP_MAX_MD_SIZE]{};
    unsigned int digest_len = 0;
    const int rc = X509_digest(x509, EVP_sha256(), digest, &digest_len);
    X509_free(x509);
    if (rc != 1) {
        return false;
    }

    std::ostringstream oss;
    oss << std::uppercase << std::hex << std::setfill('0');
    for (unsigned int i = 0; i < digest_len; ++i) {
        if (i > 0) oss << ':';
        oss << std::setw(2) << static_cast<int>(digest[i]);
    }
    fingerprint_ = oss.str();
    return true;
}

std::string TlsContext::short_fingerprint() const {
    if (fingerprint_.size() >= 23) {
        return fingerprint_.substr(0, 23);  // 8 bytes = "AA:BB:CC:DD:EE:FF:00:11"
    }
    return fingerprint_;
}

}  // namespace mss::net
