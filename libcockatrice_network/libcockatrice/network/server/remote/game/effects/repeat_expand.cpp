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
#include <libcockatrice/rules/paused_pick.h>
#include <libcockatrice/rules/planned_set_zones.h>
#include <libcockatrice/rules/repeat_each.h>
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
    // #2900: an optional Repeat ("you may repeat this process") plans its first pass only, like a stop form. The
    // resolver runs it and asks at the marker, once the players have seen what the pass did.
    const bool optional = rules::isOptionalRepeat(link);
    // a fixed-count Repeat whose pass asks an optional discard is planned a pass at a time too (rules::passAsks)
    const bool stops = optional || hasRepeatStop(link) || (ctx.svars && rules::passAsks(link, *ctx.svars));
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
    if ((optional ? qMin(times, 1) : times) * passLinks > 64) { // an optional Repeat plans one pass at a time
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

/// Counts the planned Remembered or Imprinted set in the zone a `Count$Valid<Zone> ...Is(Remembered|Imprinted)`
/// check names, when the pass puts the set there (the same model the support check reads). @p zone is the match of
/// that form against the check's SVar body.
bool countPlannedSetInZone(const QRegularExpressionMatch &zone,
                           const QList<rules::ScriptAbility> &pass,
                           const EffectPlanContext &ctx,
                           int *out,
                           bool live)
{
    if (!ctx.remembered || !ctx.library) {
        return false;
    }
    const QString counted = rules::countedZone(zone.captured(1));
    const bool imprinted = zone.captured(2) == QLatin1String("Imprinted");
    static const QMap<QString, QString> noSvars;
    const QPair<QString, QString> zones = rules::plannedSetZones(pass, ctx.svars ? *ctx.svars : noSvars);
    if (counted.isEmpty() || (!live && (imprinted ? zones.second : zones.first) != counted)) {
        return false;
    }
    // t8-988: after the pass ran, only the cards of the set that really are in the counted zone count.
    static const QMap<QString, QString> zoneNames = {
        {QStringLiteral("Battlefield"), QString::fromLatin1(ZoneNames::TABLE)},
        {QStringLiteral("Hand"), QString::fromLatin1(ZoneNames::HAND)},
        {QStringLiteral("Exile"), QString::fromLatin1(ZoneNames::EXILE)},
        {QStringLiteral("Graveyard"), QString::fromLatin1(ZoneNames::GRAVE)},
        {QStringLiteral("Library"), QString::fromLatin1(ZoneNames::DECK)}};
    if (live && !zoneNames.contains(counted)) {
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
        if (live && card->getZone()->getName() != zoneNames.value(counted)) {
            continue;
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

/// How many of the imprinted cards match @p present, with `Remembered` in it read as this resolve's remembered set.
bool imprintedMatching(const QString &present, const EffectPlanContext &ctx, int *out)
{
    if (!ctx.remembered || !ctx.library || !ctx.remembered->produced) {
        return false;
    }
    const rules::ValidSelector valid = rules::ValidSelector::parse(present);
    if (!valid.isSupported()) {
        return false;
    }
    int count = 0;
    for (const Server_Card *card : ctx.remembered->imprinted) {
        if (!card || !card->getZone()) {
            return false;
        }
        const bool mine = card->getZone()->getPlayer() == ctx.caster;
        rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, mine);
        applyRememberedRef(facts, *ctx.library, ctx.remembered);
        const rules::Match match = valid.matches(facts);
        if (match == rules::Match::Unknown) {
            return false;
        }
        count += match == rules::Match::Yes ? 1 : 0;
    }
    *out = count;
    return true;
}

} // namespace

RepeatVerdict
repeatVerdict(const rules::ScriptAbility &marker, EffectPlanContext ctx, int passes, QString *why, bool live)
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
    if (!hasRepeatStop(marker)) {
        return RepeatVerdict::Again; // an optional Repeat with no stop condition: only the players' answer ends it
    }
    const QString svarKey = marker.param(QStringLiteral("RepeatCheckSVar")).trimmed();
    const QString defined = marker.param(QStringLiteral("RepeatDefined")).trimmed();
    const QString present = marker.param(QStringLiteral("RepeatPresent")).trimmed();
    // Forge reads only RepeatCompare$ for RepeatDefined/RepeatPresent, and RepeatSVarCompare$ for RepeatCheckSVar.
    // With both given, each check is tested on its own and the loop goes on only while every one holds.
    auto test = [&](const QString &compareKey, bool svarCheck, bool *again) {
        rules::ConditionCompare cmp; // Forge default: GE 1
        if (marker.has(compareKey) && !rules::ConditionCompare::parse(marker.param(compareKey), cmp)) {
            *why = QStringLiteral("repeat:check:compare");
            return false;
        }
        int left = 0;
        int right = cmp.value;
        bool ok = true;
        RememberedCards view;
        EffectPlanContext local = ctx;
        if (svarCheck) {
            static const QRegularExpression zoneSet(QStringLiteral("^Count\\$Valid(\\w*) .*Is(Remembered|Imprinted)"));
            const QRegularExpressionMatch zone =
                ctx.svars ? zoneSet.match(ctx.svars->value(svarKey).trimmed()) : QRegularExpressionMatch();
            if (zone.hasMatch()) {
                // the planned set reaches the zone the check counts: read the set, not the cards' live zones
                ok = countPlannedSetInZone(zone, passLinks, ctx, &left, live);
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
                local.remembered = &view;
                if (defined == QLatin1String("Imprinted") && present.contains(QLatin1String("Remembered"))) {
                    // t8-988: `RepeatDefined$ Imprinted | RepeatPresent$ Card.sharesNameWith Remembered` (Tainted
                    // Pact): each imprinted card against the remembered set, not against the imprinted cards.
                    ok = imprintedMatching(present, ctx, &left);
                } else {
                    ok = evalAmount(present.isEmpty() ? QStringLiteral("Remembered$Amount")
                                                      : QStringLiteral("Remembered$Valid ") + present,
                                    local, &left);
                }
            }
        } else {
            ok = evalAmount(QStringLiteral("Count$Valid ") + present, ctx, &left);
        }
        if (ok && !cmp.operandSVar.isEmpty()) {
            ok = evalAmount(cmp.operandSVar, local, &right);
        }
        if (!ok) {
            *why = QStringLiteral("repeat:check:unreadable");
            return false;
        }
        *again = cmp.test(left, right);
        return true;
    };
    bool again = true;
    if (!svarKey.isEmpty()) {
        bool one = false;
        if (!test(QStringLiteral("RepeatSVarCompare"), true, &one)) {
            return RepeatVerdict::Refuse;
        }
        again = one;
    }
    if (!defined.isEmpty() || !present.isEmpty()) {
        bool one = false;
        if (!test(QStringLiteral("RepeatCompare"), false, &one)) {
            return RepeatVerdict::Refuse;
        }
        again = again && one;
    }
    return again ? RepeatVerdict::Again : RepeatVerdict::Stop;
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
            // T8-675: forgetting the imprinted cards only narrows the set, which was planned with them gone.
            if (link.api == QLatin1String("Bookkeeping") && key == QLatin1String("ForgetObjects") &&
                param.second.trimmed() == QLatin1String("Imprinted")) {
                continue;
            }
            // Soul of Emancipation: `RememberTargets$` on a Destroy remembers the chosen targets themselves, which
            // are still on the battlefield, under their controllers, while the chain is planned (CR 608.2c).
            const bool destroys = ((link.api == QLatin1String("Destroy") || link.api == QLatin1String("DestroyAll")) &&
                                   key == QLatin1String("RememberDestroyed")) ||
                                  (link.api == QLatin1String("Destroy") && key == QLatin1String("RememberTargets"));
            const bool sacrifices =
                link.api == QLatin1String("Sacrifice") && key == QLatin1String("RememberSacrificed");
            const bool discards = link.api == QLatin1String("Discard") && key == QLatin1String("RememberDiscarded");
            // VOTE-COUNTS: a card vote that keeps every voted card (the cards stay where they were).
            const bool votes = link.api == QLatin1String("Vote") && key == QLatin1String("RememberVotedObjects");
            // T8-789: a TapAll that remembers what it tapped; the permanents stay on the battlefield.
            const bool taps = link.api == QLatin1String("TapAll") && key == QLatin1String("RememberTapped");
            // TOKEN-MEMORY: a Token that remembers the tokens it makes; they stay on the battlefield once made.
            const bool tokens = link.api == QLatin1String("Token") && key == QLatin1String("RememberTokens");
            if (!destroys && !sacrifices && !discards && !votes && !taps && !tokens) {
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

QString imprintedRepeatBlocker(const QList<rules::ScriptAbility> &links,
                               int marker,
                               const QList<Server_Card *> &cards,
                               bool typesLoop)
{
    for (int i = 0; i < marker && i < links.size(); ++i) {
        const rules::ScriptAbility &link = links.at(i);
        for (const auto &param : link.params) {
            if (param.first.startsWith(QLatin1String("Imprint")) &&
                param.second.trimmed().compare(QLatin1String("False"), Qt::CaseInsensitive) != 0 &&
                !(link.api == QLatin1String("DigUntil") && param.first == QLatin1String("ImprintFound")) &&
                !(typesLoop && link.api == QLatin1String("PeekAndReveal") &&
                  param.first == QLatin1String("ImprintRevealed"))) {
                return QStringLiteral("repeat:RepeatEach.imprinted-from:%1.%2").arg(link.api, param.first);
            }
        }
    }
    if (!rules::imprintedPoolSplicable(links, marker, {}, typesLoop)) {
        return QStringLiteral("repeat:RepeatEach.imprinted-no-producer");
    }
    for (const Server_Card *card : cards) {
        const Server_CardZone *zone = card ? card->getZone() : nullptr;
        if (!zone || !zone->getPlayer()) {
            return QStringLiteral("repeat:RepeatEach.imprinted-controller-unknown");
        }
    }
    return {};
}

QList<Server_Player *> inTurnOrderFrom(const Server_Game *game,
                                       const QList<Server_Player *> &each,
                                       const Server_Player *caster,
                                       bool afterCaster)
{
    if (!game || !caster) {
        return {};
    }
    const QList<int> seats = game->seatsFrom(caster->getPlayerId(), game->turnOrderStep());
    if (seats.isEmpty()) {
        return {};
    }
    qsizetype from = 0;
    if (seats.first() == caster->getPlayerId()) {
        from = afterCaster ? 1 : 0;
    }
    QList<Server_Player *> ordered;
    for (qsizetype i = 0; i < seats.size(); ++i) {
        const int id = seats.at((from + i) % seats.size());
        for (Server_Player *p : each) {
            if (p && p->getPlayerId() == id) {
                ordered.append(p);
            }
        }
    }
    // A player without a seat follows the seated ones, as nextTurn() does.
    for (Server_Player *p : each) {
        if (p && !ordered.contains(p)) {
            ordered.append(p);
        }
    }
    return ordered;
}

} // namespace effectsupport
