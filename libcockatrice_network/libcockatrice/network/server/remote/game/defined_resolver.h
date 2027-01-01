#ifndef SERVER_DEFINED_RESOLVER_H
#define SERVER_DEFINED_RESOLVER_H

#include "effect_handler.h"

#include <QList>
#include <QString>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_specs/defined_resolver_link_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <optional>

namespace rules
{
struct DefinedSpec;
struct PlayerSpec;
} // namespace rules

/**
 * One reader for the card-valued `Defined$` forms (DEFINED-S1; the parser is rules::DefinedSpec). It works on the
 * EffectPlanContext a link is planned with, so the resolver's built-in effects and the effect handlers share it.
 * Planning only: it changes nothing.
 */
namespace definedresolver
{

/// The refusal resolveCards gives when several cards merged into the source each read what they exiled.
inline const QString kUnclearExiledWith = QStringLiteral(
    "the server can't tell which of the merged cards exiled what with this permanent; resolve it by hand");
/// The refusal resolveCards gives when `ExiledWith` names no card (nothing recorded, or all left exile).
inline const QString kNoExiledWithRecord =
    QStringLiteral("the server has no record of a card exiled with this; resolve it by hand");

/// Finds the cards @p spec names for a link whose cards are in the zone @p zoneName (ZoneNames::TABLE or GRAVE) and
/// appends them to @p out with the player whose zone each is in. Returns the refusal reason (the resolve stays
/// manual, nothing has changed) or an empty string. A `Remembered` link with nothing remembered, or a `Valid`
/// selector that matches nothing, is not a refusal: @p out stays empty.
QString resolveCards(const rules::DefinedSpec &spec,
                     const EffectPlanContext &ctx,
                     const QString &zoneName,
                     QList<EffectTarget> &out,
                     bool includePhasedOut = false);

/// The same reader for a link that shows the cards wherever they are (`Reveal | RevealDefined$`): a named card is
/// accepted in any zone it is in (hand, graveyard, exile, library, the stack...), not only one expected zone. Forms
/// that need a particular zone on the link (ValidGraveyard, TopOfLibrary) still refuse.
QString resolveCardsAnywhere(const rules::DefinedSpec &spec, const EffectPlanContext &ctx, QList<EffectTarget> &out);

/// The cards a Combined `Defined$` of @p link names beside the link's own targets (`Self & Targeted`: the source), for
/// a handler that already acted on those targets. Nothing for any other form; the return is as for resolveCards.
QString resolvePartsBesideTargets(const rules::ScriptAbility &link,
                                  const EffectPlanContext &ctx,
                                  const QString &zoneName,
                                  QList<EffectTarget> &out);

/// Players @p spec names, in the order of ctx.players (turn order), conceded players dropped. An empty @p out with an
/// empty return is not a refusal (the named player left). Returns a refusal reason, with @p out empty, for a form
/// the parser does not know: an unknown form never means "every opponent".
QString resolvePlayers(const rules::PlayerSpec &spec, const EffectPlanContext &ctx, QList<Server_Player *> &out);

/// IMPRINT-TOKENS: the cards an `Imprinted` reader of @p ctx sees. While an earlier link of this resolve imprinted
/// cards (a look's `Imprint` or the tokens its `ImprintTokens$` link made, including a look that imprinted nothing),
/// that set alone; otherwise the cards kept on the source permanent (@p fallbackSource when @p ctx has none). nullopt
/// when neither is known. A reader after a later resolve gets the source permanent's full set again.
std::optional<QList<Server_Card *>> imprintedSet(const EffectPlanContext &ctx, Server_Card *fallbackSource = nullptr);

/// True when @p card belongs to @p ctx's imprinted set (imprintedSet above). False when @p ctx has no remembered set
/// or no imprinted set is known.
bool isImprinted(const EffectPlanContext &ctx, const Server_Card *card);

/// The distinct controllers (or, with @p owner, owners) of the cards the source imprinted, each once, in the order
/// the cards were imprinted: what an earlier link of this resolve imprinted, what the permanent kept, or what it had
/// as it left. Returns a refusal (a `%1` format of the Defined form) when nothing is imprinted.
QString resolveImprintedHolders(bool owner, const EffectPlanContext &ctx, QList<Server_Player *> &out);

/// B3: the players @p link acts on: the targeted players when the link has `ValidTgts$` (a card among the targets is
/// a refusal), else the `Defined$` players (`ParentTarget` read as `Targeted` for a player-valued API), else the caster
/// (`Defined$` absent reads as `You`). Returns a refusal reason, with @p out as far as it got, or an empty string.
inline QString
affectedPlayers(const rules::ScriptAbility &link, const EffectPlanContext &ctx, QList<Server_Player *> &out)
{
    const rules::DefinedResolverLinkSpec linkSpec{link};
    out.clear();
    if (ctx.targeted) {
        for (const EffectTarget &each : ctx.targets) {
            if (!each.player) {
                out.clear();
                return QStringLiteral("this spell targets a card, not a player");
            }
            out.append(each.player);
        }
        return {};
    }
    QString defined = linkSpec.defined(QStringLiteral("You")).trimmed();
    if (defined == QLatin1String("ParentTarget") && rules::playerDefinedApis().contains(link.api)) {
        defined = QStringLiteral("Targeted");
    }
    if (ctx.definedPlayers) {
        out = ctx.definedPlayers(defined);
    } else if (ctx.caster) {
        out.append(ctx.caster);
    }
    return {};
}

/// PLACER: the one player the counters of @p link are put by. @p placer is null when `Placer$` is absent or names the
/// controller: the caster puts them. Returns a refusal reason when the word doesn't name exactly one player.
QString resolvePlacer(const rules::ScriptAbility &link, const EffectPlanContext &ctx, Server_Player *&placer);

/// The ids of the players "remembered" means for the link being planned: the ones an earlier link of this resolve
/// remembered, else the ones the source permanent stored. Empty when it is known that nobody was remembered; nullopt
/// when the server doesn't know the memory.
std::optional<QList<int>> rememberedPlayerIds(const EffectPlanContext &ctx);

} // namespace definedresolver

#endif
