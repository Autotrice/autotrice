#include "server_card_effects.h"

#include "../server.h"
#include "../server_room.h"
#include "defined_resolver.h"
#include "effect_handler.h"
#include "effect_support.h"
#include "effects/bid_life_expand.h"
#include "effects/damage_counter_removal.h"
#include "effects/damage_planner.h"
#include "effects/earlier_targets.h"
#include "effects/entering_amount.h"
#include "effects/exiled_with.h"
#include "effects/guarded_effect.h"
#include "effects/late_repeat.h"
#include "effects/leave_planner.h"
#include "effects/library_ledger.h"
#include "effects/life_replace.h"
#include "effects/link_condition_gate.h"
#include "effects/link_expand.h"
#include "effects/minigame_expand.h"
#include "effects/replacement_body.h"
#include "effects/resolve_arms.h"
#include "effects/resolve_internal.h"
#include "effects/resolve_step.h"
#include "effects/secret_number_expand.h"
#include "effects/token_replace.h"
#include "effects/vote_expand.h"
#include "resolve_pause.h"
#include "server_arrow.h"
#include "server_cant_actions.h"
#include "server_cant_target.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_counter.h"
#include "server_effect_statics.h"
#include "server_enter_event.h"
#include "server_etb_counters.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_granted_abilities.h"
#include "server_keyword_statics.h"
#include "server_life_statics.h"
#include "server_lost_abilities.h"
#include "server_mana.h"
#include "server_mutators.h"
#include "server_player.h"
#include "server_response_containers.h"
#include "server_rules_support.h"
#include "server_unless_cost.h"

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

using namespace resolveinternal;

CardEffectResolver::CardEffectResolver(Server_Game *_game,
                                       Server_Player *_caster,
                                       const rules::CardScriptLibrary &_library)
    : game(_game), caster(_caster), library(_library)
{
}

/// KW-MUTATE (CR 702.140a): why @p host is not a legal target for the mutating @p spell of @p caster (a non-Human
/// creature they own, on the battlefield, that can take the merge). Empty when it is.
QString mutateTargetProblem(const rules::CardScriptLibrary &library,
                            const Server_Player *caster,
                            const Server_Card *host,
                            const Server_Card *spell,
                            bool &unknown)
{
    if (host->getOwnerPlayerId() != spell->getOwnerPlayerId()) {
        return QStringLiteral("the target is not owned by the spell's owner");
    }
    // Battlefield, phasing (CR 702.26b), the creature type and Human subtype as the board makes them (Changeling,
    // animated noncreatures, continuous changes, a merged host's top face), then Shroud / Hexproof / Protection /
    // CantTarget (CR 608.2b): all read through the same check an ordinary target goes through.
    static const QString valid = QStringLiteral("Creature.nonHuman");
    const rules::TargetSpec spec = rules::TargetSpec::parse(valid);
    Server_Player *controller = nullptr;
    QString reason;
    const Legality legality =
        cardTargetLegality(library, caster, spec, valid, host, controller, reason, nullptr, {}, spell);
    if (legality == Legality::Unknown) {
        unknown = true;
        return reason.isEmpty() ? QStringLiteral("the server can't tell whether the target is legal") : reason;
    }
    if (legality != Legality::Legal) {
        return reason.isEmpty() ? QStringLiteral("the target is not a legal non-Human creature") : reason;
    }
    const QString block = serverrules::mergeBlock(library, host, spell);
    unknown = !block.isEmpty(); // a legal target the merge can't take: resolve by hand, don't silently enter
    return block;
}

QString resolvePermanentSpellImpl(Server_Game *game,
                                  const rules::CardScriptLibrary &library,
                                  Server_Player *caster,
                                  Server_Card *card,
                                  Server_CardZone *stack,
                                  GameEventStorage &ges,
                                  ResolveRecord *recordOut,
                                  PromptCursor *cursor)
{
    // A copy of a permanent spell becomes a token permanent (CR 707.10c): the copy token on the stack goes onto the
    // battlefield like the spell it copies, keeping the name, P/T, modes and X it copied (LKI: its own snapshot, so
    // the original spell may be gone). It is already a token, so its copiable values stay on the same card object.
    const bool spellCopy = card->getDestroyOnZoneChange();
    PromptCursor noPrompts;
    PromptCursor &prompts = cursor ? *cursor : noPrompts;
    auto ask = [&](const PromptSpec &spec, QStringList &keys) {
        if (prompts.ask(spec, keys)) {
            return true;
        }
        if (!cursor && prompts.refusal.isEmpty()) {
            prompts.refusal = QStringLiteral("this spell needs a choice, which this command can't ask");
        }
        return false;
    };
    // KW-MUTATE (CR 702.140): a spell cast for its mutate cost merges with the creature it targets instead of entering.
    // A target that is gone or can't take the merge leaves it a plain creature spell that enters (702.140b).
    Server_Card *mutateHost = nullptr;
    bool mutateOver = true;
    if (card->isMutateCast() && !spellCopy && game->getAutomateCardEffects()) {
        Server_Card *candidate = nullptr;
        for (const Server_Arrow *arrow : arrowsFrom(caster, card)) {
            if (auto *target = qobject_cast<Server_Card *>(arrow->getTargetItem())) {
                candidate = target;
                break;
            }
        }
        bool unknown = false;
        const QString problem = candidate ? mutateTargetProblem(library, caster, candidate, card, unknown) : QString();
        if (candidate && unknown) {
            // Not an illegal target (CR 702.140b would enter the spell): one the server can't judge or merge.
            gaplog::noteResolveGap(game, QStringLiteral("refused:mutate-target"), card->getName(), {}, {}, problem,
                                   QStringLiteral("resolve"));
            return QStringLiteral("mutate: %1; resolve it by hand").arg(problem);
        }
        if (candidate && problem.isEmpty()) {
            PromptSpec spec =
                twoOptionPrompt(PromptSpec::Confirm, -1,
                                QStringLiteral("Put %1 on top of %2?").arg(card->getName(), candidate->getName()),
                                QStringLiteral("over"), QStringLiteral("under"), QStringLiteral("On top"),
                                QStringLiteral("Underneath"));
            QStringList keys;
            if (!ask(spec, keys)) {
                return prompts.refusal;
            }
            mutateOver = keys.value(0) != QLatin1String("under");
            mutateHost = candidate;
        }
    }
    // STATIC-OPTIONAL-COST: a permanent spell whose enters trigger reads "was the additional cost paid"
    // (CastSA>Collected) asks as it resolves, as any other spell does; the trigger reads the answer off the permanent.
    // Undo returns the card to the stack, which clears the answer again (Server_Card::moveTo).
    const int optionalCostBefore = card->getOptionalCostPaid(); // what undo puts back
    // #4646: the answer stays only if the spell resolves; a later prompt or refusal plans it again and asks again.
    bool optionalCostCommitted = false;
    struct OptionalCostGuard
    {
        QPointer<Server_Card> card;
        int before;
        const bool &committed;
        ~OptionalCostGuard()
        {
            if (card && !committed) {
                card->setOptionalCostPaid(before);
            }
        }
    } optionalCostGuard{card, optionalCostBefore, optionalCostCommitted};
    if (!spellCopy && !card->isOfferedTrigger() && !card->isOfferedAbility() && !prompts.castProbe &&
        game->getAutomateCardEffects()) {
        const serverrules::FaceChoice askFace = serverrules::chooseFace(library, card);
        if (askFace && rules::readsOptionalCostPaid(askFace.script->faces[askFace.face])) {
            PromptSpec spec = twoOptionPrompt(
                PromptSpec::PickMode, -1, QStringLiteral("Was the additional cost of %1 paid?").arg(card->getName()),
                QStringLiteral("paid"), QStringLiteral("unpaid"), QStringLiteral("Paid"), QStringLiteral("Not paid"));
            QStringList keys;
            if (!ask(spec, keys)) {
                return prompts.refusal;
            }
            card->setOptionalCostPaid(keys.first() == QLatin1String("paid") ? 1 : 0);
        }
    }
    QList<EnterPlan> plans;
    QString staleError;
    if (game->getAutomateCardEffects() && !mutateHost) {
        PreMoveEnterItem item;
        item.card = card;
        item.controller = caster;
        item.displayName = card->getName();
        item.token = false;
        item.faceDown = card->getFaceDown();
        item.honoursEnterControl = true;
        if (!EnterBatch::planPreMove(game, library, {item}, ask, plans, {}, &staleError)) {
            return staleError.isEmpty() ? prompts.refusal : staleError;
        }
        if (cursor && cursor->hasUnusedAnswers()) {
            return QStringLiteral("a buffered answer is no longer needed; resolve it by hand");
        }
    }

    ResolveRecord record;
    record.casterPlayerId = caster->getPlayerId();
    record.spellCardId = card->getId();
    // #2088: the history is published to every player, so the real name is kept with a hidden flag (CR 708.6).
    record.spellName = card->getName();
    record.spellNameHidden = card->getFaceDown();
    record.entryCardName = card->getName();
    record.entryCardProviderId = card->getProviderId();
    record.spellPlaced = true;
    record.originalStackIndex = qMax(0, int(stack->getCards().indexOf(card)));
    record.globalStackIndex = game->globalStackIndexOf(caster->getPlayerId(), card->getId());
    record.spellSnapshot = snapshotCard(card, caster->getPlayerId(), caster->getPlayerId(), ZoneNames::TABLE, 0);
    record.spellSnapshot.rules.optionalCostPaid = optionalCostBefore; // undo asks the question again
    // A spell that enters with a target it lost (bestow, mutate) gets it back on undo.
    record.spellVanishedTargets = card->getVanishedTargets();
    record.spellVanishedFacts = card->getVanishedFacts();
    snapshotArrowsOf(game, card, record.spellArrows);
    const QSet<int> blessingBefore = game->getCitysBlessingHolders();
    if (mutateHost) {
        QString mergeWhy;
        if (!effecthandlers::mergeSpellIntoHost(game, library, caster, card, mutateHost, mutateOver, ges, record.steps,
                                                &mergeWhy)) {
            return QStringLiteral("the spell could not merge with its target (%1); use Play on it").arg(mergeWhy);
        }
        optionalCostCommitted = true;
        if (recordOut) {
            *recordOut = std::move(record);
        }
        return {};
    }
    // "Enters under the control of an opponent of your choice": the planned player's battlefield gets the card, so the
    // chosen player controls its enters triggers and the permanent from the start; the owner stays the caster.
    Server_Player *taker = caster;
    for (const EnterPlan &plan : plans) {
        if (plan.enterControllerId >= 0) {
            Server_Player *chosen = findLivePlayer(game, plan.enterControllerId);
            if (!chosen) {
                // The chosen player is gone: never enter under the wrong player.
                return QStringLiteral("the chosen opponent is no longer in the game; use Play on it");
            }
            taker = chosen;
        }
    }
    // The enter was planned above (refused earlier when it could not be), so moveCard() lets this card through.
    if (taker != caster) {
        Server_CardZone *takerTable = taker->getZones().value(ZoneNames::TABLE);
        const int stackIndex = qMax(0, int(stack->getCards().indexOf(card)));
        const int globalIndex = game->globalStackIndexOf(caster->getPlayerId(), card->getId());
        CardToMove move;
        move.set_card_id(card->getId());
        {
            // The chosen player makes the move: a card enters the battlefield of the player who moves it, and that is
            // what notes its entry for the enters triggers.
            const Server_AbstractPlayer::CrossOwnerMoves cross(taker);
            // Only this one card is let through the shared check, and only because the enter was planned above.
            const Server_AbstractPlayer::EnterControlHonoured honoured(taker, card);
            // RespOk is also what a refused enter answers (the card stays), so the spell must really have left.
            if (!takerTable ||
                mutators::moveCard(taker, ges, stack, {&move}, takerTable, 0, kAutoTableRow) != Response::RespOk ||
                card->getZone() == stack) {
                return QStringLiteral("the spell could not be put onto the battlefield; use Play on it");
            }
        }
        record.steps.append(
            effecthandlers::movedPermanentSpellStep(game, caster->getPlayerId(), card, stackIndex, globalIndex));
        game->noteResolveEntered();
    } else {
        // planPreMove has decided that a card with the chosen-control line which still reaches here enters under its
        // caster (the line is lost to ability loss, CR 614.12), so the shared check must let this one card through, as
        // it does on the chosen-opponent branch.
        const Server_AbstractPlayer::EnterControlHonoured honoured(caster, card);
        if (!effecthandlers::enterPermanentSpell(game, caster, card, ges, record.steps)) {
            return QStringLiteral("the spell could not be put onto the battlefield; use Play on it");
        }
    }
    if (spellCopy) {
        // The move itself skips tokens: note it so its enters replacements run and its enters triggers are offered.
        game->noteEntered(card);
    }
    if (!plans.isEmpty()) {
        EnterBatch::commitPreMove(game, library, {card}, {taker}, plans, ges, record.steps, &record);
    }
    serverrules::checkPermanentAscend(game, library, ges);
    for (int pid : game->getCitysBlessingHolders()) {
        if (!blessingBefore.contains(pid) && !record.citysBlessingGrantedTo.contains(pid)) {
            record.citysBlessingGrantedTo.append(pid);
        }
    }
    optionalCostCommitted = true;
    if (recordOut) {
        *recordOut = std::move(record);
    }
    return {};
}

QString CardEffectResolver::resolvePermanentSpell(Server_Card *card,
                                                  Server_CardZone *stack,
                                                  GameEventStorage &ges,
                                                  ResolveRecord *recordOut,
                                                  QString *warningOut)
{
    Q_UNUSED(warningOut);
    return resolvePermanentSpellImpl(game, library, caster, card, stack, ges, recordOut, nullptr);
}

void rejudgeArrows(Server_Game *game, Server_Player *caster, Server_Card *spell)
{
    for (Server_Arrow *arrow : caster->getArrows()) {
        if (arrow->getStartCard() == spell) {
            quint64 legalLinks = 0;
            arrow->setDrawnLegality(arrowLegalityAtDraw(game, caster, spell, arrow->getTargetItem(), &legalLinks));
            arrow->setDrawnLegalLinks(legalLinks);
        }
    }
}

Server_Arrow::DrawnLegality arrowLegalityAtDraw(Server_Game *game,
                                                Server_AbstractPlayer *startPlayer,
                                                Server_Card *startCard,
                                                Server_ArrowTarget *target,
                                                quint64 *legalLinksOut)
{
    using Drawn = Server_Arrow::DrawnLegality;
    if (legalLinksOut) {
        *legalLinksOut = 0;
    }
    Server_Player *caster = dynamic_cast<Server_Player *>(startPlayer);
    const rules::CardScriptLibrary *library =
        game && game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    if (!library || !caster || !startCard || !target ||
        (startCard->isOfferedTrigger() && !startCard->isOfferedAbility()) || startCard->getFaceDown()) {
        return Drawn::Unknown;
    }
    serverrules::BoardEvalScope evalScope(game, *library);
    const FaceChoice choice = chooseFace(*library, startCard);
    if (!choice) {
        return Drawn::Unknown;
    }
    const rules::CardFace &face = choice.script->faces[choice.face];
    // Spliced cards append targeted links and a promised gift prepends GiftAbility, shifting ordinals relative to
    // the resolve chain.
    if (!startCard->getSplicedCardIds().isEmpty() ||
        (!startCard->isOfferedAbility() && rules::hasGiftKeyword(face) && startCard->getGiftPromisedTo() != -1)) {
        return Drawn::Unknown;
    }
    Server_Card *sourcePermanent = nullptr;
    // The links that take targets: the first link and its SubAbility chain. A Charm with modes chosen at cast expands
    // its chosen modes in place (in the order the resolve expands them); an unchosen Charm or GenericChoice reads as
    // unknown.
    const auto chainLegality = [&](const rules::ScriptAbility &first, quint64 &maskOut) -> Drawn {
        maskOut = 0;
        bool anyLegal = false;
        bool allIllegal = false;
        bool sawTargeted = false;
        bool unknown = false;
        int ordinal = 0;
        const auto walkChain = [&](const auto &self, const rules::ScriptAbility &start, int depth) -> void {
            if (depth >= 8) {
                unknown = true;
                return;
            }
            rules::ScriptAbility link = start;
            for (int hop = 0; hop < 8 && link.isValid() && !unknown; ++hop) {
                if (link.api == QLatin1String("Charm")) {
                    if (!startCard->getCastModesChosen() || startCard->isOfferedAbility() ||
                        startCard->isOfferedTrigger()) {
                        unknown = true;
                        return;
                    }
                    const QStringList modeNames = link.param(QStringLiteral("Choices")).split(',', Qt::SkipEmptyParts);
                    const bool repeatModes = link.param(QStringLiteral("CanRepeatModes"))
                                                 .trimmed()
                                                 .compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
                    QStringList chosen;
                    if (repeatModes) {
                        for (const QString &mode : startCard->getCastModes()) {
                            if (modeNames.contains(mode) && face.svars.contains(mode)) {
                                chosen.append(mode);
                            }
                        }
                    } else {
                        for (const QString &mode : modeNames) {
                            if (startCard->getCastModes().contains(mode.trimmed()) &&
                                face.svars.contains(mode.trimmed())) {
                                chosen.append(mode.trimmed());
                            }
                        }
                    }
                    if (chosen.isEmpty()) {
                        unknown = true;
                        return;
                    }
                    for (const QString &mode : chosen) {
                        const rules::ScriptAbility parsed = rules::ScriptAbility::parse(face.svars.value(mode));
                        if (!parsed.isValid()) {
                            unknown = true;
                            return;
                        }
                        self(self, link.kind == QLatin1String("SP") ? rules::stripModeCost(parsed) : parsed, depth + 1);
                    }
                    return;
                }
                if (link.api == QLatin1String("GenericChoice") || link.api == QLatin1String("Branch") ||
                    link.api == QLatin1String("RepeatEach") || rules::giftGateOf(link) != rules::GiftGate::None ||
                    rules::optionalPaidGateOf(link) != rules::OptionalPaidGate::None) {
                    unknown = true;
                    return;
                }
                if (link.has(QStringLiteral("ValidTgts"))) {
                    const QStringList otherZones = targetZonesOf(link);
                    Server_Arrow probe(-1, startCard, target, color(), 0, 0);
                    Target read;
                    QString reason;
                    const Legality legality = readTarget(*library, caster, startCard, sourcePermanent, link, &probe,
                                                         read, otherZones, reason, hasComputableX(face.svars));
                    allIllegal = (!sawTargeted || allIllegal) && legality == Legality::Illegal;
                    anyLegal = anyLegal || legality == Legality::Legal;
                    if (legality == Legality::Legal && ordinal < 64) {
                        maskOut |= quint64{1} << ordinal; // bit i: accepted by the i-th targeted link
                    }
                    sawTargeted = true;
                    ++ordinal;
                }
                const QString sub = link.param(QStringLiteral("SubAbility")).trimmed();
                if (sub.isEmpty() || !face.svars.contains(sub)) {
                    break;
                }
                link = rules::ScriptAbility::parse(face.svars.value(sub));
            }
        };
        walkChain(walkChain, first, 0);
        if (unknown || !sawTargeted) {
            maskOut = 0;
            return Drawn::Unknown;
        }
        return anyLegal ? Drawn::Legal : allIllegal ? Drawn::Illegal : Drawn::Unknown;
    };
    if (startCard->isOfferedAbility()) {
        rules::ScriptAbility first;
        if (!rules::AttachSpec::activatedAbility(face, startCard->getOfferedAbility(), first) ||
            first.kind != QLatin1String("AB")) {
            return Drawn::Unknown;
        }
        sourcePermanent = startCard->getOfferedTriggerSource();
        quint64 mask = 0;
        const Drawn result = chainLegality(first, mask);
        if (legalLinksOut) {
            *legalLinksOut = mask;
        }
        return result;
    }
    const auto lineLegality = [&](bool cleave, quint64 &maskOut) -> Drawn {
        maskOut = 0;
        bool multiple = false;
        const int spell = rules::spellAbilityIndexForCast(face, cleave, &multiple);
        if (multiple || (spell < 0 && cleave)) {
            return Drawn::Unknown; // several modes
        }
        rules::ScriptAbility first;
        if (spell == -1) {
            // An Aura spell targets what its `K:Enchant:<restriction>` keyword says (303.4a).
            QString restriction;
            if (face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QLatin1String("Aura"))) {
                for (const QString &keyword : face.keywords) {
                    if (keyword.startsWith(QLatin1String("Enchant:"))) {
                        restriction = keyword.section(QLatin1Char(':'), 1, 1).trimmed();
                        break;
                    }
                }
            }
            if (restriction.isEmpty() || restriction.contains(QLatin1Char(' '))) {
                return Drawn::Unknown;
            }
            first = rules::ScriptAbility::parse(QStringLiteral("SP$ Attach | ValidTgts$ %1").arg(restriction));
        } else {
            first = face.abilities[spell];
        }
        return chainLegality(first, maskOut);
    };
    if (rules::spellAbilityIndexForCast(face, true) < 0) {
        quint64 mask = 0;
        const Drawn result = lineLegality(false, mask);
        if (legalLinksOut) {
            *legalLinksOut = mask;
        }
        return result;
    }
    if (startCard->isCleaveCast()) {
        quint64 mask = 0;
        const Drawn result = lineLegality(true, mask);
        if (legalLinksOut) {
            *legalLinksOut = mask;
        }
        return result;
    }
    if (startCard->getAltCostPaid() < 0) {
        // Unpaid: the normal line is the fallback. Only a target that is legal for the normal line is stored as
        // Legal; a target legal only on the cleave line stays Unknown until the payment rejudges the arrows.
        quint64 normalMask = 0;
        const Drawn normal = lineLegality(false, normalMask);
        if (normal == Drawn::Legal) {
            if (legalLinksOut) {
                *legalLinksOut = normalMask;
            }
            return Drawn::Legal;
        }
        quint64 cleaveMask = 0;
        const Drawn cleave = lineLegality(true, cleaveMask);
        if (normal == Drawn::Illegal && cleave == Drawn::Illegal) {
            return Drawn::Illegal;
        }
        return Drawn::Unknown;
    }
    // A payment was recorded for the normal cost or another alternative cost: the normal line runs.
    quint64 mask = 0;
    const Drawn result = lineLegality(false, mask);
    if (legalLinksOut) {
        *legalLinksOut = mask;
    }
    return result;
}

