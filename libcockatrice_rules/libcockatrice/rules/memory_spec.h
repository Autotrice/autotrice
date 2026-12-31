// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_MEMORY_SPEC_H
#define COCKATRICE_RULES_MEMORY_SPEC_H

#include "card_script.h"

namespace rules
{

/// One `&` part of a `RememberObjects$` / `ImprintCards$` value, classified by the shared memory reader.
struct RememberObjectPart
{
    QString form;           ///< the part as written, trimmed
    bool player = false;    ///< PlayerSpec reads it: it names players, not cards
    bool supported = false; ///< the shared Defined reader or PlayerSpec knows it
};

/// Splits @p value on '&' and classifies each part: a part the shared Defined reader supports is a card form, a
/// part PlayerSpec reads is a player form. A part neither reader knows comes back unsupported.
QList<RememberObjectPart> rememberObjectParts(const QString &value);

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
    /// An `as this enters` line of the face remembers. The server records that step even when it remembered nothing, so
    /// a memory that was never written means a player did the step by hand, not that it is empty.
    bool writesAsItEnters = false;
};

/// What memoryUseOf keeps on CardFace::specCache: the answer, the face it is for (sharing its data while the face is not
/// edited) and EffectRegistry::generation() when it was worked out. A face edited since, or a check registered or
/// removed since, makes it stale.
struct CachedMemoryUse
{
    MemoryUse use;
    CardFace source;
    quint64 registryGeneration = 0;

    [[nodiscard]] bool matches(const CardFace &face) const;
};

/// The memory use of @p face, kept on the face (CardFace::specCache) while its contents and
/// EffectRegistry::generation() stay the same. Safe from several game threads.
/// Answers an empty MemoryUse while a memoryUseOf on this thread is still working out writerUnsupported (it runs
/// checkSupport, which asks again); see memoryProbeActive.
MemoryUse memoryUseOf(const CardFace &face);

/// F3-5: whether a chain of @p face may read `Remembered` that no earlier link of its own resolve produced: another
/// ability of the face remembers it onto the permanent and every such writer is automated, so the permanent's stored
/// cards stand for it. The server still refuses when the permanent's memory is unknown.
bool readsStoredMemory(const CardFace &face);

/// True while memoryUseOf checks the face's abilities. checkSupport neither reads nor fills its cache then, because
/// its answer would be computed without the memory answer.
bool memoryProbeActive();

/// Whether the ability chain that starts at @p root (an `A:`, `T:` line or the first link of a Saga chapter) has a
/// link that remembers. Follows SubAbility$, Execute$ and the other keys that name an SVar of @p face.
bool chainRemembers(const CardFace &face, const ScriptAbility &root);

/// Whether @p ability remembers cards the plan keeps (the planned `Remember*` keys, not Token's pending groups), so a
/// gate read when a later step is reached sees the set. The Branch gate on the server asks the same as the parser.
bool linkPlansRememberedCards(const ScriptAbility &ability);

/// Whether @p ability moves the targets it remembers (`ChangeZone | ValidTgts$ | RememberTargets$`, a flicker). The
/// server refuses to read those cards back, so a Branch after such a link stays manual.
bool linkMovesRememberedTargets(const ScriptAbility &ability);

/// T8-384: whether a Branch arm's @p link asks the player something or works on hidden cards (a pick, a choice, a
/// look at the library), so a gated arm - planned before its condition is read - would prompt for a step that may
/// then be skipped. Any registered family not known to plan without a prompt counts. The parser and the server both
/// refuse such arms.
bool branchArmAsks(const ScriptAbility &link, const QMap<QString, QString> *svars = nullptr);

/// T8-384: whether the SVar text @p text, or any SVar it names (followed through operands, to a bounded depth), reads
/// chain state a Branch gate cannot re-read: Imprinted, Chosen, Targeted or Parent, and Remembered unless
/// @p memoryReadable.
bool svarReadsChainState(const QString &text, const QMap<QString, QString> &svars, bool memoryReadable, int depth = 0);

} // namespace rules

#endif
