# Windows TLS root compatibility

Zephyr previously copied only the certificates currently cached in Windows ROOT
into an OpenSSL store. That does not invoke Windows chain building, AIA or
Microsoft's authenticated automatic root update. A sparse/stale Windows image
could therefore fail HTTPS even where native Windows applications could obtain
the required root; a bulk certutil/import workaround changed the machine store.

The Windows default TLS path now retains the cached-root fast path, then asks
`CertGetCertificateChain` for an alternate chain only on issuer/trust-anchor
errors. Native BASE policy and the complete native chain trust status must
approve the chain. Only its approved anchor is added to this connection's
OpenSSL store. A fresh OpenSSL context then verifies the chain again with the
original verification parameters, including hostname, time, purpose and crypto
security level. SPKI pinning still runs after the TLS handshake. Explicit
`TlsOptions::caFile` remains an exclusive override and never invokes this fallback.
No verification-ignore flag, external certutil command, administrator prompt or
bulk root import is introduced. Windows may maintain its own authenticated
certificate cache as part of its standard chain service. Retrieval has a
5-second per-URL limit and runs on the existing synchronous network path, not a
new startup/UI background loop. This does not override Windows group policy or
make an expired/untrusted certificate valid. With Windows Update/AIA blocked,
validation may still fail and is reported as a TLS certificate error.

This addresses HTTPS validation, not Authenticode/SmartScreen publisher trust.
A binary without an Authenticode signature remains unsigned.

## Local verification

Six WindowsTrust regressions use generated RSA2048/SHA256 certificates and an
exclusive memory-only Windows root engine, with URL/root-update/AIA retrieval
explicitly disabled. No system/user root store is imported or modified by the
fixtures. Cases cover a root known only to Windows, hostname mismatch, expired
leaf, an untrusted root supplied by a peer, custom verification time and an
already trusted OpenSSL chain. The native-only positive case checks that only
the approved root enters OpenSSL and that the verified chain is retained.
Initial focused run: 6 passed, 0 failed; final build results are recorded separately.
A fresh Windows VM with an empty/incomplete system ROOT store has not been tested.

## Primary API references

- [Microsoft CertGetCertificateChain](https://learn.microsoft.com/en-us/windows/win32/api/wincrypt/nf-wincrypt-certgetcertificatechain): native chain construction, authenticated automatic root updates and retrieval flags.
- [Microsoft CERT_CHAIN_ENGINE_CONFIG](https://learn.microsoft.com/en-us/windows/win32/api/wincrypt/ns-wincrypt-cert_chain_engine_config): exclusive test roots and cache/retrieval settings.
- [OpenSSL certificate verification callback](https://docs.openssl.org/master/man3/SSL_CTX_set_cert_verify_callback/): the complete chain verification callback contract.
- [OpenSSL X509_STORE_CTX](https://docs.openssl.org/master/man3/X509_STORE_CTX_new/): copying verification parameters and retaining a validated chain.
