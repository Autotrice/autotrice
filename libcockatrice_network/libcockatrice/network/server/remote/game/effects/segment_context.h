#ifndef SERVER_SEGMENT_CONTEXT_H
#define SERVER_SEGMENT_CONTEXT_H

// The state one resolve segment runs on: CardEffectResolver builds it once a chain is planned, a paused resolve keeps
// it, and the resumed segment reads it again.

#include "../effect_handler.h"
#include "../resolve_pause.h"
#include "../server_card_effects.h"
#include "guarded_effect.h"
#include "resolve_arms.h"

#include <QHash>
#include <QList>
#include <QMap>
#include <QPair>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <functional>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>
#include <memory>
#include <optional>
#include <utility>

namespace resolvesegment
{

struct BranchTag
{
    int group;
    bool trueArm;
};

struct PreCardSnap
{
    const Server_Card *ptr = nullptr;
    int playerId = -1;
    int ownerId = -1;
    QString zone;
    int cardId = -1;
};

struct SegmentContext
{
    Server_Game *game = nullptr;
    Server_Player *caster = nullptr;
    const rules::CardScriptLibrary &library;
    Server_Card *card = nullptr;
    Server_CardZone *stack = nullptr;
    QString faceName;
    rules::CardFace face;
    int choiceFaceIndex = 0;
    QString choiceAlternateMode;
    bool syntheticInitiativeOffer = false;
    Server_Card *sourcePermanent = nullptr;
    rules::ScriptAbility firstLink;
    QList<Server_Player *> players;
    rules::FaceSupport support;
    QStringList fullReasons;
    bool wardOffer = false;
    Server_Card *wardedSpell = nullptr;
    bool auraSpell = false;
    bool charmModeChosen = false;
    bool typeCyclingOffer = false;
    bool spellAscends = false;
    int readAheadChapter = 0;
    int resolvedLimitPlayerId = -1;
    QString resolvedLimitZone;
    int resolvedLimitCardId = -1;
    int resolvedLimitKey = 0;
    QList<rules::ScriptAbility> supportedLinks;
    QList<rules::ScriptAbility> linkGates;
    QHash<int, QList<resolvearms::Target>> linkTargets;
    QList<bool> skippedTargetedBefore;
    QStringList droppedTargets;
    QHash<int, BranchTag> branchTags;
    QHash<int, std::pair<int, int>> repeatPass;
    /// RepeatEach group -> the cards its passes are on, in pass order, recorded where each pass is built. While a pass
    /// is planned, its card is the one the frame holds: the remembered one, or with `UseImprinted$` the imprinted one.
    QHash<int, QList<Server_Card *>> repeatPassCards;
    /// RepeatEach groups whose subject goes into the imprinted set (`UseImprinted$ True`), not the remembered one.
    QSet<int> repeatPassImprinted;
    /// RepeatEach groups with `ClearRemembered$ True`: the parent's remembered set is gone around each pass, so a
    /// pass sees only its own subject and the links after the loop see empty memory.
    QSet<int> repeatPassClear;
    /// RepeatEach group -> the players its passes are on, in pass order. While a pass is planned, its player is the
    /// remembered one, so a selector's `RememberedPlayerCtrl` / `IsRemembered` reads it.
    QHash<int, QList<Server_Player *>> repeatPassPlayers;
    /// RepeatEach group -> its loop link, when the link's gate reads what an earlier link remembers: measured when the
    /// loop's first pass is reached, and a failed gate skips every pass.
    QHash<int, rules::ScriptAbility> repeatLoopGates;
    QList<std::shared_ptr<guardedeffect::BranchGate>> branchGates;
    QList<std::pair<Server_Player *, rules::ManaPool>> unlessPayments;
    QStringList skippedWarnings;

