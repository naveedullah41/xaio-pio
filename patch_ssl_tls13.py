"""
PlatformIO pre-build script — patches NetworkClientSecure/ssl_client.cpp
to survive TLS 1.3 NewSessionTicket records from HiveMQ Cloud.

Root cause
----------
After a TLS 1.3 handshake, HiveMQ Cloud sends one or more
NewSessionTicket post-handshake records.  When PubSubClient polls the
connection via connected() -> available() -> data_to_read(), the probe
call mbedtls_ssl_read(&ctx, NULL, 0) returns
MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET (-0x7B00).

That return value is negative, is not MBEDTLS_ERR_SSL_WANT_READ, and
is not MBEDTLS_ERR_SSL_WANT_WRITE — so data_to_read() passes it to
handle_error() and returns the negative code to available().
NetworkClientSecure::available() treats any negative result (other than
PEER_CLOSE_NOTIFY) as a fatal error: it calls stop(), clearing
_connected.  PubSubClient::connected() then sees the disconnect and
sets state = MQTT_CONNECTION_LOST (-3).

Fix
---
Wrap the probe call in a do-while loop that silently retries whenever
the return code is MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET, giving
mbedTLS a chance to process the ticket record(s) and continue normally.
MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET is defined in <mbedtls/ssl.h>
which ssl_client.cpp already includes.
"""

Import("env")
import os
import glob

# ── Locate ssl_client.cpp in the installed framework package ────────────────
pkg_dir = env.subst("$PROJECT_PACKAGES_DIR")
hits = glob.glob(os.path.join(
    pkg_dir,
    "framework-arduinoespressif32*",
    "libraries", "NetworkClientSecure", "src", "ssl_client.cpp"
))

if not hits:
    print("[patch_ssl] ERROR: ssl_client.cpp not found under: " + pkg_dir)
    env.Exit(1)

target = hits[0]

# ── Idempotency sentinel — skip if already patched ─────────────────────────
SENTINEL = "tls13-session-ticket-fix"

with open(target, "r", encoding="utf-8") as fh:
    src = fh.read()

if SENTINEL in src:
    print("[patch_ssl] already patched — skipping: " + target)
else:
    # Exact text to replace (tabs/spaces must match the source file)
    OLD = (
        '  ret = mbedtls_ssl_read(&ssl_client->ssl_ctx, NULL, 0);\n'
        '  //log_e("RET: %i",ret);   //for low level debug\n'
    )
    # Replacement: retry loop discards session-ticket records non-fatally
    NEW = (
        '  /* {sentinel} */\n'
        '  do {{ ret = mbedtls_ssl_read(&ssl_client->ssl_ctx, NULL, 0); }}\n'
        '  while (ret == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET);\n'
        '  //log_e("RET: %i",ret);   //for low level debug\n'
    ).format(sentinel=SENTINEL)

    if OLD not in src:
        print("[patch_ssl] ERROR: expected code pattern not found in: " + target)
        print("[patch_ssl] The framework may have been updated; review ssl_client.cpp manually.")
        env.Exit(1)

    with open(target, "w", encoding="utf-8") as fh:
        fh.write(src.replace(OLD, NEW, 1))

    print("[patch_ssl] TLS 1.3 session-ticket patch applied: " + target)
