#include "server_cost_info.h"

#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prose.pb.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/cost_words.h>
#include <libcockatrice/utility/string_limits.h>

namespace costinfo
{
namespace
{

ServerInfo_CostPart::Kind wireKind(rules::CostPartKind kind)
{
    // The wire's PAY_LIFE (10) to EXERT (28) are rules::CostPartKind's PayLife to Exert in order.
    static_assert(static_cast<int>(rules::CostPartKind::Exert) + 9 == ServerInfo_CostPart::EXERT,
                  "a new cost part kind needs a wire value");
    return kind == rules::CostPartKind::Other ? ServerInfo_CostPart::OTHER
                                              : static_cast<ServerInfo_CostPart::Kind>(static_cast<int>(kind) + 9);
}

std::string bounded(const QString &text)
{
    return text.left(MAX_TEXT_LENGTH).toStdString();
}

std::string words(const std::string &text, const QString &cardName)
{
    return bounded(rules::proseCostInWords(QString::fromStdString(text), cardName));
}

void addSymbolPart(google::protobuf::RepeatedPtrField<ServerInfo_CostPart> *out,
                   ServerInfo_CostPart::Kind kind,
                   const char *symbol)
{
    ServerInfo_CostPart *part = out->Add();
    part->set_kind(kind);
    part->set_text(symbol);
}

bool isCardZoneKind(ServerInfo_CostPart::Kind kind)
{
    switch (kind) {
        case ServerInfo_CostPart::DISCARD:
        case ServerInfo_CostPart::EXILE_FROM_GRAVE:
        case ServerInfo_CostPart::EXILE_FROM_HAND:
        case ServerInfo_CostPart::REVEAL:
            return true;
        default:
            return false;
    }
}

bool hasCardSelector(ServerInfo_CostPart::Kind kind)
{
    switch (kind) {
        case ServerInfo_CostPart::SACRIFICE:
        case ServerInfo_CostPart::DISCARD:
        case ServerInfo_CostPart::RETURN_TO_HAND:
        case ServerInfo_CostPart::EXILE:
        case ServerInfo_CostPart::EXILE_FROM_GRAVE:
        case ServerInfo_CostPart::EXILE_FROM_HAND:
        case ServerInfo_CostPart::TAP_TYPE:
        case ServerInfo_CostPart::UNTAP_TYPE:
        case ServerInfo_CostPart::REVEAL:
        case ServerInfo_CostPart::BEHOLD:
        case ServerInfo_CostPart::UNATTACH:
        case ServerInfo_CostPart::EXERT:
            return true;
        default:
            return false;
    }
}

} // namespace

void fillCostParts(const QString &costText,
                   google::protobuf::RepeatedPtrField<ServerInfo_CostPart> *out,
                   const QString &cardName)
{
    const rules::Cost cost = rules::Cost::parse(costText);
    if (!cost.mana.shards.isEmpty()) {
        ServerInfo_CostPart *mana = out->Add();
        mana->set_kind(ServerInfo_CostPart::MANA);
        QStringList shards;
        for (const rules::ManaShard &shard : cost.mana.shards) {
            mana->add_mana_shards(shard.text.toStdString());
            shards << shard.text;
        }
        mana->set_amount_is_x(cost.mana.xCount() > 0);
        const QString raw = shards.join(QLatin1Char(' '));
        mana->set_raw(bounded(raw));
        mana->set_text(bounded(rules::costInWords(raw, cardName)));
    }
    if (cost.tap) {
        addSymbolPart(out, ServerInfo_CostPart::TAP, "{T}");
    }
    if (cost.untap) {
        addSymbolPart(out, ServerInfo_CostPart::UNTAP, "{Q}");
    }
    for (const rules::CostPart &part : cost.parts) {
        const QString text = rules::costPartInWords(part, cardName);
        if (text.isEmpty()) {
            continue; // a script-only marker (Mandatory, XMin<N>, XCantBe0) has nothing to show
        }
        ServerInfo_CostPart *entry = out->Add();
        entry->set_kind(wireKind(rules::classifyCostPart(part).kind));
        bool literal = false;
        const int amount = part.amountText.trimmed().toInt(&literal);
        entry->set_amount(literal ? amount : 0);
        entry->set_amount_is_x(part.amountIsX);
        entry->set_selector(bounded(part.selector));
        entry->set_description(bounded(part.description));
        entry->set_raw(bounded(part.raw));
        entry->set_text(bounded(text));
        const ServerInfo_CostPart::Kind kind = entry->kind();
        if (hasCardSelector(kind)) {
            const QString nounSource = part.description.isEmpty() ? part.selector : part.description;
            if (!nounSource.isEmpty() && nounSource != QLatin1String("*") &&
                !(kind == ServerInfo_CostPart::DISCARD &&
                  (nounSource == QLatin1String("Random") || nounSource == QLatin1String("Hand")))) {
                QString selectorText;
                if (isCardZoneKind(kind)) {
                    static const QString cardPrefix = QStringLiteral("card to pick: ");
                    selectorText = rules::costSelectorInWords(cardPrefix + nounSource, cardName);
                    if (selectorText.startsWith(cardPrefix)) {
                        selectorText.remove(0, cardPrefix.size());
                    }
                } else {
                    selectorText = rules::costSelectorInWords(nounSource, cardName);
                }
                if (!selectorText.isEmpty()) {
                    entry->set_selector_text(bounded(selectorText));
                }
            }
        }
    }
}

bool costHasX(const rules::Cost &cost)
{
    if (cost.mana.xCount() > 0) {
        return true;
    }
    for (const rules::CostPart &part : cost.parts) {
        if (part.amountIsX) {
            return true;
        }
    }
    return false;
}

bool costHasSacrifice(const rules::Cost &cost)
{
    for (const rules::CostPart &part : cost.parts) {
        if (rules::classifyCostPart(part).kind == rules::CostPartKind::Sacrifice) {
            return true;
        }
    }
    return false;
}

void fillProse(ServerInfo_Prose *out, const ServerProse &line, const QString &cardName)
{
    out->set_code(line.code.toStdString());
    for (const QString &arg : line.args) {
        out->add_args(bounded(arg));
    }
    out->set_text(bounded(rules::proseCostInWords(line.text, cardName)));
}

void addIssue(Response_PayCost *out, const ServerProse &line, const QString &cardName)
{
    ServerInfo_Prose *detail = out->add_issue_details();
    fillProse(detail, line, cardName);
    out->add_issues(detail->text());
}

void addRestrictionRefusal(Response_PayCost *out, const ServerProse &line, const QString &cardName)
{
    ServerInfo_Prose *detail = out->add_restriction_refusal_details();
    fillProse(detail, line, cardName);
    out->add_restriction_refusals(detail->text());
}

void finishCardSupport(Response_CardSupport &out, const QString &cardName)
{
    for (Response_CardSupport::Ability &entry : *out.mutable_abilities()) {
        const QString text = QString::fromStdString(entry.cost());
        const rules::Cost cost = rules::Cost::parse(text);
        fillCostParts(text, entry.mutable_cost_parts(), cardName);
        entry.set_has_sacrifice_cost(costHasSacrifice(cost));
        entry.set_has_x_cost(costHasX(cost));
        entry.set_text(words(entry.text(), cardName));
        if (entry.has_reason()) {
            entry.set_reason(words(entry.reason(), cardName));
        }
    }
    for (Response_CardSupport::AltCost &entry : *out.mutable_alt_costs()) {
        fillCostParts(QString::fromStdString(entry.cost()), entry.mutable_cost_parts(), cardName);
        entry.set_text(words(entry.text(), cardName));
        if (entry.has_reason()) {
            entry.set_reason(words(entry.reason(), cardName));
        }
    }
}

} // namespace costinfo
