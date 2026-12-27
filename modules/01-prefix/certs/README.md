# Test-only self-signed certificate

`server.crt` / `server.key` / `server.pfx` are a self-signed **test** certificate
(CN=localhost, SAN: DNS `localhost`, IP `127.0.0.1`, EC P-256, valid 10 years)
used by the `prefix_server --tls` / `prefix_client --tls` demos and the loopback
TLS tests. The private key and the PFX password (`prefix-dev`) are committed on
purpose for these local tests; **never reuse them for anything real**.

- `server.crt`: PEM certificate; clients pin it with `prefix_client --tls --cacert server.crt`.
  Certificate pinning compares the DER bytes of the server certificate; it is
  suitable for a self-signed LAN demo. For public deployments use a CA-issued
  certificate and full chain validation.
- `server.pfx`: PKCS#12 bundle imported by the server through Windows SChannel
  (`--cert server.pfx --cert-password prefix-dev`).

Generate the PEM key/cert and PFX with OpenSSL:

```powershell
openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes `
  -keyout server.key -out server.crt -days 3650 `
  -subj "/CN=localhost" -addext "subjectAltName=DNS:localhost,IP:127.0.0.1"
openssl pkcs12 -export -out server.pfx -inkey server.key -in server.crt `
  -passout pass:prefix-dev -name prefix-server
```

TLS uses Windows SChannel (built into Windows 10/11), no third-party library is
needed. On non-Windows or when configured with `-DPREFIX_ENABLE_TLS=OFF`, the
plain-TCP server/client still build; TLS commands report that TLS support is
not built.
