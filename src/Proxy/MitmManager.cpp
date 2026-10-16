#include "Proxy/MitmManager.hpp"

#include <array>
#include <filesystem>
#include <fstream>
#include <sstream>

#if !defined(_WIN32)
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/sha.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#include "Core/Logger.hpp"

namespace sylphie::proxy {

using core::Error;
using core::ErrorCode;
using core::Result;
using core::Status;

namespace {

constexpr const char* kSubsystem = "proxy.mitm";
constexpr const char* kCaSubject = "CN=Sylphie Local CA, O=Sylphie";

std::string opensslError() {
    const unsigned long code = ERR_get_error();
    if (code == 0) {
        return "unknown OpenSSL error";
    }
    char buffer[256] = {};
    ERR_error_string_n(code, buffer, sizeof(buffer));
    return buffer;
}

std::string serialiseCertificate(X509* certificate) {
    BIO* bio = BIO_new(BIO_s_mem());
    if (bio == nullptr) {
        return {};
    }
    std::string out;
    if (PEM_write_bio_X509(bio, certificate) == 1) {
        char* data = nullptr;
        const long size = BIO_get_mem_data(bio, &data);
        if (size > 0 && data != nullptr) {
            out.assign(data, static_cast<size_t>(size));
        }
    }
    BIO_free(bio);
    return out;
}

std::string serialisePrivateKey(EVP_PKEY* key) {
    BIO* bio = BIO_new(BIO_s_mem());
    if (bio == nullptr) {
        return {};
    }
    std::string out;
    if (PEM_write_bio_PrivateKey(bio, key, nullptr, nullptr, 0, nullptr, nullptr) == 1) {
        char* data = nullptr;
        const long size = BIO_get_mem_data(bio, &data);
        if (size > 0 && data != nullptr) {
            out.assign(data, static_cast<size_t>(size));
        }
    }
    BIO_free(bio);
    return out;
}

void addExtension(X509* certificate, X509* issuer, int nid, const char* value) {
    X509V3_CTX context{};
    X509V3_set_ctx_nodb(&context);
    X509V3_set_ctx(&context, issuer, certificate, nullptr, nullptr, 0);
    X509_EXTENSION* extension = X509V3_EXT_conf_nid(nullptr, &context, nid, value);
    if (extension != nullptr) {
        X509_add_ext(certificate, extension, -1);
        X509_EXTENSION_free(extension);
    }
}

} // namespace

struct MitmManager::Impl {
    std::string caKeyPath;
    std::string caCertPath;
    std::string hostsDir;
};

MitmManager::MitmManager(std::string certificateDirectory)
    : impl_(std::make_unique<Impl>()), directory_(std::move(certificateDirectory)) {
    impl_->caKeyPath = (std::filesystem::path(directory_) / "ca.key").string();
    impl_->caCertPath = (std::filesystem::path(directory_) / "ca.crt").string();
    impl_->hostsDir = (std::filesystem::path(directory_) / "hosts").string();
}

MitmManager::~MitmManager() = default;

Status MitmManager::ensureAuthority() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::error_code ec;
    std::filesystem::create_directories(directory_, ec);
    std::filesystem::create_directories(impl_->hostsDir, ec);

    // Already present?
    if (std::filesystem::exists(impl_->caKeyPath, ec) &&
        std::filesystem::exists(impl_->caCertPath, ec)) {
        caReady_ = true;
        return Status::ok();
    }

    EVP_PKEY* key = nullptr;
    EVP_PKEY_CTX* context = EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, nullptr);
    if (context == nullptr) {
        lastError_ = opensslError();
        return Error(ErrorCode::MITM_CA_FAILED, lastError_);
    }
    if (EVP_PKEY_keygen_init(context) != 1 || EVP_PKEY_CTX_set_rsa_keygen_bits(context, 3072) != 1 ||
        EVP_PKEY_keygen(context, &key) != 1) {
        EVP_PKEY_CTX_free(context);
        lastError_ = opensslError();
        return Error(ErrorCode::MITM_CA_FAILED, "cannot generate the CA key: " + lastError_);
    }
    EVP_PKEY_CTX_free(context);

    X509* certificate = X509_new();
    if (certificate == nullptr) {
        EVP_PKEY_free(key);
        return Error(ErrorCode::MITM_CA_FAILED, "cannot allocate the CA certificate");
    }
    X509_set_version(certificate, 2); // X.509 v3
    ASN1_INTEGER_set(X509_get_serialNumber(certificate), 1);
    X509_gmtime_adj(X509_get_notBefore(certificate), 0);
    X509_gmtime_adj(X509_get_notAfter(certificate), 60L * 60L * 24L * 3650L); // ten years
    X509_set_pubkey(certificate, key);

    X509_NAME* name = X509_get_subject_name(certificate);
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC,
                               reinterpret_cast<const unsigned char*>("Sylphie Local CA"), -1, -1, 0);
    X509_NAME_add_entry_by_txt(name, "O", MBSTRING_ASC,
                               reinterpret_cast<const unsigned char*>("Sylphie"), -1, -1, 0);
    X509_set_issuer_name(certificate, name);

    addExtension(certificate, certificate, NID_basic_constraints, "critical,CA:TRUE");
    addExtension(certificate, certificate, NID_key_usage, "critical,keyCertSign,cRLSign,digitalSignature");
    addExtension(certificate, certificate, NID_subject_key_identifier, "hash");

    if (X509_sign(certificate, key, EVP_sha256()) == 0) {
        X509_free(certificate);
        EVP_PKEY_free(key);
        lastError_ = opensslError();
        return Error(ErrorCode::MITM_CA_FAILED, "cannot sign the CA certificate: " + lastError_);
    }

    // Persist key and certificate.
    const std::string caKeyPem = serialisePrivateKey(key);
    const std::string caCertPem = serialiseCertificate(certificate);
    if (caKeyPem.empty() || caCertPem.empty()) {
        X509_free(certificate);
        EVP_PKEY_free(key);
        return Error(ErrorCode::MITM_CA_FAILED, "cannot serialise the certificate authority");
    }
    {
        const core::Storage storage{std::string()};
        Status written = storage.writeFileAtomic(impl_->caKeyPath, caKeyPem);
        if (!written.isOk()) {
            X509_free(certificate);
            EVP_PKEY_free(key);
            return written.error();
        }
        written = storage.writeFileAtomic(impl_->caCertPath, caCertPem);
        if (!written.isOk()) {
            X509_free(certificate);
            EVP_PKEY_free(key);
            return written.error();
        }
    }

    X509_free(certificate);
    EVP_PKEY_free(key);

