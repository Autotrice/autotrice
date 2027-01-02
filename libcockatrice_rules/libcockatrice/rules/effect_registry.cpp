// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "effect_registry.h"

#include "chain_reads.h"
#include "check_context.h"
#include "count_expr.h"
#include "effects/change_speed_spec.h"
#include "effects/effect_spec_cache.h"
#include "effects/seek_make_card.h"
#include "script_support.h"
#include "static_condition.h"
#include "target_spec.h"

#include <QReadLocker>
#include <QRegularExpression>
#include <QSet>
#include <QWriteLocker>

namespace rules
{

ChangeSpeedSpec ChangeSpeedSpec::parse(const ScriptAbility &ability)
{
    ChangeSpeedSpec spec;
    spec.modeRaw = ability.param(QStringLiteral("Mode")).trimmed();
    if (spec.modeRaw == QLatin1String("Increase")) {
        spec.mode = Mode::Increase;
    } else if (spec.modeRaw == QLatin1String("Decrease")) {
        spec.mode = Mode::Decrease;
    }
    spec.defined = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    spec.definedPlayer = PlayerSpec::parse(spec.defined);
    return spec;
}

std::shared_ptr<const ChangeSpeedSpec> ChangeSpeedSpec::cached(const ScriptAbility &ability)
{
    return detail::cachedLinkSpec<ChangeSpeedSpec>(ability, ChangeSpeedSpec::parse);
}

namespace
{

// StoreSVar: the support side of the plan-time SVar write (resolve side: game/effects/dice_handler.cpp, which already
// carries ResultSVar$). Supported: `Type$ Number | Expression$ <integer>` and `Type$ CountSVar | Expression$
// <Name>/Plus.N|Minus.N|Times.N` (N an integer; <Name> an SVar, worked out when the link is planned). Also `Type$
// Count|Targeted` (an amount text) and `Type$ Calculate` (`A/Plus|Minus|Times.B`, A and B amounts). Everything else
// (Unless*, Condition*) is refused with its own reason.
/// Whether a link after @p store reads the SVar @p name (in any param, directly or through other SVars) without
/// carrying @p store's own `ConditionCheckSVar$` and compare.
bool readsUngated(const ScriptAbility &store, const QString &name, const QMap<QString, QString> &svars)
{
    static const QRegularExpression word(QStringLiteral("[A-Za-z_][A-Za-z0-9_]*"));
    const auto sameGate = [&store](const ScriptAbility &link) {
        for (const char *key : {"ConditionCheckSVar", "ConditionSVarCompare"}) {
            if (link.param(QLatin1String(key)).trimmed() != store.param(QLatin1String(key)).trimmed()) {
                return false;
            }
        }
        return true;
    };
    QSet<QString> chain;
    QString next = store.param(QStringLiteral("SubAbility")).trimmed();
    while (!next.isEmpty() && !chain.contains(next)) {
        chain.insert(next);
        const ScriptAbility link = ScriptAbility::parse(svars.value(next));
        next = link.param(QStringLiteral("SubAbility")).trimmed();
        if (sameGate(link)) {
            continue;
        }
        QStringList texts;
        for (const auto &pair : link.params) {
            // SubAbility$ is walked by this loop, and SVar$ names what a store writes.
            if (pair.first != QLatin1String("SubAbility") && pair.first != QLatin1String("SVar")) {
                texts.append(pair.second);
            }
        }
        QSet<QString> seen;
        while (!texts.isEmpty()) {
            auto words = word.globalMatch(texts.takeLast());
            while (words.hasNext()) {
                const QString found = words.next().captured();
                if (found == name) {
                    return true;
                }
                if (svars.contains(found) && !seen.contains(found)) {
                    seen.insert(found);
                    texts.append(svars.value(found));
                }
            }
        }
    }
    return false;
}

// ChangeSpeed (CR 702.179): `Mode$ Increase|Decrease` moves each named player's speed by one. The resolve side is
// game/effects/change_speed_handler.cpp. Defined$ is read like any player word by the shared resolver.
QStringList checkChangeSpeed(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Mode", "Defined"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    if (!ChangeSpeedSpec::cached(ability)->isValidMode()) {
        reasons.append(QStringLiteral("param:ChangeSpeed.Mode"));
    }
    return reasons;
}

QStringList checkStoreSvar(const ScriptAbility &ability, bool, const QMap<QString, QString> *svars)
{
    QStringList reasons;
    // A `Type$ Targeted` store reads the link's target (the resolve handler refuses one
    // that is not chosen), so ValidTgts$ and its count are the link's own and judged by the shared target reader.
    const QString type = ability.param(QStringLiteral("Type")).trimmed();
    // The arrow may instead be read only by the link's `UnlessPayer$ Targeted...` gate or by the sub-ability that
    // follows (Rhystic Lightning: `UnlessPayer$ TargetedOrController`, `DB$ DealDamage | Defined$ Targeted`).
    const bool targetedStore = ability.has(QStringLiteral("ValidTgts")) &&
                               (type == QLatin1String("Targeted") ||
                                ability.param(QStringLiteral("UnlessPayer")).contains(QLatin1String("Targeted")) ||
                                ability.has(QStringLiteral("SubAbility")));
    static const QSet<QString> allowed = {"SVar", "Type", "Expression", "SubAbility", "Cost", "ActivationZone"};
    for (const auto &pair : ability.params) {
        if (pair.first == QLatin1String("ConditionCheckSVar") || pair.first == QLatin1String("ConditionSVarCompare")) {
            continue; // judged below; the resolver's generic gate runs it when the link is planned
        }
        const bool targetKey = pair.first == QLatin1String("ValidTgts") || pair.first == QLatin1String("TgtPrompt") ||
                               pair.first == QLatin1String("TargetMin") || pair.first == QLatin1String("TargetMax");
        if (!allowed.contains(pair.first) && !isIgnoredParam(pair.first) && !(targetedStore && targetKey)) {
            reasons.append(QStringLiteral("param:StoreSVar.%1").arg(pair.first));
        }
    }
    if (targetedStore) {
        // The target is chosen with the same legality check as any other, which fills the combat
        // relations; a cost that sacrifices the source is still refused by the ValidTgts branch.
        for (const QString &part :
             TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")), false, true).unsupported) {
            reasons.append(QStringLiteral("valid:") + part);
        }
    }
    // ConditionCheckSVar$ / ConditionSVarCompare$: the store happens only when the amount tests true. The compare
    // needs the check, and a right-hand SVar must be an amount the server can work out.
    const auto conditionOk = [&](const QString &amountText) {
        bool isInt = false;
        amountText.toInt(&isInt);
        if (isInt) {
            return true;
        }
        if (amountText.isEmpty()) {
            return false;
        }
        if (!svars) {
            return true;
        }
        const CountExpr e = CountExpr::parseAmount(amountText, *svars);
        return e.isSupported() && !e.usesTarget();
    };
    if (ability.has(QStringLiteral("ConditionCheckSVar")) &&
        !conditionOk(ability.param(QStringLiteral("ConditionCheckSVar")).trimmed())) {
        reasons.append(QStringLiteral("param:StoreSVar.ConditionCheckSVar"));
    }
    if (ability.has(QStringLiteral("ConditionSVarCompare"))) {
        ConditionCompare cmp;
        bool cmpOk = ability.has(QStringLiteral("ConditionCheckSVar")) &&
                     ConditionCompare::parse(ability.param(QStringLiteral("ConditionSVarCompare")), cmp);
        if (cmpOk && !cmp.operandSVar.isEmpty()) {
            cmpOk = conditionOk(cmp.operandSVar);
        }
        if (!cmpOk) {
            reasons.append(QStringLiteral("param:StoreSVar.ConditionSVarCompare"));
        }
    }
    const QString name = ability.param(QStringLiteral("SVar")).trimmed();
    const QString expr = ability.param(QStringLiteral("Expression")).trimmed();
    // CR 603.4: the resolver, as Forge, skips only the gated link when the gate fails. A later link that reads the
    // noted number and is not gated the same way would still run with nothing noted, so it is left to the players.
    if (svars && ability.has(QStringLiteral("ConditionCheckSVar")) && readsUngated(ability, name, *svars)) {
        reasons.append(QStringLiteral("param:StoreSVar.ConditionCheckSVar.reader"));
    }
    static const QRegularExpression nameRe(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
    static const QRegularExpression opRe(QStringLiteral("^([A-Za-z_][A-Za-z0-9_]*)/(Plus|Minus|Times)\\.(\\d+)$"));
    bool ok = false;
    if (!nameRe.match(name).hasMatch()) {
        reasons.append(QStringLiteral("param:StoreSVar.SVar"));
    }
    if (type == QLatin1String("Number")) {
        expr.toInt(&ok);
    } else if (type == QLatin1String("CountSVar")) {
        const QRegularExpressionMatch m = opRe.match(expr);
        if (m.hasMatch()) {
            m.captured(3).toInt(&ok);
            if (ok && svars) {
                const CountExpr base = CountExpr::parseAmount(m.captured(1), *svars);
                ok = base.isSupported() && !base.usesTarget();
            }
        }
    }
    // An amount text: integer, SVar name, or `Count$...` / `Targeted$...`; with the face's SVars it must parse.
    const auto amountOk = [svars](const QString &text, bool allowTarget) {
        bool isInt = false;
        text.toInt(&isInt);
        if (isInt) {
            return true;
        }
        if (text.isEmpty()) {
            return false;
        }
        if (!svars) {
            return true;
        }
        const CountExpr e = CountExpr::parseAmount(text, *svars);
        return e.isSupported() && (allowTarget || !e.usesTarget());
    };
    if (type == QLatin1String("Count") || type == QLatin1String("Targeted") || type == QLatin1String("Triggered")) {
        // Forge writes a bare property (`CardToughness`, `CardCounters.LOYALTY`) for Targeted and Triggered; the
        // reader needs the list head in front, the way Count gets `Count$`.
        QString text = expr;
        if (type != QLatin1String("Count") && !text.isEmpty() && !text.contains(QLatin1Char('$')) &&
            (text.startsWith(QLatin1String("Card")) || text.startsWith(QLatin1String("Greatest")))) {
            text =
                (type == QLatin1String("Targeted") ? QStringLiteral("Targeted$") : QStringLiteral("TriggeredCard$")) +
                text;
        }
        ok = amountOk(text, type != QLatin1String("Count"));
    } else if (type == QLatin1String("Calculate")) {
        static const QRegularExpression calcRe(QStringLiteral("^([^/]+)/(Plus|Minus|Times)\\.([^/]+)$"));
        const QRegularExpressionMatch m = calcRe.match(expr);
        ok = m.hasMatch() && amountOk(m.captured(1), false) && amountOk(m.captured(3), false);
    }
    if (!ok) {
        reasons.append(QStringLiteral("expr:StoreSVar.%1").arg(type.isEmpty() ? QStringLiteral("Type") : type));
    }
    return reasons;
}

} // namespace

namespace
{
/// The store's Expression shape depends on Type$, so its reason names the type (`expr:StoreSVar.Calculate`) instead
/// of a parameter: settles the shapes the resolve handler (game/effects/dice_handler.cpp) works out.
void storeSvarInContext(const CheckContext &context, CheckResult &out)
{
    const ScriptAbility &ability = context.ability;
    const QMap<QString, QString> *svars = context.svars;
    if (!svars) {
        return;
    }
    const QString type = ability.param(QStringLiteral("Type")).trimmed();
    const QString stored = ability.param(QStringLiteral("Expression")).trimmed();
    const auto amount = [&](const QString &text) {
        if (text.isEmpty()) {
            return false;
        }
        const CountExpr e = CountExpr::parseAmount(text, *svars);
        return e.isSupported() && (!e.usesTarget() || context.hasTarget || ability.has(QStringLiteral("ValidTgts")));
    };
    static const QRegularExpression countSvarOp(QStringLiteral("^([A-Za-z_][A-Za-z0-9_]*)/(Plus|Minus|Times)\\.(.+)$"));
    static const QRegularExpression calculateOp(QStringLiteral("^([^/]+)/(Plus|Minus|Times)\\.([^/]+)$"));
    bool readable = false;
    if (type == QLatin1String("CountSVar")) {
        const QRegularExpressionMatch op = countSvarOp.match(stored);
        readable = op.hasMatch() ? amount(op.captured(1)) && amount(op.captured(3)) : amount(stored);
    } else if (type == QLatin1String("Calculate")) {
        const QRegularExpressionMatch op = calculateOp.match(stored);
        readable = op.hasMatch() ? amount(op.captured(1)) && amount(op.captured(3)) : amount(stored);
    } else if (type == QLatin1String("Count")) {
        // Forge's Type$ Count writes `Count$` in front of the expression (`Delirium.1.0`).
        readable = amount(stored) || amount(QStringLiteral("Count$") + stored);
    }
    if (readable) {
        out.settle(RefusalReason::expr(ability.api, type.isEmpty() ? QStringLiteral("Type") : type));
    }
}
} // namespace

void registerStoreSvarChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = inContext(listCheck(checkStoreSvar), storeSvarInContext);
    check.changesBoard = false;
    registry.add(QStringLiteral("StoreSVar"), check);
}

