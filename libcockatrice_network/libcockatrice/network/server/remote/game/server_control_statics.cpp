#include "server_control_statics.h"

#include "server_card.h"
#include "server_cardzone.h"
#include "server_game.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <QList>
#include <QSet>
#include <QVariantList>
#include <QVariantMap>
#include <climits>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/control_static.h>
#include <libcockatrice/utility/zone_names.h>

namespace serverrules
{
bool changeController(Server_Game *game,
                      Server_Card *card,
                      Server_Player *to,
                      GameEventStorage &ges,
                      bool allowAttached = true);
} // namespace serverrules

namespace
{

const char *kAppliedProperty = "controlStaticsApplied";

struct Applied
{
    quintptr source = 0;
    int sourceZc = 0;
    quintptr target = 0;
    int targetZc = 0;
    int desired = -1; ///< the player the static gave the target to
    int origin = -1;  ///< who held it before
};

struct Want
{
    Server_Card *source = nullptr;
    Server_Card *target = nullptr;
    Server_Player *desired = nullptr;
};

QList<Applied> load(const Server_Game *game)
{
    QList<Applied> list;
    for (const QVariant &v : game->property(kAppliedProperty).toList()) {
        const QVariantMap m = v.toMap();
        list.append({m.value(QStringLiteral("s")).value<quintptr>(), m.value(QStringLiteral("sz")).toInt(),
                     m.value(QStringLiteral("t")).value<quintptr>(), m.value(QStringLiteral("tz")).toInt(),
                     m.value(QStringLiteral("d")).toInt(), m.value(QStringLiteral("o")).toInt()});
    }
    return list;
}

void save(Server_Game *game, const QList<Applied> &list)
{
    QVariantList out;
    for (const Applied &a : list) {
        out.append(QVariantMap{{QStringLiteral("s"), QVariant::fromValue<quintptr>(a.source)},
                               {QStringLiteral("sz"), a.sourceZc},
                               {QStringLiteral("t"), QVariant::fromValue<quintptr>(a.target)},
                               {QStringLiteral("tz"), a.targetZc},
                               {QStringLiteral("d"), a.desired},
                               {QStringLiteral("o"), a.origin}});
    }
    game->setProperty(kAppliedProperty, out);
}

Server_CardZone *tableOf(const Server_Player *player)
{
    return player ? player->getZones().value(ZoneNames::TABLE) : nullptr;
}

/// Moves @p card between battlefields; true when it arrived.
bool give(Server_Game *game, GameEventStorage &ges, Server_Player *holder, Server_Player *to, Server_Card *card)
{
    Server_CardZone *from = tableOf(holder);
    Server_CardZone *target = tableOf(to);
    if (!from || !target || from->getCard(card->getId()) != card) {
        return false;
    }
    return serverrules::changeController(game, card, to, ges);
}

thread_local bool running = false; ///< moving a card must not recurse into another sync

} // namespace

