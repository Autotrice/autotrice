#ifndef EXILED_WITH_H
#define EXILED_WITH_H

#include "../effect_handler.h"

#include <functional>
#include <libcockatrice/rules/cost.h>

namespace effecthandlers
{

/// EXILED-WITH: runs @p planMove for @p link. When the link moves cards to exile and its source (the spell, or the
/// permanent whose ability this is) has a script that reads `Defined$ ExiledWith`, the effects planned by @p planMove
/// are wrapped so every card arriving in exile is recorded as exiled with that source. Shared by ChangeZone,
/// ChangeZoneAll and Dig; the records' undo steps belong to the Zone handler.
QString planRecordingExile(const rules::ScriptAbility &link,
                           const EffectPlanContext &ctx,
                           EffectPlan &out,
                           const std::function<QString()> &planMove);

/// COST-PAID-LKI: how many parts of @p cost CostPayer asks the payer to pick cards for (a sacrifice, discard, exile,
/// return, tap, behold or reveal it can read). The one count the payment and the exiled-with check share.
int costPickParts(const rules::Cost &cost);

/// EXILED-WITH: true when every exile part of @p cost is one CostPayer picks and records with the host: it is the
/// cost's only pick part and it can be read (not an X or "1+" amount). Anything else is left to the player.
bool costExilesArePicked(const rules::Cost &cost);

/// EXILED-WITH: whether @p host's script reads `Defined$ ExiledWith` (only such hosts keep a record).
bool hostReadsExiledWith(const rules::CardScriptLibrary &library, const Server_Card *host);

/// EXILED-WITH: the writer for a card exiled with a host by a cost or a zone-change plan (other effect handlers add
/// their own records where they exile): @p card (null: a token that ceased to exist, CR 111.7) was
/// exiled with @p host (CR 607.2a), keyed by host serial and @p hostZoneChanges (CR 400.7). Returns the record's id;
/// the caller owns its undo (removeEffectStaticById).
int addExiledWithRecord(Server_Game *game,
                        Server_Card *host,
                        int hostZoneChanges,
                        Server_Player *controller,
                        Server_Card *card);

/// `ExiledWithSource` in a selector: the cards the source's exiled-with records name, for the pick or sweep out of
/// exile. A non-empty return is why the server can't tell (the source exiles by a route that isn't recorded).
/// With @p noneIsFine an empty set is not a refusal (a restart that keeps nothing).
QString exiledWithSourceCards(const EffectPlanContext &ctx, QSet<const Server_Card *> &out, bool noneIsFine = false);

} // namespace effecthandlers

#endif
