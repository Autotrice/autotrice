#pragma once

// Private to server_card_effects.cpp and the files split from it.

#include "../../server.h"
#include "../../server_room.h"
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_card_snapshot.h"
#include "../effect_support_move_verdict.h"
#include "../effect_support_replacement_gates.h"
#include "../resolve_pause.h"
#include "../server_arrow.h"
#include "../server_cant_actions.h"
#include "../server_cant_target.h"
#include "../server_card.h"
#include "../server_card_effects.h"
#include "../server_cardzone.h"
#include "../server_combat.h"
#include "../server_counter.h"
#include "../server_effect_statics.h"
#include "../server_enter_event.h"
#include "../server_etb_counters.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_granted_abilities.h"
#include "../server_keyword_statics.h"
#include "../server_life_statics.h"
#include "../server_lost_abilities.h"
#include "../server_mana.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "../server_unless_cost.h"
#include "bid_life_expand.h"
#include "damage_counter_removal.h"
#include "damage_planner.h"
#include "earlier_targets.h"
#include "entering_amount.h"
#include "exiled_with.h"
#include "guarded_effect.h"
#include "late_repeat.h"
#include "leave_planner.h"
#include "library_ledger.h"
#include "life_replace.h"
#include "link_condition_gate.h"
#include "link_expand.h"
#include "minigame_expand.h"
#include "replacement_body.h"
#include "resolve_arms.h"
#include "resolve_step.h"
#include "secret_number_expand.h"
#include "server_response_containers.h"
#include "token_replace.h"
#include "vote_expand.h"

#include <QHash>
#include <QList>
#include <QMap>
#include <QPair>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_shuffle.pb.h>
#include <libcockatrice/protocol/pb/event_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_say.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_arrow.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/branch_spec.h>
#include <libcockatrice/rules/cant_prevent_static.h>
#include <libcockatrice/rules/cant_regenerate.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/change_targets.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/dice_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/effects/seek_make_card.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/link_facts.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/memory_spec.h>
#include <libcockatrice/rules/optional_attack_cost.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/paused_pick.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/roll_adjust_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/rules/target_spec.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/triggers/chapter.h>
#include <libcockatrice/rules/unless_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>
#include <numeric>
#include <optional>
#include <tuple>
#include <utility>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using effectsupport::blockingReplacer;
using effectsupport::findOwner;
using effectsupport::forgeZone;
using effectsupport::moveCards;
using effectsupport::recreateToken;
using effectsupport::restoreCardState;
using effectsupport::snapshotCard;
using serverrules::cantRegenerate;
using serverrules::chooseFace;
using serverrules::FaceChoice;
using serverrules::faceOf;
using serverrules::factsOf;
using serverrules::hasType;
using serverrules::isCreature;
using serverrules::isIndestructible;
using serverrules::livePlayers;
using serverrules::loyaltyCounterOf;

