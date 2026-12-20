#ifndef COCKATRICE_RULES_LINK_CONDITION_H
#define COCKATRICE_RULES_LINK_CONDITION_H

#include "card_script.h"
#include "defined_spec.h"
#include "link_facts.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QList>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

namespace rules
{

/**
 * RAMP-SEARCH: the `ConditionDefined$` / `ConditionPresent$` / `ConditionCompare$` gate on one chain link ("if you
 * control four or more lands, untap that land"; "put it onto the battlefield if it's a land card"). Only the two
 * readable forms are supported: `ConditionDefined$ Remembered` counts the remembered cards matching the selector; no
 * `ConditionDefined$` counts the permanents on the battlefield matching it (`YouCtrl` and the like are relative to the
 * effect's controller). `ConditionCompare$` is a literal such as `GE4`; the default is `GE1`. Anything else leaves
 * reasons non-empty.
 */
struct LinkCondition
{
    bool present = false;      ///< the link carries a ConditionPresent$
    bool onRemembered = false; ///< ConditionDefined$ Remembered: count the remembered cards, not the battlefield
    ValidSelector selector;
    ConditionCompare compare;
    /// Why it can't be evaluated, named by the value that is missing: `valid:<part>`, `defined:<form>`,
    /// `compare:<text>`, or `param:<api>.<key>` for the key's own shape.
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return reasons.isEmpty();
    }

    /// Every condition key of @p link (a link with no condition parses as present == false, supported).
    static LinkCondition parse(const ScriptAbility &link)
    {
        LinkCondition out;
        const bool hasDefined = link.has(QStringLiteral("ConditionDefined"));
        const bool hasCompare = link.has(QStringLiteral("ConditionCompare"));
        const bool hasPresent = link.has(QStringLiteral("ConditionPresent"));
        if (!hasDefined && !hasCompare && !hasPresent) {
            return out;
        }
        const QString prefix = QStringLiteral("param:%1.").arg(link.api);
        if (!hasPresent) {
            out.reasons.append(prefix + QStringLiteral("ConditionPresent"));
            return out;
        }
        out.present = true;
        if (hasDefined) {
            const QString form = link.param(QStringLiteral("ConditionDefined")).trimmed();
            if (form == QLatin1String("Remembered")) {
                out.onRemembered = true;
            } else {
                // BLOCKER-ATTRIBUTION: name the form itself, not the API that asked for it.
                out.reasons.append(QStringLiteral("defined:") + form);
            }
        }
        out.selector = ValidSelector::parse(link.param(QStringLiteral("ConditionPresent")).trimmed());
        if (!out.selector.isSupported()) {
            if (out.selector.unsupported.isEmpty()) {
                out.reasons.append(prefix + QStringLiteral("ConditionPresent"));
            } else {
                for (const QString &part : out.selector.unsupported) {
                    out.reasons.append(QStringLiteral("valid:") + part);
                }
            }
        }
        if (hasCompare) {
            static const QRegularExpression form(QStringLiteral("^(GE|GT|LE|LT|EQ|NE)(\\d+)$"));
            const QString text = link.param(QStringLiteral("ConditionCompare")).trimmed();
            const QRegularExpressionMatch match = form.match(text);
            if (!match.hasMatch()) {
                out.reasons.append(QStringLiteral("compare:") + text);
            } else {
                const QString op = match.captured(1);
                out.compare.op = op == QLatin1String("GE")   ? ConditionCompare::GE
                                 : op == QLatin1String("GT") ? ConditionCompare::GT
                                 : op == QLatin1String("LE") ? ConditionCompare::LE
                                 : op == QLatin1String("LT") ? ConditionCompare::LT
                                 : op == QLatin1String("EQ") ? ConditionCompare::EQ
                                                             : ConditionCompare::NE;
                out.compare.value = match.captured(2).toInt();
            }
        }
        return out;
    }
};

