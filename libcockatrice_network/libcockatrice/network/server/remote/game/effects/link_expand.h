#ifndef SERVER_LINK_EXPAND_H
#define SERVER_LINK_EXPAND_H

// The first-phase expansion of a chain's links: asks the choices planning needs (optional links, Charm modes,
// ChoosePlayer, dice, votes, unless payments, ...) and appends the links that will run. Re-entrant: everything it
// reads and changes is in ExpansionState, so CardEffectResolver::resolveImpl runs it while it plans a resolve and a
// resumed segment can run it on a state made by resumeExpansion(). Defined in server_card_effects.cpp.

#include "../server_prompt.h"
#include "segment_context.h"

#include <QHash>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <functional>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/unless_spec.h>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>

class GameEventStorage;
struct TriggerEventRecord;

namespace linkexpand
{

/// The chooser a picked branch is being expanded for (TempRemember$ Chooser).
struct TempChooser
{
    bool active = false;
    int playerId = -1;
    bool bare = false;
};

struct ExpansionState
{
    // What is being resolved.
    Server_Game *game = nullptr;
    Server_Player *caster = nullptr;
    const rules::CardScriptLibrary &library;
    Server_Card *card = nullptr;
    const rules::CardFace *face = nullptr; ///< must outlive the state
    Server_Card *sourcePermanent = nullptr;
    QList<Server_Player *> players = {};
    bool spellAscends = false;
    rules::TriggerScope triggerScope = {};
    const TriggerEventRecord *offerEvent = nullptr;
    PromptCursor *prompts = nullptr; ///< answers are read from here; must be set
    GameEventStorage *ges = nullptr; ///< gets what a choice announces (a random Charm mode); must be set
    /// #4646: trigger events and announcements the expansion planned (resolvesegment::SegmentContext::deferredNotes).
    /// Planning can still pause or refuse, so nothing here reaches the table until the segment commits.
    QList<resolvesegment::SegmentContext::DeferredNote> deferredNotes;
    bool canAsk = false; ///< false when the caller gave no cursor, so a question refuses the resolve
    bool wardOffer = false;

    // What an offered or delayed trigger carries.
    bool delayedRemembers = false;
    QList<Server_Card *> delayedCards = {};
    QHash<const Server_Card *, int> delayedVoteCounts = {};
    bool delayedVotedAll = false;
    std::optional<int> delayedChosenNumber = {};
    QHash<int, int> playerVoteCounts = {};
    bool playerVoted = false;
    bool conditionLapsed = false;

    // The players the chain has chosen or targeted so far.
    Server_Player *chosenPlayer = nullptr;
    bool playerWasChosen = false;
    bool playerPickedHere = false;
    RememberedCards expansionRemembered = {};
    Server_Player *targetedController = nullptr;
    Server_Player *targetedOwner = nullptr;
    /// The targets an earlier targeted link chose, for `TargetingPlayer$ ParentTargetedController` and kin read while
    /// the resolver picks a link's targets.
    QList<EffectTarget> parentTargets = {};
    Server_Card *parentTargetCard = nullptr;
    Server_Player *parentTargetController = nullptr;
    QString definedRefusal = {};

