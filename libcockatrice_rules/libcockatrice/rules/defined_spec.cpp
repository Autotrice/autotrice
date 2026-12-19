#include "defined_spec.h"

#include <algorithm>

namespace rules
{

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
            if (!part.isSupported() || part.kind == Combined || part.kind == ValidGraveyard) {
                return spec;
            }
            parts.append(part);
        }
        spec.kind = Combined;
        spec.parts = parts;
        return spec;
    }
    if (v == QLatin1String("Self") || v == QLatin1String("EffectSource")) {
        spec.kind = Self;
        spec.effectSource = v == QLatin1String("EffectSource");
    } else if (v == QLatin1String("Targeted") || v == QLatin1String("ThisTargetedCard")) {
        spec.kind = Targeted;
    } else if (v == QLatin1String("ParentTarget")) {
        spec.kind = Targeted;
        spec.parent = true;
    } else if (v == QLatin1String("Enchanted")) {
        spec.kind = Enchanted;
    } else if (v == QLatin1String("Equipped")) {
        spec.kind = Equipped;
    } else if (v == QLatin1String("Remembered") || v == QLatin1String("RememberedCard")) {
        spec.kind = Remembered;
    } else if (v.startsWith(QLatin1String("Remembered."))) {
        // A filtered remembering (`Remembered.Creature`): every remembered card matching the selector.
        const QString rest = v.mid(11).trimmed();
        spec.kind = Remembered;
        if (!rest.isEmpty()) {
            spec.selector = ValidSelector::parse(rest);
            spec.selectorErrors = spec.selector.unsupported;
        }
    } else if (v == QLatin1String("TriggeredCard") || v == QLatin1String("TriggeredCardLKICopy")) {
        spec.kind = Triggered;
    } else if (v == QLatin1String("TriggeredCards")) {
        spec.kind = TriggeredCards;
    } else if (v == QLatin1String("TriggeredNewCard") || v == QLatin1String("TriggeredNewCardLKICopy")) {
        spec.kind = TriggeredNew;
    } else if (v == QLatin1String("TriggeredAttacker") || v == QLatin1String("TriggeredAttackerLKICopy")) {
        spec.kind = TriggeredAttacker;
    } else if (v == QLatin1String("TriggeredBlocker") || v == QLatin1String("TriggeredBlockerLKICopy")) {
        spec.kind = TriggeredBlocker;
    } else if (v == QLatin1String("TriggeredTarget") || v == QLatin1String("TriggeredTargetLKICopy")) {
        spec.kind = TriggeredTarget;
    } else if (v == QLatin1String("TriggeredSource") || v == QLatin1String("TriggeredSourceLKICopy")) {
        spec.kind = TriggeredSource;
    } else if (v == QLatin1String("ChosenCard")) {
        spec.kind = ChosenCard;
    } else if (v == QLatin1String("ExiledWith")) {
        spec.kind = ExiledWith;
    } else if (v == QLatin1String("TopOfLibrary")) {
        spec.kind = TopOfLibrary;
    } else if (v == QLatin1String("Imprinted")) {
        spec.kind = Imprinted;
    } else if (v == QLatin1String("DiscardedCards")) {
        spec.kind = DiscardedCards;
    } else if (v == QLatin1String("OriginalHost")) {
        spec.kind = OriginalHost;
    } else if (v == QLatin1String("Sacrificed")) {
        spec.kind = Sacrificed;
    } else if (v.startsWith(QLatin1String("Valid "))) {
        const QString rest = v.mid(6).trimmed();
        // Combined forms (`A & B`) and zone-scoped forms are not read.
        if (!rest.isEmpty() && !rest.contains(QLatin1Char('&'))) {
            spec.kind = ValidCards;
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

QStringList DefinedSpec::reasons(const QString &api, bool allowValid) const
{
    if (hasPlayerPart() && api != QLatin1String("Pump")) {
        return {QStringLiteral("defined:%1.%2").arg(api, form)}; // only Pump reads the player parts
    }
    if (kind == ValidCards && allowValid) {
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
    if (kind == ValidGraveyard) {
        QStringList out;
        if (api != QLatin1String("ChangeZone")) {
            return {QStringLiteral("defined:%1.%2").arg(api, form)};
        }
        for (const QString &part : selectorErrors) {
            out.append(QStringLiteral("valid:") + part);
        }
        return out;
    }
    if (kind == DiscardedCards && api != QLatin1String("ChangeZone")) {
        return {QStringLiteral("defined:%1.%2").arg(api, form)}; // the discarded card is read by ChangeZone only
    }
    if (kind == Combined && !allowValid) {
        for (const DefinedSpec &part : parts) {
            if (part.kind == ValidCards) {
                return {QStringLiteral("defined:%1.%2").arg(api, form)};
            }
        }
    }
    const bool exiledWithPart =
        std::any_of(parts.cbegin(), parts.cend(), [](const DefinedSpec &part) { return part.kind == ExiledWith; });
    if (exiledWithPart || (kind == ExiledWith && api != QLatin1String("ChangeZone"))) {
        return {QStringLiteral("defined:%1.%2").arg(api, form)}; // EXILED-WITH: only ChangeZone reads the record
    }
    // The blocker is read only by Destroy, Pump, PutCounter, Phases, DealDamage and Sacrifice (the server's resolvers
    // for those name it).
    if (usesTriggeredBlocker() && api != QLatin1String("Destroy") && api != QLatin1String("Pump") &&
        api != QLatin1String("PutCounter") && api != QLatin1String("Phases") && api != QLatin1String("DealDamage") &&
        api != QLatin1String("Sacrifice")) {
        return {QStringLiteral("defined:%1.%2").arg(api, form)};
    }
    // TriggeredSource is accepted only by script_support's scoped PutCounter branch, never here.
    // TopOfLibrary is read by Play (the top card of the caster's library is cast).
    if (kind == Unsupported || kind == ValidCards || kind == PlayerPart || kind == TriggeredSource ||
        (kind == TopOfLibrary && api != QLatin1String("Play"))) {
        return {QStringLiteral("defined:%1.%2").arg(api, form)};
    }
    return {};
}

} // namespace rules
