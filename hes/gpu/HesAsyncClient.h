// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

// Only the user client supplies a process owner and a manifest. The private
// display blit uses owner zero, and the boot probes supply no manifest.
// Both snapshots must be valid: alias expansion can invalidate a complete
// wire list. This is an admission check, never a substitute for publication.
namespace HesAsyncClient {
template<class List>
inline bool eligible(int owner,bool scoped,bool partial,const List *input,
                     const List &resolved,bool privateOnly=false){
    return owner>1 && !scoped && !partial && input &&
        input->has_manifest && input->complete && !input->reasons &&
        resolved.has_manifest && resolved.complete && !resolved.reasons &&
        ((input->count && resolved.count) ||
         (privateOnly && !input->count && !resolved.count));
}
}