namespace resolveinternal
{

using damageplanner::GainPreventedLifeEffect;
using damageplanner::RetireEffectEffect;
using resolvearms::milledCardRef;
using resolvearms::milledZone;
using resolvearms::Step;
using resolvearms::Target;
using resolvesegment::BranchTag;
using resolvesegment::PreCardSnap;
using resolvesegment::SegmentContext;

class UnlessPaymentEffect;
class UnpromptedPickEffect;
class RememberWithTokensEffect;

/// What replaces the destruction of a permanent: nothing, a regeneration shield, or Umbra armor (CR 702.89a).
struct DestructionSave
{
    enum Kind
    {
        None,
        Regenerate,
        Umbra,
        Shield,    ///< a shield counter comes off instead (CR 122.1c)
        Ambiguous, ///< two replacements would save it: the controller chooses (CR 616.1), so it is kept by hand
        Survives,  ///< destroyOutcome only: indestructible, the destroy does nothing to it (CR 702.12b)
        Unknown    ///< destroyOutcome only: whether it is indestructible can't be told
    } kind = None;
    Server_Card *umbra = nullptr; ///< the Aura Umbra armor destroys, when kind is Umbra
    bool sacrifice = false;       ///< Umbra: the Aura is sacrificed instead and the card gains indestructible
    QString reason;               ///< why the controller has to choose, when kind is Ambiguous
};

enum class Legality
{
    Legal,
    Illegal,
    Unknown, ///< the server can't tell; resolve refuses and the query leaves the card unmarked
};

/// One targeted link of a spell, as MUST-TARGET reads it.
struct MustTargetLink
{
    const rules::ScriptAbility *link = nullptr;
    QStringList otherZones;
    int max = 1; ///< most targets the link may take; a link that can take none offers nothing
};

bool basicLandMoveTouches(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const Server_Player *caster,
                          const rules::ScriptAbility &move,
                          const QString &selector);

bool linkTouchesLibrary(const rules::ScriptAbility &other);

bool readsCardDamageSource(const rules::ScriptAbility &link);

bool linkMovesOwnSpell(const rules::ScriptAbility &link);

bool linkSweepsGraveyard(const rules::ScriptAbility &link);

bool linkSweepsHand(const rules::ScriptAbility &link);

bool linkFillsHand(const rules::ScriptAbility &link);

bool linkShufflesLibrary(const rules::ScriptAbility &link);

QStringList targetZonesOf(const rules::ScriptAbility &link);

QString unlessRetryKey(bool pay, int question, int payerId);

rules::ManaPool
unlessPayment(const rules::Cost &cost, const rules::ManaPool &pool, const rules::ManaConversion &conversion = {});

bool unlessManaCovers(const rules::Cost &cost, const rules::ManaPool &pool, const rules::ManaConversion &conversion);

bool unlessPayerMightPayMana(const Server_Player *payer, const rules::CardScriptLibrary &library);

bool unlessManaUnpayable(const rules::Cost &cost,
                         const Server_Player *payer,
                         const rules::ManaPool &pool,
                         const rules::ManaConversion &conversion,
                         const rules::CardScriptLibrary &library);

rules::ManaPool
unlessChosenSpend(const rules::Cost &cost, const rules::ManaPool &pool, const rules::ManaConversion &conversion);

rules::ManaConversion unlessConv(Server_Player *payer, const rules::CardScriptLibrary &library);

bool unlessOwed(const rules::UnlessSpec &unless,
                const QString &literalText,
                const EffectPlanContext &ctx,
                rules::Cost &cost,
                QString &text,
                bool &free,
                int times = 0,
                bool *unpayable = nullptr,
                bool *hiddenPrice = nullptr);

bool unlessPricesOwnMana(const rules::UnlessSpec &unless);

bool toughnessOf(const rules::CardScriptLibrary &library, const Server_Card *card, int &toughness);

bool hasRegenerate(const rules::CardScriptLibrary &library, const Server_Card *card);

void regenerateCard(Server_Game *game,
                    const rules::CardScriptLibrary &library,
                    Server_Player *controller,
                    Server_Card *card,
                    ResolveRecord &record,
                    GameEventStorage &ges,
                    int noticePlayerId);

void runRegenFollowUps(Server_Game *game,
                       const rules::CardScriptLibrary &library,
                       ResolveRecord &record,
                       GameEventStorage &ges);

DestructionSave destructionSave(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const Server_Player *controller,
                                const Server_Card *card,
                                bool allowRegenerate,
                                bool byEffect = true);

/// Whether a destroy leaves @p card alone: Indestructible (printed, granted or from a counter; CR 702.12b), or Unknown
/// when the server can't tell whether it has Indestructible now. A doubt about any other keyword doesn't count.
enum class DestroyKeywords
{
    Destructible,
    Indestructible,
    Unknown
};
DestroyKeywords destroyKeywordsOf(const rules::CardScriptLibrary &library, const Server_Card *card);

/// THE answer to "what happens if @p card is destroyed": kind None means it is destroyed; Survives (indestructible);
/// Regenerate, Umbra or Shield (a replacement saves it, CR 701.19, 702.89a, 122.1c); Ambiguous (two would, the
/// controller chooses, CR 616.1) or Unknown (can't tell whether it is indestructible: kept by hand). @p allowRegenerate
/// is false for a destroy that says it can't be regenerated. The leaves-the-battlefield replacements (CR 614) of a card
/// that is destroyed are the leave planner's, as for any move.
DestructionSave destroyOutcome(Server_Game *game,
                               const rules::CardScriptLibrary &library,
                               const Server_Player *controller,
                               const Server_Card *card,
                               bool allowRegenerate);

Step shieldStep(Server_Card *card, Server_Player *controller);

Step umbraStep(Server_Card *card, Server_Player *controller, Server_Card *aura, bool sacrifice = false);

QString zoneFor(const QString &destination);

Event_GameLogNotice
redirectNotice(const Server_Card *redirector, const QString &zone, const QList<ResolveSnapshotCard> &cards);

Legality playerTargetLegality(const rules::TargetSpec &spec,
                              const QString &valid,
                              const Server_Player *caster,
                              const Server_Player *player,
                              QString &reason,
                              const rules::CardScriptLibrary *library = nullptr,
                              const Server_Card *targeting = nullptr);

Legality cardTargetLegality(const rules::CardScriptLibrary &library,
                            const Server_Player *caster,
                            const rules::TargetSpec &spec,
                            const QString &valid,
                            const Server_Card *card,
                            Server_Player *&controller,
                            QString &reason,
                            const Server_Card *source = nullptr,
                            const QStringList &otherZones = {},
                            const Server_Card *targeting = nullptr,
                            std::optional<int> xValue = std::nullopt,
                            bool allowStackAbilities = false,
                            Server_Player *parentTargetController = nullptr);

bool cantBeCountered(const rules::CardScriptLibrary &library, const Server_Card *card);

Legality stackTargetLegality(const rules::CardScriptLibrary &library,
                             const Server_Player *caster,
                             const rules::TargetSpec &spec,
                             const QString &valid,
                             const Server_Card *card,
                             const Server_Card *source,
                             Server_Player *&controller,
                             QString &reason,
                             std::optional<int> xValue = std::nullopt,
                             const rules::CounterKinds *kinds = nullptr);

QList<Server_Arrow *> arrowsFrom(Server_Player *caster, const Server_Card *spell);

bool namesItselfBesideTargets(const rules::ScriptAbility &link);

bool isMultiTargetBuiltin(const QString &api);

void targetRange(const rules::ScriptAbility &link, int &min, int &max, int maxOverride = -1, int minOverride = -1);

std::optional<int> castCorruptedTargetCount(const Server_Card *spell,
                                            const rules::ScriptAbility &link,
                                            const QString &key,
                                            const QMap<QString, QString> &svars);

bool hasComputableX(const QMap<QString, QString> &svars);

bool tokenOwnerReadsTarget(const rules::ScriptAbility &link, const QMap<QString, QString> *svars);

Legality readTarget(const rules::CardScriptLibrary &library,
                    Server_Player *caster,
                    const Server_Card *spell,
                    const Server_Card *source,
                    const rules::ScriptAbility &link,
                    const Server_Arrow *arrow,
                    Target &target,
                    const QStringList &otherZones,
                    QString &reasonOut,
                    bool allowX = false,
                    std::optional<int> xValue = std::nullopt,
                    Server_Player *parentTargetController = nullptr);

bool wantsUniqueTargets(const rules::ScriptAbility &link);

bool targetedEarlier(const Target &target, const QList<Target> &earlier);

QList<Target> pickRandomTargets(QList<Target> pool, int count);

bool needsDrawnTarget(const rules::ScriptAbility &link, int min);

bool allTargetsVanished(const Server_Card *spell, qsizetype arrowCount);

bool vanishedCoversShortfall(const Server_Card *spell, int min, qsizetype arrowCount);

bool vanishedFitsLink(const VanishedTarget &target,
                      const rules::ScriptAbility &link,
                      const QStringList &otherZones,
                      bool allowX);

bool vanishedControllerFits(const VanishedTarget &target,
                            Server_Player *caster,
                            const Server_Card *spell,
                            const Server_Card *source,
                            const rules::ScriptAbility &link,
                            Server_Player *parentTargetController);

/// One target a multi-link stack object was given: a drawn arrow, or a target that left and took its arrow with it.
struct ChosenTarget
{
    qint64 order = 0;       ///< the arrow's id: targets are chosen in this order
    int arrow = -1;         ///< index into the arrows still drawn, -1 for a target that left
    int vanished = -1;      ///< index into getVanishedFacts, -1 for a drawn arrow
    quint64 links = 0;      ///< bit i: the i-th targeted link could have been given this target
    quint64 otherLinks = 0; ///< links that would take it only now, tried when none of `links` has room
};

/// How many targets one link takes.
struct LinkCount
{
    int min = 1;
    int max = 1;
};

QList<int> splitTargets(const QList<ChosenTarget> &chosen, const QList<LinkCount> &counts, bool fillMinimums);

bool placeRedrawnTargets(QList<ChosenTarget> &chosen, const QList<LinkCount> &counts);

QString arrowCountReason(const Server_Card *spell, const rules::ScriptAbility &link, int min, int max, int count);

QString controllerSetReason(const rules::ScriptAbility &link, const QList<Target> &targets);

QString readLinkTargets(const rules::CardScriptLibrary &library,
                        Server_Player *caster,
                        const Server_Card *spell,
                        const Server_Card *source,
                        const rules::ScriptAbility &link,
                        const QList<Server_Arrow *> &arrows,
                        QList<Target> &targets,
                        QStringList &dropped,
                        const QStringList &otherZones,
                        bool dropIllegal,
                        bool allowX = false,
                        std::optional<int> xValue = std::nullopt,
                        Server_Player *parentTargetController = nullptr,
                        QList<const Server_Arrow *> *keptArrows = nullptr);

void collectLegalTargets(const rules::CardScriptLibrary &library,
                         Server_Player *caster,
                         const Server_Card *spell,
                         const Server_Card *source,
                         const rules::ScriptAbility &link,
                         const QStringList &otherZones,
                         const QList<Server_Player *> &players,
                         bool allowX,
                         std::optional<int> xValue,
                         QList<Target> &out,
                         bool &unknownSeen,
                         Server_Player *parentTargetController = nullptr);

QString mustTargetRefusal(const rules::CardScriptLibrary &library,
                          Server_Player *caster,
                          const Server_Card *spell,
                          const Server_Card *source,
                          const QList<MustTargetLink> &links,
                          const QList<Target> &chosen,
                          bool allowX,
                          std::optional<int> xValue);

QString spreadRadiance(const rules::CardScriptLibrary &library,
                       Server_Player *caster,
                       const Server_Card *source,
                       const rules::ScriptAbility &link,
                       const QList<Server_Player *> &players,
                       QList<Target> &targets);

QString describeSkippedLink(const QList<rules::ScriptAbility> &chain,
                            qsizetype at,
                            const QStringList &reasons,
                            const QString &cardName);

bool pausableChain(const rules::CardFace &face,
                   const rules::ScriptAbility &first,
                   const QList<rules::ScriptAbility> &allLinks,
                   const QList<resolvesegment::LateLink> &lateLinks,
                   const QHash<int, std::pair<int, int>> &repeatPass);

resolvepause::SavedCardRef cardRefOf(const Server_Card *card);

PreCardSnap snapPreCard(Server_Game *game, const Server_Card *card);

resolvepause::SavedCardRef resolveMovedSnap(Server_Game *game,
                                            const PreCardSnap &pre,
                                            const QList<ResolveUndoStep> &newSteps,
                                            const QHash<const Server_Card *, resolvepause::SavedCardRef> &stepRemaps);

resolvepause::SavedTarget saveTargetValue(Server_Game *game, const Target &t);

void omenIntoLibrary(effectsupport::MoveVerdict &verdict);

void moveSpellOffStack(Server_Game *game,
                       const rules::CardScriptLibrary &library,
                       Server_Card *card,
                       Server_CardZone *stack,
                       Server_Player *caster,
                       Server_Player *spellOwner,
                       const QString &resolvedDungeonScript,
                       bool flashbackExile,
                       bool adventureExile,
                       bool buybackToHand,
                       bool spellToExile,
                       const rules::ZoneMoveSpec &exileCounters,
                       const effectsupport::MoveVerdict &spellVerdict,
                       ResolveRecord &record,
                       GameEventStorage &ges,
                       const QList<std::shared_ptr<PlannedEffect>> &followUps,
                       bool paradigmArm = false,
                       bool spellResolved = false);

void noteRefusedRemember(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         Server_Card *card,
                         const QString &faceName);

bool staticMaySetBasePt(const QList<Server_Player *> &players,
                        const rules::CardScriptLibrary &library,
                        const Server_Card *subject);

QString runResolveSegment(SegmentContext &seg,
                          GameEventStorage &ges,
                          ResolveRecord *recordOut,
                          QString *warningOut,
                          PromptCursor &prompts);

/// Applies an Umbra armor save (defined after moveDying, which it uses): removes every damage mark from @p card as
/// one undo step and destroys @p aura (when given, and not indestructible) through the dying path, so its leave
/// triggers fire. Returns the reason the Aura could not be moved, or an empty string.
QString umbraSave(Server_Game *game,
                  const rules::CardScriptLibrary &library,
                  const QList<Server_Player *> &players,
                  Server_Card *card,
                  Server_Card *aura,
                  bool sacrifice,
                  ResolveRecord &record,
                  GameEventStorage &ges,
                  int noticePlayerId);

/// The mana a payer chose to pay for an UnlessCost$ link (PROMPT-S6), taken from their pool when the resolve runs.
/// Undone through the resolver's own Counter steps.
class UnlessPaymentEffect : public PlannedEffect
{
public:
    UnlessPaymentEffect(Server_Player *_payer, rules::ManaPool _spend) : payer(_payer), spend(_spend)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
            const int amount = spend.at(i);
            const int id = ManaTapper::counterIdFor(payer, rules::ManaPool::letter(i));
            if (amount <= 0 || id < 0) {
                continue;
            }
            const Server_Counter *counter = payer->getCounters().value(id, nullptr);
            const int before = counter ? counter->getCount() : 0;
            payer->changeCounter(id, -amount, ges);
            const int change = (counter ? counter->getCount() : 0) - before;
            if (change != 0) {
                ResolveUndoStep step;
                step.kind = ResolveUndoStep::Counter;
                step.playerId = payer->getPlayerId();
                step.counterId = id;
                step.delta = change;
                undoSteps.append(step);
            }
        }
    }