#if !defined(_WIN32)
    ::chmod(impl_->caKeyPath.c_str(), S_IRUSR | S_IWUSR);
#endif

    caReady_ = true;
    LUM_INFO(kSubsystem, "generated a local certificate authority in %s", directory_.c_str());
    return Status::ok();
}

void MitmManager::setEnabled(bool enabled, std::vector<std::string> allowedHosts) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        // applyConfig() runs again on every config change; skip the no-op case
        // so the authority is not regenerated and the state is not re-logged.
        if (enabled_.load() == enabled && allowedHosts_ == allowedHosts) {
            return;
        }
        allowedHosts_ = std::move(allowedHosts);
    }
    enabled_.store(enabled);
    if (enabled) {
        const Status status = ensureAuthority();
        if (!status.isOk()) {
            enabled_.store(false);
            return;
        }
        if (allowedHosts_.empty()) {
            LUM_WARN(kSubsystem,
                     "TLS interception is enabled for every host; restrict the host list in the "
                     "proxy settings when possible");
        }
    }
    LUM_INFO(kSubsystem, "TLS interception %s", enabled ? "enabled" : "disabled");
}

bool MitmManager::shouldIntercept(const std::string& host) const {
    if (!enabled_.load()) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (allowedHosts_.empty()) {
        return true;
    }
    for (const std::string& pattern : allowedHosts_) {
        if (pattern == host) {
            return true;
        }
        if (!pattern.empty() && pattern[0] == '*' && host.size() >= pattern.size() - 1 &&
            host.compare(host.size() - (pattern.size() - 1), pattern.size() - 1,
                         pattern.substr(1)) == 0) {
            return true;
        }
    }
    return false;
}