    int startLinkIndex = 0;
    QList<resolvearms::Target> latestTargets;
    QList<resolvearms::Target> parentTargets;
    QList<resolvearms::Target> chainTargets; ///< every target the chain chose so far, for `Defined$ Targeted`
    Server_Player *targetedController = nullptr;
    Server_Player *targetedOwner = nullptr;
    Server_Player *chosenPlayer = nullptr;
    bool playerWasChosen = false;
    bool playerPickedHere = false; ///< picked by a link of this chain, not read from the ability on the stack
    bool choiceResolvedToNoOp = false;
    bool fizzled = false;
    bool wardCountered = false; ///< the spell was countered because a Ward cost was not paid
    bool conditionLapsed = false;
    int supportedEffects = 0;
    bool handChangedByOther = false;
    QString handChangedBy;
    QString boardChangedBy;
    bool nonDrawStepPlanned = false;
    int nextTokenGroup = 0;
    bool spellSelfExile = false;
    bool retireOfferedEffect = false; ///< P3b: the static chain of an Effect trigger exiles the Effect itself
    rules::ZoneMoveSpec exileCounters;
    RememberedCards remembered;
    /// SPLICE: the SVars of the cards spliced onto the spell, under their final (per-card) names.
    QMap<QString, QString> splicedSvars;
    QHash<int, QList<Server_Card *>> tokenGroupCards;
    QList<QPair<QPointer<Server_Card>, int>> priorDealt;
    QList<QPointer<Server_Card>> priorDeathtouch;
    bool chapterResolvedNoted = false;
    std::optional<int> resolutionNumber; ///< EffectPlanContext::resolutionNumber, kept over a pause

    bool hasCursor = false;
    QString definedRefusal;
    bool isResume = false;
    bool planOnly = false;
    bool pausedOut = false;
    int answersUsed = 0;
    int bargainedBefore = -1;    ///< card's bargained state before resolve asked it (restored on undo)
    int teamworkBefore = -1;     ///< the same for its teamwork state
    int optionalCostBefore = -1; ///< #4646: its optional-cost answer before resolve asked it (restored on undo)
    int xPaidBefore = -1;        ///< #4646: its X before an unless cost's "Choose X" set it (restored on undo)
    /// true once runResolveSegment captures spellSnapshot with the before values above: from then on the answers stay
    bool bargainedCommitted = false;
    /// #4646: what planning noted for the table (trigger events such as FacesDilemma, GiveGift and
    /// PayCumulativeUpkeep, and the chat line of a random Charm pick). Planning can still pause at a prompt or refuse,
    /// and is then planned again, so these run only once the segment commits (flushDeferredNotes), in the order noted.
    struct DeferredNote
    {
        std::function<void(GameEventStorage &)> run;
        /// True for cast-time choice notes (FacesDilemma and random Charm mode announcements, CR 601.2b) that still
        /// happened if the spell or ability later fizzles or is countered by Ward. False for resolution-only notes
        /// (GiveGift, PayCumulativeUpkeep, post-reveal GenericChoice) that are dropped when fizzled.
        bool keepOnFizzle = false;
    };
    QList<DeferredNote> deferredNotes;
    std::shared_ptr<resolvepause::PausedResolve> paused;
    ResolveRecord *existingRecord = nullptr;
    /// t8-796a: what the expansion left of the unless questions (payer id -> mana pool after the payments planned so
    /// far, and the question count), so an unless the plan reaches late carries on from them.
    QMap<int, rules::ManaPool> unlessPoolLeft;
    QMap<int, int> unlessGraveTaken; ///< t8-818c: payer id -> graveyard cards the planned unless payments exile
    int unlessQuestions = 0;
    /// t8-818a: the roll / offer / random-charm counters the expansion ended on, so a later Repeat pass expanded at
    /// its marker reads fresh rolls (the card keeps each roll under its index) instead of the first pass's.
    int rollsPlanned = 0;
    int offersPlanned = 0;
    int randomCharmsPlanned = 0;
    /// review-G6-L3: the supportedLinks the plan expands late when it reaches them (late_link.h), by index.
    QList<LateLink> lateLinks;
};

/// #4646: runs and clears @p notes (what a plan noted for the table), now that the plan commits.
/// When @p fizzled is true, only notes marked keepOnFizzle run; resolution-only notes are dropped.
inline void flushDeferredNotes(QList<SegmentContext::DeferredNote> &notes, GameEventStorage &ges, bool fizzled = false)
{
    const QList<SegmentContext::DeferredNote> pending = std::move(notes);
    notes.clear();
    for (const SegmentContext::DeferredNote &note : pending) {
        if (!fizzled || note.keepOnFizzle) {
            note.run(ges);
        }
    }
}

} // namespace resolvesegment

#endif