// Declared here, not in effect_registry.h, which an open PR owns (move them next to their siblings later).
void registerDebuffChecks(EffectRegistry &registry);
void registerFlashbackGrantChecks(EffectRegistry &registry);
void registerFogChecks(EffectRegistry &registry);
void registerGoadChecks(EffectRegistry &registry);
void registerSoulbondChecks(EffectRegistry &registry);
void registerCharmMemoryChecks(EffectRegistry &registry);
void registerAlterAttributeChecks(EffectRegistry &registry);
void registerMustBlockChecks(EffectRegistry &registry);
void registerLearnChecks(EffectRegistry &registry);
void registerConniveChecks(EffectRegistry &registry);
void registerDetainChecks(EffectRegistry &registry);
void registerEndureChecks(EffectRegistry &registry);
void registerProtectionAllChecks(EffectRegistry &registry);
void registerEachDamageChecks(EffectRegistry &registry);
void registerRemoveFromCombatChecks(EffectRegistry &registry);
void registerRepeatChecks(EffectRegistry &registry);
void registerAddPhaseChecks(EffectRegistry &registry);
void registerStoreSvarChecks(EffectRegistry &registry);
void registerBuiltinSimpleChecks(EffectRegistry &registry);
void registerPutStickerChecks(EffectRegistry &registry); // STICKERSHEET
void registerCombatBlockChecks(EffectRegistry &registry);

