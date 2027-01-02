#ifndef SERVER_COMBAT_RESTRICTIONS_H
#define SERVER_COMBAT_RESTRICTIONS_H

#include "server_combat.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

class Server_Game;
class Server_Card;

namespace rules
{
class CardScriptLibrary;
}

/// The most issues combatRestrictionIssues() returns before it summarises the rest.
constexpr int COMBAT_RESTRICTION_ISSUE_CAP = 25;

/**
 * The advisory issues the combat-restriction statics on the battlefield (`S:Mode$ CantAttack`, `CantBlock`,
 * `CantBlockBy`, `MustAttack`, `CantAttackUnless`, `MinMaxBlocker`; docs/forge-rules.md) imply for the declared
 * @p attacks. Computed from the live board and the attack list on every call; nothing is stored and nothing is
 * refused. Statics the parser doesn't support (conditions, an unsupported `Target$` alternative, unknown
 * selectors) are skipped, as are statics on face-down permanents. @p blockersDeclared turns on the
 * blocker-count check.
 *
 * At most COMBAT_RESTRICTION_ISSUE_CAP issues are returned, followed by one "N more" issue when there were more.
 */
QList<CombatIssue> combatRestrictionIssues(Server_Game *game,
                                           const rules::CardScriptLibrary &library,
                                           const QList<CombatAttack> &attacks,
                                           bool blockersDeclared);

/// ATTACK-REQ (#4306): only the attack requirements the current @p attacks leave unmet (goaded creatures, MustAttack
/// statics, PlayerMustAttack statics and MustAttackPlayer$ buffs), with or without declared attacks. Read by the same
/// pass where combatRestrictionIssues() reads them, including the "check by hand" warning when able-ness is unknown.
QList<CombatIssue>
attackRequirementIssues(Server_Game *game, const rules::CardScriptLibrary &library, const QList<CombatAttack> &attacks);

/// ATTACK-REQ (#4306): the marker a client shows on one permanent for its attack requirements.
struct AttackRequirementMarker
{
    QStringList goadedBy;    ///< names of the players goading it, in seat order
    QList<int> goadedByIds;  ///< their player ids, in the same order
    bool mustAttack = false; ///< a MustAttack static, a MustAttackPlayer$ buff or a goad applies
};

/// ATTACK-REQ (#4306): attack-requirement markers for every face-up permanent on the battlefield, keyed by the card.
/// Computed in one pass over the goad buffs and Goad statics and the MustAttack / PlayerMustAttack statics.
QHash<const Server_Card *, AttackRequirementMarker> attackRequirementMarkers(Server_Game *game,
                                                                             const rules::CardScriptLibrary &library);

/// ILLEGAL-BLOCKS: whether @p blocker may block @p attacker. Illegal only when the server is certain (a static can't
/// block / can't be blocked by it could read in full, flying, protection, shadow, landwalk), with the reason; Unknown
/// when a restriction or a keyword couldn't be read; Legal otherwise. Menace and blocker counts are not judged here
/// (they are judged when blocks are confirmed). @p attack is the attack @p attacker is in.
struct BlockVerdict
{
    enum Kind
    {
        Legal,
        Illegal,
        Unknown
    };
    Kind kind = Legal;
    QString reason;
};

BlockVerdict blockVerdict(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const CombatAttack &attack,
                          const Server_Card *attacker,
                          const Server_Card *blocker);

/// Whether a face-up `Mode$ IgnoreLandWalk` static makes creatures with @p keyword (`Landwalk:Mountain`,
/// `Mountainwalk`) blockable as though they didn't have it. A `ValidBlocker$` line only helps @p blocker, the
/// creature that would block (null for the attacker-only advisory checks).
bool landwalkIgnored(Server_Game *game,
                     const rules::CardScriptLibrary &library,
                     const QString &keyword,
                     const Server_Card *blocker = nullptr);

/// DECLARES-COMBAT: the player who declares @p ownerId's attackers (@p attackers true) or blockers because of a
/// `DeclaresAttackers$` / `DeclaresBlockers$` static, or @p ownerId itself when none applies. `You` makes the
/// static's controller the declarer; `AttackingPlayer` makes the active player the declarer.
int declarationController(Server_Game *game, const rules::CardScriptLibrary &library, int ownerId, bool attackers);

/// Whether a `Mode$ CanAttackDefender` static (condition holding, attacker matching) lets @p attacker, controlled by
/// @p attackerPlayerId, attack despite the defender keyword. Only battlefield statics of face-up permanents count.
bool combatIgnoresDefender(Server_Game *game,
                           const rules::CardScriptLibrary &library,
                           const Server_Card *attacker,
                           int attackerPlayerId,
                           int defenderPlayerId = -1);

/// Whether a `Mode$ CanAttackIfHaste` static lets summoning-sick @p attacker attack @p defenderPlayerId (-1: unknown,
/// so a static that names opponents does not count). @p defenderCardId is the permanent of theirs being attacked (-1:
/// the player); such a static covers their planeswalkers, not their battles.
bool combatAttacksAsThoughHaste(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const Server_Card *attacker,
                                int attackerPlayerId,
                                int defenderPlayerId,
                                int defenderCardId = -1);

/// Whether a `Mode$ BlockTapped` static lets tapped @p blocker block.
bool combatBlocksAsThoughUntapped(Server_Game *game,
                                  const rules::CardScriptLibrary &library,
                                  const Server_Card *blocker,
                                  int blockerPlayerId);

/// Whether a `Mode$ CanBlockIfReach` static lets @p blocker block flying @p attacker.
bool combatBlocksAsThoughReach(Server_Game *game,
                               const rules::CardScriptLibrary &library,
                               const Server_Card *attacker,
                               int attackerPlayerId,
                               const Server_Card *blocker,
                               int blockerPlayerId);

/// Whether a `Mode$ CombatDamageToughness` static (printed or from an Effect) makes @p card, controlled by
/// @p playerId, assign combat damage equal to its toughness rather than its power.
bool combatAssignsToughness(Server_Game *game,
                            const rules::CardScriptLibrary &library,
                            const Server_Card *card,
                            int playerId);

/// Whether a `Mode$ CombatDamageNegatePower` static makes @p card assign combat damage as though its negative power
/// were positive.
bool combatAssignsNegativePowerAsPositive(Server_Game *game,
                                          const rules::CardScriptLibrary &library,
                                          const Server_Card *card,
                                          int playerId);

/// Whether a `Mode$ AssignNoCombatDamage` static (printed or from an Effect) makes @p card, controlled by
/// @p playerId, assign no combat damage.
bool combatAssignsNone(Server_Game *game,
                       const rules::CardScriptLibrary &library,
                       const Server_Card *card,
                       int playerId);

/// Whether a `Mode$ AssignCombatDamageAsUnblocked` static makes blocked @p card, controlled by @p playerId, assign its
/// combat damage as though it weren't blocked (rule 510.1c). An `Optional$ True` static ("you may") counts only when
/// @p optionalOut is given: it then returns true and sets it when only optional statics apply (the controller chooses).
bool combatAssignsAsUnblocked(Server_Game *game,
                              const rules::CardScriptLibrary &library,
                              const Server_Card *card,
                              int playerId,
                              bool *optionalOut = nullptr);

#endif