void snapshotArrowsOf(Server_Game *game, const Server_Card *card, QList<ResolveArrowSnapshot> &out)
{
    if (!game || !card) {
        return;
    }
    for (Server_AbstractPlayer *player : game->getPlayers()) {
        for (const Server_Arrow *arrow : player->getArrows()) {
            if (arrow->getStartCard() != card) {
                continue;
            }
            ResolveArrowSnapshot snap;
            snap.id = arrow->getId();
            snap.startPlayerId = player->getPlayerId();
            snap.arrowColor = arrow->getColor();
            snap.phaseCreated = arrow->getPhaseCreated();
            snap.phaseDeleted = arrow->getPhaseDeleted();
            snap.drawnLegality = int(arrow->getDrawnLegality());
            snap.drawnLegalLinks = arrow->getDrawnLegalLinks();
            if (const auto *targetCard = qobject_cast<const Server_Card *>(arrow->getTargetItem())) {
                if (targetCard->getZone() && targetCard->getZone()->getPlayer()) {
                    snap.targetPlayerId = targetCard->getZone()->getPlayer()->getPlayerId();
                    snap.targetZone = targetCard->getZone()->getName();
                    snap.targetCardId = targetCard->getId();
                }
            } else if (const auto *targetPlayer = qobject_cast<const Server_Player *>(arrow->getTargetItem())) {
                snap.targetPlayerId = targetPlayer->getPlayerId();
            }
            if (snap.targetPlayerId >= 0) {
                out.append(snap);
            }
        }
    }
}

QString CardEffectResolver::resolve(Server_Card *card,
                                    Server_CardZone *stack,
                                    GameEventStorage &ges,
                                    ResolveRecord *recordOut,
                                    QString *warningOut,
                                    PromptCursor *cursor,
                                    const QString &faceName)
{
    // Q1b: the offered trigger's objects, so `TriggeredCard` / `TriggeredAttacker` / `TriggeredNewCard` /
    // `TriggeredTarget` in any selector this resolve reads name the trigger's own card. The scope is a copy of the
    // pointers: the offer may move while it resolves.
    std::optional<serverrules::TriggeredObjectsScope> triggeredObjects;
    if (card->isOfferedTrigger()) {
        const TriggerEventRecord &event = card->getOfferedEvent();
        // The target is known when the event aimed at a player or at a card: a DamageDone trigger that hit a
        // permanent carries damagedCard and leaves damagedPlayer at -1.
        // Q7a: the trigger's count value (X for `cmcEQX`-style tests) and its ChangesZoneAll batch (`TriggeredCards`).
        const QList<Server_Card *> batch = event.batchPtrs();
        std::optional<int> xValue = event.amount >= 0 ? std::optional<int>(event.amount) : std::nullopt;
        if (!xValue && !batch.isEmpty()) {
            xValue = static_cast<int>(batch.size()); // TriggerCount$Amount of a batch trigger
        }
        triggeredObjects.emplace(event.cardPtr(), event.attackerPtr(), event.newCardPtr(), event.damagedCardPtr(),
                                 event.damagedPlayer >= 0 || event.damagedCardPtr() != nullptr, batch, !batch.isEmpty(),
                                 xValue, event.produced, event.producedKnown, event.attackerZoneChanges >= 0);
    }
    // GAP-LOG: every refusal and partial resolve passes through here. Handlers note their refusal through
    // noteResolveGap; this is the one recording point that turns the notes (or the bare refusal) into gap records.
    gaplog::GapScope scope(game, card->getName(), card->isOfferedTrigger() ? QStringLiteral("T") : QStringLiteral("SP"),
                           {}, card->getZone() ? card->getZone()->getPlayer() : nullptr);
    gaplog::ResolveRefusalScope refusalScope(game);
    const int actorBefore = game->setCounterActor(caster ? caster->getPlayerId() : -1);
    const QString refusal = resolveImpl(card, stack, ges, recordOut, warningOut, cursor, faceName);
    game->setCounterActor(actorBefore);
    if (cursor && cursor->missingTargets) {
        refusalScope.setKind(gaplog::RefusalKind::WaitingForPlayer); // the player draws the arrow and resolves again
    }
    if (!refusal.isEmpty()) {
        noteRefusedRemember(game, library, card, faceName);
    }
    refusalScope.finish(refusal);
    return refusal;
}

