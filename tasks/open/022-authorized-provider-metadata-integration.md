# 022: Authorized provider metadata integration — Phase 1.1
Base branch: windows-preview-test

## Goal
Grok owns the supporting provider metadata integration work, formerly assigned to ChatGPT. Complete the existing metadata interface for public, documented or otherwise explicitly authorized data sources, without introducing a second installation pipeline.

## Scope
- Review the existing provider discovery, metadata normalization, source priority, failure handling and native handoff interfaces. Reuse the existing interfaces.
- Implement and test ordinary public game metadata (app identity, title, version information where legitimately available), and use synthetic responses to validate optional provider adapters, fallback, cancellation, timeouts and rate limits.
- Use official or documented authorized APIs only where the permitted access and data are established. For Hubcap, Lua.tools or Ryuu, document any unverified API/data authorization as blocked; do not connect to a service that distributes unauthorized game manifests, depot keys or other restricted content. Do not retrieve such artifacts or implement a path to acquire games without entitlement.
- Preserve native Steam entitlement decisions and authoritative installation metadata; no change to licenses, DRM, acquisition rights, or content verification. Synthetic tests must remain isolated from production. No real credentials or secrets in fixtures.
- Keep shared application screens and game-management UI under ChatGPT ownership. No independent merges, new workflows, private Unchained access or parallel installer.

## Acceptance
Submit a PR with the supporting implementation, regression tests and a clear matrix of integrated versus blocked data sources. Demonstrate that unavailable or invalid optional metadata never alters the authorized installation decision. Report actual test results and integration requirements, including any unresolved questions. Coordinate with ChatGPT before touching shared UI or native acquisition interfaces.
