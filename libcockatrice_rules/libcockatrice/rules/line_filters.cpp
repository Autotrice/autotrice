#include "line_filters.h"

#include "cant_action_static.h"
#include "card_script.h"
#include "defined_spec.h"
#include "effects/add_phase.h"
#include "rules_primitives.h"

#include <QRegularExpression>
#include <algorithm>

namespace rules
{

namespace
{

Match allOf(Match a, Match b)
{
    if (a == Match::No || b == Match::No) {
        return Match::No;
    }
    return (a == Match::Unknown || b == Match::Unknown) ? Match::Unknown : Match::Yes;
}

Match either(Match a, Match b)
{
    if (a == Match::Yes || b == Match::Yes) {
        return Match::Yes;
    }
    return (a == Match::Unknown || b == Match::Unknown) ? Match::Unknown : Match::No;
}

Match opposite(Match m)
{
    return m == Match::Yes ? Match::No : m == Match::No ? Match::Yes : Match::Unknown;
}

QStringList wordsOf(const QString &text)
{
    QStringList words;
    for (const QString &word : text.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        words.append(word.trimmed());
    }
    return words;
}

bool isPlayerWord(const QString &word)
{
    return word == QLatin1String("You") || word == QLatin1String("Opponent") || word == QLatin1String("Player");
}

/// A ValidTarget$ alternative that is a player: `You`, `Player.EnchantedBy`, `Opponent`.
bool isPlayerTarget(const QString &word)
{
    return isPlayerWord(word.section(QLatin1Char('.'), 0, 0));
}

/// Whether one of the player words @p names covers a player who is (or isn't) you.
Match namesPlayer(const QStringList &names, Match isYou)
{
    Match m = Match::No;
    for (QString name : names) {
        if (name.startsWith(QLatin1String("Player."))) {
            name.remove(0, 7); // `Player.Opponent`
        }
        m = either(m, name == QLatin1String("Player")     ? Match::Yes
                      : name == QLatin1String("You")      ? isYou
                      : name == QLatin1String("Opponent") ? opposite(isYou)
                                                          : Match::Unknown);
    }
    return m;
}

/// `ValidCause$ Triggered` or `Triggered.<keyword>`; any other cause can't be answered.
Match namesCause(const QStringList &causes, const LineEvent &event)
{
    Match m = Match::No;
    for (const QString &cause : causes) {
        const QString base = cause.section(QLatin1Char('.'), 0, 0);
        const QString keyword = cause.section(QLatin1Char('.'), 1);
        if (base != QLatin1String("Triggered") || event.cause == LineEvent::Cause::Unknown) {
            return Match::Unknown;
        }
        const bool named =
            event.cause == LineEvent::Cause::Trigger && (keyword.isEmpty() || keyword == event.triggerKeyword);
        m = either(m, named ? Match::Yes : Match::No);
    }
    return m;
}

/// Whether one of the steps @p names is among @p phases, the steps that would begin.
Match namesPhase(const QStringList &names, const QList<int> &phases)
{
    if (phases.isEmpty()) {
        return Match::Unknown;
    }
    Match m = Match::No;
    for (const QString &name : names) {
        int phase = -1;
        if (!addphase::phaseNumber(name, &phase)) {
            m = either(m, Match::Unknown);
            continue;
        }
        const bool begins = phases.contains(phase) || (name == QLatin1String("Main") && phases.contains(9));
        m = either(m, begins ? Match::Yes : Match::No);
    }
    return m;
}

} // namespace

LineFilters LineFilters::parse(const ScriptAbility &line)
{
    LineFilters out;
    out.zones = wordsOf(line.param(QStringLiteral("ActiveZones")));
    out.damage = line.api == QLatin1String("DamageDone");
    if (out.damage) {
        out.damageSources = line.param(QStringLiteral("ValidSource")).trimmed();
        out.combat = line.param(QStringLiteral("IsCombat")).trimmed();
        // The card an Effect came from: only the Effect knows it, the selector would read it as the line's holder.
        out.unreadSource = out.damageSources.contains(QLatin1String("EffectSource"));
        out.damageSource = ValidSelector::parse(readColorSources(out.damageSources));
    } else {
        out.sources = wordsOf(line.param(QStringLiteral("ValidSource")));
    }
    out.causes = wordsOf(line.param(QStringLiteral("ValidCause")));
    out.counterType = line.param(QStringLiteral("ValidCounterType")).trimmed();

    out.phases = wordsOf(line.param(QStringLiteral("Phase")));

    // `ValidLKI$` is the card as it last was in the zone it leaves.
    QStringList cardWords = wordsOf(
        line.param(line.has(QStringLiteral("ValidCard")) ? QStringLiteral("ValidCard") : QStringLiteral("ValidLKI")));
    out.players = wordsOf(line.param(QStringLiteral("ValidPlayer")));
    for (const QString &word : wordsOf(line.param(QStringLiteral("ValidObject")))) {
        (isPlayerWord(word) ? out.players : cardWords).append(word);
    }
    for (const QString &word : out.damage ? wordsOf(line.param(QStringLiteral("ValidTarget"))) : QStringList()) {
        (isPlayerTarget(word) ? out.players : cardWords).append(word);
        out.unreadTarget = out.unreadTarget || word.contains(QLatin1String("EffectSource"));
    }
    if (cardWords.isEmpty() && out.players.isEmpty()) {
        out.anyCard = true; // no subject named: every card and every player
        out.players.append(QStringLiteral("Player"));
    }
    out.cards = out.anyCard || !cardWords.isEmpty();
    // Commander games have no teams, so "your team" is you (Pir, Imaginative Rascal).
    const QString text =
        cardWords.join(QLatin1Char(',')).replace(QLatin1String("YourTeamCtrl"), QLatin1String("YouCtrl"));
    out.validCard = ValidSelector::parse(text);
    out.selfOnly = text == QLatin1String("Card.Self") || text.startsWith(QLatin1String("Card.Self+"));
    QString otherZones = text;
    otherZones.remove(QLatin1String("inZoneBattlefield"));
    out.namesOtherZone =
        otherZones.contains(QLatin1String("inZone")) || otherZones.contains(QLatin1String("inRealZone"));
    return out;
}

Match LineFilters::matches(const QString &holderZone,
                           const LineEvent &event,
                           const std::function<CardFacts()> &card,
                           const std::function<CardFacts()> &damageSourceFacts) const
{
    Match m = zones.isEmpty() || holderZone.isEmpty() || zones.contains(holderZone) ? Match::Yes : Match::No;
    if (!counterType.isEmpty()) {
        m = allOf(m, event.unnamedCounter                                       ? Match::No
                     : event.counterType.isEmpty()                              ? Match::Unknown
                     : counterKey(event.counterType) == counterKey(counterType) ? Match::Yes
                                                                                : Match::No);
    }
    if (!sources.isEmpty()) {
        m = allOf(m, namesPlayer(sources, event.sourceIsYou));
    }
    if (!causes.isEmpty()) {
        m = allOf(m, namesCause(causes, event));
    }
    if (!phases.isEmpty()) {
        m = allOf(m, namesPhase(phases, event.phases));
    }
    if (!combat.isEmpty()) {
        m = allOf(m, combat == QLatin1String("True")    ? (event.combat ? Match::Yes : Match::No)
                     : combat == QLatin1String("False") ? (event.combat ? Match::No : Match::Yes)
                                                        : Match::Unknown);
    }
    if (m != Match::No && !damageSources.isEmpty()) {
        const Match source =
            unreadSource || !damageSourceFacts ? Match::Unknown : damageSource.matches(damageSourceFacts());
        m = allOf(m, source == Match::Yes && !damageSource.isSupported() ? Match::Unknown : source);
    }
    if (m == Match::No) {
        return m;
    }
    const Match subject = matchesSubject(event, card);
    return allOf(m, unreadTarget && subject == Match::No ? Match::Unknown : subject);
}

Match LineFilters::matchesSubject(const LineEvent &event, const std::function<CardFacts()> &card) const
{
    if (event.subject == LineEvent::Subject::Unnamed) {
        return selfOnly ? Match::No : Match::Unknown;
    }
    if (event.subject == LineEvent::Subject::Player) {
        return namesPlayer(players, event.subjectIsYours);
    }
    if (!cards || anyCard) {
        return cards ? Match::Yes : Match::No;
    }
    if (event.subject == LineEvent::Subject::NewPermanent) {
        if (selfOnly) {
            return Match::No; // the holder is there already
        }
        if (event.subjectIsYours != Match::Unknown && validCard.isSupported()) {
            // Nothing but the controller is known, so only a selector the controller alone decides is a sure No.
            CardFacts mine;
            mine.youControl = true;
            CardFacts theirs;
            const bool yours = event.subjectIsYours == Match::Yes;
            if (validCard.matches(yours ? mine : theirs) == Match::No &&
                validCard.matches(yours ? theirs : mine) != Match::No) {
                return Match::No;
            }
        }
        return Match::Unknown;
    }
    if (selfOnly && event.subjectIsHolder == Match::No) {
        return Match::No;
    }
    if (event.moves) {
        // The zones are Origin$ and Destination$, so the words say what the card is, wherever it is now.
        const Match m = card ? validCard.matches(card()) : Match::Unknown;
        return m == Match::Yes && !validCard.isSupported() ? Match::Unknown : m;
    }
    // "Creature" on a card means a creature on the battlefield (CR 109.2), so a card in another zone is only meant by
    // a selector that names one.
    if (!event.onBattlefield && !namesOtherZone) {
        return Match::No;
    }
    if (!card || !validCard.isSupported()) {
        return Match::Unknown;
    }
    CardFacts facts = card();
    facts.offBattlefield = !event.onBattlefield;
    facts.onStackZone = false;
    return validCard.matches(facts);
}

QString LineFilters::cardsNamed(const ScriptAbility &line)
{
    const QString card = line.param(QStringLiteral("ValidCard")).trimmed();
    return card.isEmpty() ? line.param(QStringLiteral("Affected")).trimmed() : card;
}

bool LineFilters::staticWorksIn(const ScriptAbility &line, const QString &holderTypes, const QString &holderZone)
{
    const QStringList named = wordsOf(line.param(QStringLiteral("EffectZone")));
    if (named.isEmpty()) {
        return holderZone == QLatin1String("Battlefield");
    }
    if (!named.contains(QLatin1String("All"))) {
        return named.contains(holderZone);
    }
    const QStringList cards = wordsOf(cardsNamed(line));
    const bool onlyItself = !cards.isEmpty() && std::all_of(cards.cbegin(), cards.cend(), [](const QString &card) {
        return card == QLatin1String("Card.Self") || card.startsWith(QLatin1String("Card.Self+"));
    });
    if (onlyItself) {
        return true;
    }
    const QStringList types = holderTypes.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const bool instantOrSorcery = types.contains(QLatin1String("Instant")) || types.contains(QLatin1String("Sorcery"));
    return holderZone == (instantOrSorcery ? QLatin1String("Stack") : QLatin1String("Battlefield"));
}

QString LineFilters::keywordOfTrigger(const ScriptAbility &trigger)
{
    // The body the Modular keyword expands to (see CardScript's keyword triggers).
    return trigger.param(QStringLiteral("Execute")).trimmed() == keywordSVar(u"ModularPut") ? QStringLiteral("Modular")
                                                                                            : QString();
}

QString LineFilters::readColorSources(QString words)
{
    static const QRegularExpression colorSource(
        QStringLiteral("(?<=[.+])(White|Blue|Black|Red|Green|Colorless)Source(?=[+,]|$)"));
    return words.replace(colorSource, QStringLiteral("\\1"));
}

QString LineFilters::counterKey(const QString &type)
{
    return playerCounterKey(normalizedCounterName(type));
}

} // namespace rules
