# Chapter 17 — Network Programming and HTTP Services

**Edition basis:** lib/std/net.ak, lib/std/http.ak, and lib/std/async.ak in the current AKSUM source tree.

AKSUM's networking modules are low-level and intentionally explicit. The current implementation uses Linux socket, poll, epoll, timerfd, and related syscalls. This chapter describes those actual implementations; it does not imply that the same source works unchanged on Windows, WASI, or bare metal.

## 17.1 File descriptors and sockets

The net module represents an open socket using an integer file descriptor. Functions return a non-negative descriptor on success or a negative syscall/error value on failure.

A descriptor is a resource. Close it when it is no longer needed. Do not close a descriptor while another part of the program is still using it.

## 17.2 IPv4 address construction

net_make_sockaddr_in(ip, port) accepts an IPv4 dotted-quad string and a port in the range 0–65535. It validates that the string contains four octets and that each octet is in the range 0–255. It allocates a 16-byte sockaddr_in structure and fills the family, network-order port, and address bytes.

It returns zero for an invalid IPv4 address. The caller is responsible for freeing the returned allocation after the socket syscall has consumed it; the higher-level net_tcp_listen and net_tcp_connect routines do this internally.

## 17.3 TCP server lifecycle

The source exposes these core functions:

| Function | Signature | Behavior |
|---|---|---|
| net_tcp_listen | (ip: str, port: int, backlog: int) -> int | Create IPv4 TCP socket, set SO_REUSEADDR, bind, listen |
| net_tcp_accept | (server_fd: int) -> int | Accept one pending connection |
| net_local_port | (fd: int) -> int | Query the locally bound port |
| net_poll_read | (fd: int, timeout_ms: int) -> int | Poll a descriptor for readability |
| net_send | (fd: int, data: str) -> int | Send UTF-8 bytes, looping over partial writes |
| net_recv | (fd: int, max_bytes: int) -> str | Read once, up to the requested byte count |
| net_recv_all | (fd: int, max_bytes: int) -> str | Repeatedly read until EOF/error or byte limit |
| net_close | (fd: int) -> void | Close the descriptor |

A server lifecycle is:

1. Call net_tcp_listen with the intended bind address, port, and backlog.
2. Check the returned descriptor for failure.
3. Poll or accept a connection.
4. Read and parse the request.
5. Send a response.
6. Close the client descriptor.
7. On shutdown, close the listening descriptor.

The address matters. Binding to 127.0.0.1 limits the listener to the local host. Binding to 0.0.0.0 exposes it on all IPv4 interfaces. Do not use the all-interface address on a public machine without authentication, firewall policy, request limits, and a security review.

## 17.4 One read is not a complete protocol message

net_recv performs one receive syscall and returns the bytes received. TCP is a byte stream; a single receive call may return only part of a request or may return multiple protocol fragments together.

net_recv_all repeatedly reads into a buffer until it reaches EOF/error or the configured maximum. It is useful for bounded streams, but it is not a substitute for parsing a framed protocol. A production protocol needs explicit message boundaries, maximum sizes, timeouts, and partial-message handling.

net_send loops over partial writes. If an error occurs before any bytes are sent, it returns the error. If some bytes have already been sent, it returns the partial byte count. The caller must decide whether to retry or close the connection.

## 17.5 IPv6 and non-blocking sockets

The net module also implements IPv6 address construction and TCP/UDP helpers, non-blocking socket configuration, socket error retrieval, and epoll helpers.

The source includes functions such as net_tcp6_listen, net_tcp6_connect, net_udp6_socket, net_udp6_bind, net_udp6_sendto, net_udp6_recvfrom, and net_set_nonblock.

The net module also includes a resolver path using getaddrinfo. Name resolution can block; do not assume a hostname-based connect is non-blocking just because the resulting socket is later placed in an event loop.

## 17.6 The HTTP/1.1 router

The http module builds a small HTTP/1.1 routing layer on top of net. Its main pieces are:

- http_router_new — allocate a router.
- http_route — register a method/path handler.
- http_use — register middleware.
- http_router_set_data — attach user data to the router.
- http_ctx_method, http_ctx_path, http_ctx_query, http_ctx_body — inspect request context.
- http_ctx_send — set a response status, content type, and body.
- http_ctx_json — send JSON.
- http_ctx_error — construct a JSON error response.
- http_router_stop — request that the serve loop stop.
- http_router_free — release router storage.
- http_serve — accept requests and dispatch them.

A handler has the function type fn(i64) -> i64 and receives an integer context handle. The source uses an internal HttpHandlerBox structure to store handler function values. This is an implementation-level callback interface; do not treat the integer context as an ordinary application data structure.

## 17.7 A minimal route shape

A route registration has this form:

~~~aksum
import "std/http";

func health_handler(ctx: i64) -> i64 {
    http_ctx_send(ctx, 200, "text/plain", "ok");
    return 0;
}
~~~

