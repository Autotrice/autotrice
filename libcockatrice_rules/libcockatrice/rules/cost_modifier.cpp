// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "cost_modifier.h"

#include "line_filters.h"
#include "player_spec.h"
#include "rules_primitives.h"

#include <QSet>

namespace rules
{

namespace
{

QString key(const char *name)
{
    return QString::fromLatin1(name);
}

/// Removes up to @p n generic mana from the Generic shards (then `fromRestrictedX` shards). Returns how many were
/// removed; any removed `fromRestrictedX` shard is appended to @p removedRestricted when non-null.
int removeGeneric(ManaCost &mana, int n, QList<ManaShard> *removedRestricted = nullptr)
{
    int removed = 0;
    for (int i = 0; i < mana.shards.size() && removed < n; ++i) {
        ManaShard &shard = mana.shards[i];
        if (shard.kind != ManaShard::Generic) {
            continue;
        }
        const int take = qMin(shard.generic, n - removed);
        shard.generic -= take;
        removed += take;
        shard.text = QString::number(shard.generic);
    }
    for (int i = mana.shards.size() - 1; i >= 0 && removed < n; --i) {
        if (mana.shards[i].fromRestrictedX) {
            if (removedRestricted) {
                removedRestricted->append(mana.shards[i]);
            }
            mana.shards.removeAt(i);
            ++removed;
        }
    }
    for (int i = mana.shards.size() - 1; i >= 0; --i) {
        if (mana.shards[i].kind == ManaShard::Generic && mana.shards[i].generic == 0) {
            mana.shards.removeAt(i);
        }
    }
    return removed;
}

/// Removes one coloured shard of exactly colour @p color. False when there is none.
bool removeColored(ManaCost &mana, const QString &color, QList<ManaShard> *removedRestricted = nullptr)
{
    for (int i = 0; i < mana.shards.size(); ++i) {
        if (mana.shards[i].kind == ManaShard::Colored && mana.shards[i].colors == color) {
            if (removedRestricted && mana.shards[i].fromRestrictedX) {
                removedRestricted->append(mana.shards[i]);
            }
            mana.shards.removeAt(i);
            return true;
        }
    }
    return false;
}

void addShards(ManaCost &mana, const ManaCost &add)
{
    for (const ManaShard &shard : add.shards) {
        if (shard.kind == ManaShard::Generic) {
            mana.addGeneric(shard.generic);
        } else {
            mana.shards.append(shard);
        }
    }
}

void reduce(ManaCost &mana, const CostModifier &mod, QList<ManaShard> *removedRestricted = nullptr)
{
    if (mod.colors.isEmpty()) {
        removeGeneric(mana, mod.amount, removedRestricted);
        return;
    }
    for (int times = 0; times < mod.amount; ++times) {
        for (const ManaShard &shard : mod.colors.shards) {
            if (shard.kind == ManaShard::Generic) {
                removeGeneric(mana, shard.generic, removedRestricted);
            } else if (shard.kind == ManaShard::Colored || shard.kind == ManaShard::Colorless) {
                if (shard.kind == ManaShard::Colored && removeColored(mana, shard.colors, removedRestricted)) {
                    continue;
                }
                if (!mod.ignoreGeneric) {
                    removeGeneric(mana, 1, removedRestricted); // "This can reduce generic costs."
                }
            }
        }
    }
}

/// Reads the counts the server takes itself (CostModifier::Tally). False, with @p mod untouched, for anything else.
bool parseTally(const QString &text, CostModifier &mod)
{
    QString head = text.trimmed();
    int times = 1;
    int offset = 0;
    const int slash = head.indexOf(QLatin1Char('/'));
    if (slash >= 0) {
        const QString suffix = head.mid(slash + 1).trimmed();
        bool ok = suffix == QLatin1String("Twice");
        if (suffix.startsWith(QLatin1String("Minus."))) {
            // `TargetedObjects$Amount/Minus.1` ("for each target beyond the first"); Fireball is pinned by
            // t8_789_dealdamage_divide_forms_v2_test
            offset = -suffix.mid(6).toInt(&ok);
            ok = ok && offset < 0;
        } else if (ok) {
            times = 2;
        } else if (suffix.startsWith(QLatin1String("Times."))) {
            times = suffix.mid(6).toInt(&ok);
        }
        if (!ok || times <= 0) {
            return false;
        }
        head = head.left(slash).trimmed();
    }
    if (head == QLatin1String("Count$CommanderCastFromCommandZone")) {
        mod.tally = CostModifier::Tally::CommanderCasts;
    } else if (head == QLatin1String("Count$TotalCommanderCastFromCommandZone")) {
        mod.tally = CostModifier::Tally::TotalCommanderCasts;
    } else if (head == QLatin1String("PlayerCountPropertyYou$OpponentsAttackedThisTurn")) {
        mod.tally = CostModifier::Tally::OpponentsAttacked;
    } else if (head == QLatin1String("Count$TypesSharedWith ValidExile Card.ExiledWithSource")) {
        mod.tally = CostModifier::Tally::SharedTypesExiled;
    } else if (head == QLatin1String("TargetedObjects$Amount")) {
        mod.tally = CostModifier::Tally::TargetedObjects;
    } else if (head == QLatin1String("TargetedObjectsDistinct$Amount")) {
        mod.tally = CostModifier::Tally::TargetedObjectsDistinct;
    } else if (head.startsWith(QLatin1String("TargetedObjectsDistinct$Valid "))) {
        // "for each creature it targets": the distinct targets that match the selector (players never do).
        const QString selector = head.mid(30).trimmed();
        const ValidSelector parsed = ValidSelector::parse(selector);
        if (selector.isEmpty() || selector.contains(QLatin1Char('$')) || !parsed.unsupported.isEmpty()) {
            return false;
        }
        mod.tally = CostModifier::Tally::TargetedObjectsDistinct;
        mod.tallySelector = parsed;
        mod.tallyFiltered = true;
    } else {
        const int space = head.indexOf(QLatin1Char(' '));
        if (!head.startsWith(QLatin1String("Count$Valid")) || space < 0) {
            return false;
        }
        const QStringList zones = head.mid(11, space - 11).split(QLatin1Char(','), Qt::SkipEmptyParts);
        static const QSet<QString> known = {"Battlefield", "Graveyard", "Exile", "Hand", "Library"};
        for (const QString &zone : zones) {
            if (!known.contains(zone)) {
                return false;
            }
        }
        // Battlefield and graveyard counts are CountExpr's; only the zones it lacks are taken here.
        if (!zones.contains(QLatin1String("Exile")) && !zones.contains(QLatin1String("Hand")) &&
            !zones.contains(QLatin1String("Library"))) {
            return false;
        }
        const QString selector = head.mid(space + 1).trimmed();
        if (selector.contains(QLatin1Char('$'))) {
            return false;
        }
        // Only your own hand or library may be counted: an opponent's is hidden.
        if (zones.contains(QLatin1String("Hand")) || zones.contains(QLatin1String("Library"))) {
            for (const QString &alternative : selector.split(QLatin1Char(','))) {
                if (!alternative.contains(QLatin1String("YouOwn")) && !alternative.contains(QLatin1String("YouCtrl"))) {
                    return false;
                }
            }
        }
        const ValidSelector parsed = ValidSelector::parse(selector);
        if (selector.isEmpty() || !parsed.unsupported.isEmpty()) {
            return false;
        }
        mod.tally = CostModifier::Tally::Zones;
        mod.tallyZones = zones;
        mod.tallySelector = parsed;
    }
    const bool targetTally =
        mod.tally == CostModifier::Tally::TargetedObjects || mod.tally == CostModifier::Tally::TargetedObjectsDistinct;
    if (offset != 0 && !targetTally) {
        mod.tally = CostModifier::Tally::None;
        return false;
    }
    mod.tallyTimes = times;
    mod.tallyOffset = offset;
    return true;
}

/// Adds a reason for each parameter of @p ability nobody reads: not in @p read, not a condition and not text.
void refuseUnread(const ScriptAbility &ability, const QSet<QString> &read, const QString &prefix, QStringList &reasons)
{
    static const QSet<QString> text = {"Mode", "Description", "Secondary"};
    static const QSet<QString> secondChecks = {"IsPresent2", "CheckSecondSVar"}; // no cost line has them
    for (const auto &param : ability.params) {
        const bool gate = StaticCondition::isGateKey(param.first, ability) && !secondChecks.contains(param.first);
        if (!read.contains(param.first) && !text.contains(param.first) && !gate) {
            reasons.append(prefix + param.first);
        }
    }
}

/// Reads `Activator$` into @p mod.activator / activatorText.
void parseActivator(const QString &text, CostModifier &mod)
{
    using Activator = CostModifier::Activator;
    mod.activatorText = text;
    if (mod.activatorText.isEmpty()) {
        mod.activator = Activator::Any;
    } else if (mod.activatorText == QLatin1String("You")) {
        mod.activator = Activator::You;
    } else if (mod.activatorText == QLatin1String("Player")) {
        mod.activator = Activator::Any; // W23-1: every player who casts or activates
    } else if (PlayerSpec::parse(mod.activatorText).isOpponentsOnly()) {
        mod.activator = Activator::Opponent;
    } else if (mod.activatorText == QLatin1String("You.Active")) {
        // Professor Hojo: the static's controller, during their own turn.
        mod.activator = Activator::YouActive;
    } else if (mod.activatorText == QLatin1String("Player.Active")) {
        mod.activator = Activator::Active;
    } else if (mod.activatorText == QLatin1String("Player.!Active")) {
        // Defense Grid: "except during its controller's turn", i.e. the caster is not the active player.
        mod.activator = Activator::NotActive;
    } else if (mod.activatorText == QLatin1String("Player.IsRemembered")) {
        // An Effect object's static: only the players the effect remembers pay the change. The server reads the
        // effect's remembered players; a static not hosted by an effect has none and stays unpriced.
        mod.activator = Activator::Remembered;
    } else if (mod.activatorText == QLatin1String("Player.EnchantedBy")) {
        // The player the static's Aura source enchants (Curse of Silence); the server reads the source's attachment.
        mod.activator = Activator::EnchantedBy;
    } else {
        mod.activator = Activator::Other;
    }
}

} // namespace

bool CostModifier::isCostModifier(const ScriptAbility &ability)
{
    return ability.isValid() && ability.kind == QLatin1String("Mode") &&
           (ability.api == QLatin1String("ReduceCost") || ability.api == QLatin1String("RaiseCost"));
}

CostModifier CostModifier::parseSetCost(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    Q_UNUSED(svars);
    CostModifier mod;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("SetCost")) {
        mod.reasons.append(QStringLiteral("not-set-cost"));
        return mod;
    }
    if (ability.param(key("RaiseTo")).trimmed() != QLatin1String("True")) {
        mod.reasons.append(QStringLiteral("set-cost:not-raise-to"));
        return mod;
    }
    if (ability.param(key("Type")).trimmed() != QLatin1String("Spell")) {
        mod.reasons.append(QStringLiteral("set-cost:type"));
        return mod;
    }
    bool ok = false;
    const int amount = ability.param(key("Amount")).trimmed().toInt(&ok);
    if (!ok || amount < 0) {
        mod.reasons.append(QStringLiteral("set-cost:amount"));
        return mod;
    }
    // The server reads these against the spell and the static's source: `ValidCard$` picks the spells floored,
    // `Activator$` the casters, `IsPresent$` (Trinisphere: its source untapped) when the floor is on. A form it can't
    // read keeps the line manual.
    parseActivator(ability.param(key("Activator")).trimmed(), mod);
    mod.validCardText =
        ability.has(key("ValidCard")) ? ability.param(key("ValidCard")).trimmed() : QStringLiteral("Card");
    mod.validCard = ValidSelector::parse(mod.validCardText);
    if (!mod.validCard.isSupported()) {
        mod.reasons.append(QStringLiteral("set-cost:valid-card"));
        return mod;
    }
    if (mod.activator == Activator::Other || mod.activator == Activator::Remembered ||
        mod.activator == Activator::EnchantedBy) {
        mod.reasons.append(QStringLiteral("set-cost:activator"));
        return mod;
    }
    mod.condition = StaticCondition::parseParams(ability);
    for (const QString &why : mod.condition.reasons) {
        mod.reasons.append(QStringLiteral("set-cost:cond:") + why);
    }
    refuseUnread(ability, {"RaiseTo", "Type", "Amount", "Activator", "ValidCard", "EffectZone"},
                 QStringLiteral("set-cost:cond:"), mod.reasons);
    if (!mod.reasons.isEmpty()) {
        return mod;
    }
    mod.kind = Kind::Raise;
    mod.applies = Applies::Spell;
    mod.amount = amount;
    mod.minimumTotal = true;
    return mod;
}

