// Airbend (Avatar: The Last Airbender): the resolve side. The support side is libcockatrice/rules/effects/airbend.cpp.
//
// "To airbend a permanent or card, exile it. If a card is exiled this way, its owner may cast it from exile by paying
// {2} rather than paying its mana cost."
// The exile is the ChangeZone move the link stands for (Origin$ Battlefield and/or Stack, Destination$ Exile), planned
// by the ChangeZone handler so its move and undo are the ordinary ones. The permission is a stored play grant on each
// exiled card: its owner may play it from exile, and the alternative mana cost {2} prices the cast while it is cast
// through that grant (server_play_permissions).

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_play_permissions.h"
#include "../server_player.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

const QString kFamily = QStringLiteral("Airbend");

/// The ChangeZone link an Airbend link stands for: the same subject, exiled and remembered for the later links.
rules::ScriptAbility exileLink(const rules::ScriptAbility &link)
{
    rules::ScriptAbility move = link;
    move.api = QStringLiteral("ChangeZone");
    QString origin = QStringLiteral("Battlefield");
    if (link.has(QStringLiteral("TgtZone"))) {
        QStringList zones;
        for (const QString &raw : link.param(QStringLiteral("TgtZone")).split(QLatin1Char(','))) {
            const QString zone = raw.trimmed();
            if (zone == QLatin1String("Stack")) {
                zones.append(QStringLiteral("Stack"));
            } else if (zone == QLatin1String("Battlefield")) {
                zones.append(QStringLiteral("Battlefield"));
            }
        }
        if (!zones.isEmpty()) {
            origin = zones.join(QLatin1Char(','));
        }
    }
    move.params.removeIf([](const QPair<QString, QString> &pair) {
        return pair.first == QLatin1String("Origin") || pair.first == QLatin1String("Destination") ||
               pair.first == QLatin1String("RememberChanged");
    });
    move.params.append({QStringLiteral("Origin"), origin});
    move.params.append({QStringLiteral("Destination"), QStringLiteral("Exile")});
    move.params.append({QStringLiteral("RememberChanged"), QStringLiteral("True")});
    return move;
}

/// "player,cardPlayer,zone,card,srcPlayer,srcCard": what PlayPermissionBook::remove matches on.
QString grantKey(const serverrules::PlayPermission &g)
{
    return QStringLiteral("%1,%2,%3,%4,%5,%6")
        .arg(g.playerId)
        .arg(g.cardPlayerId)
        .arg(g.zone)
        .arg(g.cardId)
        .arg(g.sourcePlayerId)
        .arg(g.sourceCardId);
}

serverrules::PlayPermission grantOfKey(const QString &key)
{
    serverrules::PlayPermission g;
    const QStringList parts = key.split(QLatin1Char(','));
    if (parts.size() == 6) {
        g.playerId = parts[0].toInt();
        g.cardPlayerId = parts[1].toInt();
        g.zone = parts[2];
        g.cardId = parts[3].toInt();
        g.sourcePlayerId = parts[4].toInt();
        g.sourceCardId = parts[5].toInt();
    }
    return g;
}

bool sameGrant(const serverrules::PlayPermission &a, const serverrules::PlayPermission &b)
{
    return a.playerId == b.playerId && a.cardPlayerId == b.cardPlayerId && a.zone == b.zone && a.cardId == b.cardId &&
           a.sourcePlayerId == b.sourcePlayerId && a.sourceCardId == b.sourceCardId;
}

