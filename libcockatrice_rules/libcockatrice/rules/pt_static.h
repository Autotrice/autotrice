// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_PT_STATIC_H
#define COCKATRICE_RULES_PT_STATIC_H

#include "card_script.h"
#include "count_expr.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QMap>
#include <optional>

namespace rules
{

/**
 * The zones a Continuous line's `AffectedZone$` names, in Forge's words: Battlefield (the default when the
 * key is absent), Stack, Graveyard, Library, Hand, Exile, Command, or All. A comma list names several. A reader that
 * applies in more than one zone matches the zone word of the card it is judging against this set.
 */
struct AffectedZones
{
    bool all = false;  ///< `All`: every zone
    QStringList words; ///< each named zone in canonical capitalisation, without All

    /// The `AffectedZone$` of @p ability; just Battlefield when it has none.
    static AffectedZones parse(const ScriptAbility &ability);
    /// Every word is a zone the server knows (a typo stays unsupported).
    [[nodiscard]] bool isSupported() const;
    /// Whether @p zoneWord (e.g. "Graveyard") is named; All names every zone.
    [[nodiscard]] bool names(const QString &zoneWord) const;
    /// Names the battlefield and nothing else.
    [[nodiscard]] bool battlefieldOnly() const;
    /// As written, canonicalised: "All", "Graveyard,Hand".
    [[nodiscard]] QString text() const;
};

/// A power or toughness amount: a plain integer, or a count expression (negated for `-X`).
struct PtAmount
{
    int constant = 0;
    bool negate = false;
    std::optional<CountExpr> expr;
    /// `AddPower$ AffectedX` / `SetPower$ AffectedX`: the count is read once per affected card, as if that card were
    /// the source (its counters, colours, mana value, mana symbols, and "Self" / "Other" taken from it), with "You"
    /// still meaning the static holder's controller. The caller evaluates it against a board built with the static's
    /// controller and the affected card.
    bool perAffected = false;

    /// The amount, or nullopt when its count can't be known right now.
    [[nodiscard]] std::optional<int> evaluate(const BoardView &board) const
    {
        if (!expr) {
            return constant;
        }
        const std::optional<int> value = expr->evaluate(board);
        return value ? std::optional<int>(negate ? -*value : *value) : std::nullopt;
    }
    /// Same as above over a read-only @ref BoardOverlay.
    [[nodiscard]] std::optional<int> evaluate(const BoardOverlay &board) const;
};

/**
 * What one `S:` line does to power and toughness (docs/forge-rules.md, build order step 6).
 *
 * Additive statics (`Mode$ Continuous | Affected$ ... | AddPower$ 1 | AddToughness$ 1`) all commute in
 * layer 7c, so the server sums them. Cda statics (`CharacteristicDefining$ True | SetPower$ X`) define
 * their own card's base P/T in layer 7a. Any other static that touches P/T (setting it for other cards,
 * amounts the server can't count, conditions) is Unsupported: the cards it might affect stay manual.
 * Statics that do not touch P/T, or that act outside the battlefield, are None.
 */
struct PtStatic
{
    enum Kind
    {
        None,
        Additive,
        Cda,
        Set, ///< Sets base P/T of the cards it affects (layer 7b), e.g. Equipped / Station
        Unsupported,
    };

    Kind kind = None;
    /// Additive and Unsupported: the cards it applies to (every card without an Affected$, only the
    /// card itself for a characteristic-defining static, supported or not).
    ValidSelector affected;
    PtAmount power;             ///< Additive: bonus to power. Cda / Set: the power, when setsPower
    PtAmount toughness;         ///< Additive: bonus to toughness. Cda: the toughness, when setsToughness
    bool setsPower = false;     ///< Cda / Set: SetPower$ present
    bool setsToughness = false; ///< Cda / Set: SetToughness$ present
    bool defining = false;      ///< CharacteristicDefining$ True, whatever the kind
    /// Additive / Set / Cda: the `Condition$` / `CheckSVar$` / `IsPresent$` / `Station$` gate (not conditional
    /// when the static is unconditional; a Cda whose gate fails or is Unknown keeps the printed P/T, below).
    StaticCondition condition;
    /// `TopCardOfLibraryIs$ <selector>`: the static applies only while the top card of the controller's
    /// library matches (Mul Daya Channelers, Vampire Nocturnus). The server matches it against the live library.
    bool hasTopCard = false;
    ValidSelector topCard;
    /// Why an amount can't be used (`svar-missing:X`, `count:CardCounters`, ...), for the coverage report.
    QStringList reasons;

    /// @p svars resolves named amounts (`AddPower$ X` with `SVar:X:Count$Valid ...`).
    static PtStatic parse(const ScriptAbility &ability, const QMap<QString, QString> &svars = {});
};

/**
 * The layer 5 half of a Continuous line, `SetColor$ Blue & Red | Colorless | All | ChosenColor`
 * (the affected cards become exactly those colours). A line with `CharacteristicDefining$ True` defines its own card.
 * Other keys on the line (P/T, keywords, types) belong to their own readers; this one only judges the colour and the
 * set of affected cards, and the gate (`Condition$`, `IsPresent$`, ...), which it must be able to measure.
 */
struct ColorStatic
{
    bool present = false;  ///< `SetColor$` on a Continuous line
    bool defining = false; ///< `CharacteristicDefining$ True` (applies in all zones unless EffectZone$ Battlefield)
    bool cdaBattlefieldOnly = false; ///< defining static restricted to `EffectZone$ Battlefield`
    /// non-defining `EffectZone$ All` on `Affected$ Card.Self`: the card has the colour in every zone (CR 113.6b)
    bool selfAllZones = false;
    bool all = false;    ///< `All`: every colour
    bool chosen = false; ///< `ChosenColor`: the colour the source chose
    QStringList colors;  ///< `White`, `Blue`, ... ; empty (and no all / chosen) means colourless
    AffectedZones zones; ///< `AffectedZone$`: the zones the line applies in (Battlefield by default)
    ValidSelector affected;
    StaticCondition condition;
    QStringList unsupported; ///< why the server can't apply it (`color:Foo`, `selector:...`, `param:Condition`)
    /// A printed line's `EffectZone$ All` or `Command` names a host zone the colour walk doesn't read. The line
    /// still applies from the battlefield (`All`) or an effect (`Command`), so this is not in @ref unsupported; the
    /// card's support check reports it.
    QString hostZoneReason;

    [[nodiscard]] bool supported() const
    {
        return present && unsupported.isEmpty();
    }

    static ColorStatic parse(const ScriptAbility &ability, const QMap<QString, QString> &svars = {});
};

/**
 * ADD-COLOR-STATIC: the layer 5 additive half of a Continuous line, `AddColor$ Blue & Red | All | ChosenColor`
 * (the affected cards gain those colours in addition to their own).
 */
struct AddColorStatic
{
    bool present = false;
    bool supported = false;
    bool all = false;
    bool chosen = false;
    QStringList colors;
    AffectedZones zones;
    ValidSelector affected;
    StaticCondition condition;

    static AddColorStatic parse(const ScriptAbility &ability, const QMap<QString, QString> &svars = {});
};

} // namespace rules

#endif