EffectRegistry::EffectRegistry()
{
    // One line per built-in family; each family's checks live in its own file under effects/.
    registeringBuiltIns = true;
    registerBuiltinSimpleChecks(*this);
    registerTapUntapChecks(*this);
    registerTapUntapAllChecks(*this);
    registerPhasesChecks(*this);
    registerManaChecks(*this);
    registerProliferateChecks(*this);
    registerDiceChecks(*this);
    registerAmassChecks(*this);
    registerAssimilateChecks(*this);
    registerManifestChecks(*this);
    registerTimeTravelChecks(*this);
    registerProtectionChecks(*this);
    registerZoneAllChecks(*this);
    registerBalanceChecks(*this);
    registerAttachChecks(*this);
    registerExploreChecks(*this);
    registerChooseChecks(*this);
    registerLibraryLookChecks(*this);
    registerDigUntilChecks(*this);
    registerDiscoverChecks(*this);
    registerSeekChecks(*this);
    registerMakeCardChecks(*this);
    registerCascadeChecks(*this);
    registerRippleChecks(*this);
    registerSetStateChecks(*this);
    registerZoneChecks(*this);
    registerAirbendChecks(*this);
    registerFixedTokensChecks(*this);
    registerGainControlChecks(*this);
    registerFightChecks(*this);
    registerTargetOnlyChecks(*this);
    registerEffectStaticChecks(*this);
    registerFlashbackGrantChecks(*this);
    registerDelayedTriggerChecks(*this);
    registerRegenerateChecks(*this);
    registerPreventDamageChecks(*this);
    registerAnimateChecks(*this);
    registerCounterPickChecks(*this);
    registerCounterDefinedChecks(*this);
    registerMultiplyCounterChecks(*this);
    registerCopyPermanentChecks(*this);
    registerCopySpellChecks(*this);
    registerChangeTargetsChecks(*this);
    registerChangeTextChecks(*this);
    registerExchangeTextBoxChecks(*this);
    registerImmediateTriggerChecks(*this);
    registerAttackExertChecks(*this);
    registerAttackEnlistChecks(*this);
    registerPlayChecks(*this);
    registerRepeatEachChecks(*this);
    registerRepeatChecks(*this);
    registerBranchChecks(*this);
    registerShuffleChecks(*this);
    registerDiscardUnlessChecks(*this);
    registerPeekAndRevealChecks(*this);
    registerRearrangeTopChecks(*this);
    registerLifeEndChecks(*this);
    registerVentureChecks(*this);
    registerDebuffChecks(*this);
    registerFogChecks(*this);
    registerGoadChecks(*this);
    registerSoulbondChecks(*this);
    registerCharmMemoryChecks(*this);
    registerExtraTurnChecks(*this);
    registerAlterAttributeChecks(*this);
    registerMustBlockChecks(*this);
    registerConniveChecks(*this);
    registerDetainChecks(*this);
    registerEndureChecks(*this);
    registerProtectionAllChecks(*this);
    registerLearnChecks(*this);
    registerEachDamageChecks(*this);
    registerRemoveFromCombatChecks(*this);
    registerAddPhaseChecks(*this);
    registerStoreSvarChecks(*this);
    registerPutStickerChecks(*this); // STICKERSHEET
    {
        EffectCheck speed;
        speed.check = listCheck(checkChangeSpeed);
        add(QStringLiteral("ChangeSpeed"), speed);
    }
    registerDayTimeChecks(*this);
    registerVoteDoneChecks(*this);
    registerRestartGameChecks(*this);
    registerCombatBlockChecks(*this);
    registeringBuiltIns = false;
}

