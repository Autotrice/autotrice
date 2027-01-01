#include "server_control_statics.h"

#include "effect_support_damage.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_effect_statics.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <QList>
#include <QSet>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/control_static.h>
#include <libcockatrice/rules/link_specs/control_statics_link_spec.h>
#include <libcockatrice/utility/zone_names.h>

void syncControlStatics(Server_Game *game, const rules::CardScriptLibrary &library, GameEventStorage &ges)
{
    if (!game || game->isEvaluatingLayer2()) {
        return;
    }

    // Re-scan active auras while Layer 2 moves permanents (e.g. a control effect ending on a Control Magic aura
    // itself updates that aura's StaticAura controllerId so the enchanted permanent moves in the same pass).
    constexpr int kMaxLayer2Iterations = 16;
    for (int iteration = 0; iteration < kMaxLayer2Iterations; ++iteration) {
        QList<ControlEffect> activeAuras;
        bool stamped = false;
        {
            serverrules::BoardEvalScope evalScope(game, library);
            auto visitCard = [&](Server_Player *player, Server_Card *source, const rules::CardFace *face) {
                for (const rules::ScriptAbility &line : face->statics) {
                    if (!rules::ControlStaticsLinkSpec(line).hasGainControl()) {
                        continue;
                    }
                    const rules::ControlSpec spec = rules::ControlSpec::parse(line);
                    if (!rules::controlStaticRuns(spec)) {
                        continue;
                    }
                    // `GainControl$ Player.isMonarch`: the monarch holds it; with no monarch nobody takes it.
                    int controllerId = player->getPlayerId();
                    if (spec.newController == QLatin1String("Player.isMonarch")) {
                        controllerId = game->getDesignationHolder(Command_SetDesignation::MONARCH);
                        if (controllerId < 0 || !game->getPlayers().value(controllerId, nullptr)) {
                            continue;
                        }
                    }
                    Server_Card *target = source->getParentCard();
                    if (!target || !target->getZone() || target->getZone()->getName() != ZoneNames::TABLE ||
                        !target->getZone()->getPlayer()) {
                        continue;
                    }
                    // CR 708.2: a face-down permanent is still the same permanent, a nameless 2/2 creature. factsOf
                    // gives those characteristics, not the hidden card's.
                    bool leaveControlAsIs = false;
                    if (!spec.affected.isEmpty()) {
                        const bool mine = target->getZone()->getPlayer() == player;
                        const rules::Match match = spec.affectedSelector.isSupported()
                                                       ? spec.affectedSelector.matches(serverrules::factsOf(
                                                             library, target, mine, false, true, source))
                                                       : rules::Match::No;
                        if (match == rules::Match::No) {
                            continue;
                        }
                        if (match != rules::Match::Yes) {
                            if (!target->getFaceDown()) {
                                continue;
                            }
                            // The face-down characteristics this Affected$ reads can't be known: leave control as it
                            // is (rather than drop the Aura and move the permanent) and record why once per
                            // situation (the existing effect carries the mark across recomputes and loop passes).
                            leaveControlAsIs = true;
                            const quintptr sourceKey = source->getSerial();
                            bool alreadyRecorded = false;
                            const auto marksSituation = [&](const ControlEffect &entry) {
                                return entry.leftControlAsIs && entry.staticSourceKey == sourceKey &&
                                       entry.staticSourceZc == source->getZoneChanges() &&
                                       controlSubjectIs(entry, target) &&
                                       entry.subjectZoneChanges == target->getZoneChanges();
                            };
                            for (const ControlEffect &existing : game->getControlEffects()) {
                                if (existing.kind == ControlEffect::Kind::StaticAura && marksSituation(existing)) {
                                    alreadyRecorded = true;
                                    break;
                                }
                            }
                            for (const ControlEffect &pending : activeAuras) {
                                if (marksSituation(pending)) {
                                    alreadyRecorded = true;
                                    break;
                                }
                            }
                            if (!alreadyRecorded) {
                                gaplog::noteResolveGap(
                                    game, QStringLiteral("manual:control-facedown"), source->getName(), {},
                                    QStringLiteral("GainControl"),
                                    QStringLiteral(
                                        "a face-down permanent's characteristics can't be read for Affected$; "
                                        "left control as it is"),
                                    QStringLiteral("control"));
                            }
                        }
                    }
                    quint64 timestamp = source->getTimestamp();
                    if (timestamp == 0) {
                        timestamp = game->nextTimestamp();
                        source->setTimestamp(timestamp);
                        stamped = true;
                    }
                    ControlEffect aura;
                    aura.subject = target;
                    aura.subjectZoneChanges = target->getZoneChanges();
                    aura.subjectSerial = target->getSerial();
                    aura.timestamp = timestamp;
                    aura.controllerId = leaveControlAsIs ? target->getZone()->getPlayer()->getPlayerId() : controllerId;
                    aura.leftControlAsIs = leaveControlAsIs;
                    aura.kind = ControlEffect::Kind::StaticAura;
                    aura.duration = serverrules::Duration::permanent();
                    aura.staticSourceKey = source->getSerial();
                    aura.staticSourceZc = source->getZoneChanges();
                    activeAuras.append(aura);
                }
            };
            QSet<const Server_Card *> visitedSources;
            serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library);
            if (cache) {
                serverrules::ensureStaticIndex(*cache);
                for (const serverrules::BoardEvalCache::StaticCardRef &ref : cache->cardsWithStatics) {
                    visitedSources.insert(ref.card);
                    visitCard(ref.player, const_cast<Server_Card *>(ref.card), ref.printedFace);
                }
            }
            // PHASING: the static index leaves out phased-out cards, but a phased-out Aura still phases with its host
            // and its control effect is kept until both phase in. Read face-up table cards the cache skipped (or
            // every one when there is no cache), but a phased-out card is treated as though it doesn't exist
            // (CR 702.26b): read it only when it is attached to a host that is phased out as well.
            for (Server_Player *player : serverrules::livePlayers(game)) {
                Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
                for (Server_Card *source : table ? table->getCards() : QList<Server_Card *>()) {
                    if (!source || visitedSources.contains(source) || source->getFaceDown() ||
                        (cache && serverrules::exists(source))) {
                        continue;
                    }
                    if (!serverrules::exists(source)) {
                        const Server_Card *host = source->getParentCard();
                        if (!host || !host->getPhasedOut()) {
                            continue;
                        }
                    }
                    const rules::CardFace *face = serverrules::textBoxFaceOf(library, source);
                    if (face) {
                        visitCard(player, source, face);
                    }
                }
            }
        }
        // GARLAND: an Effect-hosted `GainControl$ You` on its imprinted creature, held while the remembered player is
        // the monarch. When the gate fails the Effect is dropped (its `Always` trigger exiles it), so the creature
        // stays with its owner even if that player becomes the monarch again. The source card leaving changes nothing.
        const int monarchId = game->getDesignationHolder(Command_SetDesignation::MONARCH);
        // Iterate a copy: dropping an Effect below mutates the game's list.
        const QList<EffectStatic> effectEntries = game->getEffectStatics();
        for (const EffectStatic &entry : effectEntries) {
            if (!entry.imprints || !entry.remembersPlayer || entry.statics.isEmpty()) {
                continue;
            }
            Server_Card *effectSource = serverrules::effectSourceCard(game, entry);
            const rules::CardFace *face = effectSource ? serverrules::entryFaceOf(library, effectSource, entry)
                                                       : serverrules::detachedFaceOf(library, entry);
            if (!face) {
                continue;
            }
            bool gated = false;
            for (const QString &name : entry.statics) {
                gated = gated || rules::effectMonarchControlRuns(rules::ScriptAbility::parse(face->svars.value(name)),
                                                                 face->svars);
            }
            if (!gated) {
                continue;
            }
            if (!entry.rememberedPlayers.contains(monarchId)) {
                // The retirement joins the record of the command that changed the monarch, so undo restores it.
                ResolveUndoStep retired;
                if (effectsupport::retireEffectStatic(game, entry.id, retired)) {
                    const int depth = game->getCommandResolveDepth();
                    if (depth > 0) {
                        game->addToResolve(depth, {}, {retired});
                    }
                }
                continue;
            }
            const quintptr key =
                (quintptr(1) << (sizeof(quintptr) * 8 - 1)) | quintptr(entry.id); // never a card serial
            for (const RememberedObject &object : entry.imprinted) {
                Server_Card *target = serverrules::rememberedCard(game, object);
                if (!target || !serverrules::rememberedObjectPresent(game, object) || !target->getZone() ||
                    target->getZone()->getName() != ZoneNames::TABLE) {
                    continue;
                }
                ControlEffect aura;
                aura.subject = target;
                aura.subjectZoneChanges = target->getZoneChanges();
                aura.subjectSerial = target->getSerial();
                aura.controllerId = entry.controllerId;
                aura.kind = ControlEffect::Kind::StaticAura;
                aura.duration = serverrules::Duration::permanent();
                aura.staticSourceKey = key;
                for (const ControlEffect &existing : game->getControlEffects()) {
                    if (existing.kind == ControlEffect::Kind::StaticAura && existing.staticSourceKey == key &&
                        controlSubjectIs(existing, target) && existing.subjectZoneChanges == aura.subjectZoneChanges) {
                        aura.timestamp = existing.timestamp; // keeps its place among the control effects
                    }
                }
                activeAuras.append(aura);
            }
        }
        if (stamped) {
            serverrules::invalidateActiveEvalCache(game);
        }

        game->syncStaticControlEffects(activeAuras);
        if (!game->evaluateLayer2(ges)) {
            break;
        }
        serverrules::invalidateActiveEvalCache(game);
    }
}
