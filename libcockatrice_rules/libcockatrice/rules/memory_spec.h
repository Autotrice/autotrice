#ifndef COCKATRICE_RULES_MEMORY_SPEC_H
#define COCKATRICE_RULES_MEMORY_SPEC_H

#include "card_script.h"

namespace rules
{

/// F3-4: whether a permanent has to keep what it remembers between resolves.
struct MemoryUse
{
    /// One ability chain of the face remembers (`RememberObjects$`, `RememberChanged$`, `RememberTargets$`, ...) and a
    /// different ability (trigger, activated, static, replacement or Saga chapter) reads `Remembered` with no
    /// remembering link before it in its own chain.
    bool persistsRemembered = false;
    /// Some remembering ability of the face is not automated, so a player resolves it by hand and the server cannot
    /// know everything the permanent remembers.
    bool writerUnsupported = false;
};

/// The memory use of @p face, kept per face contents (the scripts are not edited after loading).
MemoryUse memoryUseOf(const CardFace &face);

/// Whether the ability chain that starts at @p root (an `A:`, `T:` line or the first link of a Saga chapter) has a
/// link that remembers. Follows SubAbility$, Execute$ and the other keys that name an SVar of @p face.
bool chainRemembers(const CardFace &face, const ScriptAbility &root);

} // namespace rules

#endif