EffectRegistry &EffectRegistry::instance()
{
    static EffectRegistry registry;
    return registry;
}

void EffectRegistry::addOwner(const QString &api, EffectCheck check)
{
    if (entry(api)) {
        qFatal("EffectRegistry: a second entry for %s", qUtf8Printable(api));
    }
    const bool registering = std::exchange(registeringBuiltIns, false);
    add(api, std::move(check));
    registeringBuiltIns = registering;
}

void EffectRegistry::add(const QString &api, EffectCheck check)
{
    if (registeringBuiltIns) {
        addOwner(api, std::move(check));
        return;
    }
    auto entry = std::make_shared<const EffectCheck>(std::move(check));
    QWriteLocker locker(&lock);
    if (const auto it = checks.find(api); it != checks.end()) {
        retired.append(std::move(it.value()));
        it.value() = std::move(entry);
    } else {
        checks.insert(api, std::move(entry));
    }
    generationCount.fetch_add(1, std::memory_order_release);
}

void EffectRegistry::remove(const QString &api)
{
    QWriteLocker locker(&lock);
    if (const auto it = checks.find(api); it != checks.end()) {
        retired.append(std::move(it.value()));
        checks.erase(it);
    }
    generationCount.fetch_add(1, std::memory_order_release);
}

const EffectCheck *EffectRegistry::find(const QString &api) const
{
    QReadLocker locker(&lock);
    const auto it = checks.constFind(api);
    return it == checks.constEnd() || !it.value()->check ? nullptr : it.value().get();
}

const EffectCheck *EffectRegistry::entry(const QString &api) const
{
    QReadLocker locker(&lock);
    const auto it = checks.constFind(api);
    return it == checks.constEnd() ? nullptr : it.value().get();
}

QStringList EffectRegistry::apis() const
{
    QReadLocker locker(&lock);
    QStringList families;
    for (auto it = checks.constBegin(); it != checks.constEnd(); ++it) {
        if (it.value()->check) {
            families.append(it.key());
        }
    }
    return families;
}

QStringList EffectRegistry::allApis() const
{
    QReadLocker locker(&lock);
    return checks.keys();
}

} // namespace rules
