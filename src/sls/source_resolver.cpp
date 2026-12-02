#include "sls/source_resolver.h"
#include <utility>

namespace playden::sls {
const char* ParseSourcePayload(std::uint32_t app_id, std::string_view payload,
                               ManifestMetadata* metadata, const ZipManifestDecoder& decode_zip) {
  if (payload.size() > 1024 * 1024) return "response_too_large";
  std::string decoded, error;
  if (payload.size() >= 4 && payload.compare(0, 4, "PK\x03\x04") == 0) {
    if (!decode_zip || !decode_zip(payload, app_id, &decoded, &error) ||
        decoded.size() > 1024 * 1024) return "invalid_archive";
    payload = decoded;
  }
  if (!metadata || !ParseManifestMetadata(app_id, payload, metadata, &error) ||
      metadata->depots.empty()) return "invalid_manifest";
  return "success";
}
Resolution ResolveManifest(std::uint32_t app_id, const std::vector<Source>& sources,
                           const SourceFetch& fetch, const ZipManifestDecoder& decode_zip) {
  Resolution result;
  if (!app_id || !fetch) return result;
  // Disabled and API-key-only sources are excluded until a credential-aware transport exists.
  for (const auto& source : ActiveSources(sources)) {
    const auto url = SourceUrl(source, app_id);
    if (url.empty()) continue;
    std::string payload, error;
    if (!fetch(url, &payload, &error)) {
      result.attempts.push_back({source.id, "fetch_failed"});
      continue;
    }
    ManifestMetadata parsed;
    const std::string status = ParseSourcePayload(app_id, payload, &parsed, decode_zip);
    if (status != "success") {
      result.attempts.push_back({source.id, status});
      continue;
    }
    result.attempts.push_back({source.id, "success"});
    result.ok = true;
    result.source_id = source.id;
    result.metadata = std::move(parsed);
    return result;
  }
  return result;
}
}
