#ifndef SERVER_CAST_RESTRICTIONS_H
#define SERVER_CAST_RESTRICTIONS_H

#include <QString>

class Server_Game;
class Server_Card;

namespace rules
{
struct CardFace;
class CardScriptLibrary;
struct ScriptAbility;
} // namespace rules

/**
 * CAST-RESTRICT: the `CantBeCast`, `CantBeActivated` and `CastWithFlash` statics (rules::CastRestrictionStatic) read
 * from the live board on every call. Nothing is stored, so there is nothing to clear on a zone change, undo or
 * reconnect. Every answer is empty/false with automation off, and a static whose condition or selector can't be
 * answered restricts nothing.
 */
namespace serverrules
{

/// Why @p activatorId may not activate an ability of @p source (an activated ability; @p ability is null for a mana
/// ability reached through Command_TapForMana, where @p manaAbilityTaps says whether it has {T} in its cost); empty
/// when nothing forbids it. @p face holds the SVars @p ability names (null: only its own line is read for a target).
/// @p timing is set when what forbids it is tied to a phase or to whose turn it is.
QString activationRefusal(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          int activatorId,
                          const Server_Card *source,
                          const rules::ScriptAbility *ability,
                          bool manaAbilityTaps = false,
                          const rules::CardFace *face = nullptr,
                          bool *timing = nullptr);

/// Whether a `CastWithFlash` static lets @p activatorId activate this ability at instant speed (loyalty abilities, and
/// equip abilities when @p equipAbility says the activation is one).
bool activationHasFlash(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        int activatorId,
                        const Server_Card *source,
                        bool equipAbility = false);

/// CR 302.6: whether an `ActivateAbilityAsIfHaste` static lets @p source's abilities be activated as though it had
/// haste (a summoning-sick creature may pay its own {T}/{Q}).
bool activatesAsIfHaste(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *source);

/// Why the spell @p spell, just cast by @p casterId from @p originZone (a ZoneNames value), breaks a `CantBeCast`
/// static; empty when none does. @p alreadyCounted: the spell is already in the turn's cast history (the pay-cost
/// step). @p priorCasts is how many spells the caster cast earlier this turn (-1 when unknown).
QString castRestriction(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        int casterId,
                        const Server_Card *spell,
                        const QString &originZone,
                        bool alreadyCounted = false);

/// FLASH-TIMING: why @p spell, which @p casterId is casting, may not be cast now (it is not an instant, has no Flash
/// keyword, and no `CastWithFlash` static covers it, yet it is outside the caster's own main phase or the stack holds
/// something else); empty when the timing is fine. Only the automated pay step asks; moving a card to the stack by
/// hand is never refused. @p payingAltCost: the cast asks for an alternative cost (`alt_cost`), which is what a printed
/// Sneak needs to use the declare blockers window. @p xValue: the X announced for the cast, -1 when it is not known yet
/// (a `CastWithFlash | ValidSA$ Spell.XCostLE3` is judged with it).
QString castTimingRefusal(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          int casterId,
                          const Server_Card *spell,
                          bool payingAltCost = false,
                          int xValue = -1);

/// FLASH-TIMING: whether casting @p spell now needs flash: it is not @p casterId's own main phase, or the stack
/// holds something else (the spell itself and its own cast triggers don't count).
bool castNeedsFlash(Server_Game *game, int casterId, const Server_Card *spell);

/// FLASH-FOR-A-PRICE: whether @p spell may be cast now only because of a MayFlashCost/MayFlashSac keyword: it is no
/// instant, the cast needs flash, and no other permission (printed or granted Flash, a CastWithFlash static, a play
/// permission) gives it. @p xValue and @p payingAltCost as in castTimingRefusal (a Sneak cast at declare blockers
/// needs no flash either).
bool mayFlashKeywordIsUsed(Server_Game *game,
                           const rules::CardScriptLibrary &library,
                           int casterId,
                           const Server_Card *spell,
                           int xValue = -1,
                           bool payingAltCost = false);

/// KW-MAYFLASHSAC: as mayFlashKeywordIsUsed, for `K:MayFlashSac`: the cast used the keyword's flash, so the permanent
/// it becomes is sacrificed at the end of the turn.
bool mayFlashSacIsUsed(Server_Game *game,
                       const rules::CardScriptLibrary &library,
                       int casterId,
                       const Server_Card *spell,
                       int xValue = -1,
                       bool payingAltCost = false);

} // namespace serverrules

#endif
