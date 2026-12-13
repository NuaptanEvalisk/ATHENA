// Copyright (C) 2026 ATHENA contributors. GPL-3.0-or-later.
// Certificate provisioning and TLS termination for both presenter hosts.
package main

import (
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/tls"
	"crypto/x509"
	"crypto/x509/pkix"
	"encoding/json"
	"encoding/pem"
	"fmt"
	"io"
	"math/big"
	"net"
	"net/http"
	"net/http/httputil"
	"net/url"
	"os"
	"path/filepath"
	"strconv"
	"sync"
	"time"
)

type identity struct{ Cert, Key string }

// Only this keypair is a persistent identity. Its certificate has no IP SANs.
func presenterCA(dir string) (*x509.Certificate, *ecdsa.PrivateKey, error) {
	path := filepath.Join(dir, "ca.pem")
	b, err := os.ReadFile(path)
	if os.IsNotExist(err) {
		key, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
		if err != nil {
			return nil, nil, err
		}
		serial, err := rand.Int(rand.Reader, new(big.Int).Lsh(big.NewInt(1), 128))
		if err != nil {
			return nil, nil, err
		}
		now := time.Now()
		root := &x509.Certificate{SerialNumber: serial, Subject: pkix.Name{CommonName: "ATHENA Presenter Local CA"},
			NotBefore: now.Add(-5 * time.Minute), NotAfter: now.AddDate(20, 0, 0), IsCA: true,
			BasicConstraintsValid: true, MaxPathLenZero: true, KeyUsage: x509.KeyUsageCertSign}
		der, err := x509.CreateCertificate(rand.Reader, root, root, &key.PublicKey, key)
		if err != nil {
			return nil, nil, err
		}
		priv, err := x509.MarshalECPrivateKey(key)
		if err != nil {
			return nil, nil, err
		}
		b = append(pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: der}),
			pem.EncodeToMemory(&pem.Block{Type: "EC PRIVATE KEY", Bytes: priv})...)
		tmp, err := os.CreateTemp(dir, ".ca-*")
		if err != nil {
			return nil, nil, err
		}
		defer os.Remove(tmp.Name())
		_, err = tmp.Write(b)
		if closing := tmp.Close(); err == nil {
			err = closing
		}
		if err != nil {
			return nil, nil, err
		}
		// Concurrent Player and editor launches must adopt the same first root.
		if err = os.Link(tmp.Name(), path); os.IsExist(err) {
			return presenterCA(dir)
		} else if err != nil {
			return nil, nil, err
		}
	} else if err != nil {
		return nil, nil, err
	}
	pair, err := tls.X509KeyPair(b, b)
	if err != nil {
		return nil, nil, err
	}
	cert, err := x509.ParseCertificate(pair.Certificate[0])
	if err != nil {
		return nil, nil, err
	}
	key, ok := pair.PrivateKey.(*ecdsa.PrivateKey)
	if !ok {
		return nil, nil, fmt.Errorf("invalid presenter CA key")
	}
	public := filepath.Join(dir, "ATHENA-Presenter-CA.cer")
	if _, err := os.Stat(public); os.IsNotExist(err) {
		if err = os.WriteFile(public, cert.Raw, 0644); err != nil {
			return nil, nil, err
		}
	}
	return cert, key, nil
}

func provision(dir string) (identity, error) {
	var id identity
	if err := os.MkdirAll(dir, 0700); err != nil {
		return id, err
	}
	root, issuer, err := presenterCA(dir)
	if err != nil {
		return id, err
	}
	addrs, err := net.InterfaceAddrs()
	if err != nil {
		return id, err
	}
	names := []string{"localhost"}
	if host, err := os.Hostname(); err == nil && host != "localhost" {
		names = append(names, host)
	}
	var ips []net.IP
	for _, addr := range addrs {
		if ip, _, err := net.ParseCIDR(addr.String()); err == nil {
			ips = append(ips, ip)
		}
	}
	path := filepath.Join(dir, "identity.json")
	now := time.Now()
	if b, err := os.ReadFile(path); err == nil {
		if json.Unmarshal(b, &id) == nil {
			if pair, err := tls.X509KeyPair([]byte(id.Cert), []byte(id.Key)); err == nil {
				cert, err := x509.ParseCertificate(pair.Certificate[0])
				if err == nil && cert.CheckSignatureFrom(root) == nil && !now.Before(cert.NotBefore) && cert.NotAfter.After(now.AddDate(0, 0, 7)) {
					ok := true
					for _, ip := range ips {
						ok = ok && cert.VerifyHostname(ip.String()) == nil
					}
					for _, name := range names {
						ok = ok && cert.VerifyHostname(name) == nil
					}
					if ok {
						return id, nil
					}
				}
			}
		}
	} else if !os.IsNotExist(err) {
		return id, err
	}
	key, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	if err != nil {
		return id, err
	}
	serial, err := rand.Int(rand.Reader, new(big.Int).Lsh(big.NewInt(1), 128))
	if err != nil {
		return id, err
	}
	cert := &x509.Certificate{SerialNumber: serial, Subject: pkix.Name{CommonName: "ATHENA Presenter"},
		NotBefore: now.Add(-5 * time.Minute), NotAfter: now.AddDate(0, 6, 0), DNSNames: names, IPAddresses: ips,
		BasicConstraintsValid: true, KeyUsage: x509.KeyUsageDigitalSignature, ExtKeyUsage: []x509.ExtKeyUsage{x509.ExtKeyUsageServerAuth}}
	der, err := x509.CreateCertificate(rand.Reader, cert, root, &key.PublicKey, issuer)
	if err != nil {
		return id, err
	}
	priv, err := x509.MarshalPKCS8PrivateKey(key)
	if err != nil {
		return id, err
	}
	id = identity{string(pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: der})),
		string(pem.EncodeToMemory(&pem.Block{Type: "PRIVATE KEY", Bytes: priv}))}
	out, err := os.CreateTemp(dir, ".identity-*")
	if err != nil {
		return id, err
	}
	defer os.Remove(out.Name())
	err = json.NewEncoder(out).Encode(id)
	if closing := out.Close(); err == nil {
		err = closing
	}
	if err == nil {
		err = os.Rename(out.Name(), path)
	}
	return id, err
}