CostModifier CostModifier::parse(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    CostModifier mod;
    if (!isCostModifier(ability)) {
        mod.reasons.append(QStringLiteral("not-cost-modifier"));
        return mod;
    }
    const bool raise = ability.api == QLatin1String("RaiseCost");
    mod.kind = raise ? Kind::Raise : Kind::Reduce;

    const QString type = ability.param(key("Type")).trimmed();
    if (type == QLatin1String("Spell")) {
        mod.applies = Applies::Spell;
    } else if (type == QLatin1String("Ability")) {
        mod.applies = Applies::Ability;
    } else if (type == QLatin1String("Foretell")) {
        // `Type$ Foretell`: the cost of the foretell special action (CR 702.143a), read by the foretell payment.
        mod.applies = Applies::SpecialAction;
        mod.specialActionKind = SpecialActionKind::Foretell;
    } else if (!type.isEmpty()) {
        mod.reasons.append(QStringLiteral("type:") + type);
    }
    mod.validSpell = ability.param(key("ValidSpell")).trimmed();
    // `ValidCard$ Card.IsRemembered+CastSa Spell.MayPlaySource` (Elite Spellbinder, Zero): the spell is the remembered
    // card, cast through a play permission. The permission half is a fact of the cast, so it is read as the spell
    // selector `Spell.MayPlaySource` the pricing seam already answers; the card half stays in ValidCard.
    // `Affected$ Card.Self` without a ValidCard$ says the same (Hurkyl's Final Meditation).
    QString validCardParam = LineFilters::cardsNamed(ability);
    if (validCardParam.isEmpty()) {
        validCardParam = QStringLiteral("Card");
    }
    {
        static const QString permission = QStringLiteral("CastSa Spell.MayPlaySource");
        if (!validCardParam.contains(QLatin1Char(',')) && validCardParam.contains(permission)) {
            QString rest = validCardParam;
            rest.remove(QLatin1Char('+') + permission);
            rest.remove(permission + QLatin1Char('+'));
            rest.remove(QLatin1Char('.') + permission);
            if (rest == permission) {
                rest = QStringLiteral("Card");
            }
            if (!rest.contains(permission) && mod.validSpell.isEmpty()) {
                validCardParam = rest;
                mod.validSpell = QStringLiteral("Spell.MayPlaySource");
            }
        }
    }
    if (!mod.validSpell.isEmpty() && mod.applies == Applies::Any &&
        mod.validSpell.startsWith(QLatin1String("Activated"))) {
        mod.applies = Applies::Ability;
    }
    // A plain `ValidSpell$ Spell` only says the static prices spells: every spell has that, so it adds no filter.
    if (mod.validSpell == QLatin1String("Spell") && mod.applies == Applies::Any) {
        mod.applies = Applies::Spell;
    }
    // The shared spell/ability selector reads a `Spell.<prop>` / `Activated.<prop>` filter against the spell or
    // ability being priced (a union like `Spell,Activated.!ManaAbility` covers both). A form it does not know keeps
    // the reason: a filter the server can't test would price every spell or ability.
    if (!mod.validSpell.isEmpty() && mod.validSpell != QLatin1String("Spell")) {
        mod.validSpellSelector = SpellAbilitySelector::parse(mod.validSpell, true);
        const bool spellOnly = mod.validSpellSelector.namesSpell() && !mod.validSpellSelector.namesActivated() &&
                               !mod.validSpellSelector.namesSpecialAction();
        const bool activatedOnly = mod.validSpellSelector.namesActivated() && !mod.validSpellSelector.namesSpell() &&
                                   !mod.validSpellSelector.namesSpecialAction();
        const bool specialOnly = mod.validSpellSelector.namesSpecialAction() && !mod.validSpellSelector.namesSpell() &&
                                 !mod.validSpellSelector.namesActivated();
        const bool xCost =
            mod.validSpell.contains(QLatin1String(".XCost")) || mod.validSpell.contains(QLatin1String("+XCost"));
        if (activatedOnly && mod.applies == Applies::Ability) {
            // An activated-ability filter: the pricing seam reads it, and vetoes when it can't.
        } else if (spellOnly && mod.validSpellSelector.isSupported() && !xCost) {
            // (`Spell.XCost<op><n>` stays manual, #2533: the X isn't known where a cost is priced.)
            // A `Spell.<prop>` filter prices spells; the pricing seam matches it against the spell being priced.
            mod.applies = Applies::Spell;
        } else if (specialOnly && mod.validSpellSelector.isSupported()) {
            // `Static.MorphUp`: a special action's cost, not a spell's or an ability's. The turn-face-up payment
            // matches it; ordinary spell pricing skips it.
            if (mod.validSpell.contains(QLatin1String("Static.MorphUp"))) {
                mod.specialActionKind = SpecialActionKind::MorphUp;
            } else if (mod.validSpell.contains(QLatin1String("Static.Plotting"))) {
                mod.specialActionKind = SpecialActionKind::Plot;
            } else if (mod.validSpell.contains(QLatin1String("Static.Unlock"))) {
                mod.specialActionKind = SpecialActionKind::Unlock;
            }
            mod.applies = Applies::SpecialAction;
        } else if (!spellOnly && !activatedOnly && !specialOnly && mod.applies == Applies::Any &&
                   mod.validSpellSelector.isSupported() && !xCost) {
            // A union of a spell and an ability filter (`Spell,Activated.!ManaAbility`, Tithe Taker): the pricing seam
            // judges the spell half, but never charges the ability half (paid by hand), so the static stays manual.
            mod.abilityHalfUnpriced = true;
            mod.reasons.append(QStringLiteral("validSpell:") + mod.validSpell);
        } else {
            // A filter the server can't test would price every spell or ability: the static stays manual.
            mod.reasons.append(QStringLiteral("validSpell:") + mod.validSpell);
        }
    }
    parseActivator(ability.param(key("Activator")).trimmed(), mod);

    mod.validCardText = validCardParam;
    mod.validCard = ValidSelector::parse(mod.validCardText);
    for (const QString &part : mod.validCard.unsupported) {
        mod.reasons.append(QStringLiteral("valid:") + part);
    }
    mod.affectedZone = ability.param(key("AffectedZone")).trimmed();
    mod.ignoreGeneric = ability.param(key("IgnoreGeneric")).trimmed() == QLatin1String("True");

    bool ok = false;
    if (ability.has(key("MinMana"))) {
        mod.minMana = ability.param(key("MinMana")).trimmed().toInt(&ok);
        if (!ok) {
            mod.minMana = 0;
            mod.reasons.append(QStringLiteral("minmana:") + ability.param(key("MinMana")));
        }
    }

    // Amount$: an integer, or an SVar holding one. Anything counted at cast time is unsupported.
    if (ability.has(key("Amount"))) {
        QString text = ability.param(key("Amount")).trimmed();
        int value = text.toInt(&ok);
        if (!ok && svars.contains(text)) {
            value = svars.value(text).trimmed().toInt(&ok);
        }
        if (ok) {
            mod.amount = value;
        } else if (!parseTally(svars.value(text, text), mod)) {
            const CountExpr expr = CountExpr::parseAmount(text, svars);
            if (expr.isSupported() && !expr.usesTarget() && !expr.usesLibraryCards()) {
                mod.counted = true;
                mod.count = expr;
            } else {
                mod.reasons.append(QStringLiteral("amount:") + text);
            }
        }
    } else {
        mod.amount = 1; // `Color$` without Amount$ means once; Cost$-only raises don't use it
    }

    const QString colorText = ability.param(key("Color")).trimmed();
    if (!colorText.isEmpty()) {
        mod.colors = ManaCost::parse(colorText);
        if (!mod.colors.valid) {
            mod.reasons.append(QStringLiteral("color:") + colorText);
        }
    }
    if (raise && ability.has(key("Cost"))) {
        const Cost extra = Cost::parse(ability.param(key("Cost")));
        mod.addMana = extra.mana;
        mod.extraParts = extra.parts;
        const QString xSvar = svars.value(QStringLiteral("X")).trimmed();
        mod.xPartsAreAnnounced = xSvar.isEmpty() || xSvar == QLatin1String("Count$xPaid");
        for (const QString &token : extra.unknownTokens) {
            mod.reasons.append(QStringLiteral("cost:") + token);
        }
        if (!ability.has(key("Amount"))) {
            mod.amount = 0;
        } else if (!extra.mana.isEmpty() && mod.colors.isEmpty()) {
            mod.scaleAddMana = true;
        }
    }
    if (mod.amount == 0 && !mod.counted && mod.tally == Tally::None && mod.colors.isEmpty() && mod.addMana.isEmpty() &&
        mod.extraParts.isEmpty() && mod.reasons.isEmpty()) {
        mod.reasons.append(QStringLiteral("no-amount"));
    }

    // COST-COND: IsPresent$ / CheckSVar$ / named Condition$ are read by StaticCondition and measured at cast time;
    // ValidTarget$ is matched against the arrows. The rest still keeps the modifier manual.
    mod.condition = StaticCondition::parseParams(ability);
    for (const QString &why : mod.condition.reasons) {
        mod.reasons.append(QStringLiteral("cond:") + why);
    }
    if (ability.has(key("ValidTarget"))) {
        mod.hasValidTarget = true;
        mod.validTargetText = ability.param(key("ValidTarget")).trimmed();
        // `ValidTarget$Spell.X` names a spell on the stack: read X like a card (the server also checks the target
        // is a spell). Only when every alternative is a Spell, so a mixed list is not half-applied.
        QStringList alternatives = mod.validTargetText.split(QLatin1Char(','));
        // `Player.EnchantedBy`: the player the source Aura is attached to. It is a player word, not a card
        // selector, so it is taken out of the text ValidSelector reads and matched by the server.
        for (int i = alternatives.size() - 1; i >= 0; --i) {
            if (alternatives.at(i).trimmed() == QLatin1String("Player.EnchantedBy")) {
                mod.validTargetEnchantedPlayer = true;
                alternatives.removeAt(i);
            } else if (alternatives.at(i).trimmed() == QLatin1String("You")) {
                // `You`: the static's controller as the target (Monastery Siege: spells that target you).
                mod.validTargetController = true;
                alternatives.removeAt(i);
            }
        }
        bool allSpells = !alternatives.isEmpty();
        for (const QString &alternative : alternatives) {
            const QString text = alternative.trimmed();
            allSpells = allSpells && (text == QLatin1String("Spell") || text.startsWith(QLatin1String("Spell.")));
        }
        QStringList translated;
        for (const QString &alternative : alternatives) {
            const QString text = alternative.trimmed();
            translated.append(allSpells ? QStringLiteral("Card") + text.mid(5) : text);
        }
        mod.validTargetSpellOnly = allSpells;
        if (!translated.isEmpty()) {
            mod.validTarget = ValidSelector::parse(translated.join(QLatin1Char(',')));
            for (const QString &part : mod.validTarget.unsupported) {
                mod.reasons.append(QStringLiteral("validTarget:") + part);
            }
        }
    }
    if (ability.has(key("UnlessValidTarget"))) {
        mod.unlessValidTarget =
            mod.hasValidTarget && ability.param(key("UnlessValidTarget")).trimmed() == QLatin1String("True");
    }
    if (ability.has(key("ForEachShard"))) {
        mod.forEachShard = wubrgLetterText(ability.param(key("ForEachShard")).trimmed());
    }
    // `Relative$ True` makes the amount be read against the spell being priced instead of the static's host. For a
    // static that only prices its own spell (`ValidCard$ Card.Self`) the two are the same card, so it is a no-op there.
    mod.relative = ability.param(key("Relative")).trimmed() == QLatin1String("True");
    if (!mod.relative && (mod.tally == Tally::TargetedObjects || mod.tally == Tally::TargetedObjectsDistinct)) {
        // The caster's arrows are only read when the amount is the spell being priced's.
        mod.reasons.append(QStringLiteral("amount:") + ability.param(key("Amount")).trimmed());
    }
    const bool relativeIsSelf = mod.relative && mod.validCardText == QLatin1String("Card.Self");
    // ...but only when the count is the board's, not something paid or chosen while casting this very spell.
    bool paidWhileCasting = false;
    if (relativeIsSelf && ability.has(key("Amount"))) {
        const QString text = ability.param(key("Amount")).trimmed();
        paidWhileCasting = mod.count.usesCastTimeValue();
        const bool targetTallyOnly = mod.tally == Tally::TargetedObjects || mod.tally == Tally::TargetedObjectsDistinct;
        // Text fallback for forms that never parse into a tree (CostPaid, Targeted, CheckTgt), SVar bodies included.
        const QString body = svars.value(text, text);
        for (const QString &probe : {text, body}) {
            paidWhileCasting = paidWhileCasting || probe.contains(QLatin1String("xPaid")) ||
                               probe.contains(QLatin1String("CostPaid")) ||
                               (!targetTallyOnly && probe.contains(QLatin1String("Targeted"))) ||
                               probe.contains(QLatin1String("CheckTgt"));
        }
    }
    // CS5: "the first <kind> spell you cast each turn". The server counts the activator's earlier matching casts when
    // it prices the spell; only a spell price (`Type$ Spell`) has a cast history to read.
    const bool firstSpellOnly =
        ability.param(key("OnlyFirstSpell")).trimmed() == QLatin1String("True") && mod.applies == Applies::Spell;
    mod.onlyFirstSpell = firstSpellOnly;
    // Relative without a host-dependent amount: a board count (read from the caster's side by the server), a tally, or
    // a plain amount. Counts of what was paid or targeted while casting still need the payment.
    bool relativeReadable = false;
    if (mod.relative) {
        if (relativeIsSelf) {
            relativeReadable = !paidWhileCasting;
        } else if (mod.counted) {
            relativeReadable = !mod.count.usesCastTimeValue() && !mod.count.usesTarget();
        } else {
            relativeReadable = true;
        }
    }
    // A parameter that isn't read may be a condition: without it the line would always apply.
    QSet<QString> read = {"Type",      "ValidSpell", "ValidCard", "Affected", "AffectedZone",  "EffectZone",
                          "Activator", "Amount",     "Color",     "MinMana",  "IgnoreGeneric", "ValidTarget"};
    if (raise) {
        read.insert(key("Cost"));
    }
    if (relativeReadable) {
        read.insert(key("Relative"));
    }
    if (firstSpellOnly) {
        read.insert(key("OnlyFirstSpell"));
    }
    if (mod.unlessValidTarget) {
        read.insert(key("UnlessValidTarget"));
    }
    if (mod.applies == Applies::SpecialAction && mod.specialActionKind == SpecialActionKind::Foretell) {
        read.insert(key("FirstForetell")); // the foretell payment counts the cards foretold this turn
    }
    refuseUnread(ability, read, QStringLiteral("cond:"), mod.reasons);
    mod.reasons.removeDuplicates();
    return mod;
}