Result<std::string> MitmManager::certificateForHost(const std::string& host, std::string& fingerprint) {
    if (host.empty()) {
        return Error(ErrorCode::MITM_CERT_FAILED, "host name is empty");
    }
    Status authority = ensureAuthority();
    if (!authority.isOk()) {
        return authority.error();
    }

    // Sanitise the host into a file name.
    std::string safe;
    safe.reserve(host.size());
    for (const char c : host) {
        safe.push_back((std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '.' || c == '-') ? c
                                                                                               : '_');
    }
    const std::string path = (std::filesystem::path(impl_->hostsDir) / (safe + ".pem")).string();

    std::error_code ec;
    if (std::filesystem::exists(path, ec)) {
        std::ifstream stream(path, std::ios::binary);
        std::ostringstream buffer;
        buffer << stream.rdbuf();
        fingerprint.clear();
        issued_.fetch_add(1);
        return buffer.str();
    }

    // Load the CA material.
    std::ifstream caCertStream(impl_->caCertPath, std::ios::binary);
    std::ostringstream caCertPem;
    caCertPem << caCertStream.rdbuf();
    std::ifstream caKeyStream(impl_->caKeyPath, std::ios::binary);
    std::ostringstream caKeyPem;
    caKeyPem << caKeyStream.rdbuf();

    const std::string caCertText = caCertPem.str();
    const std::string caKeyText = caKeyPem.str();
    BIO* certBio = BIO_new_mem_buf(caCertText.data(), static_cast<int>(caCertText.size()));
    BIO* keyBio = BIO_new_mem_buf(caKeyText.data(), static_cast<int>(caKeyText.size()));
    X509* caCert = certBio != nullptr ? PEM_read_bio_X509(certBio, nullptr, nullptr, nullptr) : nullptr;
    EVP_PKEY* caKey = keyBio != nullptr ? PEM_read_bio_PrivateKey(keyBio, nullptr, nullptr, nullptr)
                                        : nullptr;
    if (certBio != nullptr) {
        BIO_free(certBio);
    }
    if (keyBio != nullptr) {
        BIO_free(keyBio);
    }
    if (caCert == nullptr || caKey == nullptr) {
        if (caCert != nullptr) {
            X509_free(caCert);
        }
        if (caKey != nullptr) {
            EVP_PKEY_free(caKey);
        }
        return Error(ErrorCode::MITM_CA_FAILED, "cannot load the local authority");
    }

    EVP_PKEY* leafKey = nullptr;
    EVP_PKEY_CTX* context = EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, nullptr);
    if (context == nullptr || EVP_PKEY_keygen_init(context) != 1 ||
        EVP_PKEY_CTX_set_rsa_keygen_bits(context, 2048) != 1 ||
        EVP_PKEY_keygen(context, &leafKey) != 1) {
        if (context != nullptr) {
            EVP_PKEY_CTX_free(context);
        }
        X509_free(caCert);
        EVP_PKEY_free(caKey);
        return Error(ErrorCode::MITM_CERT_FAILED, "cannot generate a host key: " + opensslError());
    }
    EVP_PKEY_CTX_free(context);

    X509* leaf = X509_new();
    ASN1_INTEGER_set(X509_get_serialNumber(leaf), static_cast<long>(issued_.load() + 1));
    X509_gmtime_adj(X509_get_notBefore(leaf), 0);
    X509_gmtime_adj(X509_get_notAfter(leaf), 60L * 60L * 24L * 365L);
    X509_set_pubkey(leaf, leafKey);

    X509_NAME* name = X509_get_subject_name(leaf);
    const std::string subject = "CN=" + host;
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC,
                               reinterpret_cast<const unsigned char*>(subject.c_str()), -1, -1, 0);
    X509_set_issuer_name(leaf, X509_get_subject_name(caCert));

    addExtension(leaf, caCert, NID_basic_constraints, "critical,CA:FALSE");
    addExtension(leaf, caCert, NID_key_usage, "critical,digitalSignature,keyEncipherment");
    addExtension(leaf, caCert, NID_ext_key_usage, "serverAuth");
    addExtension(leaf, caCert, NID_subject_alt_name, ("DNS:" + host).c_str());

    if (X509_sign(leaf, caKey, EVP_sha256()) == 0) {
        X509_free(leaf);
        EVP_PKEY_free(leafKey);
        X509_free(caCert);
        EVP_PKEY_free(caKey);
        return Error(ErrorCode::MITM_CERT_FAILED, "cannot sign the host certificate: " + opensslError());
    }

    const std::string leafCertPem = serialiseCertificate(leaf);
    const std::string leafKeyPem = serialisePrivateKey(leafKey);
    if (leafCertPem.empty() || leafKeyPem.empty()) {
        X509_free(leaf);
        EVP_PKEY_free(leafKey);
        X509_free(caCert);
        EVP_PKEY_free(caKey);
        return Error(ErrorCode::MITM_CERT_FAILED, "cannot serialise the host certificate");
    }
    const std::string pem = leafCertPem + leafKeyPem;

    // Fingerprint for the UI.
    unsigned char digest[SHA256_DIGEST_LENGTH] = {};
    unsigned int digestLength = 0;
    X509_digest(leaf, EVP_sha256(), digest, &digestLength);
    fingerprint.clear();
    const char* hex = "0123456789ABCDEF";
    for (unsigned int i = 0; i < digestLength; ++i) {
        if (i > 0) {
            fingerprint.push_back(':');
        }
        fingerprint.push_back(hex[digest[i] >> 4]);
        fingerprint.push_back(hex[digest[i] & 0x0F]);
    }

    X509_free(leaf);
    EVP_PKEY_free(leafKey);
    X509_free(caCert);
    EVP_PKEY_free(caKey);

    {
        const core::Storage storage{std::string()};
        static_cast<void>(storage.writeFileAtomic(path, pem));
    }
#if !defined(_WIN32)
    ::chmod(path.c_str(), S_IRUSR | S_IWUSR);
#endif
    issued_.fetch_add(1);
    {
        std::lock_guard<std::mutex> lock(mutex_);
    }
    return pem;
}

MitmStatus MitmManager::status() const {
    MitmStatus status;
    status.enabled = enabled_.load();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        status.caReady = caReady_;
        status.allowedHosts = allowedHosts_;
        status.lastError = lastError_;
        status.currentHost = currentHost_;
    }
    status.intercepting = status.enabled && !status.currentHost.empty();
    status.issuedCertificates = issued_.load();
    status.caPath = impl_->caCertPath;
    status.caSubject = kCaSubject;
    return status;
}

std::string MitmManager::authorityPath() const { return impl_->caKeyPath; }

std::string MitmManager::authorityCertificatePath() const { return impl_->caCertPath; }

void MitmManager::clearCertificates() {
    std::error_code ec;
    std::filesystem::remove_all(impl_->hostsDir, ec);
    std::filesystem::create_directories(impl_->hostsDir, ec);
    issued_.store(0);
    LUM_INFO(kSubsystem, "cleared generated interception certificates");
}

} // namespace sylphie::proxy
