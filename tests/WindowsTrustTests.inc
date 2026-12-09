// Local TLS trust fixtures: the generated CA exists only in a memory store.
#if defined(_WIN32)
#include "Network/WindowsTrust.hpp"
#include <openssl/evp.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
#include <openssl/x509_vfy.h>
#include <openssl/x509v3.h>
#include <winsock2.h>
#include <windows.h>
#include <wincrypt.h>
#include <ctime>
#include <memory>
#include <vector>

namespace {
using WindowsTrustKey=std::unique_ptr<EVP_PKEY,decltype(&EVP_PKEY_free)>;
using WindowsTrustCertificate=std::unique_ptr<X509,decltype(&X509_free)>;

WindowsTrustKey windowsTrustGenerateKey() {
    std::unique_ptr<EVP_PKEY_CTX,decltype(&EVP_PKEY_CTX_free)> context(EVP_PKEY_CTX_new_id(EVP_PKEY_RSA,nullptr),EVP_PKEY_CTX_free);
    LUM_CHECK(context!=nullptr);
    LUM_CHECK_EQ(EVP_PKEY_keygen_init(context.get()),1);
    LUM_CHECK_EQ(EVP_PKEY_CTX_set_rsa_keygen_bits(context.get(),2048),1);
    EVP_PKEY* key=nullptr;
    LUM_CHECK_EQ(EVP_PKEY_keygen(context.get(),&key),1);
    return WindowsTrustKey(key,EVP_PKEY_free);
}

void windowsTrustAddExtension(X509* certificate,X509* issuer,int nid,const char* value) {
    X509V3_CTX context{};
    X509V3_set_ctx(&context,issuer,certificate,nullptr,nullptr,0);
    std::unique_ptr<X509_EXTENSION,decltype(&X509_EXTENSION_free)> extension(
        X509V3_EXT_conf_nid(nullptr,&context,nid,value),X509_EXTENSION_free);
    LUM_CHECK(extension!=nullptr);
    LUM_CHECK_EQ(X509_add_ext(certificate,extension.get(),-1),1);
}

WindowsTrustCertificate windowsTrustMakeCertificate(EVP_PKEY* key,X509* issuer,EVP_PKEY* issuerKey,
                                                   bool root,bool expired=false) {
    WindowsTrustCertificate certificate(X509_new(),X509_free);
    LUM_CHECK(certificate!=nullptr);
    LUM_CHECK_EQ(X509_set_version(certificate.get(),2),1);
    LUM_CHECK_EQ(ASN1_INTEGER_set(X509_get_serialNumber(certificate.get()),root?1:expired?3:2),1);
    LUM_CHECK(X509_gmtime_adj(X509_getm_notBefore(certificate.get()),expired?-7200:-3600)!=nullptr);
    LUM_CHECK(X509_gmtime_adj(X509_getm_notAfter(certificate.get()),expired?-3600:root?365*24*3600:3600)!=nullptr);
    LUM_CHECK_EQ(X509_set_pubkey(certificate.get(),key),1);
    const char* commonName=root?"Zephyr isolated TLS fixture CA":"localhost";
    auto* subject=X509_get_subject_name(certificate.get());
    LUM_CHECK_EQ(X509_NAME_add_entry_by_txt(subject,"CN",MBSTRING_ASC,
        reinterpret_cast<const unsigned char*>(commonName),-1,-1,0),1);
    LUM_CHECK_EQ(X509_set_issuer_name(certificate.get(),root?subject:X509_get_subject_name(issuer)),1);
    X509* signingIssuer=root?certificate.get():issuer;
    windowsTrustAddExtension(certificate.get(),signingIssuer,NID_basic_constraints,
                            root?"critical,CA:TRUE,pathlen:0":"critical,CA:FALSE");
    windowsTrustAddExtension(certificate.get(),signingIssuer,NID_key_usage,
                            root?"critical,keyCertSign,cRLSign":"critical,digitalSignature,keyEncipherment");
    windowsTrustAddExtension(certificate.get(),signingIssuer,NID_subject_key_identifier,"hash");
    if(!root) {
        windowsTrustAddExtension(certificate.get(),issuer,NID_authority_key_identifier,"keyid:always");
        windowsTrustAddExtension(certificate.get(),issuer,NID_ext_key_usage,"serverAuth");
        windowsTrustAddExtension(certificate.get(),issuer,NID_subject_alt_name,"DNS:localhost");
    }
    LUM_CHECK(X509_sign(certificate.get(),root?key:issuerKey,EVP_sha256())>0);
    return certificate;
}

struct WindowsTrustCertificates {
    WindowsTrustKey rootKey=windowsTrustGenerateKey();
    WindowsTrustKey leafKey=windowsTrustGenerateKey();
    WindowsTrustCertificate root=windowsTrustMakeCertificate(rootKey.get(),nullptr,nullptr,true);
    WindowsTrustCertificate leaf=windowsTrustMakeCertificate(leafKey.get(),root.get(),rootKey.get(),false);
    WindowsTrustCertificate expired=windowsTrustMakeCertificate(leafKey.get(),root.get(),rootKey.get(),false,true);
};
const WindowsTrustCertificates& windowsTrustCertificates() {
    static const WindowsTrustCertificates certificates;
    return certificates;
}

struct WindowsTrustMemoryStoreCloser {
    void operator()(void* store) const noexcept { if(store) CertCloseStore(store,0); }
};
struct WindowsTrustEngine {
    // Microsoft documents hExclusiveRoot as ignoring system ROOT/TrustedPeople:
    // https://learn.microsoft.com/en-us/windows/win32/api/wincrypt/ns-wincrypt-cert_chain_engine_config
    std::unique_ptr<void,WindowsTrustMemoryStoreCloser> roots{
        CertOpenStore(CERT_STORE_PROV_MEMORY,0,0,CERT_STORE_CREATE_NEW_FLAG,nullptr)};
    HCERTCHAINENGINE engine=nullptr;
    explicit WindowsTrustEngine(X509* trustedRoot) {
        LUM_CHECK(roots!=nullptr);
        if(trustedRoot) {
            const int length=i2d_X509(trustedRoot,nullptr); LUM_CHECK(length>0);
            std::vector<unsigned char> encoded(static_cast<size_t>(length));
            auto* output=encoded.data(); LUM_CHECK_EQ(i2d_X509(trustedRoot,&output),length);
            LUM_CHECK(CertAddEncodedCertificateToStore(roots.get(),X509_ASN_ENCODING,encoded.data(),
                static_cast<DWORD>(encoded.size()),CERT_STORE_ADD_ALWAYS,nullptr)!=FALSE);
        }
        CERT_CHAIN_ENGINE_CONFIG config{};
        config.cbSize=sizeof(config); config.hExclusiveRoot=roots.get();
        config.dwFlags=CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL | CERT_CHAIN_DISABLE_AUTH_ROOT_AUTO_UPDATE | CERT_CHAIN_DISABLE_AIA;
        config.dwUrlRetrievalTimeout=1;
        LUM_CHECK(CertCreateCertificateChainEngine(&config,&engine)!=FALSE);
    }
    ~WindowsTrustEngine() { if(engine) CertFreeCertificateChainEngine(engine); }
    WindowsTrustEngine(const WindowsTrustEngine&)=delete;
    WindowsTrustEngine& operator=(const WindowsTrustEngine&)=delete;
};

struct WindowsTrustUntrustedChainCloser {
    void operator()(STACK_OF(X509)* chain) const noexcept { sk_X509_free(chain); }
};
struct WindowsTrustVerification {
    std::unique_ptr<X509_STORE,decltype(&X509_STORE_free)> store{X509_STORE_new(),X509_STORE_free};
    std::unique_ptr<STACK_OF(X509),WindowsTrustUntrustedChainCloser> untrusted{sk_X509_new_null()};
    std::unique_ptr<X509_STORE_CTX,decltype(&X509_STORE_CTX_free)> context{X509_STORE_CTX_new(),X509_STORE_CTX_free};
    WindowsTrustVerification(X509* leaf,X509* root,const char* hostname="localhost") {
        LUM_CHECK(store!=nullptr && untrusted!=nullptr && context!=nullptr);
        LUM_CHECK_EQ(sk_X509_push(untrusted.get(),root),1);
        LUM_CHECK_EQ(X509_STORE_CTX_init(context.get(),store.get(),leaf,untrusted.get()),1);
        LUM_CHECK_EQ(X509_STORE_CTX_set_purpose(context.get(),X509_PURPOSE_SSL_SERVER),1);
        auto* parameters=X509_STORE_CTX_get0_param(context.get());
        LUM_CHECK(parameters!=nullptr);
        LUM_CHECK_EQ(X509_VERIFY_PARAM_set1_host(parameters,hostname,0),1);
        X509_VERIFY_PARAM_set_auth_level(parameters,2);
    }
};
}

