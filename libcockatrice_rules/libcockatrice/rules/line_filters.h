/**
 * @file line_filters.h
 * @brief The filters a static or replacement line carries, judged in one place: which event the line is about.
 *
 * A line like `Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+inZoneBattlefield |
 * ValidCounterType$ P1P1` names the zone it works in, the cards or players it is about, the counters, who puts them and
 * what makes them do it. LineFilters keeps those words and matches() answers for one event. A line the server can't
 * apply is read the same way: only an event its filters may name is left to the players.
 */

#ifndef COCKATRICE_RULES_LINE_FILTERS_H
#define COCKATRICE_RULES_LINE_FILTERS_H

#include "valid_selector.h"

#include <QString>
#include <QStringList>
#include <functional>

namespace rules
{

struct ScriptAbility;

/// One event, seen by the player who controls the line that is asked about it.
struct LineEvent
{
    enum class Subject
    {
        Card,         ///< a card the server has (its facts are given to matches())
        NewPermanent, ///< a permanent that doesn't exist yet or isn't picked yet: only its controller may be known
        Player,
        Unnamed ///< the caller names neither a card nor a player
    };
    enum class Cause
    {
        NoTrigger, ///< certainly not a triggered ability: a spell, an activated ability, combat, entering
        Trigger,   ///< a triggered ability; @ref triggerKeyword is the keyword it comes from, if any
        Unknown
    };

    Subject subject = Subject::Card;
    bool onBattlefield = true;             ///< Card: it is on the battlefield, or entering it (CR 614.12)
    bool moves = false;                    ///< Card: it changes zone; the line's Origin$ / Destination$ name the zones
    Match subjectIsHolder = Match::Unknown; ///< Card: it is the card that carries the line
    Match subjectIsYours = Match::Unknown; ///< NewPermanent: you control it. Player: it is you
    Match sourceIsYou = Match::Unknown;    ///< you are the player who does it (puts the counters)
    QString counterType;                   ///< any spelling (`P1P1`, `+1/+1`); empty when not known yet
    bool unnamedCounter = false;           ///< a counter without a name (a plain coloured one): no kind a line can name
    Cause cause = Cause::Unknown;
    QString triggerKeyword;
    QList<int> phases; ///< the steps that would begin (addphase::phaseNumber); empty when not known
    bool combat = false; ///< damage: it is combat damage
};

class LineFilters
{
public:
    /// Reads every filter of @p line. A word the server doesn't know stays in and answers Unknown.
    static LineFilters parse(const ScriptAbility &line);

    /// Whether the line, on a card in @p holderZone (Forge's name; empty = the zone isn't the question, as for a line
    /// an Effect holds), is about @p event. No when one filter certainly rejects it, Unknown when none does but one
    /// can't be answered. @p card gives the facts of a Card subject, with the line's controller as "you" and the line's
    /// holder as the source; it is only called when the other filters leave the question open. @p damageSource gives
    /// the facts of the damage's source the same way; without it a line that names one answers Unknown.
    [[nodiscard]] Match matches(const QString &holderZone,
                                const LineEvent &event,
                                const std::function<CardFacts()> &card = {},
                                const std::function<CardFacts()> &damageSource = {}) const;

    /// The cards the static or replacement @p line is about, as written: `ValidCard$`, else `Affected$`. Empty when it
    /// names none.
    static QString cardsNamed(const ScriptAbility &line);

    /// Whether the static @p line, on a card with the type line @p holderTypes in @p holderZone (Forge's name), works
    /// there. `EffectZone$` names the zones; without one it is the battlefield. `EffectZone$ All` is about the card
    /// itself when the line names only `Card.Self`: "this spell costs {1} less" works everywhere. A line about anything
    /// else works on the battlefield if the card is a permanent and on the stack if it is not (CR 113.6): a creature
    /// spell doesn't yet make other spells cheaper.
    static bool staticWorksIn(const ScriptAbility &line, const QString &holderTypes, const QString &holderZone);

    /// The keyword the triggered ability @p trigger comes from (`Modular`), empty for any other trigger.
    static QString keywordOfTrigger(const ScriptAbility &trigger);

    /// "A red source" (`Card.RedSource`) is a damage source that is red: @p words with the colour itself, which is what
    /// ValidSelector reads.
    static QString readColorSources(QString words);

    /// The one spelling two counter types are compared in, for permanents and players alike.
    static QString counterKey(const QString &type);

    QStringList zones;       ///< ActiveZones$; empty = any
    bool cards = false;      ///< the line can be about a card
    ValidSelector validCard; ///< ValidCard$ (else ValidLKI$), or the card part of ValidObject$, with its zone words
    QStringList players;     ///< ValidPlayer$, or the player words of ValidObject$: `You`, `Opponent`, `Player`, ...
    QStringList sources;     ///< ValidSource$ of a line that isn't about damage; empty = anyone
    QStringList causes;      ///< ValidCause$; empty = anything
    QString counterType;     ///< ValidCounterType$ as written; empty = every kind
    QStringList phases;      ///< Phase$; empty = any
    bool damage = false;     ///< a DamageDone line: its subject is ValidTarget$ and its source a card
    QString damageSources;   ///< ValidSource$ of a damage line as written; empty = anything
    QString combat;          ///< IsCombat$: `True`, `False`; empty = both

private:
    [[nodiscard]] Match matchesSubject(const LineEvent &event, const std::function<CardFacts()> &card) const;

    bool anyCard = false;        ///< no card filter at all
    bool selfOnly = false;       ///< `Card.Self`: only the holder
    ValidSelector damageSource;  ///< the cards of @ref damageSources
    bool unreadSource = false;   ///< @ref damageSources has a word only its Effect can answer
    bool unreadTarget = false;   ///< ValidTarget$ has one
    bool namesOtherZone = false; ///< the card selector names a zone that isn't the battlefield
};

} // namespace rules

#endif