private:
    Server_Player *payer;
    rules::ManaPool spend;
};

/// F1-4: a pick that asks nobody ("sacrifice this", "discard your hand", "discard N at random") behind an earlier
/// effect of the same resolve. Nothing is chosen, shown or removed while planning: the cards are collected when the
/// step runs, so a card an earlier step drew or fetched counts. A change of mind at run time (a replacement effect, a
/// source that is gone) skips the step with the notice guarded steps use, and changes nothing.
class UnpromptedPickEffect : public PlannedEffect
{
public:
    enum Kind
    {
        SacrificeSelf,
        DiscardHand,
        DiscardRandom,
    };

    UnpromptedPickEffect(Server_Game *_game,
                         const rules::CardScriptLibrary *_library,
                         Kind _kind,
                         QList<int> _playerIds,
                         int _amount,
                         int _sourceId,
                         int _sourceZoneChanges,
                         QString _cardName,
                         int _noticePlayerId,
                         std::shared_ptr<std::function<void(const Step &)>> runLeave)
        : game(_game), library(_library), kind(_kind), playerIds(std::move(_playerIds)), amount(_amount),
          sourceId(_sourceId), sourceZoneChanges(_sourceZoneChanges), cardName(std::move(_cardName)),
          noticePlayerId(_noticePlayerId), leaveStep(std::move(runLeave))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (kind == SacrificeSelf) {
            sacrifice(ges);
            return;
        }
        // Verdicts first: if any card can't go the ordinary way, no player's discard happens at all.
        QList<Step> discards;
        for (int id : playerIds) {
            Server_Player *p = findLivePlayer(game, id);
            Server_CardZone *hand = p ? p->getZones().value(ZoneNames::HAND) : nullptr;
            if (!hand) {
                continue;
            }
            QList<Server_Card *> chosen = hand->getCards();
            if (kind == DiscardRandom && chosen.size() > amount) {
                // Partial Fisher-Yates on the server's RNG: the first `amount` of the shuffled hand.
                randompick::partialShuffle(chosen, amount);
                chosen = chosen.mid(0, amount);
            }
            for (Server_Card *c : chosen) {
                effectsupport::AutomatedMoveOptions moveOptions;
                moveOptions.cause = effectsupport::DiscardCause::Effect;
                moveOptions.causeControllerId =
                    noticePlayerId; // the caster controls the spell or ability that discards
                const effectsupport::AutomatedMoveResult discardMove =
                    effectsupport::automatedMove(*library, livePlayers(game), c, p, p, QStringLiteral("Hand"),
                                                 QStringLiteral("Graveyard"), moveOptions);
                const effectsupport::MoveVerdict &verdict = discardMove.verdict;
                const bool madness = verdict.redirector == c && verdict.zone == QLatin1String(ZoneNames::EXILE);
                if (!discardMove.refusal.isEmpty() || verdict.blocker || (verdict.redirector && !madness)) {
                    skipped(ges, QStringLiteral("a replacement effect changes where discarded cards go"));
                    return;
                }
            }
            if (!chosen.isEmpty()) {
                Step step{stepkind::Discard, {p}, 0};
                step.discarded = chosen;
                step.causeControllerId = noticePlayerId; // the caster controls the spell or ability that discards
                discards.append(step);
            }
        }
        for (const Step &step : discards) {
            QVariantList fromIds; // the ids the cards had in hand: an earlier step's undo is checked against them
            for (const Server_Card *c : step.discarded) {
                fromIds.append(c->getId());
            }
            const int before = int(undoSteps.size());
            resolvearms::executeDiscardStep(game, step, ges, undoSteps);
            if (undoSteps.size() == before + 1 && undoSteps.last().kind == ResolveUndoStep::Discard &&
                undoSteps.last().discardedCardIds.size() == fromIds.size()) {
                undoSteps.last().data.insert(QStringLiteral("fromIds"), fromIds);
            }
        }
    }

