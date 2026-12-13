#include "target_spec.h"

namespace rules
{

TargetSpec TargetSpec::parse(const QString &text, bool allowX)
{
    TargetSpec spec;
    QStringList cardParts;
    bool anyTurnPlayerTerm = false; // a player term with no whose-turn restriction
    for (const QString &alternative : text.trimmed().split(QLatin1Char(','))) {
        const QString part = alternative.trimmed();
        if (part == QLatin1String("Player")) {
            spec.players = Any;
            anyTurnPlayerTerm = true;
        } else if (part == QLatin1String("Opponent") || part == QLatin1String("Player.Opponent") ||
                   part == QLatin1String("Player.Other")) {
            anyTurnPlayerTerm = true;
            if (spec.players == None) {
                spec.players = OpponentsOnly;
            }
        } else if (part == QLatin1String("Player.Opponent+Active")) {
            spec.activeOnly = true;
            if (spec.players == None) {
                spec.players = OpponentsOnly;
            }
        } else if (part == QLatin1String("Any")) {
            anyTurnPlayerTerm = true;
            spec.players = Any;
            spec.cardTerms.append(part);
            cardParts << QStringLiteral("Creature") << QStringLiteral("Planeswalker") << QStringLiteral("Battle");
        } else if (part.startsWith(QLatin1String("Player.")) || part.startsWith(QLatin1String("Opponent."))) {
            spec.unsupported.append(part);
        } else {
            spec.cardTerms.append(part);
            cardParts.append(part);
        }
    }
    // The broader term wins: `Player,Player.Opponent+Active` allows any player on any turn.
    spec.activeOnly = spec.activeOnly && !anyTurnPlayerTerm;
    if (!cardParts.isEmpty()) {
        spec.hasCards = true;
        spec.cards = ValidSelector::parse(cardParts.join(QLatin1Char(',')), allowX);
        spec.unsupported.append(spec.cards.unsupported);
    }
    return spec;
}

CounterKinds CounterKinds::parse(const QString &text)
{
    CounterKinds kinds;
    for (const QString &raw : text.split(QLatin1Char(','))) {
        const QString word = raw.trimmed();
        if (word == QLatin1String("Spell")) {
            kinds.spell = true;
        } else if (word == QLatin1String("Activated")) {
            kinds.activated = true;
        } else if (word == QLatin1String("Triggered")) {
            kinds.triggered = true;
        } else {
            kinds.unsupported.append(word);
        }
    }
    return kinds;
}

} // namespace rules
