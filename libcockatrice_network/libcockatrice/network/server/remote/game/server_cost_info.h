#ifndef COCKATRICE_SERVER_COST_INFO_H
#define COCKATRICE_SERVER_COST_INFO_H

#include "server_prose.h"

#include <QString>
#include <google/protobuf/repeated_field.h>
#include <libcockatrice/protocol/pb/serverinfo_cost_part.pb.h>

class Response_CardSupport;
class Response_PayCost;
class ServerInfo_Prose;

namespace rules
{
struct CardFace;
struct Cost;
} // namespace rules

namespace serverrules
{
/// The N of the face's `IgnoreEffectCost$ N` static that a player may pay (CR 116.2), or 0.
int ignoreEffectCostOf(const rules::CardFace &face);
} // namespace serverrules

/// A cost as typed parts, and coded sentences, for the wire (docs/protocol-boundary.md).
namespace costinfo
{

/// The parts of the script cost @p costText: its mana (one MANA part), {T}, {Q}, then every other part in order.
void fillCostParts(const QString &costText,
                   google::protobuf::RepeatedPtrField<ServerInfo_CostPart> *out,
                   const QString &cardName);
bool costHasX(const rules::Cost &cost);
bool costHasSacrifice(const rules::Cost &cost);

void fillProse(ServerInfo_Prose *out, const ServerProse &line, const QString &cardName);
/// One line in `issues` and the same sentence, coded, in `issue_details`.
void addIssue(Response_PayCost *out, const ServerProse &line, const QString &cardName);
/// As addIssue, for `restriction_refusals` and `restriction_refusal_details`.
void addRestrictionRefusal(Response_PayCost *out, const ServerProse &line, const QString &cardName);

/// Adds the typed cost fields to every entry of @p out and puts the cost tokens of its sentences into words.
void finishCardSupport(Response_CardSupport &out, const QString &cardName);

} // namespace costinfo

#endif