The router registration itself uses a function value:

~~~aksum
http_route(router, "GET", "/health", health_handler);
~~~

These fragments show the API shape, not a complete server. A complete service must create the router, register handlers, call http_serve with a bind address and port, and free the router after the server stops. Add the complete service as a CI fixture before calling it an executable example.

## 17.8 What the current http_serve loop actually does

The implementation of http_serve:

1. Creates a listening socket with net_tcp_listen.
2. Polls for readability with a fixed 250 ms timeout.
3. Accepts one connection.
4. Reads up to 16,384 bytes once through net_recv.
5. Dispatches the raw request string through http_dispatch_raw.
6. Sends the generated response.
7. Closes the client socket.
8. Increments the served-request counter.
9. Repeats until stop is requested or max_requests is reached.

This implementation is useful for learning and small controlled services. It is not a full production HTTP server. In particular, the visible serve loop handles one request per accepted connection, uses one bounded read, closes the connection after the response, and processes clients serially. Do not assume persistent connections, concurrent request execution, chunked transfer support, streaming bodies, or production-grade request hardening without checking the parser and tests.

## 17.9 Request and response validation

The HTTP parser reads a raw request string and extracts request data into a map. The response builder constructs a status line, headers, content length, and body.

Before exposing a service, test:

- Missing or malformed request line.
- Unknown method.
- Unknown route.
- Oversized request.
- Missing or duplicate headers.
- Invalid content length.
- Embedded control characters in header values.
- Invalid JSON payloads.
- Slow clients and connection timeouts.
- Error paths that must close descriptors.

Never concatenate untrusted input directly into an HTTP response header. Use the module's sanitization and response helpers, and review their exact behavior.

## 17.10 Asynchronous TCP with epoll

The async module builds an event-loop abstraction around Linux epoll. The loop stores:

- An epoll file descriptor.
- An event buffer.
- A vector of listeners.
- A vector of active connections.

The main API includes:

| Function | Purpose |
|---|---|
| async_loop_new | Create the epoll loop and internal vectors |
| async_listen | Create and register a non-blocking listener |
| async_listener_port | Return the bound port |
| async_accept | Return a queued accepted connection or zero |
| async_connect | Connect and register a connection |
| async_loop_poll | Wait for epoll events and drain ready sockets |
| async_conn_write | Write a string to a connection |
| async_conn_available | Return buffered receive bytes |
| async_conn_try_read | Read buffered bytes without blocking |
| async_conn_close | Close and deregister a connection |
| async_listener_close | Close and deregister a listener |
| async_loop_free | Release loop resources |

A port value of zero in async_listen requests an ephemeral port; async_listener_port returns the actual port selected by the operating system.

## 17.11 Event-loop ownership

The async module allocates listener and connection records and stores them in vectors owned by the loop. The caller must respect the lifetime of those records and close connections/listeners before freeing the loop.

async_loop_poll processes readiness events. It drains pending accepts for listeners and incoming bytes for connections. async_conn_try_read consumes data from the connection's receive buffer.

Do not assume that async_conn_try_read waits for data. It is designed to return immediately with available buffered bytes or an empty string when no bytes are ready.

One subtle implementation detail: async_connect currently calls the net TCP connect helper before wrapping the resulting descriptor as non-blocking. Therefore, the connect establishment path is not guaranteed to be fully asynchronous even though the connection is registered in the epoll loop afterward.

## 17.12 TLS support

The net module includes TLS helpers that dynamically load OpenSSL libraries and expose availability, context creation, accept/connect, send/receive, verification result, and close operations.

The presence of those functions does not mean every installation has OpenSSL available or that a default TLS context is secure for every application. Before using TLS, check net_tls_available, inspect the context and certificate-verification behavior, configure trusted roots and host-name validation, and test handshake failure paths.

Do not disable certificate verification merely to make a connection succeed.

## 17.13 Network security checklist

- Bind only to the intended interface.
- Authenticate requests that change data or trigger actions.
- Validate method, path, content type, body size, and every field.
- Set request and connection timeouts.
- Handle partial reads and writes.
- Close every socket on every error path.
- Avoid exposing internal error messages or secrets.
- Keep TLS certificate and hostname verification enabled.
- Rate-limit expensive endpoints.
- Protect shared state if handlers can run concurrently.
- Log request identifiers, not passwords or tokens.
- Test malformed and oversized inputs.

### Implementation files for this chapter

- lib/std/net.ak — IPv4/IPv6 sockets, poll, epoll, TLS, resolver, send/receive.
- lib/std/http.ak — HTTP parser, router, middleware, response builder, server loop.
- lib/std/async.ak — Linux epoll reactor and buffered asynchronous TCP.
- lib/std/str.ak — UTF-8 and byte-level string helpers.
- lib/std/json.ak — JSON parsing and serialization.