QStringList CostModifier::staticReasons(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    const CostModifier mod = parse(ability, svars);
    QStringList why = mod.reasons;
    if (mod.activator == Activator::Other) {
        why.append(QStringLiteral("activator:") + mod.activatorText);
    }
    why.removeDuplicates();
    return why;
}

CostModifier CostModifier::fromAbilityParam(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    CostModifier mod;
    mod.kind = Kind::Reduce;
    mod.applies = Applies::Ability;
    if (!ability.has(QStringLiteral("ReduceCost"))) {
        return mod;
    }
    const QString text = ability.param(QStringLiteral("ReduceCost")).section(QLatin1Char(':'), 0, 0).trimmed();
    bool ok = false;
    const int value = text.toInt(&ok);
    if (ok) {
        mod.amount = qMax(0, value);
        return mod;
    }
    // `ReduceCost$ <mana cost> | ReduceAmount$ <count>`: the whole mana cost is reduced while the count holds
    // (Flying Drone, Kami of Jealous Thirst; both counts are 0/1 comparisons).
    if (ability.has(QStringLiteral("ReduceAmount"))) {
        const ManaCost mana = ManaCost::parse(text);
        const CountExpr expr = CountExpr::parseAmount(ability.param(QStringLiteral("ReduceAmount")).trimmed(), svars);
        if (mana.valid && !mana.isEmpty() && expr.isSupported() && !expr.usesTarget() && !expr.usesLibraryCards()) {
            mod.colors = mana;
            mod.counted = true;
            mod.count = expr;
            return mod;
        }
    }
    const CountExpr expr = CountExpr::parseAmount(text, svars);
    if ((!svars.contains(text) && !text.startsWith(QLatin1String("Count$"))) || !expr.isSupported() ||
        expr.usesTarget() || expr.usesLibraryCards()) {
        mod.reasons.append(QStringLiteral("param:ReduceCost"));
        return mod;
    }
    mod.counted = true;
    mod.count = expr;
    return mod;
}

