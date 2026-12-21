#ifndef GAME_STATE_DUMP_H
#define GAME_STATE_DUMP_H

/// Test helper: a text dump of everything a client could see of a game plus the arrows, in a stable order, so two
/// game states can be compared line by line. Lifted from tests/sim/sim_runner.cpp (dumpState), minus the omniscient
/// Event_GameStateChanged snapshot that needs the simulator's access class.

#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"

#include <QString>
#include <QStringList>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>

namespace gamedump
{

inline QStringList dumpState(const Server_Game *game)
{
    QStringList lines;
    const auto players = game->getPlayers();
    for (auto pit = players.constBegin(); pit != players.constEnd(); ++pit) {
        const Server_AbstractPlayer *player = pit.value();
        const int p = pit.key();
        for (auto it = player->getZones().constBegin(); it != player->getZones().constEnd(); ++it) {
            int position = 0;
            for (const Server_Card *card : it.value()->getCards()) {
                ServerInfo_Card info;
                const_cast<Server_Card *>(card)->getInfo(&info);
                lines << QString("p%1.%2[%3]#%4 %5")
                             .arg(p)
                             .arg(it.value()->getName())
                             .arg(position++)
                             .arg(card->getId())
                             .arg(QString::fromStdString(info.ShortDebugString()));
            }
        }
        if (const auto *full = qobject_cast<const Server_Player *>(player)) {
            for (const Server_Counter *counter : full->getCounters()) {
                lines << QString("p%1.counter#%2 = %3").arg(p).arg(counter->getId()).arg(counter->getCount());
            }
        }
        for (const Server_Arrow *arrow : player->getArrows()) {
            lines << QString("p%1.arrow#%2 from %3").arg(p).arg(arrow->getId()).arg(arrow->getStartCard()->getId());
        }
    }
    return lines;
}

/// The first line that differs, for a readable failure message; empty when equal.
inline QString firstDifference(const QStringList &a, const QStringList &b)
{
    for (int i = 0; i < qMax(a.size(), b.size()); ++i) {
        const QString x = i < a.size() ? a[i] : QStringLiteral("<none>");
        const QString y = i < b.size() ? b[i] : QStringLiteral("<none>");
        if (x != y) {
            return QString("line %1:\n  want %2\n  got  %3").arg(i).arg(x, y);
        }
    }
    return {};
}

} // namespace gamedump

#endif