private:
    void skipped(GameEventStorage &ges, const QString &why) const
    {
        gaplog::noteResolveGap(game, QStringLiteral("partial:step-skipped"), cardName, {},
                               kind == SacrificeSelf ? QStringLiteral("Sacrifice") : QStringLiteral("Discard"), why,
                               QStringLiteral("resolve"));
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
        notice.set_card_name(cardName.toStdString());
        notice.set_value(0);
        notice.set_reason(QStringLiteral("the %1 step was skipped: %2; do it by hand")
                              .arg(kind == SacrificeSelf ? QStringLiteral("sacrifice") : QStringLiteral("discard"), why)
                              .toStdString());
        ges.enqueueGameEvent(notice, noticePlayerId);
    }

    void sacrifice(GameEventStorage &ges)
    {
        Server_Player *controller = findLivePlayer(game, playerIds.first());
        Server_CardZone *table = controller ? controller->getZones().value(ZoneNames::TABLE) : nullptr;
        Server_Card *source = table ? table->getCard(sourceId) : nullptr;
        // Gone, or gone and back as a new object (it is a different card then, with a new zone-change count).
        if (!source || source->getZoneChanges() != sourceZoneChanges) {
            skipped(ges, QStringLiteral("the source is no longer on the battlefield"));
            return;
        }
        Server_Player *owner = nullptr;
        if (!findOwner(game, source, controller, owner).isEmpty()) {
            skipped(ges, QStringLiteral("its owner could not be found"));
            return;
        }
        effectsupport::AutomatedMoveOptions moveOptions;
        moveOptions.sacrifice = true;
        moveOptions.causeControllerId = noticePlayerId;
        const effectsupport::AutomatedMoveResult move =
            effectsupport::automatedMove(*library, livePlayers(game), source, controller, owner,
                                         QStringLiteral("Battlefield"), QStringLiteral("Graveyard"), moveOptions);
        if (!move.refusal.isEmpty() || move.verdict.blocker || move.verdict.redirector) {
            skipped(ges, QStringLiteral("a replacement effect changes where it goes"));
            return;
        }
        Step step{stepkind::LeaveBattlefield, {}, 0};
        step.sacrificed = true;
        step.cards[{controller, owner}].append(source);
        (*leaveStep)(step);
    }

    Server_Game *game;
    const rules::CardScriptLibrary *library;
    Kind kind;
    QList<int> playerIds;
    int amount;
    int sourceId;
    int sourceZoneChanges;
    QString cardName;
    int noticePlayerId;
    std::shared_ptr<std::function<void(const Step &)>> leaveStep;
};

