// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "defined_spec.h"

namespace rules
{

namespace
{
/// Parses the `<base>.<filter>` tail of a Defined$ form into @p spec's selector.
void parseFilter(DefinedSpec &spec, const QString &value)
{
    const int dot = value.indexOf(QLatin1Char('.'));
    if (dot < 0) {
        return;
    }
    const QString rest = value.mid(dot + 1).trimmed();
    if (!rest.isEmpty()) {
        // A filter may name only properties (`Targeted.nonVehicle`, `Self.!Creature`): with no base they apply to
        // any card, so they are read as if written after `Card`.
        spec.selector = ValidSelector::parse(rest);
        if (!spec.selector.unsupported.isEmpty()) {
            const ValidSelector asCard = ValidSelector::parse(QStringLiteral("Card.") + rest);
            if (asCard.unsupported.isEmpty()) {
                spec.selector = asCard;
            }
        }
        spec.selectorErrors = spec.selector.unsupported;
    }
}

/// LKI-TRIGGERED: the kind a `Triggered<...>` form names, with or without the `LKICopy` spelling and a `.selector`
/// filter. @p lkiCopy says the LKICopy spelling was used (the live card while it is there, its LKI otherwise).
/// @p plural says the form was written in the plural (`TriggeredAttackers`): it names every such object of the event.
DefinedSpec::Kind triggeredKind(const QString &value, bool &lkiCopy, bool &plural)
{
    static const QList<QPair<QString, DefinedSpec::Kind>> bases = {
        {QStringLiteral("TriggeredCard"), DefinedSpec::Triggered},
        // Forge's generic event object and the object as it last was on the battlefield: the same record the
        // TriggeredCard spelling reads (count_expr.cpp reads TriggeredObject$ as the event card too).
        {QStringLiteral("TriggeredObject"), DefinedSpec::Triggered},
        {QStringLiteral("TriggeredLastStateBattlefield"), DefinedSpec::Triggered},
        {QStringLiteral("TriggeredNewCard"), DefinedSpec::TriggeredNew},
        {QStringLiteral("TriggeredAttacker"), DefinedSpec::TriggeredAttacker},
        {QStringLiteral("TriggeredBlocker"), DefinedSpec::TriggeredBlocker},
        {QStringLiteral("TriggeredTarget"), DefinedSpec::TriggeredTarget},
        {QStringLiteral("TriggeredSource"), DefinedSpec::TriggeredSource},
        {QStringLiteral("TriggeredSpellAbilityTargets"), DefinedSpec::TriggeredSpellAbilityTargets},
    };
    lkiCopy = false;
    plural = false;
    const QString head = value.section(QLatin1Char('.'), 0, 0);
    for (const auto &[base, kind] : bases) {
        if (head == base) {
            return kind;
        }
        if (head == base + QLatin1String("LKICopy")) {
            lkiCopy = true;
            return kind;
        }
        // The plural spelling names the same record objects: every one of them, not the one.
        if (head == base + QLatin1Char('s')) {
            plural = true;
            return kind;
        }
        if (head == base + QLatin1String("sLKICopy")) {
            plural = true;
            lkiCopy = true;
            return kind;
        }
    }
    return DefinedSpec::Unsupported;
}

/// Parses a zone-scoped `Valid<Zone> <selector>` form into @p spec: every card of that zone matching the selector.
/// @p prefix is the form's lead-in with its trailing space (`ValidExile `). False (leaving @p spec alone) when
/// nothing follows the prefix.
bool parseZoneForm(DefinedSpec &spec, const QString &value, const QString &prefix, const QString &zone)
{
    if (!value.startsWith(prefix)) {
        return false;
    }
    const QString rest = value.mid(prefix.size()).trimmed();
    if (rest.isEmpty() || rest.contains(QLatin1Char('&'))) {
        return false;
    }
    spec.kind = DefinedSpec::ValidZone;
    spec.zone = zone;
    spec.selector = ValidSelector::parse(rest);
    spec.selectorErrors = spec.selector.unsupported;
    return true;
}
} // namespace

DefinedSpec DefinedSpec::parse(const QString &value)
{
    DefinedSpec spec;
    spec.form = value.trimmed();
    const QString &v = spec.form;
    if (v.contains(QLatin1String(" & "))) {
        // Combined forms: every part must be one the server reads, else the whole value stays manual.
        QList<DefinedSpec> parts;
        for (const QString &piece : v.split(QLatin1String(" & "))) {
            DefinedSpec part = parse(piece);
            if (!part.isSupported()) {
                const PlayerSpec who = PlayerSpec::parse(piece);
                if (who.kind == PlayerSpec::Kind::You || who.kind == PlayerSpec::Kind::Each ||
                    who.kind == PlayerSpec::Kind::Opponents) {
                    part = DefinedSpec();
                    part.form = piece.trimmed();
                    part.kind = PlayerPart;
                    part.player = who;
                }
            }
            if (!part.isSupported() || part.kind == Combined) {
                return spec;
            }
            parts.append(part);
        }
        spec.kind = Combined;
        spec.parts = parts;
        return spec;
    }
    if (v.startsWith(QLatin1String("Spawner>"))) {
        // SPAWNER-REF: the offer carries the spawning trigger's record beside its own, so the inner subject is read
        // exactly like the bare form; the flag tells the server which record to read it from.
        DefinedSpec inner = parse(v.mid(8));
        // Only the event record is kept: its Triggered* objects or its stack objects. Anything else (the cards the
        // spawner's cost sacrificed) would be read from this link instead, so the form stays unread.
        const bool recordForm =
            inner.kind == Triggered || inner.kind == TriggeredNew || inner.kind == TriggeredAttacker ||
            inner.kind == TriggeredBlocker || inner.kind == TriggeredTarget || inner.kind == TriggeredSource ||
            inner.kind == TriggeredCards || inner.kind == TriggeredSpellAbilityTargets ||
            (inner.kind == StackObject &&
             (inner.stackRef == StackRef::TriggeredSpellAbility || inner.stackRef == StackRef::TriggeredSourceSA));
        if (!recordForm) {
            return spec;
        }
        inner.form = v;
        inner.spawner = true;
        return inner;
    }
    // Zone-scoped Valid forms (`ValidExile <sel>`): the cards of that zone, not the battlefield.
    if (parseZoneForm(spec, v, QStringLiteral("ValidExile "), QStringLiteral("Exile")) ||
        parseZoneForm(spec, v, QStringLiteral("ValidHand "), QStringLiteral("Hand")) ||
        parseZoneForm(spec, v, QStringLiteral("ValidLibrary "), QStringLiteral("Library"))) {
        return spec;
    }
    if (v == QLatin1String("Self") || v == QLatin1String("Card.Self") || v == QLatin1String("EffectSource") ||
        v == QLatin1String("CorrectedSelf") || v == QLatin1String("Effect.Self")) {
        // CorrectedSelf is the source with its controller corrected to the effect's controller; the server reads
        // the source itself. Effect.Self names the source even after it left the battlefield. Card.Self is Forge's
        // card spelling of the same source permanent.
        spec.kind = Self;
        spec.effectSource = v == QLatin1String("EffectSource") || v == QLatin1String("Effect.Self");
    } else if (v.startsWith(QLatin1String("Self."))) {
        // `Self.<selector>`: the effect's own permanent, kept only when it matches (`Self.nonCreature`).
        spec.kind = Self;
        parseFilter(spec, v);
    } else if (v == QLatin1String("Targeted") || v == QLatin1String("ThisTargetedCard") ||
               v == QLatin1String("TargetedCard") || v.startsWith(QLatin1String("Targeted.")) ||
               v.startsWith(QLatin1String("ThisTargetedCard.")) || v.startsWith(QLatin1String("TargetedCard."))) {
        // The chain's targets, the link's own included; a trailing filter keeps only the matching cards.
        spec.kind = Targeted;
        parseFilter(spec, v);
    } else if (v == QLatin1String("TargetedSource")) {
        spec.kind = Targeted;
        spec.targetedSource = true;
    } else if (v == QLatin1String("ParentTarget") || v.startsWith(QLatin1String("ParentTarget."))) {
        spec.kind = Targeted;
        spec.parent = true;
        parseFilter(spec, v);
    } else if (v == QLatin1String("Enchanted")) {
        spec.kind = Enchanted;
    } else if (v == QLatin1String("Equipped")) {
        spec.kind = Equipped;
    } else if (v == QLatin1String("AttachedTo") || v.startsWith(QLatin1String("AttachedTo "))) {
        // The host the source is attached to, or the cards attached to a named object
        // (`AttachedTo Targeted.Equipment`): a trailing selector keeps only the matching ones.
        spec.kind = AttachedTo;
        const QString rest = v.mid(10).trimmed(); // past "AttachedTo"
        if (!rest.isEmpty()) {
            const int dot = rest.indexOf(QLatin1Char('.'));
            const DefinedSpec host = parse(dot < 0 ? rest : rest.left(dot));
            if (host.isSupported()) {
                // `AttachedTo <defined>.<selector>`: read the attachments of what <defined> names.
                spec.parts = {host};
                if (dot >= 0) {
                    parseFilter(spec, QStringLiteral("h.") + rest.mid(dot + 1));
                }
            } else {
                spec.selector = ValidSelector::parse(rest);
                spec.selectorErrors = spec.selector.unsupported;
            }
        }
    } else if (v.startsWith(QLatin1String("AttachedBy "))) {
        // ATTACHED-BY-LKI: `AttachedBy <card>` is the permanent that card was attached to (Forge's spelling; the
        // continuous `AffectedDefined$ AttachedBy Self` is read by the static path, not here). The trigger-subject
        // forms read the offer's record of the host of the card that set it off, as it left; `Sacrificed` reads the
        // host a cost's sacrificed Aura was on (kept when it left the battlefield).
        const DefinedSpec inner = parse(v.mid(11).trimmed()); // past "AttachedBy "
        switch (inner.kind) {
            case Triggered:
            case TriggeredNew:
            case TriggeredAttacker:
            case TriggeredBlocker:
            case TriggeredTarget:
            case TriggeredSource:
            // CONNECT: the host of a sacrificed Aura, read from what the cost left behind (the Crown cycle).
            case Sacrificed:
                if (inner.selectorErrors.isEmpty()) {
                    spec.kind = AttachedBy;
                    spec.parts = {inner};
                }
                break;
            default:
                break;
        }
    } else if (v == QLatin1String("Remembered") || v == QLatin1String("RememberedCard") ||
               v == QLatin1String("RememberedLKI") || v == QLatin1String("DelayTriggerRemembered") ||
               v == QLatin1String("DelayTriggerRememberedLKI") ||
               // REMEMBERED-PARTS: DirectRemembered is the remembered list itself, without the imprint
               // indirection a RepeatEach's own reader distinguishes (repeat_each.cpp reads it first).
               v == QLatin1String("DirectRemembered")) {
        // The same remembered set; the LKI spellings keep a remembered object readable after its card left.
        spec.kind = Remembered;
    } else if (v.startsWith(QLatin1String("Remembered."))) {
        // A filtered remembering (`Remembered.Creature`): every remembered card matching the selector.
        const QString rest = v.mid(11).trimmed();
        spec.kind = Remembered;
        if (!rest.isEmpty()) {
            spec.selector = ValidSelector::parse(rest);
            spec.selectorErrors = spec.selector.unsupported;
        }
    } else if (v == QLatin1String("TriggeredCards") || v.startsWith(QLatin1String("TriggeredCards."))) {
        // COPY-BATCH: the batch of a ChangesZoneAll trigger, a trailing `.selector` keeping only matching cards
        // (`TriggeredCards.Artifact,Creature`: an artifact or creature card of the batch).
        spec.kind = TriggeredCards;
        parseFilter(spec, v);
    } else if (const Kind triggered = triggeredKind(v, spec.lkiCopy, spec.plural); triggered != Unsupported) {
        // TriggeredCard / TriggeredNewCard / TriggeredAttacker / TriggeredBlocker / TriggeredTarget / TriggeredSource /
        // TriggeredSpellAbilityTargets, each with or without the LKICopy spelling, a plural spelling and a trailing
        // `.selector` filter.
        spec.kind = triggered;
        parseFilter(spec, v);
    } else if (v == QLatin1String("TriggeredSpellAbility")) {
        spec.kind = StackObject;
        spec.stackRef = StackRef::TriggeredSpellAbility;
    } else if (v == QLatin1String("TriggeredSourceSA")) {
        spec.kind = StackObject;
        spec.stackRef = StackRef::TriggeredSourceSA;
    } else if (v == QLatin1String("Parent")) {
        spec.kind = StackObject;
        spec.stackRef = StackRef::Parent;
    } else if (v.startsWith(QLatin1String("ValidStack "))) {
        // STACK-OBJECTS: every stack object the selector names. The Spell and ability bases are allowed: the objects
        // are on a stack when judged.
        const QString rest = v.mid(11).trimmed();
        if (!rest.isEmpty()) {
            spec.kind = StackObject;
            spec.stackRef = StackRef::ValidStack;
            spec.selector = ValidSelector::parse(rest, false, false, false, false, true, true);
            spec.selectorErrors = spec.selector.unsupported;
        }
    } else if (v == QLatin1String("ChosenCard")) {
        spec.kind = ChosenCard;
    } else if (v == QLatin1String("Exiled") || v == QLatin1String("ExiledCards") || v == QLatin1String("ExiledWith") ||
               v == QLatin1String("ExiledWithSource")) {
        // ExiledWithSource is the same record: the cards the source exiled that are still in exile. `Exiled` is
        // Forge's spelling of the card a cost exiled (a card script writes it after `ExileFromGrave<...>`), which the
        // ability token records as an object like the sacrificed and discarded cost cards. `ExiledCards` is the same
        // record spelled as a set (MEMORY-REFS): the resolver reads the cost's objects first and the source's exile
        // record after, so it is normalized to `Exiled` to keep both reads.
        spec.kind = ExiledWith;
        if (v == QLatin1String("ExiledCards")) {
            spec.form = QStringLiteral("Exiled");
        }
    } else if (v == QLatin1String("TopOfLibrary")) {
        spec.kind = TopOfLibrary;
    } else if (v == QLatin1String("BottomOfLibrary")) {
        // ZO1: the other end of the same named library card; ChangeZone reads it where it reads TopOfLibrary.
        spec.kind = BottomOfLibrary;
    } else if (v == QLatin1String("Imprinted") || v == QLatin1String("Imprinted.ExiledWithSource")) {
        // MEMORY-REFS: Imprinted is the cards exiled with the source; ExiledWithSource names that same record
        // (the imprint forget trigger drops a card that leaves exile), so both read the one set.
        spec.kind = Imprinted;
    } else if (v == QLatin1String("DiscardedCards") || v == QLatin1String("Discarded")) {
        spec.kind = DiscardedCards;
    } else if (v == QLatin1String("OriginalHost") || v.startsWith(QLatin1String("OriginalHost."))) {
        // The card the ability was printed on; a trailing filter (`OriginalHost.inZoneBattlefield`) keeps it only
        // when it matches.
        spec.kind = OriginalHost;
        parseFilter(spec, v);
    } else if (v == QLatin1String("Sacrificed") || v == QLatin1String("SacrificedCards")) {
        spec.kind = Sacrificed;
    } else if (v == QLatin1String("Tapped")) {
        spec.kind = PaidTapped;
    } else if (v == QLatin1String("TriggeredSpellAbility>TappedCards")) {
        spec.kind = TriggeredSpellTapped;
    } else if (v == QLatin1String("Convoked")) {
        spec.kind = Convoked;
    } else if (v.startsWith(QLatin1String("Valid "))) {
        const QString rest = v.mid(6).trimmed();
        // Combined forms (`A & B`) are read as a union of parts by the branch above; a selector's own `&` is not.
        if (!rest.isEmpty() && !rest.contains(QLatin1Char('&'))) {
            spec.kind = ValidCards;
            // The cards judged are battlefield permanents, where combat references (`blockedBySource`) apply.
            spec.selector = ValidSelector::parse(rest, false, false, true);
            spec.selectorErrors = spec.selector.unsupported;
        }
    } else if (v.startsWith(QLatin1String("ValidAll "))) {
        // Forge's ValidAll names every matching card of the game, whichever zone it is in (a remembered card may sit
        // in a graveyard or exile). The server scans each player's zones for it.
        const QString rest = v.mid(9).trimmed();
        if (!rest.isEmpty()) {
            spec.kind = AllCards;
            spec.selector = ValidSelector::parse(rest);
            spec.selectorErrors = spec.selector.unsupported;
        }
    } else if (v.startsWith(QLatin1String("ValidGraveyard "))) {
        const QString rest = v.mid(15).trimmed();
        if (!rest.isEmpty() && !rest.contains(QLatin1Char('&'))) {
            spec.kind = ValidGraveyard;
            spec.selector = ValidSelector::parse(rest);
            spec.selectorErrors = spec.selector.unsupported;
        }
    }
    return spec;
}

bool DefinedSpec::isAttackedDefenderForm(const QString &value)
{
    return value.trimmed() == QLatin1String("TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender");
}

QStringList DefinedSpec::reasons(const QString &api, bool allowValid) const
{
    if (kind == StackObject) {
        // STACK-OBJECTS: Counter and CopySpellAbility act on a stack object; every other API reads cards in a zone.
        // Parent names the ability that spawned the link, which only a copy follows.
        if ((api != QLatin1String("Counter") && api != QLatin1String("CopySpellAbility")) ||
            (stackRef == StackRef::Parent && api != QLatin1String("CopySpellAbility"))) {
            return {QStringLiteral("defined:%1.%2").arg(api, form)};
        }
        QStringList out;
        if (stackRef == StackRef::ValidStack) {
            for (const QString &part : selectorErrors) {
                out.append(QStringLiteral("valid:") + part);
            }
        }
        return out;
    }
    if (hasPlayerPart() && api != QLatin1String("Pump") && api != QLatin1String("PreventDamage")) {
        // Only the effects that act on players as well as cards read the player parts (Pump's keyword and
        // PreventDamage's shield both take one).
        return {QStringLiteral("defined:%1.%2").arg(api, form)};
    }
    if (kind == Combined) {
        // A union of parts: each part must be one the API reads. A refusal keeps the whole value's name (it is one
        // Defined$ form), while a selector's own `valid:` parts are reported as they are.
        QStringList out;
        for (const DefinedSpec &part : parts) {
            if (part.kind == PlayerPart) {
                continue; // a player among the parts names no card (hasPlayerPart judged the API)
            }
            if (part.kind == ExiledWith) {
                // EXILED-WITH: only the exact `ExiledWith` form has a planned move out of exile; a part of a union
                // names no single origin the server can plan from, so the whole value stays manual.
                return {QStringLiteral("defined:%1.%2").arg(api, form)};
            }
            for (const QString &reason : part.reasons(api, allowValid)) {
                if (reason.startsWith(QLatin1String("defined:"))) {
                    return {QStringLiteral("defined:%1.%2").arg(api, form)};
                }
                out.append(reason);
            }
        }
        return out;
    }
    if (kind == AttachedBy) {
        // ATTACHED-BY-LKI: the card inside the form must be one the API reads; the host it was attached to is a
        // battlefield permanent the resolver looks up (the offer's record for a card that left).
        QStringList out;
        for (const DefinedSpec &part : parts) {
            for (const QString &reason : part.reasons(api, allowValid)) {
                if (reason.startsWith(QLatin1String("defined:"))) {
                    return {QStringLiteral("defined:%1.%2").arg(api, form)};
                }
                out.append(reason);
            }
        }
        return out;
    }
    if ((kind == ValidCards || kind == AllCards) && allowValid) {
        QStringList out;
        for (const QString &part : selectorErrors) {
            out.append(QStringLiteral("valid:") + part);
        }
        return out;
    }
    if (kind == Remembered && !selectorErrors.isEmpty()) {
        // A filtered remembering (`Remembered.Creature`): the selector must be fully understood.
        QStringList out;
        for (const QString &part : selectorErrors) {
            out.append(QStringLiteral("valid:") + part);
        }
        return out;
    }
    if ((kind == Targeted || kind == AttachedTo) && !selectorErrors.isEmpty()) {
        // A filtered target list (`Targeted.Creature`) or attachment host (`AttachedTo Targeted.Aura`): the
        // selector must be fully understood.
        QStringList out;
        for (const QString &part : selectorErrors) {
            out.append(QStringLiteral("valid:") + part);
        }
        return out;
    }
    if ((kind == Triggered || kind == TriggeredNew || kind == TriggeredAttacker || kind == TriggeredBlocker ||
         kind == TriggeredTarget || kind == TriggeredSource || kind == TriggeredCards) &&
        !selectorErrors.isEmpty()) {
        // A filtered trigger subject (`TriggeredCardLKICopy.Spider`): the selector must be fully understood.
        QStringList out;
        for (const QString &part : selectorErrors) {
            out.append(QStringLiteral("valid:") + part);
        }
        return out;
    }
    if (kind == ValidGraveyard) {
        QStringList out;
        // ChangeZone moves them; CopyPermanent copies them (copy_permanent.cpp plans the token copies).
        if (api != QLatin1String("ChangeZone") && api != QLatin1String("CopyPermanent")) {
            return {QStringLiteral("defined:%1.%2").arg(api, form)};
        }
        for (const QString &part : selectorErrors) {
            out.append(QStringLiteral("valid:") + part);
        }
        return out;
    }
    if (kind == ValidZone) {
        // A card in exile, hand or library is read by the effect that moves it: ChangeZone out of that zone.
        // CopyPermanent copies the cards of exile (and any other zone its handler reads) as tokens. Bookkeeping
        // reads a named zone through the shared reader (ForgetObjects$ / ImprintCards$). Play pools cards with its
        // own `Valid$` / `ValidZone$`, and reads a `ValidExile` pool as the cards it may cast from exile. Pump
        // reaches a card in the zones its `PumpZone$` names (a perpetual pump follows it); script_support keeps the
        // selector's zone inside that list.
        if (api != QLatin1String("ChangeZone") && api != QLatin1String("CopyPermanent") &&
            api != QLatin1String("Bookkeeping") && api != QLatin1String("Pump") &&
            !(api == QLatin1String("Play") && zone == QLatin1String("Exile"))) {
            return {QStringLiteral("defined:%1.%2").arg(api, form)};
        }
        QStringList out;
        for (const QString &part : selectorErrors) {
            out.append(QStringLiteral("valid:") + part);
        }
        return out;
    }
    if (kind == Targeted && targetedSource && api != QLatin1String("Pump")) {
        return {QStringLiteral("defined:%1.%2").arg(api, form)};
    }
    if (kind == PaidTapped && api != QLatin1String("PutCounter")) {
        // PAID-TAPPED: only PutCounter reads the cost-tapped permanents (the handler resolves them through the
        // shared resolver); another API stays manual.
        return {QStringLiteral("defined:%1.%2").arg(api, form)};
    }
    if (kind == TriggeredSpellTapped && api != QLatin1String("Bookkeeping")) {
        return {QStringLiteral("defined:%1.%2").arg(api, form)}; // only the memory link reads the tapped cards
    }
    if (kind == Convoked && api != QLatin1String("PutCounter") && api != QLatin1String("Connive")) {
        // only PutCounter and Connive (each convoking creature connives in turn) read the convoking creatures
        return {QStringLiteral("defined:%1.%2").arg(api, form)};
    }
    if (kind == DiscardedCards && api != QLatin1String("ChangeZone")) {
        return {QStringLiteral("defined:%1.%2").arg(api, form)}; // the discarded card is read by ChangeZone only
    }
    if (kind == ExiledWith && api != QLatin1String("ChangeZone") && api != QLatin1String("ChooseCard")) {
        // EXILED-WITH: ChangeZone moves the record's cards and ChooseCard offers them (DefinedCards$).
        return {QStringLiteral("defined:%1.%2").arg(api, form)};
    }
    // LKI-TRIGGERED: every Triggered* form reads the offer's record, which keeps the object (or its last-known
    // information), so no API's own live-object reader is required and there is no per-API allow list: the trigger
    // scope in script_support gates each form on the event that fills its record field, and a handler that can't act on
    // the object refuses at resolve.
    // TopOfLibrary is read by Play (the top card of the caster's library is cast) and Clone (the top card is copied);
    // BottomOfLibrary by ChangeZone (the bottom card of the caster's library moves).
    if (kind == Unsupported || kind == ValidCards || kind == AllCards || kind == PlayerPart ||
        (kind == TopOfLibrary && api != QLatin1String("Play") && api != QLatin1String("Clone")) ||
        (kind == BottomOfLibrary && api != QLatin1String("ChangeZone"))) {
        return {QStringLiteral("defined:%1.%2").arg(api, form)};
    }
    return {};
}

} // namespace rules
