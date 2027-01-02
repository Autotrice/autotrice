#include "../../server_response_containers.h"
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_card_snapshot.h"
#include "../effect_support_token_planner.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_combat.h"
#include "../server_game.h"
#include "../server_keyword_statics.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "resolve_arms.h"

#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/link_specs/pump_link_spec.h>
#include <libcockatrice/rules/link_specs/resolve_segment_link_spec.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/rules_primitives.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/valid_selector.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using effectsupport::moveCards;
using serverrules::factsOf;

namespace resolvearms
{

// Pump and PumpAll: until-end-of-turn buffs on the chosen or defined permanents.
QString planPumpArm(PlanArmContext &arm,
                    const rules::ScriptAbility &link,
                    const QString &api,
                    bool targeted,
                    ArmOutcome &outcome)
{
    const rules::PumpLinkSpec linkSpec{link};
    const rules::CardScriptLibrary &library = arm.library;
    Server_Card *card = arm.card;
    Server_Player *caster = arm.caster;
    Server_Card *sourcePermanent = arm.sourcePermanent;
    const QList<Server_Player *> &players = arm.players;
    const EffectPlanContext &handlerContext = arm.handlerContext;
    const Target &target = arm.target;
    const QList<Target> &allTargets = arm.allTargets;
    const int &tokensPlanned = arm.tokensPlanned;
    const auto &plannedTokenFacts = arm.plannedTokenFacts;
    QList<Step> &steps = arm.steps;
    int &supportedEffects = arm.supportedEffects;
    outcome = ArmOutcome::Return;
    EndOfTurnBuff proto;
    // A counted amount (+X) sees the tokens earlier Token links plan (EffectPlanContext::plannedTokenFacts).
    // Tokens some other link makes (a copy, a played token) aren't modelled, so after those the count would
    // be read without them and the pump would silently do nothing: the resolve is left to the player.
    auto failOrSkipPump = [&](const QString &reason) -> QString {
        if (supportedEffects > 0) {
            arm.skippedWarnings.append(
                QStringLiteral("Pump: could not work out power or toughness from the board; apply by hand"));
            outcome = ArmOutcome::Continue;
            return {};
        }
        return reason;
    };
    if (tokensPlanned > plannedTokenFacts.size()) {
        bool literal = true;
        for (const char *key : {"NumAtt", "NumDef"}) {
            linkSpec.named(QString::fromLatin1(key), QStringLiteral("0")).trimmed().toInt(&literal);
            if (!literal) {
                break;
            }
        }
        if (!literal) {
            return failOrSkipPump(
                QStringLiteral("a pump counted from the board after a link that creates tokens: resolve it by hand"));
        }
    }
    // EXPR-COUNT-2: `NumAtt$ Double` / `NumDef$ Double` ("double its power"): each subject gets +X where X is its own
    // power (toughness) as the pump resolves, worked out per card below (Pump and PumpAll).
    // `Triple` is the same with two more copies of the stat added (Tifa's Limit Break).
    const auto statMultiple = [&link](const char *key) {
        const QString word = rules::PumpLinkSpec(link).named(QString::fromLatin1(key)).trimmed();
        return word == QLatin1String("Double") ? 1 : (word == QLatin1String("Triple") ? 2 : 0);
    };
    const int attMultiple = statMultiple("NumAtt");
    const int defMultiple = statMultiple("NumDef");
    const bool doubleAtt = attMultiple > 0;
    const bool doubleDef = defMultiple > 0;
    if ((!doubleAtt && !effectsupport::amountOf(link, QStringLiteral("NumAtt"), handlerContext, &proto.addPower,
                                                QStringLiteral("0"))) ||
        (!doubleDef && !effectsupport::amountOf(link, QStringLiteral("NumDef"), handlerContext, &proto.addToughness,
                                                QStringLiteral("0")))) {
        return failOrSkipPump(
            QStringLiteral("this spell has no power or toughness amount the server can work out; resolve it by hand"));
    }
    // CR 608.2c: a pump whose amount works out to 0 is a legal no-op, still a resolved effect. Only an amount
    // the server cannot read refuses above.
    const bool knownZeroAmount = !doubleAtt && !doubleDef && proto.addPower == 0 && proto.addToughness == 0;
    proto.addKeywords = rules::pumpKeywords(linkSpec.kw());
    // PLAYER-PROTECTION-FROM-PLAYER: `Protection:Player.PlayerUID_ChosenPlayerUID` names its player in `DefinedKW$`
    // (ChosenPlayer, TargetedPlayer); store the resolved player's id so protection reads that player's permanents.
    for (QString &keyword : proto.addKeywords) {
        if (!rules::isChosenPlayerProtection(keyword) || !linkSpec.hasDefinedKW()) {
            continue;
        }
        QList<Server_Player *> named;
        if (const QString reason =
                definedresolver::resolvePlayers(rules::PlayerSpec::parse(linkSpec.definedKW()), handlerContext, named);
            !reason.isEmpty()) {
            return reason;
        }
        if (named.size() != 1) {
            return QStringLiteral("this pump names no single player to protect from; resolve it by hand");
        }
        keyword = rules::playerProtectionKeyword(named.first()->getPlayerId());
    }
    // SHARED-KEYWORDS: `SharedKeywordsZone$ | SharedRestrictions$` ("creatures you control gain flying if a creature
    // you control has flying"): only the KW$ names some card in those zones matching the restriction has are given. The
    // same helper reads it as the Continuous grants do.
    bool sharedFiltered = false;
    if (linkSpec.hasSharedKeywordsZone()) {
        const rules::SharedKeywordSpec shared = rules::SharedKeywordSpec::parse(link);
        if (!shared.unsupported.isEmpty() || !handlerContext.game) {
            return QStringLiteral("this pump shares keywords the server can't read; resolve it by hand");
        }
        QStringList kept;
        for (const QString &name : rules::splitTrimmed(linkSpec.kw(), QLatin1Char('&'))) {
            const rules::Match has = sharedKeywordAmong(
                handlerContext.game, library, shared.zones, shared.restrictions, caster, sourcePermanent, name,
                handlerContext.remembered ? &handlerContext.remembered->cards : nullptr);
            if (has == rules::Match::Unknown) {
                return QStringLiteral("can't tell which keywords are shared; resolve it by hand");
            }
            if (has != rules::Match::Yes) {
                continue;
            }
            if (name == QLatin1String("Protection") || name == QLatin1String("Landwalk")) {
                return QStringLiteral("a shared %1 names its own quality; resolve it by hand").arg(name);
            }
            for (const QString &keyword : rules::pumpKeywords(name)) {
                if (!kept.contains(keyword)) {
                    kept.append(keyword);
                }
            }
        }
        proto.addKeywords = kept;
        sharedFiltered = true;
    }
    // COMBAT-REQS: `CanBlockAny$ True` lifts the one-blocker limit for the turn; blockCapacity reads the buff.
    proto.canBlockAny = linkSpec.canBlockAny().trimmed() == QLatin1String("True");
    proto.canBlockExtra = qMax(0, linkSpec.canBlockAmount().trimmed().toInt());
    if (const QString choice = linkSpec.kwChoice().trimmed(); !choice.isEmpty()) {
        // PUMP-PARAMS: `KWChoice$ Flying,Deathtouch`: the ability's controller picks one keyword as it resolves, and
        // every subject gains that one. The answer is part of the plan, so undo and a replayed resolve see the same
        // pick.
        const QStringList options = rules::pumpKeywords(QString(choice).replace(QLatin1Char(','), QLatin1Char('&')));
        if (options.isEmpty() || !handlerContext.ask) {
            return QStringLiteral("this ability grants a keyword of your choice; choose and apply it by hand");
        }
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickMode;
        prompt.min = 1;
        prompt.max = 1;
        prompt.text = QStringLiteral("Choose a keyword to grant (%1)").arg(nameOf(card));
        for (const QString &keyword : options) {
            PromptOption option;
            option.key = keyword;
            option.label = keyword;
            prompt.options.append(option);
        }
        QStringList keys;
        if (!handlerContext.ask(prompt, keys)) {
            return {}; // the question is pending (or refused); outcome stays Return and nothing has changed
        }
        const QString picked = keys.value(0);
        if (!options.contains(picked)) {
            return QStringLiteral("no keyword was chosen; apply it by hand");
        }
        if (!proto.addKeywords.contains(picked)) {
            proto.addKeywords.append(picked);
        }
    }
    // PUMP-HIDDEN-KW: "doesn't untap during its controller's next untap step" is a mark on the card, not a buff.
    const bool noUntap = proto.addKeywords.removeAll(QString::fromLatin1(rules::kPumpNoUntap)) > 0;
    // LEAVE-BATTLEFIELD: "if it would leave the battlefield, exile it instead" (a temporary reanimation's rider)
    // rides the buff's exileIfLeaves flag, read by effectsupport::exiledIfLeaves.
    if (linkSpec.leaveBattlefield().trimmed() == QLatin1String("Exile")) {
        proto.exileIfLeaves = true;
    }
    bool hasBuff = proto.addPower != 0 || proto.addToughness != 0 || !proto.addKeywords.isEmpty() ||
                   proto.exileIfLeaves || proto.canBlockAny || proto.canBlockExtra > 0;
    proto.sourceName = nameOf(card);
    bool durationOver = false; // PUMP-DURATIONS: a "for as long as" condition already false: nothing is given
    {
        // DURATIONS-PUMP: `Duration$ Permanent` is never undone; `UntilYourNextTurn` lapses when the
        // controller's next turn begins (Server_Game::sweepDurations).
        const QString duration = linkSpec.duration().trimmed();
        if (duration == QLatin1String("Permanent") || duration == QLatin1String("Perpetual")) {
            proto.duration = duration == QLatin1String("Perpetual")
                                 ? serverrules::Duration{.kind = serverrules::Duration::Kind::Perpetual}
                                 : serverrules::Duration::permanent();
        } else if (duration == QLatin1String("UntilHostLeavesPlayOrEOT")) {
            // W24: lapses at end of turn (not permanent), or sooner when the source leaves the battlefield.
            if (!sourcePermanent || !handlerContext.game) {
                return QStringLiteral("this pump lasts only while its source does; apply it by hand");
            }
            proto.duration.sourceKey = sourcePermanent->getSerial();
            proto.duration.sourceZoneChanges = sourcePermanent->getZoneChanges();
            durationOver = !handlerContext.game->buffs().buffSourceHolds(proto);
        } else if (duration == QLatin1String("UntilYourNextTurn") || duration == QLatin1String("UntilYourNextUpkeep")) {
            // UntilYourNextUpkeep ends at the untap step, which only precedes the upkeep (no priority between).
            if (!caster) {
                return QStringLiteral("nobody controls this pump; apply it by hand");
            }
            proto.duration = serverrules::Duration::untilTurnOf(caster->getPlayerId());
        } else if (duration == QLatin1String("UntilEndOfCombat")) {
            proto.duration = serverrules::Duration::endOfCombat();
        } else if (duration == QLatin1String("UntilUntaps") || duration == QLatin1String("AsLongAsControl") ||
                   duration == QLatin1String("AsLongAsInPlay")) {
            // PUMP-DURATIONS: tied to the source permanent. CR 611.2b: if the condition is already false as the
            // ability resolves, the effect does nothing.
            if (!sourcePermanent || !caster || !handlerContext.game) {
                return QStringLiteral("this pump lasts only while its source does; apply it by hand");
            }
            proto.duration = serverrules::Duration::permanent();
            proto.duration.sourceKey = sourcePermanent->getSerial();
            proto.duration.sourceZoneChanges = sourcePermanent->getZoneChanges();
            proto.duration.sourceTapped = duration == QLatin1String("UntilUntaps");
            if (duration == QLatin1String("AsLongAsControl")) {
                proto.duration.sourceController = caster->getPlayerId();
            }
            durationOver = !handlerContext.game->buffs().buffSourceHolds(proto);
            if (durationOver) {
                // Said out loud: a tap cost paid late by hand would otherwise look like a lost pump.
                arm.skippedWarnings.append(
                    QStringLiteral("Pump: %1 no longer meets the duration, so nothing is given").arg(proto.sourceName));
            }
        }
    }
    // PUMP-TAIL: `AtEOT$` exiles, sacrifices or destroys the pumped permanents at the beginning of the next end step.
    // Carried in Step::amount (unused by a Pump step) as a rules::TokenEffect::EndStep value, 0 for nothing.
    int endStepAction = 0;
    if (const QString atEot = linkSpec.atEOT().trimmed(); !atEot.isEmpty()) {
        endStepAction = int(rules::TokenEffect::endStepFromName(atEot));
        if (endStepAction == 0) {
            return QStringLiteral("this pump ends with an effect the server does not run; resolve it by hand");
        }
        if (knownZeroAmount && !hasBuff) {
            // A +0/+0 pump would plan no buff, and the duty needs the pumped permanents: leave this edge to the player.
            return QStringLiteral("this pump changes nothing but still has an end-step action; resolve it by hand");
        }
    }
    // PUMP-PERPETUAL: the buff is tied to the card object, so PumpZone$ may name cards off the battlefield.
    const bool perpetual = linkSpec.duration().trimmed() == QLatin1String("Perpetual");
    QStringList pumpZones;
    for (const QString &zone : rules::splitTrimmed(linkSpec.pumpZone(), QLatin1Char(','))) {
        const QString named =
            rules::forgeZoneToServerZoneIn(zone, {"Battlefield", "Hand", "Graveyard", "Exile", "Library", "Stack"});
        if (!named.isEmpty()) {
            pumpZones.append(named);
        } else if (zone == QLatin1String("All")) {
            // M5c: every zone a card can be pumped in, each once.
            for (const char *every : {ZoneNames::TABLE, ZoneNames::HAND, ZoneNames::GRAVE, ZoneNames::EXILE,
                                      ZoneNames::DECK, ZoneNames::STACK, ZoneNames::COMMAND}) {
                if (!pumpZones.contains(QLatin1String(every))) {
                    pumpZones.append(QLatin1String(every));
                }
            }
        } else {
            return QStringLiteral("this pump works in a zone the server does not pump; apply it by hand");
        }
    }
    if (pumpZones.isEmpty()) {
        pumpZones.append(QLatin1String(ZoneNames::TABLE));
    }
    // PUMP-ZONE-FORMS: only a perpetual pump follows a card in a hand, graveyard, library or exile. Any other duration
    // (including Permanent) ends as the card changes zone (CR 400.7), and the server reads no pump off the battlefield,
    // so there is nothing to record for it.
    bool skippedOffBattlefield = false;
    bool offBattlefieldSubject = false;
    Server_Card *aimedSubject = nullptr; // the card the current buff is aimed at (RememberPumped)
    // Points the buff at @p subject, held by @p holder.
    auto aim = [&](Server_Card *subject, Server_Player *holder) {
        aimedSubject = subject;
        proto.targetPlayerId = holder->getPlayerId();
        const Server_CardZone *zone = subject->getZone();
        // A card the earlier link is putting onto the battlefield is still in its old zone while this plans.
        const bool offTable = zone && zone->getName() != QLatin1String(ZoneNames::TABLE) &&
                              !arm.remembered.enteringBattlefield.contains(subject);
        // M5c: a card on the stack is followed like a perpetual one (it becomes a permanent), but the buff still
        // lapses at end of turn unless the duration says otherwise.
        const bool onStack = offTable && zone->getName() == QLatin1String(ZoneNames::STACK) &&
                             proto.duration.kind == serverrules::Duration::Kind::EndOfTurn;
        const bool follows = perpetual || onStack;
        offBattlefieldSubject = offTable && !follows;
        proto.targetCardId = offTable && follows ? EndOfTurnBuff::kOffBattlefield : subject->getId();
        proto.duration.card = follows ? subject : nullptr;
    };
    Step step{stepkind::Pump, {}, endStepAction};
    QString doubleFailure;
    auto addSubject = [&]() {
        if (offBattlefieldSubject) {
            skippedOffBattlefield = true;
            return;
        }
        if (doubleAtt || doubleDef) {
            // The subject's power and toughness now, plus what earlier links of this resolve already planned for it.
            Server_Card *subject = nullptr;
            for (Server_Player *p : players) {
                if (p && p->getPlayerId() == proto.targetPlayerId) {
                    // CR 702.26b: do not read power/toughness from a phased-out permanent.
                    for (Server_Card *candidate : serverrules::permanentsOf(p)) {
                        if (candidate->getId() == proto.targetCardId) {
                            subject = candidate;
                            break;
                        }
                    }
                }
            }
            const rules::CardFacts facts = subject ? serverrules::factsOf(library, subject, false) : rules::CardFacts{};
            if (!subject || subject->getFaceDown() || !facts.powerKnown) {
                doubleFailure = QStringLiteral("its power or toughness is not known; double it by hand");
                return;
            }
            const int planned = handlerContext.plannedPowerDelta ? handlerContext.plannedPowerDelta(subject) : 0;
            // A negative value goes further down (CR 701.10c, 701.11c). The planned changes are +1/+1 and -1/-1
            // counters, which move power and toughness alike.
            if (doubleAtt) {
                proto.addPower = (facts.power + planned) * attMultiple;
            }
            if (doubleDef) {
                proto.addToughness = (facts.toughness + planned) * defMultiple;
            }
            hasBuff = proto.addPower != 0 || proto.addToughness != 0 || !proto.addKeywords.isEmpty() ||
                      proto.canBlockAny || proto.canBlockExtra > 0;
        }
        if (hasBuff && !durationOver) {
            step.buffs.append(proto);
        }
        // RememberPumped$: the cards this link pumped join the chain's Remembered cards (Forge's PumpEffect adds
        // every card it pumps), even when the amount was 0: a later pass counts them (Starlight Spectacular).
        if (!durationOver && rules::PumpLinkSpec(link).rememberPumped().trimmed() == QLatin1String("True") &&
            aimedSubject) {
            arm.remembered.produced = true;
            if (!arm.remembered.cards.contains(aimedSubject)) {
                arm.remembered.cards.append(aimedSubject);
            }
        }
        if (noUntap) {
            step.noUntap.append({proto.targetPlayerId, proto.targetCardId});
        }
    };
    // PLAYER-HEXPROOF-2: the Hexproof and Shroud among the keywords: all a player can hold from a Pump (no other
    // keyword means anything on a player). A quality hexproof (`Hexproof:Black`) is kept too: the targeting check
    // reads its quality against the source.
    auto playerKeywords = [&]() {
        QStringList kept;
        for (const QString &keyword : proto.addKeywords) {
            if (keyword == QLatin1String("Hexproof") || keyword == QLatin1String("Shroud") ||
                keyword.startsWith(QLatin1String("Hexproof:")) ||
                keyword.startsWith(QLatin1String("Protection:Player.PlayerUID_"))) {
                kept.append(keyword);
            }
        }
        return kept;
    };
    // A player buff with no end (`Duration$ Permanent`) would stay for the whole game and nothing could take it off.
    auto untiedForever = [&]() -> QString {
        if ((proto.duration.kind == serverrules::Duration::Kind::Permanent ||
             proto.duration.kind == serverrules::Duration::Kind::Perpetual) &&
            !proto.duration.tiedToSource()) {
            return QStringLiteral("this gives a player a keyword with no end; apply it by hand");
        }
        return {};
    };
    // Puts Hexproof or Shroud on @p holder (card id -1), once; undone with the rest of the step.
    auto addPlayerBuff = [&](Server_Player *holder) {
        if (!holder || durationOver) {
            return;
        }
        for (const EndOfTurnBuff &have : step.buffs) {
            if (have.targetPlayerId == holder->getPlayerId() && have.targetCardId == -1) {
                return;
            }
        }
        EndOfTurnBuff buff = proto;
        buff.targetPlayerId = holder->getPlayerId();
        buff.targetCardId = -1;
        buff.addPower = 0;
        buff.addToughness = 0;
        buff.addKeywords = playerKeywords();
        buff.duration.card = nullptr;
        step.buffs.append(buff);
    };
    const bool readsTokens = api == QLatin1String("PumpAll")
                                 ? linkSpec.validCards().endsWith(QLatin1String(".IsRemembered"))
                                 : !targeted && linkSpec.defined().trimmed() == QLatin1String("Remembered");
    if (readsTokens && !arm.remembered.pendingTokenGroups.isEmpty()) {
        // W16-REMEMBER-TOKENS: the tokens don't exist yet, so each group gets a step with a template buff that the
        // execution copies onto every token the group made.
        if (!arm.remembered.cards.isEmpty() || noUntap || endStepAction != 0 || doubleAtt || doubleDef ||
            (api == QLatin1String("PumpAll") && linkSpec.hasDefined())) {
            return QStringLiteral("this pumps tokens made earlier in this resolve; resolve it by hand");
        }
        if (hasBuff && !durationOver) {
            for (int group : arm.remembered.pendingTokenGroups) {
                Step grant{stepkind::Pump, {}, 0};
                grant.tokenGroup = group;
                grant.buffs.append(proto);
                steps.append(grant);
            }
        }
        ++supportedEffects;
        outcome = ArmOutcome::Continue;
        return {};
    }
    if (api == QLatin1String("Pump") && !targeted && rules::isPlayerProtectionPump(link)) {
        // PLAYER-PROTECTION: `Defined$ You | KW$ Protection from everything`. The buff sits on the player (card id -1)
        // until the duration ends; damage to that player is prevented (effectPreventsDamage).
        if (!caster) {
            return QStringLiteral("nobody controls this pump; apply it by hand");
        }
        proto.targetPlayerId = caster->getPlayerId();
        proto.targetCardId = -1;
        proto.addKeywords = {QString::fromLatin1(rules::kPlayerProtectionKeyword)};
        hasBuff = true;
        addSubject();
    } else if (api == QLatin1String("Pump") && !targeted && rules::isPlayerKeywordPump(link)) {
        // PLAYER-HEXPROOF-2: `Defined$ You` / `Defined$ Player` with Hexproof or Shroud: the buff sits on each player.
        QList<Server_Player *> holders;
        if (const QString reason =
                definedresolver::resolvePlayers(rules::PlayerSpec::parse(linkSpec.defined()), handlerContext, holders);
            !reason.isEmpty()) {
            return reason;
        }
        if (const QString reason = untiedForever(); !reason.isEmpty()) {
            return reason;
        }
        for (Server_Player *holder : holders) {
            addPlayerBuff(holder);
        }
    } else if (api == QLatin1String("Pump") && !targeted) {
        // DEFINED-S1: the card(s) come from Defined$ (Self, Targeted, Enchanted, Equipped, Remembered, Valid ...).
        // FILTER-TO-EFFECT: `ValidCard$ <sel>` on an untargeted Pump is the same pool as `Defined$ Valid <sel>`.
        QList<EffectTarget> subjects;
        QString defined = linkSpec.defined().trimmed();
        if (defined.isEmpty() && linkSpec.hasValidCard()) {
            defined = QStringLiteral("Valid ") + linkSpec.validCard().trimmed();
        }
        if (defined.isEmpty()) {
            defined = QStringLiteral("Self"); // Forge's default subject of an untargeted Pump
        }
        const rules::DefinedSpec definedSpec = rules::DefinedSpec::parse(defined);
        // PLAYER-HEXPROOF-2: a player part of `You & Valid ...` gets the Hexproof or Shroud among the keywords.
        QList<Server_Player *> playerHolders;
        if (definedSpec.hasPlayerPart() && !playerKeywords().isEmpty()) {
            if (const QString reason = untiedForever(); !reason.isEmpty()) {
                return reason;
            }
            for (const rules::DefinedSpec &part : definedSpec.parts) {
                if (part.kind != rules::DefinedSpec::PlayerPart) {
                    continue;
                }
                QList<Server_Player *> found;
                if (const QString reason = definedresolver::resolvePlayers(part.player, handlerContext, found);
                    !reason.isEmpty()) {
                    return reason;
                }
                playerHolders.append(found);
            }
        }
        // A card is in one zone: the value is read in each pumped zone, and fails only if it fails in all of them.
        // A Combined value may name cards in different zones (`Self & ValidLibrary ...`): each part is read on its
        // own, and a zone-scoped part only where the pump reaches that zone.
        QString failure;
        auto readIn = [&](const rules::DefinedSpec &one, const QString &zoneName) -> bool {
            QList<EffectTarget> found;
            // The resolving spell is its own card on the stack, which no named zone holds while it resolves.
            const QString reason = zoneName == QLatin1String(ZoneNames::STACK)
                                       ? definedresolver::resolveCardsAnywhere(one, handlerContext, found)
                                       : definedresolver::resolveCards(one, handlerContext, zoneName, found);
            if (!reason.isEmpty()) {
                failure = reason;
                return false;
            }
            for (const EffectTarget &each : found) {
                if (std::none_of(subjects.cbegin(), subjects.cend(),
                                 [&](const EffectTarget &have) { return have.card == each.card; })) {
                    subjects.append(each);
                }
            }
            return true;
        };
        auto readPart = [&](const rules::DefinedSpec &one, const QStringList &zones) -> bool {
            bool any = false;
            for (const QString &zoneName : zones) {
                any = readIn(one, zoneName) || any;
            }
            return any;
        };
        if (definedSpec.kind == rules::DefinedSpec::Combined) {
            for (const rules::DefinedSpec &part : definedSpec.parts) {
                QString zone;
                if (part.kind == rules::DefinedSpec::ValidZone) {
                    zone = rules::serverZoneOfForgeWordOr(part.zone, ZoneNames::EXILE);
                    if (!pumpZones.contains(zone)) {
                        continue; // the pump doesn't reach it; the checker refuses this pairing
                    }
                }
                if (!readPart(part, zone.isEmpty() ? pumpZones : QStringList{zone})) {
                    return failure;
                }
            }
        } else if (!readPart(definedSpec, pumpZones)) {
            return failure;
        }
        for (const EffectTarget &each : subjects) {
            aim(each.card, each.controller);
            addSubject();
        }
        for (Server_Player *holder : playerHolders) {
            addPlayerBuff(holder);
        }
    } else if (api == QLatin1String("Pump")) {
        // THIS-DEFINED: `ThisDefinedAndTgts$ Self` makes the source permanent one more subject of the pump beside
        // the arrows (Ballroom Brawlers: "CARDNAME and up to one other target creature both gain ..."). With no
        // arrow (TargetMin$ 0) only the source is pumped, so an empty target list is not a refusal then.
        const bool thisDefined = linkSpec.thisDefinedAndTgts().trimmed() == QLatin1String("Self");
        for (const Target &each : allTargets) {
            if (!each.card || !each.controller) {
                return QStringLiteral("this spell targets a player, not a card");
            }
            aim(each.card, each.controller);
            addSubject();
        }
        if (allTargets.isEmpty() && !thisDefined) {
            return QStringLiteral("this spell targets a player, not a card");
        }
        if (thisDefined) {
            Server_CardZone *table = sourcePermanent ? sourcePermanent->getZone() : nullptr;
            bool already = false;
            for (const Target &each : allTargets) {
                already = already || each.card == sourcePermanent;
            }
            Server_Player *holder = nullptr;
            for (Server_Player *p : players) {
                if (table && p && p->getPlayerId() == table->getPlayer()->getPlayerId()) {
                    holder = p;
                }
            }
            if (table && table->getName() == QLatin1String(ZoneNames::TABLE) && holder && !already) {
                aim(sourcePermanent, holder);
                addSubject();
            }
        }
    } else {
        const QString valid = linkSpec.validCards();
        // SELX: the selector's X, Y or named-value stat test is bound from this resolve's SVars before matching.
        rules::ValidSelector selector = rules::ValidSelector::parseWithSVars(valid, handlerContext.svars, true);
        if (!selector.isSupported()) {
            return QStringLiteral("this selector can't be read; resolve it by hand");
        }
        if (const QString bad = effectsupport::bindSelectorX(selector, valid, handlerContext); !bad.isEmpty()) {
            return bad;
        }
        if (targeted && (!target.player || target.card || allTargets.size() != 1)) {
            return QStringLiteral("this spell targets a card, not a player");
        }
        // ACTING-PLAYER: `Defined$` names the players whose permanents are pumped (Sleep: the player the earlier TapAll
        // targeted). Without it a targeted link pumps its target's permanents, and any other link everyone's.
        QList<Server_Player *> acting;
        if (linkSpec.hasDefined()) {
            if (handlerContext.targets.size() > 1) {
                return QStringLiteral("this pump names one of several targets; resolve it by hand");
            }
            if (const QString reason = definedresolver::resolvePlayers(rules::PlayerSpec::parse(linkSpec.defined()),
                                                                       handlerContext, acting);
                !reason.isEmpty()) {
                return reason;
            }
            if (acting.isEmpty()) {
                return QStringLiteral("this pump names no player the server can find; resolve it by hand");
            }
        } else if (targeted) {
            acting.append(target.player);
        }
        // The card an earlier link of the chain targeted (`EquippedByTargeted` reads it).
        Server_Card *namedTarget = handlerContext.targetCard;
        if (!namedTarget && handlerContext.chainTargets.size() == 1) {
            namedTarget = handlerContext.chainTargets.first().card;
        }
        for (Server_Player *p : players) {
            if (!acting.isEmpty() && !acting.contains(p)) {
                continue; // "creatures that player controls"
            }
            for (const QString &zoneName : pumpZones) {
                Server_CardZone *zone = p->getZones().value(zoneName);
                for (Server_Card *each : zone ? zone->getCards() : QList<Server_Card *>()) {
                    if (!serverrules::exists(each)) {
                        continue;
                    }
                    rules::CardFacts facts =
                        factsOf(library, each, p == caster, sourcePermanent && each == sourcePermanent,
                                sourcePermanent && sourcePermanent->getParentCard() == each);
                    if (namedTarget) {
                        // `EquippedByTargeted`: the targeted Equipment is attached to this card.
                        facts.equippedByTargetedKnown = true;
                        facts.equippedByTargeted = each->getAttachedCards().contains(namedTarget);
                    }
                    effectsupport::applySpellChosenType(facts, &arm.remembered);
                    effectsupport::applyRememberedPlayers(facts, &arm.remembered, p);
                    // `IsRemembered` / `!IsRemembered`: what this resolve remembered (Stand or Fall's chosen piles).
                    if (arm.remembered.produced) {
                        facts.rememberedKnown = true;
                        facts.isRemembered = arm.remembered.cards.contains(each);
                    }
                    if (zoneName == QLatin1String(ZoneNames::TABLE) && caster && caster->getGame()) {
                        // Q1c: `blockingSource` / `blockedBySource` read the source's combat entry.
                        serverrules::fillCombatRelations(facts, each, sourcePermanent, nullptr,
                                                         caster->getGame()->getCombat(), caster, &arm.remembered.cards);
                    }
                    if (zoneName != QLatin1String(ZoneNames::TABLE)) {
                        facts.ownerKnown = true; // a hand, graveyard or exile card is in its owner's zone
                        facts.youOwn = p == caster;
                    }
                    const rules::Match m = selector.matches(facts);
                    if (m == rules::Match::Unknown) {
                        // A card in a hand is hidden information: the message doesn't name it.
                        const QString who =
                            zoneName == QLatin1String(ZoneNames::HAND) || zoneName == QLatin1String(ZoneNames::DECK)
                                ? QStringLiteral("a card")
                                : nameOf(each);
                        return QStringLiteral("can't tell whether %1 is %2; resolve it by hand").arg(who, valid);
                    }
                    if (m == rules::Match::Yes) {
                        aim(each, p);
                        addSubject();
                    }
                }
            }
        }
        // CR 608.2c: a PumpAll following an earlier CreateTokens step in the same resolve (e.g. Grand Crescendo,
        // Heroic Reinforcements) must also buff the newly created tokens that match ValidCards$.
        QList<Step> tokenPumpSteps;
        if (pumpZones.contains(QLatin1String(ZoneNames::TABLE))) {
            for (const Step &prev : std::as_const(steps)) {
                if (prev.op != stepkind::CreateTokens || prev.tokenGroup < 0 || prev.tokens.isEmpty()) {
                    continue;
                }
                Server_Player *tokenOwner = prev.controller ? prev.controller : caster;
                if (!acting.isEmpty() && !acting.contains(tokenOwner)) {
                    continue;
                }
                QSet<QString> matchedScripts;
                bool allMatched = true;
                for (const auto &[script, amount] : prev.tokens) {
                    if (amount <= 0) {
                        continue;
                    }
                    rules::CardFacts tf = effectsupport::plannedTokenFacts(library, script, tokenOwner == caster,
                                                                           prev.tapped, prev.tokenPt);
                    effectsupport::applySpellChosenType(tf, &arm.remembered);
                    const rules::Match m = selector.matches(tf);
                    if (m == rules::Match::Unknown) {
                        return QStringLiteral("can't tell whether %1 is %2; resolve it by hand").arg(script, valid);
                    }
                    if (m == rules::Match::Yes) {
                        matchedScripts.insert(script);
                    } else {
                        allMatched = false;
                    }
                }
                if (matchedScripts.isEmpty()) {
                    continue;
                }
                if (noUntap || endStepAction != 0 || doubleAtt || doubleDef) {
                    return QStringLiteral("this pumps tokens made earlier in this resolve; resolve it by hand");
                }
                if (hasBuff && !durationOver) {
                    Step grant{stepkind::Pump, {}, 0};
                    grant.tokenGroup = prev.tokenGroup;
                    if (!allMatched) {
                        grant.tokenScripts = matchedScripts;
                    }
                    grant.buffs.append(proto);
                    tokenPumpSteps.append(grant);
                }
            }
        }
        if (!doubleFailure.isEmpty()) {
            return failOrSkipPump(doubleFailure);
        }
        if (skippedOffBattlefield) {
            arm.skippedWarnings.append(
                QStringLiteral("Pump: a non-perpetual pump on a card outside the battlefield ends when it changes "
                               "zone; nothing is recorded"));
        }
        if (hasBuff || noUntap || sharedFiltered || !step.buffs.isEmpty() || !tokenPumpSteps.isEmpty() || doubleAtt ||
            doubleDef || knownZeroAmount) {
            steps.append(step);
            for (Step &grant : tokenPumpSteps) {
                steps.append(std::move(grant));
            }
            ++supportedEffects;
        }
        outcome = ArmOutcome::Continue;
        return {};
    }
    if (!doubleFailure.isEmpty()) {
        return failOrSkipPump(doubleFailure);
    }
    if (skippedOffBattlefield) {
        arm.skippedWarnings.append(
            QStringLiteral("Pump: a non-perpetual pump on a card outside the battlefield ends when it changes zone; "
                           "nothing is recorded"));
    }
    // DAMAGE-PARAMS: `ReplaceDyingDefined$` marks the pump's targets to be exiled instead of dying this turn, the
    // same buff and undo the damage arm uses (planDyingExile appends its own Pump step).
    bool marksDying = false;
    if (linkSpec.hasReplaceDyingDefined()) {
        const qsizetype before = steps.size();
        if (const QString reason = planDyingExile(arm, link); !reason.isEmpty()) {
            return reason;
        }
        marksDying = steps.size() > before;
    }
    // A pump with something to give counts as done even when nothing matches (PumpAll over no creatures); a known
    // amount of 0 has nothing to give and is still resolved.
    if (hasBuff || noUntap || sharedFiltered || !step.buffs.isEmpty() || doubleAtt || doubleDef || marksDying ||
        knownZeroAmount) {
        steps.append(step);
        ++supportedEffects;
    }
    outcome = ArmOutcome::Continue;
    return {};
}

void followPumpedPermanents(Step &step)
{
    // False: the recorded permanent is on no battlefield now.
    const auto follow = [&step](int &playerId, int &cardId) {
        const auto planned = step.pumped.constFind({playerId, cardId});
        if (planned == step.pumped.constEnd()) {
            return true;
        }
        const Server_Player *holder = battlefieldHolder(*planned);
        if (!holder) {
            return false;
        }
        playerId = holder->getPlayerId();
        cardId = sameObject(*planned)->getId();
        return true;
    };
    for (int i = int(step.buffs.size()) - 1; i >= 0; --i) {
        EndOfTurnBuff &buff = step.buffs[i];
        // A perpetual buff follows its card through every zone by itself (Duration::card).
        if (!follow(buff.targetPlayerId, buff.targetCardId) && !buff.duration.card) {
            step.buffs.removeAt(i);
        }
    }
    for (int i = int(step.noUntap.size()) - 1; i >= 0; --i) {
        if (!follow(step.noUntap[i].first, step.noUntap[i].second)) {
            step.noUntap.removeAt(i);
        }
    }
}

void executePumpStep(Server_Game *game, const Step &step, QList<ResolveUndoStep> &recordSteps, GameEventStorage &ges)
{
    if (!step.buffs.isEmpty()) {
        effecthandlers::addEotBuffsWithUndo(game, step.buffs, recordSteps);
        if (step.amount != 0) {
            // PUMP-TAIL: one duty per pumped permanent, kept by Server_Game (as TOKEN-ATEOT's are); undo drops it.
            QSet<std::pair<int, int>> seen;
            for (const EndOfTurnBuff &buff : step.buffs) {
                Server_Player *owner = findLivePlayer(game, buff.targetPlayerId);
                Server_Card *subject = owner && buff.targetCardId >= 0
                                           ? serverrules::tableCard(game, owner->getPlayerId(), buff.targetCardId)
                                           : nullptr;
                if (!subject || seen.contains({buff.targetPlayerId, buff.targetCardId})) {
                    continue;
                }
                seen.insert({buff.targetPlayerId, buff.targetCardId});
                EndStepDuty duty;
                duty.playerId = buff.targetPlayerId;
                duty.cardId = buff.targetCardId;
                duty.setCard(subject);
                duty.action = step.amount;
                duty.source = buff.sourceName;
                // a second pump on the same permanent leaves the first duty (and its undo) alone
                effecthandlers::addEndStepDutyWithUndo(game, duty, recordSteps);
            }
        }
    }
    // PUMP-HIDDEN-KW: mark the permanents that skip their controller's next untap step; undo puts back what each had.
    for (const auto &[playerId, cardId] : step.noUntap) {
        Server_Player *owner = findLivePlayer(game, playerId);
        // CR 702.26b: do not mark doesn't-untap on a phased-out permanent.
        Server_Card *card = owner ? serverrules::tableCard(game, owner->getPlayerId(), cardId) : nullptr;
        if (!card) {
            continue;
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::EotBuff;
        undoStep.playerId = playerId;
        undoStep.cardId = cardId;
        undoStep.data.insert(QStringLiteral("hadDoesntUntap"), card->getDoesntUntap());
        undoStep.data.insert(QStringLiteral("hadDoesntUntapOnce"), card->getDoesntUntapOnce());
        recordSteps.append(undoStep);
        if (!card->getDoesntUntap()) {
            owner->setCardAttrHelper(ges, playerId, ZoneNames::TABLE, cardId, AttrDoesntUntap, QStringLiteral("1"));
            card->setDoesntUntapOnce(true); // after the attribute: a hand-made toggle clears it
        }
    }
}

void undoPumpStep(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges)
{
    game->buffs().removeEotBuffs(step.addedBuffs);
    if (step.data.contains(QStringLiteral("endStepDuty"))) {
        game->removeEndStepDuty(step.playerId, step.cardId); // PUMP-TAIL
    }
    if (step.data.contains(QStringLiteral("hadDoesntUntap"))) {
        Server_Player *owner = findLivePlayer(game, step.playerId);
        // Undo restores the physical card even if it phased out.
        Server_Card *card = nullptr;
        for (Server_Card *candidate : serverrules::tableCardsOf(owner)) {
            if (candidate->getId() == step.cardId) {
                card = candidate;
                break;
            }
        }
        if (card) {
            const bool had = step.data.value(QStringLiteral("hadDoesntUntap")).toBool();
            if (card->getDoesntUntap() != had) {
                owner->setCardAttrHelper(ges, step.playerId, ZoneNames::TABLE, step.cardId, AttrDoesntUntap,
                                         had ? QStringLiteral("1") : QStringLiteral("0"));
            }
            card->setDoesntUntapOnce(step.data.value(QStringLiteral("hadDoesntUntapOnce")).toBool());
        }
    }
}

} // namespace resolvearms

namespace resolvearms
{
namespace
{

class PumpArmHandler : public ArmHandler
{
public:
    [[nodiscard]] QString family() const override
    {
        return QStringLiteral("PumpArm");
    }
    [[nodiscard]] QStringList apis() const override
    {
        return {QStringLiteral("Pump"), QStringLiteral("PumpAll")};
    }
    [[nodiscard]] bool claims(const rules::ScriptAbility &link, const ArmLink &at) const override
    {
        return at.api == QLatin1String("PumpAll") || at.targeted || rules::ResolveSegmentLinkSpec(link).hasDefined() ||
               !rules::ResolveSegmentLinkSpec(link).hasValidCard();
    }
    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        ArmLink &at = *ctx.arm;
        // An amount that counts the caster's counters of a kind an earlier step gives (Razorfield Ripper's energy)
        // is read before that step has run: the players do it.
        for (int before = at.startLinkIndex; before < at.linkIndex; ++before) {
            const rules::ScriptAbility &gives = at.supportedLinks.at(before);
            const QString kind = rules::ResolveSegmentLinkSpec(gives).counterType().trimmed();
            if (gives.api != QLatin1String("PutCounter") || kind.isEmpty()) {
                continue;
            }
            static const QRegularExpression ownCounters(QStringLiteral("YourCounters([A-Za-z]+)"));
            for (const char *key : {"NumAtt", "NumDef"}) {
                QString amount = rules::ResolveSegmentLinkSpec(link).named(QString::fromLatin1(key)).trimmed();
                amount.remove(QLatin1Char('+'));
                const QRegularExpressionMatch counted = ownCounters.match(at.svars.value(amount));
                if (counted.hasMatch() &&
                    rules::playerCounterKey(counted.captured(1)) == rules::playerCounterKey(kind)) {
                    const QString why = QStringLiteral("this pump counts %1 counters that an earlier part of it "
                                                       "gives; resolve it by hand")
                                            .arg(kind.toLower());
                    gaplog::noteResolveGap(at.game, QStringLiteral("refused:resolve"), at.cardName, {}, at.api, why,
                                           QStringLiteral("resolve"));
                    at.returns = true;
                    return why;
                }
            }
        }
        ArmOutcome outcome;
        const QString reason = planPumpArm(at.context, link, at.api, at.targeted, outcome);
        if (outcome == ArmOutcome::Return) {
            at.returns = true;
            // PUMP-PARAMS: KWChoice asked a question
            return at.halted ? at.context.prompts.refusal : reason;
        }
        out.endsChain = outcome == ArmOutcome::Break;
        return reason;
    }
};

} // namespace

std::shared_ptr<const ArmHandler> makePumpArmHandler()
{
    return std::make_shared<PumpArmHandler>();
}

} // namespace resolvearms
