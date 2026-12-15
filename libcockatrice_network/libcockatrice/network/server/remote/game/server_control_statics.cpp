#include "server_control_statics.h"

#include "server_card.h"
#include "server_cardzone.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <QList>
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
        {
            serverrules::BoardEvalScope evalScope(game, library);
            for (Server_Player *player : serverrules::livePlayers(game)) {
                for (Server_Card *source : serverrules::permanentsOf(player)) {
                    const rules::CardFace *face =
                        source->getFaceDown() ? nullptr : serverrules::printedFaceOf(library, source);
                    if (!face) {
                        continue;
                    }
                    for (const rules::ScriptAbility &line : face->statics) {
                        const rules::ControlSpec spec = rules::ControlSpec::parse(line);
                        if (!rules::controlStaticRuns(spec)) {
                            continue;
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
                        }
                        ControlEffect aura;
                        aura.subject = target;
                        aura.subjectZoneChanges = target->getZoneChanges();
                        aura.timestamp = timestamp;
                        aura.controllerId = player->getPlayerId();
                        aura.kind = ControlEffect::Kind::StaticAura;
                        aura.duration = serverrules::Duration::permanent();
                        aura.staticSourceKey = reinterpret_cast<quintptr>(source);
                        aura.staticSourceZc = source->getZoneChanges();
                        activeAuras.append(aura);
                    }
                }
            }
        }

        game->syncStaticControlEffects(activeAuras);
        if (!game->evaluateLayer2(ges)) {
            break;
        }
    }
}