QString CardEffectResolver::resolveImpl(Server_Card *card,
                                        Server_CardZone *stack,
                                        GameEventStorage &ges,
                                        ResolveRecord *recordOut,
                                        QString *warningOut,
                                        PromptCursor *cursor,
                                        const QString &faceName)
{
    if (warningOut) {
        warningOut->clear();
    }
    // The token leaving the stack while it resolves is not a decline (its activation stays counted).
    struct ResolvingGuard
    {
        QPointer<Server_Card> card;
        explicit ResolvingGuard(Server_Card *c) : card(c)
        {
            c->setResolving(true);
        }
        ~ResolvingGuard()
        {
            if (card) {
                card->setResolving(false);
            }
        }
    } resolvingGuard(card);
    // A resolve-time Bargain answer must not stick if planning pauses or refuses, nor be saved into spellSnapshot for
    // undo (undo must restore the pre-resolve state so resolve asks again, while keeping any cast-time answer).
    // #4646: the same holds for the optional-cost answer and for the X an unless cost's "Choose X" sets.
    const int bargainedBefore = card->getBargained();
    const int teamworkBefore = card->getTeamwork();
    const int optionalCostBefore = card->getOptionalCostPaid();
    const int xPaidBefore = card->getXPaid();
    bool bargainedCommitted = false;
    // A permanent spell resolves through resolvePermanentSpellImpl, which keeps or restores the optional-cost answer
    // itself: this guard must not undo an answer that path committed.
    bool costAnswerOwnedByPermanentPath = false;
    struct PlanStateGuard
    {
        QPointer<Server_Card> card;
        int before;
        int teamworkBefore;
        int optionalCostBefore;
        int xPaidBefore;
        bool *committed;
        bool *costAnswerElsewhere;
        ~PlanStateGuard()
        {
            if (card && !*committed) {
                card->setBargained(before);
                card->setTeamwork(teamworkBefore);
                if (!*costAnswerElsewhere) {
                    card->setOptionalCostPaid(optionalCostBefore);
                    card->setXPaid(xPaidBefore);
                }
            }
        }
    } planStateGuard{card,
                     bargainedBefore,
                     teamworkBefore,
                     optionalCostBefore,
                     xPaidBefore,
                     &bargainedCommitted,
                     &costAnswerOwnedByPermanentPath};
    std::optional<serverrules::BoardEvalScope> evalScope;
    evalScope.emplace(game, library);
    if (card->getFaceDown()) {
        return QStringLiteral("face-down spells are resolved by hand");
    }
    const QString immediateSvar =
        (card->isOfferedTrigger() && card->getOfferedTrigger() == rules::kImmediateTriggerOffer)
            ? card->getOfferedTriggerSvar().trimmed()
            : QString();
    const bool syntheticInitiativeOffer =
        immediateSvar == effecthandlers::kInitiativeUpkeepSvar ||
        immediateSvar == effecthandlers::kInitiativeStealSvar || immediateSvar == effecthandlers::kMonarchStealSvar ||
        immediateSvar == effecthandlers::kCyclingDrawSvar || immediateSvar == effecthandlers::kMonarchDrawSvar;
    // KW-MORPH: the Ward {2} offer of a face-down Disguise permanent is named "a face-down card" (the hidden name must
    // not leak), so it has no script of its own: its keyword is read from the permanent, not from a face.
    // Even if the source leaves or turns face-up before resolution, the Ward branch handles it cleanly.
    // What planning reads and builds up, shared with the link expansion (effects/link_expand.h).
    linkexpand::ExpansionState expansion{game, caster, library, card};
    const bool anonymousWardOffer = card->isOfferedTrigger() && rules::isWardOffer(card->getOfferedTrigger());
    // #2092: the event record the offer carries (null for a spell), read by trigger-source cost payability.
    expansion.offerEvent = card->isOfferedTrigger() ? &card->getOfferedEvent() : nullptr;
    const TriggerEventRecord *const &offerEvent = expansion.offerEvent;
    // #2092: a trigger cost that sacrifices or returns the trigger's own source can't be paid once the source left,
    // is a different object or changed hands; the payer has declined and the gap log says why.
    // CONT-ADDABILITY: a granted ability's line and chain are SVars of the grantor's face, not of the token's own. It
    // is read before the token's script: an Effect's ability is carried by a card with no script of its own.
    const auto recordTriggeredSourceGap = [&expansion](const rules::UnlessSpec &unless, const Server_Player *payer) {
        expansion.recordTriggeredSourceGap(unless, payer);
    };
    GrantedAbilityLine grantedLine;
    if (card->isOfferedAbility() && card->getOfferedAbility() == rules::kGrantedAbilityOffer) {
        grantedLine = grantedAbilityLineOf(library, card);
        if (!grantedLine.face || grantedLine.line.kind != QLatin1String("AB")) {
            return QStringLiteral("the ability this came from is no longer on its card; move it away");
        }
    }
    const bool grantedSource = grantedLine.face != nullptr;
    const FaceChoice choice = syntheticInitiativeOffer || anonymousWardOffer || grantedSource
                                  ? FaceChoice{}
                                  : chooseFace(library, card, faceName);
    if (!syntheticInitiativeOffer && !anonymousWardOffer && !grantedSource && !choice.script) {
        return QStringLiteral("no card script for this card");
    }
    if (!syntheticInitiativeOffer && !anonymousWardOffer && !grantedSource && !choice) {
        return QStringLiteral("split card: resolve the half you cast by hand");
    }
    rules::CardFace syntheticFace;
    if (syntheticInitiativeOffer || anonymousWardOffer) {
        syntheticFace.name = serverrules::publicIdentityOf(card).name;
    }
    const rules::CardFace &face = syntheticInitiativeOffer || anonymousWardOffer
                                      ? syntheticFace
                                      : (grantedLine.face ? *grantedLine.face : choice.script->faces[choice.face]);
    const rules::FaceSupport support = rules::checkSupport(face);

    rules::ScriptAbility firstLink;
    rules::TriggerScope &triggerScope = expansion.triggerScope;
    QStringList fullReasons;
    Server_Card *&sourcePermanent =
        expansion.sourcePermanent; // the card an offered trigger came from, if it is still around
    bool &delayedRemembers =
        expansion.delayedRemembers; // DELAY-S1: the offered trigger is a delayed one that carries cards
    QList<Server_Card *> &delayedCards = expansion.delayedCards;
    QHash<const Server_Card *, int> &delayedVoteCounts =
        expansion.delayedVoteCounts;                   // VOTE-COUNTS: votes per remembered card (cardVote)
    bool &delayedVotedAll = expansion.delayedVotedAll; // VOTE-COUNTS: a RememberVotedObjects$ vote ran (maybe 0 votes)
    // VOTE-PLAYER: votes per player id (playerVote), this plan pass
    // VOTE-PLAYER: a VotePlayer$ vote ran (maybe 0 votes)
    QList<int> delayedPlayers;          // DR2j: the players a reflexive trigger carries
    bool castRemembersPlayers = false;  // the spell's cast trigger stored its players (maybe none)
    QList<Server_Card *> delayedChosen; // DR2j: the `RememberObjects$ ChosenCard` cards a reflexive trigger carries
    std::optional<int> delayedAmount;   // RememberNumber$: the number a delayed trigger carries
    // The number a resolved Effect stamped with `SetChosenNumber$`: an Effect's own trigger reads it back as
    // `Count$ChosenNumber`.
    std::optional<int> &delayedChosenNumber = expansion.delayedChosenNumber;
    bool typeCyclingOffer = false;
    bool &conditionLapsed =
        expansion.conditionLapsed; // TRIG-RECHECK: the trigger's intervening-if is false now; it does nothing
    bool &wardOffer = expansion.wardOffer;
    bool auraSpell = false; // an Aura with only `K:Enchant:`: with no arrow its target is picked
    QString wardCost;
    QString wardName;               // the permanent with Ward, as the prompt names it
    bool wardedGone = false;        // the spell or ability Ward triggered on has left the stack: Ward does nothing
    int resolvedLimitPlayerId = -1; // ResolvedLimit$: identity of the watcher whose count this resolution adds to
    QString resolvedLimitZone;
    int resolvedLimitCardId = -1;
    int resolvedLimitKey = 0;
    if (grantedLine.face) {
        // A host that keeps cards (an Effect's emblem) hands its stored set to the chain as `Remembered`.
        const Server_Card *host = card->getOfferedTriggerSource();
        const bool remembers = host && host->isRememberedKnown();
        if (const QStringList why = rules::checkGrantedChain(face, grantedLine.line, remembers); !why.isEmpty()) {
            return QStringLiteral("not automated yet (%1)").arg(why.join(QStringLiteral(", ")));
        }
        firstLink = grantedLine.line;
        sourcePermanent = card->getOfferedTriggerSource();
    } else if (card->isOfferedAbility()) {
        const int index = card->getOfferedAbility();
        // Numbers past the `A:` lines are the Equip keywords (ATT-S3), whose attach does not depend on the rest of the
        // face.
        const bool equipKeyword = index >= face.abilities.size();
        if (support.abilitiesVetoed && !equipKeyword) {
            return QStringLiteral("this card has effects the server does not automate (%1)")
                .arg(support.vetoReasons.join(QStringLiteral(", ")));
        }
        rules::ScriptAbility offered;
        if (!rules::AttachSpec::activatedAbility(face, index, offered) || offered.kind != QLatin1String("AB")) {
            return QStringLiteral("this ability is no longer on the card; move it away");
        }
        const QString source = QStringLiteral("A:%1").arg(index);
        for (const rules::AbilitySupport &a : support.abilities) {
            if (a.source == source && !a.supported) {
                return QStringLiteral("not automated yet (%1)").arg(a.reasons.join(QStringLiteral(", ")));
            }
        }
        firstLink = offered;
        sourcePermanent = card->getOfferedTriggerSource();
        // Count$ResolvedThisTurn: count this activated ability's resolution on its source, as for triggers.
        if (sourcePermanent && sourcePermanent->getZone() && sourcePermanent->getZone()->getPlayer()) {
            resolvedLimitPlayerId = sourcePermanent->getZone()->getPlayer()->getPlayerId();
            resolvedLimitZone = sourcePermanent->getZone()->getName();
            resolvedLimitCardId = sourcePermanent->getId();
            resolvedLimitKey = rules::TriggerSpec::resolvedAbilityKey(index);
        }
    } else if (card->isOfferedTrigger() && rules::isWardOffer(card->getOfferedTrigger())) {
        // A Ward trigger (TARGET-KW): the permanent's keyword, not a line of its face. The spell that targeted it is
        // countered unless its controller pays.
        wardOffer = true;
        sourcePermanent = card->getOfferedTriggerSource();
        const Server_Card *warded = card->getOfferedEventCard();
        // The trigger exists apart from its source (CR 113.7a), so it resolves the same when the permanent has left the
        // battlefield, came back as a new object (CR 400.7) or lost Ward. The offer's own name stands for it then.
        const bool sourceThere = sourcePermanent && sourcePermanent->getZone() &&
                                 sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
        const bool sameSource =
            sourceThere && (card->getOfferedSourceZoneChanges() < 0 ||
                            card->getOfferedSourceZoneChanges() == sourcePermanent->getZoneChanges());
        wardName = sameSource ? nameOf(sourcePermanent) : nameOf(card);
        wardedGone = !warded || !warded->getZone() || warded->getZone()->getName() != QLatin1String(ZoneNames::STACK);
        if (!wardedGone) {
            if (warded->isOfferedTrigger()) {
                return QStringLiteral("an ability targeted %1; its controller pays for Ward or it is countered by hand")
                    .arg(wardName);
            }
            // The cost the permanent had when the trigger was put on the stack; an offer without one reads it now.
            wardCost = card->getOfferedTriggerSvar().trimmed();
            if (wardCost.isEmpty()) {
                if (!sameSource) {
                    return QStringLiteral("the permanent with Ward has left the battlefield; move this away");
                }
                int ordinal = card->getOfferedTrigger() - rules::kWardOfferBase;
                for (const QString &keyword : combatKeywordsOf(library, sourcePermanent)) {
                    QString cost;
                    if (rules::wardCostOf(keyword, cost) && ordinal-- == 0) {
                        wardCost = cost;
                        break;
                    }
                }
                if (wardCost.isEmpty()) {
                    return QStringLiteral("this Ward is no longer on the permanent; move it away");
                }
            }
        }
        const rules::UnlessSpec wardSpec = rules::UnlessSpec::parse(
            rules::ScriptAbility::parse(QStringLiteral("DB$ GainLife | UnlessCost$ %1").arg(wardCost)));
        // Ward {N} is paid from the mana pool; PayLife, Discard, Sac and Blight go through the ordinary Unless payment
        // links (UnlessSpec::paymentLinks). Anything else, or a cost mixing mana with those, stays by hand.
        if (!wardedGone &&
            (!wardSpec.isSupported() || (!wardSpec.manaOnly() && (wardSpec.hasMana || wardSpec.variable)))) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), wardName, QStringLiteral("K:Ward"),
                                   QStringLiteral("Ward"), QStringLiteral("Ward cost %1").arg(wardCost),
                                   QStringLiteral("resolve"));
            return QStringLiteral("Ward %1 is not a cost the server pays; the controller of %2 pays it or %2 is "
                                  "countered by hand")
                .arg(wardCost, nameOf(warded));
        }
        firstLink = rules::ScriptAbility::parse(QStringLiteral("DB$ Counter | ValidTgts$ Card | TargetType$ Spell"));
    } else if (card->isOfferedTrigger() && rules::isTypeCyclingOffer(card->getOfferedTrigger())) {
        // The search a TypeCycling card put on the stack when it was cycled (TRIG-CYCLE). It stands for the keyword,
        // not for anything else on the face, so the rest of the face is not judged.
        typeCyclingOffer = true;
        int ordinal = card->getOfferedTrigger() - rules::kTypeCyclingOfferBase;
        rules::AltCastSpec found;
        // A TypeCycling a static gave the card in hand is carried on the offer: the card has left the hand by now.
        const QString carried = card->getOfferedTriggerSvar().trimmed();
        if (!carried.isEmpty()) {
            found = rules::AltCastSpec::parse(carried);
        }
        for (const QString &keyword : face.keywords) {
            if (!carried.isEmpty()) {
                break;
            }
            const rules::AltCastSpec spec = rules::AltCastSpec::parse(keyword);
            if (spec.kind == rules::AltCastSpec::TypeCycling && ordinal-- == 0) {
                found = spec;
                break;
            }
        }
        if (found.kind != rules::AltCastSpec::TypeCycling || !found.isSupported()) {
            return QStringLiteral("this typecycling is no longer on the card; move it away");
        }
        firstLink = found.typeCyclingLink();
    } else if (card->isOfferedTrigger()) {
        if (support.abilitiesVetoed) {
            gaplog::noteResolveGaps(game, support.vetoReasons, card->getName(), QStringLiteral("veto"), {},
                                    QStringLiteral("resolve"));
            return QStringLiteral("this card has effects the server does not automate (%1)")
                .arg(support.vetoReasons.join(QStringLiteral(", ")));
        }
        const int index = card->getOfferedTrigger();
        if (index == rules::kImmediateTriggerOffer) {
            const QString execute = card->getOfferedTriggerSvar().trimmed();
            if (execute == effecthandlers::kInitiativeUpkeepSvar) {
                firstLink = rules::ScriptAbility::parse(QStringLiteral("DB$ Venture | Undercity$ True"));
            } else if (execute == effecthandlers::kInitiativeStealSvar) {
                firstLink = rules::ScriptAbility::parse(QStringLiteral("DB$ TakeInitiative"));
            } else if (execute == effecthandlers::kMonarchStealSvar) {
                firstLink = rules::ScriptAbility::parse(QStringLiteral("DB$ BecomeMonarch"));
            } else if (execute == effecthandlers::kCyclingDrawSvar || execute == effecthandlers::kMonarchDrawSvar) {
                firstLink = rules::ScriptAbility::parse(QStringLiteral("DB$ Draw | Defined$ You | NumCards$ 1"));
            } else if (execute.isEmpty() || !face.svars.contains(execute)) {
                return QStringLiteral("this trigger's effect (%1) is missing from the card").arg(execute);
            } else {
                firstLink = rules::ScriptAbility::parse(face.svars.value(execute));
                if (card->isRememberedKnown()) { // RememberObjects$: the objects the offer carries are its Remembered
                    delayedRemembers = true;
                    delayedCards = card->getRememberedCards();
                    delayedPlayers = card->getRememberedPlayers();
                    delayedChosen = card->getChosenCards();
                }
            }
            if (card->getOfferedEventCard()) {
                // T8-445: a TapsForMana bonus's rider (ManaTapper::runBonusRider) carries the tapped permanent: its
                // chain reads `TriggeredCard` and `TriggeredActivator` as the TapsForMana trigger's own would.
                triggerScope = rules::triggerScopeFor(rules::TriggerSpec::Event::TapsForMana);
            }
            // TriggerAmount$: the reflexive trigger's event carries the number its chain reads as
            // `TriggerCount$Amount`. It is not a remembering: the chain's Remembered stays whatever it carried.
            if (card->getOfferedEventAmount() >= 0) {
                triggerScope.hasTriggerAmount = true;
            }
            if (card->getOfferedEvent().returnedFromExile) { // t8-777: the returned card is the triggered card
                triggerScope.hasTriggeredCard = true;
                triggerScope.hasTriggeredNewCard = true;
            }
            // RememberSVarAmount$: the carried number is the reflex chain's remembered amount
            // (`TriggerRememberAmount`), so it alone marks the chain as remembering a number.
            if (card->getOfferedEventRememberedAmount() >= 0) {
                delayedRemembers = true;
                delayedAmount = card->getOfferedEventRememberedAmount();
            }
        } else if (index == rules::kAttackCostOffer) {
            // OPT-ATTACK-COST: exert the attacker (the cost), then run the static's Trigger$ chain ("when you do").
            rules::OptionalAttackCost cost;
            for (const rules::ScriptAbility &line : face.statics) {
                const rules::OptionalAttackCost parsed = rules::OptionalAttackCost::parse(line);
                if (parsed.isSupported() && parsed.triggerSvar == card->getOfferedTriggerSvar().trimmed()) {
                    cost = parsed;
                    break;
                }
            }
            if (!cost.isSupported() || (!cost.triggerSvar.isEmpty() && !face.svars.contains(cost.triggerSvar))) {
                return QStringLiteral("this attack cost is no longer on the card; move it away");
            }
            firstLink = cost.resolveLink();
            triggerScope = rules::triggerScopeFor(rules::TriggerSpec::Event::Attacks);
        } else if (index == rules::kGrantedTriggerOffer) {
            // ANIM-TRIG: a trigger an Animate granted to a permanent; the token is the granting card, and its SVar
            // holds the trigger line and (through Execute$) the chain. It resolves even if the grant has ended.
            // GRANTED-ABILITIES-REST: `#T<n>` is a gained printed trigger (GainsTriggerAbsOf$).
            const rules::ScriptAbility triggerLine =
                grantedTriggerLineOf(face, card->getOfferedTriggerSvar().trimmed());
            if (!triggerLine.isValid()) {
                return QStringLiteral("the trigger this came from is no longer on the card; move it away");
            }
            if (const QStringList why = rules::checkTriggerLine(face, triggerLine); !why.isEmpty()) {
                return QStringLiteral("not automated yet (%1)").arg(why.join(QStringLiteral(", ")));
            }
            const QString execute = triggerLine.param(QStringLiteral("Execute")).trimmed();
            if (execute.isEmpty() || !face.svars.contains(execute)) {
                return QStringLiteral("this trigger's effect (%1) is missing from the card").arg(execute);
            }
            firstLink = rules::ScriptAbility::parse(face.svars.value(execute));
            triggerScope = rules::triggerScopeFor(triggerLine);
        } else if (rules::isEffectTriggerOffer(index)) {
            // A trigger of a resolved Effect (FX-S3): the game's effect list says which SVar, the face holds the chain.
            const EffectStatic *entry = nullptr;
            for (const EffectStatic &candidate : game->getEffectStatics()) {
                if (candidate.id == rules::effectIdOfOffer(index)) {
                    entry = &candidate;
                }
            }
            const QString triggerSvar = entry ? entry->triggers.value(rules::effectOrdinalOfOffer(index)) : QString();
            if (triggerSvar.isEmpty() || !face.svars.contains(triggerSvar)) {
                return QStringLiteral("the effect this trigger came from has ended; move it away");
            }
            const rules::ScriptAbility triggerLine =
                entry->extraTurnDelayed
                    ? rules::extraTurnDelayedTriggerLine(face.svars.value(triggerSvar), entry->delayedExecute)
                    : rules::effectTriggerLine(face.svars.value(triggerSvar), true);
            // The number the Effect stamped with `SetChosenNumber$` is read by its trigger's chain.
            delayedChosenNumber = entry->chosenNumber;
            // DELAY-S1: a delayed trigger carries the cards it remembered; the chain reads them as Remembered.
            if (entry->delayed && entry->rememberedNumber) {
                delayedRemembers = true; // RememberNumber$: the number the setting-up resolve recorded
                delayedAmount = *entry->rememberedNumber;
            }
            // P3c: a resolved Effect's own trigger reads the cards the Effect remembers the same way.
            if (entry->remembers) {
                delayedRemembers = true;
                for (const RememberedObject &object : entry->remembered) {
                    Server_Card *live = serverrules::rememberedCard(game, object);
                    if (!live) {
                        continue;
                    }
                    // The same object only (CR 400.7): where it was remembered, or one move on from there when the
                    // trigger follows it ("when it dies, return it"; a spell that resolved).
                    const bool onTable = live->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
                    const int moves = object.zoneChanges < 0 ? 0 : live->getZoneChanges() - object.zoneChanges;
                    if (moves == 0 || (moves == 1 && ((object.zone == QLatin1String(ZoneNames::TABLE) && !onTable) ||
                                                      object.zone == QLatin1String(ZoneNames::STACK)))) {
                        delayedCards.append(live);
                    }
                }
            }
            // FX-S4-PLAYER: the players a delayed trigger or Effect carried (a countered spell's controller).
            if (entry->remembersPlayer) {
                for (int id : entry->rememberedPlayers) {
                    if (!delayedPlayers.contains(id)) {
                        delayedPlayers.append(id);
                    }
                }
            }
            if (const QStringList why = rules::checkEffectTriggerLine(
                    face, triggerLine,
                    !entry->extraTurnDelayed && rules::effectTriggerRemembers(face.svars.value(triggerSvar)),
                    entry->delayed);
                !why.isEmpty()) {
                return QStringLiteral("not automated yet (%1)").arg(why.join(QStringLiteral(", ")));
            }
            const QString execute = triggerLine.param(QStringLiteral("Execute")).trimmed();
            if (execute.isEmpty() || !face.svars.contains(execute)) {
                return QStringLiteral("this trigger's effect (%1) is missing from the card").arg(execute);
            }
            firstLink = rules::ScriptAbility::parse(face.svars.value(execute));
            triggerScope = rules::triggerScopeFor(triggerLine);
            // A delayed trigger that carries a player: the chain reads it as `Remembered` (Draw).
            triggerScope.hasRememberedPlayer = !delayedPlayers.isEmpty();
        } else if (rules::isSagaOffer(index)) {
            // A Saga's lore counter or chapter: its link comes from the K:Chapter line, not from a T: line.
            if (const QString why = rules::sagaOfferLink(face, index, &firstLink); !why.isEmpty()) {
                return why;
            }
        } else {
            if (index >= face.triggers.size()) {
                return QStringLiteral("this trigger is no longer on the card; move it away");
            }
            const QString source = QStringLiteral("T:%1").arg(index);
            for (const rules::AbilitySupport &a : support.abilities) {
                if (a.source == source && !a.supported) {
                    return QStringLiteral("not automated yet (%1)").arg(a.reasons.join(QStringLiteral(", ")));
                }
            }
            // Rule 603.4: the intervening-if gate (the one the offer tested) is tested again as the trigger resolves;
            // when it has turned false the ability does nothing. Unknown (a condition the server can't read) runs on.
            // NoResolvingCheck$ True: the gate is a condition of triggering only, so it is not tested again.
            const rules::TriggerSpec offeredSpec = rules::cachedTriggerSpec(face, face.triggers[index]);
            // ResolvingCheck$ <key> named one expression: only that intervening "if" is judged again, not the whole
            // gate (the other expressions were conditions of triggering). Without a name the whole gate is judged,
            // unless NoResolvingCheck$ True.
            const Server_Card *triggeredCard = card->getOfferedEvent().cardPtr();
            if (!triggeredCard) {
                // A SpellCast offer keeps the cast spell as its event spell, not as the event card.
                triggeredCard = card->getOfferedEventSpell();
            }
            const std::optional<DepartedEventCard> departedCard = card->getOfferedEvent().departedCard;
            const DepartedEventCard *departed = departedCard ? &*departedCard : nullptr;
            if (!offeredSpec.resolvingCheckKey.isEmpty() && offeredSpec.supported()) {
                const rules::Match gate =
                    serverrules::gateConditionHolds(game, library, offeredSpec.resolvingGate, face, caster,
                                                    card->getOfferedTriggerSource(), triggeredCard, nullptr, departed);
                if (gate == rules::Match::No) {
                    conditionLapsed = true;
                }
            } else if (offeredSpec.gate.conditional && offeredSpec.supported() && !offeredSpec.noResolvingCheck) {
                // The attack declaration's facts are kept on the offer: who was attacked (a player, planeswalker or
                // battle) and which players the declaration attacked. Judge the gate with the board as it is now.
                const TriggerEventRecord &ev = card->getOfferedEvent();
                rules::TriggerContext attacked;
                bool hasAttacked = false;
                if (offeredSpec.event == rules::TriggerSpec::Event::AttackersDeclared ||
                    offeredSpec.event == rules::TriggerSpec::Event::AttackersDeclaredOneTarget) {
                    attacked.attackedPlayersKnown = true;
                    attacked.attackedPlayerIds = ev.eventTargetPlayers;
                    hasAttacked = true;
                }
                if (offeredSpec.event == rules::TriggerSpec::Event::Attacks ||
                    offeredSpec.event == rules::TriggerSpec::Event::AttackersDeclared ||
                    offeredSpec.event == rules::TriggerSpec::Event::AttackersDeclaredOneTarget) {
                    if (ev.defendingPlayer >= 0) {
                        const bool isBattle = ev.defendingCardId >= 0 && !ev.defendingIsPlaneswalker;
                        attacked.attackedKnown = !isBattle;
                        attacked.attackedIsPlaneswalker = ev.defendingIsPlaneswalker;
                        attacked.attackedIsBattle = isBattle;
                        attacked.attackedYours = ev.defendingPlayer == caster->getPlayerId();
                        if (!isBattle && !ev.defendingIsPlaneswalker) {
                            if (!attacked.attackedPlayerIds.contains(ev.defendingPlayer)) {
                                attacked.attackedPlayerIds.append(ev.defendingPlayer);
                            }
                            const auto *defender = qobject_cast<const Server_Player *>(
                                game->getPlayers().value(ev.defendingPlayer, nullptr));
                            if (defender) {
                                bool most = true;
                                for (const Server_AbstractPlayer *abstract : game->getPlayers()) {
                                    const auto *other = qobject_cast<const Server_Player *>(abstract);
                                    if (!other || other == defender || other->getConceded()) {
                                        continue;
                                    }
                                    most = most && other->getLifeTotal() <= defender->getLifeTotal();
                                }
                                attacked.attackedHasMostLife = most;
                            }
                        }
                        hasAttacked = true;
                    }
                }
                const rules::Match gate = serverrules::phaseGateHolds(game, library, offeredSpec, face, caster,
                                                                      card->getOfferedTriggerSource(), triggeredCard,
                                                                      hasAttacked ? &attacked : nullptr, departed);
                if (gate == rules::Match::No) {
                    conditionLapsed = true;
                }
            }
            // ResolvedLimit$ N: this trigger already resolved N times this turn (offers made together), so it does
            // nothing; otherwise capture watcher identity by value so this resolution is counted safely after effects
            // run. Every trigger is counted, for Count$ResolvedThisTurn.
            if (card->getOfferedTriggerSource()) {
                Server_Card *watcher = card->getOfferedTriggerSource();
                Server_CardZone *watcherZone = watcher->getZone();
                Server_AbstractPlayer *watcherOwner = watcherZone ? watcherZone->getPlayer() : nullptr;
                const int key =
                    rules::TriggerSpec::resolvedKey(rules::TriggerSpec::resolvedCountIndex(face.triggers, index));
                if (offeredSpec.resolvedLimit > 0 &&
                    watcher->getActivationCount(key, game->getTurnEpoch()) >= offeredSpec.resolvedLimit) {
                    conditionLapsed = true;
                } else if (watcherZone && watcherOwner) {
                    resolvedLimitPlayerId = watcherOwner->getPlayerId();
                    resolvedLimitZone = watcherZone->getName();
                    resolvedLimitCardId = watcher->getId();
                    resolvedLimitKey = key;
                }
            }
            const QString execute = face.triggers[index].param(QStringLiteral("Execute")).trimmed();
            if (execute.isEmpty() || !face.svars.contains(execute)) {
                return QStringLiteral("this trigger's effect (%1) is missing from the card").arg(execute);
            }
            firstLink = rules::ScriptAbility::parse(face.svars.value(execute));
            triggerScope = rules::triggerScopeFor(face.triggers[index]);
        }
        sourcePermanent = card->getOfferedTriggerSource();
        // T8-653: an Effect's trigger offer (a DelayedTrigger) carries no source card; the effect's own source is the
        // permanent its `Defined$ Self` / `CorrectedSelf` names (Fickle Efreet's EndCombat GainControl).
        if (!sourcePermanent && rules::isEffectTriggerOffer(index)) {
            for (const EffectStatic &candidate : game->getEffectStatics()) {
                if (candidate.id == rules::effectIdOfOffer(index)) {
                    sourcePermanent = serverrules::effectSourceCard(game, candidate);
                    if (candidate.delayed && sourcePermanent && candidate.sourceZoneChanges >= 0 &&
                        sourcePermanent->getZoneChanges() != candidate.sourceZoneChanges) {
                        sourcePermanent = nullptr; // it changed zones: a new object (CR 400.7)
                    }
                    break;
                }
            }
        }
        // A spell's own cast trigger is offered with no source card (the spell is judged as a cardless watcher).
        // Its Bookkeeping link keeps players on that spell.
        if (!sourcePermanent && firstLink.api == QLatin1String("Bookkeeping")) {
            const int offered = card->getOfferedTrigger();
            if (offered >= 0 && offered < face.triggers.size() &&
                rules::cachedTriggerSpec(face, face.triggers[offered]).event == rules::TriggerSpec::Event::SpellCast &&
                face.triggers[offered].param(QStringLiteral("ValidCard")).trimmed() == QLatin1String("Card.Self")) {
                sourcePermanent = card->getOfferedEventSpell();
            }
        }
        // CR 400.7 / 608.2b: the source is the same object only when the offer's recorded zone-change count still
        // matches. A source that left, or left and came back as a new object, is not the permanent this ability came
        // from: ctx.sourcePermanent stays null and handlers read its last known information or skip what needs it.
        // A Ward offer keeps its own handling (#4346).
        if (!wardOffer && effectsupport::offeredSourceState(card) == effectsupport::ObjectState::Gone) {
            sourcePermanent = nullptr;
        }
    } else {
        // A spell's `Static$ True` cast trigger kept players on the card (a move clears them): the spell's own
        // links read them as `Remembered` / `RememberedPlayerCtrl`.
        if (card->isRememberedKnown()) {
            delayedPlayers = card->getRememberedPlayers();
            castRemembersPlayers = true;
        }
        bool multipleSpells = false;
        const bool cleaveCast = card->isCleaveCast() && rules::spellAbilityIndexForCast(face, true) >= 0;
        const int spell = rules::spellAbilityIndexForCast(face, cleaveCast, &multipleSpells);
        if (multipleSpells) {
            return QStringLiteral("this spell has several modes; resolve it by hand");
        }
        if (cursor && cursor->castProbe && (spell == -1 || face.abilities[spell].api != QLatin1String("Charm"))) {
            return QString(); // MODES-AT-CAST: nothing to ask; a probe never resolves anything
        }
        // KW-BESTOW (CR 702.103e): a bestowed spell whose target is illegal on resolution isn't countered; it resolves
        // as a creature spell instead.
        if (spell == -1 && card->isBestowed() && !card->isOfferedTrigger()) {
            const QList<Server_Arrow *> arrows = arrowsFrom(caster, card);
            bool lostTarget = allTargetsVanished(card, arrows.size());
            auto *host = arrows.size() == 1 ? dynamic_cast<Server_Card *>(arrows.first()->getTargetItem()) : nullptr;
            // Like any spell, one aimed at something that never was legal is refused, not resolved.
            if (host && arrows.first()->getDrawnLegality() == Server_Arrow::DrawnLegality::Legal) {
                EffectPlanContext ctx;
                ctx.game = game;
                ctx.caster = caster;
                ctx.library = &library;
                ctx.spell = card;
                bool unsure = false;
                lostTarget =
                    arrowLegalityAtDraw(game, caster, card, host) == Server_Arrow::DrawnLegality::Illegal ||
                    (!effecthandlers::enteringCantAttachRefusal(ctx, card, &face, caster, host, &unsure).isEmpty() &&
                     !unsure);
            }
            if (lostTarget) {
                card->setBestowed(false);
                serverrules::invalidateActiveEvalCache(game);
                costAnswerOwnedByPermanentPath = true;
                const QString refusal =
                    resolvePermanentSpellImpl(game, library, caster, card, stack, ges, recordOut, cursor);
                if (!refusal.isEmpty()) {
                    card->setBestowed(true);
                    serverrules::invalidateActiveEvalCache(game);
                } else if (recordOut) {
                    recordOut->spellBestowed = true;
                }
                return refusal;
            }
        }
        const bool auraLostTarget =
            spell == -1 && face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QLatin1String("Aura")) &&
            !card->isOfferedTrigger() && allTargetsVanished(card, arrowsFrom(caster, card).size());
        // W10-AURA-ATTACH: an Aura with only `K:Enchant:` and a target resolves as `SP$ Attach` (303.4a): it attaches,
        // or fizzles to the graveyard when its target is gone or can't be enchanted (608.3b). With no arrow the caster
        // picks the target; a restriction the server can't read stays by hand.
        rules::ScriptAbility auraLink;
        const bool auraAttach =
            spell == -1 && effecthandlers::auraSpellLink(face, auraLink) &&
            (auraLostTarget || !arrowsFrom(caster, card).isEmpty() ||
             rules::TargetSpec::parse(auraLink.param(QStringLiteral("ValidTgts")), false).isSupported());
        auraSpell = auraAttach;
        if (auraAttach) {
            firstLink = auraLink;
        } else if (auraLostTarget) {
            // 608.3b: an Aura spell whose target is gone is not put onto the battlefield; it fizzles to the graveyard.
            // A stand-in targeted link sends it down the fizzle path below (no arrow is left, so it reads as lost).
            firstLink = rules::ScriptAbility::parse(QStringLiteral("SP$ Destroy | ValidTgts$ Card"));
        } else if (spell == -1 && serverrules::isPermanentFace(face)) {
            // A permanent spell has no effect to run: Resolve puts it onto the battlefield, as Play does.
            costAnswerOwnedByPermanentPath = true;
            return resolvePermanentSpellImpl(game, library, caster, card, stack, ges, recordOut, cursor);
        }
        if (spell == -1 && !auraLostTarget && !auraAttach) {
            if (support.vetoed) {
                gaplog::noteResolveGaps(game, support.vetoReasons, card->getName(), QStringLiteral("veto"), {},
                                        QStringLiteral("resolve"));
                return QStringLiteral("this card has effects the server does not automate (%1)")
                    .arg(support.vetoReasons.join(QStringLiteral(", ")));
            }
            return QStringLiteral("not a spell with an effect to resolve");
        }
        if (!auraLostTarget && !auraAttach) {
            const QString source = QStringLiteral("A:%1").arg(spell);
            for (const rules::AbilitySupport &a : support.abilities) {
                if (a.source == source) {
                    fullReasons = a.reasons;
                    gaplog::noteResolveGaps(game, a.reasons, card->getName(), QStringLiteral("SP"), a.api,
                                            QStringLiteral("resolve"));
                    break;
                }
            }
            firstLink = face.abilities[spell];
            // KW-OVERLOAD (CR 702.96): cast for its overload cost, the spell does its "each" text instead; it has no
            // targets, so it can't fizzle for lack of them.
            if (card->isOverloaded() && face.svars.contains(rules::kOverloadSpellSVar)) {
                firstLink = rules::ScriptAbility::parse(face.svars.value(rules::kOverloadSpellSVar));
            }
        }
    }

    // Plan every step before changing anything. Links that are not automated yet are skipped and
    // reported as a partial-resolve warning as long as at least one non-Cleanup link can run.
    expansion.players = livePlayers(game);
    const QList<Server_Player *> &players = expansion.players;
    expansion.spellAscends = !card->isOfferedTrigger() && face.keywords.contains(QStringLiteral("Ascend")) &&
                             !game->hasCitysBlessing(caster->getPlayerId()) &&
                             serverrules::countControlledPermanents(caster) >= 10;
    const bool &spellAscends = expansion.spellAscends;
    // The player the permanent chose as it entered (an "as it enters, choose a player" line) is the chosen player of
    // its own abilities; a ChoosePlayer link of the chain replaces it.
    // An ability reads the choice as it was when it went on the stack (CR 113.7a); a conceded chosen player is still
    // a choice that was made, so the link resolves as a no-op (CR 800.4a).
    Server_Player *&chosenPlayer = expansion.chosenPlayer;
    const int chosenPlayerIdAtStack = card->isOfferedTrigger() || card->isOfferedAbility()
                                          ? card->getOfferedChosenPlayerId()
                                          : card->getChosenPlayerId();
    if (chosenPlayerIdAtStack >= 0) {
        chosenPlayer = findLivePlayer(game, chosenPlayerIdAtStack);
    }
    // The players a ChoosePlayer link with RememberChosen$ picked while the chain expands; a later Choices$
    // `Player.!IsRemembered` reads them, and the segment starts with them in its remembered-player set.
    RememberedCards &expansionRemembered = expansion.expansionRemembered;
    Server_Player *&targetedController = expansion.targetedController;
    // DIG-TARGETED-OWNER: the owner of the latest link's single targeted card
    // PLAYER-SUBJECTS S1: definedresolver::resolvePlayers does the reading; this shim hands it the planning state. A
    // form it refuses acts on nobody and is reported once planning reaches the next link (definedRefusal).
    QString &definedRefusal = expansion.definedRefusal;

    const auto definedPlayers = [&expansion](const QString &defined) { return expansion.definedPlayers(defined); };
    triggerScope.hasSpawner = card->hasSpawnerEvent();
    triggerScope.keepsDirection =
        card->isOfferedTrigger() && rules::offeredTriggerKeepsDirection(face, card->getOfferedTrigger());
    triggerScope.hasGift = !card->isOfferedAbility() && !card->isOfferedTrigger() && rules::hasGiftKeyword(face);
    QStringList &skippedWarnings = expansion.skippedWarnings;
    if (support.vetoed && !typeCyclingOffer && !wardOffer && !card->isOfferedAbility() && !card->isOfferedTrigger()) {
        skippedWarnings.append(support.vetoReasons);
        gaplog::noteResolveGaps(game, support.vetoReasons, card->getName(), QStringLiteral("veto"), {},
                                QStringLiteral("resolve"));
    }

    // Expand the ability into the links that will run, asking the caster every choice on the way:
    // optional links (yes/no), Charm modes (their SVar chains are spliced in) and ChoosePlayer.
    // Answers come from the cursor; a missing one stops here, before anything has changed.
    // Once an unsupported link is reached, stop expanding prompts and record the remaining tail as-is.
    PromptCursor noPrompts;
    PromptCursor &prompts = cursor ? *cursor : noPrompts;
    expansion.prompts = &prompts;
    expansion.ges = &ges;
    expansion.canAsk = cursor != nullptr;
    expansion.face = &face;
    QList<rules::ScriptAbility> &chain = expansion.chain;
    // S3a2: `UnlessResolveSubs$` on a link whose payer answers after the targets are read (UnlessPayer$
    // TargetedController): the chain indexes {link, first sub, sub count} of its SubAbility$ links, which the answer
    // then keeps or drops.
    QList<std::tuple<int, int, int>> &unlessSubRanges = expansion.unlessSubRanges;
    bool &halted = expansion.halted;
    bool &retireOfferedEffect =
        expansion.retireOfferedEffect; // P3b: the Effect's static chain exiles the Effect itself
    expansion.playerWasChosen = chosenPlayerIdAtStack >= 0;
    bool &playerWasChosen = expansion.playerWasChosen;   // the permanent's own entering choice counts
    bool &playerPickedHere = expansion.playerPickedHere; // a ChoosePlayer link of this chain picked one
    bool &choiceResolvedToNoOp = expansion.choiceResolvedToNoOp;
    // A Remember producer behind an Optional$ "may" (see the optional prompt below): the memory after it is known
    // even when the player declines.
    bool &optionalRememberCards = expansion.optionalRememberCards;
    bool &optionalRememberAmount = expansion.optionalRememberAmount;
    bool &unlessRememberDamaged =
        expansion.unlessRememberDamaged; // a paid UnlessCost$ skipped a RememberDamaged$ link: it damaged nobody
    expansion.expandedSvars = face.svars;
    QMap<QString, QString> &expandedSvars = expansion.expandedSvars;
    // EXCESS-DAMAGE: SVars an earlier link of this chain stores (ExcessSVar$), which the links after it read. The value
    // is a placeholder here, as on the support side: only its presence matters while the chain is expanded.
    // SPLICE: the SVars of the cards spliced onto this spell, read for their own links (a name the host or another
    // spliced card also uses is prefixed for it, see rules::spliceChain).
    QMap<QString, QString> &splicedSvars = expansion.splicedSvars;
    // SPLICE: the face whose SVars the link being expanded reads: the host's, or a spliced card's view while its own
    // chain is expanded.
    expansion.expandFace = &face;
    const rules::CardFace *&expandFace = expansion.expandFace;
    bool &charmModeChosen =
        expansion.charmModeChosen; // a Charm answer spliced its mode chain in (its targets can't have had arrows yet)
    // F1-5: a Branch whose condition an earlier link may change is planned in both arms and measured once, when the
    // first of its steps is reached. Each chain link of an arm is tagged with its gate and arm.
    QHash<int, resolvesegment::BranchTag> &branchTags =
        expansion.branchTags; // chain index -> the Branch gate it belongs to
    QHash<int, std::pair<int, int>> &repeatPass =
        expansion.repeatPass; // chain index -> its RepeatEach and the pass: all passes are one part
    QHash<int, QList<Server_Card *>> &repeatPassCards =
        expansion.repeatPassCards; // RepeatEach group -> its pass subjects, in pass order
    QSet<int> &repeatPassImprinted =
        expansion.repeatPassImprinted; // RepeatEach groups whose subject is the imprinted one
    QHash<int, rules::ScriptAbility> &repeatLoopGates =
        expansion.repeatLoopGates;                          // RepeatEach groups whose own gate waits for the loop
    QSet<int> &repeatPassClear = expansion.repeatPassClear; // RepeatEach groups that clear the remembered set
    QHash<int, QList<Server_Player *>> &repeatPassPlayers =
        expansion.repeatPassPlayers; // RepeatEach group -> its pass players, in pass order
    int &repeatGroups = expansion.repeatGroups;
    QList<std::shared_ptr<guardedeffect::BranchGate>> &branchGates = expansion.branchGates;
    QList<std::pair<Server_Player *, rules::ManaPool>> &unlessPayments =
        expansion.unlessPayments; // UnlessCost$ payments, in plan order
    QMap<int, rules::ManaPool> &unlessPoolLeft =
        expansion.unlessPoolLeft; // payer id -> pool after the payments planned so far
    int &unlessQuestions =
        expansion.unlessQuestions; // #2351: unless questions reached so far, in plan order (names their re-ask answers)
    const auto takeUnlessMana = [&expansion](const PromptSpec &spec, const rules::Cost &owedCost,
                                             const QString &costText, Server_Player *payer, int question,
                                             bool mayAskAgain, QStringList &keys, bool &paid) {
        return expansion.takeUnlessMana(spec, owedCost, costText, payer, question, mayAskAgain, keys, paid);
    };
    const auto ask = [&expansion](const PromptSpec &spec, QStringList &keys) { return expansion.ask(spec, keys); };
    // A Read ahead Saga's entry offer: the caster picks the chapter to start on, and that many lore counters go on.
    int readAheadChapter = 0; // 1-based, 0 when this is not a read ahead offer
    if (card->isOfferedTrigger() && card->getOfferedTrigger() == rules::kReadAheadOffer) {
        const rules::SagaSpec saga = rules::SagaSpec::parse(face);
        PromptSpec spec;
        spec.kind = PromptSpec::PickMode;
        spec.text = QStringLiteral("Read ahead: choose a chapter to start on");
        for (int chapter = 0; chapter < saga.chapterCount; ++chapter) {
            spec.options.append(
                {QStringLiteral("c%1").arg(chapter + 1),
                 rules::chapterText(face, saga, chapter, nameOf(sourcePermanent ? sourcePermanent : card))});
        }
        QStringList keys;
        if (spec.options.isEmpty() || !sourcePermanent) {
            return QStringLiteral("this Saga is no longer on the battlefield; move it away");
        }
        if (!ask(spec, keys)) {
            return prompts.refusal;
        }
        readAheadChapter = keys.first().mid(1).toInt();
        firstLink = rules::ScriptAbility::parse(
            QStringLiteral("DB$ PutCounter | Defined$ Self | CounterType$ LORE | CounterNum$ %1")
                .arg(readAheadChapter));
    }
    // G9a: a trigger's or chapter's own `Cost$` is "you may pay it; if you do, the whole chain": charged through the
    // Unless prompt and payment. An activated ability offer was charged when it was activated, so it is left alone.
    if (card->isOfferedTrigger() && !card->isOfferedAbility() && !grantedLine.face && !wardOffer) {
        firstLink = rules::UnlessSpec::fromTriggerCost(firstLink);
    }
    Server_Card *wardedSpell = wardOffer && !wardedGone ? card->getOfferedEventCard() : nullptr;
    if (wardOffer) {
        Server_Player *payer = findLivePlayer(game, card->getOfferedEventPlayer());
        if (!payer || !wardedSpell || cantBeCountered(library, wardedSpell)) {
            // The payer or the spell is gone, or the spell can't be countered: Ward has nothing to do.
            choiceResolvedToNoOp = true;
        } else {
            const rules::UnlessSpec wardSpec = rules::UnlessSpec::parse(
                rules::ScriptAbility::parse(QStringLiteral("DB$ GainLife | UnlessCost$ %1").arg(wardCost)));
            QStringList keys;
            const QString costWords = wardSpec.manaOnly() ? wardCost : wardSpec.partText();
            PromptSpec spec = twoOptionPrompt(PromptSpec::UnlessPay, payer->getPlayerId(),
                                              QStringLiteral("Pay %1, or %2 is countered (Ward of %3)?")
                                                  .arg(costWords, nameOf(wardedSpell), wardName),
                                              QStringLiteral("pay"), QStringLiteral("decline"),
                                              QStringLiteral("Pay %1").arg(costWords), QStringLiteral("Don't pay"));
            // The payer is the spell's controller: "you" in the cost is them, so their own cards are counted.
            if (!wardSpec.manaOnly() &&
                !unlessPartPayable(wardSpec, library, payer, payer, sourcePermanent, offerEvent)) {
                keys = QStringList{QStringLiteral("decline")}; // rule 118.3: they can't pay, so nothing is asked
            } else if (!ask(spec, keys)) {
                return prompts.refusal;
            }
            if (keys.first() == QLatin1String("pay")) {
                if (wardSpec.manaOnly()) {
                    rules::ManaPool pool = CostPayer::poolOf(payer);
                    const rules::ManaPool spend = unlessPayment(wardSpec.cost, pool, unlessConv(payer, library));
                    if (!spend.isEmpty()) {
                        unlessPayments.append({payer, spend});
                    }
                } else {
                    // The payer's own picks and moves, as links in this resolve, so one undo reverses them with the
                    // outcome. Paying means the spell is not countered, so no Counter link follows.
                    for (const rules::ScriptAbility &payment : wardSpec.paymentLinks(payer->getPlayerId())) {
                        chain.append(payment);
                    }
                }
                choiceResolvedToNoOp = true; // paid: the spell is not countered
            }
        }
    }
    if (!(wardOffer && choiceResolvedToNoOp)) {
        // STATIC-OPTIONAL-COST: the payer paid an optional additional cost by hand, so the server asks whether it was
        // as the spell resolves; the links read the answer (rules::optionalPaidGateOf, Count$OptionalGenericCostPaid).
        if (!card->isOfferedAbility() && !card->isOfferedTrigger() && !prompts.castProbe &&
            rules::readsOptionalCostPaid(face)) {
            PromptSpec spec = twoOptionPrompt(
                PromptSpec::PickMode, -1, QStringLiteral("Was the additional cost of %1 paid?").arg(nameOf(card)),
                QStringLiteral("paid"), QStringLiteral("unpaid"), QStringLiteral("Paid"), QStringLiteral("Not paid"));
            QStringList keys;
            if (!ask(spec, keys)) {
                return prompts.refusal;
            }
            card->setOptionalCostPaid(keys.first() == QLatin1String("paid") ? 1 : 0);
        }
        // KW-BARGAIN / KW-TEAMWORK: when the server didn't take the additional cost itself (it was paid by hand, or
        // not at all), it asks whether it was paid as the spell resolves; the links read the answer (Condition$
        // Bargain, Count$Bargained, Count$Teamwork).
        const bool askBargain = card->getBargained() < 0 && rules::readsBargainedState(face);
        const bool askTeamwork = !rules::teamworkPaid(face.keywords, card->getTeamwork()).has_value();
        if (!card->isOfferedAbility() && !card->isOfferedTrigger() && !prompts.castProbe &&
            (askBargain || askTeamwork)) {
            PromptSpec spec = twoOptionPrompt(
                PromptSpec::PickMode, -1,
                QStringLiteral("Was the %1 cost of %2 paid?")
                    .arg(askBargain ? QStringLiteral("bargain") : QStringLiteral("teamwork"), nameOf(card)),
                QStringLiteral("paid"), QStringLiteral("unpaid"), QStringLiteral("Paid"), QStringLiteral("Not paid"));
            QStringList keys;
            if (!ask(spec, keys)) {
                return prompts.refusal;
            }
            const int paid = keys.first() == QLatin1String("paid") ? 1 : 0;
            if (askBargain) {
                card->setBargained(paid);
            } else {
                card->setTeamwork(paid);
            }
        }
        // GIFT: the promise CostPayer recorded as the spell was cast. The gift happens first, to the promised opponent,
        // and the spell's own links read the answer through their gift gates (rules::giftGateOf).
        if (!card->isOfferedAbility() && !card->isOfferedTrigger() && rules::hasGiftKeyword(face)) {
            if (card->getGiftPromisedTo() == -2) {
                return QStringLiteral("whether the gift was promised isn't known (gift:unknown); resolve it by hand");
            }
            if (card->getGiftPromisedTo() >= 0) {
                if (!findLivePlayer(game, card->getGiftPromisedTo())) {
                    return QStringLiteral("the player the gift was promised to has left; resolve it by hand");
                }
                linkexpand::expandLink(
                    expansion, rules::ScriptAbility::parse(expandFace->svars.value(QStringLiteral("GiftAbility"))), 0);
                // Mode$ GiveGift: the gift promised at cast time is given to the promised opponent now. A cast probe
                // only builds the chain, so it gives nothing. #4646: noted when the plan commits, so a pause or
                // refusal later in planning gives no gift.
                if (game && !prompts.castProbe) {
                    expansion.deferredNotes.append([g = game, giverId = caster->getPlayerId()](GameEventStorage &) {
                        g->notePlayerEvent(rules::TriggerSpec::Event::GiveGift, giverId);
                    });
                }
            }
        }
        linkexpand::expandLink(expansion, firstLink, 0);
    }
    // SPLICE (CR 702.46c): a card spliced onto this spell adds its effect to it, even when the card has left the
    // hand since (CR 702.47); each spell ability of theirs is expanded as a link of this spell's chain, reading their
    // SVars. A card's SVar names that the host or another spliced card also uses are prefixed for it
    // (rules::spliceChain), so no card's DBDraw (or X) overwrites another's.
    if (!prompts.castProbe && !card->getSplicedCardIds().isEmpty()) {
        int splicedIndex = 0;
        for (int index = 0; index < card->getSplicedCardIds().size(); ++index) {
            if (halted) {
                break;
            }
            const serverrules::FaceChoice splicedChoice = serverrules::splicedFaceOf(library, card, index);
            if (!splicedChoice) {
                continue;
            }
            const rules::CardFace &splicedFace = splicedChoice.script->faces[splicedChoice.face];
            const rules::SplicedChain splicedChain =
                rules::spliceChain(face, splicedFace, QStringLiteral("Spliced%1_").arg(splicedIndex++), splicedSvars);
            for (auto it = splicedChain.added.cbegin(); it != splicedChain.added.cend(); ++it) {
                splicedSvars.insert(it.key(), it.value());
                if (!expandedSvars.contains(it.key())) {
                    expandedSvars.insert(it.key(), it.value()); // the runtime readers
                }
            }
            const rules::CardFace *const savedFace = expandFace;
            expandFace = &splicedChain.face;
            for (const rules::ScriptAbility &splicedAbility : splicedChain.links) {
                linkexpand::expandLink(expansion, splicedAbility, 0);
            }
            expandFace = savedFace;
        }
    }
    if (halted) {
        return prompts.refusal; // empty when cursor->needed holds the question to ask
    }
    if (prompts.castProbe) {
        return QString(); // MODES-AT-CAST: only the questions were wanted; nothing has changed
    }

    // Partition chain into a supported prefix to run and a manual tail to finish by hand.
    // Once an unsupported link is encountered, stop running links so hidden-zone ordering,
    // Remembered/ParentTarget dependencies, and target legality cannot desync.
    QList<rules::ScriptAbility> supportedLinks;
    QList<rules::ScriptAbility> linkGates;         // CONDITION-GATE: each supported link as written, with its gate
    QList<resolvesegment::LateLink> supportedLate; // review-G6-L3: the supported links the plan expands late
    QList<int> targetedIdx;                        // indexes into supportedLinks of the links with ValidTgts$
    // Kept for TargetDamageSource planning; always false under prefix-stop.
    QList<bool> skippedTargetedBefore;
    bool stoppedAtUnsupported = false;
    bool skippedHasTarget = false;
    QStringList skippedClears; // `ClearNotedCardsFor$` names in the part left to the players
    const QString spellDisplayName = nameOf(card);
    // EXCESS-DAMAGE: an earlier link stores excess damage in an SVar (ExcessSVar$), which later links read. The
    // partition judges each link with the SVars the links before it produce, as the support side does.
    QMap<QString, QString> chainSvars = face.svars;
    for (auto it = splicedSvars.cbegin(); it != splicedSvars.cend(); ++it) {
        if (!chainSvars.contains(it.key())) {
            chainSvars.insert(it.key(), it.value());
        }
    }
    for (qsizetype at = 0; at < chain.size(); ++at) {
        const rules::ScriptAbility &link = chain.at(at);
        rules::ScriptAbility judged = link;
        if (link.has(QStringLiteral("__RepeatPass"))) {
            // #2900: the marker's own targets were moved to the TargetOnly link ahead of the first pass. It is judged
            // with them, or a pass that reads Targeted looks as if it had no target and the loop ends after one pass.
            const rules::ScriptAbility lead = chain.value(at - link.param(QStringLiteral("__RepeatLinks")).toInt());
            if (lead.api == QLatin1String("TargetOnly") && lead.has(QStringLiteral("ValidTgts"))) {
                judged.params.append({QStringLiteral("ValidTgts"), lead.param(QStringLiteral("ValidTgts"))});
            }
        }
        const resolvesegment::LateLink *late = resolvesegment::lateLinkAt(expansion.lateLinks, int(at));
        if (late && (late->why == resolvesegment::LateLink::Why::VoteAfterQuestion ||
                     late->why == resolvesegment::LateLink::Why::ClashAfterHandMove)) {
            judged = rules::ScriptAbility::parse(QStringLiteral("DB$ Nothing")); // judged when it is expanded
        }
        const rules::LateUnless judgedLate = !resolvesegment::isLateUnless(late) ? rules::LateUnless::No
                                             : late->why == resolvesegment::LateLink::Why::UnlessPerPass
                                                 ? rules::LateUnless::LateStore
                                                 : rules::LateUnless::Late;
        const QStringList linkReasons = rules::checkAbilityLink(judged, playerWasChosen, &chainSvars, triggerScope,
                                                                !targetedIdx.isEmpty(), judgedLate);
        if (stoppedAtUnsupported) {
            if (link.api == QLatin1String("Bookkeeping") && link.has(QStringLiteral("ClearNotedCardsFor")) &&
                linkReasons.isEmpty()) {
                skippedClears.append(link.param(QStringLiteral("ClearNotedCardsFor")));
            }
            skippedHasTarget = skippedHasTarget || link.has(QStringLiteral("ValidTgts"));
            if (link.api != QLatin1String("Cleanup") && link.api != QLatin1String("DamageResolve") &&
                link.api != QLatin1String("Nothing")) {
                skippedWarnings.append(describeSkippedLink(chain, at, linkReasons, spellDisplayName));
                if (!linkReasons.isEmpty()) {
                    gaplog::noteResolveGaps(game, linkReasons, card->getName(), QStringLiteral("SP"), link.api,
                                            QStringLiteral("resolve"));
                }
            }
            continue;
        }
        if (!linkReasons.isEmpty()) {
            stoppedAtUnsupported = true;
            skippedHasTarget = skippedHasTarget || link.has(QStringLiteral("ValidTgts"));
            skippedWarnings.append(describeSkippedLink(chain, at, linkReasons, spellDisplayName));
            gaplog::noteResolveGaps(game, linkReasons, card->getName(), QStringLiteral("SP"), link.api,
                                    QStringLiteral("resolve"));
            continue;
        }
        if (link.has(QStringLiteral("ValidTgts"))) {
            targetedIdx.append(supportedLinks.size());
        }
        skippedTargetedBefore.append(false);
        // The made card the fused ChangeCombatants link reads is not on the table yet: its gate is judged by the plan.
        linkGates.append(link.api == QLatin1String("ChangeCombatants") &&
                                 rules::changeCombatantsAfterMadeCard(link, chainSvars)
                             ? rules::LinkGate::without(link)
                             : link);
        if (late) {
            resolvesegment::setLateLink(supportedLate, int(supportedLinks.size()), late->why);
        }
        supportedLinks.append(rules::LinkGate::without(link));
        if (link.has(QStringLiteral("ExcessSVar"))) {
            chainSvars.insert(link.param(QStringLiteral("ExcessSVar")).trimmed(), QStringLiteral("Number$0"));
        }
    }
    if (!skippedClears.isEmpty() && !supportedLinks.isEmpty() && !repeatPass.contains(int(supportedLinks.size()))) {
        // The notes are kept for the whole game by a name several cards share, so the clear still runs when the players
        // finish the rest by hand (#3327).
        const rules::ScriptAbility clear = rules::ScriptAbility::parse(
            QStringLiteral("DB$ Bookkeeping | ClearNotedCardsFor$ %1").arg(skippedClears.join(QLatin1Char(','))));
        skippedTargetedBefore.append(false);
        linkGates.append(clear);
        supportedLinks.append(clear);
    }
    if (stoppedAtUnsupported && skippedHasTarget && !supportedLinks.isEmpty()) {
        return QStringLiteral("an unautomated part of this spell takes targets (%1); resolve it by hand")
            .arg(skippedWarnings.join(QStringLiteral("; ")));
    }

    // Targets come from the caster's arrows. Arrows are deleted as soon as their cards move, so the targets are
    // read once, here. Each targeted link gets its own set (TGT-LINKS): one link takes every arrow, several links
    // split them by declaration order or, when the split is open, by a PICK_MODE question per link.
    Target target;            // the first target of the link being planned; single-target effects use only this
    QList<Target> allTargets; // every target of that link, in arrow order
    QHash<int, QList<Target>> linkTargets; // supportedLinks index -> that link's legal targets
    QStringList droppedTargets;            // why arrows were dropped as illegal
    bool fizzled = conditionLapsed;        // every arrow was illegal, or the trigger's condition is no longer true
    bool promptPickedTargets = false;      // the targets were answered in a PICK_CARDS prompt, not drawn as arrows
    bool wardCountered = false;            // Ward was unpaid: the spell is countered, not fizzled
    if (!targetedIdx.isEmpty() && !conditionLapsed) {
        if (wardOffer) {
            // Ward counters the spell that targeted the permanent; no arrow says so.
            Target warded;
            warded.card = wardedSpell;
            warded.controller =
                wardedSpell ? qobject_cast<Server_Player *>(wardedSpell->getZone()->getPlayer()) : nullptr;
            warded.zone = QString::fromLatin1(ZoneNames::STACK);
            if (!warded.controller) {
                return QStringLiteral("the controller of %1 has left the game; resolve it by hand")
                    .arg(nameOf(wardedSpell));
            }
            allTargets.append(warded);
            target = warded;
            targetedController = warded.controller;
            linkTargets[targetedIdx.first()] = allTargets;
        } else {
            struct LinkRange
            {
                int index = 0;
                int min = 1;
                int max = 1;
                QStringList otherZones;
            };
            QList<LinkRange> ranges;
            for (const int index : targetedIdx) {
                const rules::ScriptAbility &link = supportedLinks.at(index);
                LinkRange range;
                range.index = index;
                // A handler can accept cards from zones other than the battlefield, and the shared TgtZone$ routing
                // says which zones a link of this API picks in.
                range.otherZones = targetZonesOf(link);
                // TargetMax$ X, TargetMin$ X and the like: an amount worked out from the board as the spell resolves.
                int maxOverride = -1;
                int minOverride = -1;
                for (const QString &key : {QStringLiteral("TargetMax"), QStringLiteral("TargetMin")}) {
                    const QString text = link.param(key).trimmed();
                    if (text.isEmpty()) {
                        continue;
                    }
                    bool plain = false;
                    text.toInt(&plain);
                    if (plain) {
                        continue;
                    }
                    EffectPlanContext rangeContext;
                    rangeContext.game = game;
                    rangeContext.caster = caster;
                    rangeContext.library = &library;
                    rangeContext.spell = card;
                    rangeContext.svars = &expandedSvars;
                    rangeContext.readLibraryCards = &prompts.readLibraryCards;
                    rangeContext.sourcePermanent = sourcePermanent;
                    rangeContext.players = players;
                    rangeContext.plannedAscend = spellAscends;
                    int computed = 0;
                    const std::optional<int> atCast = castCorruptedTargetCount(card, link, key, expandedSvars);
                    if (atCast) {
                        computed = *atCast;
                    } else if (!effectsupport::amountOf(link, key, rangeContext, &computed, QStringLiteral("1"))) {
                        return QStringLiteral("can't work out how many targets this spell takes (%1$ %2); "
                                              "resolve it by hand")
                            .arg(key, text);
                    }
                    (key == QLatin1String("TargetMax") ? maxOverride : minOverride) = qMax(0, computed);
                }
                targetRange(link, range.min, range.max, maxOverride, minOverride);
                ranges.append(range);
            }
            // SELX: the SVar the first targeted link's selector names (X, Y or a named value), so its stat test is
            // judged here the way the check side reads it.
            QString targetVar;
            for (const int index : targetedIdx) {
                const rules::TargetSpec linkSpec = rules::TargetSpec::parseWithSVars(
                    supportedLinks.at(index).param(QStringLiteral("ValidTgts")), &expandedSvars, true);
                if (linkSpec.cards.usesX() && !linkSpec.cards.xVar.isEmpty()) {
                    targetVar = linkSpec.cards.xVar;
                    break;
                }
            }
            const bool allowX = !targetVar.isEmpty();
            std::optional<int> targetX;
            if (allowX) {
                EffectPlanContext xCtx;
                xCtx.game = game;
                xCtx.caster = caster;
                xCtx.library = &library;
                xCtx.spell = card;
                xCtx.svars = &expandedSvars;
                xCtx.readLibraryCards = &prompts.readLibraryCards;
                xCtx.sourcePermanent = sourcePermanent;
                xCtx.players = players;
                xCtx.plannedAscend = spellAscends;
                int xVal = 0;
                gaplog::QuietProbe probe; // a probe: an unreadable value just leaves the pick open
                if (effectsupport::evalAmount(targetVar, xCtx, &xVal)) {
                    targetX = xVal;
                }
            }
            QList<Server_Arrow *> arrows = arrowsFrom(caster, card);
            // A targeted search the player declined (or who conceded) is out of the chain, but its drawn player
            // arrow was part of the cast: it goes with it, so the other mode's arrow count still matches.
            for (int spent = 0; spent < expansion.noOpPlayerTargets; ++spent) {
                const auto playerArrow = std::find_if(arrows.begin(), arrows.end(), [](const Server_Arrow *arrow) {
                    return dynamic_cast<const Server_Player *>(arrow->getTargetItem()) != nullptr;
                });
                if (playerArrow == arrows.end()) {
                    break;
                }
                arrows.erase(playerArrow);
            }
            bool hasStackTargetLink = false; // a Counter link's targets are spells, which a pick doesn't list
            for (const int index : targetedIdx) {
                hasStackTargetLink = hasStackTargetLink || supportedLinks.at(index).api == QLatin1String("Counter");
            }
            // S1a2: `TargetingPlayer$` links are picked by that player through the pick prompt, never from arrows.
            bool anyChosen = false;
            bool allChosen = true;
            for (const int index : targetedIdx) {
                const bool chosen = supportedLinks.at(index).has(QStringLiteral("TargetingPlayer"));
                anyChosen = anyChosen || chosen;
                allChosen = allChosen && chosen;
            }
            // T5-TARGET-CONSTRAINTS: a `TargetsAtRandom$` link picks from the legal targets at resolve, so an
            // untargeted spell whose links are all random doesn't need arrows at all.
            bool allRandom = !targetedIdx.isEmpty();
            for (const int index : targetedIdx) {
                const rules::ScriptAbility &each = supportedLinks.at(index);
                allRandom = allRandom && each.has(QStringLiteral("ValidTgts")) &&
                            each.param(QStringLiteral("TargetsAtRandom")).trimmed() == QLatin1String("True");
            }
            const bool pickContext = card->isOfferedTrigger() || charmModeChosen || auraSpell;
            if (anyChosen && !hasStackTargetLink && !allChosen && (!pickContext || !arrows.isEmpty())) {
                const QString why = QStringLiteral(
                    "another player picks some of this spell's targets and you pick the rest; resolve it by hand");
                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, {}, why,
                                       QStringLiteral("resolve"));
                return why;
            }
            // CantFizzle$ True (ExchangeControl): the ability still resolves when its target has left.
            bool cantFizzle = false;
            for (const rules::ScriptAbility &each : supportedLinks) {
                cantFizzle =
                    cantFizzle || (each.api == QLatin1String("ExchangeControl") &&
                                   each.param(QStringLiteral("CantFizzle")).trimmed() == QLatin1String("True"));
            }
            // Its drawn target is gone: the exchange finds nothing to swap (no new target is asked) and the rest runs.
            const bool targetsVanishedCantFizzle = cantFizzle && allTargetsVanished(card, arrows.size());
            if (allTargetsVanished(card, arrows.size()) && !card->isOfferedTrigger() && !charmModeChosen &&
                !anyChosen && !allRandom && !cantFizzle) {
                // FIZZLE-SINGLE-TARGET (608.2b): every target the spell had was legal when it was drawn and has since
                // left (bounced, killed, taken by another player), which deleted its arrow. Nothing is left to act on.
                fizzled = true;
            } else if (((pickContext && arrows.isEmpty() && !targetsVanishedCantFizzle) || anyChosen ||
                        (arrows.isEmpty() && allRandom)) &&
                       !hasStackTargetLink) {
                // An Aura spell (303.4a), an offered trigger or chapter with no arrow, or a spell whose chosen Charm
                // mode needs targets (the mode is only known now, so no arrow could have been drawn): the controller
                // picks each link's targets from what is legal, so nobody has to know to draw one. An arrow, when there
                // is one, wins (the branch below).
                int legalTotal = 0;
                for (const LinkRange &range : ranges) {
                    const rules::ScriptAbility &link = supportedLinks.at(range.index);
                    const QString valid = link.param(QStringLiteral("ValidTgts")).trimmed();
                    const bool allowXHere = allowX;
                    QList<Target> candidates;
                    bool unknownSeen = false;
                    Server_Player *parentTargetController = nullptr;
                    for (const LinkRange &before : ranges) {
                        if (before.index >= range.index) {
                            break;
                        }
                        const QList<Target> earlier = linkTargets.value(before.index);
                        if (earlier.size() == 1) {
                            parentTargetController =
                                earlier.first().controller ? earlier.first().controller : earlier.first().player;
                        }
                    }
                    collectLegalTargets(library, caster, card, sourcePermanent, link, range.otherZones, players,
                                        allowXHere, targetX, candidates, unknownSeen, parentTargetController);
                    if (wantsUniqueTargets(link)) {
                        // TargetUnique$: leave out what an earlier link already targets.
                        QList<Target> taken;
                        for (const LinkRange &before : ranges) {
                            if (before.index >= range.index) {
                                break;
                            }
                            taken.append(linkTargets.value(before.index));
                        }
                        for (int c = int(candidates.size()) - 1; c >= 0; --c) {
                            if (targetedEarlier(candidates.at(c), taken)) {
                                candidates.removeAt(c);
                            }
                        }
                    }
                    Server_Player *picker = nullptr; // S1a2: who answers the pick; null is the caster
                    if (link.has(QStringLiteral("TargetingPlayer"))) {
                        // The latest earlier targeted link's targets, for `ParentTargetedController`.
                        expansion.parentTargets.clear();
                        for (const LinkRange &before : ranges) {
                            if (before.index >= range.index) {
                                break;
                            }
                            for (const Target &each : linkTargets.value(before.index)) {
                                expansion.parentTargets.append({each.player, each.card, each.controller});
                            }
                        }
                        expansion.parentTargetCard =
                            expansion.parentTargets.size() == 1 ? expansion.parentTargets.first().card : nullptr;
                        expansion.parentTargetController =
                            expansion.parentTargets.size() == 1
                                ? (expansion.parentTargets.first().card ? expansion.parentTargets.first().controller
                                                                        : expansion.parentTargets.first().player)
                                : nullptr;
                        const QList<Server_Player *> choosers =
                            definedPlayers(link.param(QStringLiteral("TargetingPlayer")).trimmed());
                        if (choosers.isEmpty()) {
                            const QString why =
                                definedRefusal.isEmpty()
                                    ? QStringLiteral("there is no player to pick the target of %1").arg(nameOf(card))
                                    : definedRefusal;
                            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, link.api,
                                                   why, QStringLiteral("resolve"));
                            return why;
                        }
                        picker = choosers.first();
                        if (choosers.size() > 1) {
                            PromptSpec who;
                            who.kind = PromptSpec::PickMode;
                            who.min = 1;
                            who.max = 1;
                            who.text = QStringLiteral("Choose who picks the target of %1").arg(nameOf(card));
                            for (Server_Player *each : choosers) {
                                who.options.append({QString::number(each->getPlayerId()), each->getPlayerName()});
                            }
                            QStringList whoKeys;
                            if (!ask(who, whoKeys)) {
                                return prompts.refusal;
                            }
                            for (Server_Player *each : choosers) {
                                if (whoKeys.contains(QString::number(each->getPlayerId()))) {
                                    picker = each;
                                    break;
                                }
                            }
                        }
                        if (link.param(QStringLiteral("TargetingPlayerControls")).trimmed() == QLatin1String("True")) {
                            // The picker may choose only what they control.
                            for (int c = int(candidates.size()) - 1; c >= 0; --c) {
                                if (candidates.at(c).controller != picker) {
                                    candidates.removeAt(c);
                                }
                            }
                        }
                    }
                    if (candidates.isEmpty() && unknownSeen) {
                        return QStringLiteral("can't tell which targets are legal (%1); resolve it by hand").arg(valid);
                    }
                    QList<Target> picked;
                    const int lo = qMin(range.min, int(candidates.size()));
                    const int hi = qMin(range.max, int(candidates.size()));
                    if (hi == 0 && auraSpell) {
                        // Nothing was ever targeted, so nothing fizzles: refuse and leave the Aura on the stack.
                        return QStringLiteral("nothing here can be enchanted; draw an arrow to the target or move the "
                                              "Aura by hand");
                    }
                    if (hi > 0) {
                        if (link.param(QStringLiteral("TargetsAtRandom")).trimmed() == QLatin1String("True")) {
                            // T5-TARGET-CONSTRAINTS: the card picks its targets at random; the server
                            // makes the pick with its own RNG instead of asking anyone.
                            if (!rng) {
                                return QStringLiteral("can't pick a target at random; resolve it by hand");
                            }
                            const int count = lo == hi ? hi : lo + int(rng->rand(0, hi - lo));
                            picked = pickRandomTargets(candidates, count);
                            if (const QString reason = controllerSetReason(link, picked); !reason.isEmpty()) {
                                return reason;
                            }
                        } else {
                            PromptSpec spec;
                            spec.kind = PromptSpec::PickCards;
                            spec.min = lo;
                            spec.max = hi;
                            spec.declinesOffer = card->isOfferedTrigger() && !picker;
                            if (picker) {
                                spec.responderId = picker->getPlayerId();
                            }
                            const QString tgtPrompt = link.param(QStringLiteral("TgtPrompt")).trimmed();
                            spec.text = tgtPrompt.isEmpty() ? QStringLiteral("Choose a target for %1").arg(nameOf(card))
                                                            : tgtPrompt;
                            for (const Target &each : candidates) {
                                PromptOption option;
                                if (each.card) {
                                    option.key = effectsupport::cardOptionKey(each.card);
                                    option.label = nameOf(each.card);
                                    option.playerId = each.controller ? each.controller->getPlayerId() : -1;
                                    option.zoneName = each.zone;
                                    option.cardId = each.card->getId();
                                } else {
                                    option.key = QStringLiteral("p%1").arg(each.player->getPlayerId());
                                    option.label = each.player->getPlayerName();
                                    option.playerId = each.player->getPlayerId();
                                }
                                spec.options.append(option);
                            }
                            QStringList keys;
                            if (!ask(spec, keys)) {
                                return prompts.refusal; // empty when cursor->needed holds the question to ask
                            }
                            for (const Target &each : candidates) {
                                const QString key = each.card ? effectsupport::cardOptionKey(each.card)
                                                              : QStringLiteral("p%1").arg(each.player->getPlayerId());
                                if (keys.contains(key)) {
                                    picked.append(each);
                                }
                            }
                            // The pick is checked as arrows are (a prompt answer is untrusted input).
                            if (const QString reason = controllerSetReason(link, picked); !reason.isEmpty()) {
                                return reason;
                            }
                        }
                    } else if (range.min > 0) {
                        droppedTargets.append(QStringLiteral("no legal target for %1").arg(valid));
                    }
                    // A target picked from a prompt is checked against the offered zones again before planning: a
                    // stale or wrong pick is refused at pick time rather than by the move later.
                    const QStringList offeredZones = range.otherZones.isEmpty()
                                                         ? QStringList{QString::fromLatin1(ZoneNames::TABLE)}
                                                         : range.otherZones;
                    for (const Target &each : picked) {
                        if (!each.card) {
                            continue;
                        }
                        const Server_CardZone *zone = each.card->getZone();
                        const QString zoneName = zone ? zone->getName() : QString();
                        if (!offeredZones.contains(each.zone) || zoneName != each.zone) {
                            return QStringLiteral("%1 is not in a zone this spell targets; choose another target")
                                .arg(nameOf(each.card));
                        }
                    }
                    legalTotal += int(picked.size());
                    linkTargets[range.index] = picked;
                    promptPickedTargets = promptPickedTargets || !picked.isEmpty();
                }
                // CR 608.2b: it fizzles only when a target it was required to have is gone; an optional target
                // (`TargetMin$ 0`) with nothing legal is simply not taken.
                for (const LinkRange &range : ranges) {
                    if (legalTotal == 0 && range.min > 0) {
                        fizzled = true;
                    }
                }
            } else {
                std::sort(arrows.begin(), arrows.end(),
                          [](const Server_Arrow *a, const Server_Arrow *b) { return a->getId() < b->getId(); });
                QList<QList<Server_Arrow *>> assigned(ranges.size());
                // The resolve only waits for the player to draw a required target. Not when every target is optional
                // (drawing none was legal), nor when the server should have offered the pick itself (an offered
                // trigger's or a chosen mode's Counter link): those refusals are gaps.
                const bool waitsForArrow =
                    arrows.isEmpty() && !pickContext &&
                    std::any_of(ranges.cbegin(), ranges.cend(), [&supportedLinks](const LinkRange &range) {
                        return needsDrawnTarget(supportedLinks.at(range.index), range.min);
                    });
                int sumMin = 0;
                int sumMax = 0;
                bool shortfallIsVanished = false;
                QList<QList<int>> vanishedFits;
                const auto arrowLegalityFor = [&](const rules::ScriptAbility &link, const Server_Arrow *arrow,
                                                  const QStringList &otherZones) {
                    Target probe;
                    QString reason;
                    return readTarget(library, caster, card, sourcePermanent, link, arrow, probe, otherZones, reason,
                                      allowX, targetX);
                };
                const auto arrowFits = [&](const rules::ScriptAbility &link, const Server_Arrow *arrow,
                                           const QStringList &otherZones) {
                    return arrowLegalityFor(link, arrow, otherZones) == Legality::Legal;
                };
                // CR 608.2b: an arrow drawn for this link whose target is illegal now is a target the spell lost
                // (hexproof in response, protection, stopped matching), not a missing arrow. Each arrow remembers which
                // targeted links accepted it when drawn, so an arrow that never fitted this link (#4418, e.g. the
                // fallback split giving a creature arrow to an artifact link) stays refused. Arrows whose legality
                // couldn't be judged at draw (offered triggers, activated/unchosen Charms, modal or gated chains)
                // stay excusable so CR 608.2b partial resolution doesn't regress.
                const auto arrowWasDrawnForLink = [](const Server_Arrow *arrow, int linkOrdinal) {
                    return arrow->getDrawnLegality() == Server_Arrow::DrawnLegality::Unknown ||
                           (arrow->getDrawnLegality() == Server_Arrow::DrawnLegality::Legal &&
                            arrow->wasDrawnLegalForLink(linkOrdinal));
                };
                const auto lostTargetsOfLink = [&](int linkOrdinal, const LinkRange &range,
                                                   const QList<Server_Arrow *> &pool) {
                    const rules::ScriptAbility &link = supportedLinks.at(range.index);
                    int lost = 0;
                    for (const Server_Arrow *arrow : pool) {
                        if (arrowWasDrawnForLink(arrow, linkOrdinal) &&
                            arrowLegalityFor(link, arrow, range.otherZones) == Legality::Illegal) {
                            ++lost;
                        }
                    }
                    return lost;
                };
                if (ranges.size() == 1) {
                    const LinkRange &range = ranges.first();
                    if (const QString reason =
                            arrowCountReason(card, supportedLinks.at(range.index), range.min, range.max, arrows.size());
                        !reason.isEmpty()) {
                        prompts.missingTargets = waitsForArrow;
                        return reason;
                    }
                    assigned[0] = arrows;
                } else {
                    bool allFixed = true;
                    for (const LinkRange &range : ranges) {
                        sumMin += range.min;
                        sumMax += range.max;
                        allFixed = allFixed && range.min == range.max;
                    }
                    if (arrows.isEmpty() && sumMax > 0) {
                        prompts.missingTargets = waitsForArrow;
                        return QStringLiteral(
                            "draw an arrow from this spell on the stack to each of its targets, then resolve");
                    }
                    shortfallIsVanished = vanishedCoversShortfall(card, sumMin, arrows.size());
                    // vanishedCoversShortfall is the gate on the summed minimums. Past it each link is judged on its
                    // own: only the vanished targets that link could have taken (vanishedFittingLink) may leave its
                    // minimum unmet, and no vanished target excuses two links (vanishedCoversLinkShortfalls, checked
                    // over all links, the last one included, once the targets are read).
                    if (shortfallIsVanished) {
                        for (const LinkRange &range : ranges) {
                            // ParentTargetedController: the controller of the one target the nearest earlier link
                            // took, read from the arrow drawn for it (the first arrows are the earlier links').
                            Server_Player *parent = nullptr;
                            qsizetype next = 0;
                            for (const LinkRange &before : ranges) {
                                if (&before == &range) {
                                    break;
                                }
                                if (before.max == 1 && next < arrows.size()) {
                                    Target probe;
                                    QString ignored;
                                    if (readTarget(library, caster, card, sourcePermanent,
                                                   supportedLinks.at(before.index), arrows.at(next), probe,
                                                   before.otherZones, ignored, allowX, targetX) == Legality::Legal) {
                                        parent = probe.controller ? probe.controller : probe.player;
                                    }
                                }
                                next += qMax(0, qMin(before.max, int(arrows.size() - next)));
                            }
                            vanishedFits.append(vanishedFittingLink(caster, card, sourcePermanent,
                                                                    supportedLinks.at(range.index), range.otherZones,
                                                                    allowX, parent));
                        }
                    }
                    if ((arrows.size() < sumMin && !shortfallIsVanished) || arrows.size() > sumMax) {
                        return QStringLiteral(
                                   "this spell needs %1 targets across its effects, but has %2 arrows; draw or "
                                   "remove arrows")
                            .arg(sumMin == sumMax ? QString::number(sumMin)
                                                  : QStringLiteral("%1 to %2").arg(sumMin).arg(sumMax))
                            .arg(arrows.size());
                    }
                    QList<Server_Arrow *> rest = arrows;
                    int minAfter = sumMin;
                    int maxAfter = sumMax;
                    // TGT-ORDER: a pooled arrow belongs to the link that can legally take it: the caster may draw
                    // the arrows in any order, so a purely positional split would drop a legal target (Decimate:
                    // "target artifact, target creature, target enchantment, and target land"). The counts are
                    // unchanged; only which arrow goes to which link changes when the positional one is illegal.
                    // TGT-ORDER: match as many arrows to links that can legally take them as possible (an
                    // augmenting-path matching, a link's capacity being its TargetMax$). A greedy per-link split
                    // spends an arrow drawn for a later link on an earlier link that can't take it, so both are
                    // then dropped: the earlier link reports the later link's arrow and the later link has none
                    // (#2121: Will of the Mardu, one mode targeting a player and one a creature).
                    QList<int> capacity;
                    for (const LinkRange &range : ranges) {
                        capacity.append(qMax(0, qMin(range.max, int(arrows.size()))));
                    }
                    QList<QList<int>> matchedTo(ranges.size()); // link -> arrow indexes, in drawn order
                    QList<bool> arrowMatched(arrows.size(), false);
                    {
                        QList<bool> seen;
                        std::function<bool(int)> augment = [&](int arrowIndex) {
                            // #2455: a fitting link with room comes first, in link order, so an arrow keeps its
                            // drawn-order link when two links accept the same objects; an earlier arrow is
                            // re-routed only when no fitting link has room.
                            for (int r = 0; r < ranges.size(); ++r) {
                                if (!seen.at(r) && matchedTo.at(r).size() < capacity.at(r) &&
                                    arrowFits(supportedLinks.at(ranges.at(r).index), arrows.at(arrowIndex),
                                              ranges.at(r).otherZones)) {
                                    matchedTo[r].append(arrowIndex);
                                    arrowMatched[arrowIndex] = true;
                                    return true;
                                }
                            }
                            for (int r = 0; r < ranges.size(); ++r) {
                                if (seen.at(r) || !arrowFits(supportedLinks.at(ranges.at(r).index),
                                                             arrows.at(arrowIndex), ranges.at(r).otherZones)) {
                                    continue;
                                }
                                seen[r] = true;
                                for (int k = 0; k < matchedTo.at(r).size(); ++k) {
                                    const int existing = matchedTo.at(r).at(k);
                                    if (augment(existing)) {
                                        matchedTo[r].removeAt(k);
                                        matchedTo[r].append(arrowIndex);
                                        arrowMatched[arrowIndex] = true;
                                        return true;
                                    }
                                }
                            }
                            return false;
                        };
                        for (int a = 0; a < arrows.size(); ++a) {
                            seen = QList<bool>(ranges.size(), false);
                            augment(a);
                        }
                    }
                    if (shortfallIsVanished) {
                        // The matching hands an arrow to the first link that fits it, so an optional link ahead of a
                        // mandatory one can hold an arrow the mandatory link needs to reach its minimum. A link
                        // holding more than its own minimum yields such an arrow to a link still short of it.
                        for (int needy = 0; needy < ranges.size(); ++needy) {
                            while (matchedTo.at(needy).size() < ranges.at(needy).min) {
                                bool moved = false;
                                for (int donor = 0; donor < ranges.size() && !moved; ++donor) {
                                    if (donor == needy || matchedTo.at(donor).size() <= ranges.at(donor).min) {
                                        continue;
                                    }
                                    for (int k = 0; k < matchedTo.at(donor).size(); ++k) {
                                        const int moving = matchedTo.at(donor).at(k);
                                        if (arrowFits(supportedLinks.at(ranges.at(needy).index), arrows.at(moving),
                                                      ranges.at(needy).otherZones)) {
                                            matchedTo[donor].removeAt(k);
                                            matchedTo[needy].append(moving);
                                            moved = true;
                                            break;
                                        }
                                    }
                                }
                                if (!moved) {
                                    break;
                                }
                            }
                        }
                    }
                    for (int i = 0; i < ranges.size(); ++i) {
                        const LinkRange &range = ranges.at(i);
                        minAfter -= range.min;
                        maxAfter -= range.max;
                        if (i == ranges.size() - 1) {
                            assigned[i] = rest;
                            break;
                        }
                        int lo = qMax(range.min, int(rest.size()) - maxAfter);
                        int hi = qMin(range.max, int(rest.size()) - minAfter);
                        if (shortfallIsVanished) {
                            // Some targets already left: the link takes the arrows the matching gave it, and only
                            // the vanished shortfall may leave its minimum unmet (it does nothing, CR 608.2b).
                            hi = qMin(range.max,
                                      qMax(int(matchedTo.at(i).size()), range.min - int(vanishedFits.at(i).size())));
                            // It can only take what really is here for it: its own matched arrows and arrows that
                            // fit no link, never one matched to (or only fitting) another link.
                            int available = 0;
                            for (const Server_Arrow *arrow : std::as_const(rest)) {
                                const int a = arrows.indexOf(arrow);
                                available += (a < 0 || !arrowMatched.at(a) || matchedTo.at(i).contains(a)) ? 1 : 0;
                            }
                            hi = qMin(hi, available);
                            // A minimum left unmet beyond this link's own vanished targets is a missing arrow.
                            if (qMax(0, range.min - hi) > int(vanishedFits.at(i).size())) {
                                return QStringLiteral("this spell needs %1 targets across its effects, but has %2 "
                                                      "usable arrows; draw or remove arrows")
                                    .arg(sumMin)
                                    .arg(arrows.size());
                            }
                            lo = hi;
                        }
                        if (allFixed || shortfallIsVanished || (lo == hi && lo == int(rest.size()))) {
                            // Unambiguous count: the link takes `hi` arrows, the ones the matching gave it
                            // first, keeping the drawn order; arrows that fit no link fill any slots left. This
                            // first fallback loop can take an unmatched arrow that fits a full link (any link
                            // fitting it was at capacity); readLinkTargets then drops it as illegal (dropIllegal
                            // holds once N>1), so it is never aimed at, and the per-link minimum check after the
                            // targets are read refuses a mandatory link left short by that drop unless the arrow was
                            // one the link could take when drawn (its target became illegal since, CR 608.2b).
                            QList<Server_Arrow *> fits;
                            for (int a = 0; a < arrows.size() && fits.size() < hi; ++a) {
                                if (matchedTo.at(i).contains(a) && rest.contains(arrows.at(a))) {
                                    fits.append(arrows.at(a));
                                }
                            }
                            for (Server_Arrow *arrow : std::as_const(rest)) {
                                if (fits.size() >= hi) {
                                    break;
                                }
                                const int a = arrows.indexOf(arrow);
                                if (!fits.contains(arrow) && (a < 0 || !arrowMatched.at(a))) {
                                    fits.append(arrow);
                                }
                            }
                            for (Server_Arrow *arrow : std::as_const(rest)) {
                                if (fits.size() >= hi) {
                                    break;
                                }
                                if (!fits.contains(arrow)) {
                                    fits.append(arrow); // nothing fits anywhere: drawn order decides
                                }
                            }
                            QList<Server_Arrow *> took;
                            for (Server_Arrow *arrow : std::as_const(rest)) {
                                if (fits.contains(arrow)) {
                                    took.append(arrow);
                                }
                            }
                            for (Server_Arrow *arrow : std::as_const(took)) {
                                rest.removeOne(arrow);
                                assigned[i].append(arrow);
                            }
                            continue;
                        }
                        PromptSpec spec;
                        spec.kind = PromptSpec::PickMode;
                        spec.min = lo;
                        QList<Server_Arrow *> fitting;
                        for (Server_Arrow *arrow : rest) {
                            if (!arrowFits(supportedLinks.at(range.index), arrow, range.otherZones)) {
                                continue; // offer only arrows this link can legally take
                            }
                            fitting.append(arrow);
                            Server_ArrowTarget *item = arrow->getTargetItem();
                            QString label = QStringLiteral("target");
                            if (auto *pickedCard = dynamic_cast<Server_Card *>(item)) {
                                label = nameOf(pickedCard);
                            } else if (auto *pickedPlayer = dynamic_cast<Server_Player *>(item)) {
                                label = pickedPlayer->getPlayerName();
                            }
                            spec.options.append({QString::number(arrow->getId()), label});
                        }
                        if (int(fitting.size()) < lo) {
                            // Arrows this link could legally take when drawn that are illegal now account for the
                            // shortfall (CR 608.2b); only arrows that never fitted it are a missing target.
                            const int lostHere = lostTargetsOfLink(i, range, rest);
                            if (int(fitting.size()) + lostHere < lo) {
                                return QStringLiteral("this spell needs %1 targets across its effects, but has %2 "
                                                      "usable arrows; draw or remove arrows")
                                    .arg(sumMin)
                                    .arg(arrows.size());
                            }
                            spec.min = qMax(0, lo - lostHere);
                        }
                        if (fitting.isEmpty()) {
                            continue; // optional link (or one whose arrows all became illegal), none to take
                        }
                        spec.max = qMin(hi, int(fitting.size()));
                        spec.text =
                            QStringLiteral("Choose the targets of %1 (%2)")
                                .arg(supportedLinks.at(range.index).api,
                                     spec.min == spec.max ? QString::number(spec.min)
                                                          : QStringLiteral("%1 to %2").arg(spec.min).arg(spec.max));
                        QStringList keys;
                        if (!ask(spec, keys)) {
                            return prompts.refusal;
                        }
                        for (Server_Arrow *arrow : fitting) {
                            if (keys.contains(QString::number(arrow->getId()))) {
                                assigned[i].append(arrow);
                            }
                        }
                        for (Server_Arrow *arrow : assigned[i]) {
                            rest.removeOne(arrow);
                        }
                    }
                }
                const bool dropIllegal = arrows.size() > 1;
                int legalTotal = 0;
                QSet<const Server_Arrow *> usedArrows;
                for (int i = 0; i < ranges.size(); ++i) {
                    QList<Target> found;
                    QList<const Server_Arrow *> kept;
                    const rules::ScriptAbility &rangeLink = supportedLinks.at(ranges.at(i).index);
                    // T5-TARGET-KEYS: the controller of the latest targeted link's one target, for
                    // `TargetsWithDefinedController$ ParentTargetedController` (an untargeted link's parent is
                    // the latest targeted one).
                    Server_Player *parentTargetController = nullptr;
                    for (int before = i - 1; before >= 0; --before) {
                        const QList<Target> &earlier = linkTargets.value(ranges.at(before).index);
                        if (earlier.isEmpty()) {
                            continue;
                        }
                        if (earlier.size() == 1) {
                            parentTargetController =
                                earlier.first().controller ? earlier.first().controller : earlier.first().player;
                        }
                        break;
                    }
                    if (rangeLink.param(QStringLiteral("TargetsAtRandom")).trimmed() == QLatin1String("True") &&
                        rangeLink.api != QLatin1String("Counter")) {
                        // T5-TARGET-CONSTRAINTS: the card picks its targets at random; the arrows only fix
                        // how many. Replace them with a random pick from the legal ones.
                        if (!rng) {
                            return QStringLiteral("can't pick a target at random; resolve it by hand");
                        }
                        QList<Target> candidates;
                        bool unknownSeen = false;
                        collectLegalTargets(library, caster, card, sourcePermanent, rangeLink, ranges.at(i).otherZones,
                                            players, allowX, targetX, candidates, unknownSeen, parentTargetController);
                        if (wantsUniqueTargets(rangeLink)) {
                            QList<Target> taken;
                            for (int before = 0; before < i; ++before) {
                                taken.append(linkTargets.value(ranges.at(before).index));
                            }
                            for (int c = int(candidates.size()) - 1; c >= 0; --c) {
                                if (targetedEarlier(candidates.at(c), taken)) {
                                    candidates.removeAt(c);
                                }
                            }
                        }
                        found = pickRandomTargets(candidates, int(assigned.at(i).size()));
                        if (const QString reason = controllerSetReason(rangeLink, found); !reason.isEmpty()) {
                            return reason;
                        }
                        if (found.size() < assigned.at(i).size()) {
                            return QStringLiteral("not enough legal targets to pick at random; resolve it by hand");
                        }
                        for (const Server_Arrow *each : assigned.at(i)) {
                            usedArrows.insert(each);
                        }
                    } else if (const QString reason =
                                   readLinkTargets(library, caster, card, sourcePermanent, rangeLink, assigned.at(i),
                                                   found, droppedTargets, ranges.at(i).otherZones, dropIllegal, allowX,
                                                   targetX, parentTargetController, &kept);
                               !reason.isEmpty()) {
                        return reason;
                    }
                    for (const Server_Arrow *each : kept) {
                        usedArrows.insert(each);
                    }
                    if (wantsUniqueTargets(supportedLinks.at(ranges.at(i).index))) {
                        QList<Target> taken;
                        for (int before = 0; before < i; ++before) {
                            taken.append(linkTargets.value(ranges.at(before).index));
                        }
                        for (const Target &each : found) {
                            if (targetedEarlier(each, taken)) {
                                return QStringLiteral(
                                    "this spell needs another target: an earlier effect already targets "
                                    "it; change an arrow");
                            }
                        }
                    }
                    legalTotal += int(found.size());
                    linkTargets[ranges.at(i).index] = found;
                }
                if (ranges.size() > 1) {
                    // Judge every link's minimum on the targets left after dropIllegal (CR 601.2c, 608.2b): a shortfall
                    // is excused 1-to-1 by distinct arrows drawn for (or unjudged on) that link whose targets became
                    // illegal (CR 608.2b: the spell still resolves for its remaining targets), or by distinct vanished
                    // targets that link could have taken. A link left short by an arrow that never fitted it (the
                    // fallback split, #4418), by a target that was illegal when drawn, or by counting one lost arrow
                    // for two short links stays refused.
                    QList<int> unmet;
                    bool anyUnmet = false;
                    for (int i = 0; i < ranges.size(); ++i) {
                        const LinkRange &range = ranges.at(i);
                        const int shortBy = qMax(0, range.min - int(linkTargets.value(range.index).size()));
                        unmet.append(shortBy);
                        anyUnmet = anyUnmet || shortBy > 0;
                    }
                    if (anyUnmet) {
                        QList<QList<int>> excusingFits(ranges.size());
                        for (int i = 0; i < ranges.size(); ++i) {
                            const LinkRange &range = ranges.at(i);
                            const rules::ScriptAbility &link = supportedLinks.at(range.index);
                            Server_Player *parentTargetController = nullptr;
                            for (int before = i - 1; before >= 0; --before) {
                                const QList<Target> &earlier = linkTargets.value(ranges.at(before).index);
                                if (earlier.isEmpty()) {
                                    continue;
                                }
                                if (earlier.size() == 1) {
                                    parentTargetController = earlier.first().controller ? earlier.first().controller
                                                                                        : earlier.first().player;
                                }
                                break;
                            }
                            if (unmet.at(i) > 0) {
                                for (int a = 0; a < arrows.size(); ++a) {
                                    const Server_Arrow *arrow = arrows.at(a);
                                    if (!usedArrows.contains(arrow) && arrowWasDrawnForLink(arrow, i)) {
                                        Target probe;
                                        QString reason;
                                        if (readTarget(library, caster, card, sourcePermanent, link, arrow, probe,
                                                       range.otherZones, reason, allowX, targetX,
                                                       parentTargetController) == Legality::Illegal) {
                                            excusingFits[i].append(a);
                                        }
                                    }
                                }
                            }
                            if (shortfallIsVanished && i < vanishedFits.size()) {
                                for (const int v : vanishedFits.at(i)) {
                                    excusingFits[i].append(int(arrows.size()) + v);
                                }
                            }
                        }
                        if (!vanishedCoversLinkShortfalls(unmet, excusingFits)) {
                            return QStringLiteral("this spell needs %1 targets across its effects, but has %2 usable "
                                                  "arrows; draw or remove arrows")
                                .arg(sumMin)
                                .arg(arrows.size());
                        }
                    }
                }
                // A spell whose amounts worked out to no targets at all has nothing to fizzle on; an optional target
                // (`TargetMin$ 0`) with nothing legal is simply not taken (CR 608.2b).
                bool anyTargetsNeeded = false;
                for (const LinkRange &range : ranges) {
                    anyTargetsNeeded = anyTargetsNeeded || range.min > 0;
                }
                if (legalTotal == 0 && anyTargetsNeeded) {
                    fizzled = true;
                }
            }
            // MUST-TARGET (601.2c): judged once on every target the spell took, however they were chosen. A target
            // that was dropped as illegal since leaves the question open (608.2b), so nothing is refused then.
            if (!fizzled && droppedTargets.isEmpty()) {
                QList<MustTargetLink> mustLinks;
                QList<Target> mustChosen;
                for (const LinkRange &range : ranges) {
                    mustLinks.append({&supportedLinks.at(range.index), range.otherZones, range.max});
                    mustChosen.append(linkTargets.value(range.index));
                }
                if (const QString reason = mustTargetRefusal(library, caster, card, sourcePermanent, mustLinks,
                                                             mustChosen, allowX, targetX);
                    !reason.isEmpty()) {
                    return reason;
                }
            }
        }
    }

    // REPEAT-TARGETED: a RepeatEach over `DefinedCards$ Targeted | DirectRemembered` was kept as a marker; now the
    // targets are read it becomes one pass of its chain per target card, tagged like any other repeat so the passes
    // undo as one unit. Every index-keyed table after the marker moves with it.
    for (int marker = 0; marker < supportedLinks.size(); ++marker) {
        if (supportedLinks.at(marker).api != QLatin1String("RepeatEach")) {
            continue;
        }
        const rules::RepeatEachPlan plan = rules::RepeatEachPlan::parse(supportedLinks.at(marker), face.svars);
        const auto refuseRepeat = [&](const QString &key, const QString &why) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), {},
                                   QStringLiteral("RepeatEach"), key, QStringLiteral("resolve"));
            return why;
        };
        if (!plan.deferred) {
            continue;
        }
        if (plan.fromNoted || plan.fromImprintedOwners) {
            // Spliced in the planning loop, where the earlier Bookkeeping notes are planned; the pass chain is judged
            // here once, as for the other deferred loops.
            for (const rules::ScriptAbility &eachLink : plan.instantiate(-1, std::function<int(const QString &)>())) {
                const QStringList reasons =
                    rules::checkAbilityLink(eachLink, playerWasChosen, &face.svars, triggerScope, true);
                if (!reasons.isEmpty()) {
                    gaplog::noteResolveGaps(game, reasons, card->getName(), QStringLiteral("SP"), eachLink.api,
                                            QStringLiteral("resolve"));
                    return QStringLiteral("part of this repeated effect isn't automated (%1); resolve it by hand")
                        .arg(reasons.first());
                }
            }
            continue;
        }
        if (plan.fromChosen || plan.fromImprinted) {
            continue; // spliced in the planning loop, where the earlier ChooseCard has planned its picks
        }
        int producer = -1;
        for (const int index : targetedIdx) {
            if (index < marker) {
                producer = index;
            }
        }
        const auto remembersCards = [](const rules::ScriptAbility &link) {
            return link.api == QLatin1String("ChangeZone") &&
                   (link.param(QStringLiteral("RememberLKI")).trimmed() == QLatin1String("True") ||
                    link.param(QStringLiteral("RememberChanged")).trimmed() == QLatin1String("True") ||
                    link.param(QStringLiteral("RememberTargets")).trimmed() == QLatin1String("True"));
        };
        // REPEAT-REMEMBERED: `Remembered`, or a `DirectRemembered` that isn't the targeted producer's own list, reads
        // the cards the planner remembers (Destroy/DestroyAll/Discard/Sacrifice). The marker stays in the chain and
        // is spliced when the planning loop reaches it; here only the one-pass chain is checked.
        bool inPlanningLoop = plan.fromRemembered && !plan.directRemembered;
        if (plan.directRemembered) {
            // The cards are the ones the nearest remembering link before the marker remembered; it must be the
            // targeted producer, or the targets read would belong to a different link.
            int remembering = -1;
            for (int i = marker - 1; i >= 0 && remembering < 0; --i) {
                if (remembersCards(supportedLinks.at(i))) {
                    remembering = i;
                }
            }
            // A link between the producer and the marker that adds to or clears the same Remembered list (a
            // Destroy/DestroyAll, any Remember*/Forget*/ClearRemembered param) makes the list wider than the targets.
            for (int i = producer + 1; i < marker && producer >= 0 && remembering == producer; ++i) {
                const rules::ScriptAbility &between = supportedLinks.at(i);
                bool touches = between.api == QLatin1String("Destroy") || between.api == QLatin1String("DestroyAll");
                for (const auto &param : between.params) {
                    touches = touches || param.first.startsWith(QLatin1String("Remember")) ||
                              param.first.startsWith(QLatin1String("Forget")) ||
                              param.first.startsWith(QLatin1String("ClearRemembered"));
                }
                if (touches) {
                    remembering = -1;
                }
            }
            inPlanningLoop = producer < 0 || remembering != producer;
        }
        if (inPlanningLoop) {
            // VOTE-COUNTS: `Votes` is a number once the pass card's count is inlined (below), so it is read as one.
            QMap<QString, QString> voteSvars = face.svars;
            if (plan.amountFromVotes) {
                voteSvars.insert(QStringLiteral("Votes"), QStringLiteral("Number$0"));
            }
            for (const rules::ScriptAbility &eachLink : plan.instantiateCard(-1)) {
                const QStringList reasons =
                    rules::checkAbilityLink(eachLink, playerWasChosen, &voteSvars, triggerScope, true);
                if (!reasons.isEmpty()) {
                    gaplog::noteResolveGaps(game, reasons, card->getName(), QStringLiteral("SP"), eachLink.api,
                                            QStringLiteral("resolve"));
                    return QStringLiteral("part of this repeated effect isn't automated (%1); resolve it by hand")
                        .arg(reasons.first());
                }
            }
            continue;
        }
        if (producer < 0) {
            return refuseRepeat(QStringLiteral("repeat:RepeatEach.no-earlier-target"),
                                QStringLiteral("this effect repeats for the earlier effect's targets, but none was "
                                               "taken; resolve it by hand"));
        }
        const rules::ScriptAbility &producerLink = supportedLinks.at(producer);
        const QList<Target> found = linkTargets.value(producer);
        if (plan.over == rules::RepeatEachPlan::Over::Players) {
            // REPEAT-TARGETED-PLAYERS: `Targeted`, `TargetedAndYou`, `TargetedController`: one pass per player the
            // earlier link's targets name (a card target names its controller), the caster last for AndYou.
            const rules::PlayerSpec::Kind kind = rules::PlayerSpec::parse(plan.playersForm).kind;
            QList<Server_Player *> named;
            const auto add = [&](Server_Player *who) {
                if (who && !who->getConceded() && !named.contains(who)) {
                    named.append(who);
                }
            };
            for (const Target &each : found) {
                if (kind == rules::PlayerSpec::Kind::TargetedController) {
                    add(each.card ? each.controller : each.player);
                } else if (each.card || !each.player) {
                    return refuseRepeat(QStringLiteral("repeat:RepeatEach.target-not-player"),
                                        QStringLiteral("this effect repeats for players, but a target isn't one; "
                                                       "resolve it by hand"));
                } else {
                    add(each.player);
                }
            }
            if (kind == rules::PlayerSpec::Kind::TargetedAndYou) {
                add(caster);
            }
            if (!plan.amounts.isEmpty()) {
                // The counts would be read per pass player; none is planned here, so a count stays manual.
                return refuseRepeat(QStringLiteral("repeat:RepeatEach.targeted-players-amount"),
                                    QStringLiteral("this repeats an effect with a per-player count, which the "
                                                   "server can't plan yet; resolve it by hand"));
            }
            // CR 101.4: the passes run in turn order from the active player (or from StartingWith$).
            if (!plan.startingWith.isEmpty()) {
                named =
                    effectsupport::inTurnOrderFrom(game, named, caster, plan.startingWith == QLatin1String("Opponent"));
            } else {
                Server_Player *active = nullptr;
                for (Server_Player *p : players) {
                    active = p->getPlayerId() == game->getActivePlayer() ? p : active;
                }
                if (active) {
                    named = effectsupport::inTurnOrderFrom(game, named, active, false);
                }
            }
            QList<rules::ScriptAbility> spliced;
            QList<std::pair<int, int>> passOf;
            QList<Server_Player *> passPlayers;
            for (Server_Player *p : named) {
                for (const rules::ScriptAbility &eachLink :
                     plan.instantiate(p->getPlayerId(), [](const QString &) { return 0; })) {
                    // A link the chain expansion itself resolves (a choice, a coin, a loop) is not expanded here.
                    static const QSet<QString> expanded = {"GenericChoice", "Charm",           "RepeatEach",
                                                           "Repeat",        "RollDice",        "FlipCoin",
                                                           "Clash",         "VillainousChoice"};
                    if (expanded.contains(eachLink.api)) {
                        return refuseRepeat(QStringLiteral("repeat:RepeatEach.targeted-players-") + eachLink.api,
                                            QStringLiteral("this repeats an effect that asks or rolls, which the "
                                                           "server can't plan for targeted players yet; resolve it "
                                                           "by hand"));
                    }
                    const QStringList reasons =
                        rules::checkAbilityLink(eachLink, playerWasChosen, &face.svars, triggerScope, true);
                    if (!reasons.isEmpty()) {
                        gaplog::noteResolveGaps(game, reasons, card->getName(), QStringLiteral("SP"), eachLink.api,
                                                QStringLiteral("resolve"));
                        return QStringLiteral("part of this repeated effect isn't automated (%1); resolve it by "
                                              "hand")
                            .arg(reasons.first());
                    }
                    spliced.append(eachLink);
                    passOf.append({0, int(passPlayers.size())});
                }
                passPlayers.append(p);
            }
            if (spliced.size() > effectsupport::kMaxRepeatLinks) {
                return refuseRepeat(QStringLiteral("repeat:RepeatEach.too-many"),
                                    QStringLiteral("this repeats too many effects to plan; resolve it by hand"));
            }
            const int shift = int(spliced.size()) - 1;
            const int group = repeatGroups++;
            const auto moved = [&](int index) { return index > marker ? index + shift : index; };
            QList<int> newTargeted;
            for (const int index : targetedIdx) {
                newTargeted.append(moved(index));
            }
            targetedIdx = newTargeted;
            for (auto &range : unlessSubRanges) {
                auto &[owner, first, count] = range;
                const int last = first + count - 1;
                owner = owner == marker ? -1 : moved(owner);
                first = moved(first);
                count = (last == marker ? last + shift : moved(last)) - first + 1;
            }
            QHash<int, QList<Target>> newTargets;
            for (auto it = linkTargets.cbegin(); it != linkTargets.cend(); ++it) {
                newTargets.insert(moved(it.key()), it.value());
            }
            linkTargets = newTargets;
            QHash<int, BranchTag> newBranch;
            for (auto it = branchTags.cbegin(); it != branchTags.cend(); ++it) {
                newBranch.insert(moved(it.key()), it.value());
            }
            branchTags = newBranch;
            QHash<int, std::pair<int, int>> newPass;
            for (auto it = repeatPass.cbegin(); it != repeatPass.cend(); ++it) {
                newPass.insert(moved(it.key()), it.value());
            }
            for (int i = 0; i < spliced.size(); ++i) {
                newPass.insert(marker + i, {group, passOf.at(i).second});
            }
            repeatPass = newPass;
            repeatPassPlayers[group] = passPlayers;
            resolvesegment::spliceLateLinks(supportedLate, marker, int(spliced.size()) - 1);
            supportedLinks.removeAt(marker);
            linkGates.removeAt(marker);
            skippedTargetedBefore.removeAt(marker);
            for (int i = 0; i < spliced.size(); ++i) {
                supportedLinks.insert(marker + i, spliced.at(i));
                linkGates.insert(marker + i, spliced.at(i));
                skippedTargetedBefore.insert(marker + i, false);
            }
            if (spliced.isEmpty()) {
                choiceResolvedToNoOp = true;
            }
            marker += int(spliced.size()) - 1;
            continue;
        }
        // MIXED-TARGETS: `ValidTgts$ Any` (cards and players) is looped one pass per chosen target; each pass binds
        // its own target as the Remembered subject, a card or a player.
        const bool mixedTargets = rules::TargetSpec::parse(producerLink.param(QStringLiteral("ValidTgts"))).players !=
                                  rules::TargetSpec::None;
        for (const Target &each : found) {
            if (mixedTargets && !each.card && each.player && !plan.chooseOrder) {
                continue;
            }
            if (!each.card || !each.controller) {
                return refuseRepeat(QStringLiteral("repeat:RepeatEach.target-not-card"),
                                    QStringLiteral("this effect repeats for cards, but a target isn't one; resolve it "
                                                   "by hand"));
            }
        }
        QList<Target> subjects = found;
        if (plan.chooseOrder && found.size() > 1) {
            // ChooseOrder$ True: the caster orders the targets before the passes are planned (the same
            // question a RepeatCards loop asks when its subject list is known).
            PromptSpec spec;
            spec.kind = PromptSpec::OrderCards;
            spec.min = int(found.size());
            spec.max = int(found.size());
            spec.text = QStringLiteral("Choose the order to repeat the effect for these cards (first happens first)");
            for (const Target &each : found) {
                PromptOption o;
                o.key = QStringLiteral("c%1_%2").arg(each.controller->getPlayerId()).arg(each.card->getId());
                o.label = nameOf(each.card);
                o.playerId = each.controller->getPlayerId();
                o.zoneName = each.zone.isEmpty() ? QString(ZoneNames::TABLE) : each.zone;
                o.cardId = each.card->getId();
                spec.options.append(o);
            }
            QStringList order;
            if (!ask(spec, order)) {
                return QString();
            }
            subjects.clear();
            for (const QString &key : order) {
                for (const Target &each : found) {
                    if (key == QStringLiteral("c%1_%2").arg(each.controller->getPlayerId()).arg(each.card->getId())) {
                        subjects.append(each);
                    }
                }
            }
            if (subjects.size() != found.size()) {
                return refuseRepeat(QStringLiteral("repeat:RepeatEach.order"),
                                    QStringLiteral("the order given doesn't cover every card; resolve it by hand"));
            }
        }
        QList<rules::ScriptAbility> spliced;
        QList<std::pair<int, int>> passOf; // for each spliced link, its pass
        QList<Server_Card *> passSubjectCards;
        QList<Server_Player *> passSubjectPlayers;
        int pass = 0;
        for (const Target &each : subjects) {
            Server_Player *const eachController = each.card ? each.controller : each.player;
            passSubjectCards.append(each.card);
            passSubjectPlayers.append(mixedTargets && !each.card ? each.player : nullptr);
            QList<rules::ScriptAbility> passLinks = plan.instantiateCard(eachController->getPlayerId());
            if (mixedTargets && !each.card) {
                // A player's pass: `Defined$ Remembered` names that player, as it does in a loop over players.
                for (rules::ScriptAbility &passLink : passLinks) {
                    for (auto &pair : passLink.params) {
                        if (pair.first == QLatin1String("Defined") &&
                            pair.second.trimmed() == QLatin1String("Remembered")) {
                            pair.second = QStringLiteral("%1:%2")
                                              .arg(QLatin1String(rules::kRememberedPlayer))
                                              .arg(eachController->getPlayerId());
                        }
                    }
                }
            }
            for (const rules::ScriptAbility &eachLink : passLinks) {
                const QStringList reasons =
                    rules::checkAbilityLink(eachLink, playerWasChosen, &face.svars, triggerScope, true);
                if (!reasons.isEmpty()) {
                    gaplog::noteResolveGaps(game, reasons, card->getName(), QStringLiteral("SP"), eachLink.api,
                                            QStringLiteral("resolve"));
                    return QStringLiteral("part of this repeated effect isn't automated (%1); resolve it by hand")
                        .arg(reasons.first());
                }
                spliced.append(eachLink);
                passOf.append({0, pass});
            }
            ++pass;
        }
        if (spliced.size() > effectsupport::kMaxRepeatLinks) {
            return refuseRepeat(QStringLiteral("repeat:RepeatEach.too-many"),
                                QStringLiteral("this repeats too many effects to plan; resolve it by hand"));
        }
        const int shift = int(spliced.size()) - 1;
        const int group = repeatGroups++;
        const auto moved = [&](int index) { return index > marker ? index + shift : index; };
        QList<int> newTargeted;
        for (const int index : targetedIdx) {
            newTargeted.append(moved(index));
        }
        targetedIdx = newTargeted;
        for (auto &range : unlessSubRanges) {
            // S3a2: a splice at the marker grows the sub range it sits in and moves the ones after it.
            auto &[owner, first, count] = range;
            const int last = first + count - 1;
            owner = owner == marker ? -1 : moved(owner);
            first = moved(first);
            count = (last == marker ? last + shift : moved(last)) - first + 1;
        }
        QHash<int, QList<Target>> newTargets;
        for (auto it = linkTargets.cbegin(); it != linkTargets.cend(); ++it) {
            newTargets.insert(moved(it.key()), it.value());
        }
        linkTargets = newTargets;
        QHash<int, BranchTag> newBranch;
        for (auto it = branchTags.cbegin(); it != branchTags.cend(); ++it) {
            newBranch.insert(moved(it.key()), it.value());
        }
        branchTags = newBranch;
        QHash<int, std::pair<int, int>> newPass;
        for (auto it = repeatPass.cbegin(); it != repeatPass.cend(); ++it) {
            newPass.insert(moved(it.key()), it.value());
        }
        for (int i = 0; i < spliced.size(); ++i) {
            newPass.insert(marker + i, {group, passOf.at(i).second});
        }
        repeatPass = newPass;
        // Frame each pass on its own target card: a body link of a targeted loop reads it as `Remembered` /
        // `RememberedLKI` (Luminate Primordial's life gain equal to the exiled target's power).
        repeatPassCards[group] = passSubjectCards;
        if (mixedTargets) {
            repeatPassPlayers[group] = passSubjectPlayers;
        }
        resolvesegment::spliceLateLinks(supportedLate, marker, int(spliced.size()) - 1);
        supportedLinks.removeAt(marker);
        linkGates.removeAt(marker);
        skippedTargetedBefore.removeAt(marker);
        for (int i = 0; i < spliced.size(); ++i) {
            supportedLinks.insert(marker + i, spliced.at(i));
            linkGates.insert(marker + i, spliced.at(i));
            skippedTargetedBefore.insert(marker + i, false);
        }
        marker += int(spliced.size()) - 1; // the spliced links aren't markers
    }

    // WARD-PICK: a target answered in a prompt (a Charm mode, an offered trigger, an Aura with no arrow) becomes a
    // target just like one an arrow names, so each Ward on a permanent an opponent controls asks the spell's controller
    // to pay now. There is no stack to put the Ward trigger on while this spell resolves, so the payment is asked
    // inline; declined, the spell is countered and nothing else of it happens. An empty payment plan is not a refusal:
    // they pay by hand, as for the Ward offer. Only mana costs are paid here: the payer's picks and moves (PayLife,
    // Discard, Sac) stay a gap, as for a Ward the offer can't pay.
    if (!fizzled && !wardOffer && promptPickedTargets) {
        for (const int index : std::as_const(targetedIdx)) {
            for (const Target &picked : linkTargets.value(index)) {
                Server_Card *subject = picked.card;
                Server_CardZone *subjectZone = subject ? subject->getZone() : nullptr;
                Server_Player *owner = subjectZone ? qobject_cast<Server_Player *>(subjectZone->getPlayer()) : nullptr;
                if (!subject || !subjectZone || !owner || subjectZone->getName() != QLatin1String(ZoneNames::TABLE) ||
                    owner == caster || owner->getConceded() || subject->isOfferedTrigger() ||
                    cantBeCountered(library, card)) {
                    continue;
                }
                for (const QString &keyword : combatKeywordsOf(library, subject)) {
                    QString cost;
                    if (!rules::wardCostOf(keyword, cost)) {
                        continue;
                    }
                    const rules::UnlessSpec wardSpec = rules::UnlessSpec::parse(
                        rules::ScriptAbility::parse(QStringLiteral("DB$ GainLife | UnlessCost$ %1").arg(cost)));
                    if (!wardSpec.isSupported() || !wardSpec.manaOnly()) {
                        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(subject),
                                               QStringLiteral("K:Ward"), QStringLiteral("Ward"),
                                               QStringLiteral("Ward cost %1").arg(cost), QStringLiteral("resolve"));
                        continue; // not paid inline; the spell resolves as before (logged)
                    }
                    EffectPlanContext wardContext;
                    wardContext.game = game;
                    wardContext.caster = caster;
                    wardContext.library = &library;
                    wardContext.spell = card;
                    wardContext.svars = &expandedSvars;
                    wardContext.readLibraryCards = &prompts.readLibraryCards;
                    wardContext.sourcePermanent = sourcePermanent;
                    wardContext.players = players;
                    wardContext.plannedAscend = spellAscends;
                    wardContext.targetCard = subject;
                    wardContext.targetController = owner;
                    rules::Cost owedCost;
                    QString costText;
                    bool owedFree = false;
                    if (!unlessOwed(wardSpec, cost, wardContext, owedCost, costText, owedFree)) {
                        return QStringLiteral("can't work out what Ward %1 costs; resolve it by hand").arg(cost);
                    }
                    bool paid = false;
                    if (owedFree) {
                        paid = true;
                    } else {
                        // Ask first, as the Ward offer does: an empty plan only means the server can't choose the
                        // payment (a short pool with untapped lands, a colour or hybrid choice, mana conversion),
                        // and then the payer pays by hand. CR 118.3 is for them to judge, not for the pool to.
                        PromptSpec spec =
                            twoOptionPrompt(PromptSpec::UnlessPay, caster->getPlayerId(),
                                            QStringLiteral("Pay %1, or %2 is countered (Ward of %3)?")
                                                .arg(costText, nameOf(card), nameOf(subject)),
                                            QStringLiteral("pay"), QStringLiteral("decline"),
                                            QStringLiteral("Pay %1").arg(costText), QStringLiteral("Don't pay"));
                        QStringList keys;
                        if (!ask(spec, keys)) {
                            return prompts.refusal; // empty when cursor->needed holds the question to ask
                        }
                        paid = keys.first() == QLatin1String("pay");
                    }
                    if (paid && !owedFree) {
                        // The pool is read after the answer: they may have paid or tapped mana meanwhile.
                        const rules::ManaPool poolNow = unlessPoolLeft.contains(caster->getPlayerId())
                                                            ? unlessPoolLeft.value(caster->getPlayerId())
                                                            : CostPayer::poolOf(caster);
                        const rules::ManaPool spend = unlessPayment(owedCost, poolNow, unlessConv(caster, library));
                        if (!spend.isEmpty()) {
                            if (!unlessPoolLeft.contains(caster->getPlayerId())) {
                                unlessPoolLeft.insert(caster->getPlayerId(), poolNow);
                            }
                            rules::ManaPool &pool = unlessPoolLeft[caster->getPlayerId()];
                            for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
                                pool.at(i) -= spend.at(i);
                            }
                            unlessPayments.append({caster, spend});
                        }
                    }
                    if (!paid) {
                        fizzled = true;
                        wardCountered = true;
                        break;
                    }
                }
                if (fizzled) {
                    break;
                }
            }
            if (fizzled) {
                break;
            }
        }
    }

    // COUNTER-UNLESS: "counter target spell unless its controller pays" (and any targeted link with UnlessPayer$
    // TargetedController): the controller of the target answers an UNLESS_PAY prompt now that the targets are read.
    // Paying drops the link (UnlessSwitched$: declining does); the rest of the spell still happens. A payer who has
    // left the game never pays. A link that takes no target of its own pays for the chain's latest target (the check
    // accepted it only when the parent took a lone one), so the walk tracks that latest set.
    QList<int> droppedSubIdx; // S3a2: UnlessResolveSubs$ links dropped; leave targetedIdx once its loop is done
    const int plannedLinks = int(supportedLinks.size());
    QList<Target> latestTargets;
    for (int index = 0; index < plannedLinks; ++index) {
        if (linkTargets.contains(index)) {
            latestTargets = linkTargets.value(index);
        }
        if (fizzled || wardOffer) {
            break;
        }
        const rules::ScriptAbility withUnless = supportedLinks.at(index);
        rules::UnlessSpec unless = rules::UnlessSpec::parse(withUnless, &expandedSvars);
        if (!unless.isSupported() || unless.payer != rules::UnlessSpec::Payer::Targeted) {
            continue;
        }
        if (unless.readsEarlierMemory) {
            continue; // planned late as a marker, once the earlier links have produced the remembered value
        }
        supportedLinks[index] = rules::UnlessSpec::stripped(withUnless);
        QList<Target> found = linkTargets.value(index);
        if (found.isEmpty() && !withUnless.has(QStringLiteral("ValidTgts"))) {
            found = latestTargets; // no target of its own: the parent link's latest target
        }
        if (found.isEmpty()) {
            continue; // no legal target left: the link does nothing anyway
        }
        if (found.size() != 1) {
            return QStringLiteral("each target's controller may pay for this effect; resolve it by hand");
        }
        const Target &paidFor = found.first();
        Server_Player *payer = paidFor.card ? paidFor.controller : paidFor.player;
        if (!payer) {
            return QStringLiteral("can't tell who may pay for this effect; resolve it by hand");
        }
        const int question = unlessQuestions++;
        bool paid = false;
        if (!payer->getConceded()) {
            EffectPlanContext unlessContext;
            unlessContext.game = game;
            unlessContext.caster = caster;
            unlessContext.library = &library;
            unlessContext.spell = card;
            unlessContext.svars = &expandedSvars;
            unlessContext.remembered = &expansionRemembered;
            unlessContext.readLibraryCards = &prompts.readLibraryCards;
            unlessContext.sourcePermanent = sourcePermanent;
            unlessContext.triggeredCard =
                card->isOfferedTrigger() && !wardOffer ? card->getOfferedEventCard() : nullptr;
            unlessContext.triggeredSpell =
                card->isOfferedTrigger() && !wardOffer ? card->getOfferedEventSpell() : nullptr;
            unlessContext.players = players;
            unlessContext.plannedAscend = spellAscends;
            unlessContext.targetPlayer = paidFor.player;
            unlessContext.targetCard = paidFor.card;
            unlessContext.targetController = paidFor.controller;
            if (unless.hasPart) {
                // L1d: an amount named by an SVar (`DamageYou<X>`) is worked out now, from the read targets.
                const auto resolveAmount = [&](rules::CostPart &each) {
                    int amount = 0;
                    if (!rules::UnlessSpec::isVariableAmount(each)) {
                        return true;
                    }
                    if (!effectsupport::evalAmount(each.amountText, unlessContext, &amount)) {
                        return false;
                    }
                    each.amount = qMax(0, amount);
                    return true;
                };
                bool known = resolveAmount(unless.part);
                for (rules::CostPart &each : unless.extraParts) {
                    known = known && resolveAmount(each);
                }
                if (!known) {
                    return QStringLiteral("can't work out what the payer owes (UnlessCost$ %1); resolve it by hand")
                        .arg(withUnless.param(QStringLiteral("UnlessCost")).trimmed());
                }
            }
            rules::Cost owedCost;
            QString costText;
            bool owedFree = false;
            bool owedUnpayable = false;
            bool hiddenPrice = false;
            if (!unlessOwed(unless, withUnless.param(QStringLiteral("UnlessCost")).trimmed(), unlessContext, owedCost,
                            costText, owedFree, 0, &owedUnpayable, &hiddenPrice)) {
                return QStringLiteral("can't work out what the payer owes (UnlessCost$ %1); resolve it by hand")
                    .arg(withUnless.param(QStringLiteral("UnlessCost")).trimmed());
            }
            const QString what = paidFor.card ? nameOf(paidFor.card) : payer->getPlayerName();
            QString promptText;
            if (withUnless.api == QLatin1String("Counter")) {
                promptText = unless.switched
                                 ? QStringLiteral("Pay %1 to have %2 countered (%3)?").arg(costText, what, nameOf(card))
                                 : QStringLiteral("Pay %1, or %2 is countered (%3)?").arg(costText, what, nameOf(card));
            } else {
                promptText =
                    unless.switched
                        ? QStringLiteral("Pay %1 to get the effect of %2 on %3?").arg(costText, nameOf(card), what)
                        : QStringLiteral("Pay %1, or the effect of %2 happens to %3?")
                              .arg(costText, nameOf(card), what);
            }
            PromptSpec spec = twoOptionPrompt(PromptSpec::UnlessPay, payer->getPlayerId(), promptText,
                                              QStringLiteral("pay"), QStringLiteral("decline"),
                                              QStringLiteral("Pay %1").arg(costText), QStringLiteral("Don't pay"));
            spec.hidesAmounts = hiddenPrice;
            QStringList keys;
            if (owedUnpayable) {
                keys = QStringList{QStringLiteral("decline")}; // the priced card has no cost: it can't be paid
            } else if (owedFree || (unless.hasPart && !unless.hasMana && unless.paymentLinks().isEmpty() &&
                                    !unlessPricesOwnMana(unless))) {
                keys = QStringList{QStringLiteral("pay")}; // nothing is owed: no question, the payer has paid
                owedFree = true;
            } else if (unless.hasPart &&
                       !unlessPartPayable(unless, library, payer, caster, sourcePermanent, offerEvent)) {
                recordTriggeredSourceGap(unless, payer);
                keys = QStringList{QStringLiteral("decline")}; // L1c: they can't pay it (rule 118.3): nothing asked
            } else if (!ask(spec, keys)) {
                return prompts.refusal; // empty when cursor->needed holds the question to ask
            }
            paid = keys.first() == QLatin1String("pay");
            // The mana first: a payer who can't pay it all pays none of the other parts.
            if (paid && !owedFree && !takeUnlessMana(spec, owedCost, costText, payer, question, true, keys, paid)) {
                return prompts.refusal;
            }
            if (paid && unless.hasPart) {
                // L1c: the targeted payer's own sacrifices, picked by them, run as links after the planned ones so
                // the whole cost undoes with the effect.
                for (const rules::ScriptAbility &payment : unless.paymentLinks(payer->getPlayerId())) {
                    skippedTargetedBefore.append(false);
                    linkGates.append(payment);
                    supportedLinks.append(payment);
                }
            }
        }
        if (unless.switched ? !paid : paid) {
            unlessRememberDamaged =
                unlessRememberDamaged ||
                withUnless.param(QStringLiteral("RememberDamaged")).trimmed() == QLatin1String("True");
            if (withUnless.has(QStringLiteral("ValidTgts")) && withUnless.api != QLatin1String("StoreSVar")) {
                linkTargets[index].clear(); // the link is skipped like one whose targets all became illegal
            } else {
                // A link with no target of its own is skipped by making it an explicit no-op. A StoreSVar keeps its
                // target on the no-op: it only writes an SVar, and its sub-link (`Defined$ Targeted`) still reads the
                // arrow (Rhystic Lightning pays {2} and takes 2, not 0).
                const rules::ScriptAbility none =
                    rules::ScriptAbility::parse(withUnless.has(QStringLiteral("ValidTgts"))
                                                    ? QStringLiteral("DB$ Nothing | ValidTgts$ %1")
                                                          .arg(withUnless.param(QStringLiteral("ValidTgts")))
                                                    : QStringLiteral("DB$ Nothing"));
                supportedLinks[index] = none;
                linkGates[index] = none;
                resolvesegment::dropLateLinkAt(supportedLate, index);
            }
            choiceResolvedToNoOp = true;
        }
        if (!unless.subsRunWhen(paid)) {
            // S3a2: UnlessResolveSubs$: the SubAbility$ links planned behind this link do not happen after this answer.
            for (const auto &[owner, first, count] : std::as_const(unlessSubRanges)) {
                for (int sub = first; owner == index && sub < first + count && sub < int(supportedLinks.size());
                     ++sub) {
                    const rules::ScriptAbility none = rules::ScriptAbility::parse(QStringLiteral("DB$ Nothing"));
                    supportedLinks[sub] = none;
                    linkGates[sub] = none;
                    resolvesegment::dropLateLinkAt(supportedLate, sub);
                    linkTargets.remove(sub);
                    droppedSubIdx.append(sub);
                }
            }
        }
    }
    for (const int sub : std::as_const(droppedSubIdx)) {
        targetedIdx.removeAll(sub);
    }

    // T8-RADIANCE: one spread for every API, before any effect reads its targets (the later links that name them
    // through ParentTarget see the spread set too).
    for (auto it = linkTargets.begin(); it != linkTargets.end(); ++it) {
        if (it.key() >= int(supportedLinks.size())) {
            continue;
        }
        const rules::ScriptAbility &radiant = supportedLinks.at(it.key());
        if (!radiant.has(QStringLiteral("ValidTgts")) ||
            radiant.param(QStringLiteral("Radiance")).trimmed() != QLatin1String("True") || it.value().isEmpty()) {
            continue;
        }
        const QString why =
            spreadRadiance(library, caster, sourcePermanent ? sourcePermanent : card, radiant, players, it.value());
        if (!why.isEmpty()) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, radiant.api, why,
                                   QStringLiteral("resolve"));
            return why;
        }
    }

    SegmentContext seg{game,
                       caster,
                       library,
                       card,
                       stack,
                       faceName,
                       face,
                       choice.face,
                       choice.script ? choice.script->alternateMode : QString(),
                       syntheticInitiativeOffer,
                       sourcePermanent,
                       firstLink,
                       players,
                       support,
                       fullReasons,
                       wardOffer,
                       wardedSpell,
                       auraSpell,
                       charmModeChosen,
                       typeCyclingOffer,
                       spellAscends,
                       readAheadChapter,
                       resolvedLimitPlayerId,
                       resolvedLimitZone,
                       resolvedLimitCardId,
                       resolvedLimitKey,
                       std::move(supportedLinks),
                       std::move(linkGates),
                       std::move(linkTargets),
                       std::move(skippedTargetedBefore),
                       std::move(droppedTargets),
                       std::move(branchTags),
                       std::move(repeatPass),
                       std::move(repeatPassCards),
                       std::move(repeatPassImprinted),
                       std::move(repeatPassClear),
                       std::move(repeatPassPlayers),
                       std::move(repeatLoopGates),
                       std::move(branchGates),
                       std::move(unlessPayments),
                       std::move(skippedWarnings)};
    seg.unlessPoolLeft = unlessPoolLeft;
    seg.unlessGraveTaken = expansion.unlessGraveTaken;
    seg.unlessQuestions = unlessQuestions;
    seg.rollsPlanned = expansion.rollsPlanned;
    seg.offersPlanned = expansion.offersPlanned;
    seg.randomCharmsPlanned = expansion.randomCharmsPlanned;
    seg.lateLinks = std::move(supportedLate);
    seg.chosenPlayer = chosenPlayer;
    seg.playerWasChosen = playerWasChosen;
    seg.playerPickedHere = playerPickedHere;
    seg.choiceResolvedToNoOp = choiceResolvedToNoOp;
    seg.fizzled = fizzled;
    seg.wardCountered = wardCountered;
    seg.conditionLapsed = conditionLapsed;
    seg.remembered.cards = delayedCards;
    seg.remembered.voteCounts = delayedVoteCounts;
    seg.remembered.votedAll = delayedVotedAll;
    seg.remembered.produced = delayedRemembers;
    seg.remembered.amount = delayedAmount;
    seg.remembered.chosenNumber = delayedChosenNumber;
    // A Remember producer behind an Optional$ "may" leaves its memory known when declined: the cards stay as they
    // were (empty when none), and a number keeps its earlier value or is 0.
    if (optionalRememberCards) {
        seg.remembered.produced = true;
    }
    if (optionalRememberAmount) {
        seg.remembered.produced = true;
        if (!seg.remembered.amount) {
            seg.remembered.amount = 0;
        }
    }
    // DR2j: the players and chosen cards a reflexive trigger carried, read by later links as `Remembered` /
    // `ChosenCard`.
    for (const int id : std::as_const(delayedPlayers)) {
        if (Server_Player *p = effecthandlers::findLivePlayer(game, id)) {
            seg.remembered.players.append(p);
        }
    }
    seg.remembered.playersProduced = !delayedPlayers.isEmpty() || castRemembersPlayers;
    // The players a ChoosePlayer link with RememberChosen$ picked while the chain expanded.
    for (Server_Player *p : std::as_const(expansionRemembered.players)) {
        if (!seg.remembered.players.contains(p)) {
            seg.remembered.players.append(p);
        }
    }
    seg.remembered.playersProduced = seg.remembered.playersProduced || expansionRemembered.playersProduced;
    seg.remembered.damageSkipped = unlessRememberDamaged;
    seg.remembered.chosen = delayedChosen;
    seg.remembered.chosenProduced = !delayedChosen.isEmpty();
    seg.definedRefusal = definedRefusal;
    seg.hasCursor = (cursor != nullptr);
    seg.retireOfferedEffect = retireOfferedEffect;
    seg.splicedSvars = splicedSvars;
    seg.bargainedBefore = bargainedBefore;
    seg.teamworkBefore = teamworkBefore;
    seg.optionalCostBefore = optionalCostBefore;
    seg.xPaidBefore = xPaidBefore;
    seg.deferredNotes = std::move(expansion.deferredNotes); // #4646: they run when the segment commits
    evalScope.reset();
    const QString result = runResolveSegment(seg, ges, recordOut, warningOut, prompts);
    bargainedCommitted = seg.bargainedCommitted;
    return result;
}