LUM_TEST(WindowsTrust, aNativeOnlyRootValidatesTheOriginalOpenSSLChain) {
    const auto& certificates=windowsTrustCertificates();
    WindowsTrustEngine native(certificates.root.get());
    WindowsTrustVerification verification(certificates.leaf.get(),certificates.root.get());
    LUM_CHECK_EQ(sk_X509_OBJECT_num(X509_STORE_get0_objects(verification.store.get())),0);
    LUM_CHECK_EQ(zephyr::net::detail::verifyWithWindowsTrust(verification.context.get(),native.engine),1);
    LUM_CHECK_EQ(X509_STORE_CTX_get_error(verification.context.get()),X509_V_OK);
    auto* verified=X509_STORE_CTX_get0_chain(verification.context.get());
    LUM_CHECK(verified!=nullptr); LUM_CHECK_EQ(sk_X509_num(verified),2);
    LUM_CHECK_EQ(X509_cmp(sk_X509_value(verified,0),certificates.leaf.get()),0);
    LUM_CHECK_EQ(X509_cmp(sk_X509_value(verified,1),certificates.root.get()),0);
    const auto* imported=X509_STORE_get0_objects(verification.store.get());
    LUM_CHECK_EQ(sk_X509_OBJECT_num(imported),1);
    LUM_CHECK_EQ(X509_cmp(X509_OBJECT_get0_X509(sk_X509_OBJECT_value(imported,0)),certificates.root.get()),0);
}

