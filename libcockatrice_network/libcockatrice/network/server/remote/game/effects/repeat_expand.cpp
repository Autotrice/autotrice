// ALTER-REPEAT: the resolve side of `Repeat` (the support check is libcockatrice_rules effects/repeat.cpp). The
// resolver's expand step plans the RepeatSubAbility$ chain MaxRepeat$ times in a row, each pass after the last.

#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"

#include <algorithm>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/utility/zone_names.h>

namespace effectsupport
{

void repeatPasses(const rules::ScriptAbility &link,
                  EffectPlanContext ctx,
                  const QList<Server_Player *> &players,
                  bool *halted,
                  QString *refusal,
                  const std::function<void(const rules::ScriptAbility &pass)> &pass)
{
    ctx.players = players;
    const QString head = link.param(QStringLiteral("RepeatSubAbility")).trimmed();
    const rules::ScriptAbility first =
        ctx.svars ? rules::ScriptAbility::parse(ctx.svars->value(head)) : rules::ScriptAbility();
    int times = 0;
    if (!first.isValid() || !amountOf(link, QStringLiteral("MaxRepeat"), ctx, &times)) {
        *halted = true;
        *refusal = QStringLiteral("can't work out how many times to repeat (MaxRepeat$ %1); resolve it by hand")
                       .arg(link.param(QStringLiteral("MaxRepeat")).trimmed());
        return;
    }
    int passLinks = 0;
    for (QString key = head; !key.isEmpty() && passLinks <= 8; ++passLinks) {
        key = rules::ScriptAbility::parse(ctx.svars->value(key)).param(QStringLiteral("SubAbility")).trimmed();
    }
    if (times * passLinks > 64) {
        *halted = true;
        *refusal = QStringLiteral("this repeats too many effects to plan; resolve it by hand");
        return;
    }
    if (link.has(QStringLiteral("ValidTgts"))) {
        // the Repeat's own targets are picked once, ahead of every pass
        QString line = QStringLiteral("DB$ TargetOnly");
        for (const char *key : {"ValidTgts", "TargetMin", "TargetMax", "TgtPrompt"}) {
            if (link.has(QString::fromLatin1(key))) {
                line += QStringLiteral(" | ") + QString::fromLatin1(key) + QStringLiteral("$ ") +
                        link.param(QString::fromLatin1(key));
            }
        }
        if (times > 0) {
            pass(rules::ScriptAbility::parse(line));
        }
    }
    for (int i = 0; i < times && !*halted; ++i) {
        pass(first);
    }
}

QString rememberedRepeatBlocker(const QList<rules::ScriptAbility> &links, int marker, const QList<Server_Card *> &cards)
{
    bool produced = false;
    bool leavesBattlefield = false;
    for (int i = 0; i < marker && i < links.size(); ++i) {
        const rules::ScriptAbility &link = links.at(i);
        for (const auto &param : link.params) {
            const QString &key = param.first;
            if (!key.startsWith(QLatin1String("Remember")) && !key.startsWith(QLatin1String("Forget")) &&
                !key.startsWith(QLatin1String("ClearRemembered"))) {
                continue;
            }
            if (param.second.trimmed().compare(QLatin1String("False"), Qt::CaseInsensitive) == 0) {
                continue;
            }
            const bool destroys = (link.api == QLatin1String("Destroy") || link.api == QLatin1String("DestroyAll")) &&
                                  key == QLatin1String("RememberDestroyed");
            const bool sacrifices =
                link.api == QLatin1String("Sacrifice") && key == QLatin1String("RememberSacrificed");
            const bool discards = link.api == QLatin1String("Discard") && key == QLatin1String("RememberDiscarded");
            if (!destroys && !sacrifices && !discards) {
                return QStringLiteral("repeat:RepeatEach.remembered-from:%1.%2").arg(link.api, key);
            }
            produced = true;
            leavesBattlefield = leavesBattlefield || destroys || sacrifices;
        }
    }
    if (!produced) {
        return QStringLiteral("repeat:RepeatEach.remembered-no-producer");
    }
    for (const Server_Card *card : cards) {
        const Server_CardZone *zone = card ? card->getZone() : nullptr;
        if (!zone || !zone->getPlayer() || (leavesBattlefield && zone->getName() != QLatin1String(ZoneNames::TABLE))) {
            return QStringLiteral("repeat:RepeatEach.remembered-controller-unknown");
        }
    }
    return {};
}

QList<Server_Player *> inTurnOrderFrom(const Server_Game *game,
                                       const QList<Server_Player *> &each,
                                       const Server_Player *caster,
                                       bool afterCaster)
{
    QList<int> seats = game->getSeatOrder();
    for (const Server_Player *p : each) {
        if (!seats.contains(p->getPlayerId())) {
            seats.append(p->getPlayerId()); // as nextTurn() does for a player without a seat
        }
    }
    if (game->isTurnOrderReversed()) {
        std::reverse(seats.begin(), seats.end());
    }
    const qsizetype from = qMax(seats.indexOf(caster->getPlayerId()) + (afterCaster ? 1 : 0), qsizetype(0));
    QList<Server_Player *> ordered;
    for (qsizetype i = 0; i < seats.size(); ++i) {
        const int id = seats[(from + i) % seats.size()];
        for (Server_Player *p : each) {
            if (p->getPlayerId() == id) {
                ordered.append(p);
            }
        }
    }
    return ordered;
}

} // namespace effectsupport