/**
 * CONDITION-GATE: the generic `ConditionPresent$` / `ConditionDefined$` / `ConditionCompare$` (and `ConditionZone$
 * Battlefield`) gate on any chain link: the link runs only when the number of objects matching the selector satisfies
 * the compare (Forge's default GE1). The objects are the cards `ConditionDefined$` names (Self, Targeted,
 * ParentTarget, Enchanted, Equipped, Remembered, TriggeredCard, ChosenCard, Imprinted), or, without it, the permanents
 * on the battlefield (`YouCtrl` and the like relative to the effect's controller). The compare's operand may be an
 * SVar (`GEX`), and so may the selector's (`Card.cmcLEX`: SVar X); the caller checks that they can be counted.
 *
 * The resolver measures the gate when it plans the link and drops the keys from the link the effect sees (without()).
 * A few effects read the same keys themselves with their own meaning (readsItself()); the gate leaves them alone.
 */
struct LinkGate
{
    bool present = false;   ///< the link carries a gate the generic reader owns
    bool blessing = false;  ///< `Condition$ Blessing`: controller has the city's blessing
    bool turn = false;      ///< `ConditionPlayerTurn$`: whose turn it is, judged against the effect's controller
    bool turnWanted = true; ///< `ConditionPlayerTurn$ True` (it is the controller's turn) or `False`
    /// `ConditionManaSpent$ W U ...`: how many mana of each colour (W U B R G) the spell's cost must have spent.
    QList<int> manaNeeded;
    bool hasPresence = false;  ///< ConditionPresent$/ConditionDefined$/ConditionCompare$/ConditionZone$
    bool onBattlefield = true; ///< no ConditionDefined$: count the battlefield
    DefinedSpec defined;       ///< ConditionDefined$, when onBattlefield is false
    bool parentTarget = false; ///< ConditionDefined$ ParentTarget: the parent link's one card target
    /// ConditionDefined$ RememberedLKI: the remembered cards as they were when they left. Read like Remembered, but
    /// only when the selector reads what survives the move (types, colours, names), see lkiSelectorReadable().
    bool lki = false;
    /// ConditionDefined$ Sacrificed: the cards the activated ability's cost sacrificed, read from the facts recorded
    /// when it was paid. The support check keeps the reason unless the ability's cost records them.
    bool sacrificed = false;
    /// `ConditionZone$` other than Battlefield (Graveyard, Hand, Exile, Library, Stack): count the cards of every
    /// player in that zone that match the selector. Empty = the battlefield. Not combined with ConditionDefined$.
    QString zone;
    ValidSelector selector;
    ConditionCompare compare;
    /// The selector reads something an earlier link of the same resolve may change (counters, P/T, tapped, combat,
    /// attachment, zone). The gate is measured when the link is planned, before earlier links run, so such a gate
    /// behind another effect stays manual.
    bool stateDependent = false;
    /// The selector reads control (`YouCtrl` ...): only a board change (GainControl counts as one) can alter it.
    bool controlDependent = false;
    /// What the gate reads (F1-2). An earlier link that writes none of it can't change the gate's answer.
    linkfacts::Reads reads;
    /// Why it can't be measured: `valid:<part>`, `defined:<form>`, or `param:<api>.Condition*` for the keys' own shape.
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return reasons.isEmpty();
    }

    static bool hasPresenceKeys(const ScriptAbility &link)
    {
        return link.has(QStringLiteral("ConditionPresent")) || link.has(QStringLiteral("ConditionDefined")) ||
               link.has(QStringLiteral("ConditionCompare")) || link.has(QStringLiteral("ConditionZone"));
    }

    /// Forge's own presence keys (`IsPresent$` with `PresentCompare$` / `PresentZone$` / `PresentDefined$`), the
    /// spelling a DelayedTrigger, a trigger mode and an effect all share.
    static bool hasForgePresenceKeys(const ScriptAbility &link)
    {
        return link.has(QStringLiteral("IsPresent")) || link.has(QStringLiteral("PresentCompare")) ||
               link.has(QStringLiteral("PresentZone")) || link.has(QStringLiteral("PresentDefined"));
    }

    /// Whether the generic link gate owns the Forge presence keys of @p link. Only a non-activated link:
    /// an activated ability's presence keys are its activation condition (the activation command reads them
    /// through StaticCondition), a DelayedTrigger hands them to the trigger line it registers, and an
    /// ImmediateTrigger reads its own condition.
    static bool ownsForgePresence(const ScriptAbility &link)
    {
        // A link carrying both spellings keeps both for its own parser: one count can't stand for two gates.
        return link.kind != QLatin1String("AB") && link.api != QLatin1String("DelayedTrigger") &&
               link.api != QLatin1String("ImmediateTrigger") && hasForgePresenceKeys(link) && !hasPresenceKeys(link);
    }

    static bool hasBlessingCondition(const ScriptAbility &link)
    {
        return link.param(QStringLiteral("Condition")).trimmed() == QLatin1String("Blessing");
    }

    static bool hasTurnKey(const ScriptAbility &link)
    {
        return link.has(QStringLiteral("ConditionPlayerTurn"));
    }

    static bool hasManaSpentKey(const ScriptAbility &link)
    {
        return link.has(QStringLiteral("ConditionManaSpent"));
    }

    static bool hasKeys(const ScriptAbility &link)
    {
        return hasPresenceKeys(link) || ownsForgePresence(link) || hasBlessingCondition(link) || hasTurnKey(link) ||
               hasManaSpentKey(link);
    }

    /// The colours `ConditionManaSpent$` names, as counts in WUBRG order; an empty list when a word isn't a colour.
    static QList<int> parseManaSpent(const QString &value)
    {
        static const QString letters = QStringLiteral("WUBRG");
        QList<int> out(5, 0);
        const QStringList words = value.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (words.isEmpty()) {
            return {};
        }
        for (const QString &word : words) {
            const int index = word.size() == 1 ? static_cast<int>(letters.indexOf(word.at(0))) : -1;
            if (index < 0) {
                return {};
            }
            ++out[index];
        }
        return out;
    }

    /// Effects that read these keys themselves (RAMP-SEARCH Untap/ChangeZone from the library, DelayedTrigger's
    /// remembered objects, ImmediateTrigger, Tap/Untap), so the generic gate stays out of their way.
    static bool readsItself(const ScriptAbility &link)
    {
        const QString &api = link.api;
        if (api == QLatin1String("ImmediateTrigger") || api == QLatin1String("DelayedTrigger")) {
            return true;
        }
        // H8: only the untap of the remembered cards counts its own gate (UntapRememberedEffect). Every other Tap and
        // Untap ("untap it if the land was nonbasic", "tap it if it is untapped") is gated by the generic reader.
        if (api == QLatin1String("Untap")) {
            return !link.has(QStringLiteral("ValidTgts")) &&
                   link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered");
        }
        // J4d: only the move of the remembered cards reads its own gate; a plain search ("if you control four or fewer
        // lands, search your library...") is gated by the generic reader like any other link.
        return api == QLatin1String("ChangeZone") &&
               link.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Library") &&
               link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered");
    }

    /// F3-11: whether a `ConditionDefined$ RememberedLKI` selector reads only what a card keeps after it left the
    /// battlefield. Control, counters, P/T, combat and attachment state, and tokens (which no longer exist) are the
    /// last-known state the server does not keep, so those stay manual.
    static bool lkiSelectorReadable(const QString &present)
    {
        static const QRegularExpression lost(
            QStringLiteral("Ctrl|[Cc]ontroll|counters_|[Pp]ower|[Tt]oughness|[Tt]apped|[Aa]ttacking|[Bb]locking|"
                           "[Bb]locked|[Uu]nblocked|[Dd]amaged|[Aa]ttached|[Ee]nchanted|[Ee]quipped|inZone|[Ss]ick|"
                           "[Tt]oken|[Ff]aceDown"));
        return !lost.match(present).hasMatch();
    }

    static LinkGate parse(const ScriptAbility &link)
    {
        LinkGate out;
        const bool forge = ownsForgePresence(link);
        const bool readConditions = !readsItself(link);
        if (!forge && (!hasKeys(link) || !readConditions)) {
            return out;
        }
        out.present = true;
        const QString prefix = QStringLiteral("param:%1.").arg(link.api);
        if (readConditions) {
            out.blessing = hasBlessingCondition(link);
            if (hasTurnKey(link)) {
                const QString turn = link.param(QStringLiteral("ConditionPlayerTurn")).trimmed();
                out.turn = turn == QLatin1String("True") || turn == QLatin1String("False");
                out.turnWanted = turn == QLatin1String("True");
                if (!out.turn) {
                    out.reasons.append(prefix + QStringLiteral("ConditionPlayerTurn"));
                }
            }
            if (hasManaSpentKey(link)) {
                out.manaNeeded = parseManaSpent(link.param(QStringLiteral("ConditionManaSpent")));
                if (out.manaNeeded.isEmpty()) {
                    out.reasons.append(prefix + QStringLiteral("ConditionManaSpent"));
                }
            }
        }
        static const QRegularExpression changing(
            QStringLiteral("counters_|[Pp]ower|[Tt]oughness|[Tt]apped|[Aa]ttacking|[Bb]locking|[Dd]amaged|"
                           "[Aa]ttached|[Ee]nchanted|[Ee]quipped|inZone|[Ss]ick"));
        static const QRegularExpression control(QStringLiteral("Ctrl|[Cc]ontroll"));
        if (forge) {
            // Forge's own presence keys on a non-activated link: the resolver measures them like a
            // ConditionPresent$ gate (IsPresent$ is the selector, PresentCompare$ the count, PresentZone$ the
            // zone list and PresentDefined$ the objects).
            if (!link.has(QStringLiteral("IsPresent"))) {
                for (const QString &key : {QStringLiteral("PresentCompare"), QStringLiteral("PresentZone"),
                                           QStringLiteral("PresentDefined")}) {
                    if (link.has(key)) {
                        out.reasons.append(prefix + key);
                    }
                }
                out.onBattlefield = false;
                return out;
            }
            out.hasPresence = true;
            const QString present = link.param(QStringLiteral("IsPresent")).trimmed();
            out.selector = ValidSelector::parse(present, true, false, false, false, true);
            for (const QString &part : out.selector.unsupported) {
                out.reasons.append(QStringLiteral("valid:") + part);
            }
            if (!out.selector.isSupported() && out.selector.unsupported.isEmpty()) {
                out.reasons.append(prefix + QStringLiteral("IsPresent"));
            }
            out.stateDependent = changing.match(present).hasMatch();
            out.controlDependent = control.match(present).hasMatch();
            out.reads.facts = linkfacts::selectorFacts(present);
            if (link.has(QStringLiteral("PresentDefined"))) {
                out.onBattlefield = false;
                const QString form = link.param(QStringLiteral("PresentDefined")).trimmed();
                out.parentTarget = form == QLatin1String("ParentTarget");
                out.lki = form == QLatin1String("RememberedLKI");
                out.defined = DefinedSpec::parse(out.lki ? QStringLiteral("Remembered") : form);
                if (out.lki && !lkiSelectorReadable(present)) {
                    out.reasons.append(QStringLiteral("defined:") + form);
                }
                using Kind = DefinedSpec::Kind;
                static const QList<Kind> readable = {Kind::Self,       Kind::Targeted,   Kind::Enchanted,
                                                     Kind::Equipped,   Kind::Remembered, Kind::Triggered,
                                                     Kind::ChosenCard, Kind::Imprinted};
                if (!out.parentTarget && (!out.defined.isSupported() || !readable.contains(out.defined.kind))) {
                    out.reasons.append(QStringLiteral("defined:") + form);
                }
                out.reads.onTargeted =
                    !out.parentTarget && out.defined.kind == Kind::Targeted && !link.has(QStringLiteral("ValidTgts"));
                if (link.has(QStringLiteral("PresentZone")) &&
                    link.param(QStringLiteral("PresentZone")).contains(QLatin1String("Hand"))) {
                    out.reasons.append(QStringLiteral("zone:Hand"));
                }
            } else if (link.has(QStringLiteral("PresentZone"))) {
                // A zone list ("a Desert on the battlefield or in your graveyard"): every listed zone counts.
                static const QSet<QString> knownZones = {QStringLiteral("Battlefield"), QStringLiteral("Graveyard"),
                                                         QStringLiteral("Hand"),        QStringLiteral("Exile"),
                                                         QStringLiteral("Library"),     QStringLiteral("Stack")};
                QStringList zones;
                for (const QString &raw : link.param(QStringLiteral("PresentZone")).split(QLatin1Char(','))) {
                    const QString zone = raw.trimmed();
                    if (!knownZones.contains(zone)) {
                        out.reasons.append(QStringLiteral("zone:") + zone);
                    } else if (!zones.contains(zone)) {
                        zones.append(zone);
                    }
                }
                out.zone = zones.join(QLatin1Char(','));
                out.reads.facts.bits &= ~static_cast<quint32>(linkfacts::Members);
                for (const QString &zone : zones) {
                    out.reads.facts.bits |= zone == QLatin1String("Battlefield") ? linkfacts::Members
                                            : zone == QLatin1String("Hand")      ? linkfacts::Hand
                                            : zone == QLatin1String("Library")   ? linkfacts::Library
                                                                                 : linkfacts::Other;
                }
            } else {
                out.reads.facts.bits |= linkfacts::Members; // counts the permanents on the battlefield
            }
            if (link.has(QStringLiteral("PresentCompare")) &&
                !ConditionCompare::parse(link.param(QStringLiteral("PresentCompare")), out.compare)) {
                out.reasons.append(QStringLiteral("compare:") + link.param(QStringLiteral("PresentCompare")).trimmed());
            }
            return out;
        }
        out.hasPresence = hasPresenceKeys(link);
        if (!out.hasPresence) {
            out.onBattlefield = false;
            return out;
        }
        if (!link.has(QStringLiteral("ConditionPresent"))) {
            // H8: Forge only tests the defined cards against ConditionPresent$; `ConditionDefined$ Targeted` alone
            // ("untap it") names what the link acts on and gates nothing.
            if (link.has(QStringLiteral("ConditionDefined")) && !link.has(QStringLiteral("ConditionCompare")) &&
                !link.has(QStringLiteral("ConditionZone"))) {
                out.hasPresence = false;
                out.onBattlefield = false;
                return out;
            }
            out.reasons.append(prefix + QStringLiteral("ConditionPresent"));
            return out;
        }
        const QString present = link.param(QStringLiteral("ConditionPresent")).trimmed();
        out.selector =
            ValidSelector::parse(present, true, false, false, false, true); // J5e: `Spell.Blue` on a targeted spell
        for (const QString &part : out.selector.unsupported) {
            out.reasons.append(QStringLiteral("valid:") + part);
        }
        if (!out.selector.isSupported() && out.selector.unsupported.isEmpty()) {
            out.reasons.append(prefix + QStringLiteral("ConditionPresent"));
        }
        out.stateDependent = changing.match(present).hasMatch();
        out.controlDependent = control.match(present).hasMatch();
        if (link.has(QStringLiteral("ConditionDefined"))) {
            out.onBattlefield = false;
            const QString form = link.param(QStringLiteral("ConditionDefined")).trimmed();
            out.parentTarget = form == QLatin1String("ParentTarget");
            out.sacrificed = form == QLatin1String("Sacrificed");
            out.lki = form == QLatin1String("RememberedLKI");
            out.defined = DefinedSpec::parse(out.lki ? QStringLiteral("Remembered") : form);
            if (out.lki && !lkiSelectorReadable(present)) {
                out.reasons.append(QStringLiteral("defined:") + form);
            }
            using Kind = DefinedSpec::Kind;
            static const QList<Kind> readable = {Kind::Self,       Kind::Targeted,  Kind::Enchanted,  Kind::Equipped,
                                                 Kind::Remembered, Kind::Triggered, Kind::ChosenCard, Kind::Imprinted};
            if (!out.parentTarget && !out.sacrificed &&
                (!out.defined.isSupported() || !readable.contains(out.defined.kind))) {
                out.reasons.append(QStringLiteral("defined:") + form);
            }
        }
        if (!out.sacrificed) { // the sacrificed cards were fixed when the cost was paid: no earlier link changes them
            out.reads.facts = linkfacts::selectorFacts(present);
        }
        if (out.onBattlefield) {
            out.reads.facts.bits |= linkfacts::Members; // counts the permanents on the battlefield
        }
        // "That creature" with no target of its own is last-known information if an earlier link moved it.
        out.reads.onTargeted = !out.onBattlefield && !out.parentTarget &&
                               out.defined.kind == DefinedSpec::Kind::Targeted &&
                               !link.has(QStringLiteral("ValidTgts"));
        if (link.has(QStringLiteral("ConditionZone"))) {
            const QString zone = link.param(QStringLiteral("ConditionZone")).trimmed();
            static const QStringList zones = {"Graveyard", "Hand", "Exile", "Library", "Stack"};
            if (zone != QLatin1String("Battlefield")) {
                if (!zones.contains(zone) || link.has(QStringLiteral("ConditionDefined"))) {
                    out.reasons.append(prefix + QStringLiteral("ConditionZone"));
                } else {
                    out.zone = zone;
                    // The count reads which cards are in that zone: only a move can change it.
                    out.reads.facts.bits &= ~static_cast<quint32>(linkfacts::Members);
                    out.reads.facts.bits |= zone == QLatin1String("Hand")      ? linkfacts::Hand
                                            : zone == QLatin1String("Library") ? linkfacts::Library
                                                                               : linkfacts::Other;
                }
            }
        }
        if (link.has(QStringLiteral("ConditionCompare")) &&
            !ConditionCompare::parse(link.param(QStringLiteral("ConditionCompare")).trimmed(), out.compare)) {
            out.reasons.append(prefix + QStringLiteral("ConditionCompare"));
        }
        return out;
    }

    /// Whether the `X` of the selector (the SVar's text @p svar) still reads the same after the earlier links of the
    /// resolve: a count fixed when the spell was cast never changes, and the controller's player counters survive
    /// plain card moves.
    static bool xStableAfter(const QString &svar, bool onlyMovesEarlier)
    {
        const QString expr = svar.trimmed();
        return linkfacts::castFixedCount(expr) || // P6a: counts fixed at cast read no board fact
               (onlyMovesEarlier && expr.startsWith(QLatin1String("Count$YourCounters")));
    }

    /// @p link without the keys parse() reads, so the effect is judged and planned on its own. Unchanged when the
    /// link has no gate the generic reader owns.
    static ScriptAbility without(const ScriptAbility &link)
    {
        const bool forge = ownsForgePresence(link);
        const bool readConditions = !readsItself(link);
        if ((!forge && !readConditions) || !hasKeys(link)) {
            return link;
        }
        ScriptAbility out = link;
        out.params.removeIf([&](const QPair<QString, QString> &p) {
            if (forge && (p.first == QLatin1String("IsPresent") || p.first == QLatin1String("PresentCompare") ||
                          p.first == QLatin1String("PresentZone") || p.first == QLatin1String("PresentDefined"))) {
                return true;
            }
            return readConditions &&
                   (p.first == QLatin1String("ConditionPresent") || p.first == QLatin1String("ConditionDefined") ||
                    p.first == QLatin1String("ConditionCompare") || p.first == QLatin1String("ConditionZone") ||
                    p.first == QLatin1String("ConditionPlayerTurn") || p.first == QLatin1String("ConditionManaSpent") ||
                    (p.first == QLatin1String("Condition") && p.second.trimmed() == QLatin1String("Blessing")));
        });
        return out;
    }
};

} // namespace rules

#endif
