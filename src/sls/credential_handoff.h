#pragma once
#include "sls/install_handoff.h"
#include "sls/provider_discovery.h"

namespace playden::sls {
// Credential-aware variant for hosts with a protected key lookup and a
// provider-specific authenticated transport. This does not grant depots or
// replace the Steam-owned installation manifest IDs.
inline InstallMetadata ResolveCredentialHandoff(
    std::uint32_t app_id,const ProviderSelection& selection,
    const CredentialLookup& credentials,const CredentialSourceFetch& fetch,
    const std::vector<steam::DepotInfo>& steam_authorized,
    const HandoffObserver& observe={},
    const ZipManifestDecoder& decode_zip=DecodeStoredZipManifest) {
  auto result=ApplyResolvedInstallMetadata(
      DiscoverManifestWithCredentials(app_id,selection,credentials,fetch,decode_zip),
      steam_authorized);
  if(observe)observe({app_id,result.status,result.resolution.source_id,result.depots});
  return result;
}

} // namespace playden::sls
