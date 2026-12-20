#include "token_effect.h"

#include "count_expr.h"
#include "defined_spec.h"
#include "repeat_each.h"
#include "script_support.h"
#include "static_condition.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

namespace rules
{

namespace
{
/// Same limit as the client's text fields (MAX_TEXT_LENGTH in libcockatrice_utility).
constexpr int kMaxAnnotation = 0xfff;

/// `DB$ DestroyAll | ValidCards$ Creature.!IsRemembered`: "destroy all other creatures"; `DB$ PutCounterAll |
/// ValidCards$ Wizard.!IsRemembered+token`: "each other Wizard token". The new tokens don't exist while the chain is
/// planned, so the sweep never includes them.
bool sparesTokens(const ScriptAbility &link)
{
    if ((link.api != QLatin1String("DestroyAll") && link.api != QLatin1String("PutCounterAll")) ||
        link.has(QStringLiteral("ValidTgts"))) {
        return false;
    }
    for (const auto &[key, value] : link.params) {
        if (key == QLatin1String("ValidCards")) {
            for (const QString &part : value.split(QLatin1Char(','))) {
                if (!part.contains(QLatin1String("!IsRemembered")) ||
                    QString(part).remove(QLatin1String("!IsRemembered")).contains(QLatin1String("Remembered"))) {
                    return false;
                }
            }
        } else if (!isIgnoredParam(key) && value.contains(QLatin1String("Remembered"))) {
            return false;
        }
    }
    return true;
}

/// `DB$ Pump | Defined$ Remembered` or `DB$ PumpAll | ValidCards$ Creature.IsRemembered`: the new tokens gain power,
/// toughness or keywords. Params that need the token at planning time (AtEOT, KWChoice, Double) stay manual.
bool pumpsTokens(const ScriptAbility &link)
{
    const bool pump = link.api == QLatin1String("Pump") &&
                      link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered");
    const QString valid = link.param(QStringLiteral("ValidCards")).trimmed();
    const bool pumpAll = link.api == QLatin1String("PumpAll") && (valid == QLatin1String("Creature.IsRemembered") ||
                                                                  valid == QLatin1String("Card.IsRemembered"));
    if (!pump && !pumpAll) {
        return false;
    }
    static const QSet<QString> allowed = {"Defined",
                                          "ValidCards",
                                          "NumAtt",
                                          "NumDef",
                                          "KW",
                                          "Duration",
                                          "Condition",
                                          "ConditionCheckSVar",
                                          "ConditionSVarCompare",
                                          "SubAbility"};
    for (const auto &[key, value] : link.params) {
        if (isIgnoredParam(key)) {
            continue;
        }
        if (!allowed.contains(key) || value.trimmed() == QLatin1String("Double")) {
            return false;
        }
    }
    return true;
}

/// True when @p link names the tokens an earlier Token link of this chain made, as `Remembered` or `Imprinted`.
bool readsTokenMemory(const ScriptAbility &link)
{
    for (const auto &[key, value] : link.params) {
        if (!isIgnoredParam(key) &&
            (value.contains(QLatin1String("Remembered")) || value.contains(QLatin1String("Imprinted")))) {
            return true;
        }
    }
    return false;
}

/// Link APIs the resolve can plan against the real tokens: it pauses after the Token link, runs it, and plans these
/// on the battlefield the tokens are on. Each reads `Defined$ Remembered` / `Imprinted` through the shared Defined
/// resolver (or repeats over them), so with the tokens there it runs like any other link. Anything else stays manual.
bool readsTokensAfterPause(const ScriptAbility &link)
{
    static const QSet<QString> apis = {
        "Animate",     "Attach",     "ChangeZone", "ChangeZoneAll", "ChooseCard", "CopyPermanent", "DelayedTrigger",
        "Destroy",     "DestroyAll", "Dig",        "Discard",       "Effect",     "Exile",         "Fight",
        "GainControl", "Mill",       "Pump",       "PumpAll",       "PutCounter", "PutCounterAll", "RepeatEach",
        "Sacrifice",   "Suspect",    "Tap",        "TapAll",        "Untap",      "UntapAll",      "Zone"};
    return apis.contains(link.api);
}

/// `CheckSVar$` / `IsPresent$` / `PlayerTurn$` and their companions: the generic link gate. Only an activated
/// ability's gate is measured and enforced by the server (the activation check reads StaticCondition), so only
/// there is it accepted; a spell or sub-ability gate stays manual.
bool tokenGateSupported(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    if (ability.kind != QLatin1String("AB")) {
        return false;
    }
    if (!svars && (ability.has(QStringLiteral("CheckSVar")) || ability.has(QStringLiteral("SVarCompare")) ||
                   ability.has(QStringLiteral("Condition")))) {
        return false; // an SVar can't be measured without the face's SVars
    }
    const StaticCondition gate = StaticCondition::parseParams(ability);
    return gate.conditional && gate.isSupported() && (!svars || gate.unmeasurable(*svars).isEmpty());
}
} // namespace

TokenEffect TokenEffect::parse(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    static const QRegularExpression nameRegex{QStringLiteral("^[A-Za-z0-9_]+$")};
    TokenEffect effect;
    bool sawScript = false;
    bool sawValidTgts = false;
    QSet<QString> seen;
    auto refuse = [&](const QString &reason) {
        // REBLAME: name the API in each tag (`token-param:Token.<key>`) so the coverage dump can blame it.
        const QString named = attributedParamReason(ability.api, reason);
        if (!seen.contains(named)) {
            seen.insert(named);
            effect.unsupported.append(named);
        }
    };

    for (const auto &[key, rawValue] : ability.params) {
        const QString value = rawValue.trimmed();
        if (isIgnoredParam(key) || key == QLatin1String("Cost") || key == QLatin1String("SubAbility") ||
            key == QLatin1String("ConditionCheckSVar") || key == QLatin1String("ConditionSVarCompare")) {
            continue; // the resolve loop checks the condition before the link runs, as for every other API
        }
        if (key == QLatin1String("LockTokenScript")) {
            // Forge's flag that stops a replacement effect swapping the created token for a different one. This
            // server applies no token-substitution replacement (the amount replacements change the count, never
            // the script), so there is nothing to skip: accepted as a no-op. Revisit if a substitution is added.
            if (value != QLatin1String("True") && value != QLatin1String("False")) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("TokenScript")) {
            sawScript = true;
            for (const QString &part : value.split(QLatin1Char(','))) {
                const QString name = part.trimmed();
                if (!nameRegex.match(name).hasMatch()) {
                    refuse(QStringLiteral("token-script:") + value);
                } else {
                    effect.scripts.append(name);
                }
            }
        } else if (key == QLatin1String("TokenAmount")) {
            bool ok = false;
            const int amount = value.toInt(&ok);
            const CountExpr expr = ok || !svars ? CountExpr() : CountExpr::parseAmount(value, *svars);
            if (!ok && expr.isSupported()) {
                effect.amountExpr = value; // a count of the target also needs an earlier target (checkParams)
            } else if (!ok || amount < 1) {
                refuse(QStringLiteral("expr:Token.TokenAmount"));
            } else {
                effect.amount = amount;
            }
        } else if (key == QLatin1String("TokenPower") || key == QLatin1String("TokenToughness")) {
            // EXPR-COUNT-2: an X/X token (Forge sets the made token's base power and toughness). The amount is worked
            // out once for every token made (CR 111.4: as the token is created). A count of the target reads the target
            // an earlier link took (checkParams decides whether one exists).
            bool ok = false;
            const int fixed = value.toInt(&ok);
            const CountExpr expr = ok || !svars ? CountExpr() : CountExpr::parseAmount(value, *svars);
            if ((ok && fixed >= 0) || (!ok && expr.isSupported())) {
                (key == QLatin1String("TokenPower") ? effect.powerExpr : effect.toughnessExpr) = value;
            } else {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("TokenOwner")) {
            // `Targeted` and `TargetedPlayer` both parse to Kind::TargetedPlayer now (PlayerSpec::parse);
            // the ValidTgts gate above still decides whether this link's own target is actually available.
            // `ParentTarget`: the player the lone targeting link before this one took (checkChain judges the chain).
            PlayerSpec parsed =
                PlayerSpec::parse(value == QLatin1String("ParentTarget") ? QStringLiteral("Targeted") : value);
            parsed.form = value;
            if (parsed.kind == PlayerSpec::Kind::Unsupported) {
                refuse(QStringLiteral("token-owner:") + value);
            } else {
                effect.owner = parsed;
            }
        } else if (key == QLatin1String("PumpKeywords")) {
            QStringList unknown;
            effect.pumpKeywords = rules::pumpKeywords(value, &unknown);
            const bool hidden = value.contains(QLatin1String("HIDDEN"));
            if (!unknown.isEmpty() || hidden || effect.pumpKeywords.isEmpty()) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("PumpDuration")) {
            if (value == QLatin1String("EOT") || value == QLatin1String("EndOfTurn")) {
                effect.pumpUntilEndOfTurn = true;
            } else if (value != QLatin1String("Permanent")) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("TokenTapped")) {
            if (value == QLatin1String("True")) {
                effect.tapped = true;
            } else if (value != QLatin1String("False")) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("AtEOT")) {
            if (value == QLatin1String("Exile")) {
                effect.atEot = TokenEffect::EndStep::Exile;
            } else if (value == QLatin1String("Sacrifice")) {
                effect.atEot = TokenEffect::EndStep::Sacrifice;
            } else if (value == QLatin1String("Destroy")) {
                effect.atEot = TokenEffect::EndStep::Destroy;
            } else if (value == QLatin1String("ExileCombat")) {
                effect.atEot = TokenEffect::EndStep::ExileCombat;
            } else if (value == QLatin1String("SacrificeCombat")) {
                effect.atEot = TokenEffect::EndStep::SacrificeCombat;
            } else if (value == QLatin1String("YourSacrifice")) {
                effect.atEot = TokenEffect::EndStep::YourSacrifice;
            } else if (value == QLatin1String("YourExile")) {
                effect.atEot = TokenEffect::EndStep::YourExile;
            } else if (value == QLatin1String("YourSacrificeUpkeep")) {
                effect.atEot = TokenEffect::EndStep::YourSacrificeUpkeep;
            } else {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("ActivationZone")) {
            // TOKEN-TAIL: where the ability may be activated from; the server's activation check reads it
            // (activationZoneAllows). Only the zones that check knows are accepted.
            for (const QString &part : value.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                const QString zone = part.trimmed();
                if (zone != QLatin1String("Battlefield") && zone != QLatin1String("Hand") &&
                    zone != QLatin1String("Graveyard") && zone != QLatin1String("Exile")) {
                    refuse(QStringLiteral("token-param:") + key);
                }
            }
        } else if (key == QLatin1String("RememberTokens") || key == QLatin1String("RememberOriginalTokens")) {
            if (value == QLatin1String("True")) {
                // RememberOriginalTokens$ remembers the tokens before a replacement swaps them. This server applies
                // no token-substitution replacement (the amount replacements change the count, never the script),
                // so the original tokens are exactly the tokens made and the two are the same here.
                effect.rememberTokens = true;
                // Walk the chain: only the links below (and the Cleanup that clears them) may read the tokens.
                QString next = ability.param(QStringLiteral("SubAbility")).trimmed();
                QSet<QString> visited;
                while (!next.isEmpty() && !visited.contains(next)) {
                    visited.insert(next);
                    const QString text = svars ? svars->value(next) : QString();
                    if (text.isEmpty()) {
                        refuse(QStringLiteral("token-param:") + key); // a chain the parser can't read
                        break;
                    }
                    const ScriptAbility link = ScriptAbility::parse(text);
                    const bool reads = readsTokenMemory(link);
                    const bool counterOnTokens =
                        link.api == QLatin1String("PutCounter") &&
                        link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered") &&
                        !link.has(QStringLiteral("ValidTgts"));
                    const bool cleanup =
                        link.api == QLatin1String("Cleanup") &&
                        link.param(QStringLiteral("ClearRemembered")).trimmed() == QLatin1String("True");
                    // TOKEN-TAIL: `DB$ Attach | Defined$ Remembered` (the equipment or Aura goes onto the new token) or
                    // `Object$ Remembered | Defined$ Self` (the new token goes onto this permanent). `Optional$` and a
                    // condition on another object are the resolver's own; a card pick or a condition on the
                    // not-yet-made token stays manual.
                    bool attachesToken = false;
                    if (link.api == QLatin1String("Attach") && !link.has(QStringLiteral("ValidTgts")) &&
                        !link.has(QStringLiteral("Choices")) && !link.has(QStringLiteral("Move")) &&
                        !link.param(QStringLiteral("ConditionDefined")).contains(QLatin1String("Remembered")) &&
                        (!link.has(QStringLiteral("ConditionPresent")) ||
                         link.has(QStringLiteral("ConditionDefined")))) {
                        const QString defined = link.param(QStringLiteral("Defined")).trimmed();
                        const QString object = link.param(QStringLiteral("Object"), QStringLiteral("Self")).trimmed();
                        attachesToken =
                            (defined == QLatin1String("Remembered") && object != QLatin1String("Remembered")) ||
                            (object == QLatin1String("Remembered") && defined != QLatin1String("Remembered"));
                        if (attachesToken) {
                            effect.attachesRemembered = true;
                        }
                    }
                    if (reads && !counterOnTokens && !cleanup && !attachesToken && !sparesTokens(link) &&
                        !pumpsTokens(link) && !readsTokensAfterPause(link)) {
                        refuse(QStringLiteral("token-param:") + key);
                        break;
                    }
                    next = link.param(QStringLiteral("SubAbility")).trimmed();
                }
            } else if (value != QLatin1String("False")) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("ImprintTokens")) {
            // IMPRINT-TOKENS: the new tokens are imprinted on the source permanent, where a later link reads them as
            // `Defined$ Imprinted` (the resolve pauses and plans that link on the real tokens).
            if (value == QLatin1String("True")) {
                effect.imprintTokens = true;
            } else if (value != QLatin1String("False")) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("AttachedTo")) {
            // TOKEN-ATTACHED: an Aura or Equipment token enters already attached to the one permanent this names. The
            // host is resolved through the shared Defined resolver when the token is made, so any form it reads (and
            // that names cards, not only players) is accepted; a form with several hosts is refused at resolve.
            const QString form = value == QLatin1String("ThisTargetedCard") ? QStringLiteral("Targeted") : value;
            const DefinedSpec spec = DefinedSpec::parse(form);
            using Kind = DefinedSpec::Kind;
            const bool namesOne = spec.kind == Kind::Self || spec.kind == Kind::Targeted ||
                                  spec.kind == Kind::Triggered || spec.kind == Kind::ChosenCard ||
                                  spec.kind == Kind::Remembered || spec.kind == Kind::TriggeredNew ||
                                  spec.kind == Kind::Imprinted;
            const bool unionOfCards = spec.kind == Kind::Combined && !spec.hasPlayerPart();
            const bool validCards = spec.kind == Kind::ValidCards && spec.selectorErrors.isEmpty();
            if (spec.isSupported() && (namesOne || unionOfCards || validCards)) {
                effect.attachedTo = form;
            } else {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("ValidTgts")) {
            sawValidTgts = true; // judged below: only AttachedTo$ Targeted reads the target
        } else if (key == QLatin1String("TargetUnique")) {
            // "Each mode must target a different player": the resolver leaves out what an earlier link already
            // targets (wantsUniqueTargets), as for every other targeting link.
            if (value != QLatin1String("True") || !ability.has(QStringLiteral("ValidTgts"))) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("TargetMin") || key == QLatin1String("TargetMax")) {
            if (key == QLatin1String("TargetMax") ? value != QLatin1String("1")
                                                  : (value != QLatin1String("0") && value != QLatin1String("1"))) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("TokenAttacking")) {
            QString mode = value;
            if (const qsizetype amp = mode.indexOf(QLatin1String(" & Valid Planeswalker")); amp >= 0) {
                effect.attackPlaneswalkers = true;
                mode = mode.left(amp).trimmed();
            }
            if (mode.endsWith(QLatin1String("&PW"))) {
                effect.attackPlaneswalkers = true;
                mode.chop(3);
            }
            if (mode == QLatin1String("True") && !effect.attackPlaneswalkers) {
                effect.attacking = TokenEffect::Attacking::Source;
            } else if (mode == QLatin1String("TriggeredAttackedTarget") && !effect.attackPlaneswalkers) {
                effect.attacking = TokenEffect::Attacking::TriggeredTarget;
            } else if (mode == QLatin1String("TriggeredDefender") && !effect.attackPlaneswalkers) {
                effect.attacking = TokenEffect::Attacking::TriggeredDefender;
            } else if (isRememberedPlayer(mode)) {
                // Only a RepeatEach gives "Remembered" a player; RepeatEachPlan::parse rewrites the value.
                effect.attacking = TokenEffect::Attacking::Player;
                effect.attackPlayerId = rememberedPlayerId(mode);
            } else if (value != QLatin1String("False")) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else if (key == QLatin1String("CheckSVar") || key == QLatin1String("SVarCompare") ||
                   key == QLatin1String("IsPresent") || key == QLatin1String("PresentCompare") ||
                   key == QLatin1String("PresentZone") || key == QLatin1String("PlayerTurn") ||
                   key == QLatin1String("OpponentTurn")) {
            // The generic link gate of an activated ability ("Activate only if ..."): the activation check
            // measures it through StaticCondition and refuses the activation when it fails. Anywhere else it is
            // a cast or resolve condition the server doesn't read, so it stays manual.
            if (!tokenGateSupported(ability, svars)) {
                refuse(QStringLiteral("token-param:") + key);
            }
        } else {
            refuse(QStringLiteral("token-param:") + key);
        }
    }
    if (!sawScript) {
        refuse(QStringLiteral("token-script:"));
    }
    if (sawValidTgts && effect.attachedTo != QLatin1String("Targeted") &&
        effect.owner.kind != PlayerSpec::Kind::TargetedPlayer &&
        effect.owner.kind != PlayerSpec::Kind::TargetedAndYou) {
        refuse(QStringLiteral("token-param:ValidTgts"));
    }
    if (effect.pumpKeywords.isEmpty() && ability.has(QStringLiteral("PumpDuration"))) {
        refuse(QStringLiteral("token-param:PumpDuration"));
    }
    if (!effect.attachedTo.isEmpty() && !effect.pumpKeywords.isEmpty()) {
        refuse(QStringLiteral("token-param:PumpKeywords")); // the attached-token path grants nothing
    }
    // "Your" is the one who makes the tokens: for another owner's tokens the player the duty belongs to is not the one
    // who controls them, so those forms stay manual.
    if ((effect.atEot == EndStep::YourSacrifice || effect.atEot == EndStep::YourExile ||
         effect.atEot == EndStep::YourSacrificeUpkeep) &&
        effect.owner.kind != PlayerSpec::Kind::You) {
        refuse(QStringLiteral("token-param:AtEOT"));
    }
    if (!effect.attachedTo.isEmpty() &&
        (effect.rememberTokens || effect.imprintTokens || effect.atEot != EndStep::None ||
         effect.attacking != Attacking::None || effect.tapped)) {
        refuse(QStringLiteral("token-param:AttachedTo")); // an attached token is made alone: nothing else reads it
    }
    if (effect.powerExpr.isEmpty() != effect.toughnessExpr.isEmpty()) {
        refuse(effect.powerExpr.isEmpty() ? QStringLiteral("token-param:TokenPower")
                                          : QStringLiteral("token-param:TokenToughness"));
    }
    return effect;
}

TokenAppearance tokenAppearance(const CardFace &face)
{
    TokenAppearance look;
    look.name = face.name;
    look.pt = face.pt;

    static const QHash<QString, QString> letters = {
        {"white", "w"}, {"blue", "u"}, {"black", "b"}, {"red", "r"}, {"green", "g"}};
    QStringList colors;
    for (const QString &part : face.colors.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString name = part.trimmed().toLower();
        if (name == QLatin1String("all")) {
            colors = {"w", "u", "b", "r", "g"};
            break;
        }
        if (letters.contains(name) && !colors.contains(letters.value(name))) {
            colors.append(letters.value(name));
        }
    }
    look.color = colors.size() == 1 ? colors.first() : (colors.isEmpty() ? QString() : QStringLiteral("m"));

    QStringList parts;
    const QString keywords = face.keywords.join(QStringLiteral(", "));
    if (!keywords.isEmpty()) {
        parts.append(keywords);
    }
    if (!face.oracle.trimmed().isEmpty()) {
        parts.append(face.oracle.trimmed());
    }
    look.annotation = parts.join(QLatin1Char('\n')).left(kMaxAnnotation);

    const QStringList types = face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    look.types = face.types;
    look.row = tableGridRow(types);
    return look;
}

int tableGridRow(const QStringList &types)
{
    if (types.contains(QStringLiteral("Creature"))) {
        return 0;
    }
    return types.contains(QStringLiteral("Land")) ? 2 : 1;
}

} // namespace rules