/// F3-4: writes the cards a chain remembered together with the tokens its Token links make, which exist only once the
/// plan runs. The resolver binds the groups of tokens made so far just before it runs this step.
class RememberWithTokensEffect : public PlannedEffect
{
public:
    RememberWithTokensEffect(Server_Card *_source,
                             QList<Server_Card *> _cards,
                             QList<int> _players,
                             QList<int> _groups,
                             effecthandlers::RememberMode _mode)
        : source(_source), cards(std::move(_cards)), players(std::move(_players)), groups(std::move(_groups)),
          mode(_mode)
    {
    }

    void bind(const QHash<int, QList<Server_Card *>> *made)
    {
        tokens = made;
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        QList<Server_Card *> all = cards;
        for (int group : groups) {
            for (Server_Card *token : tokens ? tokens->value(group) : QList<Server_Card *>()) {
                if (token && token->getZone() && token->getZone()->getName() == QLatin1String(ZoneNames::TABLE) &&
                    !all.contains(token)) {
                    all.append(token);
                }
            }
        }
        effecthandlers::makeRememberEffect(source, all, players, mode)->execute(ges, undoSteps);
    }

private:
    Server_Card *source;
    QList<Server_Card *> cards;
    QList<int> players;
    QList<int> groups;
    effecthandlers::RememberMode mode;
    const QHash<int, QList<Server_Card *>> *tokens = nullptr;
};

} // namespace resolveinternal