void syncControlStatics(Server_Game *game, const rules::CardScriptLibrary &library, GameEventStorage &ges)
{
    if (running) {
        return;
    }
    running = true;
    struct Reset
    {
        ~Reset()
        {
            running = false;
        }
    } reset;

    const QList<Server_Player *> players = serverrules::livePlayers(game);
    QList<Want> wants;
    QSet<const Server_Card *> live; // every card on a live battlefield
    for (Server_Player *player : players) {
        for (Server_Card *source : serverrules::permanentsOf(player)) {
            live.insert(source);
            const rules::CardFace *face = source->getFaceDown() ? nullptr : serverrules::printedFaceOf(library, source);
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
                        spec.affectedSelector.matches(
                            serverrules::factsOf(library, target, mine, false, true, source)) != rules::Match::Yes) {
                        continue;
                    }
                }
                wants.append({source, target, player});
            }
        }
    }
    for (Server_Player *player : players) {
        for (Server_Card *card : tableOf(player) ? tableOf(player)->getCards() : QList<Server_Card *>()) {
            live.insert(card);
        }
    }

    const QList<Applied> before = load(game);
    QList<Applied> after;
    // Records still true: both ends alive and unchanged.
    for (const Applied &a : before) {
        bool wanted = false;
        bool retargeted = false; // same pair, but the aura's controller changed: apply again below, keep the origin
        for (const Want &w : wants) {
            retargeted =
                retargeted ||
                (reinterpret_cast<quintptr>(w.source) == a.source && reinterpret_cast<quintptr>(w.target) == a.target &&
                 w.source->getZoneChanges() == a.sourceZc && w.target->getZoneChanges() == a.targetZc &&
                 w.desired->getPlayerId() != a.desired);
            wanted =
                wanted || (w.desired->getPlayerId() == a.desired && reinterpret_cast<quintptr>(w.source) == a.source &&
                           reinterpret_cast<quintptr>(w.target) == a.target &&
                           w.source->getZoneChanges() == a.sourceZc && w.target->getZoneChanges() == a.targetZc);
        }
        if (wanted) {
            after.append(a);
            continue;
        }
        if (retargeted) {
            continue;
        }
        // The static stopped applying: give the target back, if it is still where the static put it.
        Server_Card *target = nullptr;
        for (const Server_Card *card : live) {
            if (reinterpret_cast<quintptr>(card) == a.target) {
                target = const_cast<Server_Card *>(card);
            }
        }
        if (!target || target->getZoneChanges() != a.targetZc || !target->getZone() ||
            target->getZone()->getName() != ZoneNames::TABLE || !target->getZone()->getPlayer()) {
            continue;
        }
        // CR 613.7: the newest remaining control effect decides who holds it; with none left, the origin does.
        Server_Player *winner = nullptr;
        int winnerStamp = -1;
        for (const Want &w : wants) {
            if (w.target != target) {
                continue;
            }
            int stamp = INT_MAX; // not recorded yet: applied now, so the newest
            for (int i = 0; i < before.size(); ++i) {
                if (before[i].source == reinterpret_cast<quintptr>(w.source) &&
                    before[i].target == reinterpret_cast<quintptr>(w.target)) {
                    stamp = i;
                }
            }
            if (stamp >= winnerStamp) {
                winner = w.desired;
                winnerStamp = stamp;
            }
        }
        Server_Player *holder = qobject_cast<Server_Player *>(target->getZone()->getPlayer());
        Server_Player *origin = nullptr;
        for (Server_Player *player : players) {
            if (player->getPlayerId() == a.origin) {
                origin = player;
            }
        }
        Server_Player *dest = winner ? winner : origin;
        if (dest && holder && holder != dest && holder->getPlayerId() == a.desired) {
            give(game, ges, holder, dest, target);
        }
    }
    // New applications.
    for (const Want &w : wants) {
        bool known = false;
        for (const Applied &a : after) {
            known = known || (a.source == reinterpret_cast<quintptr>(w.source) &&
                              a.target == reinterpret_cast<quintptr>(w.target));
        }
        if (known) {
            continue;
        }
        Server_Player *holder = qobject_cast<Server_Player *>(w.target->getZone()->getPlayer());
        if (!holder) {
            continue;
        }
        // Keep the earliest holder when an earlier static of another aura already took it.
        int origin = holder->getPlayerId();
        for (const Applied &a : before) {
            if (a.target == reinterpret_cast<quintptr>(w.target) && a.targetZc == w.target->getZoneChanges()) {
                origin = a.origin;
            }
        }
        if (holder != w.desired && !give(game, ges, holder, w.desired, w.target)) {
            continue;
        }
        after.append({reinterpret_cast<quintptr>(w.source), w.source->getZoneChanges(),
                      reinterpret_cast<quintptr>(w.target), w.target->getZoneChanges(), w.desired->getPlayerId(),
                      origin});
    }
    save(game, after);
}