CostModifier CostModifier::fromAffinityKeyword(const QString &line, bool *isAffinity)
{
    CostModifier mod;
    mod.kind = Kind::Reduce;
    mod.applies = Applies::Spell;
    mod.validCardText = QStringLiteral("Card.Self");
    mod.validCard = ValidSelector::parse(mod.validCardText);
    const QStringList parts = line.split(QLatin1Char(':'));
    const bool is = parts.size() >= 2 && parts.first().trimmed() == QLatin1String("Affinity");
    if (isAffinity) {
        *isAffinity = is;
    }
    if (!is) {
        mod.reasons.append(QStringLiteral("not-affinity"));
        return mod;
    }
    const QString type = parts.at(1).trimmed();
    const ValidSelector selector = ValidSelector::parse(type);
    if (type.isEmpty() || !selector.unsupported.isEmpty()) {
        mod.reasons.append(QStringLiteral("affinity:") + type);
        return mod;
    }
    // Affinity counts permanents the caster controls; a `.YouCtrl` the script already wrote isn't doubled.
    const QString valid =
        type.contains(QLatin1String("YouCtrl"))
            ? type
            : type + (type.contains(QLatin1Char('.')) ? QStringLiteral("+YouCtrl") : QStringLiteral(".YouCtrl"));
    mod.count = CountExpr::parseAmount(QStringLiteral("Count$Valid ") + valid, {});
    if (!mod.count.isSupported() || mod.count.usesTarget() || mod.count.usesLibraryCards()) {
        mod.reasons.append(QStringLiteral("affinity:") + type);
        return mod;
    }
    mod.counted = true;
    return mod;
}