LUM_TEST(WindowsTrust, nativeTrustCannotBypassTheOriginalHostnameCheck) {
    const auto& certificates=windowsTrustCertificates();
    WindowsTrustEngine native(certificates.root.get());
    WindowsTrustVerification verification(certificates.leaf.get(),certificates.root.get(),"wrong.invalid");
    LUM_CHECK_EQ(zephyr::net::detail::verifyWithWindowsTrust(verification.context.get(),native.engine),0);
    LUM_CHECK_EQ(X509_STORE_CTX_get_error(verification.context.get()),X509_V_ERR_HOSTNAME_MISMATCH);
}

LUM_TEST(WindowsTrust, expiredLeavesRemainRejectedEvenWithANativeTrustedRoot) {
    const auto& certificates=windowsTrustCertificates();
    WindowsTrustEngine native(certificates.root.get());
    WindowsTrustVerification verification(certificates.expired.get(),certificates.root.get());
    LUM_CHECK_EQ(zephyr::net::detail::verifyWithWindowsTrust(verification.context.get(),native.engine),0);
    LUM_CHECK(X509_STORE_CTX_get_error(verification.context.get())!=X509_V_OK);
}

LUM_TEST(WindowsTrust, anUntrustedRootSentByThePeerIsNeverPromotedToATrustAnchor) {
    const auto& certificates=windowsTrustCertificates();
    WindowsTrustEngine native(nullptr);
    WindowsTrustVerification verification(certificates.leaf.get(),certificates.root.get());
    LUM_CHECK_EQ(zephyr::net::detail::verifyWithWindowsTrust(verification.context.get(),native.engine),0);
    LUM_CHECK_EQ(sk_X509_OBJECT_num(X509_STORE_get0_objects(verification.store.get())),0);
}

LUM_TEST(WindowsTrust, nativeFallbackPreservesTheExplicitVerificationTime) {
    const auto& certificates=windowsTrustCertificates();
    WindowsTrustEngine native(certificates.root.get());
    WindowsTrustVerification verification(certificates.leaf.get(),certificates.root.get());
    X509_VERIFY_PARAM_set_time(X509_STORE_CTX_get0_param(verification.context.get()),std::time(nullptr)+7200);
    LUM_CHECK_EQ(zephyr::net::detail::verifyWithWindowsTrust(verification.context.get(),native.engine),0);
    LUM_CHECK(X509_STORE_CTX_get_error(verification.context.get())!=X509_V_OK);
}

LUM_TEST(WindowsTrust, theExistingOpenSSLTrustPathDoesNotNeedANativeAnchor) {
    const auto& certificates=windowsTrustCertificates();
    WindowsTrustEngine emptyNative(nullptr);
    WindowsTrustVerification verification(certificates.leaf.get(),certificates.root.get());
    LUM_CHECK_EQ(X509_STORE_add_cert(verification.store.get(),certificates.root.get()),1);
    LUM_CHECK_EQ(zephyr::net::detail::verifyWithWindowsTrust(verification.context.get(),emptyNative.engine),1);
    LUM_CHECK_EQ(X509_STORE_CTX_get_error(verification.context.get()),X509_V_OK);
}
#endif
