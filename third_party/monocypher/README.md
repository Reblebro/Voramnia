# Monocypher 4.0.2

These four unmodified source/header files come from the upstream
`monocypher-4.0.2.tar.gz` release, SHA-256
`38d07179738c0c90677dba3ceb7a7b8496bcfea758ba1a53e803fed30ae0879c`:

- `src/monocypher.c`
- `src/monocypher.h`
- `src/optional/monocypher-ed25519.c`
- `src/optional/monocypher-ed25519.h`

The upstream license is dual BSD-2-Clause OR CC0-1.0; see `LICENCE.md`.
Voramnia links only the Ed25519 check code needed by the signed USB update
verifier and the optional signed relay lab. The private key and signing
operations stay outside Voramnia.