/// The play permission of an airbent card: its owner may play it from exile, for {2} instead of its mana cost, while
/// it stays there (the grant has no source card, so only the card leaving its zone ends it).
class AirbendGrantEffect : public PlannedEffect
{
public:
    AirbendGrantEffect(Server_Game *_game, QList<Server_Card *> _cards, int _airbenderId)
        : game(_game), cards(std::move(_cards)), airbenderId(_airbenderId)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        QStringList keys;
        for (Server_Card *card : cards) {
            const Server_CardZone *zone = card ? card->getZone() : nullptr;
            if (!zone || zone->getName() != QLatin1String(ZoneNames::EXILE)) {
                continue; // it left before this ran (or was a token that ceased to exist)
            }
            Server_Player *owner = qobject_cast<Server_Player *>(zone->getPlayer());
            if (!owner) {
                continue;
            }
            serverrules::PlayPermission grant;
            grant.playerId = owner->getPlayerId();
            grant.cardPlayerId = owner->getPlayerId();
            grant.zone = QString::fromLatin1(ZoneNames::EXILE);
            grant.cardId = card->getId();
            grant.sourcePlayerId = airbenderId;
            grant.sourceCardId = -1; // outlives its source: the card's stay in exile is the limit
            grant.sourceZone = QString();
            grant.duration = serverrules::PlayDuration::WhileSource;
            grant.epoch = game->getTurnHistoryEpoch();
            grant.altManaCost = QStringLiteral("2");
            grant.reason = serverrules::PlayReason::Other;
            grant.card = card;
            grant.cardZoneChanges = card->getZoneChanges();
            game->getPlayBook().add(grant);
            keys.append(grantKey(grant));
        }
        if (keys.isEmpty()) {
            return;
        }
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = game->getActivePlayer();
        step.data.insert(QStringLiteral("grants"), keys.join(QLatin1Char(';')));
        undoSteps.append(step);
    }

    Server_Game *game;
    QList<Server_Card *> cards;
    int airbenderId;
};

class AirbendHandler : public EffectHandler
{
public:
    AirbendHandler() : zone(effecthandlers::makeZoneHandler())
    {
    }

    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Airbend")};
    }

    bool multipleTargets() const override
    {
        return true;
    }

    QStringList targetZonesFor(const rules::ScriptAbility &link) const override
    {
        QStringList zones = zone->targetZonesFor(exileLink(link));
        zones.removeAll(QString::fromLatin1(ZoneNames::GRAVE)); // Airbend never picks a card in a graveyard
        return zones;
    }

    bool legalTargets(const rules::ScriptAbility &link,
                      const EffectPlanContext &ctx,
                      const Server_Card *spell,
                      Response_ValidTargets &out) const override
    {
        return zone->legalTargets(exileLink(link), ctx, spell, out);
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (!ctx.caster) {
            return QStringLiteral("Airbend needs the player who airbends; do it by hand");
        }
        QList<Server_Card *> subjects;
        const auto keep = [&](Server_Card *card) {
            if (card && !subjects.contains(card) && !(ctx.isLeaving && ctx.isLeaving(card))) {
                subjects.append(card);
            }
        };
        if (link.has(QStringLiteral("ValidTgts"))) {
            for (const EffectTarget &target : ctx.targets) {
                keep(target.card);
            }
            if (subjects.isEmpty()) {
                keep(ctx.targetCard);
            }
        } else {
            const QString defined = link.param(QStringLiteral("Defined")).trimmed();
            QList<EffectTarget> named;
            const QString reason = definedresolver::resolveCards(
                rules::DefinedSpec::parse(defined.isEmpty() ? QStringLiteral("Self") : defined), ctx, ZoneNames::TABLE,
                named);
            if (!reason.isEmpty()) {
                return reason;
            }
            for (const EffectTarget &target : named) {
                keep(target.card);
            }
        }
        const QString reason = zone->plan(exileLink(link), ctx, out);
        if (!reason.isEmpty()) {
            return reason;
        }
        if (!subjects.isEmpty()) {
            out.effects.append(std::make_shared<AirbendGrantEffect>(ctx.game, subjects, ctx.caster->getPlayerId()));
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        for (const QString &key :
             step.data.value(QStringLiteral("grants")).toString().split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
            const serverrules::PlayPermission wanted = grantOfKey(key);
            bool found = false;
            for (const serverrules::PlayPermission &grant : game->getPlayBook().all()) {
                found = found || sameGrant(grant, wanted);
            }
            if (!found) {
                return QStringLiteral("the airbent card's play permission has already been used or undone");
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        for (const QString &key :
             step.data.value(QStringLiteral("grants")).toString().split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
            game->getPlayBook().remove(grantOfKey(key));
        }
    }

private:
    std::shared_ptr<const EffectHandler> zone;
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeAirbendHandler()
{
    return std::make_shared<AirbendHandler>();
}