CostModifier CostModifier::fromMayFlashKeyword(const QString &line, bool needsFlash, bool *isMayFlash)
{
    const QStringList parts = line.split(QLatin1Char(':'));
    const bool is = parts.first().trimmed().compare(QLatin1String("MayFlashCost"), Qt::CaseInsensitive) == 0;
    if (isMayFlash) {
        *isMayFlash = is;
    }
    CostModifier mod;
    if (!is) {
        mod.reasons.append(QStringLiteral("not-mayflashcost"));
        return mod;
    }
    mod.kind = Kind::Raise;
    mod.applies = Applies::Spell;
    mod.validCardText = QStringLiteral("Card.Self");
    mod.validCard = ValidSelector::parse(mod.validCardText);
    bool ok = false;
    const int amount = parts.size() >= 2 ? parts.at(1).trimmed().toInt(&ok) : 0;
    if (!ok || amount < 0) {
        mod.reasons.append(QStringLiteral("mayflashcost:") + (parts.size() >= 2 ? parts.at(1).trimmed() : QString()));
        return mod;
    }
    mod.amount = needsFlash ? amount : 0;
    return mod;
}

CostModifier CostModifier::fromHarmonizeTap(int power)
{
    CostModifier mod;
    mod.kind = Kind::Reduce;
    mod.applies = Applies::Spell;
    mod.tapCreatureForPower = true;
    mod.amount = qMax(0, power);
    return mod;
}

