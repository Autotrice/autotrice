#include "server_grid_grouping.h"

#include "../server.h"
#include "../server_room.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_mana.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <QMap>
#include <QScopeGuard>
#include <QStringList>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/valid_selector.h>
#include <optional>

namespace
{

QString serializeCopyMods(const CardRulesState::CopyMods &m)
{
    const QString fieldSep = QStringLiteral("\x1f");
    QStringList parts;
    parts << QStringLiteral("n=") + m.newName;
    parts << QStringLiteral("at=") + m.addTypes.join(QLatin1Char(','));
    parts << QStringLiteral("ak=") + m.addKeywords.join(QLatin1Char(','));
    parts << QStringLiteral("sc=") +
                 (m.setsColor ? QStringLiteral("1:") + m.colors.join(QLatin1Char(',')) : QStringLiteral("0"));
    parts << QStringLiteral("nmc=") + (m.noManaCost ? QStringLiteral("1") : QStringLiteral("0"));
    parts << QStringLiteral("ac=") + m.addColors.join(QLatin1Char(','));
    parts << QStringLiteral("rct=") + (m.removeCardTypes ? QStringLiteral("1") : QStringLiteral("0"));
    parts << QStringLiteral("rst=") + (m.removeSubTypes ? QStringLiteral("1") : QStringLiteral("0"));
    parts << QStringLiteral("sct=") + (m.setsCreatureTypes
                                           ? QStringLiteral("1:") + m.creatureTypes.join(QLatin1Char(','))
                                           : QStringLiteral("0"));
    parts << QStringLiteral("sp=") +
                 (m.setsPower ? QStringLiteral("1:") + QString::number(m.power) : QStringLiteral("0"));
    parts << QStringLiteral("st=") +
                 (m.setsToughness ? QStringLiteral("1:") + QString::number(m.toughness) : QStringLiteral("0"));
    parts << QStringLiteral("nl=") + (m.nonLegendary ? QStringLiteral("1") : QStringLiteral("0"));
    parts << QStringLiteral("ga=") + m.grantedAbility;
    parts << QStringLiteral("cf=") + m.copyFace;
    return parts.join(fieldSep);
}

QString identicalTokenKey(const Server_Card *c)
{
    if (!c->getDestroyOnZoneChange()) {
        return {};
    }
    const QString sep = QStringLiteral("\x1e");
    const CardRulesState::CopyMods &mods = c->getCopyMods();
    if (!c->getCopyOf().isEmpty() && mods.copyTokenScript.isEmpty()) {
        return QStringLiteral("tokcopy:") + c->getCopyOf() + sep + serializeCopyMods(mods);
    }
    if (!c->getTokenScript().isEmpty() || !mods.copyTokenScript.isEmpty()) {
        const QString script = !mods.copyTokenScript.isEmpty() ? mods.copyTokenScript : c->getTokenScript();
        return QStringLiteral("tokscript:") + script + sep + c->getName() + sep + c->getTokenTypes() + sep +
               c->getColor() + sep + c->getBasePT() + sep + serializeCopyMods(mods);
    }
    return QStringLiteral("tokmanual:") + c->getName() + sep + c->getManualTypes().join(QLatin1Char(' ')) + sep +
           c->getColor() + sep + c->getBasePT() + sep + c->getAnnotation();
}

bool printedTypeHasLand(const Server_Card *c,
                        int y,
                        const rules::CardScriptLibrary &library,
                        const QString &activeFaceOverride = QString())
{
    if (y == 2) {
        return true;
    }
    if (c->getManualTypes().contains(QStringLiteral("Land"))) {
        return true;
    }
    if (c->getTokenTypes().split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QStringLiteral("Land"))) {
        return true;
    }
    if (const serverrules::FaceChoice chosen = serverrules::chooseFace(library, c, activeFaceOverride)) {
        if (chosen.script->faces[chosen.face]
                .types.split(QLatin1Char(' '), Qt::SkipEmptyParts)
                .contains(QStringLiteral("Land"))) {
            return true;
        }
    }
    return false;
}

} // namespace

