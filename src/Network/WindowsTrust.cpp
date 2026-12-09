#include "Network/WindowsTrust.hpp"
#if defined(_WIN32)
#ifndef CERT_CHAIN_PARA_HAS_EXTRA_FIELDS
#define CERT_CHAIN_PARA_HAS_EXTRA_FIELDS
#endif
#include <windows.h>
#include <wincrypt.h>
#include <memory>
#include <vector>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <openssl/x509_vfy.h>

namespace zephyr::net::detail {
namespace {
bool missingIssuer(int error) noexcept {
    return error==X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT ||
        error==X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY ||
        error==X509_V_ERR_UNABLE_TO_VERIFY_LEAF_SIGNATURE ||
        error==X509_V_ERR_DEPTH_ZERO_SELF_SIGNED_CERT ||
        error==X509_V_ERR_SELF_SIGNED_CERT_IN_CHAIN || error==X509_V_ERR_CERT_UNTRUSTED;
}
std::vector<unsigned char> encode(X509* certificate) {
    const int size=i2d_X509(certificate,nullptr);
    if(size<=0) return {};
    std::vector<unsigned char> bytes(static_cast<size_t>(size));
    auto* cursor=bytes.data();
    if(i2d_X509(certificate,&cursor)!=size) return {};
    return bytes;
}
struct CloseStore {void operator()(void* store)const noexcept{CertCloseStore(store,0);}};
struct FreeCertificate {void operator()(const CERT_CONTEXT* cert)const noexcept{CertFreeCertificateContext(cert);}};
struct FreeChain {void operator()(const CERT_CHAIN_CONTEXT* chain)const noexcept{CertFreeCertificateChain(chain);}};
struct FreeStack {void operator()(STACK_OF(X509)* stack)const noexcept{sk_X509_pop_free(stack,X509_free);}};

int retryWithWindowsChain(X509_STORE_CTX* original, void* engine) {
    const auto leafBytes=encode(X509_STORE_CTX_get0_cert(original));
    if(leafBytes.empty()) return 0;
    std::unique_ptr<const CERT_CONTEXT,FreeCertificate> leaf(CertCreateCertificateContext(
        X509_ASN_ENCODING,leafBytes.data(),static_cast<DWORD>(leafBytes.size())));
    std::unique_ptr<void,CloseStore> additional(CertOpenStore(CERT_STORE_PROV_MEMORY,0,0,0,nullptr));
    if(!leaf || !additional) return 0;
    const auto* peers=X509_STORE_CTX_get0_untrusted(original);
    for(int i=0;peers && i<sk_X509_num(peers);++i) {
        const auto bytes=encode(sk_X509_value(peers,i));
        if(bytes.empty() || !CertAddEncodedCertificateToStore(additional.get(),X509_ASN_ENCODING,
            bytes.data(),static_cast<DWORD>(bytes.size()),CERT_STORE_ADD_USE_EXISTING,nullptr)) return 0;
    }
    CERT_CHAIN_PARA parameters{};parameters.cbSize=sizeof(parameters);
    LPSTR usage=const_cast<LPSTR>(szOID_PKIX_KP_SERVER_AUTH);
    parameters.RequestedUsage.dwType=USAGE_MATCH_TYPE_AND;
    parameters.RequestedUsage.Usage.cUsageIdentifier=1;
    parameters.RequestedUsage.Usage.rgpszUsageIdentifier=&usage;
    parameters.dwUrlRetrievalTimeout=5000;
    PCCERT_CHAIN_CONTEXT rawChain=nullptr;
    // Permit Windows' authenticated root/AIA retrieval. This never imports a
    // caller-supplied certificate into a system trust store.
    if(!CertGetCertificateChain(static_cast<HCERTCHAINENGINE>(engine),leaf.get(),nullptr,
        additional.get(),&parameters,0,nullptr,&rawChain)) return 0;
    std::unique_ptr<const CERT_CHAIN_CONTEXT,FreeChain> chain(rawChain);
    CERT_CHAIN_POLICY_PARA policy{};policy.cbSize=sizeof(policy);
    CERT_CHAIN_POLICY_STATUS status{};status.cbSize=sizeof(status);
    if(!CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_BASE,chain.get(),&policy,&status) ||
        status.dwError!=0 || chain->TrustStatus.dwErrorStatus!=CERT_TRUST_NO_ERROR || chain->cChain==0) return 0;
    const auto* selected=chain->rgpChain[0];
    if(!selected || selected->cElement==0) return 0;
    std::unique_ptr<STACK_OF(X509),FreeStack> candidates(sk_X509_new_null());
    if(!candidates) return 0;
    for(DWORD i=0;i<selected->cElement;++i) {
        const auto* cert=selected->rgpElement[i]->pCertContext;
        const unsigned char* cursor=cert->pbCertEncoded;
        X509* decoded=d2i_X509(nullptr,&cursor,static_cast<long>(cert->cbCertEncoded));
        if(!decoded) return 0;
        if(!sk_X509_push(candidates.get(),decoded)) {X509_free(decoded);return 0;}
    }
    // Only the anchor from a Windows-approved chain becomes trusted, and only
    // in this connection's OpenSSL store. Peer-supplied roots alone never qualify.
    auto* store=X509_STORE_CTX_get0_store(original);
    X509* root=sk_X509_value(candidates.get(),sk_X509_num(candidates.get())-1);
    if(X509_STORE_add_cert(store,root)!=1) return 0;
    std::unique_ptr<X509_STORE_CTX,decltype(&X509_STORE_CTX_free)> retry(X509_STORE_CTX_new(),X509_STORE_CTX_free);
    if(!retry || X509_STORE_CTX_init(retry.get(),store,X509_STORE_CTX_get0_cert(original),candidates.get())!=1) return 0;
    if(X509_VERIFY_PARAM_set1(X509_STORE_CTX_get0_param(retry.get()),X509_STORE_CTX_get0_param(original))!=1) return 0;
    X509_STORE_CTX_set_verify_cb(retry.get(),X509_STORE_CTX_get_verify_cb(original));
    const int sslIndex=SSL_get_ex_data_X509_STORE_CTX_idx();
    X509_STORE_CTX_set_ex_data(retry.get(),sslIndex,X509_STORE_CTX_get_ex_data(original,sslIndex));
    // Re-run OpenSSL's own hostname, validity, purpose and security-level checks.
    ERR_clear_error();
    const int valid=X509_verify_cert(retry.get());
    if(valid!=1) {
        X509_STORE_CTX_set_error(original,X509_STORE_CTX_get_error(retry.get()));
        X509_STORE_CTX_set_error_depth(original,X509_STORE_CTX_get_error_depth(retry.get()));
        return 0;
    }
    auto* verified=X509_STORE_CTX_get1_chain(retry.get());
    if(!verified) return 0;
    X509_STORE_CTX_set0_verified_chain(original,verified);
    X509_STORE_CTX_set_error(original,X509_V_OK);
    X509_STORE_CTX_set_error_depth(original,0);
    return 1;
}
}

int verifyWithWindowsTrust(X509_STORE_CTX* context, void* chainEngine) noexcept {
    if(!context) return 0;
    try {
        const int valid=X509_verify_cert(context);
        if(valid==1) return 1;
        if(!missingIssuer(X509_STORE_CTX_get_error(context))) return 0;
        return retryWithWindowsChain(context,chainEngine);
    } catch(...) {
        X509_STORE_CTX_set_error(context,X509_V_ERR_OUT_OF_MEM);
        return 0;
    }
}
}
#endif