    // What the expansion produces.
    QList<rules::ScriptAbility> chain = {};
    /// review-G6-L3: the chain links the plan expands late, when it reaches them (an unless, a vote, a Repeat pass).
    QList<resolvesegment::LateLink> lateLinks = {};
    QList<std::tuple<int, int, int>> unlessSubRanges = {};
    QStringList skippedWarnings = {};
    bool halted = false;
    bool stoppedExpand = false;
    bool retireOfferedEffect = false;
    bool expandedHasTarget = false;
    bool choiceResolvedToNoOp = false;
    int noOpPlayerTargets = 0; // player-targeted links dropped as no-ops: each still owns one drawn player arrow
    bool optionalRememberCards = false;
    bool optionalRememberAmount = false;
    bool unlessRememberDamaged = false;
    int rollsPlanned = 0;
    /// Base power / toughness a die-result exchange earlier in this pass has already set, for the next roll to read.
    QHash<const Server_Card *, QPair<int, int>> plannedBasePt = {};
    /// RollDiceIncrement costs earlier rolls of this pass already planned: per adjuster (counters spent, 1 once its
    /// once-a-turn use is planned) and per player (life to be paid).
    QHash<const Server_Card *, QPair<int, int>> plannedAdjust = {};
    QHash<int, int> plannedLifePaid = {};
    int offersPlanned = 0;
    int randomCharmsPlanned = 0;
    QMap<QString, QString> expandedSvars = {};
    QMap<QString, QString> producedSvars = {};
    QMap<QString, QString> splicedSvars = {};
    const rules::CardFace *expandFace = nullptr; ///< whose SVars the link being expanded reads
    bool charmModeChosen = false;
    QHash<int, resolvesegment::BranchTag> branchTags = {};
    QHash<int, std::pair<int, int>> repeatPass = {};
    QHash<int, QList<Server_Card *>> repeatPassCards = {};
    QSet<int> repeatPassImprinted = {};
    QHash<int, rules::ScriptAbility> repeatLoopGates = {};
    QSet<int> repeatPassClear = {};
    QHash<int, QList<Server_Player *>> repeatPassPlayers = {};
    int repeatGroups = 0;
    QList<std::shared_ptr<guardedeffect::BranchGate>> branchGates = {};
    QList<std::pair<Server_Player *, rules::ManaPool>> unlessPayments = {};
    QMap<int, rules::ManaPool> unlessPoolLeft = {};
    /// t8-818c: payer id -> graveyard cards the unless payments planned so far exile (a later Repeat pass must not
    /// count or offer them again).
    QMap<int, int> unlessGraveTaken = {};
    int unlessQuestions = 0;
    TempChooser tempChooser = {};
    /// t8-796a: false while expanding the one link a plan reached late: its UnlessCost$ is asked now, with the picked
    /// number visible (expansionRemembered), instead of being recorded as a late link again.
    bool lateUnlessAllowed = true;
    /// #4241: the one Repeat a plan reached late, after the number its gate or loop count reads was picked: it
    /// reads that number from expansionRemembered. Every other Repeat, and every RepeatEach, GenericChoice and
    /// TwoPiles, sees its gate as before.
    bool lateRepeatGate = false;
    /// UNLESS-MEMORY (#2882): the targeted spell's controller (and target) for a late unless whose payer is
    /// `TargetedController`, read from the link's targets when the plan reaches it.
    Server_Player *lateTargetedPayer = nullptr;
    Server_Card *lateTargetedTargetCard = nullptr;
    Server_Player *lateTargetedTargetController = nullptr;
    Server_Player *lateTargetedTargetPlayer = nullptr;
    /// t8-796c: the next link expandLink takes is a RepeatEach pass body the chain walk judged (its picker is the
    /// payer), so its late unless may sit on a store link. Only that link reads it, not the links behind it.
    bool unlessPerPassNext = false;
    /// t8-796a: the late link's SubAbility$ links already sit in the chain, so they are not expanded again.
    bool noFollowSubs = false;
    /// t8-995b: the stored answers this expansion has taken, for a segment that expands a link late and counts them.
    int answersTaken = 0;
    /// t8-1008: true while the arms of a Branch planned after a pause (rules::branchPausable) are expanded: a plain
    /// Optional$ "may" on an arm link is not asked here but tagged `OptionalLateDescription`, and asked by the plan
    /// once the Branch's gate is read on the live board (CR 608.2c, 608.2d).
    bool lateOptionalArm = false;
    /// t8-796b: the caster's energy the plan so far holds (what earlier planned links gave or took), for the late link:
    /// its chain starts empty, so the earlier links are not summed from it.
    int plannedEnergyBase = 0;

