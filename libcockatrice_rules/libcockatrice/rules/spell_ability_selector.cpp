// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "spell_ability_selector.h"

#include "gap_report.h"

#include <QRegularExpression>
#include <QSet>

namespace rules
{

namespace
{

Match both(Match a, Match b)
{
    if (a == Match::No || b == Match::No) {
        return Match::No;
    }
    return a == Match::Unknown || b == Match::Unknown ? Match::Unknown : Match::Yes;
}

/// Cast modes a `Spell.<mode>` term can name: the mode is running, not running, or (a mode the server cannot see
/// chosen) unknown. Later parts add modes here with the fact their caller can read. `MayPlaySource` is the cast
/// through a play permission (`MayPlay$`), which the server notes for the spell it cast.
bool isCastModeProp(const QString &prop)
{
    static const QSet<QString> modes = {"Flashback", "Bargain", "Buyback", "MayPlaySource", "Blitz",
                                        "Surge",     "Dash",    "Warp",    "isCastFaceDown"};
    return modes.contains(prop);
}

/// Modes the server runs as a cast mode: it prices their alternative cost (server_mana.cpp) and the cast records
/// the mode on the spell. Prowl, Sneak, Miracle, Harmonize, Madness and Mayhem are priced today; Blitz, Surge and
/// Dash with this slice.
bool castModeIsRunImpl(const QString &mode)
{
    static const QSet<QString> modes = {"Blitz",        "Surge",       "Prowl",     "Sneak",   "Miracle", "Harmonize",
                                        "Madness",      "Mayhem",      "Flashback", "Buyback", "Dash",    "Spectacle",
                                        "Web-slinging", "Freerunning", "Warp",      "Mutate"};
    return modes.contains(mode);
}

/// Modes the server does not offer (server_mana.cpp kCostKeywords has no line for them). A permission or a price
/// that names one would never apply, so the word stays a reason and the card stays manual until the mode is run.
bool castModeTheServerCannotRun(const QString &prop)
{
    static const QSet<QString> modes = {"Teamwork", "Mutate", "Warp", "Bestow", "Disturb", "Emerge"};
    return modes.contains(prop) && !castModeIsRunImpl(prop);
}

} // namespace

bool castModeIsRun(const QString &mode)
{
    return castModeIsRunImpl(mode);
}

SpellAbilitySelector SpellAbilitySelector::parse(const QString &text, bool allowFaceDownCast)
{
    SpellAbilitySelector out;
    out.source = text.trimmed();
    static const QRegularExpression xCost(QStringLiteral("^XCost(LE|LT|GE|GT|EQ)([0-9]+)$"));
    for (const QString &raw : out.source.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString part = raw.trimmed();
        Term term;
        const int dot = part.indexOf(QLatin1Char('.'));
        term.base = dot < 0 ? part : part.left(dot);
        const QString rest = dot < 0 ? QString() : part.mid(dot + 1);
        const QStringList props = rest.isEmpty() ? QStringList() : rest.split(QLatin1Char('+'), Qt::SkipEmptyParts);
        if (term.base == QLatin1String("Spell")) {
            QStringList plain;
            for (const QString &prop : props) {
                const QString p = prop.trimmed();
                const bool negated = p.startsWith(QLatin1Char('!'));
                const QString word = negated ? p.mid(1) : p;
                if (word == QLatin1String("isCastFaceDown") && !allowFaceDownCast) {
                    // Only the pricing seam (server_mana.cpp) records the face-down fact; any other consumer
                    // would read it as unknown, so the word stays a reason there.
                    out.unsupported.append(p);
                } else if (isCastModeProp(word)) {
                    term.castModes.append({word, !negated});
                } else if (p.startsWith(QLatin1String("IsTargeting "))) {
                    term.isTargeting = true;
                    // Forge's target spec prefix: `IsTargeting Valid Permanent.YouCtrl` names `Permanent.YouCtrl`.
                    QString targetText = p.mid(12).trimmed();
                    if (targetText.startsWith(QLatin1String("Valid "))) {
                        targetText = targetText.mid(6).trimmed();
                    }
                    term.targetSelector = ValidSelector::parse(targetText);
                    for (const QString &why : term.targetSelector.unsupported) {
                        out.unsupported.append(QStringLiteral("IsTargeting ") + why);
                    }
                } else if (const QRegularExpressionMatch m = xCost.match(p); m.hasMatch()) {
                    const QString op = m.captured(1);
                    term.xTest = op == QLatin1String("LE")   ? XTest::LE
                                 : op == QLatin1String("LT") ? XTest::LT
                                 : op == QLatin1String("GE") ? XTest::GE
                                 : op == QLatin1String("GT") ? XTest::GT
                                                             : XTest::EQ;
                    term.xValue = m.captured(2).toInt();
                } else if (castModeTheServerCannotRun(p)) {
                    out.unsupported.append(p);
                } else {
                    plain.append(p);
                }
            }
            if (!plain.isEmpty()) {
                term.hasSpellProps = true;
                term.spellProps = ValidSelector::parse(QStringLiteral("Card.") + plain.join(QLatin1Char('+')));
                for (const QString &why : term.spellProps.unsupported) {
                    out.unsupported.append(why);
                }
            }
        } else if (term.base == QLatin1String("Activated")) {
            for (const QString &prop : props) {
                const QString p = prop.trimmed();
                if (p == QLatin1String("ManaAbility")) {
                    term.manaAbility = Tri::Yes;
                } else if (p == QLatin1String("!ManaAbility")) {
                    term.manaAbility = Tri::No;
                } else if (p == QLatin1String("Loyalty")) {
                    term.loyalty = Tri::Yes;
                } else if (p == QLatin1String("!Loyalty")) {
                    term.loyalty = Tri::No;
                } else if (p == QLatin1String("hasTapCost")) {
                    term.tapCost = Tri::Yes;
                } else if (p == QLatin1String("Equip")) {
                    term.equip = Tri::Yes;
                } else if (p == QLatin1String("Cycling")) {
                    term.cycling = Tri::Yes;
                } else if (p == QLatin1String("PowerUp")) {
                    term.powerUp = Tri::Yes;
                } else if (p == QLatin1String("!PowerUp")) {
                    term.powerUp = Tri::No;
                } else {
                    out.unsupported.append(p);
                }
            }
            if (term.manaAbility != Tri::Unset) {
                term.activatedKinds.insert(QStringLiteral("ManaAbility"));
            }
            if (term.loyalty != Tri::Unset) {
                term.activatedKinds.insert(QStringLiteral("Loyalty"));
            }
            if (term.tapCost != Tri::Unset) {
                term.activatedKinds.insert(QStringLiteral("hasTapCost"));
            }
            if (term.equip != Tri::Unset) {
                term.activatedKinds.insert(QStringLiteral("Equip"));
            }
            if (term.cycling != Tri::Unset) {
                term.activatedKinds.insert(QStringLiteral("Cycling"));
            }
            if (term.powerUp != Tri::Unset) {
                term.activatedKinds.insert(QStringLiteral("PowerUp"));
            }
        } else if (term.base == QLatin1String("Static")) {
            for (const QString &prop : props) {
                const QString p = prop.trimmed();
                if (p == QLatin1String("MorphUp")) {
                    term.morphUp = true;
                } else if (p == QLatin1String("Foretelling")) {
                    term.foretell = true;
                } else if (p == QLatin1String("Plotting")) {
                    term.plotting = true;
                } else if (p == QLatin1String("Unlock")) {
                    term.unlock = true;
                } else if (p == QLatin1String("isTurnFaceUp")) {
                    term.turnFaceUp = true;
                } else {
                    out.unsupported.append(p);
                }
            }
        } else {
            out.unsupported.append(term.base.isEmpty() ? QStringLiteral("(empty)") : term.base);
        }
        out.terms.append(term);
    }
    if (out.terms.isEmpty() && !out.source.isEmpty()) {
        out.unsupported.append(out.source);
    }
    out.unsupported.removeDuplicates();
    return out;
}

bool SpellAbilitySelector::namesSpell() const
{
    for (const Term &term : terms) {
        if (term.base == QLatin1String("Spell")) {
            return true;
        }
    }
    return false;
}

bool SpellAbilitySelector::namesActivated() const
{
    for (const Term &term : terms) {
        if (term.base == QLatin1String("Activated")) {
            return true;
        }
    }
    return false;
}

bool SpellAbilitySelector::namesSpecialAction() const
{
    for (const Term &term : terms) {
        if (term.base == QLatin1String("Static")) {
            return true;
        }
    }
    return false;
}

bool SpellAbilitySelector::namesCastMode(const QString &mode) const
{
    for (const Term &term : terms) {
        for (const auto &castMode : term.castModes) {
            if (castMode.first == mode) {
                return true;
            }
        }
    }
    return false;
}

QSet<QString> SpellAbilitySelector::namedActivatedKinds() const
{
    QSet<QString> out;
    for (const Term &term : terms) {
        out.unite(term.activatedKinds);
    }
    return out;
}

Match SpellAbilitySelector::matches(const SpellAbilityFacts &facts) const
{
    if (!unsupported.isEmpty()) {
        reportGap(QStringLiteral("valid:unknown"), source);
        return Match::Unknown; // a word this reader does not know: never a guessed Yes/No
    }
    if (terms.isEmpty()) {
        return Match::Yes; // no ValidSA$: no filter
    }
    auto xHolds = [](int x, XTest test, int value) {
        switch (test) {
            case XTest::None:
                return Match::Yes;
            case XTest::LE:
                return x <= value ? Match::Yes : Match::No;
            case XTest::LT:
                return x < value ? Match::Yes : Match::No;
            case XTest::GE:
                return x >= value ? Match::Yes : Match::No;
            case XTest::GT:
                return x > value ? Match::Yes : Match::No;
            case XTest::EQ:
                return x == value ? Match::Yes : Match::No;
        }
        return Match::Yes;
    };
    bool unknown = false;
    for (const Term &term : terms) {
        Match result = Match::Yes;
        if (term.base == QLatin1String("Spell")) {
            if (!facts.isSpell) {
                continue;
            }
            if (term.hasSpellProps) {
                result = both(result, term.spellProps.matches(facts.spell));
            }
            if (term.isTargeting) {
                if (!facts.targetsKnown) {
                    result = both(result, Match::Unknown);
                } else {
                    Match found = Match::No;
                    for (const CardFacts &target : facts.targets) {
                        const Match one = term.targetSelector.matches(target);
                        if (one == Match::Yes) {
                            found = Match::Yes;
                            break;
                        }
                        if (one == Match::Unknown) {
                            found = Match::Unknown;
                        }
                    }
                    result = both(result, found);
                }
            }
            if (term.xTest != XTest::None) {
                result = facts.xKnown ? both(result, xHolds(facts.x, term.xTest, term.xValue))
                                      : both(result, Match::Unknown);
            }
            for (const auto &[mode, wanted] : term.castModes) {
                if (facts.castModes.contains(mode)) {
                    result = both(result, wanted ? Match::Yes : Match::No);
                } else if (!facts.castModesKnown || facts.castModesUnclear.contains(mode)) {
                    result = both(result, Match::Unknown);
                } else {
                    result = both(result, wanted ? Match::No : Match::Yes);
                }
            }
        } else if (term.base == QLatin1String("Activated")) {
            if (!facts.isActivatedAbility) {
                continue;
            }
            auto check = [&result](Tri wanted, bool value) {
                if (wanted == Tri::Unset) {
                    return;
                }
                result = both(result, (wanted == Tri::Yes) == value ? Match::Yes : Match::No);
            };
            check(term.manaAbility, facts.isManaAbility);
            check(term.loyalty, facts.isLoyaltyAbility);
            check(term.tapCost, facts.isTapCost);
            check(term.equip, facts.isEquipAbility);
            check(term.cycling, facts.isCyclingAbility);
            check(term.powerUp, facts.isPowerUpAbility);
        } else if (term.base == QLatin1String("Static")) {
            if (!facts.isSpecialAction) {
                continue;
            }
            const bool turnFaceUp =
                facts.isTurnFaceUp || facts.specialAction == SpellAbilityFacts::SpecialAction::TurnFaceUp;
            if (term.morphUp) {
                if (!turnFaceUp) {
                    result = both(result, Match::No);
                } else if (facts.turnUpKeyword == QLatin1String("Morph")) {
                    result = both(result, Match::Yes);
                } else if (facts.turnUpKeyword.isEmpty()) {
                    result = both(result, Match::Unknown);
                } else {
                    result = both(result, Match::No); // Disguise, Cloak: not a morph turn-up
                }
            }
            if (term.foretell) {
                // `Static.Foretelling`: only foretelling a card is that action; turning a permanent face up is not.
                result = both(result, facts.specialAction == SpellAbilityFacts::SpecialAction::Foretell ? Match::Yes
                                                                                                        : Match::No);
            }
            if (term.plotting) {
                // `Static.Plotting`: only plotting a card from hand (CR 702.170a) is that action.
                result = both(result,
                              facts.specialAction == SpellAbilityFacts::SpecialAction::Plot ? Match::Yes : Match::No);
            }
            if (term.unlock) {
                // `Static.Unlock`: only unlocking a Room door as a special action is that action.
                result = both(result,
                              facts.specialAction == SpellAbilityFacts::SpecialAction::Unlock ? Match::Yes : Match::No);
            }
            if (term.turnFaceUp) {
                result = both(result, turnFaceUp ? Match::Yes : Match::No);
            }
        } else {
            result = Match::Unknown;
        }
        if (result == Match::Yes) {
            return Match::Yes;
        }
        unknown = unknown || result == Match::Unknown;
    }
    return unknown ? Match::Unknown : Match::No;
}

} // namespace rules
