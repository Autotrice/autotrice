#include "server_rules_capabilities.h"

#include "../server.h"
#include "../server_room.h"
#include "server_abilities.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_cast_options.h"
#include "server_cost_info.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_granted_abilities.h"
#include "server_player.h"

#include <QSet>
#include <QStringList>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/rules/ability_facts.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/keyword_automation.h>
#include <libcockatrice/rules/link_specs/rules_capabilities_link_spec.h>
#include <libcockatrice/rules/rules_primitives.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/utility/string_limits.h>
#include <libcockatrice/utility/zone_names.h>

namespace serverrules
{

quint64 rulesCapabilities(const rules::CardScriptLibrary *library, bool automateCardEffects)
{
    quint64 mask = capabilityBit(CapActiveFace) | capabilityBit(CapCombatModel) | capabilityBit(CapStackOrder) |
                   capabilityBit(CapNamedCounters);
    if (automateCardEffects) {
        mask |= capabilityBit(CapTurnStartSteps); // #2013: untap and the turn's draw need no scripts
    }
    const bool scripts = library && library->size() > 0;
    if (scripts) {
        mask |= capabilityBit(CapForgeScriptsLoaded) | capabilityBit(CapCardSupportQuery);
    }
    if (scripts && automateCardEffects) {
        mask |= capabilityBit(CapValidTargets) | capabilityBit(CapPromptProtocol) | capabilityBit(CapCreatureDamage) |
                capabilityBit(CapManaCosts);
    }
    return mask;
}

namespace
{

struct FaceVerdict
{
    Response_CardSupport::SupportStatus status = Response_CardSupport::MANUAL;
    QStringList reasons;
    int automated = 0;
    int total = 0;
    bool vetoed = false;
    bool etbAutomated = false;
    bool manual = false;
};

FaceVerdict judge(const rules::CardFace &face, bool withManual = true)
{
    const rules::FaceSupport support = rules::checkSupport(face);
    FaceVerdict v;
    v.reasons = support.vetoReasons;
    v.vetoed = support.vetoed;
    v.etbAutomated = support.hasAutomatedEtb(face);
    if (withManual) {
        for (const QString &reason : support.manualReasons) {
            if (!v.reasons.contains(reason)) {
                v.reasons.append(reason);
            }
            v.manual = true;
        }
    }
    for (const rules::AbilitySupport &a : support.abilities) {
        ++v.total;
        if (a.supported) {
            ++v.automated;
        } else {
            v.reasons += a.reasons;
        }
        if (withManual) {
            for (const QString &reason : a.manualReasons) {
                if (!v.reasons.contains(reason)) {
                    v.reasons.append(reason);
                }
                v.manual = true;
            }
        }
    }
    if (support.vetoed) {
        v.status = (v.automated > 0 || v.etbAutomated) ? Response_CardSupport::PARTIAL : Response_CardSupport::MANUAL;
    } else if (v.total == 0) {
        // A static-only face with a manual keyword is partial (the keyword is shown, its trigger stays with players).
        v.status = v.manual ? Response_CardSupport::PARTIAL : Response_CardSupport::AUTOMATED;
    } else if (v.automated == v.total) {
        v.status = v.manual ? Response_CardSupport::PARTIAL : Response_CardSupport::AUTOMATED;
    } else if (support.anythingAutomated(face) || v.etbAutomated) {
        v.status = Response_CardSupport::PARTIAL;
    } else {
        v.status = Response_CardSupport::MANUAL;
    }
    return v;
}

/// Higher is less automated.
int rank(Response_CardSupport::SupportStatus s)
{
    switch (s) {
        case Response_CardSupport::AUTOMATED:
            return 0;
        case Response_CardSupport::PARTIAL:
            return 1;
        default:
            return 2;
    }
}

void listCycling(const rules::CardFace &face, Response_CardSupport &out);
void listAltCosts(const rules::CardFace &face, Response_CardSupport &out);

/// The text of an ability entry: its description, else the cost and API name.
QString abilityText(const rules::ScriptAbility &ability, const QString &name)
{
    QString text = rules::RulesCapabilitiesLinkSpec(ability).spellDescription().trimmed();
    if (text.isEmpty()) {
        text = rules::RulesCapabilitiesLinkSpec(ability).stackDescription().trimmed();
    }
    if (text.isEmpty()) {
        const QString cost = rules::RulesCapabilitiesLinkSpec(ability).cost().trimmed();
        text = cost.isEmpty() ? ability.api : QStringLiteral("%1: %2").arg(cost, ability.api);
    }
    text.replace(QLatin1String("CARDNAME"), name);
    text.replace(QLatin1String("NICKNAME"), name);
    return text;
}

void listAbilities(const rules::CardFace &face, Response_CardSupport &out)
{
    for (int i = 0; i < rules::AttachSpec::activatedAbilityCount(face); ++i) {
        rules::ScriptAbility ability;
        rules::AttachSpec::activatedAbility(face, i, ability);
        if (ability.kind != QLatin1String("AB")) {
            continue;
        }
        const AbilityRefusal refusal = checkAbility(face, i);
        const QString cost = rules::RulesCapabilitiesLinkSpec(ability).cost().trimmed();
        Response_CardSupport::Ability *entry = out.add_abilities();
        entry->set_ability_index(static_cast<quint32>(i));
        // A mana ability paid by exiling the card from hand or graveyard is used from that zone.
        const QString from =
            refusal.mana ? rules::RulesCapabilitiesLinkSpec(ability).activationZone().trimmed() : QString();
        entry->set_zone(rules::serverZoneOfForgeWordOr(from, ZoneNames::TABLE).toStdString());
        entry->set_text(abilityText(ability, face.name).left(MAX_TEXT_LENGTH).toStdString());
        entry->set_cost(cost.left(MAX_TEXT_LENGTH).toStdString());
        entry->set_is_mana_ability(refusal.mana);
        entry->set_automated(refusal.reason.isEmpty());
        if (!refusal.reason.isEmpty()) {
            entry->set_reason(refusal.reason.left(MAX_TEXT_LENGTH).toStdString());
        }
    }
    listCycling(face, out);
    listAltCosts(face, out);
}

/// "2 G" -> "{2}{G}"; tokens that are not plain mana (`PayLife<2>`) are kept as written.
QString costLabel(const QString &cost)
{
    QStringList out;
    for (const QString &token : cost.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        out << (token.contains(QLatin1Char('<')) ? token : QStringLiteral("{%1}").arg(token));
    }
    return out.join(QString());
}

/// The label of a TypeCycling line: "Plainscycling", "Basic landcycling", "Typecycling" for a selector.
QString typeCyclingName(const QString &cardType)
{
    if (cardType.compare(QLatin1String("Basic"), Qt::CaseInsensitive) == 0) {
        return QStringLiteral("Basic landcycling");
    }
    if (cardType.isEmpty() || cardType.contains(QLatin1Char('.')) || cardType.contains(QLatin1Char(','))) {
        return QStringLiteral("Typecycling");
    }
    return cardType.left(1).toUpper() + cardType.mid(1) + QStringLiteral("cycling");
}

/// Cycling and TypeCycling keywords, with the ability_index Command_ActivateAbility (zone hand, cycle) expects:
/// 0 for plain Cycling (the first readable one; else the first TypeCycling), N for the N-th TypeCycling line.
void listCycling(const rules::CardFace &face, Response_CardSupport &out)
{
    bool plainListed = false;
    int typeIndex = 0;
    for (const QString &line : face.keywords) {
        const rules::AltCastSpec spec = rules::AltCastSpec::parse(line);
        if (spec.kind != rules::AltCastSpec::Cycling && spec.kind != rules::AltCastSpec::TypeCycling) {
            continue;
        }
        const QStringList fields = line.split(QLatin1Char(':'));
        const bool plain = spec.kind == rules::AltCastSpec::Cycling;
        const QString cost = fields.value(plain ? 1 : 2).trimmed();
        QString reason;
        if (plain) {
            if (plainListed) {
                continue; // the server cycles by the first Cycling line; one entry stands for it
            }
            plainListed = true;
            if (!spec.isSupported()) {
                reason = QStringLiteral("a cycling cost the server cannot read (%1)")
                             .arg(spec.reasons.join(QStringLiteral(", ")));
            }
        } else {
            ++typeIndex;
            // The same test checkCycling applies to the line the player picks.
            QStringList problems = spec.reasons;
            if (typeIndex > rules::kTypeCyclingOfferLimit - rules::kTypeCyclingOfferBase) {
                problems << QStringLiteral("too many typecycling lines");
            } else if (spec.isSupported()) {
                problems << rules::checkAbilityLink(spec.typeCyclingLink());
            }
            if (!problems.isEmpty()) {
                reason = QStringLiteral("a typecycling line the server cannot run (%1)")
                             .arg(problems.join(QStringLiteral(", ")));
            }
        }
        Response_CardSupport::Ability *entry = out.add_abilities();
        entry->set_ability_index(plain ? 0u : static_cast<quint32>(typeIndex));
        entry->set_zone(ZoneNames::HAND);
        const QString name = plain ? QStringLiteral("Cycling") : typeCyclingName(spec.cardType);
        entry->set_text(QStringLiteral("%1 %2").arg(name, costLabel(cost)).left(MAX_TEXT_LENGTH).toStdString());
        entry->set_cost(cost.left(MAX_TEXT_LENGTH).toStdString());
        entry->set_is_mana_ability(false);
        entry->set_is_cycling(true);
        entry->set_automated(reason.isEmpty());
        if (!reason.isEmpty()) {
            entry->set_reason(reason.left(MAX_TEXT_LENGTH).toStdString());
        }
    }
}

/// ALT-COST-ADVERTISE: the face's spell alternative costs (the statics AlternativeCostStatic::forSpell reads, in the
/// same order), so a client offers "pay the alternative cost" from this list instead of guessing from rules text.
void listAltCosts(const rules::CardFace &face, Response_CardSupport &out)
{
    quint32 index = 0;
    for (const rules::ScriptAbility &line : face.statics) {
        const rules::AlternativeCostStatic alt = rules::AlternativeCostStatic::parse(line, face.svars);
        if (!alt.valid || alt.forOtherSpells ||
            rules::RulesCapabilitiesLinkSpec(line).validSA().trimmed().startsWith(QLatin1String("Activated"))) {
            continue;
        }
        const QString cost = rules::RulesCapabilitiesLinkSpec(line).cost().trimmed();
        QString text = rules::RulesCapabilitiesLinkSpec(line).description().trimmed();
        if (text.isEmpty()) {
            text = QStringLiteral("Alternative cost: %1").arg(cost.isEmpty() ? QStringLiteral("0") : costLabel(cost));
        }
        text.replace(QLatin1String("CARDNAME"), face.name);
        text.replace(QLatin1String("NICKNAME"), face.name);
        Response_CardSupport::AltCost *entry = out.add_alt_costs();
        const quint32 at = index++;
        entry->set_index(at);
        entry->set_text(text.left(MAX_TEXT_LENGTH).toStdString());
        entry->set_cost(cost.left(MAX_TEXT_LENGTH).toStdString());
        entry->set_automated(alt.isSupported());
        entry->set_option(QStringLiteral("alt:%1").arg(at).toStdString());
        entry->set_kind("alternative");
        if (!alt.isSupported()) {
            const QString reason = QStringLiteral("an alternative cost the server cannot read (%1)")
                                       .arg(alt.reasons.join(QStringLiteral(", ")));
            entry->set_reason(reason.left(MAX_TEXT_LENGTH).toStdString());
        }
    }
    const int cleaveIndex = rules::spellAbilityIndexForCast(face, true);
    if (cleaveIndex >= 0) {
        const rules::ScriptAbility &cleaveLine = face.abilities[cleaveIndex];
        const QString cost = rules::RulesCapabilitiesLinkSpec(cleaveLine).cost().trimmed();
        const QString shown = rules::RulesCapabilitiesLinkSpec(cleaveLine).costDesc().trimmed();
        Response_CardSupport::AltCost *entry = out.add_alt_costs();
        const quint32 at = index++;
        entry->set_index(at);
        entry->set_text(QStringLiteral("Cleave %1")
                            .arg(shown.isEmpty() ? costLabel(cost) : shown)
                            .left(MAX_TEXT_LENGTH)
                            .toStdString());
        entry->set_cost(cost.left(MAX_TEXT_LENGTH).toStdString());
        entry->set_automated(true);
        entry->set_option("cleave");
        entry->set_kind("alternative");
    }
}

} // namespace

bool faceFullyAutomated(const rules::CardFace &face)
{
    // Manual keyword reasons only lower the support badge to PARTIAL; they never make the face untrusted for SBA.
    return judge(face, false).status == Response_CardSupport::AUTOMATED;
}

bool describeCardSupport(const rules::CardScriptLibrary *library,
                         const QString &cardName,
                         const QString &faceName,
                         Response_CardSupport &out,
                         std::shared_ptr<const rules::CardScript> tokenScript)
{
    out.set_status(Response_CardSupport::NO_SCRIPT);
    if (!library) {
        out.set_summary("this server has no card scripts");
        return true;
    }
    rules::CardScriptLibrary::Lookup lookup;
    if (tokenScript) {
        lookup.script = std::move(tokenScript);
        lookup.face = 0;
    } else {
        lookup = library->find(cardName);
    }
    if (!lookup) {
        out.set_summary("no card script for this card");
        return true;
    }
    const rules::CardScript &script = *lookup.script;

    QList<int> faces;
    if (!faceName.isEmpty()) {
        const int index = script.faceIndex(faceName);
        if (index < 0) {
            out.set_summary("this card has no face with that name");
            return false;
        }
        faces.append(index);
    } else if (lookup.face >= 0) {
        faces.append(lookup.face);
    } else {
        for (int i = 0; i < script.faces.size(); ++i) {
            faces.append(i);
        }
    }

    FaceVerdict combined;
    combined.status = Response_CardSupport::AUTOMATED;
    QSet<QString> seen;
    // Keyword and note gaps lower an AUTOMATED face to PARTIAL here and only here: judge() and faceFullyAutomated
    // feed SBA trust (ptUntrustedReason) and must stay as they are.
    QList<rules::KeywordGap> allGaps;
    bool judgeNotAutomated = false;
    for (int index : faces) {
        const rules::CardFace &face = script.faces[index];
        if (const int ignoreCost = ignoreEffectCostOf(face); ignoreCost > 0 && !out.has_ignore_effect_cost()) {
            out.set_ignore_effect_cost(ignoreCost);
        }
        FaceVerdict v = judge(face);
        const rules::FaceSupport faceSupport = rules::checkSupport(face);
        QList<rules::KeywordGap> gaps = rules::keywordGaps(face, faceSupport);
        gaps += rules::knownProblemGaps(face, faceSupport);
        judgeNotAutomated = judgeNotAutomated || v.status != Response_CardSupport::AUTOMATED;
        if (!gaps.isEmpty()) {
            if (v.status == Response_CardSupport::AUTOMATED) {
                v.status = Response_CardSupport::PARTIAL;
            }
            for (const rules::KeywordGap &gap : gaps) {
                v.reasons.append(gap.sentence);
            }
            allGaps += gaps;
        }
        if (rank(v.status) > rank(combined.status)) {
            combined.status = v.status;
        }
        combined.automated += v.automated;
        combined.total += v.total;
        combined.vetoed = combined.vetoed || v.vetoed;
        combined.etbAutomated = combined.etbAutomated || v.etbAutomated;
        combined.manual = combined.manual || v.manual;
        for (const QString &reason : v.reasons) {
            if (!seen.contains(reason)) {
                seen.insert(reason);
                combined.reasons.append(reason);
            }
        }
        out.add_face_names(face.name.toStdString());
    }
    if (faces.size() == 1) {
        listAbilities(script.faces[faces.first()], out);
    }
    // TOKEN-IDENTITY: the tokens the queried face(s) can make, from every TokenScript$ in first-seen order.
    {
        QSet<QString> seenTokens;
        const auto addScripts = [&](const rules::ScriptAbility &ability) {
            if (!ability.isValid() || !rules::RulesCapabilitiesLinkSpec(ability).hasTokenScript()) {
                return;
            }
            for (const QString &key : rules::splitTrimmed(rules::RulesCapabilitiesLinkSpec(ability).tokenScript(),
                                                          QLatin1Char(','), Qt::KeepEmptyParts)) {
                if (key.isEmpty() || seenTokens.contains(key)) {
                    continue;
                }
                const auto token = library->findToken(key);
                if (!token || token->faces.isEmpty()) {
                    continue;
                }
                seenTokens.insert(key);
                const rules::TokenAppearance look = rules::tokenAppearance(token->faces[0]);
                auto *entry = out.add_tokens();
                entry->set_script(key.toStdString());
                entry->set_name(look.name.toStdString());
                entry->set_color(look.color.toStdString());
                entry->set_pt(look.pt.toStdString());
                entry->set_annotation(look.annotation.toStdString());
                entry->set_types(look.types.toStdString());
            }
        };
        for (int index : faces) {
            const rules::CardFace &face = script.faces[index];
            for (const rules::ScriptAbility &ability : face.abilities) {
                addScripts(ability);
            }
            for (const rules::ScriptAbility &trigger : face.triggers) {
                addScripts(trigger);
            }
            for (const QString &value : face.svars) {
                addScripts(rules::ScriptAbility::parse(value));
            }
        }
    }
    out.set_status(combined.status);
    for (const QString &reason : combined.reasons) {
        if (out.reasons_size() < 64) {
            out.add_reasons(reason.toStdString());
        }
    }
    QString summary;
    switch (combined.status) {
        case Response_CardSupport::AUTOMATED:
            summary = combined.total == 0 ? QStringLiteral("nothing on this card needs automating")
                                          : QStringLiteral("all %1 abilities are automated").arg(combined.total);
            break;
        case Response_CardSupport::PARTIAL:
            if (!judgeNotAutomated && !allGaps.isEmpty()) {
                // Every ability is automated; only keyword gaps and notes lowered the face.
                QStringList byHand;
                QStringList sentences;
                QSet<QString> sentenceSeen;
                for (const rules::KeywordGap &gap : allGaps) {
                    if (gap.code == QLatin1String("manual:partly") || gap.code == QLatin1String("manual:note") ||
                        gap.code == QLatin1String("manual:known") || gap.code == QLatin1String("manual:keyword")) {
                        if (gap.code == QLatin1String("manual:keyword")) {
                            if (!byHand.contains(gap.family)) {
                                byHand.append(gap.family);
                            }
                        } else if (!sentenceSeen.contains(gap.sentence)) {
                            sentenceSeen.insert(gap.sentence);
                            sentences.append(gap.sentence);
                        }
                    } else if (!byHand.contains(gap.family)) {
                        byHand.append(gap.family);
                    }
                }
                QStringList parts;
                parts.append(combined.total == 0
                                 ? QStringLiteral("nothing else needs automating")
                                 : QStringLiteral("all %1 abilities are automated").arg(combined.total));
                if (!byHand.isEmpty()) {
                    parts.append(QStringLiteral("play %1 by hand").arg(byHand.join(QStringLiteral(", "))));
                }
                parts += sentences;
                summary = parts.join(QStringLiteral("; "));
            } else if (combined.vetoed && combined.total > 0 && combined.automated > 0) {
                summary =
                    QStringLiteral("%1 of %2 abilities are automated; unsupported static/replacement stays manual")
                        .arg(combined.automated)
                        .arg(combined.total);
            } else if (combined.manual && combined.automated == combined.total) {
                summary =
                    combined.total == 0
                        ? QStringLiteral("the granted keyword effects are left to the players")
                        : QStringLiteral("all %1 abilities are automated; some granted keyword effects are left to the "
                                         "players")
                              .arg(combined.total);
            } else if (combined.etbAutomated && combined.automated == 0) {
                summary = QStringLiteral("enters-the-battlefield effects are automated; other effects stay manual");
            } else {
                summary =
                    QStringLiteral("%1 of %2 abilities are automated").arg(combined.automated).arg(combined.total);
            }
            break;
        default:
            summary = QStringLiteral("resolved by hand");
            break;
    }
    out.set_summary(summary.toStdString());
    return true;
}

/// CAST-OPTION: appends the card's runtime cast options in the zone it is in (normal cost, printed and granted
/// alternative costs, graveyard keyword costs and permission statics), each with the key Command_PayCost accepts.
void appendCastOptions(Server_Game *game,
                       int askerId,
                       const Server_Card *card,
                       const QString &zone,
                       Response_CardSupport &out)
{
    if (!game || !card || card->getFaceDown()) {
        return;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return;
    }
    QSet<QString> listed;
    for (const auto &entry : out.alt_costs()) {
        if (entry.has_option() && !entry.option().empty()) {
            listed.insert(QString::fromStdString(entry.option()));
        }
    }
    const Server_Player *caster = nullptr;
    for (Server_Player *p : livePlayers(game)) {
        if (p->getPlayerId() == askerId) {
            caster = p;
        }
    }
    if (!caster) {
        return;
    }
    const QList<CastOption> options = castOptionsFor(game, *library, caster, card, zone);
    if (options.size() == 1 && options.first().kind == CastOptionKind::Normal) {
        return; // a plain card has no runtime option to add to the script's list
    }
    for (const CastOption &opt : options) {
        if (opt.key.isEmpty() || listed.contains(opt.key)) {
            continue;
        }
        listed.insert(opt.key);
        Response_CardSupport::AltCost *entry = out.add_alt_costs();
        entry->set_index(static_cast<quint32>(out.alt_costs_size() - 1));
        entry->set_text(opt.text.left(MAX_TEXT_LENGTH).toStdString());
        entry->set_cost(opt.costText.left(MAX_TEXT_LENGTH).toStdString());
        entry->set_automated(opt.automated);
        if (!opt.reason.isEmpty()) {
            entry->set_reason(opt.reason.left(MAX_TEXT_LENGTH).toStdString());
        }
        entry->set_option(opt.key.toStdString());
        entry->set_kind(castOptionKindName(opt.kind).toStdString());
        if (!opt.zone.isEmpty()) {
            entry->set_zone(opt.zone.toStdString());
        }
    }
}

void appendGrantedAbilities(Server_Game *game, int activatorId, const Server_Card *card, Response_CardSupport &out)
{
    if (!game || !card || card->getFaceDown()) {
        return;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return;
    }
    serverrules::BoardEvalScope evalScope(game, *library);
    QSet<QString> listed;
    const auto append = [&](const QString &key, const rules::CardFace &face, const rules::ScriptAbility &line,
                            const QString &reason) {
        // A mana ability stays on Command_TapForMana, never in the ability list.
        if (key.isEmpty() || listed.contains(key) || rules::isManaAbility(face, line)) {
            return;
        }
        listed.insert(key);
        Response_CardSupport::Ability *entry = out.add_abilities();
        // The zone the card is actually in: an Effect's emblem ability is activated from the command zone.
        entry->set_zone(card->getZone() ? card->getZone()->getName().toStdString() : ZoneNames::TABLE);
        entry->set_ability_key(key.left(MAX_TEXT_LENGTH).toStdString());
        entry->set_text(abilityText(line, card->getName()).left(MAX_TEXT_LENGTH).toStdString());
        entry->set_cost(rules::RulesCapabilitiesLinkSpec(line).cost().trimmed().left(MAX_TEXT_LENGTH).toStdString());
        entry->set_is_mana_ability(false);
        entry->set_automated(reason.isEmpty());
        if (!reason.isEmpty()) {
            entry->set_reason(reason.left(MAX_TEXT_LENGTH).toStdString());
        }
    };
    // What the activation path would run by key, judged by the same checks.
    for (const GrantedActivatedAbility &granted : grantedAbilitiesOf(game, *library, card)) {
        append(granted.key, *granted.face, granted.line,
               grantedAbilityRefusal(game, *library, activatorId, card, granted));
    }
    // A gained ability the grant path does not offer right now: listed, but activating its key would be refused.
    for (const GainedAbility &gained : gainedAbilitiesOf(game, *library, card)) {
        append(gained.key, *gained.face, gained.line,
               QStringLiteral("%1 does not have that ability right now").arg(card->getName()));
    }
}

} // namespace serverrules