    /// Asks @p spec; false (and halted) when there is no stored answer.
    bool ask(const PromptSpec &spec, QStringList &keys);
    /// Takes the mana of an accepted UnlessCost$ from @p payer's pool. With @p mayAskAgain, a "pay" the pool can't
    /// cover is asked again, so they may tap mana first or decline; @p paid ends up false when no mana was taken.
    /// Returns false while a question is open.
    bool takeUnlessMana(const PromptSpec &spec,
                        const rules::Cost &owedCost,
                        const QString &costText,
                        Server_Player *payer,
                        int question,
                        bool mayAskAgain,
                        QStringList &keys,
                        bool &paid);
    /// Takes the answers to earlier re-asks of @p question that are still stored (the pool was short on an earlier
    /// plan, so the payer was asked to tap mana first), in order; the last one decides and ends up in @p keys as pay or
    /// decline. Returns false while a question is open.
    bool takeLeftoverRetryAnswers(const PromptSpec &spec,
                                  const QString &costText,
                                  Server_Player *payer,
                                  int question,
                                  QStringList &keys);
    /// The players a `Defined$` value names, read with the planning state.
    QList<Server_Player *> definedPlayers(const QString &defined);
    /// Records why a trigger cost that needs the trigger's own source can't be paid.
    void recordTriggeredSourceGap(const rules::UnlessSpec &unless, const Server_Player *payer) const;
};

/// Expands @p rawLink and the links behind it onto state.chain. @p depth is 0 for a caller outside the expansion.
void expandLink(ExpansionState &state, const rules::ScriptAbility &rawLink, int depth);

/// The state to expand links of a resumed segment with, reading answers from @p prompts and
/// announcing into @p ges. @p seg must outlive it.
/// Not carried by a segment, so left at their start values: the trigger scope beyond its spawner and gift flags, the
/// SVars earlier links produced, and the roll, offer, random-pick, unless-question and repeat-group numbering (a link
/// planned late starts from resumeLate instead, which carries the counters on).
ExpansionState resumeExpansion(const resolvesegment::SegmentContext &seg, PromptCursor &prompts, GameEventStorage &ges);

/// review-G6-L2: the counters a link the plan expands late (a late link record: a vote, an unless, a Repeat pass)
/// carries on from: the roll, offer and random-pick numbering (the card keeps each roll, offer and
/// pick under its number, so a fresh state would read the first ones again) and what the unless questions planned so
/// far left. A new counter of this kind belongs here, read by copyLateCounters and written back by commitLate.
inline void copyLateCounters(const resolvesegment::SegmentContext &seg, ExpansionState &state)
{
    state.rollsPlanned = seg.rollsPlanned;
    state.offersPlanned = seg.offersPlanned;
    state.randomCharmsPlanned = seg.randomCharmsPlanned;
    state.unlessPoolLeft = seg.unlessPoolLeft;
    state.unlessGraveTaken = seg.unlessGraveTaken;
    state.unlessQuestions = seg.unlessQuestions;
}

/// review-G6-L2: counts the answers the late expansion @p state took as answers @p seg used (a resumed segment's
/// replan checks it used every stored answer, also when the expansion stopped at the next open question), and, unless
/// it halted, writes what it left of those counters back to @p seg. Call it right after the expansion.
inline void commitLate(resolvesegment::SegmentContext &seg, const ExpansionState &state)
{
    seg.answersUsed += state.answersTaken;
    if (state.halted) {
        return; // the plan stops here: what the expansion counted is not planned
    }
    seg.deferredNotes.append(state.deferredNotes); // #4646: they run when the segment commits
    seg.rollsPlanned = state.rollsPlanned;
    seg.offersPlanned = state.offersPlanned;
    seg.randomCharmsPlanned = state.randomCharmsPlanned;
    seg.unlessPoolLeft = state.unlessPoolLeft;
    seg.unlessGraveTaken = state.unlessGraveTaken;
    seg.unlessQuestions = state.unlessQuestions;
}

/// review-G6-L2: the state to expand one link the plan reaches late with: resumeExpansion's, carrying on from the
/// segment's counters (copyLateCounters), the cards the plan remembers so far (@p remembered) and the caster's energy
/// the steps planned so far hold (@p plannedEnergyBase). Hand it to commitLate once the link is expanded.
ExpansionState resumeLate(const resolvesegment::SegmentContext &seg,
                          PromptCursor &prompts,
                          GameEventStorage &ges,
                          const RememberedCards &remembered,
                          int plannedEnergyBase);

} // namespace linkexpand

#endif
