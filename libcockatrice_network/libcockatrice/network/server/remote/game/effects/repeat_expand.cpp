// ALTER-REPEAT: the resolve side of `Repeat` (the support check is libcockatrice_rules effects/repeat.cpp). The
// resolver's expand step plans the RepeatSubAbility$ chain MaxRepeat$ times in a row, each pass after the last.

#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <QRegularExpression>
#include <algorithm>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

namespace effectsupport
{

void repeatPasses(const rules::ScriptAbility &link,
                  EffectPlanContext ctx,
                  const QList<Server_Player *> &players,
                  bool *halted,
                  QString *refusal,
                  const std::function<void(const rules::ScriptAbility &pass)> &pass,
                  bool *lazy)
{
    ctx.players = players;
    const bool stops = hasRepeatStop(link);
    if (lazy) {
        *lazy = stops;
    }
    const QString head = link.param(QStringLiteral("RepeatSubAbility")).trimmed();
    const rules::ScriptAbility first =
        ctx.svars ? rules::ScriptAbility::parse(ctx.svars->value(head)) : rules::ScriptAbility();
    int times = 0;
    if (stops && first.isValid() && !link.has(QStringLiteral("MaxRepeat"))) {
        times = 1; // RP1: do-while, the first pass always runs; the marker measures whether another follows
    } else if (!first.isValid() || !amountOf(link, QStringLiteral("MaxRepeat"), ctx, &times)) {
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
    if (stops && times > 1) {
        times = 1; // MaxRepeat caps the marker's passes; only the first is planned here
    }
    for (int i = 0; i < times && !*halted; ++i) {
        pass(first);
    }
}

bool hasRepeatStop(const rules::ScriptAbility &link)
{
    return link.has(QStringLiteral("RepeatCheckSVar")) || link.has(QStringLiteral("RepeatDefined")) ||
           link.has(QStringLiteral("RepeatPresent"));
}

namespace
{

/// The zone a `Valid<Zone>` count reads: `Count$Valid` counts the battlefield, `Count$ValidExile` exile, and so on.
/// Empty when the suffix names no zone. Parity with rules/effects/repeat.cpp.
QString countedZone(const QString &validSuffix)
{
    static const QSet<QString> zones = {"Exile", "Hand", "Graveyard", "Library", "Command", "Stack"};
    if (validSuffix.isEmpty() || validSuffix == QLatin1String("Battlefield")) {
        return QStringLiteral("Battlefield");
    }
    return zones.contains(validSuffix) ? validSuffix : QString();
}

/// Where a planned set goes after @p zone: a disagreement is "?" (it can match no count zone).
QString mergeZone(const QString &known, const QString &zone)
{
    if (zone.isEmpty()) {
        return known;
    }
    if (known.isEmpty()) {
        return zone;
    }
    return known == zone ? known : QStringLiteral("?");
}

/// What one planned pass does to the Remembered and Imprinted sets, as far as its links say.
struct PlannedSetWalk
{
    QString remembered;
    QString imprinted;
    bool clearedRemembered = false;
    bool clearedImprinted = false;
};

void walkPlannedSetZones(const QList<rules::ScriptAbility> &links,
                         const QMap<QString, QString> &svars,
                         PlannedSetWalk &walk,
                         int depth)
{
    static const QStringList rememberKeys = {
        QStringLiteral("RememberChanged"),    QStringLiteral("RememberMilled"),    QStringLiteral("RememberFound"),
        QStringLiteral("RememberTargets"),    QStringLiteral("RememberLKI"),       QStringLiteral("Remember"),
        QStringLiteral("RememberSacrificed"), QStringLiteral("RememberDiscarded"), QStringLiteral("RememberDestroyed")};
    static constexpr int kMaxNestedLinks = 16;
    const auto destination = [](const rules::ScriptAbility &link) {
        for (const char *key : {"DestinationZone", "Destination"}) {
            const QStringList zones = link.param(QString::fromLatin1(key)).split(QLatin1Char(','), Qt::SkipEmptyParts);
            QString one;
            for (const QString &zone : zones) {
                const QString trimmed = zone.trimmed();
                if (trimmed.isEmpty()) {
                    continue;
                }
                if (!one.isEmpty() && one != trimmed) {
                    return QString();
                }
                one = trimmed;
            }
            if (!one.isEmpty()) {
                return one;
            }
        }
        return QString();
    };
    for (const rules::ScriptAbility &link : links) {
        if (link.api == QLatin1String("Cleanup")) {
            if (link.param(QStringLiteral("ClearRemembered"))
                    .trimmed()
                    .compare(QLatin1String("True"), Qt::CaseInsensitive) == 0) {
                walk.remembered.clear();
                walk.clearedRemembered = true;
            }
            if (link.param(QStringLiteral("ClearImprinted"))
                    .trimmed()
                    .compare(QLatin1String("True"), Qt::CaseInsensitive) == 0) {
                walk.imprinted.clear();
                walk.clearedImprinted = true;
            }
            continue;
        }
        if (link.api == QLatin1String("RepeatEach") && depth < 3) {
            // A per-player pass runs its own chain once for each player: follow it to see where it puts the sets.
            QList<rules::ScriptAbility> each;
            for (QString key = link.param(QStringLiteral("RepeatSubAbility")).trimmed();
                 !key.isEmpty() && each.size() < kMaxNestedLinks;) {
                const rules::ScriptAbility one = rules::ScriptAbility::parse(svars.value(key));
                if (!one.isValid()) {
                    break;
                }
                each.append(one);
                key = one.param(QStringLiteral("SubAbility")).trimmed();
            }
            walkPlannedSetZones(each, svars, walk, depth + 1);
            continue;
        }
        const QString to = destination(link);
        if (link.has(QStringLiteral("ImprintCards"))) {
            walk.imprinted = mergeZone(walk.imprinted, walk.remembered);
        }
        bool remembers = false;
        for (const QString &key : rememberKeys) {
            remembers = remembers || link.has(key);
        }
        if (remembers) {
            walk.remembered = mergeZone(walk.remembered, to);
        }
        if (link.has(QStringLiteral("Imprint")) || link.has(QStringLiteral("ImprintFound"))) {
            walk.imprinted = mergeZone(walk.imprinted, to);
        }
    }
}

/// Where the pass leaves its planned Remembered and Imprinted sets, as far as its links (and the chains nested in
/// them) say: the destination of the links that move them (kept through links that only add to them), starting over
/// after a Cleanup clears them. Empty when no link says where they go, "?" when the links disagree. Parity with
/// rules/effects/repeat.cpp.
QPair<QString, QString> plannedSetZones(const QList<rules::ScriptAbility> &pass, const QMap<QString, QString> &svars)
{
    PlannedSetWalk walk;
    walkPlannedSetZones(pass, svars, walk, 0);
    // only a set the pass cleared is the pass's own: the cards already there before it are not modelled
    return {walk.clearedRemembered ? walk.remembered : QStringLiteral("?"),
            walk.clearedImprinted ? walk.imprinted : QStringLiteral("?")};
}

/// Counts the planned Remembered or Imprinted set in the zone a `Count$Valid<Zone> ...Is(Remembered|Imprinted)`
/// check names, when the pass puts the set there (the same model the support check reads). @p zone is the match of
/// that form against the check's SVar body.
bool countPlannedSetInZone(const QRegularExpressionMatch &zone,
                           const QList<rules::ScriptAbility> &pass,
                           const EffectPlanContext &ctx,
                           int *out)
{
    if (!ctx.remembered || !ctx.library) {
        return false;
    }
    const QString counted = countedZone(zone.captured(1));
    const bool imprinted = zone.captured(2) == QLatin1String("Imprinted");
    static const QMap<QString, QString> noSvars;
    const QPair<QString, QString> zones = plannedSetZones(pass, ctx.svars ? *ctx.svars : noSvars);
    if (counted.isEmpty() || (imprinted ? zones.second : zones.first) != counted) {
        return false;
    }
    QString filter = zone.captured(0);
    filter.remove(QRegularExpression(QStringLiteral("\\.?Is(?:Remembered|Imprinted)")));
    const QString selector = filter.mid(filter.indexOf(QLatin1Char(' ')) + 1).trimmed();
    const rules::ValidSelector valid = rules::ValidSelector::parse(selector);
    if (!valid.isSupported()) {
        return false;
    }
    int count = 0;
    for (const Server_Card *card : imprinted ? ctx.remembered->imprinted : ctx.remembered->cards) {
        if (!card || !card->getZone()) {
            return false;
        }
        const bool mine = card->getZone()->getPlayer() == ctx.caster;
        const rules::Match match = valid.matches(serverrules::factsOf(*ctx.library, card, mine));
        if (match == rules::Match::Unknown) {
            return false;
        }
        count += match == rules::Match::Yes ? 1 : 0;
    }
    *out = count;
    return true;
}

} // namespace

RepeatVerdict repeatVerdict(const rules::ScriptAbility &marker, EffectPlanContext ctx, int passes, QString *why)
{
    const QString head = marker.param(QStringLiteral("RepeatSubAbility")).trimmed();
    if (!ctx.svars || !rules::ScriptAbility::parse(ctx.svars->value(head)).isValid()) {
        *why = QStringLiteral("repeat:Repeat.unspliced");
        return RepeatVerdict::Refuse;
    }
    QList<rules::ScriptAbility> passLinks;
    for (QString key = head; !key.isEmpty() && passLinks.size() <= 8;) {
        const rules::ScriptAbility one = rules::ScriptAbility::parse(ctx.svars->value(key));
        if (!one.isValid()) {
            break;
        }
        passLinks.append(one);
        key = one.param(QStringLiteral("SubAbility")).trimmed();
    }
    if (marker.has(QStringLiteral("MaxRepeat"))) {
        int max = 0;
        if (!amountOf(marker, QStringLiteral("MaxRepeat"), ctx, &max)) {
            *why = QStringLiteral("repeat:Repeat.MaxRepeat");
            return RepeatVerdict::Refuse;
        }
        if (passes >= max) {
            return RepeatVerdict::Stop;
        }
    }
    const QString svarKey = marker.param(QStringLiteral("RepeatCheckSVar")).trimmed();
    const QString defined = marker.param(QStringLiteral("RepeatDefined")).trimmed();
    const QString present = marker.param(QStringLiteral("RepeatPresent")).trimmed();
    const QString compareKey = (svarKey.isEmpty() && marker.has(QStringLiteral("RepeatCompare")))
                                   ? QStringLiteral("RepeatCompare")
                                   : QStringLiteral("RepeatSVarCompare");
    rules::ConditionCompare cmp; // Forge default: GE 1
    if (marker.has(compareKey) && !rules::ConditionCompare::parse(marker.param(compareKey), cmp)) {
        *why = QStringLiteral("repeat:check:compare");
        return RepeatVerdict::Refuse;
    }
    int left = 0;
    int right = cmp.value;
    bool ok = true;
    RememberedCards view;
    if (!svarKey.isEmpty()) {
        static const QRegularExpression zoneSet(QStringLiteral("^Count\\$Valid(\\w*) .*Is(Remembered|Imprinted)"));
        const QRegularExpressionMatch zone =
            ctx.svars ? zoneSet.match(ctx.svars->value(svarKey).trimmed()) : QRegularExpressionMatch();
        if (zone.hasMatch()) {
            // the planned set reaches the zone the check counts: read the set, not the cards' live zones
            ok = countPlannedSetInZone(zone, passLinks, ctx, &left);
        } else {
            ok = amountOf(marker, QStringLiteral("RepeatCheckSVar"), ctx, &left);
        }
    } else if (!defined.isEmpty()) {
        if (!ctx.remembered || (defined != QLatin1String("Remembered") && defined != QLatin1String("Imprinted"))) {
            ok = false;
        } else {
            view = *ctx.remembered;
            if (defined == QLatin1String("Imprinted")) {
                view.cards = ctx.remembered->imprinted;
            }
            view.produced = true;
            view.amount.reset();
            ctx.remembered = &view;
            ok = evalAmount(present.isEmpty() ? QStringLiteral("Remembered$Amount")
                                              : QStringLiteral("Remembered$Valid ") + present,
                            ctx, &left);
        }
    } else {
        ok = evalAmount(QStringLiteral("Count$Valid ") + present, ctx, &left);
    }
    if (ok && !cmp.operandSVar.isEmpty()) {
        ok = evalAmount(cmp.operandSVar, ctx, &right);
    }
    if (!ok) {
        *why = QStringLiteral("repeat:check:unreadable");
        return RepeatVerdict::Refuse;
    }
    return cmp.test(left, right) ? RepeatVerdict::Again : RepeatVerdict::Stop;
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