CostModifier CostModifier::fromEmergeSacrifice(int manaValue)
{
    CostModifier mod;
    mod.kind = Kind::Reduce;
    mod.applies = Applies::Spell;
    mod.amount = qMax(0, manaValue);
    return mod;
}

QString CostModifier::castAffinityOf(const ScriptAbility &ability)
{
    if (ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous")) {
        return {};
    }
    for (const auto &pair : ability.params) {
        if (pair.first != QLatin1String("Mode") && pair.first != QLatin1String("AffectedZone") &&
            pair.first != QLatin1String("AddKeyword") && pair.first != QLatin1String("Affected") &&
            pair.first != QLatin1String("Description")) {
            return {};
        }
    }
    if (ability.param(QStringLiteral("AffectedZone")).trimmed() != QLatin1String("Stack") ||
        ability.param(QStringLiteral("Affected")).trimmed() != QLatin1String("Card.CastSa Spell.MayPlaySource")) {
        return {};
    }
    const QString keyword = ability.param(QStringLiteral("AddKeyword")).trimmed();
    return fromAffinityKeyword(keyword).isSupported() ? keyword : QString();
}

QList<CostModifier> CostModifier::fromFace(const CardFace &face)
{
    QList<CostModifier> result;
    for (const ScriptAbility &ability : face.statics) {
        if (isCostModifier(ability)) {
            result.append(parse(ability, face.svars));
        }
    }
    return result;
}

