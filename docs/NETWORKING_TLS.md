# Networking & OpenSSL 3 TLS (`lib/std/net.ak`)

## Capabilities Implemented in AKSUM 2.2

`lib/std/net.ak` preserves all IPv4 (`net_tcp_listen`, `net_tcp_connect`, `net_poll_read`, `net_send`, `net_recv`, `net_recv_all`) and HTTP/1.1 helpers while adding production Linux networking and OpenSSL 3 TLS 1.2/1.3:

### 1. IPv6 Dual-Stack & Address Parsing
- `net_make_sockaddr_in6(ip, port)`: Builds a 28-byte Linux `struct sockaddr_in6` (`AF_INET6 = 10`) supporting `::1`, `::`, compressed `::` hex groups, bracketed `[::1]`, `%scope` suffixes, and IPv4-mapped `::ffff:a.b.c.d`. Rejects malformed multiple `::` and invalid ports.
- `net_tcp6_listen(ip, port, backlog)`, `net_tcp6_connect(ip, port)`, `net_udp6_socket()`, and `net_local_port(fd)` (`SYS_getsockname = 51` for ephemeral port `0` discovery).

### 2. Non-Blocking I/O, `poll`, and Cancellation Pipes
- `net_set_nonblock(fd, nonblock)`: Sets/clears `O_NONBLOCK` (`2048`) via `SYS_fcntl = 72` (`F_GETFL`/`F_SETFL`).
- `net_poll_event(fd, events, timeout_ms)`: Polls any event bitmask (`POLLIN=1`, `POLLOUT=4`) returning `revents`, `0` on timeout, or `<0` errno.
- `net_cancel_pair_new()`, `net_cancel_pair_signal(pair)`, `net_cancel_pair_reset(pair)`, `net_cancel_pair_free(pair)`, and `net_poll_cancelable(fd, pair, events, timeout_ms)`: Uses a non-blocking Linux `pipe2` pair (`SYS_pipe2 = 293`) to abort waiting `poll` calls cleanly (returns `-125` / `-ECANCELED` when signaled).

### 3. DNS / Name Resolution
- `net_resolve_ip(host, prefer_v6)`: Calls libc `getaddrinfo` / `freeaddrinfo` (honoring `/etc/hosts` and system DNS) and formats IPv4/IPv6 results.
- `net_tcp_connect_host(host, port)`: Iterates `getaddrinfo` address results (`AF_UNSPEC`, `SOCK_STREAM`) until TCP connect succeeds.

### 4. OpenSSL 3 TLS 1.2 / 1.3 via `dlopen` + `__ak_ccall`
- Dynamically loads `libcrypto.so.3` and `libssl.so.3` at runtime using `dlopen`/`dlsym` and invokes C function pointers safely via the runtime x86-64 SysV ABI bridge `__ak_ccall` (`rt_x86_64.c`):
  - `net_tls_available()`
  - `net_tls_server_ctx(cert_pem, key_pem)` / `net_tls_ctx_free(ctx)`
  - `net_tls_accept(server_ctx, client_fd)`
  - `net_tls_connect_fd(fd, hostname, ca_file, verify_peer)` / `net_tls_connect(host, port, ca_file, verify_peer)`
  - `net_tls_send(tls, data)`, `net_tls_recv(tls, max_bytes)`, `net_tls_verify_result(tls)`, `net_tls_close(tls)`
- **Verification Security:** Enables `SSL_CTX_set_verify(..., SSL_VERIFY_PEER, NULL)`, sets SNI (`SSL_ctrl(..., 55, 0, hostname)`), and enforces X.509 SAN/CN hostname validation (`SSL_set1_host`).
- **Tests:** Verified end-to-end in `tests/net_tls_v22.ak` (IPv6 `[::1]` echo, cancelable poll `-125`/timeout, `getaddrinfo("localhost")`, valid HTTPS-over-IPv6 TLS handshake, wrong-hostname rejection, and untrusted-CA rejection).
