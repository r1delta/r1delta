// Use Wine's host CA bundle for both discovery and relay TLS.
package main

import (
	"crypto/x509"
	"os"
	"syscall"
)

func init() {
	if syscall.NewLazyDLL("ntdll.dll").NewProc("wine_get_version").Find() != nil {
		return
	}
	loadWineRoots(
		`Z:\etc\ssl\certs\ca-certificates.crt`,
		`Z:\etc\pki\tls\certs\ca-bundle.crt`,
		`Z:\etc\ssl\ca-bundle.pem`,
		`Z:\etc\pki\tls\cacert.pem`,
		`Z:\etc\pki\ca-trust\extracted\pem\tls-ca-bundle.pem`,
		`Z:\etc\ssl\cert.pem`,
	)
}

func loadWineRoots(paths ...string) {
	if _, set := os.LookupEnv("SSL_CERT_FILE"); set {
		return
	}
	if _, set := os.LookupEnv("SSL_CERT_DIR"); set {
		return
	}
	for _, path := range paths {
		info, err := os.Stat(path)
		if err != nil || !info.Mode().IsRegular() || info.Size() == 0 {
			continue
		}
		// Go 1.27 honors SSL_CERT_FILE on Windows by default. Prime the DLL's
		// shared x509 cache for both the map fetch and DERP, then restore the
		// host environment before any plugin requests start.
		if err := os.Setenv("SSL_CERT_FILE", path); err != nil {
			logf("tailcat: setting Wine CA bundle: %v", err)
			return
		}
		defer os.Unsetenv("SSL_CERT_FILE")
		if _, err := x509.SystemCertPool(); err != nil {
			logf("tailcat: loading Wine CA bundle: %v", err)
		}
		return
	}
}