namespace resolvearms
{

class CommitTokenEnterEffect;
class TokenBatcher;

// RESOLVER-SPLIT: the Token link's plan arm (moved out of runResolveSegment as is). The enter plans of its tokens
// wait in the TokenBatcher when the passes of one RepeatEach only make tokens.

/// What the Token arm reads and changes beyond PlanArmContext.
struct TokenArmState
{
    TokenBatcher &batcher;                             ///< the enter plans waiting for a RepeatEach's last pass
    const QSet<const Server_Card *> &leaving;          ///< permanents an earlier link of the plan sends away
    const QHash<int, std::pair<int, int>> &repeatPass; ///< link index -> (RepeatEach group, pass)
    const std::function<bool(int)> &onlyMakesTokens;   ///< whether every link of a RepeatEach group is a Token
    bool &tokenImprintPending;                         ///< an imprinting Token link was planned
};

QString planTokenArm(PlanArmContext &arm,
                     const rules::ScriptAbility &link,
                     bool countsTargetedPlayers,
                     TokenArmState &state,
                     int linkIndex,
                     ArmOutcome &outcome);

// RESOLVER-SPLIT: the enter plans of the tokens a resolve makes. The passes of one RepeatEach that only make tokens
// enter as one batch (CR 616.1: they are one event), so their enter plans wait in the TokenBatcher and commit together
// once the last pass has made its tokens. Any other Token link commits its plan at once.

class CommitTokenEnterEffect : public PlannedEffect
{
public:
    CommitTokenEnterEffect(Server_Game *_game,
                           const rules::CardScriptLibrary *_library,
                           int _createStepCount,
                           QList<EnterPlan> _plans)
        : game(_game), library(_library), createStepCount(_createStepCount), plans(std::move(_plans))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (!game || !library || createStepCount <= 0) {
            return;
        }
        QList<int> stepIndices;
        for (int i = undoSteps.size() - 1; i >= 0 && stepIndices.size() < createStepCount; --i) {
            const ResolveUndoStep &st = undoSteps.at(i);
            if (st.kind == ResolveUndoStep::CreateTokens) {
                stepIndices.prepend(i);
            } else if (st.kind != ResolveUndoStep::EotBuff) {
                break;
            }
        }
        QList<Server_Card *> createdCards;
        QList<Server_Player *> controllers;
        for (int idx : stepIndices) {
            const ResolveUndoStep &st = undoSteps.at(idx);
            Server_Player *owner = qobject_cast<Server_Player *>(game->getPlayers().value(st.playerId, nullptr));
            Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
            for (int tokenId : st.createdTokenIds) {
                if (Server_Card *token = table ? table->getCard(tokenId) : nullptr) {
                    createdCards.append(token);
                    controllers.append(owner);
                }
            }
        }
        if (createdCards.isEmpty()) {
            return;
        }
        {
            serverrules::BoardEvalScope evalScope(game, *library);
            for (Server_Card *token : createdCards) {
                if (!game->enteredCards().contains(token)) {
                    game->noteEntered(token);
                }
            }
        }
        while (plans.size() < createdCards.size() && !plans.isEmpty()) {
            plans.append(plans.last());
        }
        EnterBatch::commitPreMove(game, *library, createdCards, controllers, plans, ges, undoSteps);
    }

private:
    Server_Game *game;
    const rules::CardScriptLibrary *library;
    int createStepCount = 0;
    QList<EnterPlan> plans;
};