func run() error {
	if len(os.Args) < 3 {
		return fmt.Errorf("missing presenter TLS command or identity directory")
	}
	if os.Args[1] == "export-ca" {
		if err := os.MkdirAll(os.Args[2], 0700); err != nil {
			return err
		}
		root, _, err := presenterCA(os.Args[2])
		if err != nil {
			return err
		}
		_, err = os.Stdout.Write(root.Raw)
		return err
	}
	if os.Args[1] == "identity" {
		id, err := provision(os.Args[2])
		if err != nil {
			return err
		}
		return json.NewEncoder(os.Stdout).Encode(id)
	}
	editor := os.Args[1] == "editor"
	network, bind := "tcp4", "0.0.0.0:0"
	var relayToken string
	if editor {
		if len(os.Args) != 8 {
			return fmt.Errorf("expected editor DIR BACKEND_PORT ADDRESS PORT CERT KEY")
		}
		relayToken = os.Getenv("ATHENA_PRESENTER_RELAY_TOKEN")
		if relayToken == "" {
			return fmt.Errorf("missing presenter relay token")
		}
		if net.ParseIP(os.Args[4]).To4() == nil {
			network = "tcp6"
		}
		bind = net.JoinHostPort(os.Args[4], os.Args[5])
	} else if os.Args[1] != "serve" || len(os.Args) != 4 {
		return fmt.Errorf("invalid presenter TLS command")
	}
	port, err := strconv.Atoi(os.Args[3])
	if err != nil || port < 1 || port > 65535 {
		return fmt.Errorf("invalid backend port")
	}
	automatic := !editor || (os.Args[6] == "" && os.Args[7] == "")
	loadPair := func() (tls.Certificate, error) {
		if !automatic {
			return tls.LoadX509KeyPair(os.Args[6], os.Args[7])
		}
		id, err := provision(os.Args[2])
		if err != nil {
			return tls.Certificate{}, err
		}
		return tls.X509KeyPair([]byte(id.Cert), []byte(id.Key))
	}
	pair, err := loadPair()
	if err != nil {
		return err
	}
	ln, err := net.Listen(network, bind)
	if err != nil {
		return err
	}
	defer ln.Close()
	target := &url.URL{Scheme: "http", Host: net.JoinHostPort("127.0.0.1", strconv.Itoa(port))}
	proxy := &httputil.ReverseProxy{Rewrite: func(r *httputil.ProxyRequest) {
		r.SetURL(target)
		if editor {
			// The editor checks the original public Host and Origin together.
			r.Out.Host = r.In.Host
			r.Out.Header.Set("X-Athena-Presenter-Relay", relayToken)
		} else if r.In.Header.Get("Origin") != "" {
			r.Out.Header.Set("Origin", "https://"+target.Host)
		}
		ip, _, _ := net.SplitHostPort(r.In.RemoteAddr)
		r.Out.Header.Set("X-Athena-Presenter-Peer", ip)
	}}
	handler := http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		addr := r.Context().Value(http.LocalAddrContextKey).(net.Addr)
		if !editor && (r.Host != addr.String() || (r.Header.Get("Origin") != "" && r.Header.Get("Origin") != "https://"+r.Host)) {
			http.Error(w, "Unrecognized host or origin", http.StatusForbidden)
			return
		}
		proxy.ServeHTTP(w, r)
	})
	server := &http.Server{Handler: handler, ReadHeaderTimeout: 5 * time.Second, ReadTimeout: 15 * time.Second, IdleTimeout: 30 * time.Second}
	go func() { io.Copy(io.Discard, os.Stdin); server.Close() }()
	fmt.Println(ln.Addr().(*net.TCPAddr).Port)
	var mu sync.Mutex
	getCert := func(hello *tls.ClientHelloInfo) (*tls.Certificate, error) {
		if !automatic {
			return &pair, nil
		}
		mu.Lock()
		defer mu.Unlock()
		ip, _, err := net.SplitHostPort(hello.Conn.LocalAddr().String())
		if err != nil {
			return nil, err
		}
		if pair.Leaf == nil || pair.Leaf.VerifyHostname(ip) != nil || time.Now().After(pair.Leaf.NotAfter) {
			next, err := loadPair()
			if err != nil {
				return nil, err
			}
			pair = next
		}
		selected := pair
		return &selected, nil
	}
	server.TLSConfig = &tls.Config{GetCertificate: getCert, MinVersion: tls.VersionTLS12}
	err = server.ServeTLS(ln, "", "")
	if err == http.ErrServerClosed {
		return nil
	}
	return err
}

func main() {
	if err := run(); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
}