Cost applyCostModifiers(const Cost &cost, const QList<CostModifier> &modifiers)
{
    if (cost.mana.noCost) {
        return cost;
    }
    Cost result = cost;
    const int startValue = result.mana.manaValue();
    int minMana = 0;
    bool changed = false;
    for (const CostModifier &mod : modifiers) {
        if (mod.kind != CostModifier::Kind::Raise || mod.minimumTotal) {
            continue;
        }
        changed = true;
        if (mod.colors.isEmpty() && !mod.scaleAddMana) {
            result.mana.addGeneric(mod.amount);
        }
        for (int times = 0; times < mod.amount && !mod.colors.isEmpty(); ++times) {
            addShards(result.mana, mod.colors);
        }
        if (mod.scaleAddMana) {
            for (int times = 0; times < mod.amount; ++times) {
                addShards(result.mana, mod.addMana);
            }
        } else {
            addShards(result.mana, mod.addMana);
        }
        for (const CostPart &part : mod.extraParts) {
            result.parts.append(part);
        }
    }
    QList<ManaShard> removedRestricted;
    for (const CostModifier &mod : modifiers) {
        if (mod.kind != CostModifier::Kind::Reduce || mod.paysGeneric) {
            continue;
        }
        changed = true;
        reduce(result.mana, mod, &removedRestricted);
        minMana = qMax(minMana, mod.minMana);
    }
    // MinMana$: a reduction may not take the total below this (never above what the cost started at).
    const int minFloor = qMin(minMana, startValue);
    int floor = minFloor;
    for (const CostModifier &mod : modifiers) {
        if (mod.minimumTotal) {
            floor = qMax(floor, mod.amount);
        }
    }
    for (const CostModifier &mod : modifiers) {
        if (mod.minimumTotal) {
            result.minimumMana = qMax(result.minimumMana, mod.amount);
        }
    }
    // Restore restricted-X shards removed below MinMana$ before filling any remaining floor with generic mana.
    while (!removedRestricted.isEmpty() && result.mana.manaValue() < minFloor) {
        result.mana.shards.append(removedRestricted.takeLast());
    }
    if (result.mana.manaValue() < floor) {
        result.mana.addGeneric(floor - result.mana.manaValue());
    }
    // The total cost is known now: what pays part of it (Delve, Improvise) also pays part of the minimum.
    for (const CostModifier &mod : modifiers) {
        if (mod.paysGeneric) {
            changed = true;
            const int removed = removeGeneric(result.mana, mod.amount);
            result.minimumMana = qMax(0, result.minimumMana - removed);
            result.genericPaid += mod.amount - removed; // left to generic mana that depends on how symbols are paid
        }
    }
    if (changed && !result.mana.isEmpty()) {
        result.empty = false;
    }
    return result;
}

} // namespace rules
