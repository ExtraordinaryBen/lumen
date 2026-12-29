# Security

Lumen is designed for trusted home-LAN use on modded consoles. It is not hardened for hostile or untrusted networks.

## Threat model

- **Trusted environment assumed.** The console, Lumen, and connected peers are expected to be on a private network you control.
- **FTP server.** Lumen's FTP server is for convenient local file transfer. Use a strong password, keep it on a trusted LAN, and do not expose it to the Internet. Credentials are stored in local Lumen config on the console.
- **Game Share / Net Disc.** Game Share traffic is intended for trusted peers on the same LAN. Do not accept Game Share connections from untrusted hosts. Shared content should be treated as coming from a trusted operator.
- **Plugins and downloads.** Lua plugins run inside Lumen with the permissions Lumen exposes (filesystem/network as provided by the host). Install only plugins you trust. Remote catalogues/manifests should come from sources you trust.
- **No secrets in logs/issues.** Bug reports may include paths, IPs, titles, and config state. Do not post FTP passwords, tokens, or private keys.

## Reporting

Report security issues privately to the maintainers before public disclosure when possible. If there is no private channel available, open a GitHub issue with only the minimum details needed to reproduce and avoid posting secrets or exploit payloads.
