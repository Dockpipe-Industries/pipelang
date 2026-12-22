# Bounded Base64 decoding

The MCP per-request header contract accepts RFC 4648 standard Base64
enclosed in a protocol-specific wrapper. The wrapper belongs to the
application. The reusable decoder belongs in a portable PipeLang module.
No dedicated PipeLang issue was found on 2026-12-21.

Decode complete padded quartets to bytes, validate symbols and padding,
and reject input beyond the declared byte ceiling before allocating the
output. Accept binary input including zero and non-UTF-8 octets. Preserve
cancellation without exposing partial bytes. Exclude URL-safe and MIME
variants. Qualify a relocated source library with independent vectors,
bad alphabet and padding, and both sides of the consumer size limit.
