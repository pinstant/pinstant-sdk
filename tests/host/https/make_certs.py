#!/usr/bin/env python3
"""Make the TEST-ONLY certificates for tests/host/https (needs the Python
`cryptography` package). The keys are throwaway test keys committed on
purpose: they protect nothing and are trusted by nothing but these tests.

    python tests/host/https/make_certs.py      # writes tests/host/https/certs/

Chain: "Pinstant TEST Root CA" (RSA-2048) -> "Pinstant TEST Intermediate"
(ECDSA P-256) -> leaves. The tests pin their clock to 2026-12-06 (time_utc),
so the validity windows below decide the outcome, not today's date.

  good.pem       localhost, ECDSA P-256, 2025-01-01 .. 2035-01-01
  rsa.pem        localhost, RSA-2048,    2025-01-01 .. 2035-01-01
  wronghost.pem  wrong.example           2025-01-01 .. 2035-01-01
  expired.pem    localhost               2020-01-01 .. 2021-01-01
  future.pem     localhost               2040-01-01 .. 2041-01-01
  untrusted.pem  localhost, issued by "Rogue TEST Root" (not trusted)
SPDX-License-Identifier: MIT
"""
import datetime as dt, os
from cryptography import x509
from cryptography.x509.oid import NameOID, ExtendedKeyUsageOID
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, rsa

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'certs')
D = lambda y, m=1, d=1: dt.datetime(y, m, d, tzinfo=dt.timezone.utc)


def name(cn):
    return x509.Name([x509.NameAttribute(NameOID.ORGANIZATION_NAME, 'Pinstant SDK tests'),
                      x509.NameAttribute(NameOID.COMMON_NAME, cn)])


def pem_key(k):
    return k.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                           serialization.NoEncryption())


def pem_cert(c):
    return c.public_bytes(serialization.Encoding.PEM)


def ca(cn, key, issuer_name=None, issuer_key=None, path_len=None):
    b = (x509.CertificateBuilder().subject_name(name(cn)).issuer_name(issuer_name or name(cn))
         .public_key(key.public_key()).serial_number(x509.random_serial_number())
         .not_valid_before(D(2024)).not_valid_after(D(2044))
         .add_extension(x509.BasicConstraints(ca=True, path_length=path_len), critical=True)
         .add_extension(x509.KeyUsage(False, False, False, False, False, True, True, False, False), critical=True)
         .add_extension(x509.SubjectKeyIdentifier.from_public_key(key.public_key()), critical=False))
    return b.sign(issuer_key or key, hashes.SHA256())


def leaf(host, key, issuer, issuer_key, nb, na):
    b = (x509.CertificateBuilder().subject_name(name(host)).issuer_name(issuer.subject)
         .public_key(key.public_key()).serial_number(x509.random_serial_number())
         .not_valid_before(nb).not_valid_after(na)
         .add_extension(x509.SubjectAlternativeName([x509.DNSName(host)]), critical=False)
         .add_extension(x509.BasicConstraints(ca=False, path_length=None), critical=True)
         .add_extension(x509.ExtendedKeyUsage([ExtendedKeyUsageOID.SERVER_AUTH]), critical=False))
    return b.sign(issuer_key, hashes.SHA256())


def main():
    os.makedirs(OUT, exist_ok=True)
    root_k = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    root = ca('Pinstant TEST Root CA', root_k)
    mid_k = ec.generate_private_key(ec.SECP256R1())
    mid = ca('Pinstant TEST Intermediate', mid_k, root.subject, root_k, path_len=0)
    rogue_k = ec.generate_private_key(ec.SECP256R1())
    rogue = ca('Rogue TEST Root (untrusted)', rogue_k)
    open(os.path.join(OUT, 'root.pem'), 'wb').write(pem_cert(root))
    open(os.path.join(OUT, 'rogue-root.pem'), 'wb').write(pem_cert(rogue))
    leaves = {
        'good': ('localhost', ec.generate_private_key(ec.SECP256R1()), mid, mid_k, D(2025), D(2035)),
        'rsa': ('localhost', rsa.generate_private_key(public_exponent=65537, key_size=2048), mid, mid_k, D(2025), D(2035)),
        'wronghost': ('wrong.example', ec.generate_private_key(ec.SECP256R1()), mid, mid_k, D(2025), D(2035)),
        'expired': ('localhost', ec.generate_private_key(ec.SECP256R1()), mid, mid_k, D(2020), D(2021)),
        'future': ('localhost', ec.generate_private_key(ec.SECP256R1()), mid, mid_k, D(2040), D(2041)),
        'untrusted': ('localhost', ec.generate_private_key(ec.SECP256R1()), rogue, rogue_k, D(2025), D(2035)),
    }
    for n, (host, k, iss, iss_k, nb, na) in leaves.items():
        c = leaf(host, k, iss, iss_k, nb, na)
        chain = pem_cert(c) + (pem_cert(mid) if iss is mid else b'')
        open(os.path.join(OUT, f'{n}.pem'), 'wb').write(chain)              # leaf + intermediate
        open(os.path.join(OUT, f'{n}.key'), 'wb').write(pem_key(k))
    open(os.path.join(OUT, 'README.txt'), 'w').write(
        'TEST-ONLY certificates and keys made by ../make_certs.py for tests/host/https.\n'
        'They are throwaway keys trusted by nothing but those tests. Never use them elsewhere.\n')
    print('certs ->', OUT)


if __name__ == '__main__':
    main()