void runEndStepDuties(Server_Game *game, GameEventStorage &ges, DutyMoment moment)
{
    // TOKEN-ATEOT: what is due at this moment. A permanent that is no longer the object the duty names (it left the
    // battlefield and came back, or the move was undone) is skipped; the duty is spent either way. It is looked for on
    // every battlefield: a change of controller does not end the duty (CR 603.7c), and the card goes to its owner.
    const rules::CardScriptLibrary *library =
        game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    // One undoable record for the whole moment (like state-based actions): undo puts each permanent back, state and
    // duty included.
    ResolveRecord record;
    record.noSpell = true;
    record.spellName = moment == DutyMoment::EndOfCombat ? QStringLiteral("End of combat")
                       : moment == DutyMoment::Upkeep    ? QStringLiteral("Upkeep")
                       : moment == DutyMoment::TurnEnded ? QStringLiteral("End of turn")
                                                         : QStringLiteral("End step");
    ResolveUndoStep undoStep;
    undoStep.kind = ResolveUndoStep::LeaveBattlefield;
    QVariantList dutyData;
    const auto skipped = [&](const EndStepDuty &duty, const Server_Card *permanent, const QString &why) {
        gaplog::noteResolveGap(game, QStringLiteral("partial:step-skipped"), duty.source, {}, QStringLiteral("AtEOT"),
                               why, QStringLiteral("duty"));
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
        notice.set_card_name(nameOf(permanent).toStdString());
        notice.set_value(0);
        notice.set_reason(
            QStringLiteral("%1 was not dealt with: %2; do it by hand").arg(nameOf(permanent), why).toStdString());
        game->enqueueRefusal(notice, permanent->getZone() ? permanent->getZone()->getPlayer()->getPlayerId() : -1,
                             permanent, ges);
    };
    const int dutyMoment = game->lastMomentId(); // Server_Game::runDuties noted it
    QList<QPair<ResolveDetachedAttachment, QPointer<Server_Card>>> pendingDetached;
    for (const EndStepDuty &duty : game->takeDueEndStepDuties(moment)) {
        Server_Player *controller = nullptr;
        Server_Card *token = game->endStepDutyCard(duty, &controller);
        if (!token || !controller || !library) {
            continue;
        }
        const auto recordDuty = [&](int dutyControllerId, int oldCardId) {
            dutyData.append(QVariantMap{{QStringLiteral("player"), dutyControllerId},
                                        {QStringLiteral("card"), oldCardId},
                                        {QStringLiteral("action"), duty.action},
                                        {QStringLiteral("condition"), duty.condition},
                                        {QStringLiteral("conditionPlayer"), duty.conditionSourcePlayerId},
                                        {QStringLiteral("conditionCard"), duty.conditionSourceCardId},
                                        {QStringLiteral("conditionZc"), duty.conditionSourceZoneChanges},
                                        {QStringLiteral("source"), duty.source},
                                        {QStringLiteral("creator"), duty.creatorId},
                                        {QStringLiteral("made"), duty.madeInEndStep}});
            record.casterPlayerId = dutyControllerId;
        };
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        if (duty.action == int(rules::TokenEffect::EndStep::RemoveP1P1Counters) ||
            duty.action == int(rules::TokenEffect::EndStep::RemoveM1M1Counters)) {
            // RemovePhase$ End of Turn: the counters the put gave come off again (at most what is left).
            const QString kind = duty.action == int(rules::TokenEffect::EndStep::RemoveP1P1Counters)
                                     ? QStringLiteral("+1/+1")
                                     : QStringLiteral("-1/-1");
            const int counterId = token->counterIdForType(kind);
            const int before = counterId >= 0 ? token->getCounter(counterId) : 0;
            const int removed = qMin(before, duty.conditionSourceZoneChanges);
            if (removed > 0) {
                (void)mutators::setCardCounterByType(ges, controller->getPlayerId(), table, token, kind,
                                                     before - removed);
            }
            const int actual = before - (counterId >= 0 ? token->getCounter(counterId) : 0);
            if (actual > 0) {
                ResolveUndoStep counterUndo;
                counterUndo.kind = ResolveUndoStep::CardCounter;
                counterUndo.playerId = controller->getPlayerId();
                counterUndo.cardId = token->getId();
                counterUndo.counterId = counterId;
                counterUndo.counterType = Server_Card::normalizeCounterType(kind);
                counterUndo.delta = -actual;
                record.steps.append(counterUndo);
            }
            recordDuty(controller->getPlayerId(), token->getId()); // spent; undo gives it back with the counters
            continue;
        }
        const EndStepDuty::What what = duty.what();
        // AtEOTCondition$: the action is done only while the condition holds as the step begins ("... unless ...").
        // The duty is spent either way.
        if (duty.condition == int(rules::TokenEffect::EndStepCondition::NoCitysBlessing)) {
            if (game->hasCitysBlessing(duty.creatorId)) {
                recordDuty(controller->getPlayerId(), token->getId()); // spent; undo gives it back
                continue;
            }
        } else if (duty.condition == int(rules::TokenEffect::EndStepCondition::SourceNotRingBearer)) {
            Server_Player *sourceOwner = findLivePlayer(game, duty.conditionSourcePlayerId);
            Server_CardZone *sourceTable = sourceOwner ? sourceOwner->getZones().value(ZoneNames::TABLE) : nullptr;
            const Server_Card *source = sourceTable ? sourceTable->getCard(duty.conditionSourceCardId) : nullptr;
            // A source that left the battlefield, came back as a new object or changed control is no longer this
            // player's Ring-bearer (CR 400.7, CR 701.54c), so the action is done.
            if (source && source->getZoneChanges() == duty.conditionSourceZoneChanges &&
                duty.conditionSourcePlayerId == duty.creatorId && source->isRingBearer()) {
                recordDuty(controller->getPlayerId(), token->getId());
                continue;
            }
        } else if (duty.condition != 0) {
            skipped(duty, token, QStringLiteral("its end-step condition is not one the server reads"));
            continue;
        }
        if (what == EndStepDuty::What::Sacrifice && duty.creatorId != controller->getPlayerId()) {
            // CR 701.21a: a player can only sacrifice what they control.
            skipped(duty, token, QStringLiteral("its maker no longer controls it"));
            continue;
        }
        if (what == EndStepDuty::What::Destroy) {
            // Rule 702.12: an indestructible permanent is not destroyed.
            const rules::CardFacts facts = serverrules::factsOf(*library, token, true, false);
            if (facts.keywordsKnown && facts.keywords.contains(QStringLiteral("Indestructible"))) {
                continue;
            }
            // Its own "if it would be destroyed, regenerate it" replacement applies here too: this move bypasses
            // the Destroy handler, so never destroy it silently (the duty is spent, the regeneration is manual).
            const rules::CardFace *face = token->getFaceDown() ? nullptr : serverrules::faceOf(*library, token);
            if (face && rules::ReplacementSpec::hasSelfRegeneration(*face)) {
                skipped(duty, token, QStringLiteral("it would regenerate"));
                continue;
            }
        }
        Server_Player *owner = nullptr;
        if (const QString reason = findOwner(game, token, controller, owner); !reason.isEmpty()) {
            skipped(duty, token, reason);
            continue;
        }
        if (token->isCommander() && what != EndStepDuty::What::Exile) {
            skipped(duty, token, QStringLiteral("it is a commander and may go to the command zone"));
            continue;
        }
        const QString forgeDestination = what == EndStepDuty::What::Exile          ? QStringLiteral("Exile")
                                         : what == EndStepDuty::What::ReturnToHand ? QStringLiteral("Hand")
                                                                                   : QStringLiteral("Graveyard");
        effectsupport::AutomatedMoveOptions moveOptions;
        moveOptions.sacrifice = what == EndStepDuty::What::Sacrifice;
        moveOptions.causePlayer = findLivePlayer(game, duty.creatorId);
        if (!moveOptions.causePlayer) {
            moveOptions.causePlayer = controller;
        }
        moveOptions.causeControllerId = duty.creatorId;
        moveOptions.causeTriggered = true; // an end-step duty is a delayed triggered ability
        moveOptions.causeTriggeredKnown = true;
        const effectsupport::AutomatedMoveResult move =
            effectsupport::automatedMove(*library, serverrules::livePlayers(game), token, controller, owner,
                                         QStringLiteral("Battlefield"), forgeDestination, moveOptions);
        if (!move.refusal.isEmpty()) {
            skipped(duty, token, move.refusal);
            continue;
        }
        if (move.verdict.blocker) {
            skipped(duty, token, QStringLiteral("%1 changes where cards go").arg(move.verdict.blocker->getName()));
            continue;
        }
        const effectsupport::MoveVerdict &verdict = move.verdict;
        QString destination = what == EndStepDuty::What::Exile          ? QString(ZoneNames::EXILE)
                              : what == EndStepDuty::What::ReturnToHand ? QString(ZoneNames::HAND)
                                                                        : QString(ZoneNames::GRAVE);
        int destinationX = 0;
        if (verdict.redirector) {
            destination = verdict.zone;
            destinationX = verdict.libraryPosition;
        }
        if (what == EndStepDuty::What::Sacrifice) {
            serverrules::noteSacrifice(game, controller, token);
        }
        const int controllerId = controller->getPlayerId();
        const int oldId = token->getId();
        undoStep.leftBattlefield.append(
            snapshotCard(token, controllerId, owner->getPlayerId(), destination, destinationX));
        for (Server_Card *attached : token->getAttachedCards()) {
            if (attached->getZone() && attached->getZone()->getPlayer()) {
                pendingDetached.append({{attached->getZone()->getPlayer()->getPlayerId(), attached->getId(),
                                         controllerId, oldId, attached->isBestowed()},
                                        attached});
            }
        }
        {
            // #2269: an `AtEOT$ Destroy` duty destroys the permanent (Mode$ Destroyed); a sacrifice or exile does not.
            const Server_Game::DestroyScope destroying(game, what == EndStepDuty::What::Destroy);
            effectsupport::leaveBattlefield(ges, controller, owner, {token}, destination, destinationX);
        }
        if (!undoStep.leftBattlefield.last().wasToken) {
            undoStep.leftBattlefield.last().movedCardId = token->getId();
        }
        recordDuty(controllerId, oldId);
    }
    // An attachment that stayed on the battlefield when its host left is put back on it by undo (as moveDying does);
    // one that left in the same step is restored from leftBattlefield itself.
    for (const auto &entry : pendingDetached) {
        const Server_Card *attached = entry.second;
        if (attached && attached->getZone() && attached->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
            undoStep.detachedAttachments.append(entry.first);
        }
    }
    if (!dutyData.isEmpty()) {
        undoStep.data.insert(QStringLiteral("duties"), dutyData);
        undoStep.data.insert(QStringLiteral("moment"), dutyMoment);
        record.steps.append(undoStep);
        game->pushResolveRecord(record);
    }
    if (!undoStep.leftBattlefield.isEmpty()) {
        if (CombatAdvance *advance = game->activeCombatAdvance(); advance && advance->blockedBy.isEmpty()) {
            advance->blockedBy =
                QStringLiteral("a delayed trigger of the step change moved a permanent"); // COMBAT-UNDO
        }
        game->offerTriggers(ges); // dies / leaves triggers of what just left
    }
}