/// Holds the enter plans of the token passes of one RepeatEach until the last pass has made its tokens.
class TokenBatcher
{
public:
    TokenBatcher(Server_Game *_game,
                 const rules::CardScriptLibrary *_library,
                 QSet<int> *_plannedEffectCopyIds = nullptr)
        : game(_game), library(_library), plannedEffectCopyIds(_plannedEffectCopyIds)
    {
    }

    /// The RepeatEach group whose plans wait here, or -1.
    int group() const
    {
        return deferredGroup;
    }

    /// Whether plans of @p repeatGroup may join the batch (none waits, or the waiting ones are the same group's).
    bool accepts(int repeatGroup) const
    {
        return deferredGroup < 0 || deferredGroup == repeatGroup;
    }

    /// Holds @p plans (made by @p createSteps CreateTokens steps) for the group's last pass.
    void defer(int repeatGroup, const QList<EnterPlan> &plans, int createSteps)
    {
        deferredGroup = repeatGroup;
        deferredPlans.append(plans);
        deferredCreateSteps += createSteps;
    }

    /// Notes the one-shot enter-as-a-copy Effects the deferred batch uses (its passes are one event, so they do
    /// not exclude each other; later batches do once the batch is flushed).
    void noteUsedEffectCopies(const QSet<int> &ids)
    {
        deferredEffectCopyIds.unite(ids);
    }

    /// Appends the commit step for the waiting plans, if any.
    void flush(QList<Step> &steps)
    {
        if (deferredPlans.isEmpty()) {
            return;
        }
        if (plannedEffectCopyIds) {
            plannedEffectCopyIds->unite(deferredEffectCopyIds);
        }
        deferredEffectCopyIds.clear();
        commitNow(steps, std::move(deferredPlans), deferredCreateSteps);
        deferredPlans.clear();
        deferredCreateSteps = 0;
        deferredGroup = -1;
    }

    /// Appends a commit step for @p plans now.
    void commitNow(QList<Step> &steps, QList<EnterPlan> plans, int createSteps)
    {
        Step commitStep{stepkind::Handler, {}, 0};
        commitStep.effect = std::make_shared<CommitTokenEnterEffect>(game, library, createSteps, std::move(plans));
        steps.append(commitStep);
    }

private:
    Server_Game *game;
    const rules::CardScriptLibrary *library;
    QSet<int> *plannedEffectCopyIds = nullptr;
    QSet<int> deferredEffectCopyIds;
    QList<EnterPlan> deferredPlans;
    int deferredCreateSteps = 0;
    int deferredGroup = -1;
};

} // namespace resolvearms
