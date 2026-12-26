#include "server_control_statics.h"

#include "server_card.h"
#include "server_cardzone.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <QList>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/control_static.h>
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
                    if (!line.has(QStringLiteral("GainControl"))) {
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
                    if (!target || !serverrules::exists(target) || target->getFaceDown() || !target->getZone() ||
                        target->getZone()->getName() != ZoneNames::TABLE || !target->getZone()->getPlayer()) {
                        continue;
                    }
                    if (!spec.affected.isEmpty()) {
                        const bool mine = target->getZone()->getPlayer() == player;
                        if (!spec.affectedSelector.isSupported() ||
                            spec.affectedSelector.matches(serverrules::factsOf(library, target, mine, false, true,
                                                                               source)) != rules::Match::Yes) {
                            continue;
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
                    aura.timestamp = timestamp;
                    aura.controllerId = controllerId;
                    aura.kind = ControlEffect::Kind::StaticAura;
                    aura.duration = serverrules::Duration::permanent();
                    aura.staticSourceKey = reinterpret_cast<quintptr>(source);
                    aura.staticSourceZc = source->getZoneChanges();
                    activeAuras.append(aura);
                }
            };
            if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library)) {
                serverrules::ensureStaticIndex(*cache);
                for (const serverrules::BoardEvalCache::StaticCardRef &ref : cache->cardsWithStatics) {
                    visitCard(ref.player, const_cast<Server_Card *>(ref.card), ref.printedFace);
                }
            } else {
                for (Server_Player *player : serverrules::livePlayers(game)) {
                    for (Server_Card *source : serverrules::permanentsOf(player)) {
                        const rules::CardFace *face =
                            source->getFaceDown() ? nullptr : serverrules::textBoxFaceOf(library, source);
                        if (face) {
                            visitCard(player, source, face);
                        }
                    }
                }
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
