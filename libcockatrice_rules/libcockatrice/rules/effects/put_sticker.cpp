// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// PutSticker (STICKERSHEET p2): the support side. The resolve side is game/effects/put_sticker_handler.cpp in the
// network library.
//
// Supported: `DB$ PutSticker | Defined$ Self` (the sticker goes on the source permanent), with `Kind$
// Name|Art|Ability|PT` (only stickers of that kind are offered) and `Optional$ True`. A `Choices$` form (the player
// picks the permanent) is refused with its own reason.

#include "../check_context.h"
#include "../effect_registry.h"
#include "../refusal_reason.h"
#include "../script_support.h"
#include "effect_spec_cache.h"
#include "put_sticker_spec.h"

namespace rules
{

QLatin1String PutStickerSpec::kindName(Kind value)
{
    switch (value) {
        case Kind::Name:
            return QLatin1String("Name");
        case Kind::Art:
            return QLatin1String("Art");
        case Kind::Ability:
            return QLatin1String("Ability");
        case Kind::PT:
            return QLatin1String("PT");
        case Kind::Any:
        case Kind::Invalid:
            break;
    }
    return QLatin1String("");
}

PutStickerSpec PutStickerSpec::parse(const ScriptAbility &ability)
{
    PutStickerSpec spec;
    spec.definedIsSelf = ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Self");
    if (ability.has(QStringLiteral("Kind"))) {
        const QString raw = ability.param(QStringLiteral("Kind")).trimmed();
        if (raw == QLatin1String("Name")) {
            spec.kind = Kind::Name;
        } else if (raw == QLatin1String("Art")) {
            spec.kind = Kind::Art;
        } else if (raw == QLatin1String("Ability")) {
            spec.kind = Kind::Ability;
        } else if (raw == QLatin1String("PT")) {
            spec.kind = Kind::PT;
        } else {
            spec.kind = Kind::Invalid;
        }
    }
    spec.optional = ability.flagState(QStringLiteral("Optional"));
    return spec;
}

std::shared_ptr<const PutStickerSpec> PutStickerSpec::cached(const ScriptAbility &link)
{
    return detail::cachedLinkSpec<PutStickerSpec>(link, &PutStickerSpec::parse);
}

namespace
{

QStringList checkPutSticker(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Defined", "Kind", "Optional"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    // checkLinkParams reads Defined$ as a player word; here it names the permanent, and only Self is resolved.
    settle(reasons, RefusalReason::defined(QStringLiteral("PutSticker"), QStringLiteral("Self")));
    const std::shared_ptr<const PutStickerSpec> spec = PutStickerSpec::cached(ability);
    if (!spec->definedIsSelf) {
        reasons.append(QStringLiteral("param:PutSticker.Defined"));
    }
    if (spec->kind == PutStickerSpec::Kind::Invalid) {
        reasons.append(QStringLiteral("param:PutSticker.Kind"));
    }
    if (spec->optional == ScriptAbility::FlagState::Other) {
        reasons.append(QStringLiteral("param:PutSticker.Optional"));
    }
    return reasons;
}

} // namespace

void registerPutStickerChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkPutSticker);
    check.changesBoard = false;
    registry.add(QStringLiteral("PutSticker"), check);
}

} // namespace rules
