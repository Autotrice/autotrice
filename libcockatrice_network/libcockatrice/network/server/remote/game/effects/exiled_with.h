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

/// EXILED-WITH: whether what the ability @p spell (or, for a spell, the card itself) exiles is read back as exiled with
/// @p host, so it is recorded. An ability is linked to the others printed on the same card (CR 607.2a), so the face
/// it came from decides, not the one the host shows now: the host may have become a copy since, or stopped being one.
bool hostReadsExiledWith(const rules::CardScriptLibrary &library, const Server_Card *spell, const Server_Card *host);

/// EXILED-WITH: whether @p face has text that reads what was exiled with its card.
bool faceReadsExiledWith(const rules::CardFace *face);

/// EXILED-WITH: the writer for a card exiled with a host by a cost or a zone-change plan (other effect handlers add
/// their own records where they exile): @p card (null: a token that ceased to exist, CR 111.7) was
/// exiled with @p host (CR 607.2a), keyed by host serial and @p hostZoneChanges (CR 400.7). @p exiledByCard is the card
/// whose ability did it (serverrules::linkedCardOfAbility; empty: not known). Returns the record's id;
/// the caller owns its undo (removeEffectStaticById).
int addExiledWithRecord(Server_Game *game,
                        Server_Card *host,
                        int hostZoneChanges,
                        const QString &exiledByCard,
                        Server_Player *controller,
                        Server_Card *card,
                        bool fromCost = false);

/// `ExiledWithSource` in a selector: the cards the source's exiled-with records name, for the pick or sweep out of
/// exile. A non-empty return is why the server can't tell (the source exiles by a route that isn't recorded).
/// With @p noneIsFine an empty set is not a refusal (a restart that keeps nothing).
QString exiledWithSourceCards(const EffectPlanContext &ctx, QSet<const Server_Card *> &out, bool noneIsFine = false);

} // namespace effecthandlers

#endif