namespace serverrules
{

int autoGridColumn(Server_Game *game,
                   const Server_CardZone *targetZone,
                   Server_Card *card,
                   int y,
                   bool faceDown,
                   bool dontStack,
                   const QString &activeFaceOverride)
{
    if (!targetZone || !targetZone->hasCoords()) {
        return 0;
    }
    const rules::CardScriptLibrary *library =
        (game && game->getRoom()) ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    if (!game || !game->getAutomateCardEffects() || !library) {
        return targetZone->getFreeGridColumn(-1, y, card ? card->getName() : QString(), dontStack || faceDown);
    }
    if (dontStack || faceDown || !card || !card->getAttachedCards().isEmpty()) {
        return targetZone->getEmptyGridColumn(y);
    }

    Server_Player *player = qobject_cast<Server_Player *>(targetZone->getPlayer());
    std::optional<bool> typesMutableCache;
    auto isTypesMutable = [&]() {
        if (!typesMutableCache.has_value()) {
            typesMutableCache = anyTypeChangingStatic(livePlayers(game), *library);
        }
        return *typesMutableCache;
    };

    // Fast path: non-land cards/tokens when no type-changing static is active never need BoardEvalScope, factsOf(), or
    // temporary zone binding, preserving any caller BoardEvalScope (such as TokenFactsBatch during mass token
    // creation).
    const bool enteringMayBeLand = printedTypeHasLand(card, y, *library, activeFaceOverride) || isTypesMutable();
    if (!enteringMayBeLand && !card->getDestroyOnZoneChange()) {
        return targetZone->getEmptyGridColumn(y);
    }

    // Temporarily bind an entering card only when we actually need factsOf() or landTapManaSignature() on it.
    // EvalScope is declared after restoreCard so it destructs before the card fields are restored, and we invalidate
    // the active cache only if we actually mutated the card's zone/face while a cache was live.
    Server_CardZone *oldZone = card->getZone();
    const bool oldFaceDown = card->getFaceDown();
    const QString oldActiveFace = card->getActiveFace();
    const bool needsBind =
        enteringMayBeLand && ((oldZone != targetZone) || oldFaceDown ||
                              (!activeFaceOverride.isEmpty() && oldActiveFace != activeFaceOverride));
    bool bound = false;
    if (needsBind) {
        card->setZone(const_cast<Server_CardZone *>(targetZone));
        card->setFaceDown(false);
        if (!activeFaceOverride.isEmpty()) {
            card->setActiveFace(activeFaceOverride);
        }
        bound = true;
        if (activeEvalCache(game)) {
            invalidateActiveEvalCache(game);
        }
    }
    const auto restoreCard = qScopeGuard([&] {
        if (bound) {
            card->setZone(oldZone);
            card->setFaceDown(oldFaceDown);
            card->setActiveFace(oldActiveFace);
            if (activeEvalCache(game)) {
                invalidateActiveEvalCache(game);
            }
        }
    });
    std::optional<BoardEvalScope> evalScope;

    auto keyOf = [&](const Server_Card *c, bool mayBeLand) -> QString {
        if (!c || c->getFaceDown() || !c->getAttachedCards().isEmpty()) {
            return {};
        }
        bool isLand = false;
        bool isCreature = false;
        if (mayBeLand) {
            if (!evalScope.has_value()) {
                evalScope.emplace(game, *library);
            }
            const rules::CardFacts facts = factsOf(*library, c, true, false);
            isCreature = facts.types.contains(QStringLiteral("Creature"));
            isLand = facts.types.contains(QStringLiteral("Land"));
        }
        if (isLand && !isCreature) {
            if (!player) {
                return {};
            }
            if (!evalScope.has_value()) {
                evalScope.emplace(game, *library);
            }
            const QString sig = landTapManaSignature(game, player, *library, c);
            if (!sig.isEmpty()) {
                return QStringLiteral("land:") + sig;
            }
            if (c->getDestroyOnZoneChange()) {
                return identicalTokenKey(c);
            }
            return {};
        }
        if (!c->getDestroyOnZoneChange()) {
            return {};
        }
        return identicalTokenKey(c);
    };

    const QString enteringKey = keyOf(card, enteringMayBeLand);
    if (enteringKey.isEmpty()) {
        return targetZone->getEmptyGridColumn(y);
    }

    const bool wantToken = enteringKey.startsWith(QLatin1String("tok"));
    const QMap<int, Server_Card *> &coordMap = targetZone->getCoordinateMap().value(y);
    int lastBase = -1;
    for (auto it = coordMap.constBegin(); it != coordMap.constEnd(); ++it) {
        const int baseX = (it.key() / 3) * 3;
        if (baseX == lastBase) {
            continue;
        }
        lastBase = baseX;
        if (coordMap.contains(baseX) && coordMap.contains(baseX + 1) && coordMap.contains(baseX + 2)) {
            continue;
        }
        bool allMatch = true;
        bool anyOccupant = false;
        for (int offset = 0; offset < 3; ++offset) {
            const Server_Card *occ = coordMap.value(baseX + offset, nullptr);
            if (!occ) {
                continue;
            }
            anyOccupant = true;
            if (occ->getFaceDown() || !occ->getAttachedCards().isEmpty()) {
                allMatch = false;
                break;
            }
            if (wantToken && (!occ->getDestroyOnZoneChange() || identicalTokenKey(occ) != enteringKey)) {
                allMatch = false;
                break;
            }
            const bool occMayBeLand = printedTypeHasLand(occ, y, *library) || isTypesMutable();
            if (keyOf(occ, occMayBeLand) != enteringKey) {
                allMatch = false;
                break;
            }
        }
        if (anyOccupant && allMatch) {
            if (!coordMap.contains(baseX)) {
                return baseX;
            }
            if (!coordMap.contains(baseX + 1)) {
                return baseX + 1;
            }
            return baseX + 2;
        }
    }
    return targetZone->getEmptyGridColumn(y);
}

} // namespace serverrules
